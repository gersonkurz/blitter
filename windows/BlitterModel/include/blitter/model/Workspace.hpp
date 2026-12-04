#pragma once

#include "blitter/core/DirectoryListing.hpp"
#include "blitter/model/Settings.hpp"
#include "blitter/model/Side.hpp"

#include <functional>
#include <string>
#include <vector>

namespace blitter::model {

/// One Blitter window's two-sided workspace (mirrors Sources/BlitterModel/Workspace.swift).
/// Pure state & commands; zero UI framework dependencies.
class Workspace {
public:
    explicit Workspace(const std::wstring& leftInitialPath, const std::wstring& rightInitialPath);

    Side activeSide() const noexcept { return activeSide_; }
    bool showsHiddenFiles() const noexcept { return showsHiddenFiles_; }
    const Settings& settings() const noexcept { return settings_; }

    const SideState& state(Side side) const noexcept;
    SideState& mutableState(Side side) noexcept;

    void setSettings(Settings settings);
    void activate(Side side);
    void toggleActiveSide();
    void toggleHiddenFiles();

    /// Begins navigation on `side`, updating back/forward history and marking status = Loading.
    /// Returns the normalized destination path for the caller to enumerate off the UI thread.
    std::wstring navigate(Side side, const std::wstring& targetPath, bool recordHistory = true);
    std::optional<std::wstring> goBack(Side side);
    std::optional<std::wstring> goForward(Side side);
    std::optional<std::wstring> goUp(Side side);

    void setSort(Side side, SortColumn column);
    void setSelection(Side side, std::set<std::wstring> names);
    void setQuickFilter(Side side, std::wstring pattern, bool filterMode);
    void clearQuickFilter(Side side);

    /// Applies a completed background directory listing if `folderPath` still matches `side.location`.
    void applyListing(Side side, const std::wstring& folderPath, const core::ListingOutcome& outcome,
                      std::optional<core::FreeSpaceInfo> freeSpace = std::nullopt);

    std::function<void()> onChange;

private:
    void rebuildVisible(Side side);
    void notifyChange();

    Side activeSide_ = Side::Left;
    bool showsHiddenFiles_ = false;
    Settings settings_ = Settings::defaults();
    SideState left_;
    SideState right_;
};

} // namespace blitter::model
