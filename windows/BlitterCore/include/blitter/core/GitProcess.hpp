#pragma once

#include "blitter/core/DirectoryListing.hpp"

#include <optional>
#include <string>
#include <vector>

namespace blitter::core {

struct GitCommandResult {
    int exitCode = -1;
    std::string stdoutUtf8;
    std::string stderrUtf8;
    bool cancelled = false;
    bool launched = false;

    bool ok() const noexcept { return launched && !cancelled && exitCode == 0; }
};

struct GitProcess {
    static std::optional<std::wstring> findGitExecutable();
    static GitCommandResult run(
        const std::wstring& workingDirectory,
        const std::vector<std::wstring>& arguments,
        const CancellationFlag* cancel = nullptr);
};

} // namespace blitter::core
