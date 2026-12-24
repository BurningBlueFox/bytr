module;
#include <span>
#include <string>
#include <string_view>
#include <vector>

export module bytr.view;
export import bytr.core;
export import bytr.theme;

export namespace bytr {
// Keyboard input and footer clicks use the same reorder shortcuts in both views.
inline constexpr int reorderTypeKey = 'r';
inline constexpr int reorderAllKey = '\x12'; // Ctrl+R

struct View {
    int line = 64, bits = 256, page = 4096;
    int field = 0; // 0 even for empty records
    int shift = 0; // signed number of 8-byte rows away from selected field
};
struct Frame {
    struct Cell {
        string ch;
        int fg, back;
        bool bold = false;
        bool sameStyle(const Cell& other) const {
            return fg == other.fg && back == other.back && bold == other.bold;
        }
    };
    int w = 0, h = 0;
    bool color = false;
    vector<Cell> cells;

    // Replace the header rule for one interaction without shifting the layout.
    void reloadStatus(string_view error, const Theme& theme = defaultTheme);

    // Full frames use LF separators. With a previous frame, position the cursor
    // at each changed run instead, including spaces that erase old content.
    string encode(const Frame* previous = nullptr) const;
};
Frame message(string_view text, int width, int height, bool color, const Theme& theme = defaultTheme);
Frame indexPrompt(string_view database, int width, int height, bool color, bool indexing, const Theme& theme = defaultTheme);
Frame render(const Record&, string_view config, string_view target, const View&, int width, int height, bool color,
             const Theme& theme = defaultTheme);
Frame picker(string_view query, std::span<const Item> visible, int selected, int total,
             const Record* preview, int width, int height, bool color, bool editing, const Theme& theme = defaultTheme);
int pickerRows(int height);
Frame review(const Plan&, bool all, string_view error, int& scroll, int width, int height, bool color,
             const Theme& theme = defaultTheme);
// Zero-based column on the bottom row. Returns a shortcut key, or -1 outside a button.
int buttonAt(int x, int width, bool reviewing, bool canApply);
} // namespace bytr
