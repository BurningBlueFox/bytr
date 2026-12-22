module;
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

export module bytr.index.snapshot;
import bytr.core;
import bytr.files;
import bytr.index.format;
import bytr.index.dependencies;
import bytr.index.units;

namespace bytr::indexing {
export struct Entry {
    Item item;
    U32 unit;
};

export struct TokenRange {
    string_view file;
    U32 row, column, length, record, unit;
    string_view field;
};

struct UnitRow {
    string_view target, dependencies, job;
};

// A snapshot is backed by either a mapped cache file or newly assembled
// bytes. All table views and search results borrow that storage.
export class Snapshot {
    files::Mapping mapping;
    string storage;
    Table units, names, layouts, tokens;
    string_view statuses;

    // Decode records and check dependencies on first access only.
    mutable std::unordered_map<U32, Record> visited;
    mutable std::unordered_map<U32, string_view> targets;
    mutable CheckedFiles checkedFiles;

    void open(string_view data, string_view metadata) {
        Reader rd{data};
        check(rd.get<U64>() == schema && rd.get<U64>() == data.size() && rd.block().bytes == metadata);
        units.open(rd);
        names.open(rd);
        layouts.open(rd);
        tokens.open(rd);
        statuses = rd.block().bytes;
        check(rd.bytes.empty() && names.count == layouts.count && names.count == statuses.size());
    }

    UnitRow unit(U32 id) const {
        auto rd = units.at(id);
        return {rd.view(), rd.view(), rd.view()};
    }

public:
    string database;
    std::optional<files::Stamp> databaseStamp;
    string status;
    unsigned parsed = 0;

    bool restore(const string& path, string_view metadata, bool verifyAll) {
        if (!mapping.open(path)) return false;
        try {
            open(mapping.data, metadata);
            if (verifyAll) validateAll();
            status = "hit";
            return true;
        } catch (const Stale&) {
            // Discard any borrowed paths from the failed validation.
            targets.clear();
            checkedFiles.clear();
            mapping.close();
            return false;
        }
    }

    void initialize(string data, string_view metadata) {
        storage = std::move(data);
        open(storage, metadata);
        validateAll();
    }

    void publish(const string& path) const { files::publish(path, storage); }
    U32 unitCount() const { return units.count; }
    U32 size() const { return names.count; }
    U32 tokenCount() const { return tokens.count; }
    LayoutStatus layoutStatus(U32 id) const { return LayoutStatus(statuses.at(id)); }

    Entry entry(U32 id) const {
        auto rd = names.at(id);
        Item item;
        item.name = rd.view();
        item.config = rd.view();
        item.path = rd.view();
        item.line = rd.get();
        item.status = layoutStatus(id);
        item.size = rd.get<Size>();
        return {item, rd.get()};
    }

    TokenRange range(U32 id) const {
        auto rd = tokens.at(id);
        return {rd.view(), rd.get(), rd.get(), rd.get(), rd.get(), rd.get(), rd.view()};
    }

    string_view verify(U32 id) const {
        if (auto it = targets.find(id); it != targets.end()) return it->second;
        auto row = unit(id);
        validateDependencies({row.dependencies}, units.count > 1 ? &checkedFiles : nullptr);
        targets.emplace(id, row.target);
        return row.target;
    }

    void validateAll() const {
        for (U32 i = 0; i < units.count; ++i) verify(i);
    }

    const Record& load(U32 id) const {
        if (auto it = visited.find(id); it != visited.end()) return it->second;
        verify(entry(id).unit);
        auto rd = layouts.at(id);
        return visited.emplace(id, readRecord(rd)).first->second;
    }

    vector<Job> jobs() const {
        vector<Job> result;
        result.reserve(units.count);
        for (U32 i = 0; i < units.count; ++i)
            result.push_back(readJob({unit(i).job}, database.empty()));
        return result;
    }

    void checkSnapshot() const {
        // A preview must recheck disk even when a frame already verified these inputs.
        if (!database.empty()) check(files::stamp(nativePath(database)) == databaseStamp);
        CheckedFiles checked;
        for (U32 i = 0; i < units.count; ++i)
            validateDependencies({unit(i).dependencies}, &checked);
    }
};
} // namespace bytr::indexing
