module;
#include <algorithm>
#include <array>
#include <clocale>
#include <cstdlib>
#include <cwchar>
#include <span>
#include <string>
#include <string_view>
#include <vector>
#ifdef _WIN32
#include <llvm/ADT/StringRef.h>
#include <llvm/Support/Unicode.h>
#endif

module bytr.view;

namespace bytr {
namespace {
using std::clamp, std::max, std::min, std::to_string;

// Source locations count bytes. Terminal clipping instead uses display cells.
// Never forward control sequences (including malformed UTF-8) from a path.
int widthOf(string_view s, size_t& bytes) {
    unsigned char c = s.front();
    bytes = 1;
    if (c < 128) return c >= 32 && c != 127 ? 1 : -1;
#ifdef _WIN32
    // Windows lacks wcwidth. LLVM's Unicode tables handle supplementary
    // characters as well as non-printing and double-width characters.
    size_t n = c < 0xe0 ? 2 : c < 0xf0 ? 3 : 4;
    if (s.size() < n) return -1;
    int width = llvm::sys::unicode::columnWidthUTF8(llvm::StringRef(s.data(), n));
    if (width >= 0) bytes = n;
    return width;
#else
    static const auto locale = [] {
        std::setlocale(LC_CTYPE, "");
        if (MB_CUR_MAX == 1 && !std::setlocale(LC_CTYPE, "C.UTF-8")) std::setlocale(LC_CTYPE, "UTF-8");
        return MB_CUR_MAX;
    }();
    (void)locale;
    std::mbstate_t state{};
    wchar_t wc;
    size_t n = std::mbrtowc(&wc, s.data(), s.size(), &state);
    if (n == 0 || n > s.size()) return -1;
    bytes = n;
    return ::wcwidth(wc);
#endif
}
string clean(string_view text) {
    string out;
    while (!text.empty()) {
        size_t n;
        if (widthOf(text, n) > 0) out += text.substr(0, n);
        else out += '?';
        text.remove_prefix(n);
    }
    return out;
}
string label(string_view text) { return text.empty() ? "?" : clean(text); }
string number(Size n) { return n < 0 ? "?" : to_string(n); }
string bytes(Size n) { return number(n) + " B"; }
string offset(Size n) { return n < 10 ? "+0" + to_string(n) : "+" + to_string(n); }
string location(string_view path, unsigned lineNo, unsigned column = 0) {
    string s = label(path);
    if (lineNo) s += ":" + to_string(lineNo);
    if (column) s += ":" + to_string(column);
    return s;
}
string location(const Location& l) { return location(l.file, l.line, l.column); }
string stats(const Record& r, const Layout& l) {
    string s = bytes(l.size ? l.size : r.size) + "  ·  align " + number(r.align);
    if (l.size) s += l.padding ? "  ·  " + bytes(l.padding) + " padding" : "  ·  no padding";
    return s;
}

int cols(string_view s) {
    int w = 0;
    while (!s.empty()) {
        size_t n;
        w += max(1, widthOf(s, n));
        s.remove_prefix(n);
    }
    return w;
}
string fit(string_view s, int w, bool suffix = false) {
    if (w <= 0) return {};
    int n = cols(s);
    if (n <= w) return string(s);
    auto rest = s;
    for (int i = suffix ? n - w + 1 : w - 1; i > 0;) {
        size_t bytes;
        int cells = max(1, widthOf(rest, bytes));
        if (!suffix && cells > i) break;
        rest.remove_prefix(bytes);
        i -= cells;
    }
    return suffix ? "…" + string(rest) : string(s.substr(0, s.size() - rest.size())) + "…";
}

struct Screen : Frame {
    const Theme& theme;
    Screen(int w, int h, bool color, const Theme& theme)
        : Frame{w, h, color, vector<Cell>(size_t(w) * h, {" ", theme.text, theme.background})}, theme(theme) {}

    void fill(int x, int y, int n, int back) { fill(x, y, n, back, " ", theme.text); }
    void fill(int x, int y, int n, int back, string_view ch, int fg) {
        if (y < 0 || y >= h) return;
        for (int i = max(0, x); i < min(w, x + n); ++i)
            cells[y * w + i] = {string(ch), fg, back};
    }
    int put(int x, int y, string_view text, int fg, bool bold = false) {
        if (y < 0 || y >= h) return x;
        while (!text.empty() && x < w) {
            size_t n;
            int step = max(1, widthOf(text, n));
            if (x >= 0 && x + step <= w) {
                Cell& c = cells[y * w + x];
                c.ch = text.substr(0, n);
                c.fg = fg;
                c.bold = bold;
                if (step == 2) cells[y * w + x + 1].ch.clear();
            }
            text.remove_prefix(n);
            x += step;
        }
        return x;
    }
    void center(int x, int y, int n, string_view text, int fg, bool bold = false) {
        auto s = fit(text, n);
        put(x + (n - cols(s)) / 2, y, s, fg, bold);
    }
    void pair(int x, int y, int n, string_view title, string_view value, int fg, int val) {
        auto l = fit(title, min(cols(title), max(n / 3, n - cols(value) - 2)));
        auto r = fit(value, n - cols(l) - 1);
        put(x, y, l, fg, true);
        put(x + n - cols(r), y, r, val);
    }
    void rule(int y) { fill(1, y, w - 2, theme.background, "─", theme.divider); }
};

void brand(Screen& s) {
    s.put(1, 0, "›", s.theme.primary, true);
    s.put(3, 0, "bytr", s.theme.text, true);
    s.rule(1);
}
void header(Screen& s, const Record& r, string_view config, string_view target) {
    brand(s);
    string tag = fit(label(config), s.w / 4);
    int right = s.w - 3 - cols(tag);
    s.fill(right, 0, cols(tag) + 2, s.theme.panel);
    s.put(right + 1, 0, tag, s.theme.config, true);
    string triple = label(target);
    string name = label(r.name);
    if (right - cols(triple) < 12 + min(24, cols(name))) triple = triple.substr(0, triple.find('-'));
    if (right - cols(triple) >= 12 + min(20, cols(name))) {
        right -= cols(triple) + 2;
        s.put(right, 0, triple, s.theme.muted);
    }
    s.put(8, 0, fit(name, right - 10), s.theme.accent, true);
}

struct Button {
    int x, key;
    string_view text;
    int color;
    int inset = 1;
    int end() const { return x + cols(text) + 2 * inset; }
};

// Painting and mouse hit testing share the same rectangles.
std::array<Button, 3> buttons(int width, bool reviewing, bool canApply, const Theme& theme) {
    const Button none{0, -1, "", theme.muted};
    if (reviewing) {
        if (!canApply) return {{{1, 27, "[Esc] Back", theme.accent}, none, none}};
        return {{{1, '\r', "[Enter] Apply", theme.primary}, {17, 27, "[Esc] Cancel", theme.secondary}, none}};
    }
    bool small = width < 48, compact = width < 80;
    int inset = width >= 85 ? 1 : 0;
    Button type{1, reorderTypeKey, small ? "r Type" : compact ? "[r] Type" : "[r] Reorder type", theme.primary, inset};
    Button all{type.end() + 1, reorderAllKey, small ? "Ctrl+R All" : compact ? "[Ctrl+R] All" : "[Ctrl+R] Reorder all",
               theme.accent, inset};
    Button reload{all.end() + 1, 'h', small ? "h Reload" : "[h] Reload", theme.config, inset};
    return {{type, all, reload}};
}

int drawButtons(Screen& s, bool reviewing, bool canApply) {
    int end = 0;
    for (const auto& b : buttons(s.w, reviewing, canApply, s.theme)) {
        if (b.key < 0) continue;
        s.fill(b.x, s.h - 1, b.end() - b.x, s.theme.panel);
        s.put(b.x + b.inset, s.h - 1, b.text, b.color, true);
        end = b.end();
    }
    return end;
}

void shortcuts(Screen& s, bool picking = false) {
    int y = s.h - 1;
    auto hint = [&](int x, string_view key, string_view action) {
        int next = s.put(x, y, key, s.theme.primary, true);
        return s.put(next + 1, y, action, s.theme.secondary) + 3;
    };
    int x = drawButtons(s, false, false) + 1;
    x = hint(x, picking ? "↑↓" : "↑↓←→", "navigate");
    int right = s.w - 15;
    if (picking) {
        if (right - x >= 14) hint(x, "Enter", "inspect");
    } else {
        if (right - x >= 12) x = hint(x, "Esc", "search");
        if (right - x >= 8) hint(x, "o", "open");
    }
    if (s.w >= 64) hint(right, "?", "help");
    if (s.w >= 56) hint(s.w - 7, "q", "quit");
}

int gutter(Size size) { return max(6, cols(offset(size - 1)) + 3); }
Size rows(Size size) { return 1 + (size - 1) / 8; }
Size firstRow(Size count, int shown, Size selected, int shift = 0) {
    Size limit = max<Size>(0, count - shown);
    Size first = clamp<Size>(selected - shown / 2, 0, limit);
    return clamp<Size>(first + shift, 0, limit);
}
void ruler(Screen& s, int y, int x) {
    int w = s.w - x - 1;
    for (int i = 0; i < 8; ++i) {
        int left = i * w / 8;
        s.center(x + left, y, (i + 1) * w / 8 - left, "+" + to_string(i), s.theme.muted);
    }
}

// Clip the object's field and padding runs to the visible eight bytes.
void byteRow(Screen& s, int x, int y, int w, const Record& r, const Layout& l,
             Size start, Size count, int selected) {
    for (Size i = 0; i < count;) {
        const Run& run = l.at(start + i);
        Size len = min(count - i, run.end - (start + i));
        int left = x + int(i * w / 8), n = x + int((i + len) * w / 8) - left;
        i += len;
        if (n < 1) continue;
        if (n >= 4) --n;
        bool hole = run.id < 0, active = !hole && run.id == selected;
        string name;
        if (hole) {
            s.fill(left, y, n, s.theme.panel, run.id == pad ? "╱" : "╲", s.theme.padding);
            name = run.id == pad ? "pad" : "tail pad";
            if (cols(name) + 2 > n) name = run.id == tail && n >= 6 ? "tail" : "";
        } else {
            s.fill(left, y, n, s.theme.field(run.id), s.color ? " " : "─", s.theme.fieldText);
            name = label(r.fields[run.id].name);
        }
        if (name.empty()) continue;
        bool mark = active && n >= 3;
        int space = n - 2 * mark;
        if (run.end - run.begin > 1) {
            string full = name + " " + bytes(run.end - run.begin);
            if (cols(full) + 2 * hole <= space) name = full;
        }
        if (space <= 3 && !hole && cols(name) > space && name.size() == size_t(cols(name))) name.resize(space);
        if (cols(name) + 2 <= space && (!hole || cols(name) + 4 <= space)) name = " " + name + " ";
        if (mark) {
            s.put(left, y, "[", s.theme.fieldText, true);
            s.put(left + n - 1, y, "]", s.theme.fieldText, true);
        }
        s.center(left + mark, y, space, name, hole ? s.theme.text : s.theme.fieldText, true);
    }
}

void mapRows(Screen& s, const Record& r, const Layout& l, int y, int x, int n, int step,
             Size first = 0, int selected = -1) {
    for (int i = 0; i < n; ++i, y += step) {
        Size start = 8 * (first + i);
        string off = offset(start);
        s.put(x - 2 - cols(off), y, off, s.theme.secondary);
        byteRow(s, x, y, s.w - x - 1, r, l, start, min<Size>(8, l.size - start), selected);
    }
}

string reason(const Record& r) {
    if (!r.reason.empty()) return clean(r.reason);
    return r.fields.empty() ? "No fields" : "Incomplete or nonordinary layout";
}
void facts(Screen& s, const Record& r, int id, int y, int end) {
    if (y >= end) return;
    s.put(1, y++, fit("Verified facts only  ·  " + reason(r), s.w - 2), s.theme.warning, true);
    int n = min(int(r.fields.size()), end - y);
    int first = int(firstRow(r.fields.size(), n, id));
    for (int i = first; i < first + n; ++i, ++y) {
        const Field& f = r.fields[i];
        bool bits = f.bitWidth >= 0 || (f.bitOffset >= 0 && f.bitOffset % 8);
        string at = f.bitOffset < 0 ? "?" : "+" + to_string(bits ? f.bitOffset : f.bitOffset / 8);
        at += bits ? " bits" : " B";
        if (f.bitWidth >= 0) at += " · width " + number(f.bitWidth) + " bits";
        at = "offset " + at + (bits ? " · type " : " · size ") + bytes(f.size) + " · align " + number(f.align);
        if (i == id) {
            s.fill(1, y, s.w - 2, s.theme.panel);
            s.put(1, y, "›", s.theme.field(i), true);
        }
        s.pair(3, y, s.w - 4, label(f.name) + " : " + label(f.type), at, s.theme.field(i), s.theme.secondary);
    }
}

// One row per layout. A known sizeof is enough for declared capacity even
// when the record can't be reordered (e.g. a union).
void capacities(Screen& s, const View& v, int y, Size declared, Size reordered = 0) {
    bool compact = s.w < 68;
    int first = compact ? 10 : 16;
    // Give the longer cache-line heading a little extra space.
    int side = (s.w - 1 - first) / 3 - (compact ? 0 : 1);
    int edges[] = {first, first + side, s.w - 1 - side, s.w - 1};
    s.put(1, y, compact ? "Objects" : "Whole objects", s.theme.accent, true);
    s.put(1, y + 1, "Declared", s.theme.text);
    if (reordered) s.put(1, y + 2, "Reordered", s.theme.primary, true);

    auto column = [&](int i, string_view key, const string& title, Size capacity) {
        int x = edges[i], w = edges[i + 1] - x - 1;
        for (int row = 0; row < (reordered ? 3 : 2); ++row) s.put(x, y + row, "│", s.theme.divider);
        if (s.w >= 80) {
            int left = x + 1 + (w - cols(title) - 4) / 2;
            s.put(left, y, "[" + string(key) + "]", s.theme.accent, true);
            s.put(left + 4, y, title, s.theme.secondary);
        } else s.center(x + 1, y, w, title, s.theme.secondary);
        s.center(x + 1, y + 1, w, number(capacity / declared), s.theme.text);
        if (reordered) s.center(x + 1, y + 2, w, number(capacity / reordered), s.theme.primary, true);
    };
    bool mib = v.page >= 1024 * 1024;
    int pageSize = v.page / (mib ? 1024 * 1024 : 1024);
    column(0, "v", "SIMD " + to_string(v.bits) + (compact ? "b" : " bits"), v.bits / 8);
    column(1, "c", compact ? "Cache " + to_string(v.line) + "B" : "Cache line " + bytes(v.line), v.line);
    column(2, "p", "Page " + to_string(pageSize) + (compact ? "" : " ") + (mib ? "MiB" : "KiB"), v.page);
}

struct Inspector {
    Screen& s;
    const Record& r;
    const View& v;
    const Layout &a, &b;
    int id;

    void selection(int y) const {
        const Field& f = r.fields[id];
        string save = "saves " + bytes(a.size - b.size);
        string move = "+" + to_string(a.offset[id]) + " → +" + to_string(b.offset[id]);
        if (s.w >= 60) move = "offset " + move;
        string sep = s.w >= 60 ? "  │  " : " │ ";
        string detail = sep + bytes(f.size) + sep + move;
        int room = s.w - 6 - cols(detail);
        bool showSave = room >= cols(save) + 12;
        if (showSave) room -= cols(save) + 2;
        string name = fit(label(f.name), max(1, room * 2 / 3));
        string type = fit(label(f.type), room - cols(name) - 1);

        s.fill(1, y, s.w - 2, s.theme.panel);
        s.put(1, y, "›", s.theme.field(id), true);
        int x = s.put(3, y, type, s.theme.secondary);
        x = s.put(x + 1, y, name, s.theme.field(id), true);
        s.put(x, y, fit(detail, s.w - x - 1), s.theme.text);
        if (showSave) s.put(s.w - cols(save) - 2, y, save, s.theme.primary, true);
    }
    int map(const Layout& l, int y, int n, int step, bool second) const {
        Size start = firstRow(rows(l.size), n, l.offset[id] / 8, v.shift);
        string title = second ? "Reordered" : "Declared";
        if (n < rows(l.size)) {
            title += s.w < 60 ? "  " : "  rows ";
            title += to_string(start + 1) + "–" + to_string(start + n) + "/" + to_string(rows(l.size));
        }
        string summary = stats(r, l);
        if (cols(title) + cols(summary) > s.w - 4)
            summary = bytes(l.size) + " · " + bytes(l.padding) + " pad";
        s.pair(1, y, s.w - 2, title, summary, second ? s.theme.primary : s.theme.text,
               second ? s.theme.primary : s.theme.secondary);
        if (!b.size) {
            const auto& f = r.fields[id];
            string member = label(f.type) + " " + label(f.name) + "  +" + to_string(l.offset[id]);
            if (cols(title) + cols(member) + cols(summary) <= s.w - 8)
                s.put(4 + cols(title), y, member, s.theme.field(id));
        }
        ++y;
        int x = gutter(a.size);
        if (!second && s.h > 8) ruler(s, y++, x);
        mapRows(s, r, l, y, x, n, step, start, id);
        return y + (n - 1) * step + 1;
    }
    void optimized(int footer) const {
        // Reserve the status and a single capacity row with its headings.
        int end = footer - 3;
        int room = end - 3 - (s.h > 8);
        int n = int(min<Size>(rows(a.size), room));
        int step = room >= 2 * n + 1 ? 2 : 1;
        int top = 2 + (room - (n - 1) * step >= 6);
        int y = map(a, top, n, step, false);
        int gap = min(3, (end - y) / 2);
        s.center(1, y + gap, s.w - 2, "Already optimized", s.theme.primary, true);
        capacities(s, v, y + 2 * gap + 1, a.size);
    }
    int maps(int end) const {
        int room = end - 5; // two titles and the shared ruler
        int na = int(min<Size>(rows(a.size), max<Size>((room + 1) / 2, room - rows(b.size))));
        int nb = int(min<Size>(rows(b.size), room - na));
        int spare = room - na - nb;
        int step = spare >= na + nb - 1 ? 2 : 1;
        spare -= (step - 1) * (na + nb - 2);
        int y = map(a, 2 + (spare >= 4), na, step, false);
        return map(b, y + min(spare, 2), nb, step, true);
    }
};

} // namespace

void Frame::reloadStatus(string_view error, const Theme& theme) {
    if (h < 2) return;
    Screen line(w, 1, color, theme);
    line.rule(0);
    if (error.empty()) line.put(2, 0, " Reloaded ", theme.primary, true);
    else {
        int x = line.put(2, 0, " Reload failed · ", theme.warning, true);
        line.put(x, 0, fit(clean(error), w - x - 2, true) + " ", theme.text);
    }
    std::move(line.cells.begin(), line.cells.end(), cells.begin() + w);
}

string Frame::encode(const Frame* previous) const {
    auto rgb = [](int c) {
        return to_string(c >> 16) + ";" + to_string((c >> 8) & 255) + ";" + to_string(c & 255);
    };
    string out;
    const Cell* last = nullptr;
    for (int y = 0; y < h; ++y) {
        if (!previous && y) out += '\n';
        int end = w;
        if (!previous && !color) while (end && cells[y * w + end - 1].ch == " ") --end;
        bool position = previous != nullptr;
        for (int x = 0; x < end; ++x) {
            const auto& c = cells[y * w + x];
            if (c.ch.empty()) continue; // second cell of a wide character
            if (previous) {
                const auto& old = previous->cells[y * w + x];
                if (c.ch == old.ch && (!color || c.sameStyle(old))) {
                    position = true;
                    continue;
                }
                if (position) out += "\033[" + to_string(y + 1) + ";" + to_string(x + 1) + "H";
                position = false;
            }
            if (color && (!last || !c.sameStyle(*last))) {
                out += "\033[38;2;" + rgb(c.fg);
                // Restore the terminal background after a colored field or selection.
                out += c.back == Theme::terminalBackground ? ";49" : ";48;2;" + rgb(c.back);
                out += c.bold ? ";1m" : ";22m";
                last = &c;
            }
            out += c.ch;
        }
    }
    while (!out.empty() && out.back() == '\n') out.pop_back();
    return out;
}

Frame message(string_view text, int width, int height, bool color, const Theme& theme) {
    Screen s(width, height, color, theme);
    for (int y = 0; y < height && !text.empty(); ++y) {
        auto end = text.find('\n');
        s.put(0, y, text.substr(0, end), theme.text);
        if (end == string_view::npos) break;
        text.remove_prefix(end + 1);
    }
    return s;
}

Frame indexPrompt(string_view database, int width, int height, bool color, bool indexing, const Theme& theme) {
    if (width < 44 || height < 8) return message("Resize to 44 x 8", width, height, color, theme);
    Screen s(width, height, color, theme);
    brand(s);
    int y = height / 2;
    s.center(1, y - 2, width - 2, indexing ? "Indexing project…" : "Index this project?", theme.text, true);
    s.center(1, y, width - 2, fit(clean(database), width - 2, true), theme.accent);
    if (!indexing) s.center(1, y + 2, width - 2, "Enter  Index and open    Esc  Cancel", theme.primary, true);
    return s;
}

int buttonAt(int x, int width, bool reviewing, bool canApply) {
    for (const auto& b : buttons(width, reviewing, canApply, defaultTheme))
        if (x >= b.x && x < b.end()) return b.key;
    return -1;
}

Frame render(const Record& r, string_view config, string_view target, const View& v, int width, int height, bool color,
             const Theme& theme) {
    if (width <= 0 || height <= 0) return {};
    Screen s(width, height, color, theme);
    header(s, r, config, target);
    shortcuts(s);
    int footer = height - 1;
    if (height >= 16) s.rule(--footer);
    int id = clamp(v.field, 0, max(0, int(r.fields.size()) - 1));
    auto a = layout(r);
    if (!a.size) {
        s.pair(1, 2, width - 2, "Declared", stats(r, a), theme.text, theme.secondary);
        if (r.size > 0 && height >= 8) {
            footer -= 2;
            capacities(s, v, footer, r.size);
            if (height >= 16) s.rule(--footer);
        }
        const Location& loc = !r.fields.empty() && !r.fields[id].def.file.empty() ? r.fields[id].def : r.def;
        if (footer >= 6) s.put(1, --footer, fit(location(loc), width - 2, true), theme.muted);
        facts(s, r, r.fields.empty() ? -1 : id, 3, footer);
        return s;
    }

    auto b = layout(r, true);
    Inspector ui{s, r, v, a, b, id};
    if (!b.size) {
        ui.optimized(footer);
        return s;
    }
    // Reserve the field strip and the three capacity rows before sizing the maps.
    int beforeField = height >= 23, afterField = height >= 19;
    int end = footer - 4 - beforeField - afterField;
    int field = 3;
    if (end >= 7) {
        field = ui.maps(end) + beforeField;
    } else {
        s.pair(1, 2, width - 2, "Declared " + bytes(a.size), "Reordered " + bytes(b.size), theme.text, theme.primary);
    }
    ui.selection(field);
    capacities(s, v, field + 1 + afterField, a.size, b.size);
    return s;
}

int pickerRows(int height) {
    int room = max(8, height) - 8;
    return max(1, room - min(6, room / 2));
}

Frame picker(string_view query, std::span<const Item> visible, int selected, int total,
             const Record* preview, int width, int height, bool color, bool editing, const Theme& theme) {
    if (width <= 0 || height <= 0) return {};
    Screen s(width, height, color, theme);
    brand(s);
    s.put(8, 0, "/", theme.muted);
    string matches = to_string(total) + (total == 1 ? " match" : " matches");
    int q = s.put(10, 0, fit(clean(query), width - cols(matches) - 14, true), theme.text, true);
    if (editing) s.put(q, 0, "▏", theme.primary, true);
    else if (query.empty()) s.put(q, 0, "Search", theme.muted);
    s.put(width - 1 - cols(matches), 0, matches, theme.secondary);
    int n = min(pickerRows(height), int(visible.size()));
    int first = int(firstRow(visible.size(), n, selected));
    int config = 3 + width / 3, size = config + max(7, width / 7), path = size + 8;
    // Very short windows share the first group label with the column headings.
    bool compact = height < 12 && n;
    if (!compact) s.put(3, 2, "TYPE", theme.muted);
    s.put(config, 2, "CONFIG", theme.muted);
    s.put(size, 2, "SIZE", theme.muted);
    s.put(path, 2, "DEFINITION", theme.muted);
    int y = 3;
    for (int i = 0; i < n; ++i, ++y) {
        const Item& item = visible[first + i];
        bool unoptimized = item.status == LayoutStatus::unoptimized;
        if (!i || visible[first + i - 1].status != item.status) {
            bool optimized = item.status == LayoutStatus::optimized;
            string_view title = unoptimized ? "Unoptimized" : optimized ? "Optimized" : "Facts only";
            int tint = unoptimized ? theme.unoptimized : optimized ? theme.primary : theme.muted;
            if (compact && !i) s.put(3, 2, title, tint, true);
            else {
                int x = s.put(3, y, title, tint, true) + 1;
                s.fill(x, y++, width - x - 3, theme.background, "─", theme.divider);
            }
        }
        bool on = first + i == selected;
        if (on) {
            s.fill(1, y, width - 2, theme.panel);
            s.put(1, y, "›", theme.primary, true);
        }

        int nameColor = unoptimized ? theme.unoptimized : on ? theme.accent : theme.secondary;
        s.put(3, y, fit(label(item.name), config - 4), nameColor, on);
        s.put(config, y, fit(label(item.config), size - config - 1), on ? theme.text : theme.secondary, on);
        s.put(size, y, fit(bytes(item.size), path - size - 1), on ? theme.text : theme.secondary, on);
        s.put(path, y, fit(location(item.path, item.line), width - path - 1, true), on ? theme.text : theme.secondary);
    }
    if (!n) s.put(3, y++, "No matches", theme.secondary);
    int end = height - 2;
    if (preview && y + 1 < end) {
        s.rule(y++);
        auto l = layout(*preview);
        s.pair(1, y++, width - 2, label(preview->name), stats(*preview, l), theme.text, theme.secondary);
        if (!l.size) facts(s, *preview, -1, y, end);
        else if (y < end) {
            int x = gutter(l.size);
            if (y + 1 < end) ruler(s, y++, x);
            int count = int(min<Size>(end - y, rows(l.size)));
            mapRows(s, *preview, l, y, x, count, count * 2 <= end - y ? 2 : 1);
        }
    }
    if (height >= 8) {
        s.rule(end);
        if (!editing) {
            shortcuts(s, true);
            return s;
        }
        s.put(1, end + 1, "↑↓", theme.primary, true);
        s.put(4, end + 1, "navigate", theme.secondary);
        s.put(width / 2 - 7, end + 1, "Enter", theme.primary, true);
        s.put(width / 2 - 1, end + 1, "inspect", theme.secondary);
        s.put(width - 9, end + 1, "Esc", theme.primary, true);
        s.put(width - 5, end + 1, "done", theme.secondary);
    }
    return s;
}

// Prefer word breaks, but keep every display cell of long paths and identifiers.
static string takeLine(string_view& text, int room) {
    size_t end = 0, space = 0;
    while (end < text.size()) {
        size_t n;
        int step = max(1, widthOf(text.substr(end), n));
        if (step > room) break;
        if (text[end] == ' ') space = end;
        end += n;
        room -= step;
    }
    if (end < text.size() && text[end] != ' ' && space) end = space;
    string result(text.substr(0, end));
    text.remove_prefix(end);
    while (text.starts_with(' ')) text.remove_prefix(1);
    return result;
}

Frame review(const Plan& plan, bool all, string_view error, int& scroll, int width, int height, bool color,
             const Theme& theme) {
    if (width < 44 || height < 8) return message("Resize to 44 x 8", width, height, color, theme);
    Screen s(width, height, color, theme);
    bool canApply = !plan.applied && error.empty() && plan.files();
    brand(s);
    s.pair(8, 0, width - 9, all ? "Reorder all" : "Reorder type",
           error.empty() ? "Preview" : "Error", theme.text, error.empty() ? theme.accent : theme.warning);

    struct Style {
        int fg{}, badge{};
        bool bold = false, highlight = false;
    };
    const Style file{.fg = theme.accent, .bold = true, .highlight = true};
    const Style record{.fg = theme.text, .badge = theme.primary, .bold = true};
    const Style skippedRecord{.fg = theme.muted, .badge = theme.warning};
    struct Row {
        int x{};
        Style style;
        string text, badge;
    };
    vector<Row> rows;
    auto wrap = [&](int x, Style style, string_view text, string badge = {}, int hanging = 0) {
        int room = width - x - 1;
        if (cols(badge) + 10 > room) {
            rows.push_back({x, style, fit(badge, room), {}});
            badge.clear();
        }
        while (!text.empty()) {
            int reserve = badge.empty() ? 0 : cols(badge) + 2;
            rows.push_back({x, style, takeLine(text, width - x - 1 - reserve), badge});
            badge.clear();
            x += hanging;
            hanging = 0;
        }
    };
    auto order = [&](int x, string prefix, const vector<string>& fields, int fg) {
        int hanging = cols(prefix);
        for (size_t i = 0; i < fields.size(); ++i) {
            if (i) prefix += ", ";
            prefix += label(fields[i]);
        }
        wrap(x, {fg}, prefix, {}, hanging);
    };
    if (!error.empty()) wrap(1, {theme.warning}, clean(error));
    size_t skipped = 0;
    string_view previous;
    for (const auto& change : plan.changes) {
        if (!rows.empty()) rows.emplace_back();
        if (change.path != previous) {
            wrap(2, file, label(change.path));
            previous = change.path;
        }
        string title = label(change.name) + "  ·  line " + to_string(change.line);
        if (!change.reason.empty()) {
            ++skipped;
            wrap(3, skippedRecord, title, "Skipped");
            wrap(5, {theme.warning}, clean(change.reason));
        } else {
            bool multi = change.variants.size() > 1;
            if (multi) wrap(3, record, title);
            for (auto& variant : change.variants) {
                if (multi && &variant != &change.variants.front()) rows.emplace_back();
                string size = bytes(variant.before) + " → " + bytes(variant.after);
                if (width >= 72) size += "  ·  saves " + bytes(variant.before - variant.after);
                int x = multi ? 5 : 3;
                wrap(x, record, multi ? label(variant.config) : title, size);
                order(x + 2, "Before  ", variant.from, theme.secondary);
                order(x + 2, "After   ", variant.to, theme.primary);
            }
        }
    }

    size_t changed = plan.changes.size() - skipped;
    string summary = changed ? to_string(plan.files()) + (plan.files() == 1 ? " file" : " files") +
        "  ·  " + to_string(changed) + (changed == 1 ? " record" : " records") : "No changes";
    if (skipped) summary += "  ·  " + to_string(skipped) + " skipped";
    if (plan.unchanged) summary += "  ·  " + to_string(plan.unchanged) + " unchanged";
    bool roomy = height >= 13;
    int top = roomy ? 4 : 2;
    if (!roomy) s.fill(1, 1, width - 2, theme.background);
    s.put(1, roomy ? 2 : 1, fit(summary, width - 2), theme.secondary);
    int bottom = height - 1;
    if (canApply || plan.applied) {
        s.put(1, --bottom, width >= 70 ? "! Reordering can change ABI, initialization order and serialization."
                                      : "! Check ABI and initialization order.", theme.warning);
    }
    if (roomy) s.rule(--bottom);
    int count = bottom - top;
    int total = int(rows.size());
    scroll = clamp(scroll, 0, max(0, total - count));
    for (int i = scroll; i < min(total, scroll + count); ++i) {
        int y = top + i - scroll;
        const auto& row = rows[i];
        if (row.style.highlight) s.fill(1, y, width - 2, theme.panel);
        s.put(row.x, y, row.text, row.style.fg, row.style.bold);
        if (!row.badge.empty())
            s.put(width - 1 - cols(row.badge), y, row.badge, row.style.badge, true);
    }
    int end = drawButtons(s, true, canApply);
    if (total > count) {
        string range = to_string(scroll + 1) + "–" + to_string(scroll + count) + "/" + to_string(total);
        string hint = "↑↓ navigate  " + range;
        if (cols(hint) > width - end - 2) hint = "↑↓ " + range;
        if (cols(hint) > width - end - 2) hint = "↑↓ navigate";
        s.put(width - 1 - cols(hint), height - 1, hint, theme.secondary);
    }
    return s;
}
} // namespace bytr
