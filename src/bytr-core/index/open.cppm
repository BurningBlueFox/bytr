module;
#include <filesystem>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

export module bytr.index.open;
import bytr.core;
import bytr.files;
import bytr.index.format;
import bytr.index.dependencies;
import bytr.index.units;
import bytr.index.snapshot;
import bytr.index.build;

namespace bytr::indexing {
namespace fs = std::filesystem;

struct Project {
    string directory;
    vector<string> maps;

    void recall(const string& path, const string& cwd) {
        files::Mapping file;
        if (!file.open(path)) return;
        try {
            auto reader = Reader{file.data}.block();
            check(reader.view() == cwd);
            directory = reader.text();
            if (maps.empty()) maps = reader.strings();
        } catch (const Stale&) {
            // Ignore a missing or invalid pointer to the previous project.
        }
    }

    string encode(const string& cwd) const {
        Writer pointer, file;
        pointer.text(cwd);
        pointer.text(directory);
        pointer.strings(maps);
        file.block(pointer.bytes);
        return std::move(file.bytes);
    }
};

Project resolveProject(const Request& request, const string& base, const string& cwd, Snapshot& snapshot) {
    Project project{request.buildDir, request.maps};
    if (project.directory.empty() && !request.bypass) project.recall(base + ".project", cwd);
    if (project.directory.empty()) {
        project.directory = "build";
        if (!fs::is_regular_file("build/compile_commands.json")) {
            if (fs::is_regular_file("compile_commands.json")) project.directory = ".";
            else if (fs::is_regular_file("build-bytr/compile_commands.json")) project.directory = "build-bytr";
        }
    }

    auto directory = fs::absolute(nativePath(project.directory)).lexically_normal();
    project.directory = pathText(directory);
    snapshot.database = pathText(directory / "compile_commands.json");
    snapshot.databaseStamp = files::stamp(nativePath(snapshot.database));
    if (!snapshot.databaseStamp || !fs::is_regular_file(nativePath(snapshot.database)))
        throw std::runtime_error("No compilation database at " + snapshot.database +
            "\nUse --build-dir DIR containing compile_commands.json or generate one with CMake:\n"
            "  cmake -S . -B build -G Ninja -DCMAKE_EXPORT_COMPILE_COMMANDS=ON\n"
            "  bytr index --build-dir build");
    if (!request.index && !request.refresh && !request.bypass &&
        !fs::exists(nativePath(base + ".project")) && !fs::exists(nativePath(base + ".idx"))) {
        string command = "bytr index";
        if (!request.buildDir.empty()) command += " --build-dir " + request.buildDir;
        throw IndexRequired(snapshot.database, command);
    }
    return project;
}

// Only a cache miss needs the compiler. On rebuild, unchanged translation
// units can still be reused unless the caller explicitly requested a refresh.
export void openIndex(Snapshot& snapshot, const Request& request, bool rebuild) {
    auto cwd = pathText(fs::current_path());
    auto dir = request.bypass ? string{} : files::cacheDir();
    const bool project = request.header.empty();
    Job header{request.header, cwd, "header", "", request.flags, true};
    string id = project ? "project:" + cwd : "header:" + jobKey(header);
    auto base = dir + "/" + std::to_string(checksum(id));
    auto context = toolchainContext();

    Writer metadata;
    metadata.text(context);
    metadata.text(id);
    Project setup;
    string pointer;
    if (project) {
        setup = resolveProject(request, base, cwd, snapshot);
        pointer = setup.encode(cwd);
        metadata.text(pointer);
        metadata.put(*snapshot.databaseStamp);
    }

    if (!request.bypass && !request.refresh && !rebuild &&
        snapshot.restore(base + ".idx", metadata.bytes, request.index)) return;

    auto jobs = project ? backend().commands(snapshot.database, setup.maps) : vector<Job>{header};
    vector<AnalyzedUnit> parts;
    parts.reserve(jobs.size());
    for (const auto& job : jobs)
        parts.push_back(analyzeUnit(job, dir, context, request, snapshot.parsed));

    snapshot.initialize(buildSnapshot(parts, metadata.bytes, cwd), metadata.bytes);
    if (project && files::stamp(nativePath(snapshot.database)) != snapshot.databaseStamp)
        throw std::runtime_error("Compilation database changed; retry");
    if (!request.bypass) {
        snapshot.publish(base + ".idx");
        if (project) files::publish(base + ".project", pointer);
    }
    snapshot.status = request.bypass ? "bypass" : "rebuilt";
}
} // namespace bytr::indexing
