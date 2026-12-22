module;
#include <algorithm>
#include <cstring>
#include <filesystem>
#include <string>
#include <string_view>
#include <tuple>
#include <unordered_map>
#include <utility>
#include <vector>

export module bytr.index.build;
import bytr.core;
import bytr.index.format;
import bytr.index.units;
import bytr.index.snapshot;

namespace bytr::indexing {
using RecordIds = std::unordered_map<string, U32>;

struct RecordRef {
    const Record* record;
    U32 unit;
};

LayoutStatus classify(const Record& record) {
    if (layout(record, true).size) return LayoutStatus::unoptimized;
    if (layout(record).size) return LayoutStatus::optimized;
    return LayoutStatus::factsOnly;
}

// Name and layout tables share row IDs. Keep a separate ID map for each
// translation unit so its cursor locations point to the right configuration.
struct Builder {
    TableBuilder units, names, layouts, tokens;
    string statuses; // One byte per record lets search skip decoding layouts.

    vector<RecordRef> collect(const vector<AnalyzedUnit>& parts) {
        vector<RecordRef> records;
        for (U32 i = 0; i < parts.size(); ++i) {
            const auto& part = parts[i];
            Writer w;
            w.text(part.data.target);
            w.text(part.dependencies);
            w.text(part.key);
            units.add(w);
            for (const auto& r : part.data.records) records.push_back({&r, i});
        }
        std::stable_sort(records.begin(), records.end(), [](auto a, auto b) {
            return a.record->name < b.record->name;
        });
        return records;
    }

    vector<RecordIds> indexRecords(const vector<AnalyzedUnit>& parts, const std::filesystem::path& root) {
        vector<RecordIds> ids(parts.size());
        RecordIds seen;
        for (auto [record, i] : collect(parts)) {
            const auto& part = parts[i];
            Writer encoded;
            writeRecord(encoded, *record);
            // Only merge repeated inclusions if all layout facts agree.
            auto key = part.config + '\0' + part.data.target + '\0' + encoded.bytes;
            auto [it, fresh] = seen.emplace(std::move(key), U32(statuses.size()));
            ids[i].emplace(record->identity, it->second);
            if (!fresh) continue;

            Writer name;
            name.text(record->name);
            name.text(part.config);
            auto path = nativePath(record->def.file).lexically_relative(root);
            name.text(path.empty() ? record->def.file : pathText(path));
            name.put(record->def.line);
            name.put(record->size);
            name.put(i);
            names.add(name);
            layouts.add(encoded);
            statuses.push_back(static_cast<char>(classify(*record)));
        }
        return ids;
    }

    void indexTokens(const vector<AnalyzedUnit>& parts, const vector<RecordIds>& ids) {
        vector<TokenRange> ranges;
        for (U32 i = 0; i < parts.size(); ++i) {
            for (const auto& token : parts[i].data.tokens) {
                auto it = ids[i].find(token.identity);
                if (it == ids[i].end()) continue;
                const auto& pos = token.at;
                ranges.push_back({pos.file, pos.line, pos.column, token.length, it->second, i, token.field});
            }
        }
        std::sort(ranges.begin(), ranges.end(), [](const auto& a, const auto& b) {
            return std::tie(a.file, a.row, a.column, a.record) < std::tie(b.file, b.row, b.column, b.record);
        });
        for (const auto& t : ranges) {
            Writer w;
            w.text(t.file);
            w.put(t.row);
            w.put(t.column);
            w.put(t.length);
            w.put(t.record);
            w.put(t.unit);
            w.text(t.field);
            tokens.add(w);
        }
    }

    string finish(string_view metadata) const {
        Writer file;
        file.put(schema);
        file.put(U64(0)); // Backfill the file size once all sections are present.
        file.block(metadata);
        units.append(file);
        names.append(file);
        layouts.append(file);
        tokens.append(file);
        file.block(statuses);
        U64 bytes = file.bytes.size();
        std::memcpy(file.bytes.data() + sizeof(U64), &bytes, sizeof bytes);
        return std::move(file.bytes);
    }
};

export string buildSnapshot(const vector<AnalyzedUnit>& parts, string_view metadata, const string& cwd) {
    Builder builder;
    auto ids = builder.indexRecords(parts, nativePath(cwd));
    builder.indexTokens(parts, ids);
    return builder.finish(metadata);
}
} // namespace bytr::indexing
