import AppKit
@testable import Blitter
@testable import BlitterModel
import Foundation
import Testing

/// SciTE Milestone 3 tests (#153): Block & Stream comments, Duplicate / Move / Case / Join / Split /
/// Reverse lines, EOL conversion, Indentation settings & conversion, Code Folding, and
/// document-word Auto-Completion.
@MainActor
struct EditorEditingTests {
    private func makeWorkspace() -> Workspace {
        Workspace(initialLocation: NSTemporaryDirectory(), home: NSHomeDirectory(),
                  lister: { _ in [] }, directoryCheck: { _ in true }, volumes: { [] },
                  watcher: FakeWatcher.factory)
    }

    @Test func blockAndStreamCommentsToggleForLanguage() {
        let editor = EditorPaneController(workspace: makeWorkspace(), side: .right)
        _ = editor.view
        editor.tabs[0].lexerName = "cpp"
        editor.host.text = "    let x = 1\n    let y = 2\n"
        editor.host.selectAllEditor()

        editor.toggleBlockComment()
        #expect(editor.host.text == "    // let x = 1\n    // let y = 2\n")

        editor.toggleBlockComment()
        #expect(editor.host.text == "    let x = 1\n    let y = 2\n")

        // Stream comment wraps and unwraps a selected expression.
        editor.host.text = "return alpha + beta\n"
        #expect(editor.host.findNext("alpha + beta", matchCase: true, wholeWord: false, regex: false,
                                     backslash: false, wrap: true, inSelection: false, reverse: false))
        editor.toggleStreamComment()
        #expect(editor.host.text == "return /* alpha + beta */\n")
        editor.toggleStreamComment()
        #expect(editor.host.text == "return alpha + beta\n")

        // Python uses '#' for block comments.
        editor.tabs[0].lexerName = "python"
        editor.host.text = "x = 1\n"
        editor.host.gotoLine(1)
        editor.toggleBlockComment()
        #expect(editor.host.text == "# x = 1\n")
    }

    @Test func duplicateMoveCaseJoinReverseAndEOLConversionWork() {
        let editor = EditorPaneController(workspace: makeWorkspace(), side: .right)
        _ = editor.view

        // Duplicate line
        editor.host.text = "one\ntwo\n"
        editor.host.gotoLine(1)
        editor.duplicateSelectionOrLine()
        #expect(editor.host.text == "one\none\ntwo\n")

        // Move line down & up
        editor.host.text = "first\nsecond\nthird\n"
        editor.host.gotoLine(1)
        editor.moveSelectedLinesDown()
        #expect(editor.host.text == "second\nfirst\nthird\n")
        editor.moveSelectedLinesUp()
        #expect(editor.host.text == "first\nsecond\nthird\n")

        // Uppercase / lowercase
        editor.host.text = "Hello World"
        editor.host.selectAllEditor()
        editor.uppercaseSelection()
        #expect(editor.host.text == "HELLO WORLD")
        editor.lowercaseSelection()
        #expect(editor.host.text == "hello world")

        // Join & Reverse lines
        editor.host.text = "aaa\nbbb\nccc"
        editor.host.selectAllEditor()
        editor.reverseSelectedLines()
        #expect(editor.host.text == "ccc\nbbb\naaa")
        editor.host.selectAllEditor()
        editor.joinSelectedLines()
        #expect(editor.host.text == "ccc bbb aaa")

        // EOL conversion LF -> CRLF -> LF
        editor.host.text = "a\nb\nc\n"
        editor.setEOLMode(0, convert: true)
        #expect(editor.host.eolMode == 0)
        #expect(editor.host.text == "a\r\nb\r\nc\r\n")
        editor.setEOLMode(2, convert: true)
        #expect(editor.host.eolMode == 2)
        #expect(editor.host.text == "a\nb\nc\n")
    }

    @Test func indentationSettingsAndConversionWork() {
        let editor = EditorPaneController(workspace: makeWorkspace(), side: .right)
        _ = editor.view
        editor.host.text = "    if true {\n        print()\n    }\n"

        editor.applyIndentation(tabWidth: 4, indentWidth: 4, useTabs: true, convert: true)
        #expect(editor.host.useTabs)
        #expect(editor.host.text == "\tif true {\n\t\tprint()\n\t}\n")

        editor.applyIndentation(tabWidth: 4, indentWidth: 4, useTabs: false, convert: true)
        #expect(!editor.host.useTabs)
        #expect(editor.host.text == "    if true {\n        print()\n    }\n")
    }

    @Test func codeFoldingAndWordAutoCompletionWork() {
        let editor = EditorPaneController(workspace: makeWorkspace(), side: .right)
        _ = editor.view
        editor.tabs[0].lexerName = "cpp"
        editor.applyThemeAndLexer()
        editor.host.text = """
        func computeValue() {
            let computedTotal = 1
            let computeHelper = 2
            return comp
        }
        """

        // Word completion finds words starting with "comp" in document.
        editor.host.gotoLine(4, column: 16)
        let completions = editor.host.wordCompletionsAtCaret()
        #expect(completions == ["computedTotal", "computeHelper", "computeValue"])
        #expect(editor.completeWord())

        // Folding collapses and expands the function body.
        editor.host.gotoLine(1)
        editor.toggleCurrentFold()
        #expect(!editor.host.isLineVisible(2))
        editor.toggleCurrentFold()
        #expect(editor.host.isLineVisible(2))

        // Fold all contracts, then expands back.
        editor.toggleAllFolds()
        #expect(!editor.host.isLineVisible(2))
        editor.toggleAllFolds()
        #expect(editor.host.isLineVisible(2))
    }
}
