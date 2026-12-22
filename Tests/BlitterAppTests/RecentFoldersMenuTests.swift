import AppKit
@testable import Blitter
import BlitterCore
@testable import BlitterModel
import Testing

/// #90: the side's recent folders in the path field's menu: pinned first (with a pin), ⌥ offers
/// Unpin or Remove, the side's own folder is pinned at the bottom; picking one goes there.
@MainActor
@Suite(.serialized)
final class RecentFoldersMenuTests {
    private let workspace: Workspace
    private let list: FileListViewController
    private let window: NSWindow

    init() async throws {
        let folders: [String: [DirectoryEntry]] = ["/home": [folder("Documents")], "/home/Documents": [], "/": []]
        workspace = Workspace(initialLocation: "/home", home: "/home", lister: { path in
            guard let entries = folders[path] else {
                throw POSIXError(.ENOENT)
            }
            return entries
        }, directoryCheck: { folders[$0] != nil }, volumes: { [] }, watcher: FakeWatcher.factory)
        list = FileListViewController(workspace: workspace, side: .left)
        window = NSWindow(contentRect: NSRect(x: 100, y: 100, width: 600, height: 300),
                          styleMask: [.titled, .resizable], backing: .buffered, defer: false)
        window.isReleasedWhenClosed = false
        window.contentViewController = list
        workspace.onChange = { [list] in list.render() }
        window.makeKeyAndOrderFront(nil)
        try await waitUntil { self.workspace.state(of: .left).status == .loaded }
        list.render()
        list.view.layoutSubtreeIfNeeded()
    }

    isolated deinit {
        window.close()
    }

    @Test func theButtonSitsRightOfThePathFieldAndOpensTheMenu() {
        let button = list.recentFoldersButton
        #expect(button.image != nil && button.toolTip == "Favorites & Recent Folders (⌘Y)")
        #expect(list.pathField.frame.maxX <= list.favoriteButton.frame.minX)
        #expect(list.favoriteButton.frame.maxX <= button.frame.minX)
        #expect(abs(button.frame.midY - list.pathField.frame.midY) < 2)
        #expect(button.target === list && button.action == NSSelectorFromString("recentFoldersClicked:"))
    }

    @Test func breadcrumbsShowAncestorsAndSwitchToEditMode() async throws {
        workspace.perform(.navigate(.left, path: "/home/Documents"))
        try await waitUntil { self.workspace.state(of: .left).entriesLocation == "/home/Documents" }
        list.render()

        #expect(!list.breadcrumbBar.isHidden && list.pathField.isHidden)
        #expect(list.breadcrumbBar.segmentButtons.map(\.title) == ["/", "home", "Documents"])
        #expect(list.breadcrumbBar.segmentButtons.map(\.path) == ["/", "/home", "/home/Documents"])

        list.enterPathEditMode()
        #expect(list.breadcrumbBar.isHidden && !list.pathField.isHidden)
        list.exitPathEditMode()
        #expect(!list.breadcrumbBar.isHidden && list.pathField.isHidden)

        // Inline favorite star toggles favorite status for the current folder.
        #expect(workspace.favorites.contains("/home/Documents"))
        list.favoriteButton.performClick(nil)
        #expect(!workspace.favorites.contains("/home/Documents"))
        list.favoriteButton.performClick(nil)
        #expect(workspace.favorites.contains("/home/Documents"))
    }

    @Test func aNewSideShowsFavoritesAndCanPinItsOwn() {
        let menu = list.makeRecentFoldersMenu()
        #expect(menu.items.first?.title == "Favorites" && menu.items.first?.isEnabled == false)
        let pinIndex = menu.items.firstIndex { $0.title == "Pin This Folder" }
        #expect(pinIndex != nil)
        if let pinIndex {
            menu.performActionForItem(at: pinIndex)
        }
        #expect(workspace.state(of: .left).recentFolders.pinned == ["/home"])
        #expect(list.makeRecentFoldersMenu().items.contains { $0.title == "Unpin This Folder" })
    }

    @Test func pinnedFirstThenTheOthersAndOptionChangesThem() async throws {
        // Clear defaults via commands so Recent Locations shows both entries without Favorites overlap.
        for fav in workspace.favorites {
            workspace.perform(.removeFavorite(fav))
        }
        workspace.perform(.navigate(.left, path: "/home/Documents"))
        workspace.perform(.navigate(.left, path: "/"))
        try await waitUntil { self.workspace.state(of: .left).status == .loaded }
        workspace.perform(.recentFolder(.left, "/home", .pin))

        let menu = list.makeRecentFoldersMenu()
        let recentTitles = menu.items.prefix(6).map(\.title)
        #expect(recentTitles == [
            "Recent Locations",
            "/home", "Unpin “/home”",
            "/home/Documents", "Remove “/home/Documents” from Recent Folders",
            "",
        ])
        #expect(menu.items[2].isAlternate && menu.items[2].keyEquivalentModifierMask == .option)
        #expect(menu.items[4].isAlternate && menu.items[4].keyEquivalentModifierMask == .option)
        #expect(menu.items[1].image != nil && menu.items[3].image == nil) // pinned: marked

        menu.performActionForItem(at: 4) // ⌥: forget Documents
        #expect(workspace.recentFolders(of: .left) == ["/home"])
        list.makeRecentFoldersMenu().performActionForItem(at: 2) // ⌥: unpin /home
        #expect(workspace.state(of: .left).recentFolders.pinned.isEmpty)

        list.makeRecentFoldersMenu().performActionForItem(at: 1) // go to /home
        try await waitUntil { self.workspace.state(of: .left).entriesLocation == "/home" }
        #expect(window.firstResponder === list.tableView)
    }

    private func waitUntil(_ condition: () -> Bool) async throws {
        for _ in 0 ..< 300 where !condition() {
            try await Task.sleep(for: .milliseconds(10))
        }
        #expect(condition())
    }
}
