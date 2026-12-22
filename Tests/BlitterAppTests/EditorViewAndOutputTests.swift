import AppKit
@testable import Blitter
@testable import BlitterModel
import Foundation
import Testing

/// SciTE Milestone 4 tests (#154): View toggles (EOL, Line Numbers, Indentation Guides, Fold Margin,
/// Long Line Guide), manual Lexilla Language override, editor-scoped Zoom, Output Command Runner,
/// Next/Previous Error Message navigation, and Editor/Output focus switching.
@MainActor
struct EditorViewAndOutputTests {
    private func makeTempDir() throws -> URL {
        let dir = FileManager.default.temporaryDirectory
            .appendingPathComponent("BlitterEditorM4Tests-" + UUID().uuidString)
        try FileManager.default.createDirectory(at: dir, withIntermediateDirectories: true)
        return dir
    }

    private func makeWorkspace(in dir: URL) -> Workspace {
        Workspace(initialLocation: dir.path, home: NSHomeDirectory(),
                  lister: { _ in [] }, directoryCheck: { _ in true }, volumes: { [] },
                  watcher: FakeWatcher.factory)
    }

    @Test func viewTogglesLanguageOverrideAndEditorZoomWork() {
        let editor = EditorPaneController(workspace: makeWorkspace(in: FileManager.default.temporaryDirectory),
                                          side: .right)
        _ = editor.view

        // View toggles round-trip cleanly.
        #expect(!editor.host.showEOL)
        editor.toggleShowEOL()
        #expect(editor.host.showEOL)

        #expect(editor.host.showLineNumbers)
        editor.toggleLineNumbers()
        #expect(!editor.host.showLineNumbers)

        #expect(editor.host.showIndentationGuides)
        editor.toggleIndentationGuides()
        #expect(!editor.host.showIndentationGuides)

        #expect(editor.host.showFoldMargin)
        editor.toggleFoldMargin()
        #expect(!editor.host.showFoldMargin)

        #expect(!editor.host.showLongLineGuide)
        #expect(editor.host.longLineColumn == 120)
        editor.toggleLongLineGuide()
        #expect(editor.host.showLongLineGuide)

        // Manual Language override updates tab lexer and status bar.
        #expect(BlitterScintillaHost.supportedLexers().contains("rust"))
        editor.setLanguage("rust")
        #expect(editor.activeTab?.lexerName == "rust")
        #expect(editor.infoLabel.stringValue.contains("Rust"))

        // Editor zoom in / out / reset adjusts Scintilla zoom level.
        let initialZoom = editor.host.zoomLevel
        editor.host.zoomInEditor()
        #expect(editor.host.zoomLevel == initialZoom + 1)
        editor.host.zoomOutEditor()
        #expect(editor.host.zoomLevel == initialZoom)
        editor.host.zoomInEditor()
        editor.host.zoomInEditor()
        editor.host.resetZoomEditor()
        #expect(editor.host.zoomLevel == 0)

        // Monospaced font resolution avoids dot-prefixed system names and toggles cleanly.
        let resolvedMono = EditorThemeHelper.monospaceFontName(from: FontSettings())
        #expect(!resolvedMono.isEmpty && !resolvedMono.hasPrefix("."))
        let descriptor =
            CTFontDescriptorCreateWithAttributes([kCTFontFamilyNameAttribute: resolvedMono] as CFDictionary)
        let ctFont = CTFontCreateWithFontDescriptor(descriptor, 12, nil)
        #expect(CTFontGetSymbolicTraits(ctFont).contains(.traitMonoSpace))

        #expect(editor.useMonospacedFont)
        #expect(editor.host.currentStyleFontName == resolvedMono)
        editor.toggleMonospacedFont()
        #expect(!editor.useMonospacedFont)
        #expect(editor.host.currentStyleFontName == EditorThemeHelper.proportionalFontName(from: FontSettings()))
        editor.toggleMonospacedFont()
        #expect(editor.useMonospacedFont)
        #expect(editor.host.currentStyleFontName == resolvedMono)
    }

    @Test func outputCommandRunnerAndErrorMessageNavigationWork() async throws {
        let dir = try makeTempDir()
        defer { try? FileManager.default.removeItem(at: dir) }

        let fileA = dir.appendingPathComponent("alpha.swift")
        let fileB = dir.appendingPathComponent("beta.swift")
        try "line1\nline2\nline3\n".write(to: fileA, atomically: true, encoding: .utf8)
        try "b1\nb2\nb3\nb4\n".write(to: fileB, atomically: true, encoding: .utf8)

        let workspace = makeWorkspace(in: dir)
        let windowController = MainWindowController(workspace: workspace)
        let window = try #require(windowController.window)
        windowController.showWindow(nil)
        defer { window.close() }

        // Run a shell command producing compiler-style relative file:line: diagnostic lines.
        windowController.outputController.show(defaultFolder: dir.path)
        windowController.applyOutputVisibility()
        windowController.outputController.runShellCommand(
            "printf 'alpha.swift:2:1: warning: first\\nplain info\\nbeta.swift:4:2: error: second\\n'",
            in: dir.path
        )
        for _ in 0 ..< 200 where !windowController.outputController.lines.contains(where: {
            $0.hasPrefix("> Exit code:")
        }) {
            try await Task.sleep(for: .milliseconds(15))
        }
        #expect(windowController.outputController.lines.contains("> Exit code: 0"))

        // Step Next Message -> opens alpha.swift at line 2, then beta.swift at line 4, then Prev -> alpha.swift:2.
        #expect(windowController.stepOutputMessage(forward: true))
        let editor = try #require(windowController.targetEditorController())
        for _ in 0 ..< 200 where editor.activeTab?.path != fileA.path {
            try await Task.sleep(for: .milliseconds(10))
        }
        #expect(editor.host.currentLine == 2)

        #expect(windowController.stepOutputMessage(forward: true))
        for _ in 0 ..< 200 where editor.activeTab?.path != fileB.path {
            try await Task.sleep(for: .milliseconds(10))
        }
        #expect(editor.host.currentLine == 4)

        #expect(windowController.stepOutputMessage(forward: false))
        #expect(editor.activeTab?.path == fileA.path)
        #expect(editor.host.currentLine == 2)
    }
}
