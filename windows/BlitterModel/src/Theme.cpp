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

int parseSlotIndex(std::wstring_view slot) {
    if (slot.size() != 6 || slot.substr(0, 4) != L"base") {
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
    if (hi < 0 || lo < 0) return -1;
    const int idx = (hi << 4) | lo;
    return (idx >= 0 && idx < 16) ? idx : -1;
}

} // namespace

// Exact 21 built-in Base16 schemes matching macOS Sources/BlitterModel/BuiltInSchemes.swift
const std::vector<Base16Scheme>& ThemeCatalog::allBuiltIn() {
    static const std::vector<Base16Scheme> schemes = {
        {L"catppuccin-latte", L"Catppuccin Latte", false,
         {hex(0xeff1f5), hex(0xe6e9ef), hex(0xccd0da), hex(0xbcc0cc), hex(0xacb0be), hex(0x4c4f69), hex(0xdc8a78), hex(0x7287fd),
          hex(0xd20f39), hex(0xfe640b), hex(0xdf8e1d), hex(0x40a02b), hex(0x179299), hex(0x1e66f5), hex(0x8839ef), hex(0xdd7878)}},
        {L"default-light", L"Default Light", false,
         {hex(0xf8f8f8), hex(0xe8e8e8), hex(0xd8d8d8), hex(0xb8b8b8), hex(0x585858), hex(0x383838), hex(0x282828), hex(0x181818),
          hex(0xab4642), hex(0xdc9656), hex(0xf7ca88), hex(0xa1b56c), hex(0x86c1b9), hex(0x7cafc2), hex(0xba8baf), hex(0xa16946)}},
        {L"gruvbox-light-hard", L"Gruvbox Light Hard", false,
         {hex(0xf9f5d7), hex(0xebdbb2), hex(0xd5c4a1), hex(0xbdae93), hex(0x665c54), hex(0x504945), hex(0x3c3836), hex(0x282828),
          hex(0x9d0006), hex(0xaf3a03), hex(0xb57614), hex(0x79740e), hex(0x427b58), hex(0x076678), hex(0x8f3f71), hex(0xd65d0e)}},
        {L"one-light", L"One Light", false,
         {hex(0xfafafa), hex(0xf0f0f1), hex(0xe5e5e6), hex(0xa0a1a7), hex(0x696c77), hex(0x383a42), hex(0x202227), hex(0x090a0b),
          hex(0xca1243), hex(0xd75f00), hex(0xc18401), hex(0x50a14f), hex(0x0184bc), hex(0x4078f2), hex(0xa626a4), hex(0x986801)}},
        {L"rose-pine-dawn", L"Rose Pine Dawn", false,
         {hex(0xfaf4ed), hex(0xfffaf3), hex(0xf2e9de), hex(0x9893a5), hex(0x797593), hex(0x575279), hex(0x575279), hex(0xcecacd),
          hex(0xb4637a), hex(0xea9d34), hex(0xd7827e), hex(0x286983), hex(0x56949f), hex(0x907aa9), hex(0xea9d34), hex(0xcecacd)}},
        {L"solarized-light", L"Solarized Light", false,
         {hex(0xfdf6e3), hex(0xeee8d5), hex(0x93a1a1), hex(0x839496), hex(0x657b83), hex(0x586e75), hex(0x073642), hex(0x002b36),
          hex(0xdc322f), hex(0xcb4b16), hex(0xb58900), hex(0x859900), hex(0x2aa198), hex(0x268bd2), hex(0x6c71c4), hex(0xd33682)}},
        {L"tomorrow", L"Tomorrow", false,
         {hex(0xffffff), hex(0xe0e0e0), hex(0xc5c8c6), hex(0xb4b7b4), hex(0x969896), hex(0x373b41), hex(0x282a2e), hex(0x1d1f21),
          hex(0xc82829), hex(0xf5871f), hex(0xeab700), hex(0x718c00), hex(0x3e999f), hex(0x4271ae), hex(0x8959a8), hex(0xa3685a)}},

        {L"catppuccin-macchiato", L"Catppuccin Macchiato", true,
         {hex(0x24273a), hex(0x1e2030), hex(0x363a4f), hex(0x494d64), hex(0x5b6078), hex(0xcad3f5), hex(0xf4dbd6), hex(0xb7bdf8),
          hex(0xed8796), hex(0xf5a97f), hex(0xeed49f), hex(0xa6da95), hex(0x8bd5ca), hex(0x8aadf4), hex(0xc6a0f6), hex(0xf0c6c6)}},
        {L"catppuccin-mocha", L"Catppuccin Mocha", true,
         {hex(0x1e1e2e), hex(0x181825), hex(0x313244), hex(0x45475a), hex(0x585b70), hex(0xcdd6f4), hex(0xf5e0dc), hex(0xb4befe),
          hex(0xf38ba8), hex(0xfab387), hex(0xf9e2af), hex(0xa6e3a1), hex(0x94e2d5), hex(0x89b4fa), hex(0xcba6f7), hex(0xf2cdcd)}},
        {L"default-dark", L"Default Dark", true,
         {hex(0x181818), hex(0x282828), hex(0x383838), hex(0x585858), hex(0xb8b8b8), hex(0xd8d8d8), hex(0xe8e8e8), hex(0xf8f8f8),
          hex(0xab4642), hex(0xdc9656), hex(0xf7ca88), hex(0xa1b56c), hex(0x86c1b9), hex(0x7cafc2), hex(0xba8baf), hex(0xa16946)}},
        {L"dracula", L"Dracula", true,
         {hex(0x282a36), hex(0x21222c), hex(0x44475a), hex(0x6272a4), hex(0x9ea8c7), hex(0xf8f8f2), hex(0xf8f8f2), hex(0xffffff),
          hex(0xff5555), hex(0xffb86c), hex(0xf1fa8c), hex(0x50fa7b), hex(0x8be9fd), hex(0xbd93f9), hex(0xff79c6), hex(0x993333)}},
        {L"everforest-dark-hard", L"Everforest Dark Hard", true,
         {hex(0x272e33), hex(0x2e383c), hex(0x414b50), hex(0x859289), hex(0x9da9a0), hex(0xd3c6aa), hex(0xedeada), hex(0xfffbef),
          hex(0xe67e80), hex(0xe69875), hex(0xdbbc7f), hex(0xa7c080), hex(0x83c092), hex(0x7fbbb3), hex(0xd699b6), hex(0x9da9a0)}},
        {L"gruvbox-dark-hard", L"Gruvbox Dark Hard", true,
         {hex(0x1d2021), hex(0x3c3836), hex(0x504945), hex(0x665c54), hex(0xbdae93), hex(0xd5c4a1), hex(0xebdbb2), hex(0xfbf1c7),
          hex(0xfb4934), hex(0xfe8019), hex(0xfabd2f), hex(0xb8bb26), hex(0x8ec07c), hex(0x83a598), hex(0xd3869b), hex(0xd65d0e)}},
        {L"monokai", L"Monokai", true,
         {hex(0x272822), hex(0x383830), hex(0x49483e), hex(0x75715e), hex(0xa59f85), hex(0xf8f8f2), hex(0xf5f4f1), hex(0xf9f8f5),
          hex(0xf92672), hex(0xfd971f), hex(0xf4bf75), hex(0xa6e22e), hex(0xa1efe4), hex(0x66d9ef), hex(0xae81ff), hex(0xcc6633)}},
        {L"nord", L"Nord", true,
         {hex(0x2e3440), hex(0x3b4252), hex(0x434c5e), hex(0x4c566a), hex(0xd8dee9), hex(0xe5e9f0), hex(0xeceff4), hex(0x8fbcbb),
          hex(0xbf616a), hex(0xd08770), hex(0xebcb8b), hex(0xa3be8c), hex(0x88c0d0), hex(0x81a1c1), hex(0xb48ead), hex(0x5e81ac)}},
        {L"onedark", L"OneDark", true,
         {hex(0x282c34), hex(0x353b45), hex(0x3e4451), hex(0x545862), hex(0x565c64), hex(0xabb2bf), hex(0xb6bdca), hex(0xc8ccd4),
          hex(0xe06c75), hex(0xd19a66), hex(0xe5c07b), hex(0x98c379), hex(0x56b6c2), hex(0x61afef), hex(0xc678dd), hex(0xbe5046)}},
        {L"rose-pine", L"Rose Pine", true,
         {hex(0x191724), hex(0x1f1d2e), hex(0x26233a), hex(0x6e6a86), hex(0x908caa), hex(0xe0def4), hex(0xe0def4), hex(0x524f67),
          hex(0xeb6f92), hex(0xf6c177), hex(0xebbcba), hex(0x31748f), hex(0x9ccfd8), hex(0xc4a7e7), hex(0xf6c177), hex(0x524f67)}},
        {L"solarized-dark", L"Solarized Dark", true,
         {hex(0x002b36), hex(0x073642), hex(0x586e75), hex(0x657b83), hex(0x839496), hex(0x93a1a1), hex(0xeee8d5), hex(0xfdf6e3),
          hex(0xdc322f), hex(0xcb4b16), hex(0xb58900), hex(0x859900), hex(0x2aa198), hex(0x268bd2), hex(0x6c71c4), hex(0xd33682)}},
        {L"tokyo-night-dark", L"Tokyo Night Dark", true,
         {hex(0x1a1b26), hex(0x16161e), hex(0x2f3549), hex(0x444b6a), hex(0x787c99), hex(0xa9b1d6), hex(0xcbccd1), hex(0xd5d6db),
          hex(0xc0caf5), hex(0xa9b1d6), hex(0x0db9d7), hex(0x9ece6a), hex(0xb4f9f8), hex(0x2ac3de), hex(0xbb9af7), hex(0xf7768e)}},
        {L"tomorrow-night", L"Tomorrow Night", true,
         {hex(0x1d1f21), hex(0x282a2e), hex(0x373b41), hex(0x969896), hex(0xb4b7b4), hex(0xc5c8c6), hex(0xe0e0e0), hex(0xffffff),
          hex(0xcc6666), hex(0xde935f), hex(0xf0c674), hex(0xb5bd68), hex(0x8abeb7), hex(0x81a2be), hex(0xb294bb), hex(0xa3685a)}},
        {L"tomorrow-night-blue", L"Tomorrow Night Blue", true,
         {hex(0x002451), hex(0x00346e), hex(0x003f8e), hex(0x7285b7), hex(0xa3b2d6), hex(0xffffff), hex(0xffffff), hex(0xffffff),
          hex(0xff9da4), hex(0xffc58f), hex(0xffeead), hex(0xd1f1a9), hex(0x99ffff), hex(0xbbdaff), hex(0xebbbff), hex(0xd18f52)}},
        {L"tomorrow-night-eighties", L"Tomorrow Night Eighties", true,
         {hex(0x2d2d2d), hex(0x393939), hex(0x515151), hex(0x999999), hex(0xb4b7b4), hex(0xcccccc), hex(0xe0e0e0), hex(0xffffff),
          hex(0xf2777a), hex(0xf99157), hex(0xffcc66), hex(0x99cc99), hex(0x66cccc), hex(0x6699cc), hex(0xcc99cc), hex(0xa3685a)}},
    };
    return schemes;
}

std::optional<Base16Scheme> ThemeCatalog::findBuiltIn(std::wstring_view name) {
    std::wstring lower(name);
    std::transform(lower.begin(), lower.end(), lower.begin(), [](wchar_t ch) {
        return static_cast<wchar_t>(std::towlower(ch));
    });
    for (const auto& scheme : allBuiltIn()) {
        if (scheme.name == lower) {
            return scheme;
        }
    }
    return std::nullopt;
}

std::vector<std::wstring> ThemeCatalog::builtInNames() {
    std::vector<std::wstring> names;
    for (const auto& scheme : allBuiltIn()) {
        names.push_back(scheme.name);
    }
    return names;
}

std::optional<RgbColor> ThemeCatalog::parseHex(std::wstring_view h) {
    if (!h.empty() && h.front() == L'#') h.remove_prefix(1);
    if (h.size() != 6) return std::nullopt;
    auto nibble = [](wchar_t c) -> int {
        if (c >= L'0' && c <= L'9') return c - L'0';
        if (c >= L'a' && c <= L'f') return 10 + (c - L'a');
        if (c >= L'A' && c <= L'F') return 10 + (c - L'A');
        return -1;
    };
    int vals[6]{};
    for (int i = 0; i < 6; ++i) {
        vals[i] = nibble(h[static_cast<std::size_t>(i)]);
        if (vals[i] < 0) return std::nullopt;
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
            if (idx >= 0) return scheme.base[static_cast<std::size_t>(idx)];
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
