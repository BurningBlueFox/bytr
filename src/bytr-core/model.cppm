module;
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

export module bytr.model;

export namespace bytr {
using std::string;
using std::string_view;
using std::vector;
using Size = std::int64_t;

struct Location {
    string file;
    unsigned line = 0, column = 0; // one-based UTF-8 byte column
};
struct Field {
    string name, type, child; // child = identity of the element record, if any
    Location def;
    Size bitOffset = -1, size = -1, align = -1, bitWidth = -1;
};
struct Record {
    string name, identity, reason; // nonempty reason disables the ordinary layout model
    Location def;
    Size size = -1, align = -1;
    vector<Field> fields;
};
struct Job {
    string file, directory, config, compiler;
    vector<string> args;
    bool header = false;
};
struct Token {
    Location at;
    unsigned length = 0;
    string identity, field;
};
struct SourceBuffer {
    string path, text;
};
struct SourceRangeBytes {
    unsigned begin, end; // [first declaration token, byte after semicolon)
};
struct Editable {
    string identity, reason;
    vector<SourceRangeBytes> fields; // declaration order, valid only without a reason
};
struct Unit {
    string target;
    vector<string> files, roots;
    vector<Record> records;
    vector<Token> tokens;
    // Populated only by inspect(). Never use cached coordinates for writing.
    vector<Editable> edits; // one per record
    vector<string> unsafeUses; // identities used in aggregate initialization or decomposition
};

// Only the cold path invokes Clang. Both sides use the same C++ runtime.
struct Backend {
    vector<Job> (*commands)(const string& database, const vector<string>& mappings);
    Unit (*analyze)(const Job&, bool captureDiagnostics);
    Unit (*inspect)(const Job&, const vector<SourceBuffer>&);
};

enum class LayoutStatus : char { unoptimized, optimized, factsOnly };

struct Item {
    string_view name, config, path;
    unsigned line;
    LayoutStatus status;
    Size size;
};

// The index, compiler API and terminal exchange UTF-8 paths with '/' separators.
inline std::filesystem::path nativePath(string_view path) {
#ifdef _WIN32
    return std::filesystem::path(std::u8string(path.begin(), path.end()));
#else
    return std::filesystem::path(path);
#endif
}
inline string pathText(const std::filesystem::path& path) {
#ifdef _WIN32
    auto text = path.generic_u8string();
    return {reinterpret_cast<const char*>(text.data()), text.size()};
#else
    return path.native();
#endif
}
} // namespace bytr
