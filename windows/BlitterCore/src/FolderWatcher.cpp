#include "blitter/core/FolderWatcher.hpp"

#include <Windows.h>

#include <algorithm>
#include <cwctype>
#include <vector>

namespace blitter::core {

namespace {

bool isIgnoredGitNoise(const BYTE* buffer, DWORD bytesTransferred) {
    if (bytesTransferred == 0) {
        return false;
    }
    bool sawNonGit = false;
    DWORD offset = 0;
    while (offset < bytesTransferred) {
        const auto* info = reinterpret_cast<const FILE_NOTIFY_INFORMATION*>(buffer + offset);
        std::wstring name(info->FileName, info->FileNameLength / sizeof(wchar_t));
        std::transform(name.begin(), name.end(), name.begin(), [](wchar_t c) {
            return static_cast<wchar_t>(std::towlower(c));
        });
        if (name != L".git" && !name.starts_with(L".git\\")) {
            sawNonGit = true;
            break;
        }
        if (info->NextEntryOffset == 0) {
            break;
        }
        offset += info->NextEntryOffset;
    }
    return !sawNonGit;
}

} // namespace

FolderWatcher::~FolderWatcher() {
    stop();
}

void FolderWatcher::watch(const std::wstring& folderPath, std::function<void(const std::wstring&)> onChanged) {
    if (running_.load(std::memory_order_relaxed) && watchedFolder_ == folderPath) {
        return; // Already watching this exact folder; do not restart.
    }
    stop();
    if (folderPath.empty() || !onChanged) {
        return;
    }

    HANDLE stopEvt = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (stopEvt == nullptr) {
        return;
    }
    stopEvent_ = stopEvt;
    watchedFolder_ = folderPath;
    running_.store(true, std::memory_order_relaxed);

    thread_ = std::thread([this, folderPath, onChanged = std::move(onChanged), stopEvt]() {
        HANDLE dir = CreateFileW(
            folderPath.c_str(),
            FILE_LIST_DIRECTORY,
            FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
            nullptr,
            OPEN_EXISTING,
            FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OVERLAPPED,
            nullptr);

        if (dir == INVALID_HANDLE_VALUE) {
            return;
        }

        HANDLE ioEvt = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        if (ioEvt == nullptr) {
            CloseHandle(dir);
            return;
        }

        std::vector<BYTE> buffer(16384);
        const DWORD filter = FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_DIR_NAME |
                             FILE_NOTIFY_CHANGE_SIZE | FILE_NOTIFY_CHANGE_LAST_WRITE;

        while (running_.load(std::memory_order_relaxed)) {
            ResetEvent(ioEvt);
            OVERLAPPED ov{};
            ov.hEvent = ioEvt;

            DWORD bytesReturned = 0;
            const BOOL ok = ReadDirectoryChangesW(
                dir,
                buffer.data(),
                static_cast<DWORD>(buffer.size()),
                FALSE,
                filter,
                &bytesReturned,
                &ov,
                nullptr);

            if (!ok && GetLastError() != ERROR_IO_PENDING) {
                break;
            }

            HANDLE handles[2] = {stopEvt, ioEvt};
            const DWORD wait = WaitForMultipleObjects(2, handles, FALSE, INFINITE);
            if (wait == WAIT_OBJECT_0) {
                CancelIoEx(dir, &ov);
                DWORD transferred = 0;
                GetOverlappedResult(dir, &ov, &transferred, TRUE);
                break;
            }
            if (wait == WAIT_OBJECT_0 + 1) {
                DWORD transferred = 0;
                if (GetOverlappedResult(dir, &ov, &transferred, FALSE) && running_.load(std::memory_order_relaxed)) {
                    if (isIgnoredGitNoise(buffer.data(), transferred)) {
                        continue;
                    }
                    // Coalesce burst writes into a single reload.
                    if (WaitForSingleObject(stopEvt, 250) == WAIT_TIMEOUT) {
                        onChanged(folderPath);
                    }
                }
            } else {
                CancelIoEx(dir, &ov);
                DWORD transferred = 0;
                GetOverlappedResult(dir, &ov, &transferred, TRUE);
                break;
            }
        }

        CloseHandle(ioEvt);
        CloseHandle(dir);
    });
}

void FolderWatcher::stop() {
    running_.store(false, std::memory_order_relaxed);
    if (stopEvent_ != nullptr) {
        SetEvent(static_cast<HANDLE>(stopEvent_));
    }
    if (thread_.joinable()) {
        thread_.join();
    }
    if (stopEvent_ != nullptr) {
        CloseHandle(static_cast<HANDLE>(stopEvent_));
        stopEvent_ = nullptr;
    }
    watchedFolder_.clear();
}

} // namespace blitter::core
