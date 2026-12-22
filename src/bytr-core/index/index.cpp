module;
#include <algorithm>
#include <array>
#include <filesystem>
#include <memory>
#include <ranges>
#include <sstream>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

module bytr.core;
import bytr.index.snapshot;
import bytr.index.open;

namespace bytr {
namespace {
string fold(string_view text) {
    string result(text);
    for (char& c : result) if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
    return result;
}

bool subsequence(string_view needle, string_view text) {
    for (char c : needle) {
        auto at = text.find(c);
        if (at == string_view::npos) return false;
        text.remove_prefix(at + 1);
    }
    return true;
}

struct SearchKey {
    string name, path;
    string_view config;
};

// Exact names first, then unqualified names, then partial names and paths.
int matchRank(const SearchKey& key, string_view query) {
    string_view name = key.name;
    if (query.empty() || name == query) return 0;
    if (name.ends_with(query) && name.substr(0, name.size() - query.size()).ends_with("::")) return 1;
    if (name.contains(query)) return 2;
    if (subsequence(query, name)) return 3;
    if (key.path.contains(query)) return 4;
    if (subsequence(query, key.path)) return 5;
    return -1;
}
} // namespace

struct Index::Impl {
    indexing::Snapshot data;
    vector<SearchKey> keys; // Built only for a filtered search.
};

Index::Index(const Request& request, bool rebuild) : p(std::make_unique<Impl>()) {
    indexing::openIndex(p->data, request, rebuild);
}

Index::~Index() = default;
Index& Index::operator=(Index&&) noexcept = default;
unsigned Index::size() const { return p->data.size(); }
Item Index::item(unsigned id) const { return p->data.entry(id).item; }
LayoutStatus Index::layoutStatus(unsigned id) const { return p->data.layoutStatus(id); }
string_view Index::target(unsigned id) const { return p->data.verify(p->data.entry(id).unit); }
const Record& Index::load(unsigned id) const { return p->data.load(id); }
void Index::validateAll() const { p->data.validateAll(); }
vector<Job> Index::jobs() const { return p->data.jobs(); }
string Index::buildDirectory() const { return pathText(nativePath(p->data.database).parent_path()); }
void Index::checkSnapshot() const { p->data.checkSnapshot(); }

string Index::report(bool changesOnly) const {
    const auto& data = p->data;
    if (changesOnly && data.status == "hit") return {};
    std::ostringstream out;
    out << "bytr: cache " << data.status << " · " << size() << " records · " << data.parsed << "/" << data.unitCount()
        << " units parsed · Clang " BYTR_VERSION;
    if (size() && data.unitCount() == 1) out << " · " << target(0);
    return out.str() + "\n";
}

vector<Match> Index::lookup(string_view name, string_view config) const {
    // Search row IDs directly so only the names visited by binary search are read.
    auto ids = std::views::iota(0u, size());
    auto first = std::ranges::lower_bound(ids, name, {}, [&](unsigned id) { return item(id).name; });
    vector<Match> hits;
    for (auto it = first; it != ids.end(); ++it) {
        auto row = item(*it);
        if (row.name != name) break;
        if (config.empty() || row.config == config) hits.push_back({*it, {}});
    }
    return hits;
}

unsigned Index::child(unsigned parent, string_view identity) const {
    if (identity.empty()) return parent;
    const auto entry = p->data.entry(parent);
    auto matches = lookup(identity.substr(0, identity.find('@')), entry.item.config);
    for (auto m : matches)
        if (p->data.entry(m.id).unit == entry.unit && load(m.id).identity == identity) return m.id;
    for (auto m : matches)
        if (load(m.id).identity == identity) return m.id;
    return parent;
}

vector<Match> Index::cursor(const Location& pos, string_view config) const {
    auto ids = std::views::iota(0u, p->data.tokenCount());
    auto position = std::tuple{string_view(pos.file), pos.line, pos.column};
    auto it = std::ranges::upper_bound(ids, position, {}, [&](unsigned id) {
        auto token = p->data.range(id);
        return std::tuple{token.file, token.row, token.column};
    });

    // Non-macro identifier tokens are disjoint. Variants share a token start.
    vector<Match> hits;
    if (it == ids.begin()) return hits;
    auto start = p->data.range(*(it - 1)).column;
    while (it != ids.begin()) {
        auto token = p->data.range(*--it);
        if (token.file != pos.file || token.row != pos.line || token.column != start) break;
        if (pos.column - start >= token.length) continue;
        if (!config.empty() && item(token.record).config != config) continue;
        p->data.verify(token.unit);
        auto same = [&](Match hit) { return hit.id == token.record && hit.field == token.field; };
        if (std::ranges::none_of(hits, same)) hits.push_back({token.record, token.field});
    }
    std::ranges::reverse(hits);
    return hits;
}

vector<Match> Index::search(string_view query, string_view config) const {
    if (query.empty() && config.empty()) {
        vector<Match> all;
        all.reserve(size());
        for (unsigned i = 0; i < size(); ++i) all.push_back({i, {}});
        return all;
    }
    if (p->keys.empty()) {
        p->keys.reserve(size());
        for (unsigned i = 0; i < size(); ++i) {
            auto row = item(i);
            p->keys.push_back({fold(row.name), fold(row.path), row.config});
        }
    }
    auto needle = fold(query);
    std::array<vector<Match>, 6> ranked;
    for (unsigned i = 0; i < size(); ++i) {
        const auto& key = p->keys[i];
        if (!config.empty() && key.config != config) continue;
        int rank = matchRank(key, needle);
        if (rank >= 0) ranked[rank].push_back({i, {}});
    }
    for (size_t i = 1; i < ranked.size(); ++i)
        ranked[0].insert(ranked[0].end(), ranked[i].begin(), ranked[i].end());
    return std::move(ranked[0]);
}
} // namespace bytr
