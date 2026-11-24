#include "blitter/core/Paths.hpp"

#include <Windows.h>

#include <algorithm>
#include <cwctype>

namespace blitter::core {

std::wstring Paths::normalize(std::wstring_view path) {
    if (path.empty()) {
        return {};
    }
    std::wstring result(path);
    std::replace(result.begin(), result.end(), L'/', L'\\');

    // Keep drive root "C:\" or UNC prefix "\\" intact; strip redundant trailing slashes elsewhere.
    while (result.size() > 3 && result.back() == L'\\') {
        result.pop_back();
    }
    if (result.size() == 2 && result[1] == L':') {
        result.push_back(L'\\');
    }
    return result;
}

std::wstring Paths::join(std::wstring_view base, std::wstring_view child) {
    if (base.empty()) {
        return normalize(child);
    }
    if (child.empty()) {
        return normalize(base);
    }
    std::wstring out = normalize(base);
    if (!out.empty() && out.back() != L'\\') {
        out.push_back(L'\\');
    }
    out.append(child);
    return normalize(out);
}

bool Paths::isRoot(std::wstring_view path) {
    const auto norm = normalize(path);
    if (norm.empty()) {
        return true;
    }
    // Drive root: "C:\"
    if (norm.size() == 3 && norm[1] == L':' && norm[2] == L'\\') {
        return true;
    }
    // UNC root: "\\server\share"
    if (norm.size() > 2 && norm[0] == L'\\' && norm[1] == L'\\') {
        const auto firstSlash = norm.find(L'\\', 2);
        if (firstSlash == std::wstring::npos) {
            return true;
        }
        const auto secondSlash = norm.find(L'\\', firstSlash + 1);
        return secondSlash == std::wstring::npos;
    }
    return false;
}

std::wstring Paths::parent(std::wstring_view path) {
    const auto norm = normalize(path);
    if (isRoot(norm)) {
        return norm;
    }
    const auto pos = norm.find_last_of(L'\\');
    if (pos == std::wstring::npos) {
        return norm;
    }
    if (pos == 2 && norm[1] == L':') {
        return norm.substr(0, 3); // Keep "C:\"
    }
    return norm.substr(0, pos);
}

std::wstring Paths::fileName(std::wstring_view path) {
    const auto norm = normalize(path);
    if (isRoot(norm)) {
        return norm;
    }
    const auto pos = norm.find_last_of(L'\\');
    if (pos == std::wstring::npos) {
        return norm;
    }
    return norm.substr(pos + 1);
}

std::wstring Paths::extensionLower(std::wstring_view name) {
    const auto dot = name.find_last_of(L'.');
    if (dot == std::wstring_view::npos || dot == 0 || dot + 1 >= name.size()) {
        return {};
    }
    std::wstring ext(name.substr(dot + 1));
    std::transform(ext.begin(), ext.end(), ext.begin(), [](wchar_t ch) {
        return static_cast<wchar_t>(std::towlower(ch));
    });
    return ext;
}

std::wstring Paths::userHomeDir() {
    wchar_t buf[MAX_PATH]{};
    const DWORD len = GetEnvironmentVariableW(L"USERPROFILE", buf, MAX_PATH);
    if (len > 0 && len < MAX_PATH) {
        return normalize(std::wstring_view(buf, len));
    }
    return L"C:\\";
}

std::wstring Paths::expandTilde(std::wstring_view path) {
    if (path.empty()) {
        return {};
    }
    if (path == L"~") {
        return userHomeDir();
    }
    if (path.size() >= 2 && path[0] == L'~' && (path[1] == L'/' || path[1] == L'\\')) {
        return join(userHomeDir(), path.substr(2));
    }
    return normalize(path);
}

std::wstring Paths::defaultSettingsPath() {
    return join(join(join(userHomeDir(), L".config"), L"blitter"), L"settings.toml");
}

} // namespace blitter::core
