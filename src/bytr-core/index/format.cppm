module;
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <stdexcept>
#include <string>
#include <string_view>
#include <type_traits>
#include <vector>

export module bytr.index.format;
import bytr.core;

namespace bytr::indexing {
// The same byte format backs the per-unit cache and the searchable project
// snapshot. Bump the schema when any field order or encoding changes.
export using U32 = std::uint32_t;
export using U64 = std::uint64_t;
export inline constexpr U64 schema = 0x4259545200000007ULL;

export void check(bool ok) {
    if (!ok) throw Stale("invalid or stale index");
}

// Every seekable block is length-delimited and checked independently. A direct
// lookup need not fault in the other layouts (or hash a multi-MB mapping).
export U64 checksum(string_view s, U64 seed = 0) {
    U64 h = 14695981039346656037ULL ^ seed;
    for (unsigned char c : s) h = (h ^ c) * 1099511628211ULL;
    return h;
}

export struct Writer {
    string bytes;
    template<typename T> void put(T n) {
        static_assert(std::is_trivially_copyable_v<T>);
        bytes.append(reinterpret_cast<const char*>(&n), sizeof n);
    }
    void count(size_t n) {
        if (n > UINT32_MAX) throw std::runtime_error("index section too large");
        put(U32(n));
    }
    void text(string_view s) { count(s.size()); bytes += s; }
    void strings(const vector<string>& v) { count(v.size()); for (auto& s : v) text(s); }
    void block(string_view s, U64 id = 0) { put(checksum(s, id)); text(s); }
    void loc(const Location& l) { text(l.file); put(l.line); put(l.column); }
};

export struct Reader {
    string_view bytes;
    string_view take(size_t n) {
        check(n <= bytes.size());
        auto v = bytes.substr(0, n);
        bytes.remove_prefix(n);
        return v;
    }
    template<typename T = U32> T get() {
        static_assert(std::is_trivially_copyable_v<T>);
        T t;
        std::memcpy(&t, take(sizeof t).data(), sizeof t);
        return t;
    }
    string_view view() { return take(get()); }
    string text() { return string(view()); }
    vector<string> strings() {
        vector<string> v;
        for (auto n = get(); n; --n) v.push_back(text());
        return v;
    }
    Reader block(U64 id = 0) {
        auto hash = get<U64>();
        auto s = view();
        check(hash == checksum(s, id));
        return {s};
    }
    Location loc() { return {text(), get(), get()}; }
};

export void writeRecord(Writer& w, const Record& r) {
    w.text(r.name);
    w.text(r.identity);
    w.text(r.reason);
    w.loc(r.def);
    w.put(r.size);
    w.put(r.align);
    w.count(r.fields.size());
    for (auto& f : r.fields) {
        w.text(f.name);
        w.text(f.type);
        w.text(f.child);
        w.loc(f.def);
        w.put(f.bitOffset);
        w.put(f.size);
        w.put(f.align);
        w.put(f.bitWidth);
    }
}

export Record readRecord(Reader& rd) {
    Record r;
    r.name = rd.text();
    r.identity = rd.text();
    r.reason = rd.text();
    r.def = rd.loc();
    r.size = rd.get<Size>();
    r.align = rd.get<Size>();
    for (auto n = rd.get(); n; --n) {
        auto& field = r.fields.emplace_back();
        field.name = rd.text();
        field.type = rd.text();
        field.child = rd.text();
        field.def = rd.loc();
        field.bitOffset = rd.get<Size>();
        field.size = rd.get<Size>();
        field.align = rd.get<Size>();
        field.bitWidth = rd.get<Size>();
    }
    return r;
}

// A table is a sequence of 64-bit offsets followed by individually checked
// blocks. Keep views into the mapping so a lookup only decodes its own row.
export struct Table {
    U32 count = 0;
    string_view offsets, blocks;
    void open(Reader& rd) {
        count = rd.get();
        offsets = rd.take(sizeof(U64) * size_t(count));
        blocks = rd.take(rd.get<U64>());
    }
    Reader at(U32 i) const {
        check(i < count);
        U64 off = Reader{offsets.substr(size_t(i) * sizeof(U64))}.get<U64>();
        check(off < blocks.size());
        return Reader{blocks.substr(off)}.block(i);
    }
};

export struct TableBuilder {
    Writer offsets, blocks;
    void add(const Writer& w) {
        offsets.put(U64(blocks.bytes.size()));
        blocks.block(w.bytes, offsets.bytes.size() / sizeof(U64) - 1);
    }
    void append(Writer& file) const {
        file.count(offsets.bytes.size() / sizeof(U64));
        file.bytes += offsets.bytes;
        file.put(U64(blocks.bytes.size()));
        file.bytes += blocks.bytes;
    }
};
} // namespace bytr::indexing
