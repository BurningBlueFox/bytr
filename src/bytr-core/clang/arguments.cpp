module;
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

module bytr.frontend;

namespace bytr::frontend {
using std::runtime_error;

namespace {
// CMake gives each scanned Clang object a companion .modmap. Only extract
// named BMI inputs. Never expand response files or ask Clang to emit a BMI.
void moduleInputs(const Job& job, string_view arg, Invocation& command, Unit& unit) {
    auto output = std::find(job.args.begin(), job.args.end(), "-o");
    auto map = absolute(job.directory, arg.substr(1));
    if (job.header || job.args.end() - output < 2 ||
        map != absolute(job.directory, output[1] + ".modmap") || !map.contains("/CMakeFiles/") ||
        !(map.ends_with(".o.modmap") || map.ends_with(".obj.modmap")))
        throw runtime_error("Unsupported response file: " + string(arg));
    auto path = nativePath(map);
    if (!std::filesystem::is_regular_file(std::filesystem::symlink_status(path)))
        throw runtime_error("Build the C++ modules before indexing: missing module map " + map);
    std::ifstream file(path);
    if (!file) throw runtime_error("Build the C++ modules before indexing: missing " + map);
    unit.files.push_back(map);
    for (string line; std::getline(file, line);) {
        if (line.ends_with('\r')) line.pop_back();
        if (line.empty()) continue;
        if (line == "-x c++-module" || line.starts_with("-fmodule-output=")) {
            command.providesModule = true;
            continue;
        }
        constexpr string_view prefix = "-fmodule-file=";
        if (!line.starts_with(prefix)) throw runtime_error("Unsupported CMake module directive in " + map);
        auto binding = string_view(line).substr(prefix.size());
        if (binding.size() >= 2 && binding.front() == '"' && binding.back() == '"')
            binding = binding.substr(1, binding.size() - 2);
        auto eq = binding.find('=');
        if (!eq || eq == string_view::npos || !binding.ends_with(".pcm") || binding.contains('"'))
            throw runtime_error("Invalid Clang module mapping in " + map);
        auto pcm = absolute(job.directory, binding.substr(eq + 1));
        unit.files.push_back(pcm);
        command.args.push_back(string(prefix) + string(binding.substr(0, eq + 1)) + pcm);
    }
    if (file.bad()) throw runtime_error("Cannot read " + map);
}

bool takesValue(string_view a) {
    return a == "-x" || a == "-target" || a == "--target" || a == "-arch" || a == "-isysroot" ||
           a == "--sysroot" || a == "-include" || a == "-imacros" || a == "-resource-dir" ||
           a == "-D" || a == "-U" || a == "-stdlib" || a == "-std" || a == "-iframework";
}

// CMake passes Windows runtime and debug settings via -Xclang. Ignore only
// the ones that leave layouts unchanged. Arbitrary cc1 flags stay blocked.
bool ignoredCC1Flag(string_view flag) {
    return flag == "--dependent-lib=msvcrt" || flag == "--dependent-lib=msvcrtd" ||
           flag == "--dependent-lib=libcmt" || flag == "--dependent-lib=libcmtd" ||
           flag == "-gcodeview" || flag == "-flto-visibility-public-std";
}

bool allowedFlag(string_view a) {
    if (a.starts_with("-Wp,") || a.starts_with("-Wl,") || a.starts_with("-Wa,") ||
        a.starts_with("-mllvm") || a.starts_with("-module") || a.starts_with("-fopenmp-"))
        return false;
    if (a == "-pthread" || a == "-ansi" || a == "-w" || a == "-pedantic" || a == "-pedantic-errors")
        return true;
    for (string_view prefix : {"-std=", "--std=", "-stdlib=", "-D", "-U", "--target=", "-target=", "-isysroot",
            "--sysroot=", "-resource-dir=", "--gcc-toolchain=", "-nostdinc", "-nostdlibinc", "-O", "-g", "-W",
            "-m", "-fno-", "-fshort-", "-fpack-struct", "-fms-", "-fabi-", "-fclang-abi-compat=", "-fPIC", "-fPIE",
            "-fpic", "-fpie", "-fvisibility", "-fexceptions", "-frtti", "-fsigned-char", "-funsigned-char", "-ffast-math",
            "-ffp-", "-fopenmp", "-fblocks", "-fconstexpr-", "-ftemplate-", "-ffunction-sections", "-fdata-sections",
            "-fstack-protector", "-fsanitize=", "-flto", "-fcolor-diagnostics", "-faligned-", "-fdebug-prefix-map="})
        if (a.starts_with(prefix)) return true;
    return false;
}

string_view includePrefix(string_view a) {
    for (string_view prefix : {"-I", "-isystem", "-iquote", "-idirafter", "-F"})
        if (a.starts_with(prefix)) return prefix;
    return {};
}
} // namespace

// Rebuild the command for syntax analysis, so the recorded executable,
// launcher and build output options never reach the compiler.
Invocation invocation(const Job& job, Unit& unit) {
    Invocation command;
    auto& args = command.args;
    args = {BYTR_CLANG, "--no-default-config", "-fsyntax-only", "-resource-dir=" BYTR_RESOURCE,
            "-x", job.header ? "c++-header" : "c++"};
    if (job.header) args.emplace_back("-std=c++23");

    bool sdk = false;
    const auto& words = job.args;
    for (size_t i = 0; i < words.size(); ++i) {
        const auto& a = words[i];
        auto value = [&]() -> const string& {
            if (++i == words.size() || words[i].starts_with('@')) throw runtime_error("Invalid value for " + a);
            return words[i];
        };
        if (a == "-c" || a == "-MD" || a == "-MMD" || a == "-MP" || a == "-MG" || a == "-pipe") continue;
        if (a == "-o" || a == "-MF" || a == "-MT" || a == "-MQ" || a == "-MJ") { value(); continue; }
        if (a.starts_with("-o") || a.starts_with("-MF") || a.starts_with("-MT") || a.starts_with("-MQ")) continue;
        if (a.starts_with('@') && a.ends_with(".modmap")) {
            moduleInputs(job, a, command, unit);
            continue;
        }
        if (a == "-Xclang") {
            const auto& flag = value();
            if (ignoredCC1Flag(flag)) continue;
            throw runtime_error("Unsupported compiler argument: " + a + " " + flag);
        }
        if (a.empty() || a[0] != '-') {
            if (!job.header && absolute(job.directory, a) == job.file) continue;
            throw runtime_error("Unexpected build argument: " + a);
        }

        if (a.starts_with("-isysroot") || a.starts_with("--sysroot")) sdk = true;
        if (takesValue(a)) {
            args.push_back(a);
            args.push_back(value());
        } else if (auto prefix = includePrefix(a); !prefix.empty()) {
            args.push_back(a);
            if (a == prefix) args.push_back(value());
            unit.roots.push_back(absolute(job.directory, a == prefix ? args.back() : a.substr(prefix.size())));
        } else if (allowedFlag(a)) {
            args.push_back(a);
        } else {
            throw runtime_error("Unsupported compiler argument: " + a);
        }
    }
    if (!sdk && *BYTR_SDK) args.insert(args.end(), {"-isysroot", BYTR_SDK});
    args.push_back(job.file);
    return command;
}
} // namespace bytr::frontend
