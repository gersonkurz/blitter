import BlitterCore
@testable import BlitterModel
import Foundation
import Testing

/// Phase 1 model tests: per-side tabs, pane modes, customizable split layouts, per-mode-pair
/// split ratios, and WorkspaceState persistence.
@MainActor
struct PaneTabsLayoutTests {
    private func makeWorkspace(initial: String = "/a") -> Workspace {
        Workspace(initialLocation: initial, home: "/home", lister: { _ in [] },
                  directoryCheck: { _ in true }, volumes: { [] }, watcher: { _ in DummyWatcher() })
    }

    @Test func tabsMaintainIndependentStateAndCycleCorrectly() {
        let workspace = makeWorkspace(initial: "/alpha")
        #expect(workspace.tabCount(of: .left) == 1)
        #expect(workspace.activeTabIndex(of: .left) == 0)
        #expect(workspace.tabTitle(of: .left, at: 0) == "alpha")

        workspace.perform(.newTab(.left, path: "/beta"))
        #expect(workspace.tabCount(of: .left) == 2)
        #expect(workspace.activeTabIndex(of: .left) == 1)
        #expect(workspace.state(of: .left).location == "/beta")

        workspace.perform(.newTab(.left, path: "/gamma"))
        #expect(workspace.tabCount(of: .left) == 3)
        #expect(workspace.activeTabIndex(of: .left) == 2)

        workspace.perform(.nextTab(.left))
        #expect(workspace.activeTabIndex(of: .left) == 0)
        #expect(workspace.state(of: .left).location == "/alpha")

        workspace.perform(.previousTab(.left))
        #expect(workspace.activeTabIndex(of: .left) == 2)
        #expect(workspace.state(of: .left).location == "/gamma")

        workspace.perform(.closeTab(.left, index: 1))
        #expect(workspace.tabCount(of: .left) == 2)
        #expect(workspace.activeTabIndex(of: .left) == 1)
        #expect(workspace.state(of: .left).location == "/gamma")

        workspace.perform(.closeOtherTabs(.left, keepIndex: 0))
        #expect(workspace.tabCount(of: .left) == 1)
        #expect(workspace.state(of: .left).location == "/alpha")

        // Last tab cannot be closed.
        workspace.perform(.closeTab(.left))
        #expect(workspace.tabCount(of: .left) == 1)
    }

    @Test func paneModesAndPerModeSplitRatiosPersistIndependently() {
        let workspace = makeWorkspace()
        #expect(workspace.paneMode(of: .left) == .files)
        #expect(workspace.paneMode(of: .right) == .files)
        #expect(workspace.splitRatio == 0.50)

        workspace.perform(.setSplitRatio(0.62))
        #expect(abs(workspace.splitRatio - 0.62) < 0.001)

        // Switching right side to Editor switches to the (files, editor) ratio slot (default 0.28).
        workspace.perform(.setPaneMode(.right, .editor))
        #expect(workspace.paneMode(of: .right) == .editor)
        #expect(abs(workspace.splitRatio - 0.28) < 0.001)

        workspace.perform(.setSplitRatio(0.35))
        #expect(abs(workspace.splitRatio - 0.35) < 0.001)

        // Clamping respects [0.15, 0.85].
        workspace.perform(.setSplitRatio(0.02))
        #expect(abs(workspace.splitRatio - Workspace.minimumSplitRatio) < 0.001)
        workspace.perform(.setSplitRatio(0.99))
        #expect(abs(workspace.splitRatio - Workspace.maximumSplitRatio) < 0.001)

        workspace.perform(.resetSplitRatio)
        #expect(abs(workspace.splitRatio - 0.28) < 0.001)

        // Switching back to (files, files) remembers 0.62.
        workspace.perform(.togglePaneMode(.right))
        #expect(abs(workspace.splitRatio - 0.62) < 0.001)
    }

    @Test func splitLayoutTogglesAndStateRoundTrips() throws {
        let workspace = makeWorkspace(initial: "/one")
        workspace.perform(.newTab(.left, path: "/two"))
        workspace.perform(.setPaneMode(.right, .editor))
        workspace.perform(.setEditorTabs(.right, [
            WorkspaceState.EditorTabState(path: "/src/a.swift", line: 12),
            WorkspaceState.EditorTabState(path: "/src/b.swift", line: nil),
        ], activeIndex: 1))
        workspace.perform(.setSplitRatio(0.33))
        workspace.perform(.activate(.right))
        workspace.perform(.toggleSinglePane)
        #expect(workspace.splitLayout == .singleRight)

        let data = try JSONEncoder().encode(workspace.savedState)
        let decoded = try JSONDecoder().decode(WorkspaceState.self, from: data)
        let restored = Workspace(initialLocation: "/fallback", home: "/home", lister: { _ in [] },
                                 directoryCheck: { _ in true }, volumes: { [] },
                                 watcher: { _ in DummyWatcher() }, restoring: decoded)
        #expect(restored.tabCount(of: .left) == 2)
        #expect(restored.activeTabIndex(of: .left) == 1)
        #expect(restored.tabState(of: .left, at: 0).location == "/one")
        #expect(restored.tabState(of: .left, at: 1).location == "/two")
        #expect(restored.paneMode(of: .right) == .editor)
        #expect(restored.savedEditorTabs(of: .right) == [
            WorkspaceState.EditorTabState(path: "/src/a.swift", line: 12),
            WorkspaceState.EditorTabState(path: "/src/b.swift", line: nil),
        ])
        #expect(restored.savedActiveEditorTabIndex(of: .right) == 1)
        #expect(restored.splitLayout == .singleRight)
        #expect(abs(restored.splitRatio - 0.33) < 0.001)
    }
}

private final class DummyWatcher: FolderWatching, @unchecked Sendable {
    func watch(_: Set<String>) {}
    func stop() {}
}
