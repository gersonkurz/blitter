#pragma once

#include <atomic>
#include <cstdint>
#include <string>
#include <vector>

namespace blitter::core {

enum class EntryKind {
    File,
    Directory,
    Symlink,
    Other,
};

struct DirectoryEntry {
    std::wstring name;
    EntryKind kind = EntryKind::File;
    std::int64_t size = 0;
    std::int64_t modifiedEpochSeconds = 0;
    bool isHidden = false;
    bool isDataless = false;
    bool isReadOnly = false;
    bool isSystem = false;
    std::uint32_t attributes = 0;
    std::uint32_t win32Error = 0;

    bool isExecutable() const noexcept;
};

class CancellationFlag {
public:
    void cancel() noexcept { cancelled_.store(true, std::memory_order_relaxed); }
    bool isCancelled() const noexcept { return cancelled_.load(std::memory_order_relaxed); }

private:
    std::atomic<bool> cancelled_{false};
};

struct ListingOutcome {
    std::vector<DirectoryEntry> entries;
    bool cancelled = false;
    std::uint32_t win32Error = 0;
    std::wstring errorMessage;
};

/// Fast, non-hydrating Win32 directory enumeration using FindFirstFileExW
/// (FindExInfoBasic + FIND_FIRST_EX_LARGE_FETCH).
ListingOutcome listDirectory(const std::wstring& folderPath, const CancellationFlag* cancel = nullptr);

} // namespace blitter::core
