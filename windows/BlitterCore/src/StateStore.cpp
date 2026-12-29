#include "blitter/core/StateStore.hpp"
#include "blitter/core/Paths.hpp"

#include <Windows.h>
#include <shellapi.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace blitter::core {

namespace {

std::wstring utf8ToWide(std::string_view utf8) {
    if (utf8.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
    if (n <= 0) return {};
    std::wstring out(static_cast<std::size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), out.data(), n);
    return out;
}

std::string wideToUtf8(std::wstring_view w) {
    if (w.empty()) return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    if (n <= 0) return {};
    std::string out(static_cast<std::size_t>(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), out.data(), n, nullptr, nullptr);
    return out;
}

} // namespace

std::wstring StateStore::defaultStatePath() {
    wchar_t buf[MAX_PATH]{};
    const DWORD len = GetEnvironmentVariableW(L"LOCALAPPDATA", buf, MAX_PATH);
    std::wstring base = (len > 0 && len < MAX_PATH) ? std::wstring(buf, len) : Paths::userHomeDir();
    return Paths::join(Paths::join(base, L"Blitter"), L"state.ini");
}

AppWindowState StateStore::load(const std::wstring& path) {
    AppWindowState st;
    std::ifstream in(path);
    if (!in.is_open()) {
        return st;
    }
    std::string line;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        const auto eq = line.find('=');
        if (eq == std::string::npos) continue;
        const auto key = line.substr(0, eq);
        const auto val = line.substr(eq + 1);
        try {
            if (key == "window_x") st.x = std::stoi(val);
            else if (key == "window_y") st.y = std::stoi(val);
            else if (key == "window_width") st.width = std::clamp(std::stoi(val), 640, 7680);
            else if (key == "window_height") st.height = std::clamp(std::stoi(val), 480, 4320);
            else if (key == "window_maximized") st.maximized = (val == "1" || val == "true");
            else if (key == "left_path") st.leftPath = utf8ToWide(val);
            else if (key == "right_path") st.rightPath = utf8ToWide(val);
            else if (key == "active_side") st.activeSide = utf8ToWide(val);
            else if (key == "show_hidden") st.showHidden = (val == "1" || val == "true");
            else if (key == "font_size") st.fontSize = std::clamp(std::stod(val), 8.0, 28.0);
            else if (key == "font_family" && !val.empty()) st.fontFamily = utf8ToWide(val);
            else if (key == "mono_font_family" && !val.empty()) st.monoFontFamily = utf8ToWide(val);
            else if (key == "row_spacing" && (val == "low" || val == "medium" || val == "high")) st.rowSpacing = utf8ToWide(val);
            else if (key == "theme_light" && !val.empty()) st.themeLight = utf8ToWide(val);
            else if (key == "theme_dark" && !val.empty()) st.themeDark = utf8ToWide(val);
            else if (key == "theme_scheme" && !val.empty()) { st.themeLight = utf8ToWide(val); st.themeDark = utf8ToWide(val); }
            else if (key == "left_tree_width") st.leftTreeWidth = std::clamp(std::stod(val), 100.0, 600.0);
            else if (key == "right_tree_width") st.rightTreeWidth = std::clamp(std::stod(val), 100.0, 600.0);
            else if (key == "col_size_width") st.colSizeWidth = std::clamp(std::stod(val), 48.0, 300.0);
            else if (key == "col_mod_width") st.colModWidth = std::clamp(std::stod(val), 70.0, 300.0);
            else if (key == "col_kind_width") st.colKindWidth = std::clamp(std::stod(val), 50.0, 300.0);
            else if (key == "col_git_width") st.colGitWidth = std::clamp(std::stod(val), 48.0, 300.0);
            else if (key == "left_recent" && !val.empty()) st.leftRecent.push_back(utf8ToWide(val));
            else if (key == "right_recent" && !val.empty()) st.rightRecent.push_back(utf8ToWide(val));
            else if (key == "has_saved_favorites") st.hasSavedFavorites = (val == "1" || val == "true");
            else if (key == "favorite_folder" && !val.empty()) { st.hasSavedFavorites = true; st.favoriteFolders.push_back(utf8ToWide(val)); }
            else if (key == "left_tab" && !val.empty()) st.leftTabs.push_back(utf8ToWide(val));
            else if (key == "right_tab" && !val.empty()) st.rightTabs.push_back(utf8ToWide(val));
            else if (key == "left_active_tab") st.leftActiveTab = std::max(0, std::stoi(val));
            else if (key == "right_active_tab") st.rightActiveTab = std::max(0, std::stoi(val));
            else if (key == "left_pane_mode" && !val.empty()) st.leftPaneMode = utf8ToWide(val);
            else if (key == "right_pane_mode" && !val.empty()) st.rightPaneMode = utf8ToWide(val);
            else if (key == "split_layout" && !val.empty()) st.splitLayout = utf8ToWide(val);
            else if (key == "split_ratio_files_files") st.splitRatioFilesFiles = std::clamp(std::stod(val), 0.15, 0.85);
            else if (key == "split_ratio_files_editor") st.splitRatioFilesEditor = std::clamp(std::stod(val), 0.15, 0.85);
            else if (key == "split_ratio_editor_files") st.splitRatioEditorFiles = std::clamp(std::stod(val), 0.15, 0.85);
            else if (key == "split_ratio_editor_editor") st.splitRatioEditorEditor = std::clamp(std::stod(val), 0.15, 0.85);
            else if (key == "editor_follow_selection") {
                st.hasEditorFollowSelection = true;
                st.editorFollowSelection = (val == "1" || val == "true");
            }
        } catch (...) {
        }
    }
    return st;
}

bool StateStore::save(const AppWindowState& state, const std::wstring& path) {
    std::error_code ec;
    std::filesystem::create_directories(Paths::parent(path), ec);
    std::ofstream out(path, std::ios::trunc);
    if (!out.is_open()) {
        return false;
    }
    out << "window_x=" << state.x << "\n"
        << "window_y=" << state.y << "\n"
        << "window_width=" << state.width << "\n"
        << "window_height=" << state.height << "\n"
        << "window_maximized=" << (state.maximized ? 1 : 0) << "\n"
        << "left_path=" << wideToUtf8(state.leftPath) << "\n"
        << "right_path=" << wideToUtf8(state.rightPath) << "\n"
        << "active_side=" << wideToUtf8(state.activeSide) << "\n"
        << "show_hidden=" << (state.showHidden ? 1 : 0) << "\n"
        << "font_size=" << state.fontSize << "\n"
        << "font_family=" << wideToUtf8(state.fontFamily) << "\n"
        << "mono_font_family=" << wideToUtf8(state.monoFontFamily) << "\n"
        << "row_spacing=" << wideToUtf8(state.rowSpacing) << "\n"
        << "theme_light=" << wideToUtf8(state.themeLight) << "\n"
        << "theme_dark=" << wideToUtf8(state.themeDark) << "\n"
        << "left_tree_width=" << state.leftTreeWidth << "\n"
        << "right_tree_width=" << state.rightTreeWidth << "\n"
        << "col_size_width=" << state.colSizeWidth << "\n"
        << "col_mod_width=" << state.colModWidth << "\n"
        << "col_kind_width=" << state.colKindWidth << "\n"
        << "col_git_width=" << state.colGitWidth << "\n";
    for (const auto& p : state.leftRecent) {
        out << "left_recent=" << wideToUtf8(p) << "\n";
    }
    for (const auto& p : state.rightRecent) {
        out << "right_recent=" << wideToUtf8(p) << "\n";
    }
    if (state.hasSavedFavorites) {
        out << "has_saved_favorites=1\n";
        for (const auto& f : state.favoriteFolders) {
            out << "favorite_folder=" << wideToUtf8(f) << "\n";
        }
    }
    for (const auto& p : state.leftTabs) {
        out << "left_tab=" << wideToUtf8(p) << "\n";
    }
    for (const auto& p : state.rightTabs) {
        out << "right_tab=" << wideToUtf8(p) << "\n";
    }
    out << "left_active_tab=" << state.leftActiveTab << "\n"
        << "right_active_tab=" << state.rightActiveTab << "\n"
        << "left_pane_mode=" << wideToUtf8(state.leftPaneMode) << "\n"
        << "right_pane_mode=" << wideToUtf8(state.rightPaneMode) << "\n"
        << "split_layout=" << wideToUtf8(state.splitLayout) << "\n"
        << "split_ratio_files_files=" << state.splitRatioFilesFiles << "\n"
        << "split_ratio_files_editor=" << state.splitRatioFilesEditor << "\n"
        << "split_ratio_editor_files=" << state.splitRatioEditorFiles << "\n"
        << "split_ratio_editor_editor=" << state.splitRatioEditorEditor << "\n"
        << "editor_follow_selection=" << (state.editorFollowSelection ? 1 : 0) << "\n";
    return out.good();
}

bool StateStore::isProcessElevated() {
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) {
        return false;
    }
    TOKEN_ELEVATION elevation{};
    DWORD size = sizeof(elevation);
    const BOOL ok = GetTokenInformation(token, TokenElevation, &elevation, sizeof(elevation), &size);
    CloseHandle(token);
    return ok && elevation.TokenIsElevated != 0;
}

bool StateStore::relaunchElevated() {
    wchar_t exePath[MAX_PATH]{};
    const DWORD len = GetModuleFileNameW(nullptr, exePath, MAX_PATH);
    if (len == 0 || len >= MAX_PATH) {
        return false;
    }
    const auto rc = reinterpret_cast<std::intptr_t>(
        ShellExecuteW(nullptr, L"runas", exePath, nullptr, nullptr, SW_SHOWNORMAL));
    return rc > 32;
}

} // namespace blitter::core
