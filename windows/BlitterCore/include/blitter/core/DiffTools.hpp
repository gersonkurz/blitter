#pragma once

#include <optional>
#include <string>

namespace blitter::core {

struct DiffToolInfo {
    std::wstring name;
    std::wstring executablePath;
    std::wstring argumentsTemplate; // Uses {left} and {right}
};

struct DiffTools {
    static std::optional<DiffToolInfo> detectAuto();
    static bool launchCompare(const std::wstring& leftPath, const std::wstring& rightPath, const std::wstring& configuredTool = L"auto");
};

} // namespace blitter::core
