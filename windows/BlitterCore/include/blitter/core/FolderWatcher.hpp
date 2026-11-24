#pragma once

#include <atomic>
#include <functional>
#include <string>
#include <thread>

namespace blitter::core {

/// Non-blocking Win32 ReadDirectoryChangesW folder watcher with clean overlapped shutdown.
class FolderWatcher {
public:
    FolderWatcher() = default;
    ~FolderWatcher();

    FolderWatcher(const FolderWatcher&) = delete;
    FolderWatcher& operator=(const FolderWatcher&) = delete;

    void watch(const std::wstring& folderPath, std::function<void(const std::wstring&)> onChanged);
    void stop();
    const std::wstring& watchedFolder() const noexcept { return watchedFolder_; }

private:
    std::atomic<bool> running_{false};
    void* stopEvent_ = nullptr; // HANDLE
    std::wstring watchedFolder_;
    std::thread thread_;
};

} // namespace blitter::core
