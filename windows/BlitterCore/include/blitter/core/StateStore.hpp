#pragma once

#include <string>

namespace blitter::core {

struct AppWindowState {
    int x = -1;
    int y = -1;
    int width = 1440;
    int height = 860;
    bool maximized = false;
    std::wstring leftPath;
    std::wstring rightPath;
    std::wstring activeSide = L"left";
    bool showHidden = false;
    double fontSize = 13.0;
    std::wstring themeScheme = L"system";
};

struct StateStore {
    static std::wstring defaultStatePath();
    static AppWindowState load(const std::wstring& path = defaultStatePath());
    static bool save(const AppWindowState& state, const std::wstring& path = defaultStatePath());
    static bool isProcessElevated();
    static bool relaunchElevated();
};

} // namespace blitter::core
