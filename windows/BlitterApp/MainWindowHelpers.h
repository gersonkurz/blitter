#pragma once

#include "MainWindow.xaml.h"
#include "blitter/core/Paths.hpp"
#include "blitter/core/StringUtil.hpp"

#include <cstring>
#include <ctime>
#include <functional>
#include <iomanip>
#include <sstream>
#include <string>
#include <string_view>

namespace winrt::BlitterApp::implementation {

inline std::wstring lowerStr(std::wstring_view s) { return blitter::core::toLower(s); }
inline std::wstring utf8ToWide(std::string_view utf8) { return blitter::core::utf8ToWide(utf8); }
inline std::string wideToUtf8(std::wstring_view w) { return blitter::core::wideToUtf8(w); }
inline std::string jsonEscape(std::string_view s) { return blitter::core::jsonEscape(s); }
inline std::string extractJsonStringField(const std::string& json, const std::string& field) {
    return blitter::core::extractJsonStringField(json, field);
}
inline std::string extractJsonIdLiteral(const std::string& json) {
    return blitter::core::extractJsonIdLiteral(json, "null");
}

inline std::wstring formatBytes(std::int64_t bytes) {
    static constexpr const wchar_t* kUnits[] = {L"B", L"KB", L"MB", L"GB", L"TB"};
    double value = static_cast<double>(bytes);
    std::size_t unit = 0;
    while (value >= 1024.0 && unit + 1 < std::size(kUnits)) {
        value /= 1024.0;
        ++unit;
    }
    std::wostringstream ss;
    if (unit == 0) ss << bytes << L" B";
    else ss << std::fixed << std::setprecision(1) << value << L" " << kUnits[unit];
    return ss.str();
}

inline std::wstring formatTimestamp(std::int64_t epochSeconds) {
    if (epochSeconds <= 0) return {};
    const std::time_t tt = static_cast<std::time_t>(epochSeconds);
    std::tm localTm{};
    if (localtime_s(&localTm, &tt) != 0) return {};
    wchar_t buf[32]{};
    wcsftime(buf, std::size(buf), L"%d.%m.%Y %H:%M", &localTm);
    return buf;
}

inline std::wstring formatAttributes(std::uint32_t attrs) {
    std::wstring out;
    out.push_back((attrs & FILE_ATTRIBUTE_READONLY) ? L'R' : L'-');
    out.push_back((attrs & FILE_ATTRIBUTE_HIDDEN) ? L'H' : L'-');
    out.push_back((attrs & FILE_ATTRIBUTE_SYSTEM) ? L'S' : L'-');
    out.push_back((attrs & FILE_ATTRIBUTE_ARCHIVE) ? L'A' : L'-');
    out.push_back((attrs & FILE_ATTRIBUTE_COMPRESSED) ? L'C' : L'-');
    return out;
}

inline bool isKeyDown(Windows::System::VirtualKey key) {
    const auto state = Microsoft::UI::Input::InputKeyboardSource::GetKeyStateForCurrentThread(key);
    return (state & Windows::UI::Core::CoreVirtualKeyStates::Down) == Windows::UI::Core::CoreVirtualKeyStates::Down;
}

inline Microsoft::UI::Xaml::Media::SolidColorBrush makeBrush(blitter::model::RgbColor c) {
    return Microsoft::UI::Xaml::Media::SolidColorBrush(Windows::UI::ColorHelper::FromArgb(255, c.r, c.g, c.b));
}

inline void applyAppIcon(Microsoft::UI::Windowing::AppWindow const& aw) {
    if (!aw) return;
    wchar_t exePath[MAX_PATH]{};
    std::wstring icoPath;
    if (GetModuleFileNameW(nullptr, exePath, MAX_PATH) > 0) {
        icoPath = blitter::core::Paths::join(blitter::core::Paths::parent(exePath), L"BlitterApp.ico");
        if (GetFileAttributesW(icoPath.c_str()) != INVALID_FILE_ATTRIBUTES) {
            aw.SetIcon(hstring(icoPath));
        }
    }
    const HWND hwnd = reinterpret_cast<HWND>(static_cast<std::uintptr_t>(aw.Id().Value));
    if (hwnd && IsWindow(hwnd)) {
        HINSTANCE hInst = GetModuleHandleW(nullptr);
        HICON bigIcon = static_cast<HICON>(LoadImageW(
            hInst, MAKEINTRESOURCEW(1), IMAGE_ICON,
            GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON), LR_SHARED));
        HICON smallIcon = static_cast<HICON>(LoadImageW(
            hInst, MAKEINTRESOURCEW(1), IMAGE_ICON,
            GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), LR_SHARED));
        if (!bigIcon && !icoPath.empty()) {
            bigIcon = static_cast<HICON>(LoadImageW(
                nullptr, icoPath.c_str(), IMAGE_ICON,
                GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON), LR_LOADFROMFILE));
        }
        if (!smallIcon && !icoPath.empty()) {
            smallIcon = static_cast<HICON>(LoadImageW(
                nullptr, icoPath.c_str(), IMAGE_ICON,
                GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), LR_LOADFROMFILE));
        }
        if (bigIcon) SendMessageW(hwnd, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(bigIcon));
        if (smallIcon) SendMessageW(hwnd, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(smallIcon));
    }
}

inline bool gitStatusEqual(const blitter::git::FolderGitStatus& a, const blitter::git::FolderGitStatus& b) {
    if (a.isWorkingCopy != b.isWorkingCopy || a.repoRoot != b.repoRoot || a.branch != b.branch ||
        a.ahead != b.ahead || a.behind != b.behind || a.entryStates.size() != b.entryStates.size()) {
        return false;
    }
    for (const auto& [k, v] : a.entryStates) {
        const auto it = b.entryStates.find(k);
        if (it == b.entryStates.end() || it->second.state != v.state ||
            it->second.ahead != v.ahead || it->second.behind != v.behind) {
            return false;
        }
    }
    return true;
}

inline void copyTextToClipboard(const std::wstring& text) {
    if (!OpenClipboard(nullptr)) return;
    EmptyClipboard();
    const std::size_t bytes = (text.size() + 1) * sizeof(wchar_t);
    HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, bytes);
    if (mem) {
        void* dst = GlobalLock(mem);
        if (dst) {
            std::memcpy(dst, text.c_str(), bytes);
            GlobalUnlock(mem);
        }
        SetClipboardData(CF_UNICODETEXT, mem);
    }
    CloseClipboard();
}

inline Microsoft::UI::Xaml::Controls::MenuFlyoutItem makeFlyoutItem(
    const wchar_t* text,
    const wchar_t* glyph,
    std::function<void()> onClick) {
    Microsoft::UI::Xaml::Controls::MenuFlyoutItem item;
    item.Text(text);
    if (glyph != nullptr && glyph[0] != L'\0') {
        Microsoft::UI::Xaml::Controls::FontIcon icon;
        icon.Glyph(glyph);
        item.Icon(icon);
    }
    item.Click([cb = std::move(onClick)](auto&&, auto&&) { if (cb) cb(); });
    return item;
}

template <typename T>
inline T findDataContextInAncestors(Microsoft::UI::Xaml::DependencyObject start) {
    Microsoft::UI::Xaml::DependencyObject cur = start;
    while (cur) {
        if (auto fe = cur.try_as<Microsoft::UI::Xaml::FrameworkElement>()) {
            if (auto dc = fe.DataContext()) {
                if (auto typed = dc.try_as<T>()) return typed;
            }
        }
        cur = Microsoft::UI::Xaml::Media::VisualTreeHelper::GetParent(cur);
    }
    return nullptr;
}

inline Microsoft::UI::Xaml::Controls::TextBox findDescendantTextBox(Microsoft::UI::Xaml::DependencyObject parent) {
    if (!parent) return nullptr;
    const int count = Microsoft::UI::Xaml::Media::VisualTreeHelper::GetChildrenCount(parent);
    for (int i = 0; i < count; ++i) {
        auto child = Microsoft::UI::Xaml::Media::VisualTreeHelper::GetChild(parent, i);
        if (auto tb = child.try_as<Microsoft::UI::Xaml::Controls::TextBox>()) return tb;
        if (auto found = findDescendantTextBox(child)) return found;
    }
    return nullptr;
}

inline bool isTextInputFocused(Microsoft::UI::Xaml::XamlRoot const& xamlRoot) {
    if (!xamlRoot) return false;
    auto focused = Microsoft::UI::Xaml::Input::FocusManager::GetFocusedElement(xamlRoot);
    if (!focused) return false;
    if (focused.try_as<Microsoft::UI::Xaml::Controls::TextBox>() ||
        focused.try_as<Microsoft::UI::Xaml::Controls::ComboBox>() ||
        focused.try_as<Microsoft::UI::Xaml::Controls::RichEditBox>()) {
        return true;
    }
    return false;
}

struct ParsedFavorite {
    std::wstring name; // Display name (custom or inferred from last path segment)
    std::wstring path; // Normalized expanded path
    bool hasCustomName = false;
};

inline ParsedFavorite parseFavoriteEntry(const std::wstring& raw) {
    ParsedFavorite out;
    const auto sep = raw.find(L'|');
    std::wstring rawPath = raw;
    if (sep != std::wstring::npos) {
        out.name = raw.substr(0, sep);
        rawPath = raw.substr(sep + 1);
        out.hasCustomName = !out.name.empty();
    }
    out.path = blitter::core::Paths::normalize(blitter::core::Paths::expandTilde(rawPath));
    if (out.name.empty()) {
        const auto leaf = blitter::core::Paths::fileName(out.path);
        out.name = leaf.empty() ? out.path : leaf;
    }
    return out;
}

inline std::wstring formatFavoriteEntry(const std::wstring& name, const std::wstring& rawPath) {
    const auto normPath = blitter::core::Paths::normalize(rawPath);
    if (normPath.empty()) return {};
    std::wstring cleanName = name;
    cleanName.erase(std::remove(cleanName.begin(), cleanName.end(), L'|'), cleanName.end());
    while (!cleanName.empty() && cleanName.front() == L' ') cleanName.erase(cleanName.begin());
    while (!cleanName.empty() && cleanName.back() == L' ') cleanName.pop_back();
    const auto leaf = blitter::core::Paths::fileName(normPath);
    const auto defaultName = leaf.empty() ? normPath : leaf;
    if (cleanName.empty() || cleanName == defaultName) {
        return normPath;
    }
    return cleanName + L"|" + normPath;
}

inline bool isLikelyGitRepoFast(const std::wstring& folderPath) {
    if (folderPath.empty()) return false;
    // Avoid synchronous network round-trips on UNC paths in context menus.
    if (folderPath.size() >= 2 && folderPath[0] == L'\\' && folderPath[1] == L'\\') {
        return false;
    }
    std::wstring cur = blitter::core::Paths::normalize(folderPath);
    for (int depth = 0; depth < 32 && !cur.empty(); ++depth) {
        const std::wstring dotGit = blitter::core::Paths::join(cur, L".git");
        if (GetFileAttributesW(dotGit.c_str()) != INVALID_FILE_ATTRIBUTES) {
            return true;
        }
        if (blitter::core::Paths::isRoot(cur)) break;
        const auto parent = blitter::core::Paths::parent(cur);
        if (parent == cur) break;
        cur = parent;
    }
    return false;
}

} // namespace winrt::BlitterApp::implementation
