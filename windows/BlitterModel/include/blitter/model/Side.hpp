#pragma once

#include "blitter/core/DirectoryListing.hpp"
#include "blitter/core/Volumes.hpp"

#include <cstdint>
#include <optional>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

namespace blitter::model {

enum class Side {
    Left,
    Right,
};

constexpr Side opposite(Side side) noexcept {
    return side == Side::Left ? Side::Right : Side::Left;
}

enum class PaneMode {
    Files,
    Editor,
};

enum class SplitLayoutMode {
    Dual,
    SingleLeft,
    SingleRight,
};

enum class LoadStatus {
    Loading,
    Loaded,
    Failed,
};

enum class SortColumn {
    Name,
    Size,
    Modified,
    Kind,
    Permissions,
};

struct ListSort {
    SortColumn column = SortColumn::Name;
    bool ascending = true;

    bool operator==(const ListSort&) const = default;
};

struct ListedEntry {
    core::DirectoryEntry entry;
    std::wstring kindDescription;

    bool isFolder() const noexcept {
        return entry.kind == core::EntryKind::Directory;
    }
};

struct EntryTotals {
    std::size_t folders = 0;
    std::size_t files = 0;
    std::int64_t bytes = 0;
};

struct QuickFilterState {
    std::wstring pattern;
    bool filterMode = false; // false = highlight mode, true = filter mode
};

struct SideState {
    std::wstring location;
    std::wstring entriesLocation;
    LoadStatus status = LoadStatus::Loading;
    std::wstring errorMessage;

    std::vector<core::DirectoryEntry> allEntries;
    std::vector<ListedEntry> visibleEntries;
    std::unordered_map<std::wstring, std::size_t> visibleIndex;

    ListSort sort;
    std::set<std::wstring> selection;
    EntryTotals totals;
    std::optional<core::FreeSpaceInfo> freeSpace;
    std::uint64_t entriesVersion = 0;

    std::vector<std::wstring> backStack;
    std::vector<std::wstring> forwardStack;
    std::vector<std::wstring> recentFolders;
    std::optional<std::wstring> pendingSelection;

    std::optional<QuickFilterState> quickFilter;
    std::set<std::wstring> highlighted;

    bool canGoBack() const noexcept { return !backStack.empty(); }
    bool canGoForward() const noexcept { return !forwardStack.empty(); }
    bool canGoToParent() const;
    EntryTotals selectedTotals() const;
};

struct PaneState {
    PaneMode mode = PaneMode::Files;
    std::vector<SideState> tabs;
    std::size_t activeTabIndex = 0;

    const SideState& activeTab() const noexcept { return tabs[activeTabIndex]; }
    SideState& mutableActiveTab() noexcept { return tabs[activeTabIndex]; }
};

} // namespace blitter::model
