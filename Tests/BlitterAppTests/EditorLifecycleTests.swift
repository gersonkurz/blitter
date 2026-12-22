import AppKit
@testable import Blitter
@testable import BlitterModel
import Foundation
import Testing

/// SciTE Milestone 1 tests (#151): encodings/BOM preservation & conversion, Read-Only,
/// Save a Copy, Copy Path, Open Selected Filename, Revert, external change detection,
/// Close All Tabs, and editor tab session persistence.
@MainActor
struct EditorLifecycleTests {
    private func makeTempDir() throws -> URL {
        let dir = FileManager.default.temporaryDirectory
            .appendingPathComponent("BlitterEditorLifecycleTests-" + UUID().uuidString)
        try FileManager.default.createDirectory(at: dir, withIntermediateDirectories: true)
        return dir
    }

    private func makeWorkspace(in dir: URL) -> Workspace {
        Workspace(initialLocation: dir.path, home: NSHomeDirectory(),
                  lister: { _ in [] }, directoryCheck: { _ in true }, volumes: { [] },
                  watcher: FakeWatcher.factory)
    }

    private struct EncodingCase {
        let url: URL
        let encoding: BlitterEditorEncoding
        let text: String
        let bytes: Data
    }

    @Test func encodingRoundTripPreservesBOMAndAllowsConversion() async throws {
        let dir = try makeTempDir()
        defer { try? FileManager.default.removeItem(at: dir) }

        let utf8BomURL = dir.appendingPathComponent("bom.txt")
        let utf8BomData = Data([0xEF, 0xBB, 0xBF]) + Data("héllo\n".utf8)
        try utf8BomData.write(to: utf8BomURL)

        let utf16LeURL = dir.appendingPathComponent("le.txt")
        let utf16LePayload = try #require("café\n".data(using: .utf16LittleEndian))
        let utf16LeData = Data([0xFF, 0xFE]) + utf16LePayload
        try utf16LeData.write(to: utf16LeURL)

        let utf16BeURL = dir.appendingPathComponent("be.txt")
        let utf16BePayload = try #require("über\n".data(using: .utf16BigEndian))
        let utf16BeData = Data([0xFE, 0xFF]) + utf16BePayload
        try utf16BeData.write(to: utf16BeURL)

        let latin1URL = dir.appendingPathComponent("latin1.txt")
        let latin1Data = Data([0x6E, 0x61, 0xEF, 0x76, 0x65, 0x0A]) // "naïve\n" in ISO-8859-1
        try latin1Data.write(to: latin1URL)

        let editor = EditorPaneController(workspace: makeWorkspace(in: dir), side: .right)
        _ = editor.view

        let cases = [
            EncodingCase(url: utf8BomURL, encoding: .UTF8BOM, text: "héllo\n", bytes: utf8BomData),
            EncodingCase(url: utf16LeURL, encoding: .UTF16LE, text: "café\n", bytes: utf16LeData),
            EncodingCase(url: utf16BeURL, encoding: .UTF16BE, text: "über\n", bytes: utf16BeData),
            EncodingCase(url: latin1URL, encoding: .latin1, text: "naïve\n", bytes: latin1Data),
        ]

        for entry in cases {
            editor.openFile(path: entry.url.path)
            for _ in 0 ..< 200 where editor.activeTab?.path != entry.url.path {
                try await Task.sleep(for: .milliseconds(10))
            }
            #expect(editor.activeTab?.encoding == entry.encoding)
            #expect(editor.host.text == entry.text)
            #expect(editor.saveActiveDocument(saveAs: false))
            #expect(try Data(contentsOf: entry.url) == entry.bytes)
        }

        // Convert the active Latin-1 tab to UTF-8 with BOM and verify bytes on disk.
        editor.setEncoding(.UTF8BOM)
        #expect(editor.activeTab?.encoding == .UTF8BOM)
        #expect(editor.activeTab?.isDirty == true)
        #expect(editor.saveActiveDocument(saveAs: false))
        let converted = try Data(contentsOf: latin1URL)
        #expect(converted == Data([0xEF, 0xBB, 0xBF]) + Data("naïve\n".utf8))
    }

    @Test func saveCopyReadOnlyCopyPathOpenSelectedFilenameAndCloseAllTabs() async throws {
        let dir = try makeTempDir()
        defer { try? FileManager.default.removeItem(at: dir) }

        let alpha = dir.appendingPathComponent("alpha.txt")
        let beta = dir.appendingPathComponent("beta.txt")
        let copyURL = dir.appendingPathComponent("alpha-copy.txt")
        try "see beta.txt:2 for details\n".write(to: alpha, atomically: true, encoding: .utf8)
        try "first\nsecond line\nthird\n".write(to: beta, atomically: true, encoding: .utf8)

        let editor = EditorPaneController(workspace: makeWorkspace(in: dir), side: .right)
        _ = editor.view
        editor.openFile(path: alpha.path)
        for _ in 0 ..< 200 where editor.activeTab?.path != alpha.path {
            try await Task.sleep(for: .milliseconds(10))
        }

        // Copy Path uses supplied pasteboard.
        let pasteboard = NSPasteboard(name: NSPasteboard.Name("BlitterTest-\(UUID().uuidString)"))
        #expect(editor.copyActiveDocumentPath(pasteboard: pasteboard))
        #expect(pasteboard.string(forType: .string) == alpha.path)

        // Read-Only toggle sets Scintilla read-only flag and prefixes tab title.
        editor.toggleReadOnly()
        #expect(editor.host.readOnly)
        #expect(editor.activeTab?.displayTitle.hasPrefix("[RO] ") == true)
        editor.toggleReadOnly()
        #expect(!editor.host.readOnly)

        // Save a Copy writes current text without clearing dirty flag or changing active path.
        editor.host.text = "modified see beta.txt:2\n"
        editor.tabs[editor.activeTabIndex].isDirty = true
        #expect(editor.saveCopyOfActiveDocument(to: copyURL.path))
        #expect(try String(contentsOf: copyURL, encoding: .utf8) == "modified see beta.txt:2\n")
        #expect(editor.activeTab?.isDirty == true)
        #expect(editor.activeTab?.path == alpha.path)

        // Open Selected Filename resolves relative path + :line suffix.
        #expect(editor.host.findNext("beta.txt:2", matchCase: true, wholeWord: false, regex: false,
                                     backslash: false, wrap: true, inSelection: false, reverse: false))
        #expect(editor.openSelectedFilename())
        for _ in 0 ..< 200 where editor.activeTab?.path != beta.path {
            try await Task.sleep(for: .milliseconds(10))
        }
        #expect(editor.activeTab?.path == beta.path)
        #expect(editor.host.currentLine == 2)

        // Close All Tabs replaces all tabs with a clean Untitled tab.
        defer { EditorPaneController.confirmDirtyTabHandler = nil }
        EditorPaneController.confirmDirtyTabHandler = { _ in .discard }
        editor.closeAllTabs()
        #expect(editor.tabs.count == 1)
        #expect(editor.activeTab?.path == nil)
        #expect(editor.activeTab?.isDirty == false)
    }

    @Test func revertAndExternalChangeDetectionHandleCleanAndDirtyTabs() async throws {
        let dir = try makeTempDir()
        defer { try? FileManager.default.removeItem(at: dir) }

        let doc = dir.appendingPathComponent("watch.txt")
        try "v1\n".write(to: doc, atomically: true, encoding: .utf8)

        let editor = EditorPaneController(workspace: makeWorkspace(in: dir), side: .right)
        _ = editor.view
        editor.openFile(path: doc.path)
        for _ in 0 ..< 200 where editor.activeTab?.path != doc.path {
            try await Task.sleep(for: .milliseconds(10))
        }
        #expect(editor.host.text == "v1\n")

        // Clean tab auto-reloads when file changes on disk.
        try "v2 from disk\n".write(to: doc, atomically: true, encoding: .utf8)
        editor.checkExternalChanges()
        for _ in 0 ..< 200 where editor.host.text != "v2 from disk\n" {
            try await Task.sleep(for: .milliseconds(10))
        }
        #expect(editor.host.text == "v2 from disk\n")

        // Dirty tab prompts and keeps local edits if user declines reload.
        editor.host.text = "unsaved local\n"
        editor.tabs[editor.activeTabIndex].isDirty = true
        try "v3 external change\n".write(to: doc, atomically: true, encoding: .utf8)

        defer {
            EditorPaneController.confirmExternalReloadHandler = nil
            EditorPaneController.confirmRevertHandler = nil
        }
        var prompted = false
        EditorPaneController.confirmExternalReloadHandler = { _ in
            prompted = true
            return false
        }
        editor.checkExternalChanges()
        for _ in 0 ..< 200 where !prompted {
            try await Task.sleep(for: .milliseconds(10))
        }
        #expect(prompted)
        #expect(editor.host.text == "unsaved local\n")

        // Revert reloads from disk and clears dirty state.
        EditorPaneController.confirmRevertHandler = { _ in true }
        editor.revertActiveDocument()
        for _ in 0 ..< 200 where editor.host.text != "v3 external change\n" {
            try await Task.sleep(for: .milliseconds(10))
        }
        #expect(editor.host.text == "v3 external change\n")
        #expect(editor.activeTab?.isDirty == false)
    }

    @Test func editorTabsPersistAndRestoreAcrossWorkspaceState() async throws {
        let dir = try makeTempDir()
        defer { try? FileManager.default.removeItem(at: dir) }

        let fileA = dir.appendingPathComponent("one.txt")
        let fileB = dir.appendingPathComponent("two.txt")
        try "a1\na2\n".write(to: fileA, atomically: true, encoding: .utf8)
        try "b1\nb2\nb3\n".write(to: fileB, atomically: true, encoding: .utf8)

        let workspace1 = makeWorkspace(in: dir)
        let wc1 = MainWindowController(workspace: workspace1)
        let win1 = try #require(wc1.window)
        wc1.showWindow(nil)
        wc1.openFilesInEditor([fileA.path, fileB.path], targetSide: .right)
        let editor1 = try #require(wc1.sideController(of: .right)?.editorController)
        for _ in 0 ..< 200 where editor1.tabs.count < 2 {
            try await Task.sleep(for: .milliseconds(10))
        }
        editor1.selectTab(at: 1)
        editor1.host.gotoLine(3)
        win1.close()

        let data = try JSONEncoder().encode(workspace1.savedState)
        let decoded = try JSONDecoder().decode(WorkspaceState.self, from: data)
        let workspace2 = Workspace(initialLocation: dir.path, home: NSHomeDirectory(),
                                   lister: { _ in [] }, directoryCheck: { _ in true }, volumes: { [] },
                                   watcher: FakeWatcher.factory, restoring: decoded)
        let wc2 = MainWindowController(workspace: workspace2)
        let win2 = try #require(wc2.window)
        wc2.showWindow(nil)
        defer { win2.close() }

        let editor2 = try #require(wc2.sideController(of: .right)?.editorController)
        for _ in 0 ..< 200 where editor2.tabs.count < 2 || editor2.isRestoringTabs {
            try await Task.sleep(for: .milliseconds(10))
        }
        #expect(editor2.tabs.map(\.path) == [fileA.path, fileB.path])
        #expect(editor2.activeTabIndex == 1)
    }
}
