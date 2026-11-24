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
            else if (key == "theme_scheme") st.themeScheme = utf8ToWide(val);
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
        << "theme_scheme=" << wideToUtf8(state.themeScheme) << "\n";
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
