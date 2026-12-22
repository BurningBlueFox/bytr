module;
#include <array>
#include <cstddef>

export module bytr.theme;

export namespace bytr {

// Colors use 0xRRGGBB, except for the terminal's own background.
class Theme {
public:
    static constexpr int terminalBackground = -1;
    int background = terminalBackground;
    int panel      = 0x223247;
    int divider    = 0x37495d;

    int text       = 0xe6edf5;
    int secondary  = 0xaab9ca;
    int muted      = 0x899db3;
    int primary    = 0x68e3b9;
    int accent     = 0x81b7ff;
    int config     = 0xc3a5ff;
    int warning    = 0xffcd77;
    int unoptimized = 0xffdf66;

    int fieldText  = 0x0b1622;
    int padding    = 0x627995;
    std::array<int, 8> fields = {
        0x64ddc4, accent, config, warning, 0xf696b5, 0x84d8f1, 0xbadc84, 0xfa9681
    };

    constexpr int field(std::size_t id) const { return fields[id % fields.size()]; }
};

inline constexpr Theme defaultTheme{};

} // namespace bytr
