import AppKit
import BlitterModel

/// SciTE Milestone 3 code editing, comments, indentation, EOL conversion, folding,
/// and document-word auto-completion (#153).
extension EditorPaneController {
    func toggleBlockComment() {
        let lexer = activeTab?.lexerName ?? "null"
        let tokens = EditorCommentStyle.tokens(forLexer: lexer)
        if let block = tokens.block {
            host.toggleBlockComment(withPrefix: block)
        } else if let start = tokens.streamStart, let end = tokens.streamEnd {
            host.toggleStreamComment(withStart: start, end: end)
        }
    }

    func toggleStreamComment() {
        let lexer = activeTab?.lexerName ?? "null"
        let tokens = EditorCommentStyle.tokens(forLexer: lexer)
        if let start = tokens.streamStart, let end = tokens.streamEnd {
            host.toggleStreamComment(withStart: start, end: end)
        } else if let block = tokens.block {
            host.toggleBlockComment(withPrefix: block)
        }
    }

    func duplicateSelectionOrLine() {
        host.duplicateSelectionOrLine()
    }

    func moveSelectedLinesUp() {
        host.moveSelectedLinesUp()
    }

    func moveSelectedLinesDown() {
        host.moveSelectedLinesDown()
    }

    func uppercaseSelection() {
        host.uppercaseSelection()
    }

    func lowercaseSelection() {
        host.lowercaseSelection()
    }

    func joinSelectedLines() {
        host.joinSelectedLines()
    }

    func splitSelectedLines() {
        host.splitSelectedLines()
    }

    func reverseSelectedLines() {
        host.reverseSelectedLines()
    }

    func setEOLMode(_ eolMode: Int, convert: Bool) {
        guard tabs.indices.contains(activeTabIndex) else { return }
        tabs[activeTabIndex].eolMode = eolMode
        if convert {
            host.convertEOLs(toMode: eolMode)
        } else {
            host.eolMode = eolMode
        }
        updateStatusBar()
    }

    func convertEOLsToCurrentMode() {
        guard tabs.indices.contains(activeTabIndex) else { return }
        host.convertEOLs(toMode: tabs[activeTabIndex].eolMode)
        updateStatusBar()
    }

    func applyIndentation(tabWidth: Int, indentWidth: Int, useTabs: Bool, convert: Bool) {
        host.tabWidth = tabWidth
        host.indentWidth = indentWidth
        host.useTabs = useTabs
        if convert {
            host.convertIndentation(toUseTabs: useTabs)
        }
        updateStatusBar()
    }

    func toggleCurrentFold() {
        host.toggleCurrentFold()
    }

    func toggleAllFolds() {
        host.toggleAllFolds()
    }

    @discardableResult
    func completeWord() -> Bool {
        host.showWordAutoCompletion()
    }
}
