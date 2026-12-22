module;
#include <algorithm>
#include <filesystem>
#include <map>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

module bytr.core;
import bytr.files;

namespace bytr {
namespace {
namespace fs = std::filesystem;
using std::runtime_error;

void checkSnapshot(const Index& index) {
    try { index.checkSnapshot(); }
    catch (const Stale&) { throw runtime_error("Project changed. Reopen Bytr and preview again."); }
}

bool inside(const fs::path& file, const fs::path& directory) {
    auto relative = file.lexically_relative(directory);
    return !relative.empty() && *relative.begin() != "..";
}

struct Patch {
    size_t begin = 0, end = 0;
    string text;
    bool operator==(const Patch&) const = default;
};
struct Proposal {
    Change info;
    Patch patch;
};

// Clang owns the token boundaries. Keep indentation and separators in their
// original slots, moving adjacent documentation and end-of-line comments.
size_t leadingComment(string_view text, size_t begin) {
    while (begin) {
        size_t start = text.rfind('\n', begin - 1) + 1;
        if (!start || text.substr(start, begin - start).find_first_not_of(" \t") != string_view::npos) break;
        size_t prev = start == 1 ? 0 : text.rfind('\n', start - 2) + 1;
        auto line = text.substr(prev, start - 1 - prev);
        auto first = line.find_first_not_of(" \t\r");
        if (first == string_view::npos) break;
        if (line.substr(first).starts_with("//")) begin = prev + first;
        else if (line.substr(0, line.find_last_not_of(" \t\r") + 1).ends_with("*/")) {
            auto open = text.rfind("/*", start - 1);
            if (open == string_view::npos) break;
            auto left = open ? text.rfind('\n', open - 1) + 1 : 0;
            if (text.substr(left, open - left).find_first_not_of(" \t") != string_view::npos) break;
            begin = open;
        } else break;
    }
    return begin;
}
size_t trailingComment(string_view text, size_t end) {
    auto at = text.find_first_not_of(" \t", end);
    if (at == string_view::npos) return end;
    if (text.substr(at).starts_with("//")) return std::min(text.size(), text.find_first_of("\r\n", at));
    if (text.substr(at).starts_with("/*")) {
        size_t close = text.find("*/", at + 2);
        if (close != string_view::npos) return close + 2;
    }
    return end;
}

Patch reorder(string_view text, const Editable& edit, const vector<int>& order) {
    // Leave common prefixes/suffixes untouched, including any configuration
    // guards around fields that do not move.
    int first = 0, last = int(order.size()) - 1;
    while (first <= last && order[first] == first) ++first;
    while (last > first && order[last] == last) --last;
    if (first > last || edit.fields.size() != order.size()) return {};
    vector<string_view> fields(order.size()), gaps(order.size());
    Patch patch;
    for (int i = first; i <= last; ++i) {
        auto [start, stop] = edit.fields[i];
        if (start >= stop || stop > text.size() || text[stop - 1] != ';') return {};
        size_t begin = leadingComment(text, start), end = trailingComment(text, stop);
        if (i == first) patch.begin = begin;
        else {
            if (begin < patch.end) return {};
            gaps[i] = text.substr(patch.end, begin - patch.end);
            if (gaps[i].find_first_not_of(" \t\r\n") != string_view::npos) return {};
        }
        fields[i] = text.substr(begin, end - begin);
        if (text.substr(start, stop - start).find('#') != string_view::npos) return {};
        patch.end = end;
    }
    for (int i = first; i <= last; ++i) {
        patch.text += gaps[i];
        patch.text += fields[order[i]];
    }
    return patch;
}

struct Expected {
    string identity;
    Reorder order;
};
vector<string> names(const Record& record) {
    vector<string> out;
    for (auto& f : record.fields) out.push_back(f.name);
    return out;
}

} // namespace

Plan planOptimization(const Index& index, string_view document, std::optional<unsigned> recordId) {
    checkSnapshot(index);
    const Record* target = recordId ? &index.load(*recordId) : nullptr;
    if (target && target->identity.empty()) throw runtime_error("Cannot identify the selected type.");
    Plan plan;
    auto jobs = index.jobs();
    const auto root = fs::current_path();
    const auto build = nativePath(index.buildDirectory());
    const string only = document.empty() ? "" : pathText(fs::absolute(nativePath(document)).lexically_normal());
    std::map<string, string> sources;
    std::map<string, Proposal> records;
    std::set<string> unsafe;
    vector<vector<Expected>> expected(jobs.size());
    for (size_t j = 0; j < jobs.size(); ++j) {
        auto& job = jobs[j];
        auto unit = backend().inspect(job, {});
        unsafe.insert(unit.unsafeUses.begin(), unit.unsafeUses.end());
        for (size_t i = 0; i < unit.records.size(); ++i) {
            auto& r = unit.records[i];
            // The identity includes the qualified name and source location.
            // Only this definition may contribute patches, across all its configurations.
            if (target && r.identity != target->identity) continue;
            auto& path = r.def.file;
            if (!only.empty() && path != only) continue;
            auto file = nativePath(path);
            if (!(job.header && path == job.file) &&
                (!inside(file, root) || (!build.empty() && build != root && inside(build, root) && inside(file, build))))
                continue;
            auto& edit = unit.edits.at(i);
            Proposal proposal;
            auto& change = proposal.info;
            change.path = pathText(file.lexically_proximate(root));
            change.line = r.def.line;
            change.name = r.name;
            auto candidate = layout(r, true);
            if (!r.reason.empty()) change.reason = r.reason;
            else if (candidate.size) {
                if (!edit.reason.empty()) change.reason = edit.reason;
                else if (!files::writableMode(file)) change.reason = "linked, read-only or non-regular file";
                else {
                    auto [src, fresh] = sources.try_emplace(path);
                    if (fresh) src->second = files::readSource(file);
                    proposal.patch = reorder(src->second, edit, candidate.order);
                    if (!proposal.patch.end) change.reason = "declarations cross a directive or another declaration";
                    else {
                        Reorder order{job.config, r.size, candidate.size, names(r), {}};
                        for (int id : candidate.order) order.to.push_back(r.fields[id].name);
                        expected[j].push_back({r.identity, std::move(order)});
                    }
                }
            }
            // One physical definition may have many users and configurations.
            // They must agree on the exact source substitution.
            auto [it, inserted] = records.try_emplace(r.identity, std::move(proposal));
            if (!inserted && it->second.patch != proposal.patch)
                it->second.info.reason = "build configurations disagree on the edit";
        }
    }
    std::map<string, vector<Patch>> patches;
    std::set<string> selected;
    for (auto& [id, item] : records) {
        auto& change = item.info;
        if (change.reason.empty() && !item.patch.end) { ++plan.unchanged; continue; }
        if (change.reason.empty() && unsafe.contains(id)) change.reason = "aggregate initialization or structured binding";
        if (change.reason.empty()) {
            patches[pathText((root / nativePath(change.path)).lexically_normal())].push_back(std::move(item.patch));
            selected.insert(id);
        }
    }
    for (auto& [path, edits] : patches) {
        auto& text = sources.at(path);
        std::sort(edits.begin(), edits.end(), [](auto& a, auto& b) { return a.begin > b.begin; });
        string output = text;
        size_t limit = text.size();
        for (auto& edit : edits) {
            if (edit.end > limit) throw runtime_error("Overlapping edits in " + path);
            output.replace(edit.begin, edit.end - edit.begin, edit.text);
            limit = edit.begin;
        }
        plan.originals.push_back({path, std::move(text)});
        plan.replacements.push_back({path, std::move(output)});
    }
    // Validate against every recorded translation unit in memory. No file on
    // disk changes if a use, assertion or layout prediction fails.
    for (size_t j = 0; j < jobs.size() && plan.files(); ++j) {
        auto unit = backend().inspect(jobs[j], plan.replacements);
        std::map<string, const Record*> actual;
        for (auto& r : unit.records) actual.emplace(r.identity, &r);
        for (auto& check : expected[j]) {
            if (!selected.contains(check.identity)) continue;
            auto it = actual.find(check.identity);
            auto& order = check.order;
            if (it == actual.end() || it->second->size <= 0 || it->second->size > order.after || names(*it->second) != order.to)
                throw runtime_error("Clang could not verify the new layout of " + check.identity);
            // Reordering a nested member in this batch can shrink its parent further.
            order.after = it->second->size;
            auto& variants = records.at(check.identity).info.variants;
            if (std::find(variants.begin(), variants.end(), order) == variants.end())
                variants.push_back(std::move(order));
        }
    }
    for (auto& [id, item] : records)
        if (!item.info.reason.empty() || selected.contains(id)) plan.changes.push_back(std::move(item.info));
    std::sort(plan.changes.begin(), plan.changes.end(), [](const Change& a, const Change& b) {
        return std::tie(a.path, a.line, a.name) < std::tie(b.path, b.line, b.name);
    });
    checkSnapshot(index);
    return plan;
}

void Plan::apply(const Index& index) {
    if (applied || !files()) return;
    checkSnapshot(index);
    vector<files::Staged> stages(files());
    for (size_t i = 0; i < files(); ++i) stages[i].prepare(originals[i], replacements[i]);
    try {
        for (size_t i = 0; i < files(); ++i) stages[i].install(originals[i]);
    } catch (...) {
        string backup;
        for (auto& file : stages)
            if (auto recovery = file.rollback(); !recovery.empty()) backup += " " + recovery;
        if (!backup.empty()) throw runtime_error("Rollback failed. Recover originals from:" + backup);
        throw;
    }
    applied = true;
}
} // namespace bytr
