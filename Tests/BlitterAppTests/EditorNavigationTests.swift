import AppKit
@testable import Blitter
@testable import BlitterModel
import Foundation
import Testing

/// SciTE Milestone 2 tests (#152): direct Find Next/Prev & Selection Search, Incremental Search,
/// Go to Line[:Col], Bookmarks (toggle/next/prev/select-all/clear-all), Brace Matching, and
/// Multi-Selection (Selection Add Next / Add Each).
@MainActor
struct EditorNavigationTests {
    private func makeWorkspace() -> Workspace {
        Workspace(initialLocation: NSTemporaryDirectory(), home: NSHomeDirectory(),
                  lister: { _ in [] }, directoryCheck: { _ in true }, volumes: { [] },
                  watcher: FakeWatcher.factory)
    }

    @Test func directFindNextPrevUseSelectionAndIncrementalSearchWork() {
        let editor = EditorPaneController(workspace: makeWorkspace(), side: .right)
        _ = editor.view
        editor.host.text = "alpha one\nbeta two\nalpha three\ngamma four\nalpha five\n"
        editor.host.gotoLine(1)

        // Use Selection for Find picks up word at caret ("alpha") and steps forward & backward.
        let state = EditorSearchState()
        #expect(editor.useSelectionForFind(using: state))
        #expect(state.query == "alpha")
        #expect(editor.findNext(reverse: false, using: state))
        #expect(editor.host.currentLine == 1)
        #expect(editor.findNext(reverse: false, using: state))
        #expect(editor.host.currentLine == 3)
        #expect(editor.findNext(reverse: true, using: state))
        #expect(editor.host.currentLine == 1)

        // Incremental search highlights from anchor without jumping past current match while narrowing.
        editor.host.gotoLine(1)
        editor.showIncrementalSearch()
        #expect(!editor.incrementalSearchBar.isHidden)
        #expect(editor.performIncrementalSearch("be"))
        #expect(editor.host.currentLine == 2)
        #expect(editor.performIncrementalSearch("beta"))
        #expect(editor.host.currentLine == 2)
        #expect(!editor.performIncrementalSearch("does_not_exist"))
        editor.hideIncrementalSearch()
        #expect(editor.incrementalSearchBar.isHidden)
    }

    @Test func goToLineAndColumnPanelParsesAndNavigates() throws {
        #expect(EditorGoToLinePanelController.parseLineAndColumn("42")?.line == 42)
        #expect(EditorGoToLinePanelController.parseLineAndColumn("42")?.column == 1)
        #expect(EditorGoToLinePanelController.parseLineAndColumn("10:5")?.line == 10)
        #expect(EditorGoToLinePanelController.parseLineAndColumn("10:5")?.column == 5)
        #expect(EditorGoToLinePanelController.parseLineAndColumn("0") == nil)
        #expect(EditorGoToLinePanelController.parseLineAndColumn("abc") == nil)

        let workspace = makeWorkspace()
        let windowController = MainWindowController(workspace: workspace)
        let window = try #require(windowController.window)
        windowController.showWindow(nil)
        defer { window.close() }

        workspace.perform(.setPaneMode(.right, .editor))
        workspace.perform(.activate(.right))
        let editor = try #require(windowController.targetEditorController())
        editor.host.text = "line1\nline2\n0123456789\nline4\n"

        windowController.showEditorGoToLine()
        let panel = try #require(windowController.editorGoToLinePanel)
        panel.state.input = "3:6"
        #expect(panel.performGo())
        #expect(editor.host.currentLine == 3)
        #expect(editor.host.currentColumn == 6)
    }

    @Test func bookmarksToggleStepWrapSelectAllAndClearAll() {
        let editor = EditorPaneController(workspace: makeWorkspace(), side: .right)
        _ = editor.view
        editor.host.text = "L1\nL2\nL3\nL4\nL5\n"

        editor.host.gotoLine(2)
        editor.toggleBookmark()
        #expect(editor.host.hasBookmark(onLine: 2))

        editor.host.gotoLine(4)
        editor.toggleBookmark()
        #expect(editor.host.hasBookmark(onLine: 4))

        // Stepping wraps from line 4 -> line 2 -> line 4.
        #expect(editor.nextBookmark())
        #expect(editor.host.currentLine == 2)
        #expect(editor.nextBookmark())
        #expect(editor.host.currentLine == 4)
        #expect(editor.previousBookmark())
        #expect(editor.host.currentLine == 2)

        // Select All Bookmarks selects both bookmarked lines.
        #expect(editor.selectAllBookmarks() == 2)
        #expect(editor.host.selectionCount == 2)

        // Clear All removes all bookmarks.
        editor.clearAllBookmarks()
        #expect(!editor.host.hasBookmark(onLine: 2))
        #expect(!editor.host.hasBookmark(onLine: 4))
        #expect(!editor.nextBookmark())
    }

    @Test func braceMatchingAndMultiSelectionWork() {
        let editor = EditorPaneController(workspace: makeWorkspace(), side: .right)
        _ = editor.view
        editor.host.text = "func f(a, b) {\n    return (a + b)\n}\n"

        // Caret right before '(' at column 7 of line 1 jumps to matching ')' and selects between.
        editor.host.gotoLine(1, column: 7)
        #expect(editor.gotoMatchingBrace(select: false))
        #expect(editor.host.currentLine == 1)
        #expect(editor.host.currentColumn == 13)

        editor.host.gotoLine(1, column: 7)
        #expect(editor.gotoMatchingBrace(select: true))
        #expect(editor.host.selectedText == "(a, b)")

        // Multi-selection: Selection Add Next and Selection Add Each.
        editor.host.text = "foo bar foo baz foo\n"
        editor.host.gotoLine(1, column: 1)
        editor.selectionAddNext()
        #expect(editor.host.selectedText == "foo")
        #expect(editor.host.selectionCount == 1)

        editor.selectionAddNext()
        #expect(editor.host.selectionCount == 2)

        editor.selectionAddEach()
        #expect(editor.host.selectionCount == 3)

        editor.host.dropAdditionalSelections()
        #expect(editor.host.selectionCount == 1)
    }
}
