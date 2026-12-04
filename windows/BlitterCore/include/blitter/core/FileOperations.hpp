#pragma once

#include "blitter/core/DirectoryListing.hpp"

#include <cstdint>
#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace blitter::core {

struct FileOpError {
    std::wstring path;
    std::wstring message;
};

struct FileOpProgress {
    std::size_t completedItems = 0;
    std::size_t totalItems = 0;
    std::wstring currentItem;
};

using ProgressCallback = std::function<void(const FileOpProgress&)>;

struct FileOpResult {
    bool cancelled = false;
    std::vector<std::pair<std::wstring, std::wstring>> affectedPairs; // (source, destination)
    std::vector<FileOpError> errors;

    bool ok() const noexcept { return !cancelled && errors.empty(); }
};

struct FileOperations {
    static FileOpResult copyItems(
        const std::vector<std::wstring>& sources,
        const std::wstring& destinationFolder,
        const ProgressCallback& onProgress = {},
        const CancellationFlag* cancel = nullptr);

    static FileOpResult moveItems(
        const std::vector<std::wstring>& sources,
        const std::wstring& destinationFolder,
        const ProgressCallback& onProgress = {},
        const CancellationFlag* cancel = nullptr);

    static FileOpResult renameItem(
        const std::wstring& sourcePath,
        const std::wstring& newName);

    static FileOpResult createFolder(
        const std::wstring& parentFolder,
        const std::wstring& folderName);

    /// Safe delete: moves items to the Windows Recycle Bin (FOF_ALLOWUNDO).
    static FileOpResult moveToRecycleBin(const std::vector<std::wstring>& paths);

    /// Permanent delete (skips Recycle Bin).
    static FileOpResult deleteImmediately(
        const std::vector<std::wstring>& paths,
        const ProgressCallback& onProgress = {},
        const CancellationFlag* cancel = nullptr);

    /// Fast recursive folder size measurement using FindFirstFileExW.
    static std::int64_t calculateFolderSize(
        const std::wstring& folderPath,
        const CancellationFlag* cancel = nullptr);
};

} // namespace blitter::core
