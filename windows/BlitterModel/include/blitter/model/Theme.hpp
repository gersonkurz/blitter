#pragma once

#include "blitter/model/Settings.hpp"

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace blitter::model {

struct RgbColor {
    std::uint8_t r = 0;
    std::uint8_t g = 0;
    std::uint8_t b = 0;

    bool operator==(const RgbColor&) const = default;
};

struct Base16Scheme {
    std::wstring name;  // id in settings.toml (e.g. "nord")
    std::wstring title; // Display title (e.g. "Nord")
    bool isDark = true;
    std::array<RgbColor, 16> base{};
};

struct ResolvedTheme {
    bool isSystem = true;
    bool isDark = false;
    bool stripedRows = false;
    RgbColor background{};
    RgbColor stripe{};
    RgbColor selection{};
    RgbColor text{};
    RgbColor dimText{};
    RgbColor folder{};
    RgbColor hidden{};
    RgbColor symlink{};
    RgbColor cloud{};
    RgbColor executable{};
    RgbColor error{};
    RgbColor gitClean{};
    RgbColor gitModified{};
    RgbColor gitAheadBehind{};
};

class ThemeCatalog {
public:
    static const std::vector<Base16Scheme>& allBuiltIn();
    static std::optional<Base16Scheme> findBuiltIn(std::wstring_view name);
    static std::vector<std::wstring> builtInNames();
    static ResolvedTheme resolve(const ThemeSettings& settings, bool systemIsDark);
    static std::optional<RgbColor> parseHex(std::wstring_view hex);
};

} // namespace blitter::model
