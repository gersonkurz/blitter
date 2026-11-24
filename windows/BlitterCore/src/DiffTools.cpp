#include "blitter/core/DiffTools.hpp"

#include <Windows.h>
#include <shellapi.h>

#include <filesystem>
#include <vector>

namespace blitter::core {

namespace {

bool fileExists(const std::wstring& path) {
    const DWORD attrs = GetFileAttributesW(path.c_str());
    return attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_DIRECTORY) == 0;
}

std::wstring replaceAll(std::wstring text, std::wstring_view from, std::wstring_view to) {
    std::size_t pos = 0;
    while ((pos = text.find(from, pos)) != std::wstring::npos) {
        text.replace(pos, from.size(), to);
        pos += to.size();
    }
    return text;
}

std::wstring findOnPath(const wchar_t* exeName) {
    wchar_t buf[MAX_PATH]{};
    const DWORD n = SearchPathW(nullptr, exeName, nullptr, MAX_PATH, buf, nullptr);
    if (n > 0 && n < MAX_PATH) {
        return std::wstring(buf, n);
    }
    return {};
}

} // namespace

std::optional<DiffToolInfo> DiffTools::detectAuto() {
    const std::vector<DiffToolInfo> candidates = {
        {L"Beyond Compare", L"C:\\Program Files\\Beyond Compare 5\\BCompare.exe", L"\"{left}\" \"{right}\""},
        {L"Beyond Compare", L"C:\\Program Files\\Beyond Compare 4\\BCompare.exe", L"\"{left}\" \"{right}\""},
        {L"WinMerge", L"C:\\Program Files\\WinMerge\\WinMergeU.exe", L"/u \"{left}\" \"{right}\""},
        {L"WinMerge", L"C:\\Program Files (x86)\\WinMerge\\WinMergeU.exe", L"/u \"{left}\" \"{right}\""},
    };
    for (const auto& cand : candidates) {
        if (fileExists(cand.executablePath)) {
            return cand;
        }
    }
    if (auto bc = findOnPath(L"BCompare.exe"); !bc.empty()) {
        return DiffToolInfo{L"Beyond Compare", bc, L"\"{left}\" \"{right}\""};
    }
    if (auto wm = findOnPath(L"WinMergeU.exe"); !wm.empty()) {
        return DiffToolInfo{L"WinMerge", wm, L"/u \"{left}\" \"{right}\""};
    }
    if (auto code = findOnPath(L"code.cmd"); !code.empty()) {
        return DiffToolInfo{L"Visual Studio Code", code, L"--diff \"{left}\" \"{right}\""};
    }
    return std::nullopt;
}

bool DiffTools::launchCompare(const std::wstring& leftPath, const std::wstring& rightPath, const std::wstring& configuredTool) {
    DiffToolInfo tool;
    if (configuredTool.empty() || configuredTool == L"auto") {
        const auto detected = detectAuto();
        if (!detected.has_value()) {
            return false;
        }
        tool = *detected;
    } else {
        tool.executablePath = configuredTool;
        tool.argumentsTemplate = L"\"{left}\" \"{right}\"";
    }

    auto args = replaceAll(tool.argumentsTemplate, L"{left}", leftPath);
    args = replaceAll(args, L"{right}", rightPath);

    const auto rc = reinterpret_cast<std::intptr_t>(
        ShellExecuteW(nullptr, L"open", tool.executablePath.c_str(), args.c_str(), nullptr, SW_SHOWNORMAL));
    return rc > 32;
}

} // namespace blitter::core
