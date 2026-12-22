import AppKit
@testable import Blitter
@testable import BlitterModel
import Testing

/// Milestone A parity checks: revised top-level menus, About dialog, live-preview theme picker,
/// and DialogHost window deduplication.
@MainActor
struct MenuParityTests {
    @Test func gitViewAndHelpMenusExistWithExpectedItems() throws {
        let mainMenu = try #require(NSApp.mainMenu)
        let menus = mainMenu.items.compactMap(\.submenu)
        let gitMenu = try #require(menus.first { $0.title == "Git" })
        #expect(gitMenu.items.compactMap { $0.representedObject as? String }
            == ["git-log", "git-diff", "git-blame", "git-commit", "git-sync", "git-stash", "git-clone", "git-clean"])

        let fileMenu = try #require(menus.first { $0.title == "File" })
        #expect(fileMenu.items.contains { $0.title == "Save" })
        #expect(fileMenu.items.contains { $0.title == "Save As…" })
        #expect(fileMenu.items.contains { $0.title == "Edit in Other Pane" })
        #expect(fileMenu.items.contains { $0.title == "Edit in This Pane" })

        let editMenu = try #require(menus.first { $0.title == "Edit" })
        #expect(editMenu.items.contains { $0.title == "Replace…" })
        #expect(editMenu.items.contains { $0.title == "Filter Lines…" })

        let viewMenu = try #require(menus.first { $0.title == "View" })
        #expect(viewMenu.items.contains { $0.title == "Select Theme…" })
        #expect(viewMenu.items.contains { $0.title == "Jobs…" })

        let editorMenu = try #require(menus.first { $0.title == "Editor" })
        #expect(editorMenu.items.contains { $0.title == "Open Selected Filename" })
        #expect(editorMenu.items.contains { $0.title == "Revert" })
        #expect(editorMenu.items.contains { $0.title == "Save a Copy…" })
        #expect(editorMenu.items.contains { $0.title == "Copy Path" })
        #expect(editorMenu.items.contains { $0.title == "Find Next" })
        #expect(editorMenu.items.contains { $0.title == "Find Previous" })
        #expect(editorMenu.items.contains { $0.title == "Incremental Search" })
        #expect(editorMenu.items.contains { $0.title == "Go to Line…" })
        #expect(editorMenu.items.contains { $0.title == "Selection Add Next" })
        #expect(editorMenu.items.contains { $0.title == "Selection Add Each" })
        #expect(editorMenu.items.contains { $0.title == "Match Brace" })
        #expect(editorMenu.items.contains { $0.title == "Bookmarks" })
        #expect(editorMenu.items.contains { $0.title == "Block Comment" })
        #expect(editorMenu.items.contains { $0.title == "Stream Comment" })
        #expect(editorMenu.items.contains { $0.title == "Complete Word" })
        #expect(editorMenu.items.contains { $0.title == "Lines & Case" })
        #expect(editorMenu.items.contains { $0.title == "Folding" })
        #expect(editorMenu.items.contains { $0.title == "View" })
        #expect(editorMenu.items.contains { $0.title == "Language" })
        #expect(editorMenu.items.contains { $0.title == "Output" })
        #expect(editorMenu.items.contains { $0.title == "Line Endings" })
        #expect(editorMenu.items.contains { $0.title == "Change Indentation Settings…" })
        #expect(editorMenu.items.contains { $0.title == "Read-Only" })
        #expect(editorMenu.items.contains { $0.title == "Encoding" })
        #expect(editorMenu.items.contains { $0.title == "Close All Tabs" })

        let helpMenu = try #require(menus.first { $0.title == "Help" })
        #expect(helpMenu.items.contains { $0.title == "Blitter Manual" })
        #expect(helpMenu.items.contains { $0.title == "About Blitter…" })
    }

    @Test func aboutWindowShowsVersionAndClosesCleanly() {
        let controller = AboutWindowController(version: "0.6.0")
        #expect(controller.window?.title == "About Blitter")
        controller.showWindow(nil)
        controller.close()
    }

    @Test func themePickerTrialsColorsAndRevertsOnClose() async throws {
        let workspace = Workspace(initialLocation: NSTemporaryDirectory())
        let picker = ThemePickerWindowController(workspace: workspace)
        defer { picker.close() }
        for _ in 0 ..< 200 where picker.model.document == nil {
            try await Task.sleep(for: .milliseconds(10))
        }
        picker.model.draft.theme.dark = "nord"
        #expect(workspace.shownTheme.dark == "nord")
        picker.close()
        #expect(workspace.shownTheme.dark == workspace.settings.theme.dark)
    }

    @Test func dialogHostDeduplicatesOpenWindowForSameRequest() {
        let workspace = Workspace(initialLocation: NSTemporaryDirectory())
        var created = 0
        DialogHost.register("test-dedup") { _, _ in
            created += 1
            let window = NSWindow(
                contentRect: NSRect(x: 0, y: 0, width: 200, height: 150),
                styleMask: [.titled, .closable],
                backing: .buffered,
                defer: false
            )
            window.isReleasedWhenClosed = false
            return NSWindowController(window: window)
        }
        let before = DialogHost.open.count
        let request = DialogRequest(kind: "test-dedup", path: "/tmp/repo")
        DialogHost.present(request, for: workspace)
        #expect(created == 1)
        #expect(DialogHost.open.count == before + 1)

        DialogHost.present(request, for: workspace)
        #expect(created == 1)
        #expect(DialogHost.open.count == before + 1)

        DialogHost.open.last?.close()
        #expect(DialogHost.open.count == before)

        DialogHost.present(request, for: workspace)
        #expect(created == 2)
        DialogHost.open.last?.close()
    }
}
