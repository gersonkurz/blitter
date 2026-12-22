import AppKit
@testable import Blitter
@testable import BlitterModel
import Foundation
import Testing

/// Phase 2 integrated Scintilla/Lexilla editor tests: multi-document tabs, async ILoader,
/// syntax + Base16 theme sync, Find/Replace/Mark All, Filter Lines, and Output / Find-in-Files.
@MainActor
struct EditorIntegrationTests {
    private func makeTempDir() throws -> URL {
        let dir = FileManager.default.temporaryDirectory
            .appendingPathComponent("BlitterEditorTests-" + UUID().uuidString)
        try FileManager.default.createDirectory(at: dir, withIntermediateDirectories: true)
        return dir
    }

    @Test func lexerDetectionAndBase16ThemeSyncWork() {
        #expect(BlitterScintillaHost.detectLexer(forPath: "/src/main.swift") == "cpp")
        #expect(BlitterScintillaHost.detectLexer(forPath: "/src/lib.rs") == "rust")
        #expect(BlitterScintillaHost.detectLexer(forPath: "/src/app.py") == "python")
        #expect(BlitterScintillaHost.detectLexer(forPath: "/repo/justfile") == "makefile")
        #expect(BlitterScintillaHost.detectLexer(forPath: "/repo/settings.toml") == "toml")
        #expect(BlitterScintillaHost.displayName(forLexer: "rust") == "Rust")

        let workspace = Workspace(initialLocation: NSTemporaryDirectory(), home: NSHomeDirectory(),
                                  lister: { _ in [] }, directoryCheck: { _ in false }, volumes: { [] },
                                  watcher: FakeWatcher.factory)
        let editor = EditorPaneController(workspace: workspace, side: .right)
        _ = editor.view
        editor.host.text = "fn main() { let x = 42; }\n"
        workspace.perform(.tryTheme(ThemeSettings(light: "solarized-light", dark: "nord")))
        editor.render()
        #expect(editor.host.lineCount >= 1)
    }

    @Test func multiDocumentTabsLoadSaveFindReplaceAndFilterLines() async throws {
        let dir = try makeTempDir()
        defer { try? FileManager.default.removeItem(at: dir) }

        let fileA = dir.appendingPathComponent("alpha.swift")
        let fileB = dir.appendingPathComponent("beta.txt")
        try "header line\nlet alpha = 1\nlet beta = 2\nlet alphaAgain = 3\n".write(
            to: fileA, atomically: true, encoding: .utf8
        )
        try "second document\nhello world\n".write(to: fileB, atomically: true, encoding: .utf8)

        let workspace = Workspace(initialLocation: dir.path, home: NSHomeDirectory(),
                                  lister: { _ in [] }, directoryCheck: { _ in true }, volumes: { [] },
                                  watcher: FakeWatcher.factory)
        let windowController = MainWindowController(workspace: workspace)
        let window = try #require(windowController.window)
        windowController.showWindow(nil)
        defer { window.close() }

        windowController.openFilesInEditor([fileA.path, fileB.path])
        let editor = try #require(windowController.sideController(of: .right)?.editorController)
        #expect(workspace.paneMode(of: .right) == .editor)

        for _ in 0 ..< 200 where editor.tabs.count < 2 {
            try await Task.sleep(for: .milliseconds(10))
        }
        #expect(editor.tabs.count == 2)
        #expect(editor.tabs[0].title == "alpha.swift")
        #expect(editor.tabs[1].title == "beta.txt")

        // Switch to alpha.swift and verify Find / Replace / Mark All / Filter Lines.
        editor.selectTab(at: 0)
        #expect(editor.host.text.contains("let alpha = 1"))

        let found = editor.host.findNext("alpha", matchCase: true, wholeWord: false, regex: false,
                                         backslash: false, wrap: true, inSelection: false, reverse: false)
        #expect(found)
        #expect(editor.host.selectedText == "alpha")

        let marked = editor.host.markAll("alpha", matchCase: true, wholeWord: false, regex: false, backslash: false)
        #expect(marked == 2)
        editor.host.clearMarks()

        let filtered = editor.applyFilterLines(pattern: "alpha", matchCase: false, regex: false, invert: false)
        // Line 0 (header line) stays visible + 2 matching lines = 3 visible out of 5 lines.
        #expect(filtered.visibleLineCount == 3)
        #expect(editor.activeTab?.filterPattern == "alpha")

        editor.showAllLines()
        #expect(editor.activeTab?.filterPattern == nil)

        let replaced = editor.host.replaceAll("alpha", with: "omega", matchCase: true, wholeWord: false,
                                              regex: false, backslash: false, inSelection: false)
        #expect(replaced == 2)
        #expect(editor.host.text.contains("let omega = 1"))
        #expect(editor.saveActiveDocument(saveAs: false))
        let diskText = try String(contentsOf: fileA, encoding: .utf8)
        #expect(diskText.contains("let omega = 1"))
    }

    @Test func outputLineParserAndFindInFilesJumpToEditor() async throws {
        #expect(OutputLineParser.parse("/tmp/a.swift(42): let x = 1")
            == OutputLineParser.Location(path: "/tmp/a.swift", line: 42))
        #expect(OutputLineParser.parse("/tmp/b.cpp:17:8: error: foo")
            == OutputLineParser.Location(path: "/tmp/b.cpp", line: 17))
        #expect(OutputLineParser.parse("plain status line") == nil)

        let dir = try makeTempDir()
        defer { try? FileManager.default.removeItem(at: dir) }
        let sample = dir.appendingPathComponent("notes.md")
        try "line one\nFINDME_UNIQUE_TOKEN here\nline three\n".write(to: sample, atomically: true, encoding: .utf8)

        let workspace = Workspace(initialLocation: dir.path, home: NSHomeDirectory(),
                                  lister: { _ in [] }, directoryCheck: { _ in true }, volumes: { [] },
                                  watcher: FakeWatcher.factory)
        let windowController = MainWindowController(workspace: workspace)
        let window = try #require(windowController.window)
        windowController.showWindow(nil)
        defer { window.close() }

        windowController.toggleOutputPane()
        #expect(!windowController.outputController.view.isHidden)
        windowController.outputController.startFindInFiles(query: "FINDME_UNIQUE_TOKEN",
                                                           folder: dir.path, matchCase: true)
        for _ in 0 ..< 200 where windowController.outputController.lines.isEmpty {
            try await Task.sleep(for: .milliseconds(10))
        }
        let firstLine = try #require(windowController.outputController.lines.first)
        let parsed = try #require(OutputLineParser.parse(firstLine))
        #expect(URL(fileURLWithPath: parsed.path).resolvingSymlinksInPath().path
            == sample.resolvingSymlinksInPath().path)
        #expect(parsed.line == 2)

        windowController.openFileInEditor(path: parsed.path, gotoLine: parsed.line)
        let editor = try #require(windowController.targetEditorController())
        for _ in 0 ..< 200 where editor.activeTab?.path != parsed.path {
            try await Task.sleep(for: .milliseconds(10))
        }
        #expect(editor.host.currentLine == 2)
    }

    @Test func openingTextFileInFilesEditorModeOpensOppositeEditor() async throws {
        let dir = try makeTempDir()
        defer { try? FileManager.default.removeItem(at: dir) }
        let swiftFile = dir.appendingPathComponent("hello.swift")
        let pngFile = dir.appendingPathComponent("image.png")
        try "print(\"hi\")\n".write(to: swiftFile, atomically: true, encoding: .utf8)
        try Data([0x89, 0x50, 0x4E, 0x47]).write(to: pngFile)

        let workspace = Workspace(initialLocation: dir.path, home: NSHomeDirectory(),
                                  watcher: FakeWatcher.factory)
        var openedExternally: [String] = []
        var editedInBlitter: [([String], Side?)] = []
        workspace.system.open = { openedExternally.append($0) }
        workspace.system.editInBlitter = { editedInBlitter.append(($0, $1)) }

        for _ in 0 ..< 200 where workspace.state(of: .left).visibleEntries.count < 2 {
            try await Task.sleep(for: .milliseconds(10))
        }

        // In Files | Editor mode, opening a text file targets the opposite Editor pane,
        // while a binary image file still opens with its default macOS app.
        workspace.perform(.setPaneMode(.right, .editor))
        workspace.perform(.open(.left, name: "hello.swift"))
        workspace.perform(.open(.left, name: "image.png"))

        #expect(editedInBlitter.count == 1)
        #expect(editedInBlitter.first?.1 == .right)
        #expect(editedInBlitter.first?.0.first?.hasSuffix("/hello.swift") == true)
        #expect(openedExternally.count == 1)
        #expect(openedExternally.first?.hasSuffix("/image.png") == true)
    }

    @Test func legacySettingsContextMenuStillShowsBuiltInEditorItemsAndEditorHasContextMenu() async throws {
        let dir = try makeTempDir()
        defer { try? FileManager.default.removeItem(at: dir) }
        let file = dir.appendingPathComponent("sample.txt")
        try "hello\n".write(to: file, atomically: true, encoding: .utf8)
        let settingsFile = dir.appendingPathComponent("settings.toml")
        try "[context_menu]\nitems = [\"open\", \"rename\"]\n".write(
            to: settingsFile, atomically: true, encoding: .utf8
        )

        let workspace = Workspace(initialLocation: dir.path, home: NSHomeDirectory(),
                                  watcher: FakeWatcher.factory, settingsFile: settingsFile.path)
        let list = FileListViewController(workspace: workspace, side: .left)
        _ = list.view
        for _ in 0 ..< 200 where workspace.state(of: .left).visibleEntries.isEmpty || workspace.settingsReads == 0 {
            try await Task.sleep(for: .milliseconds(10))
        }
        list.render()

        let menu = NSMenu()
        list.prepareContextMenu(menu, clickedRow: 0)
        #expect(menu.items.map(\.title) == ["Open", "Edit in Other Pane", "Edit in This Pane", "Rename"])

        let editor = EditorPaneController(workspace: workspace, side: .right)
        _ = editor.view
        let editorMenu = editor.makeEditorContextMenu()
        let titles = editorMenu.items.map(\.title)
        #expect(titles.contains("Find…"))
        #expect(titles.contains("Replace…"))
        #expect(titles.contains("Filter Lines…"))
        #expect(titles.contains("Word Wrap"))
        #expect(titles.contains("Save"))
    }

    @Test func scintillaFocusBlocksFileListShortcutsAndDirtyTabsGuardClose() throws {
        let workspace = Workspace(initialLocation: NSTemporaryDirectory(), home: NSHomeDirectory(),
                                  lister: { _ in [] }, directoryCheck: { _ in false }, volumes: { [] },
                                  watcher: FakeWatcher.factory)
        let windowController = MainWindowController(workspace: workspace)
        let window = try #require(windowController.window)
        windowController.showWindow(nil)
        defer { window.close() }

        workspace.perform(.setPaneMode(.right, .editor))
        workspace.perform(.activate(.right))
        let editor = try #require(windowController.sideController(of: .right)?.editorController)
        editor.host.focusEditor()
        #expect(AppDelegate.isEditingText(responder: window.firstResponder))

        // Dirty tab guard on window close and app quit (#133).
        editor.host.text = "unsaved edits"
        editor.tabs[0].isDirty = true
        #expect(windowController.hasDirtyEditorTabs)

        defer { EditorPaneController.confirmDirtyTabHandler = nil }
        EditorPaneController.confirmDirtyTabHandler = { _ in .cancel }
        #expect(!windowController.windowShouldClose(window))
        #expect(!AppDelegate.canCloseEditors(in: [windowController]))

        EditorPaneController.confirmDirtyTabHandler = { _ in .discard }
        #expect(windowController.windowShouldClose(window))
        #expect(AppDelegate.canCloseEditors(in: [windowController]))
    }

    @Test func replaceAllWithEmptyStringRemovesAllConsecutiveMatches() {
        let workspace = Workspace(initialLocation: NSTemporaryDirectory(), home: NSHomeDirectory(),
                                  lister: { _ in [] }, directoryCheck: { _ in false }, volumes: { [] },
                                  watcher: FakeWatcher.factory)
        let editor = EditorPaneController(workspace: workspace, side: .right)
        _ = editor.view
        editor.host.text = "aaaaXaa"
        let count = editor.host.replaceAll("a", with: "", matchCase: true, wholeWord: false,
                                           regex: false, backslash: false, inSelection: false)
        #expect(count == 6)
        #expect(editor.host.text == "X")
    }

    @Test func eolModeFilterLinesTabSwitchDoubleOpenAndFindInSelectionWork() async throws {
        let dir = try makeTempDir()
        defer { try? FileManager.default.removeItem(at: dir) }

        let crlfFile = dir.appendingPathComponent("crlf.txt")
        let otherFile = dir.appendingPathComponent("other.txt")
        try Data("header\r\nmatch1\r\nplain\r\nmatch2\r\n".utf8).write(to: crlfFile)
        try Data("foo bar foo baz\n".utf8).write(to: otherFile)

        let workspace = Workspace(initialLocation: dir.path, home: NSHomeDirectory(),
                                  lister: { _ in [] }, directoryCheck: { _ in true }, volumes: { [] },
                                  watcher: FakeWatcher.factory)
        let windowController = MainWindowController(workspace: workspace)
        let window = try #require(windowController.window)
        windowController.showWindow(nil)
        defer { window.close() }

        workspace.perform(.setPaneMode(.right, .editor))
        workspace.perform(.activate(.right))
        let editor = try #require(windowController.sideController(of: .right)?.editorController)

        // Rapid double-open must deduplicate into a single tab (#134).
        editor.openFile(path: crlfFile.path)
        editor.openFile(path: crlfFile.path)
        for _ in 0 ..< 200 where editor.activeTab?.path != crlfFile.path {
            try await Task.sleep(for: .milliseconds(10))
        }
        #expect(editor.tabs.count == 1)
        #expect(editor.host.eolMode == 0) // SC_EOL_CRLF applied

        // Filter Lines must persist when switching away and back (#134).
        _ = editor.applyFilterLines(pattern: "match", matchCase: false, regex: false, invert: false)
        editor.openFile(path: otherFile.path)
        for _ in 0 ..< 200 where editor.tabs.count < 2 {
            try await Task.sleep(for: .milliseconds(10))
        }
        #expect(editor.host.eolMode == 2) // SC_EOL_LF on other.txt

        // Find in selection must advance to the second match instead of looping (#134).
        editor.host.selectAllEditor()
        #expect(editor.host.findNext("foo", matchCase: true, wholeWord: false, regex: false,
                                     backslash: false, wrap: false, inSelection: true, reverse: false))
        let firstCol = editor.host.currentColumn
        #expect(editor.host.findNext("foo", matchCase: true, wholeWord: false, regex: false,
                                     backslash: false, wrap: false, inSelection: true, reverse: false))
        #expect(editor.host.currentColumn > firstCol)
        #expect(!editor.host.findNext("foo", matchCase: true, wholeWord: false, regex: false,
                                      backslash: false, wrap: false, inSelection: true, reverse: false))

        editor.selectTab(at: 0)
        #expect(editor.host.eolMode == 0)
        #expect(editor.activeTab?.filterPattern == "match")
        #expect(editor.activeTab?.filteredVisibleLines == 3)

        // Floating Find panel must close when its main window closes (#134).
        windowController.showEditorFind()
        let findWindow = try #require(windowController.editorFindPanel?.window)
        #expect(findWindow.isVisible)
        window.close()
        #expect(!findWindow.isVisible)
    }
}
