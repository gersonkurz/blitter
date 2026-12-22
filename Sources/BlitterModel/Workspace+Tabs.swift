import BlitterCore
import Foundation

/// Per-side tabs, pane modes (`files` / `editor`), and customizable split layout & per-mode-pair
/// split ratios (`spec/features.md`: `pane-tabs`, `pane-modes`, `custom-split-ratios`).
public extension Workspace {
    static let minimumSplitRatio = 0.15
    static let maximumSplitRatio = 0.85
    static let defaultSplitRatios = [0.50, 0.28, 0.72, 0.50]

    func paneMode(of side: Side) -> PaneMode {
        sides[pane: side].mode
    }

    func tabCount(of side: Side) -> Int {
        sides[pane: side].tabs.count
    }

    func activeTabIndex(of side: Side) -> Int {
        sides[pane: side].activeTabIndex
    }

    func tabState(of side: Side, at index: Int) -> SideState {
        let pane = sides[pane: side]
        let clamped = min(max(0, index), pane.tabs.count - 1)
        return pane.tabs[clamped]
    }

    func savedEditorTabs(of side: Side) -> [WorkspaceState.EditorTabState] {
        sides[pane: side].editorTabs
    }

    func savedActiveEditorTabIndex(of side: Side) -> Int {
        sides[pane: side].activeEditorTabIndex
    }

    func tabTitle(of side: Side, at index: Int) -> String {
        let location = tabState(of: side, at: index).location
        if location.isEmpty {
            return "Folder"
        }
        if location == "/" {
            return "/"
        }
        let leaf = (location as NSString).lastPathComponent
        return leaf.isEmpty ? location : leaf
    }

    var splitRatio: Double {
        splitRatio(left: paneMode(of: .left), right: paneMode(of: .right))
    }

    func splitRatio(left: PaneMode, right: PaneMode) -> Double {
        splitRatios[Self.ratioIndex(left: left, right: right)]
    }

    static func defaultSplitRatio(left: PaneMode, right: PaneMode) -> Double {
        defaultSplitRatios[ratioIndex(left: left, right: right)]
    }

    static func ratioIndex(left: PaneMode, right: PaneMode) -> Int {
        (left == .editor ? 2 : 0) + (right == .editor ? 1 : 0)
    }
}

extension Workspace {
    func restoreSplitLayout(from saved: WorkspaceState?) {
        guard let saved else {
            return
        }
        if let layout = saved.splitLayout {
            splitLayout = layout
        }
        if let ratios = saved.splitRatios, ratios.count == 4 {
            splitRatios = ratios.map { min(max($0, Self.minimumSplitRatio), Self.maximumSplitRatio) }
        }
    }

    func applyPaneCommand(_ command: Command) -> Bool {
        switch command {
        case let .newTab(side, path): newTab(side, path: path)
        case let .closeTab(side, index): closeTab(side, index: index)
        case let .closeOtherTabs(side, keepIndex): closeOtherTabs(side, keepIndex: keepIndex)
        case let .selectTab(side, index): selectTab(side, index: index)
        case let .nextTab(side): nextTab(side)
        case let .previousTab(side): previousTab(side)
        case let .setPaneMode(side, mode): setPaneMode(side, mode)
        case let .togglePaneMode(side): togglePaneMode(side)
        case let .setSplitLayout(layout): setSplitLayout(layout)
        case .toggleSinglePane: toggleSinglePane()
        case let .setSplitRatio(ratio): setSplitRatio(ratio)
        case .resetSplitRatio: resetSplitRatio()
        case let .editInBlitter(paths, targetSide): editInBlitter(paths, targetSide: targetSide)
        case let .setEditorTabs(side, tabs, activeIndex): setEditorTabs(side, tabs, activeIndex: activeIndex)
        default: false
        }
    }

    func setEditorTabs(_ side: Side, _ tabs: [WorkspaceState.EditorTabState], activeIndex: Int) -> Bool {
        let clamped = min(max(0, activeIndex), max(0, tabs.count - 1))
        guard sides[pane: side].editorTabs != tabs || sides[pane: side].activeEditorTabIndex != clamped else {
            return false
        }
        sides[pane: side].editorTabs = tabs
        sides[pane: side].activeEditorTabIndex = clamped
        return true
    }

    func editInBlitter(_ paths: [String], targetSide: Side?) -> Bool {
        guard !paths.isEmpty else {
            return false
        }
        system.editInBlitter(paths, targetSide)
        return false
    }

    func newTab(_ side: Side, path: String?) -> Bool {
        let current = state(of: side)
        let target: String = if let path, !path.isEmpty {
            Paths.resolve(path, relativeTo: current.location, home: home) ?? current.location
        } else {
            current.location
        }
        var next = SideState(location: target)
        next.recentFolders = current.recentFolders
        next.sort = current.sort
        next.columns = current.columns
        sides[pane: side].tabs.append(next)
        sides[pane: side].activeTabIndex = sides[pane: side].tabs.count - 1
        activateTab(side)
        return true
    }

    func closeTab(_ side: Side, index: Int?) -> Bool {
        let targetIndex = index ?? sides[pane: side].activeTabIndex
        guard sides[pane: side].tabs.count > 1, targetIndex >= 0, targetIndex < sides[pane: side].tabs.count else {
            return false
        }
        let wasActive = targetIndex == sides[pane: side].activeTabIndex
        sides[pane: side].tabs.remove(at: targetIndex)
        if sides[pane: side].activeTabIndex >= sides[pane: side].tabs.count {
            sides[pane: side].activeTabIndex = sides[pane: side].tabs.count - 1
        } else if targetIndex < sides[pane: side].activeTabIndex {
            sides[pane: side].activeTabIndex -= 1
        }
        if wasActive {
            activateTab(side)
        }
        return true
    }

    func closeOtherTabs(_ side: Side, keepIndex: Int) -> Bool {
        guard sides[pane: side].tabs.count > 1, keepIndex >= 0, keepIndex < sides[pane: side].tabs.count else {
            return false
        }
        let wasActive = keepIndex == sides[pane: side].activeTabIndex
        let kept = sides[pane: side].tabs[keepIndex]
        sides[pane: side].tabs = [kept]
        sides[pane: side].activeTabIndex = 0
        if !wasActive {
            activateTab(side)
        }
        return true
    }

    func selectTab(_ side: Side, index: Int) -> Bool {
        guard index >= 0, index < sides[pane: side].tabs.count, sides[pane: side].activeTabIndex != index else {
            return false
        }
        sides[pane: side].activeTabIndex = index
        activateTab(side)
        return true
    }

    func nextTab(_ side: Side) -> Bool {
        let count = sides[pane: side].tabs.count
        guard count > 1 else {
            return false
        }
        sides[pane: side].activeTabIndex = (sides[pane: side].activeTabIndex + 1) % count
        activateTab(side)
        return true
    }

    func previousTab(_ side: Side) -> Bool {
        let count = sides[pane: side].tabs.count
        guard count > 1 else {
            return false
        }
        sides[pane: side].activeTabIndex = (sides[pane: side].activeTabIndex + count - 1) % count
        activateTab(side)
        return true
    }

    func setPaneMode(_ side: Side, _ mode: PaneMode) -> Bool {
        guard sides[pane: side].mode != mode else {
            return false
        }
        sides[pane: side].mode = mode
        return true
    }

    func togglePaneMode(_ side: Side) -> Bool {
        let next: PaneMode = sides[pane: side].mode == .files ? .editor : .files
        sides[pane: side].mode = next
        return true
    }

    func setSplitLayout(_ layout: SplitLayoutMode) -> Bool {
        guard splitLayout != layout else {
            return false
        }
        splitLayout = layout
        if layout == .singleLeft {
            activeSide = .left
        } else if layout == .singleRight {
            activeSide = .right
        }
        return true
    }

    func toggleSinglePane() -> Bool {
        if splitLayout == .dual {
            splitLayout = activeSide == .left ? .singleLeft : .singleRight
        } else {
            splitLayout = .dual
        }
        return true
    }

    func setSplitRatio(_ ratio: Double) -> Bool {
        let clamped = min(max(ratio, Self.minimumSplitRatio), Self.maximumSplitRatio)
        let index = Self.ratioIndex(left: paneMode(of: .left), right: paneMode(of: .right))
        guard abs(splitRatios[index] - clamped) > 0.0005 else {
            return false
        }
        splitRatios[index] = clamped
        return true
    }

    func resetSplitRatio() -> Bool {
        let left = paneMode(of: .left)
        let right = paneMode(of: .right)
        let target = Self.defaultSplitRatio(left: left, right: right)
        let index = Self.ratioIndex(left: left, right: right)
        guard abs(splitRatios[index] - target) > 0.0005 else {
            return false
        }
        splitRatios[index] = target
        return true
    }

    /// Brings a newly activated tab up to date: reloads if needed, syncs tree & watcher.
    private func activateTab(_ side: Side) {
        pendingWork[side]?.cancel()
        pendingOpen[side]?.cancel()
        let active = state(of: side)
        if active.status == .loading || active.entriesLocation != active.location {
            load(side)
        }
        revealInTree(side, preferredRoot: nil)
        updateWatchedFolders()
    }
}
