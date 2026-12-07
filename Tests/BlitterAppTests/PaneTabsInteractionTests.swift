import AppKit
@testable import Blitter
@testable import BlitterModel
import Testing

/// Phase 1 AppKit interaction tests: View tab/layout menus, single/dual split collapsing, and
/// Files/Editor pane switching.
@MainActor
struct PaneTabsInteractionTests {
    @Test func viewMenuIncludesTabsAndLayoutSubmenu() throws {
        let mainMenu = try #require(NSApp.mainMenu)
        let viewMenu = try #require(mainMenu.items.compactMap(\.submenu).first { $0.title == "View" })
        #expect(viewMenu.items.contains { $0.title == "New Tab" })
        #expect(viewMenu.items.contains { $0.title == "Close Tab" })
        #expect(viewMenu.items.contains { $0.title == "Next Tab" })
        #expect(viewMenu.items.contains { $0.title == "Previous Tab" })

        let layout = try #require(viewMenu.items.first { $0.title == "Layout" }?.submenu)
        #expect(layout.items.contains { $0.title == "Dual Pane" })
        #expect(layout.items.contains { $0.title == "Single Pane (Active Side)" })
        #expect(layout.items.contains { $0.title == "Reset Split Ratio" })
        #expect(layout.items.contains { $0.title == "Split 30 / 70" })
        #expect(layout.items.contains { $0.title == "Toggle Active Pane Mode (Files / Editor)" })
    }

    @Test func singlePaneCollapsesOppositeSideAndPaneModeSwitchesView() throws {
        let workspace = Workspace(initialLocation: NSTemporaryDirectory(), home: NSHomeDirectory(),
                                  lister: { _ in [] }, directoryCheck: { _ in false }, volumes: { [] },
                                  watcher: FakeWatcher.factory)
        let controller = MainWindowController(workspace: workspace)
        let window = try #require(controller.window)
        controller.showWindow(nil)
        defer { window.close() }

        workspace.perform(.activate(.left))
        workspace.perform(.toggleSinglePane)
        #expect(workspace.splitLayout == .singleLeft)

        workspace.perform(.setSplitLayout(.dual))
        #expect(workspace.splitLayout == .dual)

        workspace.perform(.setPaneMode(.right, .editor))
        let rightSide = try #require(controller.sideController(of: .right))
        #expect(rightSide.splitView.isHidden)

        workspace.perform(.setPaneMode(.right, .files))
        #expect(!rightSide.splitView.isHidden)
    }
}
