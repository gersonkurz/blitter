#include "blitter/core/FileOperations.hpp"
#include "blitter/core/Paths.hpp"

#include <Windows.h>
#include <objbase.h>
#include <shellapi.h>

#include <filesystem>

namespace blitter::core {

namespace {

bool pathsEqualInsensitive(const std::wstring& a, const std::wstring& b) {
    return CompareStringOrdinal(a.c_str(), -1, b.c_str(), -1, TRUE) == CSTR_EQUAL;
}

bool isSameOrDescendant(const std::wstring& ancestor, const std::wstring& candidate) {
    if (pathsEqualInsensitive(ancestor, candidate)) {
        return true;
    }
    std::wstring prefix = ancestor;
    if (!prefix.empty() && prefix.back() != L'\\') {
        prefix.push_back(L'\\');
    }
    if (candidate.size() < prefix.size()) {
        return false;
    }
    return CompareStringOrdinal(
               candidate.c_str(),
               static_cast<int>(prefix.size()),
               prefix.c_str(),
               static_cast<int>(prefix.size()),
               TRUE) == CSTR_EQUAL;
}

DWORD CALLBACK copyCancelRoutine(
    LARGE_INTEGER, LARGE_INTEGER, LARGE_INTEGER, LARGE_INTEGER,
    DWORD, DWORD, HANDLE, HANDLE, LPVOID lpData) noexcept {
    const auto* cancel = static_cast<const CancellationFlag*>(lpData);
    if (cancel && cancel->isCancelled()) {
        return PROGRESS_CANCEL;
    }
    return PROGRESS_CONTINUE;
}

std::wstring formatLastError(DWORD code) {
    LPWSTR buf = nullptr;
    const DWORD len = FormatMessageW(
        FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
        nullptr, code, 0, reinterpret_cast<LPWSTR>(&buf), 0, nullptr);
    std::wstring msg;
    if (len > 0 && buf != nullptr) {
        msg.assign(buf, len);
        while (!msg.empty() && (msg.back() == L'\r' || msg.back() == L'\n' || msg.back() == L' ')) {
            msg.pop_back();
        }
    } else {
        msg = L"Win32 error " + std::to_wstring(code);
    }
    if (buf != nullptr) {
        LocalFree(buf);
    }
    return msg;
}

bool copyRecursive(const std::wstring& src, const std::wstring& dst, const CancellationFlag* cancel, std::wstring& errorOut) {
    if (cancel && cancel->isCancelled()) {
        return false;
    }
    const DWORD attrs = GetFileAttributesW(src.c_str());
    if (attrs == INVALID_FILE_ATTRIBUTES) {
        errorOut = formatLastError(GetLastError());
        return false;
    }

    if ((attrs & FILE_ATTRIBUTE_DIRECTORY) != 0) {
        if (!CreateDirectoryW(dst.c_str(), nullptr)) {
            const DWORD err = GetLastError();
            if (err != ERROR_ALREADY_EXISTS) {
                errorOut = formatLastError(err);
                return false;
            }
        }
        const auto listing = listDirectory(src, cancel);
        if (listing.cancelled) {
            return false;
        }
        if (listing.win32Error != 0) {
            errorOut = listing.errorMessage;
            return false;
        }
        for (const auto& entry : listing.entries) {
            if (cancel && cancel->isCancelled()) {
                return false;
            }
            const auto childSrc = Paths::join(src, entry.name);
            const auto childDst = Paths::join(dst, entry.name);
            if (!copyRecursive(childSrc, childDst, cancel, errorOut)) {
                return false;
            }
        }
        return true;
    }

    if (!CopyFileExW(
            src.c_str(),
            dst.c_str(),
            cancel ? &copyCancelRoutine : nullptr,
            const_cast<CancellationFlag*>(cancel),
            nullptr,
            0)) {
        const DWORD err = GetLastError();
        if (err != ERROR_REQUEST_ABORTED) {
            errorOut = formatLastError(err);
        }
        return false;
    }
    return true;
}

bool deleteRecursive(const std::wstring& target, const CancellationFlag* cancel, std::wstring& errorOut) {
    if (cancel && cancel->isCancelled()) {
        return false;
    }
    const DWORD attrs = GetFileAttributesW(target.c_str());
    if (attrs == INVALID_FILE_ATTRIBUTES) {
        errorOut = formatLastError(GetLastError());
        return false;
    }
    if ((attrs & FILE_ATTRIBUTE_READONLY) != 0) {
        SetFileAttributesW(target.c_str(), attrs & ~FILE_ATTRIBUTE_READONLY);
    }

    if ((attrs & FILE_ATTRIBUTE_DIRECTORY) != 0 && (attrs & FILE_ATTRIBUTE_REPARSE_POINT) == 0) {
        const auto listing = listDirectory(target, cancel);
        if (listing.cancelled) {
            return false;
        }
        for (const auto& entry : listing.entries) {
            if (!deleteRecursive(Paths::join(target, entry.name), cancel, errorOut)) {
                return false;
            }
        }
        if (!RemoveDirectoryW(target.c_str())) {
            errorOut = formatLastError(GetLastError());
            return false;
        }
        return true;
    }

    if ((attrs & FILE_ATTRIBUTE_DIRECTORY) != 0) {
        if (!RemoveDirectoryW(target.c_str())) {
            errorOut = formatLastError(GetLastError());
            return false;
        }
        return true;
    }

    if (!DeleteFileW(target.c_str())) {
        errorOut = formatLastError(GetLastError());
        return false;
    }
    return true;
}

} // namespace

FileOpResult FileOperations::copyItems(
    const std::vector<std::wstring>& sources,
    const std::wstring& destinationFolder,
    const ProgressCallback& onProgress,
    const CancellationFlag* cancel) {
    FileOpResult result;
    const auto destNorm = Paths::normalize(destinationFolder);
    FileOpProgress prog{0, sources.size(), {}};

    for (const auto& rawSrc : sources) {
        if (cancel && cancel->isCancelled()) {
            result.cancelled = true;
            break;
        }
        const auto src = Paths::normalize(rawSrc);
        const auto name = Paths::fileName(src);
        const auto dst = Paths::join(destNorm, name);

        prog.currentItem = name;
        if (onProgress) onProgress(prog);

        if (pathsEqualInsensitive(src, dst)) {
            result.errors.push_back({src, L"Source and destination are the same"});
            ++prog.completedItems;
            continue;
        }
        if (isSameOrDescendant(src, destNorm)) {
            result.errors.push_back({src, L"Cannot copy a folder into itself"});
            ++prog.completedItems;
            continue;
        }

        std::wstring err;
        if (copyRecursive(src, dst, cancel, err)) {
            result.affectedPairs.emplace_back(src, dst);
        } else if (cancel && cancel->isCancelled()) {
            result.cancelled = true;
            break;
        } else {
            result.errors.push_back({src, err});
        }
        ++prog.completedItems;
        if (onProgress) onProgress(prog);
    }
    return result;
}

FileOpResult FileOperations::moveItems(
    const std::vector<std::wstring>& sources,
    const std::wstring& destinationFolder,
    const ProgressCallback& onProgress,
    const CancellationFlag* cancel) {
    FileOpResult result;
    const auto destNorm = Paths::normalize(destinationFolder);
    FileOpProgress prog{0, sources.size(), {}};

    for (const auto& rawSrc : sources) {
        if (cancel && cancel->isCancelled()) {
            result.cancelled = true;
            break;
        }
        const auto src = Paths::normalize(rawSrc);
        const auto name = Paths::fileName(src);
        const auto dst = Paths::join(destNorm, name);

        prog.currentItem = name;
        if (onProgress) onProgress(prog);

        if (pathsEqualInsensitive(src, dst)) {
            ++prog.completedItems;
            continue;
        }
        if (isSameOrDescendant(src, destNorm)) {
            result.errors.push_back({src, L"Cannot move a folder into itself"});
            ++prog.completedItems;
            continue;
        }

        if (MoveFileExW(src.c_str(), dst.c_str(), MOVEFILE_COPY_ALLOWED | MOVEFILE_WRITE_THROUGH)) {
            result.affectedPairs.emplace_back(src, dst);
        } else {
            const DWORD errCode = GetLastError();
            if (errCode == ERROR_NOT_SAME_DEVICE) {
                // Cross-volume directory move fallback: copy then delete.
                std::wstring err;
                if (copyRecursive(src, dst, cancel, err)) {
                    std::wstring delErr;
                    if (deleteRecursive(src, cancel, delErr)) {
                        result.affectedPairs.emplace_back(src, dst);
                    } else {
                        result.errors.push_back({src, delErr});
                    }
                } else if (cancel && cancel->isCancelled()) {
                    result.cancelled = true;
                    break;
                } else {
                    result.errors.push_back({src, err.empty() ? formatLastError(errCode) : err});
                }
            } else {
                result.errors.push_back({src, formatLastError(errCode)});
            }
        }
        ++prog.completedItems;
        if (onProgress) onProgress(prog);
    }
    return result;
}

FileOpResult FileOperations::renameItem(const std::wstring& sourcePath, const std::wstring& newName) {
    FileOpResult result;
    if (newName.empty() || newName.find_first_of(L"\\/:*?\"<>|") != std::wstring::npos) {
        result.errors.push_back({sourcePath, L"Invalid file name"});
        return result;
    }
    const auto src = Paths::normalize(sourcePath);
    const auto dst = Paths::join(Paths::parent(src), newName);
    if (src == dst) {
        return result;
    }
    if (!MoveFileExW(src.c_str(), dst.c_str(), 0)) {
        result.errors.push_back({src, formatLastError(GetLastError())});
    } else {
        result.affectedPairs.emplace_back(src, dst);
    }
    return result;
}

FileOpResult FileOperations::createFolder(const std::wstring& parentFolder, const std::wstring& folderName) {
    FileOpResult result;
    if (folderName.empty() || folderName.find_first_of(L"\\/:*?\"<>|") != std::wstring::npos) {
        result.errors.push_back({parentFolder, L"Invalid folder name"});
        return result;
    }
    const auto target = Paths::join(Paths::normalize(parentFolder), folderName);
    if (!CreateDirectoryW(target.c_str(), nullptr)) {
        result.errors.push_back({target, formatLastError(GetLastError())});
    } else {
        result.affectedPairs.emplace_back(parentFolder, target);
    }
    return result;
}

FileOpResult FileOperations::moveToRecycleBin(const std::vector<std::wstring>& paths) {
    FileOpResult result;
    if (paths.empty()) {
        return result;
    }

    // SHFileOperationW expects a double-null-terminated list of paths.
    std::wstring doubleNull;
    for (const auto& p : paths) {
        const auto norm = Paths::normalize(p);
        doubleNull.append(norm);
        doubleNull.push_back(L'\0');
    }
    doubleNull.push_back(L'\0');

    SHFILEOPSTRUCTW op{};
    op.wFunc = FO_DELETE;
    op.pFrom = doubleNull.c_str();
    op.fFlags = FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_SILENT | FOF_NOERRORUI;

    const HRESULT hrCom = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    const int rc = SHFileOperationW(&op);
    if (SUCCEEDED(hrCom)) {
        CoUninitialize();
    }
    if (rc != 0) {
        result.errors.push_back({paths.front(), L"Recycle Bin operation failed (code " + std::to_wstring(rc) + L")"});
    } else if (op.fAnyOperationsAborted) {
        result.cancelled = true;
    } else {
        for (const auto& p : paths) {
            result.affectedPairs.emplace_back(Paths::normalize(p), L"RecycleBin");
        }
    }
    return result;
}

FileOpResult FileOperations::deleteImmediately(
    const std::vector<std::wstring>& paths,
    const ProgressCallback& onProgress,
    const CancellationFlag* cancel) {
    FileOpResult result;
    FileOpProgress prog{0, paths.size(), {}};

    for (const auto& rawPath : paths) {
        if (cancel && cancel->isCancelled()) {
            result.cancelled = true;
            break;
        }
        const auto target = Paths::normalize(rawPath);
        prog.currentItem = Paths::fileName(target);
        if (onProgress) onProgress(prog);

        std::wstring err;
        if (deleteRecursive(target, cancel, err)) {
            result.affectedPairs.emplace_back(target, L"");
        } else if (cancel && cancel->isCancelled()) {
            result.cancelled = true;
            break;
        } else {
            result.errors.push_back({target, err});
        }
        ++prog.completedItems;
        if (onProgress) onProgress(prog);
    }
    return result;
}

std::int64_t FileOperations::calculateFolderSize(const std::wstring& folderPath, const CancellationFlag* cancel) {
    if (cancel && cancel->isCancelled()) {
        return 0;
    }
    std::int64_t total = 0;
    const auto listing = listDirectory(folderPath, cancel);
    if (listing.cancelled || listing.win32Error != 0) {
        return 0;
    }
    for (const auto& entry : listing.entries) {
        if (cancel && cancel->isCancelled()) {
            return total;
        }
        if (entry.kind == EntryKind::Directory) {
            total += calculateFolderSize(Paths::join(folderPath, entry.name), cancel);
        } else if (entry.kind == EntryKind::File) {
            total += entry.size;
        }
    }
    return total;
}

} // namespace blitter::core
