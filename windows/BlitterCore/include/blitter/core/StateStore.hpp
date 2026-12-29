#pragma once

#include <string>
#include <vector>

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
    std::wstring fontFamily = L"Segoe UI";
    std::wstring monoFontFamily = L"Consolas";
    std::wstring rowSpacing = L"medium";
    std::wstring themeLight = L"system";
    std::wstring themeDark = L"system";
    double leftTreeWidth = 210.0;
    double rightTreeWidth = 210.0;
    double colSizeWidth = 82.0;
    double colModWidth = 128.0;
    double colKindWidth = 96.0;
    double colGitWidth = 84.0;
    std::vector<std::wstring> leftRecent;
    std::vector<std::wstring> rightRecent;
    std::vector<std::wstring> favoriteFolders;
    bool hasSavedFavorites = false;
    std::vector<std::wstring> leftTabs;
    std::vector<std::wstring> rightTabs;
    int leftActiveTab = 0;
    int rightActiveTab = 0;
    std::wstring leftPaneMode = L"files";
    std::wstring rightPaneMode = L"files";
    std::wstring splitLayout = L"dual";
    double splitRatioFilesFiles = 0.50;
    double splitRatioFilesEditor = 0.28;
    double splitRatioEditorFiles = 0.72;
    double splitRatioEditorEditor = 0.50;
    bool hasEditorFollowSelection = false;
    bool editorFollowSelection = true;
};

struct StateStore {
    static std::wstring defaultStatePath();
    static AppWindowState load(const std::wstring& path = defaultStatePath());
    static bool save(const AppWindowState& state, const std::wstring& path = defaultStatePath());
    static bool isProcessElevated();
    static bool relaunchElevated();
};

} // namespace blitter::core
