module;
#include <string>
#include <string_view>
#include <utility>
#include <vector>

export module bytr.index.units;
import bytr.core;
import bytr.files;
import bytr.index.format;
import bytr.index.dependencies;

namespace bytr::indexing {
// Each translation unit can be reused independently when a project changes.
export struct AnalyzedUnit {
    string key, config, dependencies;
    Unit data;
};

export string jobKey(const Job& job) {
    Writer w;
    w.text(job.directory);
    w.text(job.file);
    w.text(job.compiler);
    w.text(job.config);
    w.strings(job.args);
    return std::move(w.bytes);
}

export Job readJob(Reader input, bool header) {
    Job job;
    job.directory = input.text();
    job.file = input.text();
    job.compiler = input.text();
    job.config = input.text();
    job.args = input.strings();
    job.header = header;
    return job;
}

AnalyzedUnit readUnit(const string& path, string_view context, const Job& job, const string& key) {
    files::Mapping file;
    check(file.open(path));
    auto reader = Reader{file.data}.block();
    check(reader.view() == context && reader.view() == key);

    AnalyzedUnit result{key, job.config, reader.text(), {}};
    validateDependencies({result.dependencies});
    auto& unit = result.data;
    unit.target = reader.text();
    for (auto n = reader.get(); n; --n) unit.records.push_back(readRecord(reader));
    for (auto n = reader.get(); n; --n)
        unit.tokens.push_back({reader.loc(), reader.get(), reader.text(), reader.text()});
    return result;
}

void writeUnit(const string& path, string_view context, const AnalyzedUnit& result) {
    const auto& unit = result.data;
    Writer w;
    w.text(context);
    w.text(result.key);
    w.text(result.dependencies);
    w.text(unit.target);
    w.count(unit.records.size());
    for (const auto& r : unit.records) writeRecord(w, r);
    w.count(unit.tokens.size());
    for (const auto& token : unit.tokens) {
        w.loc(token.at);
        w.put(token.length);
        w.text(token.identity);
        w.text(token.field);
    }
    Writer file;
    file.block(w.bytes);
    files::publish(path, file.bytes);
}

export AnalyzedUnit analyzeUnit(const Job& job, const string& cacheDir, string_view context,
                                const Request& request, unsigned& parsed) {
    auto key = jobKey(job);
    string path;
    if (!job.header && !cacheDir.empty())
        path = cacheDir + "/" + std::to_string(checksum(key, checksum(context))) + ".tu";

    if (!path.empty() && !request.refresh) {
        try {
            return readUnit(path, context, job, key);
        } catch (const Stale&) {
            // Missing, outdated or incomplete. Reparse just this unit.
        }
    }

    auto started = files::now();
    auto unit = backend().analyze(job, request.captureDiagnostics);
    ++parsed;
    // The editor still needs a dependency snapshot when caching is disabled.
    auto dependencies = collectDependencies(job, unit, started);
    AnalyzedUnit result{std::move(key), job.config, std::move(dependencies), std::move(unit)};
    if (!path.empty()) writeUnit(path, context, result);
    return result;
}
} // namespace bytr::indexing
