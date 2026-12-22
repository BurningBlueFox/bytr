module;
#include <clang/Tooling/JSONCompilationDatabase.h>
#include <algorithm>
#include <filesystem>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

module bytr.frontend;

namespace bytr::frontend {
using namespace clang;

string absolute(string_view directory, string_view file) {
    return pathText((nativePath(directory) / nativePath(file)).lexically_normal());
}

namespace {
string configuration(const tooling::CompileCommand& command, const vector<string>& mappings) {
    const auto& words = command.CommandLine;
    string output = command.Output;
    for (size_t i = 1; i < words.size(); ++i)
        if (words[i-1] == "-o") output = words[i];
    output = pathText(nativePath(output));

    // An explicit --map takes precedence over the CMake target name.
    for (const auto& mapping : mappings) {
        auto eq = mapping.find('=');
        string match = mapping.substr(eq + 1);
        if (output.contains(match) || std::any_of(words.begin(), words.end(),
                [&](const auto& arg) { return arg.contains(match); }))
            return mapping.substr(0, eq);
    }

    constexpr string_view prefix = "CMakeFiles/";
    if (auto pos = output.rfind(prefix); pos != string::npos) {
        pos += prefix.size();
        auto end = output.find(".dir/", pos);
        if (end != string::npos && end > pos) return output.substr(pos, end - pos);
    }
    return "default";
}

bool isLauncher(const string& executable) {
    auto name = nativePath(executable).filename();
    return name == "ccache" || name == "sccache" || name == "ccache.exe" || name == "sccache.exe";
}
} // namespace

// Read the database directly. Auto-detection may expand response files or
// infer commands for files outside the build.
vector<Job> commands(const string& path, const vector<string>& mappings) {
#ifdef _WIN32
    constexpr auto syntax = tooling::JSONCommandLineSyntax::Windows;
#else
    constexpr auto syntax = tooling::JSONCommandLineSyntax::Gnu;
#endif
    string error;
    auto db = tooling::JSONCompilationDatabase::loadFromFile(path, error, syntax);
    if (!db) throw std::runtime_error(path + ": " + error);

    auto directory = pathText(nativePath(path).parent_path());
    vector<Job> jobs;
    for (const auto& command : db->getAllCompileCommands()) {
        const auto& words = command.CommandLine;
        if (words.empty()) throw std::runtime_error("empty compile command for " + command.Filename);
        auto ext = nativePath(command.Filename).extension();
        if (ext == ".c" || ext == ".S" || ext == ".s" || ext == ".m") continue;

        Job job;
        job.directory = absolute(directory, command.Directory);
        job.file = absolute(job.directory, command.Filename);
        job.config = configuration(command, mappings);
        const size_t compiler = isLauncher(words.front()) ? 1 : 0;
        job.compiler = words.at(compiler);
        job.args.assign(words.begin() + compiler + 1, words.end());
        jobs.push_back(std::move(job));
    }
    if (jobs.empty()) throw std::runtime_error("No C++ translation units in " + path);
    return jobs;
}
} // namespace bytr::frontend
