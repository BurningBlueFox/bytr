module;
#include <cstdlib>
#include <filesystem>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

export module bytr.index.dependencies;
import bytr.core;
import bytr.files;
import bytr.index.format;

namespace bytr::indexing {
namespace fs = std::filesystem;
using files::stamp, files::Stamp;

string env(const char* name) {
    const char* value = std::getenv(name);
    return value ? value : "";
}

export using CheckedFiles = std::unordered_map<string_view, Stamp>;

export void validateDependencies(Reader rd, CheckedFiles* files = nullptr) {
    while (!rd.bytes.empty()) {
        auto path = rd.view();
        auto expected = rd.get<Stamp>();
        // Several visible records may belong to different units that include
        // the same SDK. Compare each unit's expectation, but stat only once.
        if (files) {
            if (auto it = files->find(path); it != files->end()) {
                check(it->second == expected);
                continue;
            }
        }
        check(stamp(nativePath(path)) == expected);
        if (files) files->emplace(path, expected);
    }
}

export string collectDependencies(const Job& job, const Unit& unit, U64 start) {
    std::set<fs::path> paths, dirs, roots;
    paths.insert(nativePath(job.file));
    if (auto compiler = nativePath(job.compiler); compiler.is_absolute() && stamp(compiler)) paths.insert(compiler);
    for (auto& file : unit.files) {
        auto path = nativePath(file);
        dirs.insert(path.parent_path());
        paths.insert(std::move(path));
    }
    roots.insert(nativePath(job.file).parent_path());
    for (auto& root : unit.roots) roots.insert(nativePath(root));
#ifdef _WIN32
    constexpr char separator = ';';
    constexpr const char* searchPaths[] = {"CPATH", "CPLUS_INCLUDE_PATH", "INCLUDE"};
#else
    constexpr char separator = ':';
    constexpr const char* searchPaths[] = {"CPATH", "CPLUS_INCLUDE_PATH"};
#endif
    for (auto key : searchPaths) {
        std::istringstream values(env(key));
        for (string part; std::getline(values, part, separator);)
            roots.insert(nativePath(job.directory) / nativePath(part));
    }
    // A newly created a/pkg/file can shadow b/pkg/file without changing a/.
    auto nearest = [&](fs::path p) {
        while (!p.empty() && !stamp(p) && p != p.root_path()) p = p.parent_path();
        if (!p.empty()) paths.insert(p);
    };
    for (auto& root : roots) nearest(root);
    for (auto& dir : dirs) {
        paths.insert(dir);
        for (auto& root : roots) {
            auto rel = dir.lexically_relative(root);
            if (rel.empty() || rel == "." || *rel.begin() == "..") continue;
            for (auto& prefix : roots) nearest(prefix / rel);
        }
    }
    Writer w;
    for (auto& path : paths) {
        auto s = stamp(path);
        if (!s || s->changed >= start)
            throw std::runtime_error("Input changed during analysis: " + pathText(path) + "; retry");
        w.text(pathText(path));
        w.put(*s);
    }
    return std::move(w.bytes);
}

// Compiler changes and environment-provided include paths also invalidate
// the cache, even when the project files and command lines are unchanged.
export string toolchainContext() {
    Writer w;
    w.put(schema);
    w.text(BYTR_VERSION);
    for (const auto& path : {files::backendPath(), nativePath(BYTR_TOOLCHAIN)}) {
        w.text(pathText(path));
        w.put(stamp(path).value_or(Stamp{}));
    }
    for (auto k : {"PATH", "SDKROOT", "MACOSX_DEPLOYMENT_TARGET", "DEVELOPER_DIR", "CPATH", "CPLUS_INCLUDE_PATH",
                   "C_INCLUDE_PATH", "INCLUDE", "VCToolsInstallDir", "WindowsSdkDir", "WindowsSDKVersion",
                   "GCC_EXEC_PREFIX", "LD_LIBRARY_PATH", "DYLD_LIBRARY_PATH", "SOURCE_DATE_EPOCH"})
        w.text(env(k));
    return std::move(w.bytes);
}
} // namespace bytr::indexing
