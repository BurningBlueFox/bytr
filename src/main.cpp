#include <algorithm>
#include <charconv>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

import bytr.core;
import bytr.terminal;
import bytr.view;

namespace bytr {
namespace {
namespace fs = std::filesystem;
using std::runtime_error, std::to_string;
constexpr auto compactKeys = R"(Bytr  /  keys
 ↑↓←→    navigate     h       reload
 Enter   inspect      b       back
 / Esc   search       [ ]     change record
 v       SIMD width   c       cache line
 p       page size    o       open in Zed
 r       reorder type Ctrl+R  reorder all
 ?       close help   q       quit)";
constexpr auto keys = R"(Bytr  /  keys

 ↑↓←→       navigate              h           reload saved files
 Enter      inspect nested type   PgUp PgDn   scroll six rows
 b          go back one step      [ ]         previous/next record
 / or Esc   new or last search    o           open definition in Zed
 r          reorder type          Ctrl+R      reorder all files
 ?          toggle help           q           quit

 Cycle block sizes
 v  SIMD 128/256/512 bits     c  cache line 64/128 B
 p  page 4 KiB, 16 KiB or 2 MiB
 Counts show whole objects per aligned block. SIMD uses raw bytes.

 Type to filter. Use ↑↓ to navigate and Enter to inspect. Esc ends typing.
 Use / to start a name with a shortcut letter, such as r or h.

 Review edits with ↑↓ or PgUp/PgDn. Enter applies them. Esc cancels.
 Reordering sorts by decreasing alignment, keeping ties in order.
 Bytr keeps the declared order unless the new layout is smaller.
 Check ABI, initialization order, serialization and locality before editing.)";
constexpr auto help = R"(Bytr  /  compile-time C++ memory layout explorer

  bytr HEADER [--record NAME] [--field MEMBER] [-- FLAGS...]
  bytr index --build-dir build [--map NAME=ARG_SUBSTRING]...
  bytr [NAME | --at FILE:ROW:COLUMN] [--config NAME] [--root DIR] [--build-dir DIR]
  bytr -optimize [--dry-run] [--build-dir DIR | HEADER [-- FLAGS...]]

On first launch, press Enter to index the project and open it.
Coordinates are one-based rows and UTF-8 byte columns in saved files.

--build-dir DIR  read compile_commands.json from DIR
-optimize        rewrite eligible records in place and log results
--dry-run        preview -optimize without writing sources
--plain          print once, no escapes (automatic when redirected)
--list           list matching records and their definition locations
--warm           precompute the index and exit
--watch          keep the index warm until interrupted
--cache-info     show cache state, Clang version and unit counts
--refresh        force analysis, replacing the cached snapshot
--no-cache       bypass layout reads and writes (supply project --build-dir)
--line 64|128    --bits 128|256|512    --page 4096|16384|2097152
--version        print the Bytr version
--help           show usage and shortcuts

)";
unsigned number(string_view s) {
    unsigned n = 0;
    auto [ptr, ec] = std::from_chars(s.data(), s.data() + s.size(), n);
    if (ec != std::errc{} || ptr != s.data() + s.size() || !n) throw runtime_error("Expected a positive integer: " + string(s));
    return n;
}
Location position(const string& s) {
    auto col = s.rfind(':'), row = col ? s.rfind(':', col - 1) : string::npos;
    if (!row || row == string::npos || row == col) throw runtime_error("Use --at FILE:ROW:COLUMN");
    return {pathText(fs::absolute(nativePath(s.substr(0, row))).lexically_normal()),
            number(s.substr(row + 1, col - row - 1)), number(s.substr(col + 1))};
}
struct Options {
    Request req;
    string name, field, config;
    Location at;
    View view;
    bool optimize = false, dryRun = false;
    bool list = false, warm = false, watch = false, plain = false, color = false;

    bool interactive() const {
        return !optimize && !list && !warm && !watch && !req.index && !plain && !color && Terminal::available();
    }
};
Options parse(int argc, char** argv) {
    Options o;
    auto& r = o.req;
    string arg, root, at;
    for (int i = 1; i < argc; ++i) {
        string a = argv[i];
        auto next = [&]() -> string {
            if (++i >= argc) throw runtime_error("Missing value for " + a);
            return argv[i];
        };
        if (a == "--") { while (++i < argc) r.flags.emplace_back(argv[i]); break; }
        if (a == "--help" || a == "-h") { std::cout << help << keys << '\n'; std::exit(0); }
        else if (a == "--version") { std::cout << "bytr " BYTR_APP_VERSION "\n"; std::exit(0); }
        else if (a == "index" && arg.empty()) r.index = true;
        else if (a == "--build-dir") r.buildDir = next();
        else if (a == "--root") root = next();
        else if (a == "--at") at = next();
        else if (a == "--config") o.config = next();
        else if (a == "--map") {
            auto map = next();
            size_t eq = map.find('=');
            if (!eq || eq == string::npos || eq + 1 == map.size()) throw runtime_error("Use --map NAME=ARG_SUBSTRING");
            r.maps.push_back(map);
        }
        else if (a == "--record") o.name = next();
        else if (a == "--field") o.field = next();
        else if (a == "-optimize" || a == "--optimize") o.optimize = true;
        else if (a == "--dry-run") o.dryRun = true;
        else if (a == "--list") o.list = true;
        else if (a == "--plain") o.plain = true;
        else if (a == "--color") o.color = true;
        else if (a == "--warm") o.warm = true;
        else if (a == "--watch") o.watch = true;
        else if (a == "--refresh") r.refresh = true;
        else if (a == "--no-cache") r.bypass = true;
        else if (a == "--cache-info") r.info = true;
        else if (a == "--view") {
            auto v = next();
            if (v != "layout") throw runtime_error("Unknown view: " + v + ". Bytr now shows only the layout.");
        } else if (a == "--bits" || a == "--line" || a == "--page") {
            auto n = number(next());
            if (a == "--bits" && (n == 128 || n == 256 || n == 512)) o.view.bits = n;
            else if (a == "--line" && (n == 64 || n == 128)) o.view.line = n;
            else if (a == "--page" && (n == 4096 || n == 16384 || n == 2097152)) o.view.page = n;
            else throw runtime_error("Unsupported " + a + ": " + to_string(n));
        } else if (arg.empty() && !a.starts_with('-')) arg = a;
        else throw runtime_error("Unexpected argument: " + a + ". See --help.");
    }
    if (!root.empty()) fs::current_path(nativePath(root));
    if (!at.empty()) o.at = position(at);
    if (!arg.empty()) {
        auto path = nativePath(arg);
        std::error_code ec; // Qualified C++ names can be invalid Windows filenames.
        if (fs::is_regular_file(path, ec)) r.header = pathText(fs::absolute(path).lexically_normal());
        else if (!o.name.empty() || !r.flags.empty() || o.watch || o.warm)
            throw runtime_error("No such input file: " + arg);
        else o.name = arg;
    }
    if (!r.flags.empty() && r.header.empty()) throw runtime_error("Provide a header before --");
    if (!at.empty() && (!o.name.empty() || !r.header.empty())) throw runtime_error("Choose --at or a record");
    if (r.bypass && (o.warm || o.watch || r.refresh || r.index)) throw runtime_error("Cannot combine --no-cache with cache management");
    if (o.watch && (o.list || o.warm || r.refresh)) throw runtime_error("Use --watch on its own");
    if (r.index && !r.header.empty()) throw runtime_error("Use index --build-dir DIR for a project");
    if (o.dryRun && !o.optimize) throw runtime_error("Use --dry-run with -optimize");
    if (o.optimize) {
        if (r.index || o.list || o.watch || o.warm || !o.name.empty() || !o.field.empty() || o.at.line || !o.config.empty())
            throw runtime_error("Use -optimize alone for the project or specify a source file");
        if (!r.header.empty() && !r.buildDir.empty())
            throw runtime_error("Choose a standalone file or --build-dir for the project");
        r.index = r.header.empty(); // allow the first run to discover the compilation database
    }
    return o;
}

std::pair<int, int> viewport(Terminal& term) {
    auto [cols, rows] = term.size();
    return {std::min(cols, 160), std::min(rows, 60)};
}

// Keep the first-run prompt and browser on the same terminal screen.
struct Display {
    Frame displayed;

    bool resized(int w, int h) const { return displayed.w != w || displayed.h != h; }
    void draw(Frame next) {
        bool full = resized(next.w, next.h);
        auto content = next.encode(full ? nullptr : &displayed);
        if (!content.empty()) {
            // Build the entire update before writing. Terminals supporting
            // synchronized output present all changed runs together.
            string output = "\033[?2026h";
            if (full) output += "\033[H\033[2J";
            output += content;
            output += "\033[0m\033[?2026l";
            std::cout << output << std::flush;
        }
        displayed = std::move(next);
    }
    void progress(string_view text) {
        std::cout << "\033[H\033[2K › bytr   " << text << std::flush;
        // The temporary banner overwrote the first row outside the frame.
        for (int i = 0; i < displayed.w; ++i) displayed.cells[i].ch.clear();
    }
    bool confirmIndex(Terminal& term, const string& database, bool color) {
        auto path = pathText(nativePath(database).lexically_relative(fs::current_path()));
        if (path.empty()) path = database;
        while (!interrupted()) {
            auto [w, h] = viewport(term);
            if (resized(w, h)) draw(indexPrompt(path, w, h, color, false));
            int key = term.readKey(120);
            if (key == 27 || key == 'q' || key == 'n' || key == 'N' || key == 3 || key == 4) return false;
            if (w >= 44 && h >= 8 && (key == '\r' || key == '\n' || key == 'y' || key == 'Y')) {
                auto busy = indexPrompt(path, w, h, color, true);
                std::cout << busy.encode(&displayed) << "\033[0m" << std::flush;
                displayed = std::move(busy);
                return true;
            }
        }
        return false;
    }
};

struct State {
    View view;
    unsigned id = 0;
    bool picking = false, editing = false, launchQuery = false;
    int row = 0;
    string query;
    vector<Match> matches;

    void groupMatches(const Index& index) {
        // Preserve the search ranking within each group and keep record IDs intact.
        auto rest = std::stable_partition(matches.begin(), matches.end(), [&](Match m) { return index.canShrink(m.id); });
        std::stable_partition(rest, matches.end(), [&](Match m) {
            return index.layoutStatus(m.id) == LayoutStatus::optimized;
        });
        row = 0;
    }
    void search(const Index& index, const Options& opt) {
        if (launchQuery)
            matches = opt.at.line ? index.cursor(opt.at, opt.config) : index.lookup(query, opt.config);
        if (!launchQuery || matches.empty()) matches = index.search(query, opt.config);
        groupMatches(index);
    }
    void focus(unsigned record) {
        auto hit = std::find_if(matches.begin(), matches.end(), [&](Match m) { return m.id == record; });
        if (hit != matches.end()) row = int(hit - matches.begin());
    }
};
class Session {
    Index& index;
    const Options& opt;
    State s;
    vector<State> history;
    Display display;
    bool showHelp = false;
    std::optional<string> reloadError;
    struct Review {
        explicit Review(bool all) : all(all) {}
        Plan plan;
        bool all;
        int scroll = 0;
        string error;
        bool canApply() const { return plan.files() && !plan.applied && error.empty(); }
    };
    std::optional<Review> preview;
    void save() {
        history.push_back(std::move(s));
        s = {};
        s.view = history.back().view;
    }
    void select(Match hit, string_view field = {}) {
        s.id = hit.id;
        auto& fields = index.load(s.id).fields;
        if (field.empty()) field = hit.field;
        auto it = std::find_if(fields.begin(), fields.end(), [&](auto& f) {
            return field.empty() ? f.type == "float" || !f.child.empty() : field == f.name;
        });
        if (it == fields.end() && !field.empty()) throw runtime_error("No member named " + string(field));
        s.view.field = it == fields.end() ? 0 : int(it - fields.begin());
        s.view.shift = 0;
    }
    void filter() {
        s.launchQuery = false;
        s.search(index, opt);
    }
    bool back() {
        if (history.empty()) return !s.picking;
        s = std::move(history.back()); history.pop_back();
        return true;
    }
    void returnToSearch() {
        auto picker = std::find_if(history.rbegin(), history.rend(), [](const State& state) { return state.picking; });
        if (picker != history.rend()) {
            // Skip any nested layouts, restoring the query and selected result.
            auto view = s.view;
            history.erase(picker.base(), history.end());
            back();
            s.view = view;
            return;
        }
        // Direct launches have no saved picker.
        unsigned id = s.id;
        save();
        s.picking = true;
        filter();
        s.focus(id);
    }
    void planEdits(bool all) {
        auto& page = preview.emplace(all);
        try {
            std::optional<unsigned> recordId;
            if (!all) {
                if (s.picking && s.matches.empty()) throw runtime_error("Select a type first.");
                recordId = s.picking ? s.matches[s.row].id : s.id;
            }
            display.progress("Checking edits with Clang…");
            page.plan = planOptimization(index, {}, recordId);
        } catch (const std::exception& e) { page.error = e.what(); }
    }
    std::optional<unsigned> relocated(const Index& next, unsigned id) const {
        auto old = index.item(id);
        auto hits = next.lookup(old.name, old.config);
        std::optional<unsigned> sameFile;
        for (auto hit : hits) {
            auto item = next.item(hit.id);
            if (item.path != old.path) continue;
            if (item.line == old.line) return hit.id;
            if (!sameFile) sameFile = hit.id;
        }
        return sameFile;
    }
    std::optional<State> restore(const State& old, const Index& next) const {
        State updated;
        updated.view = old.view;
        if (old.picking) {
            updated.picking = true;
            updated.editing = old.editing;
            updated.launchQuery = old.launchQuery;
            updated.query = old.query;
            updated.search(next, opt);
            if (!old.matches.empty()) {
                auto id = relocated(next, old.matches[old.row].id);
                if (id) updated.focus(*id);
            }
            return updated;
        }
        auto id = relocated(next, old.id);
        if (!id) return std::nullopt;
        updated.id = *id;
        const auto& before = index.load(old.id).fields;
        const auto& after = next.load(*id).fields;
        updated.view.field = updated.view.shift = 0;
        if (!before.empty()) {
            const auto& name = before[old.view.field].name;
            auto field = std::find_if(after.begin(), after.end(), [&](const Field& f) { return f.name == name; });
            if (field != after.end()) {
                updated.view.field = int(field - after.begin());
                if (field->bitOffset == before[old.view.field].bitOffset) updated.view.shift = old.view.shift;
            }
        }
        return updated;
    }
    enum class ReloadMode { keepSelection, freshSearch };
    void reload(ReloadMode mode) {
        auto request = opt.req;
        request.captureDiagnostics = true;
        Index next(request, true);
        // IDs and match strings belong to one snapshot. Build all replacement
        // state before swapping so a failed parse leaves navigation intact.
        vector<State> restored;
        std::optional<State> current;
        if (mode == ReloadMode::keepSelection) {
            for (const auto& previous : history)
                if (auto state = restore(previous, next)) restored.push_back(std::move(*state));
            current = restore(s, next);
        }
        if (!current) {
            current.emplace();
            current->view = s.view;
            current->picking = true;
            current->search(next, opt);
        }
        index = std::move(next);
        history = std::move(restored);
        s = std::move(*current);
    }
    void reviewKey(int c, int height) {
        auto& page = *preview;
        if (c == 27 || c == 'b') { preview.reset(); return; }
        if (c == down || c == 'j') ++page.scroll;
        if (c == up || c == 'k') --page.scroll;
        if (c == pgup || c == pgdn) page.scroll += (c == pgup ? -1 : 1) * std::max(1, height - 7);
        if ((c == '\r' || c == '\n') && page.canApply()) {
            page.scroll = 0;
            try {
                display.progress("Applying edits and reloading…");
                page.plan.apply(index);
                reload(ReloadMode::freshSearch);
            } catch (const std::exception& e) {
                page.error = page.plan.applied ? "Applied, but reload failed: " + string(e.what()) : e.what();
                return;
            }
            preview.reset();
        }
    }
    bool pickKey(int c) {
        int n = int(s.matches.size());
        if (c == 27 && s.editing) { s.editing = false; return true; }
        if (c == 27 || (!s.editing && c == 'b')) return back();
        if (c == '/' && !s.editing) { s.editing = true; s.query.clear(); filter(); }
        else if (c == down || c == up || (!s.editing && (c == 'j' || c == 'k'))) {
            if (n) s.row = (s.row + n + ((c == down || c == 'j') ? 1 : -1)) % n;
        } else if ((c == '\r' || c == '\n') && n) {
            auto m = s.matches[s.row];
            save(); select(m);
        } else if (c == 'o' && !s.editing && n) openDefinition(index.load(s.matches[s.row].id).def);
        else if (c == 127 || c == 8) {
            if (!s.query.empty()) {
                size_t pos = s.query.size() - 1;
                while (pos && (s.query[pos] & 0xc0) == 0x80) --pos;
                s.query.resize(pos); filter();
            }
        } else if (c >= 32 && c <= 255 && s.query.size() < 1024) {
            s.editing = true; s.query += char(c); filter();
        }
        return true;
    }
public:
    Session(Index& idx, const Options& options, Display screen = {})
        : index(idx), opt(options), display(std::move(screen)) {
        if (!index.size()) throw runtime_error("No named C++ record definitions");
        s.view = opt.view;
        if (opt.at.line) {
            s.matches = index.cursor(opt.at, opt.config);
            if (s.matches.empty()) {
                index.validateAll();
                throw runtime_error("No indexed record at this token. Run bytr index --build-dir build for new files.");
            }
        } else if (!opt.name.empty()) {
            s.matches = index.lookup(opt.name, opt.config);
            if (s.matches.empty() && opt.req.header.empty()) s.matches = index.search(opt.name, opt.config);
            if (s.matches.empty()) { index.validateAll(); throw runtime_error("No record " + opt.name + ". Use --list."); }
        } else if (!opt.req.header.empty()) {
            auto path = pathText(nativePath(opt.req.header).lexically_relative(fs::current_path()));
            unsigned id = 0;
            while (id < index.size() && index.item(id).path != path) ++id;
            s.matches.push_back({id == index.size() ? 0 : id, {}});
        } else {
            s.picking = true;
            filter();
            return;
        }
        if (s.matches.size() == 1) select(s.matches.front(), opt.field);
        else {
            s.picking = true;
            s.query = opt.name;
            s.launchQuery = true;
            s.groupMatches(index);
        }
    }
    Frame frame(int w, int h, bool color) {
        if (w < 44 || h < 8) return message("Resize to 44 x 8 or use --plain", w, h, color);
        if (preview) return review(preview->plan, preview->all, preview->error, preview->scroll, w, h, color);
        if (showHelp) return message(w >= 76 && h >= 21 ? keys : compactKeys, w, h, color);
        if (!s.picking) return render(index.load(s.id), index.item(s.id).config, index.target(s.id), s.view, w, h, color);
        int n = int(s.matches.size()), rows = pickerRows(h);
        int start = std::clamp(s.row - rows / 2, 0, std::max(0, n - rows));
        vector<Item> visible;
        for (int i = start; i < std::min(n, start + rows); ++i) {
            auto id = s.matches[i].id;
            index.target(id);
            visible.push_back(index.item(id));
        }
        return picker(s.query, visible, s.row - start, n, n ? &index.load(s.matches[s.row].id) : nullptr, w, h, color, s.editing);
    }
    void draw(int w, int h, bool color, bool dirty) {
        if (!dirty && !display.resized(w, h)) return;
        auto next = frame(w, h, color);
        if (reloadError && w >= 44 && h >= 8) next.reloadStatus(*reloadError);
        display.draw(std::move(next));
    }
    bool navigation(int c) const {
        // Review scrolling clamps its position at paint time.
        if (preview) return false;
        return (c >= up && c <= pgdn) || (!s.editing && (c == 'j' || c == 'k' || c == 'l'));
    }
    int button(int x, int y, int w, int h) const {
        if (showHelp || s.editing || y != h - 1 || w < 44 || h < 8) return -1;
        return buttonAt(x, w, preview.has_value(), preview && preview->canApply());
    }
    int wheel(int event) const {
        if (s.picking && !preview) return -1;
        return event == wheelUp ? up : down;
    }
    bool key(int c, int w, int h) {
        if (c == 3 || c == 4 || (c == 'q' && !s.editing)) return false;
        if (w < 44 || h < 8) return true;
        reloadError.reset();
        if (preview) { reviewKey(c, h); return true; }
        if (c == '?' && !s.editing) { showHelp = !showHelp; return true; }
        if (showHelp) { showHelp = false; return true; }
        if (c == 'h' && !s.editing) {
            display.progress("Reloading…");
            try { reload(ReloadMode::keepSelection); reloadError.emplace(); }
            catch (const std::exception& e) { reloadError = e.what(); }
            return true;
        }
        if (!s.editing && (c == reorderTypeKey || c == reorderAllKey)) {
            planEdits(c == reorderAllKey);
            return true;
        }
        if (s.picking) return pickKey(c);
        if (c == 27) { returnToSearch(); return true; }
        if (c == 'b') return back();
        if (c == '/') { save(); s.picking = s.editing = true; filter(); return true; }
        const auto& r = index.load(s.id);
        auto& v = s.view;
        int n = int(r.fields.size());
        if (c == 'o') openDefinition(n && !r.fields[v.field].def.file.empty() ? r.fields[v.field].def : r.def);
        if (n && (c == up || c == down || c == 'j' || c == 'k')) {
            v.field = (v.field + n + (c == down || c == 'j' ? 1 : -1)) % n;
            v.shift = 0;
        }
        if (n && r.size > 0 && (c == left || c == right || c == 'l' || c == pgup || c == pgdn)) {
            int delta = c == left || c == pgup ? -1 : 1;
            Size row = r.fields[v.field].bitOffset / 64;
            auto next = Size(v.shift) + delta * (c == pgup || c == pgdn ? 6 : 1);
            v.shift = int(std::clamp<Size>(next, std::max<Size>(-row, INT32_MIN), std::min<Size>(INT32_MAX, (r.size-1)/8-row)));
        }
        if (c == 'c') v.line = v.line == 64 ? 128 : 64;
        if (c == 'v') v.bits = v.bits == 512 ? 128 : v.bits * 2;
        if (c == 'p') v.page = v.page == 4096 ? 16384 : v.page == 16384 ? 2097152 : 4096;
        if (n && (c == '\r' || c == '\n')) {
            auto id = index.child(s.id, r.fields[v.field].child);
            if (id != s.id) { save(); select({id, {}}); }
        }
        if (c == '[' || c == ']') {
            unsigned id = s.id;
            do { id = (id + (c == ']' ? 1 : index.size() - 1)) % index.size(); }
            while (id != s.id && !opt.config.empty() && index.item(id).config != opt.config);
            select({id, {}});
        }
        return true;
    }
};
void interactive(Session& ui, Terminal& term, bool color) {
    bool dirty = true;
    while (!interrupted()) {
        auto [w, h] = viewport(term);
        ui.draw(w, h, color, dirty);
        dirty = false;
        // Drain short bursts of queued navigation without waiting for more
        // input or starving the display during continuous scrolling.
        for (int i = 0; i < 16 && !interrupted(); ++i) {
            int key = term.readKey(i ? 0 : 120);
            if (key == click) key = ui.button(term.mouseX, term.mouseY, w, h);
            if (key == wheelUp || key == wheelDown) key = ui.wheel(key);
            if (key < 0) break;
            if (!ui.key(key, w, h)) return;
            dirty = true;
            if (!ui.navigation(key)) break;
        }
    }
}

void browse(const Options& o, bool retry) {
    Display display;
    std::optional<Terminal> term;
    std::optional<Index> opened;
    auto* termName = std::getenv("TERM");
    bool color = !std::getenv("NO_COLOR") && (!termName || string_view(termName) != "dumb");
    try {
        opened.emplace(o.req, retry);
    } catch (const IndexRequired& missing) {
        if (!display.confirmIndex(term.emplace(), missing.database, color)) return;
        // Opt in for this open only. Keep the original query and launch mode.
        auto request = o.req;
        request.buildDir = pathText(nativePath(missing.database).parent_path());
        request.index = true;
        request.captureDiagnostics = true;
        opened.emplace(request, retry);
    }
    Session ui(*opened, o, std::move(display));
    // On first launch the prompt is already on screen. Keep the cache
    // report in the shell, outside the interactive frames.
    string deferredReport;
    if (o.req.info) {
        if (term) deferredReport = opened->report();
        else std::cerr << opened->report();
    }
    if (!term) term.emplace();
    interactive(ui, *term, color);
    term.reset();
    if (!deferredReport.empty()) std::cerr << deferredReport;
}

void optimize(Index& index, const Options& o) {
    auto plan = planOptimization(index, o.req.header);
    if (!o.dryRun) plan.apply(index);
    auto fields = [](const vector<string>& names) {
        string result;
        for (auto& name : names) {
            if (!result.empty()) result += ", ";
            result += name;
        }
        return result;
    };
    unsigned changed = 0, skipped = 0;
    for (auto& change : plan.changes) {
        std::cout << change.path << ":" << change.line << "  " << change.name;
        if (!change.reason.empty()) {
            std::cout << "  skipped (" << change.reason << ")\n";
            ++skipped;
            continue;
        }
        ++changed;
        std::cout << (plan.applied ? "  reordered" : "  would reorder");
        for (auto& v : change.variants) {
            if (change.variants.size() > 1) std::cout << "\n  " << v.config;
            std::cout << "  " << v.before << " B → " << v.after << " B  (saves " << v.before - v.after << " B)\n"
                      << "  " << fields(v.from) << " → " << fields(v.to);
        }
        std::cout << '\n';
    }
    std::cout << (o.dryRun ? "Preview" : "Applied") << "  " << changed << (changed == 1 ? " record" : " records")
              << " in " << plan.files() << (plan.files() == 1 ? " file" : " files")
              << ", " << plan.unchanged << " unchanged, " << skipped << " skipped\n";
    if (changed) std::cout << "Review ABI, initialization order and serialization before shipping.\n";
}
void run(const Options& o, bool retry) {
    if (o.interactive()) return browse(o, retry);
    Index index(o.req, retry);
    if (o.optimize) {
        index.validateAll();
        if (o.req.info) std::cerr << index.report();
        optimize(index, o);
        return;
    }
    if (o.warm || o.watch || o.req.index || o.list) index.validateAll();
    if (o.warm || o.watch || o.req.index) {
        if (!o.name.empty() && index.lookup(o.name, o.config).empty()) throw runtime_error("No record " + o.name);
        std::cerr << index.report(o.watch && !o.req.info);
        return;
    }
    if (o.list) {
        if (o.req.info) std::cerr << index.report();
        vector<Match> hits;
        if (!o.name.empty()) hits = index.search(o.name, o.config);
        else for (unsigned id = 0; id < index.size(); ++id) hits.push_back({id, {}});
        string out;
        for (auto m : hits) {
            auto row = index.item(m.id);
            if (!o.config.empty() && row.config != o.config) continue;
            out += string(row.name) + "  " + (row.size < 0 ? "?" : to_string(row.size)) + " B  align ";
            auto& r = index.load(m.id);
            out += (r.align < 0 ? "?" : to_string(r.align)) + "  " + string(row.config) + "  " + string(row.path) + ":" +
                   to_string(row.line) + "  " + string(index.target(m.id)) + (r.reason.empty() ? "" : "  " + r.reason) + "\n";
        }
        std::cout << out;
        return;
    }
    Session ui(index, o);
    if (o.req.info) std::cerr << index.report();
    std::cout << ui.frame(108, 24, o.color && !o.plain).encode() << (o.color && !o.plain ? "\033[0m" : "") << '\n';
}
void launch(const Options& o) {
    try { run(o, false); }
    catch (const Stale&) { run(o, true); }
}
} // namespace
} // namespace bytr

int main(int argc, char** argv) {
    using namespace bytr;
    try {
        initializeOutput();
        auto options = parse(argc, argv);
        if (!options.watch) { launch(options); return 0; }
        handleInterrupts();
        string last;
        while (!interrupted()) {
            try {
                launch(options);
                last.clear();
            } catch (const std::exception& e) {
                if (last != e.what()) std::cerr << "bytr: " << e.what() << '\n';
                last = e.what();
            }
            waitForWatchPoll();
        }
    } catch (const std::exception& e) {
        std::cerr << "bytr: " << e.what() << '\n';
        return 1;
    }
}
