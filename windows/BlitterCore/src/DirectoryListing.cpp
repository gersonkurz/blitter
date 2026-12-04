#include "blitter/core/DirectoryListing.hpp"
#include "blitter/core/Paths.hpp"

#include <Windows.h>

#include <algorithm>
#include <cwctype>

namespace blitter::core {

namespace {

constexpr std::int64_t kWindowsToUnixEpochDiffSeconds = 11644473600LL;
constexpr std::int64_t kTicksPerSecond = 10000000LL;

std::int64_t fileTimeToUnixSeconds(const FILETIME& ft) noexcept {
    ULARGE_INTEGER uli{};
    uli.LowPart = ft.dwLowDateTime;
    uli.HighPart = ft.dwHighDateTime;
    const auto ticks = static_cast<std::int64_t>(uli.QuadPart);
    return (ticks / kTicksPerSecond) - kWindowsToUnixEpochDiffSeconds;
}

std::wstring formatWin32Error(DWORD code) {
    LPWSTR buffer = nullptr;
    const DWORD flags = FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS;
    const DWORD len = FormatMessageW(flags, nullptr, code, 0, reinterpret_cast<LPWSTR>(&buffer), 0, nullptr);
    std::wstring msg;
    if (len > 0 && buffer != nullptr) {
        msg.assign(buffer, len);
        while (!msg.empty() && (msg.back() == L'\r' || msg.back() == L'\n' || msg.back() == L' ')) {
            msg.pop_back();
        }
    } else {
        msg = L"Win32 error " + std::to_wstring(code);
    }
    if (buffer != nullptr) {
        LocalFree(buffer);
    }
    return msg;
}

} // namespace

bool DirectoryEntry::isExecutable() const noexcept {
    if (kind != EntryKind::File) {
        return false;
    }
    const auto ext = Paths::extensionLower(name);
    return ext == L"exe" || ext == L"bat" || ext == L"cmd" || ext == L"com" || ext == L"ps1";
}

ListingOutcome listDirectory(const std::wstring& folderPath, const CancellationFlag* cancel) {
    ListingOutcome result;
    if (cancel != nullptr && cancel->isCancelled()) {
        result.cancelled = true;
        return result;
    }

    std::wstring pattern = Paths::normalize(folderPath);
    if (pattern.empty()) {
        result.win32Error = ERROR_INVALID_NAME;
        result.errorMessage = L"Path is empty";
        return result;
    }
    if (pattern.back() != L'\\') {
        pattern.push_back(L'\\');
    }
    pattern.push_back(L'*');

    WIN32_FIND_DATAW data{};
    HANDLE handle = FindFirstFileExW(
        pattern.c_str(),
        FindExInfoBasic,
        &data,
        FindExSearchNameMatch,
        nullptr,
        FIND_FIRST_EX_LARGE_FETCH);

    if (handle == INVALID_HANDLE_VALUE) {
        const DWORD err = GetLastError();
        if (err == ERROR_FILE_NOT_FOUND || err == ERROR_NO_MORE_FILES) {
            return result; // Empty folder
        }
        result.win32Error = err;
        result.errorMessage = formatWin32Error(err);
        return result;
    }

    result.entries.reserve(256);

    do {
        if (cancel != nullptr && cancel->isCancelled()) {
            FindClose(handle);
            result.entries.clear();
            result.cancelled = true;
            return result;
        }

        const wchar_t* namePtr = data.cFileName;
        if (namePtr[0] == L'.' && (namePtr[1] == L'\0' || (namePtr[1] == L'.' && namePtr[2] == L'\0'))) {
            continue;
        }

        DirectoryEntry entry;
        entry.name = namePtr;
        entry.attributes = data.dwFileAttributes;

        const bool isReparse = (data.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0;
        const bool isDir = (data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
        const bool isSymlinkTag = isReparse &&
            (data.dwReserved0 == IO_REPARSE_TAG_SYMLINK || data.dwReserved0 == IO_REPARSE_TAG_MOUNT_POINT);

        if (isSymlinkTag) {
            entry.kind = EntryKind::Symlink;
        } else if (isDir) {
            entry.kind = EntryKind::Directory;
        } else {
            entry.kind = EntryKind::File;
        }

        if (entry.kind == EntryKind::File || entry.kind == EntryKind::Symlink) {
            ULARGE_INTEGER sz{};
            sz.LowPart = data.nFileSizeLow;
            sz.HighPart = data.nFileSizeHigh;
            entry.size = static_cast<std::int64_t>(sz.QuadPart);
        }

        entry.modifiedEpochSeconds = fileTimeToUnixSeconds(data.ftLastWriteTime);
        entry.isHidden = ((data.dwFileAttributes & FILE_ATTRIBUTE_HIDDEN) != 0) ||
                         (!entry.name.empty() && entry.name.front() == L'.');
        entry.isDataless = (data.dwFileAttributes &
                            (FILE_ATTRIBUTE_OFFLINE | FILE_ATTRIBUTE_RECALL_ON_DATA_ACCESS | FILE_ATTRIBUTE_RECALL_ON_OPEN)) != 0;
        entry.isReadOnly = (data.dwFileAttributes & FILE_ATTRIBUTE_READONLY) != 0;
        entry.isSystem = (data.dwFileAttributes & FILE_ATTRIBUTE_SYSTEM) != 0;

        result.entries.push_back(std::move(entry));
    } while (FindNextFileW(handle, &data) != FALSE);

    const DWORD lastErr = GetLastError();
    FindClose(handle);

    if (lastErr != ERROR_NO_MORE_FILES) {
        result.win32Error = lastErr;
        result.errorMessage = formatWin32Error(lastErr);
    }

    return result;
}

} // namespace blitter::core
