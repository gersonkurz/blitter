#include "blitter/model/Theme.hpp"

#include <algorithm>
#include <cwctype>

namespace blitter::model {

namespace {

RgbColor hex(std::uint32_t rgb) noexcept {
    return RgbColor{
        static_cast<std::uint8_t>((rgb >> 16) & 0xFF),
        static_cast<std::uint8_t>((rgb >> 8) & 0xFF),
        static_cast<std::uint8_t>(rgb & 0xFF),
    };
}

const std::vector<Base16Scheme>& builtInSchemes() {
    static const std::vector<Base16Scheme> schemes = {
        Base16Scheme{
            L"nord", true,
            {hex(0x2E3440), hex(0x3B4252), hex(0x434C5E), hex(0x4C566A),
             hex(0xD8DEE9), hex(0xE5E9F0), hex(0xECEFF4), hex(0x8FBCBB),
             hex(0xBF616A), hex(0xD08770), hex(0xEBCB8B), hex(0xA3BE8C),
             hex(0x88C0D0), hex(0x81A1C1), hex(0xB48EAD), hex(0x5E81AC)},
        },
        Base16Scheme{
            L"dracula", true,
            {hex(0x282A36), hex(0x363447), hex(0x44475A), hex(0x6272A4),
             hex(0x9EA8C7), hex(0xF8F8F2), hex(0xF0F1F4), hex(0xFFFFFF),
             hex(0xFF5555), hex(0xFFB86C), hex(0xF1FA8C), hex(0x50FA7B),
             hex(0x8BE9FD), hex(0xBD93F9), hex(0xFF79C6), hex(0x993333)},
        },
        Base16Scheme{
            L"tomorrow-night-blue", true,
            {hex(0x002451), hex(0x00346E), hex(0x003F8E), hex(0x7285B7),
             hex(0xB4C2DC), hex(0xFFFFFF), hex(0xFFFFFF), hex(0xFFFFFF),
             hex(0xFF9DA4), hex(0xFFC58F), hex(0xFFEEAD), hex(0xD1F1A9),
             hex(0x99FFFF), hex(0xBBDAFF), hex(0xEBBBFF), hex(0xA3685A)},
        },
        Base16Scheme{
            L"solarized-light", false,
            {hex(0xFDF6E3), hex(0xEEE8D5), hex(0x93A1A1), hex(0x839496),
             hex(0x657B83), hex(0x586E75), hex(0x073642), hex(0x002B36),
             hex(0xDC322F), hex(0xCB4B16), hex(0xB58900), hex(0x859900),
             hex(0x2AA198), hex(0x268BD2), hex(0x6C71C4), hex(0xD33682)},
        },
    };
    return schemes;
}

int parseSlotIndex(std::wstring_view slot) {
    if (slot.size() != 6) {
        return -1;
    }
    if (slot.substr(0, 4) != L"base") {
        return -1;
    }
    const auto hexDigit = [](wchar_t c) -> int {
        if (c >= L'0' && c <= L'9') return c - L'0';
        if (c >= L'a' && c <= L'f') return 10 + (c - L'a');
        if (c >= L'A' && c <= L'F') return 10 + (c - L'A');
        return -1;
    };
    const int hi = hexDigit(slot[4]);
    const int lo = hexDigit(slot[5]);
    if (hi < 0 || lo < 0) {
        return -1;
    }
    const int idx = (hi << 4) | lo;
    return (idx >= 0 && idx < 16) ? idx : -1;
}

} // namespace

std::optional<Base16Scheme> ThemeCatalog::findBuiltIn(std::wstring_view name) {
    std::wstring lower(name);
    std::transform(lower.begin(), lower.end(), lower.begin(), [](wchar_t ch) {
        return static_cast<wchar_t>(std::towlower(ch));
    });
    for (const auto& scheme : builtInSchemes()) {
        if (scheme.name == lower) {
            return scheme;
        }
    }
    return std::nullopt;
}

std::vector<std::wstring> ThemeCatalog::builtInNames() {
    std::vector<std::wstring> names;
    for (const auto& scheme : builtInSchemes()) {
        names.push_back(scheme.name);
    }
    return names;
}

std::optional<RgbColor> ThemeCatalog::parseHex(std::wstring_view h) {
    if (!h.empty() && h.front() == L'#') {
        h.remove_prefix(1);
    }
    if (h.size() != 6) {
        return std::nullopt;
    }
    auto nibble = [](wchar_t c) -> int {
        if (c >= L'0' && c <= L'9') return c - L'0';
        if (c >= L'a' && c <= L'f') return 10 + (c - L'a');
        if (c >= L'A' && c <= L'F') return 10 + (c - L'A');
        return -1;
    };
    int vals[6]{};
    for (int i = 0; i < 6; ++i) {
        vals[i] = nibble(h[static_cast<std::size_t>(i)]);
        if (vals[i] < 0) {
            return std::nullopt;
        }
    }
    return RgbColor{
        static_cast<std::uint8_t>((vals[0] << 4) | vals[1]),
        static_cast<std::uint8_t>((vals[2] << 4) | vals[3]),
        static_cast<std::uint8_t>((vals[4] << 4) | vals[5]),
    };
}

ResolvedTheme ThemeCatalog::resolve(const ThemeSettings& settings, bool systemIsDark) {
    ResolvedTheme out;
    out.isDark = systemIsDark;
    out.stripedRows = (settings.rows == L"stripes");

    const std::wstring& selectedName = systemIsDark ? settings.dark : settings.light;
    const auto schemeOpt = findBuiltIn(selectedName);
    if (!schemeOpt.has_value() || selectedName == L"system") {
        out.isSystem = true;
        out.background = systemIsDark ? hex(0x202020) : hex(0xFFFFFF);
        out.stripe = systemIsDark ? hex(0x282828) : hex(0xF6F6F6);
        out.selection = systemIsDark ? hex(0x2B4C7E) : hex(0xCCE4F7);
        out.text = systemIsDark ? hex(0xF0F0F0) : hex(0x1B1B1B);
        out.dimText = systemIsDark ? hex(0x9E9E9E) : hex(0x6E6E6E);
        out.folder = systemIsDark ? hex(0x7CC4FA) : hex(0x005A9E);
        out.hidden = systemIsDark ? hex(0x808080) : hex(0x8A8A8A);
        out.symlink = systemIsDark ? hex(0x64D2FF) : hex(0x008080);
        out.cloud = out.dimText;
        out.executable = systemIsDark ? hex(0x89D185) : hex(0x107C10);
        out.error = systemIsDark ? hex(0xF48771) : hex(0xC42B1C);
        out.gitClean = out.executable;
        out.gitModified = out.error;
        out.gitAheadBehind = systemIsDark ? hex(0xCCA700) : hex(0x9D5D00);
        return out;
    }

    const auto& scheme = *schemeOpt;
    out.isSystem = false;
    out.isDark = scheme.isDark;

    auto roleColor = [&](const std::wstring& roleName, int fallbackIdx) -> RgbColor {
        const auto it = settings.roles.find(roleName);
        if (it != settings.roles.end()) {
            const int idx = parseSlotIndex(it->second);
            if (idx >= 0) {
                return scheme.base[static_cast<std::size_t>(idx)];
            }
        }
        return scheme.base[static_cast<std::size_t>(fallbackIdx)];
    };

    out.background = roleColor(L"background", 0x00);
    out.stripe = roleColor(L"stripe", 0x01);
    out.selection = roleColor(L"selection", 0x02);
    out.text = roleColor(L"text", 0x05);
    out.dimText = roleColor(L"dim_text", 0x04);
    out.folder = roleColor(L"folder", 0x0D);
    out.hidden = roleColor(L"hidden", 0x03);
    out.symlink = roleColor(L"symlink", 0x0C);
    out.cloud = roleColor(L"cloud", 0x04);
    out.executable = roleColor(L"executable", 0x0B);
    out.error = roleColor(L"error", 0x08);
    out.gitClean = roleColor(L"git_clean", 0x0B);
    out.gitModified = roleColor(L"git_modified", 0x08);
    out.gitAheadBehind = roleColor(L"git_ahead_behind", 0x0A);
    return out;
}

} // namespace blitter::model
