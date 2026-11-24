#include "blitter/core/FolderWatcher.hpp"

#include <Windows.h>

#include <vector>

namespace blitter::core {

FolderWatcher::~FolderWatcher() {
    stop();
}

void FolderWatcher::watch(const std::wstring& folderPath, std::function<void(const std::wstring&)> onChanged) {
    stop();
    if (folderPath.empty() || !onChanged) {
        return;
    }

    HANDLE stopEvt = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (stopEvt == nullptr) {
        return;
    }
    stopEvent_ = stopEvt;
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
                             FILE_NOTIFY_CHANGE_SIZE | FILE_NOTIFY_CHANGE_LAST_WRITE |
                             FILE_NOTIFY_CHANGE_ATTRIBUTES;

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
                break;
            }
            if (wait == WAIT_OBJECT_0 + 1) {
                DWORD transferred = 0;
                if (GetOverlappedResult(dir, &ov, &transferred, FALSE) && running_.load(std::memory_order_relaxed)) {
                    // Brief coalesce so burst writes trigger a single reload.
                    if (WaitForSingleObject(stopEvt, 120) == WAIT_TIMEOUT) {
                        onChanged(folderPath);
                    }
                }
            } else {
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
}

} // namespace blitter::core
