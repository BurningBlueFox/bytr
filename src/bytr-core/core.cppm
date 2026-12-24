module;
#include <cstddef>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

export module bytr.core;
export import bytr.model;

export namespace bytr {
inline constexpr int pad = -1, tail = -2;
struct Run {
    Size begin, end;
    int id;
};
struct Layout {
    Size size = 0, padding = 0;
    vector<int> order; // Field indices in physical order.
    vector<Size> offset; // Indexed by the original field index.
    vector<Run> runs;

    // Runs partition [0, size); even very large arrays are a single field run.
    const Run& at(Size byte) const;
};

// A zero size means an unsupported layout or no smaller reordered candidate.
Layout layout(const Record& r, bool reorder = false);

struct Request {
    string header, buildDir;
    vector<string> flags, maps;
    bool index = false, refresh = false, bypass = false, info = false;
    bool captureDiagnostics = false;
};
struct Match {
    unsigned id;
    string_view field;
};
struct Stale : std::runtime_error { using std::runtime_error::runtime_error; };
// A usable compilation database was found, but the caller must opt in to
// creating the first project index with Request::index.
struct IndexRequired : std::runtime_error {
    string database;
    IndexRequired(const string& path, const string& command)
        : std::runtime_error("No project index. Run " + command), database(path) {}
};

class Index {
    struct Impl;
    std::unique_ptr<Impl> p;
public:
    explicit Index(const Request&, bool rebuild = false);
    ~Index();
    Index& operator=(Index&&) noexcept;
    unsigned size() const;
    Item item(unsigned id) const;
    LayoutStatus layoutStatus(unsigned id) const;
    bool canShrink(unsigned id) const { return layoutStatus(id) == LayoutStatus::unoptimized; }
    string_view target(unsigned id) const;
    const Record& load(unsigned id) const;
    void validateAll() const;
    vector<Match> lookup(string_view name, string_view config) const;
    vector<Match> cursor(const Location&, string_view config) const;
    vector<Match> search(string_view query, string_view config) const;
    unsigned child(unsigned parent, string_view identity) const;
    string report(bool changesOnly = false) const;
    vector<Job> jobs() const;
    string buildDirectory() const;
    void checkSnapshot() const;
};
const Backend& backend();

struct Reorder {
    string config;
    Size before = 0, after = 0;
    vector<string> from, to;
    bool operator==(const Reorder&) const = default;
};
struct Change {
    string path, name, reason; // nonempty reason means skipped
    unsigned line = 0;
    vector<Reorder> variants;
};

struct Plan {
    vector<Change> changes;
    unsigned unchanged = 0;
    bool applied = false;
    std::size_t files() const { return replacements.size(); }
    void apply(const Index& index);

private:
    vector<SourceBuffer> originals, replacements;
    friend Plan planOptimization(const Index&, string_view, std::optional<unsigned>);
};

// Restrict edits to a document or one indexed definition. With neither filter,
// plan the whole project. Always check uses in every build configuration.
Plan planOptimization(const Index&, string_view document = {}, std::optional<unsigned> recordId = {});
} // namespace bytr
