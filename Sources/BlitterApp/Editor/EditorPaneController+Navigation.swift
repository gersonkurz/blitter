import AppKit
import BlitterModel

/// SciTE Milestone 2 search, incremental search, bookmarks, brace matching, and multi-selection (#152).
extension EditorPaneController {
    func setUpIncrementalSearchCallbacks() {
        incrementalSearchBar.onQueryChanged = { [weak self] query in
            self?.performIncrementalSearch(query)
        }
        incrementalSearchBar.onStepNext = { [weak self] reverse in
            self?.stepIncrementalSearch(reverse: reverse)
        }
        incrementalSearchBar.onDismiss = { [weak self] in
            self?.hideIncrementalSearch()
        }
    }

    // MARK: Incremental Search

    func showIncrementalSearch(prefill: String? = nil) {
        incrementalSearchAnchor = host.currentPosition
        incrementalSearchBar.isHidden = false
        incrementalSearchHeightConstraint?.constant = 28
        if let prefill, !prefill.isEmpty, !prefill.contains("\n") {
            incrementalSearchBar.field.stringValue = prefill
        }
        incrementalSearchBar.setMatchFound(true)
        view.window?.makeFirstResponder(incrementalSearchBar.field)
        incrementalSearchBar.field.selectText(nil)
        let current = incrementalSearchBar.field.stringValue
        if !current.isEmpty {
            performIncrementalSearch(current)
        }
    }

    func hideIncrementalSearch() {
        incrementalSearchBar.isHidden = true
        incrementalSearchHeightConstraint?.constant = 0
        host.focusEditor()
    }

    @discardableResult
    func performIncrementalSearch(_ query: String) -> Bool {
        guard !query.isEmpty else {
            incrementalSearchBar.setMatchFound(true)
            return true
        }
        let found = host.incrementalFind(query, fromPosition: incrementalSearchAnchor, matchCase: false, wrap: true)
        incrementalSearchBar.setMatchFound(found)
        return found
    }

    @discardableResult
    func stepIncrementalSearch(reverse: Bool) -> Bool {
        let query = incrementalSearchBar.field.stringValue
        guard !query.isEmpty else { return false }
        let found = host.findNext(query, matchCase: false, wholeWord: false, regex: false,
                                  backslash: false, wrap: true, inSelection: false, reverse: reverse)
        if found {
            incrementalSearchAnchor = max(0, host.currentPosition - query.utf8.count)
        }
        incrementalSearchBar.setMatchFound(found)
        return found
    }

    // MARK: Direct Find Next / Previous & Selection Search

    @discardableResult
    func findNext(reverse: Bool, using state: EditorSearchState) -> Bool {
        if state.query.isEmpty {
            let sel = host.selectedText
            if !sel.isEmpty, !sel.contains("\n") {
                state.query = sel
            } else {
                let word = host.wordAtCaret
                if !word.isEmpty {
                    state.query = word
                }
            }
        }
        guard !state.query.isEmpty else { return false }
        let found = host.findNext(state.query, matchCase: state.matchCase, wholeWord: state.wholeWord,
                                  regex: state.regex, backslash: state.backslash, wrap: state.wrapAround,
                                  inSelection: state.inSelection, reverse: reverse)
        state.statusMessage = found ? "Match found." : "No match found."
        return found
    }

    @discardableResult
    func useSelectionForFind(using state: EditorSearchState) -> Bool {
        let sel = host.selectedText
        let candidate = (!sel.isEmpty && !sel.contains("\n")) ? sel : host.wordAtCaret
        guard !candidate.isEmpty else { return false }
        state.query = candidate
        return true
    }

    @discardableResult
    func findSelected(reverse: Bool, using state: EditorSearchState) -> Bool {
        guard useSelectionForFind(using: state) else { return false }
        return findNext(reverse: reverse, using: state)
    }

    // MARK: Bookmarks, Brace Matching & Multi-Selection

    func toggleBookmark() {
        host.toggleBookmark()
    }

    @discardableResult
    func nextBookmark(select: Bool = false) -> Bool {
        host.nextBookmarkSelect(select)
    }

    @discardableResult
    func previousBookmark(select: Bool = false) -> Bool {
        host.previousBookmarkSelect(select)
    }

    func clearAllBookmarks() {
        host.clearAllBookmarks()
    }

    @discardableResult
    func selectAllBookmarks() -> Int {
        host.selectAllBookmarks()
    }

    @discardableResult
    func gotoMatchingBrace(select: Bool = false) -> Bool {
        host.goto(matchingBraceSelect: select)
    }

    func selectionAddNext() {
        host.selectionAddNext()
    }

    func selectionAddEach() {
        host.selectionAddEach()
    }
}
