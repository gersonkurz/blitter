#include "blitter/model/Workspace.hpp"
#include "blitter/core/Paths.hpp"
#include "blitter/model/QuickFilter.hpp"
#include "blitter/model/Sorting.hpp"

#include <algorithm>
#include <cmath>

namespace blitter::model {

namespace {

constexpr double kMinSplitRatio = 0.15;
constexpr double kMaxSplitRatio = 0.85;

SideState makeTabState(const std::wstring& path) {
    SideState st;
    st.location = core::Paths::normalize(core::Paths::expandTilde(path));
    st.entriesLocation = st.location;
    return st;
}

} // namespace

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
    leftPane_.tabs.push_back(makeTabState(leftInitialPath));
    leftPane_.activeTabIndex = 0;
    rightPane_.tabs.push_back(makeTabState(rightInitialPath));
    rightPane_.activeTabIndex = 0;
}

const PaneState& Workspace::pane(Side side) const noexcept {
    return side == Side::Left ? leftPane_ : rightPane_;
}

PaneState& Workspace::mutablePane(Side side) noexcept {
    return side == Side::Left ? leftPane_ : rightPane_;
}

const SideState& Workspace::state(Side side) const noexcept {
    return pane(side).activeTab();
}

SideState& Workspace::mutableState(Side side) noexcept {
    return mutablePane(side).mutableActiveTab();
}

std::size_t Workspace::tabCount(Side side) const noexcept {
    return pane(side).tabs.size();
}

std::size_t Workspace::activeTabIndex(Side side) const noexcept {
    return pane(side).activeTabIndex;
}

const SideState& Workspace::tabState(Side side, std::size_t index) const {
    const auto& p = pane(side);
    return p.tabs[std::min(index, p.tabs.size() - 1)];
}

std::wstring Workspace::tabTitle(Side side, std::size_t index) const {
    const auto& st = tabState(side, index);
    if (st.location.empty()) {
        return L"Folder";
    }
    const auto leaf = core::Paths::fileName(st.location);
    return leaf.empty() ? st.location : leaf;
}

std::size_t Workspace::newTab(Side side, std::optional<std::wstring> initialPath) {
    auto& p = mutablePane(side);
    const std::wstring target = initialPath.has_value() && !initialPath->empty()
        ? *initialPath
        : p.activeTab().location;
    SideState next = makeTabState(target);
    next.recentFolders = p.activeTab().recentFolders;
    p.tabs.push_back(std::move(next));
    p.activeTabIndex = p.tabs.size() - 1;
    notifyChange();
    return p.activeTabIndex;
}

bool Workspace::closeTab(Side side, std::size_t index) {
    auto& p = mutablePane(side);
    if (p.tabs.size() <= 1 || index >= p.tabs.size()) {
        return false;
    }
    p.tabs.erase(p.tabs.begin() + static_cast<std::ptrdiff_t>(index));
    if (p.activeTabIndex >= p.tabs.size()) {
        p.activeTabIndex = p.tabs.size() - 1;
    } else if (index < p.activeTabIndex) {
        --p.activeTabIndex;
    }
    notifyChange();
    return true;
}

bool Workspace::closeActiveTab(Side side) {
    return closeTab(side, activeTabIndex(side));
}

void Workspace::closeOtherTabs(Side side, std::size_t keepIndex) {
    auto& p = mutablePane(side);
    if (p.tabs.size() <= 1 || keepIndex >= p.tabs.size()) {
        return;
    }
    SideState kept = std::move(p.tabs[keepIndex]);
    p.tabs.clear();
    p.tabs.push_back(std::move(kept));
    p.activeTabIndex = 0;
    notifyChange();
}

void Workspace::selectTab(Side side, std::size_t index) {
    auto& p = mutablePane(side);
    if (index >= p.tabs.size() || p.activeTabIndex == index) {
        return;
    }
    p.activeTabIndex = index;
    notifyChange();
}

void Workspace::nextTab(Side side) {
    auto& p = mutablePane(side);
    if (p.tabs.size() <= 1) {
        return;
    }
    p.activeTabIndex = (p.activeTabIndex + 1) % p.tabs.size();
    notifyChange();
}

void Workspace::prevTab(Side side) {
    auto& p = mutablePane(side);
    if (p.tabs.size() <= 1) {
        return;
    }
    p.activeTabIndex = (p.activeTabIndex + p.tabs.size() - 1) % p.tabs.size();
    notifyChange();
}

void Workspace::restoreTabs(Side side, const std::vector<std::wstring>& paths, std::size_t activeIndex) {
    if (paths.empty()) {
        return;
    }
    auto& p = mutablePane(side);
    const auto preservedRecent = p.tabs.empty() ? std::vector<std::wstring>{} : p.activeTab().recentFolders;
    p.tabs.clear();
    p.tabs.reserve(paths.size());
    for (const auto& path : paths) {
        if (path.empty()) continue;
        SideState st = makeTabState(path);
        st.recentFolders = preservedRecent;
        p.tabs.push_back(std::move(st));
    }
    if (p.tabs.empty()) {
        p.tabs.push_back(makeTabState(core::Paths::userHomeDir()));
    }
    p.activeTabIndex = std::min(activeIndex, p.tabs.size() - 1);
    notifyChange();
}

PaneMode Workspace::paneMode(Side side) const noexcept {
    return pane(side).mode;
}

void Workspace::setPaneMode(Side side, PaneMode mode) {
    auto& p = mutablePane(side);
    if (p.mode == mode) {
        return;
    }
    p.mode = mode;
    notifyChange();
}

void Workspace::togglePaneMode(Side side) {
    setPaneMode(side, paneMode(side) == PaneMode::Files ? PaneMode::Editor : PaneMode::Files);
}

void Workspace::setSplitLayout(SplitLayoutMode layout) {
    if (splitLayout_ == layout) {
        return;
    }
    splitLayout_ = layout;
    if (splitLayout_ == SplitLayoutMode::SingleLeft) {
        activeSide_ = Side::Left;
    } else if (splitLayout_ == SplitLayoutMode::SingleRight) {
        activeSide_ = Side::Right;
    }
    notifyChange();
}

void Workspace::toggleSinglePane() {
    if (splitLayout_ == SplitLayoutMode::Dual) {
        setSplitLayout(activeSide_ == Side::Left ? SplitLayoutMode::SingleLeft : SplitLayoutMode::SingleRight);
    } else {
        setSplitLayout(SplitLayoutMode::Dual);
    }
}

std::size_t Workspace::ratioIndex(PaneMode left, PaneMode right) noexcept {
    const std::size_t l = (left == PaneMode::Editor) ? 2u : 0u;
    const std::size_t r = (right == PaneMode::Editor) ? 1u : 0u;
    return l + r;
}

double Workspace::defaultSplitRatioFor(PaneMode left, PaneMode right) noexcept {
    if (left == PaneMode::Files && right == PaneMode::Editor) return 0.28;
    if (left == PaneMode::Editor && right == PaneMode::Files) return 0.72;
    return 0.50;
}

double Workspace::splitRatioFor(PaneMode left, PaneMode right) const noexcept {
    return splitRatios_[ratioIndex(left, right)];
}

void Workspace::setSplitRatioFor(PaneMode left, PaneMode right, double ratio) {
    const double clamped = std::clamp(ratio, kMinSplitRatio, kMaxSplitRatio);
    auto& slot = splitRatios_[ratioIndex(left, right)];
    if (std::abs(slot - clamped) < 1e-6) {
        return;
    }
    slot = clamped;
    notifyChange();
}

double Workspace::splitRatio() const noexcept {
    return splitRatioFor(leftPane_.mode, rightPane_.mode);
}

void Workspace::setSplitRatio(double ratio) {
    setSplitRatioFor(leftPane_.mode, rightPane_.mode, ratio);
}

void Workspace::resetSplitRatio() {
    setSplitRatio(defaultSplitRatioFor(leftPane_.mode, rightPane_.mode));
}

void Workspace::setSettings(Settings settings) {
    settings_ = std::move(settings);
    notifyChange();
}

void Workspace::activate(Side side) {
    if (activeSide_ == side) {
        return;
    }
    if (splitLayout_ == SplitLayoutMode::SingleLeft && side == Side::Right) {
        return;
    }
    if (splitLayout_ == SplitLayoutMode::SingleRight && side == Side::Left) {
        return;
    }
    activeSide_ = side;
    notifyChange();
}

void Workspace::toggleActiveSide() {
    if (splitLayout_ != SplitLayoutMode::Dual) {
        return;
    }
    activate(opposite(activeSide_));
}

void Workspace::toggleHiddenFiles() {
    showsHiddenFiles_ = !showsHiddenFiles_;
    for (auto& tab : leftPane_.tabs) {
        rebuildVisibleForState(tab);
    }
    for (auto& tab : rightPane_.tabs) {
        rebuildVisibleForState(tab);
    }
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
    rebuildVisibleForState(mutableState(side));
}

void Workspace::rebuildVisibleForState(SideState& st) {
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
