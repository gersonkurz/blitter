#include "blitter/model/Workspace.hpp"
#include "blitter/core/Paths.hpp"
#include "blitter/model/QuickFilter.hpp"
#include "blitter/model/Sorting.hpp"

namespace blitter::model {

bool SideState::canGoToParent() const {
    return !core::Paths::isRoot(location);
}

EntryTotals SideState::selectedTotals() const {
    EntryTotals result;
    for (const auto& name : selection) {
        const auto it = visibleIndex.find(name);
        if (it == visibleIndex.end() || it->second >= visibleEntries.size()) {
            continue;
        }
        const auto& entry = visibleEntries[it->second].entry;
        if (entry.kind == core::EntryKind::Directory) {
            ++result.folders;
        } else {
            ++result.files;
            result.bytes += entry.size;
        }
    }
    return result;
}

Workspace::Workspace(const std::wstring& leftInitialPath, const std::wstring& rightInitialPath) {
    left_.location = core::Paths::normalize(leftInitialPath);
    left_.entriesLocation = left_.location;
    right_.location = core::Paths::normalize(rightInitialPath);
    right_.entriesLocation = right_.location;
}

const SideState& Workspace::state(Side side) const noexcept {
    return side == Side::Left ? left_ : right_;
}

SideState& Workspace::mutableState(Side side) noexcept {
    return side == Side::Left ? left_ : right_;
}

void Workspace::setSettings(Settings settings) {
    settings_ = std::move(settings);
    notifyChange();
}

void Workspace::activate(Side side) {
    if (activeSide_ == side) {
        return;
    }
    activeSide_ = side;
    notifyChange();
}

void Workspace::toggleActiveSide() {
    activate(opposite(activeSide_));
}

void Workspace::toggleHiddenFiles() {
    showsHiddenFiles_ = !showsHiddenFiles_;
    rebuildVisible(Side::Left);
    rebuildVisible(Side::Right);
    notifyChange();
}

std::wstring Workspace::navigate(Side side, const std::wstring& targetPath, bool recordHistory) {
    auto& st = mutableState(side);
    const auto normalized = core::Paths::normalize(core::Paths::expandTilde(targetPath));
    if (normalized.empty()) {
        return st.location;
    }
    if (recordHistory && !st.location.empty() && st.location != normalized) {
        st.backStack.push_back(st.location);
        st.forwardStack.clear();
    }
    st.recentFolders.erase(std::remove(st.recentFolders.begin(), st.recentFolders.end(), normalized), st.recentFolders.end());
    st.recentFolders.insert(st.recentFolders.begin(), normalized);
    if (st.recentFolders.size() > 20) st.recentFolders.resize(20);
    st.location = normalized;
    st.status = LoadStatus::Loading;
    st.errorMessage.clear();
    st.quickFilter.reset();
    st.highlighted.clear();
    notifyChange();
    return normalized;
}

std::optional<std::wstring> Workspace::goBack(Side side) {
    auto& st = mutableState(side);
    if (st.backStack.empty()) {
        return std::nullopt;
    }
    const auto dest = st.backStack.back();
    st.backStack.pop_back();
    st.forwardStack.push_back(st.location);
    st.location = dest;
    st.status = LoadStatus::Loading;
    st.errorMessage.clear();
    st.quickFilter.reset();
    st.highlighted.clear();
    notifyChange();
    return dest;
}

std::optional<std::wstring> Workspace::goForward(Side side) {
    auto& st = mutableState(side);
    if (st.forwardStack.empty()) {
        return std::nullopt;
    }
    const auto dest = st.forwardStack.back();
    st.forwardStack.pop_back();
    st.backStack.push_back(st.location);
    st.location = dest;
    st.status = LoadStatus::Loading;
    st.errorMessage.clear();
    st.quickFilter.reset();
    st.highlighted.clear();
    notifyChange();
    return dest;
}

std::optional<std::wstring> Workspace::goUp(Side side) {
    auto& st = mutableState(side);
    if (!st.canGoToParent()) {
        return std::nullopt;
    }
    const auto childName = core::Paths::fileName(st.location);
    const auto parentPath = core::Paths::parent(st.location);
    st.pendingSelection = childName;
    return navigate(side, parentPath, true);
}

void Workspace::setSort(Side side, SortColumn column) {
    auto& st = mutableState(side);
    if (st.sort.column == column) {
        st.sort.ascending = !st.sort.ascending;
    } else {
        st.sort.column = column;
        st.sort.ascending = true;
    }
    rebuildVisible(side);
    notifyChange();
}

void Workspace::setSelection(Side side, std::set<std::wstring> names) {
    auto& st = mutableState(side);
    st.selection = std::move(names);
    notifyChange();
}

void Workspace::setQuickFilter(Side side, std::wstring pattern, bool filterMode) {
    auto& st = mutableState(side);
    if (pattern.empty() && !filterMode) {
        clearQuickFilter(side);
        return;
    }
    st.quickFilter = QuickFilterState{std::move(pattern), filterMode};
    rebuildVisible(side);
    notifyChange();
}

void Workspace::clearQuickFilter(Side side) {
    auto& st = mutableState(side);
    if (!st.quickFilter.has_value()) {
        return;
    }
    st.quickFilter.reset();
    st.highlighted.clear();
    rebuildVisible(side);
    notifyChange();
}

void Workspace::applyListing(Side side, const std::wstring& folderPath, const core::ListingOutcome& outcome,
                             std::optional<core::FreeSpaceInfo> freeSpace) {
    auto& st = mutableState(side);
    if (outcome.cancelled || core::Paths::normalize(folderPath) != st.location) {
        return;
    }

    if (outcome.win32Error != 0) {
        st.status = LoadStatus::Failed;
        st.errorMessage = outcome.errorMessage;
        notifyChange();
        return;
    }

    const bool sameLocation = (st.entriesLocation == st.location && st.status == LoadStatus::Loaded);
    st.entriesLocation = st.location;
    st.status = LoadStatus::Loaded;
    st.errorMessage.clear();
    st.freeSpace = std::move(freeSpace);

    std::optional<std::wstring> filterPattern;
    if (st.quickFilter.has_value() && st.quickFilter->filterMode) {
        filterPattern = st.quickFilter->pattern;
    }
    auto newVisible = Listing::visibleEntries(outcome.entries, showsHiddenFiles_, st.sort, filterPattern);

    bool visibleUnchanged = sameLocation && (st.visibleEntries.size() == newVisible.size());
    if (visibleUnchanged) {
        for (std::size_t i = 0; i < st.visibleEntries.size(); ++i) {
            const auto& a = st.visibleEntries[i].entry;
            const auto& b = newVisible[i].entry;
            if (a.name != b.name || a.kind != b.kind || a.size != b.size ||
                a.modifiedEpochSeconds != b.modifiedEpochSeconds || a.isHidden != b.isHidden) {
                visibleUnchanged = false;
                break;
            }
        }
    }

    st.allEntries = outcome.entries;
    if (!visibleUnchanged) {
        st.visibleEntries = std::move(newVisible);
        st.visibleIndex.clear();
        st.visibleIndex.reserve(st.visibleEntries.size());
        for (std::size_t i = 0; i < st.visibleEntries.size(); ++i) {
            st.visibleIndex[st.visibleEntries[i].entry.name] = i;
        }
        st.totals = Listing::computeTotals(st.visibleEntries);
        ++st.entriesVersion;

        st.highlighted.clear();
        if (st.quickFilter.has_value() && !st.quickFilter->filterMode) {
            QuickFilterMatcher matcher(st.quickFilter->pattern);
            for (const auto& item : st.visibleEntries) {
                if (matcher.matches(item.entry.name)) {
                    st.highlighted.insert(item.entry.name);
                }
            }
        }
    }

    if (st.pendingSelection.has_value()) {
        if (st.visibleIndex.contains(*st.pendingSelection)) {
            st.selection = {*st.pendingSelection};
        }
        st.pendingSelection.reset();
    } else {
        // Keep only selected names that still exist in the new listing.
        std::set<std::wstring> kept;
        for (const auto& name : st.selection) {
            if (st.visibleIndex.contains(name)) {
                kept.insert(name);
            }
        }
        st.selection = std::move(kept);
    }

    notifyChange();
}

void Workspace::rebuildVisible(Side side) {
    auto& st = mutableState(side);
    std::optional<std::wstring> filterPattern;
    if (st.quickFilter.has_value() && st.quickFilter->filterMode) {
        filterPattern = st.quickFilter->pattern;
    }

    st.visibleEntries = Listing::visibleEntries(st.allEntries, showsHiddenFiles_, st.sort, filterPattern);
    st.visibleIndex.clear();
    st.visibleIndex.reserve(st.visibleEntries.size());
    for (std::size_t i = 0; i < st.visibleEntries.size(); ++i) {
        st.visibleIndex[st.visibleEntries[i].entry.name] = i;
    }
    st.totals = Listing::computeTotals(st.visibleEntries);
    ++st.entriesVersion;

    st.highlighted.clear();
    if (st.quickFilter.has_value() && !st.quickFilter->filterMode) {
        QuickFilterMatcher matcher(st.quickFilter->pattern);
        for (const auto& item : st.visibleEntries) {
            if (matcher.matches(item.entry.name)) {
                st.highlighted.insert(item.entry.name);
            }
        }
    }
}

void Workspace::notifyChange() {
    if (onChange) {
        onChange();
    }
}

} // namespace blitter::model
