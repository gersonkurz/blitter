#pragma once

#include "blitter/core/DirectoryListing.hpp"
#include "blitter/model/Settings.hpp"
#include "blitter/model/Side.hpp"

#include <array>
#include <functional>
#include <optional>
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

    /// Active tab state for `side`.
    const SideState& state(Side side) const noexcept;
    SideState& mutableState(Side side) noexcept;

    /// Per-side tab management.
    std::size_t tabCount(Side side) const noexcept;
    std::size_t activeTabIndex(Side side) const noexcept;
    const SideState& tabState(Side side, std::size_t index) const;
    std::wstring tabTitle(Side side, std::size_t index) const;
    std::size_t newTab(Side side, std::optional<std::wstring> initialPath = std::nullopt);
    bool closeTab(Side side, std::size_t index);
    bool closeActiveTab(Side side);
    void closeOtherTabs(Side side, std::size_t keepIndex);
    void selectTab(Side side, std::size_t index);
    void nextTab(Side side);
    void prevTab(Side side);
    void restoreTabs(Side side, const std::vector<std::wstring>& paths, std::size_t activeIndex);

    /// Pane mode (`Files` vs `Editor`) and customizable split layout / ratios.
    PaneMode paneMode(Side side) const noexcept;
    void setPaneMode(Side side, PaneMode mode);
    void togglePaneMode(Side side);

    SplitLayoutMode splitLayout() const noexcept { return splitLayout_; }
    void setSplitLayout(SplitLayoutMode layout);
    void toggleSinglePane();

    double splitRatio() const noexcept;
    void setSplitRatio(double ratio);
    void resetSplitRatio();
    double splitRatioFor(PaneMode left, PaneMode right) const noexcept;
    void setSplitRatioFor(PaneMode left, PaneMode right, double ratio);
    static double defaultSplitRatioFor(PaneMode left, PaneMode right) noexcept;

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
    const PaneState& pane(Side side) const noexcept;
    PaneState& mutablePane(Side side) noexcept;
    static std::size_t ratioIndex(PaneMode left, PaneMode right) noexcept;
    void rebuildVisibleForState(SideState& st);
    void rebuildVisible(Side side);
    void notifyChange();

    Side activeSide_ = Side::Left;
    bool showsHiddenFiles_ = false;
    Settings settings_ = Settings::defaults();
    PaneState leftPane_;
    PaneState rightPane_;
    SplitLayoutMode splitLayout_ = SplitLayoutMode::Dual;
    std::array<double, 4> splitRatios_ = {0.50, 0.28, 0.72, 0.50};
};

} // namespace blitter::model
