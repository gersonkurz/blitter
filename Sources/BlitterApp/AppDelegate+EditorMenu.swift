import AppKit
import BlitterModel

/// Top-level Editor menu and menu item validation for SciTE-parity commands (#151–#154).
extension AppDelegate {
    func makeEditorMenu() -> NSMenu {
        let menu = NSMenu(title: "Editor")
        addItem(to: menu, title: "Open Selected Filename", action: #selector(openSelectedFilename(_:)),
                key: "o", modifiers: [.command, .option])
        addItem(to: menu, title: "Revert", action: #selector(revertDocument(_:)), key: "", modifiers: [])
        addItem(to: menu, title: "Save a Copy…", action: #selector(saveCopy(_:)), key: "", modifiers: [])
        addItem(to: menu, title: "Copy Path", action: #selector(copyDocumentPath(_:)), key: "", modifiers: [])
        menu.addItem(.separator())
        addSearchAndNavItems(to: menu)
        menu.addItem(.separator())
        addEditingAndFoldingItems(to: menu)
        menu.addItem(.separator())
        addItem(to: menu, title: "Read-Only", action: #selector(toggleEditorReadOnly(_:)), key: "", modifiers: [])
        menu.addItem(withTitle: "Encoding", action: nil, keyEquivalent: "").submenu = makeEncodingMenu()
        menu.addItem(withTitle: "Line Endings", action: nil, keyEquivalent: "").submenu = makeLineEndingsMenu()
        addItem(to: menu, title: "Change Indentation Settings…", action: #selector(editorIndentationSettings(_:)),
                key: "", modifiers: [])
        menu.addItem(.separator())
        addItem(to: menu, title: "Close All Tabs", action: #selector(closeAllEditorTabs(_:)), key: "", modifiers: [])
        return menu
    }

    private func addSearchAndNavItems(to menu: NSMenu) {
        addItem(to: menu, title: "Find Next", action: #selector(editorFindNext(_:)), key: "g", modifiers: [.command])
        addItem(to: menu, title: "Find Previous", action: #selector(editorFindPrevious(_:)),
                key: "g", modifiers: [.command, .option])
        addItem(to: menu, title: "Use Selection for Find", action: #selector(editorUseSelectionForFind(_:)),
                key: "e", modifiers: [.command, .control])
        addItem(to: menu, title: "Find Next Selection", action: #selector(editorFindNextSelection(_:)),
                key: "", modifiers: [])
        addItem(to: menu, title: "Find Previous Selection", action: #selector(editorFindPreviousSelection(_:)),
                key: "", modifiers: [])
        addItem(to: menu, title: "Incremental Search", action: #selector(editorIncrementalSearch(_:)),
                key: "i", modifiers: [.command, .option])
        addItem(to: menu, title: "Go to Line…", action: #selector(editorGoToLine(_:)),
                key: "l", modifiers: [.command])
        addItem(to: menu, title: "Selection Add Next", action: #selector(editorSelectionAddNext(_:)),
                key: "d", modifiers: [.command])
        addItem(to: menu, title: "Selection Add Each", action: #selector(editorSelectionAddEach(_:)),
                key: "d", modifiers: [.command, .shift])
        addItem(to: menu, title: "Match Brace", action: #selector(editorMatchBrace(_:)),
                key: "]", modifiers: [.control])
        addItem(to: menu, title: "Select to Brace", action: #selector(editorSelectToBrace(_:)),
                key: "]", modifiers: [.control, .shift])
        menu.addItem(withTitle: "Bookmarks", action: nil, keyEquivalent: "").submenu = makeBookmarksMenu()
    }

    private func addEditingAndFoldingItems(to menu: NSMenu) {
        addItem(to: menu, title: "Block Comment", action: #selector(editorBlockComment(_:)),
                key: "/", modifiers: [.command])
        addItem(to: menu, title: "Stream Comment", action: #selector(editorStreamComment(_:)),
                key: "/", modifiers: [.command, .option])
        addItem(to: menu, title: "Complete Word", action: #selector(editorCompleteWord(_:)),
                key: " ", modifiers: [.control])
        menu.addItem(withTitle: "Lines & Case", action: nil, keyEquivalent: "").submenu = makeLinesCaseMenu()
        menu.addItem(withTitle: "Folding", action: nil, keyEquivalent: "").submenu = makeFoldingMenu()
    }

    private func makeBookmarksMenu() -> NSMenu {
        let menu = NSMenu(title: "Bookmarks")
        let f2Key = Self.keyEquivalent(Shortcut(.function(2)))
        addItem(to: menu, title: "Toggle Bookmark", action: #selector(editorToggleBookmark(_:)),
                key: f2Key, modifiers: [.control])
        addItem(to: menu, title: "Next Bookmark", action: #selector(editorNextBookmark(_:)),
                key: f2Key, modifiers: [.option])
        addItem(to: menu, title: "Previous Bookmark", action: #selector(editorPreviousBookmark(_:)),
                key: f2Key, modifiers: [.option, .shift])
        menu.addItem(.separator())
        addItem(to: menu, title: "Select All Bookmarks", action: #selector(editorSelectAllBookmarks(_:)),
                key: "", modifiers: [])
        addItem(to: menu, title: "Clear All Bookmarks", action: #selector(editorClearAllBookmarks(_:)),
                key: "", modifiers: [])
        return menu
    }

    private func makeLinesCaseMenu() -> NSMenu {
        let menu = NSMenu(title: "Lines & Case")
        addItem(to: menu, title: "Duplicate", action: #selector(editorDuplicate(_:)),
                key: "d", modifiers: [.command, .control])
        addItem(to: menu, title: "Move Line Up", action: #selector(editorMoveLinesUp(_:)),
                key: Self.keyEquivalent(Shortcut(.upArrow)), modifiers: [.option])
        addItem(to: menu, title: "Move Line Down", action: #selector(editorMoveLinesDown(_:)),
                key: Self.keyEquivalent(Shortcut(.downArrow)), modifiers: [.option])
        menu.addItem(.separator())
        addItem(to: menu, title: "Make Uppercase", action: #selector(editorUppercase(_:)),
                key: "u", modifiers: [.command, .control])
        addItem(to: menu, title: "Make Lowercase", action: #selector(editorLowercase(_:)),
                key: "u", modifiers: [.command, .control, .shift])
        menu.addItem(.separator())
        addItem(to: menu, title: "Join Lines", action: #selector(editorJoinLines(_:)), key: "", modifiers: [])
        addItem(to: menu, title: "Split Lines", action: #selector(editorSplitLines(_:)), key: "", modifiers: [])
        addItem(to: menu, title: "Reverse Selected Lines", action: #selector(editorReverseLines(_:)),
                key: "", modifiers: [])
        return menu
    }

    private func makeFoldingMenu() -> NSMenu {
        let menu = NSMenu(title: "Folding")
        addItem(to: menu, title: "Toggle Current Fold", action: #selector(editorToggleCurrentFold(_:)),
                key: "[", modifiers: [.command, .option])
        addItem(to: menu, title: "Toggle All Folds", action: #selector(editorToggleAllFolds(_:)),
                key: "]", modifiers: [.command, .option])
        return menu
    }

    private func makeEncodingMenu() -> NSMenu {
        let menu = NSMenu(title: "Encoding")
        for entry in EditorDocumentTab.allEncodings {
            let item = menu.addItem(withTitle: entry.title, action: #selector(selectEditorEncoding(_:)),
                                    keyEquivalent: "")
            item.target = self
            item.tag = entry.encoding.rawValue
        }
        return menu
    }

    private func makeLineEndingsMenu() -> NSMenu {
        let menu = NSMenu(title: "Line Endings")
        for (title, tag) in [("LF (Unix)", 2), ("CRLF (Windows)", 0), ("CR (Classic Mac)", 1)] {
            let item = menu.addItem(withTitle: title, action: #selector(selectEditorEOL(_:)), keyEquivalent: "")
            item.target = self
            item.tag = tag
        }
        menu.addItem(.separator())
        addItem(to: menu, title: "Convert Line Endings", action: #selector(convertEditorEOLs(_:)),
                key: "", modifiers: [])
        return menu
    }

    func validateEditorMenuItem(_ menuItem: NSMenuItem) -> Bool? {
        let editor = windowController?.targetEditorController()
        switch menuItem.action {
        case #selector(revertDocument(_:)), #selector(copyDocumentPath(_:)):
            return editor?.activeTab?.path != nil
        case #selector(toggleEditorReadOnly(_:)):
            menuItem.state = editor?.activeTab?.isReadOnly == true ? .on : .off
            return editor != nil
        case #selector(selectEditorEncoding(_:)):
            menuItem.state = editor?.activeTab?.encoding.rawValue == menuItem.tag ? .on : .off
            return editor != nil
        case #selector(selectEditorEOL(_:)):
            menuItem.state = editor?.activeTab?.eolMode == menuItem.tag ? .on : .off
            return editor != nil
        case #selector(openSelectedFilename(_:)), #selector(saveCopy(_:)), #selector(closeAllEditorTabs(_:)),
             #selector(editorFindNext(_:)), #selector(editorFindPrevious(_:)),
             #selector(editorUseSelectionForFind(_:)), #selector(editorFindNextSelection(_:)),
             #selector(editorFindPreviousSelection(_:)), #selector(editorIncrementalSearch(_:)),
             #selector(editorGoToLine(_:)), #selector(editorSelectionAddNext(_:)),
             #selector(editorSelectionAddEach(_:)), #selector(editorMatchBrace(_:)),
             #selector(editorSelectToBrace(_:)), #selector(editorToggleBookmark(_:)),
             #selector(editorNextBookmark(_:)), #selector(editorPreviousBookmark(_:)),
             #selector(editorSelectAllBookmarks(_:)), #selector(editorClearAllBookmarks(_:)),
             #selector(editorBlockComment(_:)), #selector(editorStreamComment(_:)),
             #selector(editorCompleteWord(_:)), #selector(editorDuplicate(_:)),
             #selector(editorMoveLinesUp(_:)), #selector(editorMoveLinesDown(_:)),
             #selector(editorUppercase(_:)), #selector(editorLowercase(_:)),
             #selector(editorJoinLines(_:)), #selector(editorSplitLines(_:)),
             #selector(editorReverseLines(_:)), #selector(editorToggleCurrentFold(_:)),
             #selector(editorToggleAllFolds(_:)), #selector(convertEditorEOLs(_:)),
             #selector(editorIndentationSettings(_:)):
            return editor != nil
        default:
            return nil
        }
    }

    @objc func openSelectedFilename(_: Any?) { windowController?.targetEditorController()?.openSelectedFilename() }
    @objc func revertDocument(_: Any?) { windowController?.targetEditorController()?.revertActiveDocument() }
    @objc func saveCopy(_: Any?) { windowController?.targetEditorController()?.saveCopyOfActiveDocument() }
    @objc func copyDocumentPath(_: Any?) { windowController?.targetEditorController()?.copyActiveDocumentPath() }
    @objc func toggleEditorReadOnly(_: Any?) { windowController?.targetEditorController()?.toggleReadOnly() }
    @objc func closeAllEditorTabs(_: Any?) { windowController?.targetEditorController()?.closeAllTabs() }
    @objc func editorFindNext(_: Any?) { windowController?.editorFindNext(reverse: false) }
    @objc func editorFindPrevious(_: Any?) { windowController?.editorFindNext(reverse: true) }
    @objc func editorUseSelectionForFind(_: Any?) { windowController?.editorUseSelectionForFind() }
    @objc func editorFindNextSelection(_: Any?) { windowController?.editorFindSelected(reverse: false) }
    @objc func editorFindPreviousSelection(_: Any?) { windowController?.editorFindSelected(reverse: true) }
    @objc func editorIncrementalSearch(_: Any?) { windowController?.showEditorIncrementalSearch() }
    @objc func editorGoToLine(_: Any?) { windowController?.showEditorGoToLine() }
    @objc func editorSelectionAddNext(_: Any?) { windowController?.targetEditorController()?.selectionAddNext() }
    @objc func editorSelectionAddEach(_: Any?) { windowController?.targetEditorController()?.selectionAddEach() }
    @objc func editorMatchBrace(_: Any?) { windowController?.targetEditorController()?.gotoMatchingBrace() }

    @objc func editorSelectToBrace(_: Any?) {
        windowController?.targetEditorController()?.gotoMatchingBrace(select: true)
    }

    @objc func editorToggleBookmark(_: Any?) { windowController?.targetEditorController()?.toggleBookmark() }
    @objc func editorNextBookmark(_: Any?) { windowController?.targetEditorController()?.nextBookmark() }
    @objc func editorPreviousBookmark(_: Any?) { windowController?.targetEditorController()?.previousBookmark() }
    @objc func editorSelectAllBookmarks(_: Any?) { windowController?.targetEditorController()?.selectAllBookmarks() }
    @objc func editorClearAllBookmarks(_: Any?) { windowController?.targetEditorController()?.clearAllBookmarks() }
    @objc func editorBlockComment(_: Any?) { windowController?.targetEditorController()?.toggleBlockComment() }
    @objc func editorStreamComment(_: Any?) { windowController?.targetEditorController()?.toggleStreamComment() }
    @objc func editorCompleteWord(_: Any?) { windowController?.targetEditorController()?.completeWord() }
    @objc func editorDuplicate(_: Any?) { windowController?.targetEditorController()?.duplicateSelectionOrLine() }
    @objc func editorMoveLinesUp(_: Any?) { windowController?.targetEditorController()?.moveSelectedLinesUp() }
    @objc func editorMoveLinesDown(_: Any?) { windowController?.targetEditorController()?.moveSelectedLinesDown() }
    @objc func editorUppercase(_: Any?) { windowController?.targetEditorController()?.uppercaseSelection() }
    @objc func editorLowercase(_: Any?) { windowController?.targetEditorController()?.lowercaseSelection() }
    @objc func editorJoinLines(_: Any?) { windowController?.targetEditorController()?.joinSelectedLines() }
    @objc func editorSplitLines(_: Any?) { windowController?.targetEditorController()?.splitSelectedLines() }
    @objc func editorReverseLines(_: Any?) { windowController?.targetEditorController()?.reverseSelectedLines() }
    @objc func editorToggleCurrentFold(_: Any?) { windowController?.targetEditorController()?.toggleCurrentFold() }
    @objc func editorToggleAllFolds(_: Any?) { windowController?.targetEditorController()?.toggleAllFolds() }
    @objc func convertEditorEOLs(_: Any?) { windowController?.targetEditorController()?.convertEOLsToCurrentMode() }
    @objc func editorIndentationSettings(_: Any?) { windowController?.showEditorIndentationSettings() }

    @objc func selectEditorEncoding(_ sender: NSMenuItem) {
        if let encoding = BlitterEditorEncoding(rawValue: sender.tag) {
            windowController?.targetEditorController()?.setEncoding(encoding)
        }
    }

    @objc func selectEditorEOL(_ sender: NSMenuItem) {
        windowController?.targetEditorController()?.setEOLMode(sender.tag, convert: true)
    }
}
