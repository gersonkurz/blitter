#pragma once

#include <string>
#include <string_view>

namespace blitter::core {

struct Paths {
    static std::wstring normalize(std::wstring_view path);
    static std::wstring join(std::wstring_view base, std::wstring_view child);
    static std::wstring parent(std::wstring_view path);
    static std::wstring fileName(std::wstring_view path);
    static std::wstring extensionLower(std::wstring_view name);
    static bool isRoot(std::wstring_view path);
    static std::wstring userHomeDir();
    static std::wstring expandTilde(std::wstring_view path);
    static std::wstring defaultSettingsPath();
};

} // namespace blitter::core
