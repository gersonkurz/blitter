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
        menu.addItem(.separator())
        addItem(to: menu, title: "Selection Add Next", action: #selector(editorSelectionAddNext(_:)),
                key: "d", modifiers: [.command])
        addItem(to: menu, title: "Selection Add Each", action: #selector(editorSelectionAddEach(_:)),
                key: "d", modifiers: [.command, .shift])
        addItem(to: menu, title: "Match Brace", action: #selector(editorMatchBrace(_:)),
                key: "]", modifiers: [.control])
        addItem(to: menu, title: "Select to Brace", action: #selector(editorSelectToBrace(_:)),
                key: "]", modifiers: [.control, .shift])
        menu.addItem(withTitle: "Bookmarks", action: nil, keyEquivalent: "").submenu = makeBookmarksMenu()
        menu.addItem(.separator())
        addItem(to: menu, title: "Read-Only", action: #selector(toggleEditorReadOnly(_:)), key: "", modifiers: [])
        let encodingMenu = NSMenu(title: "Encoding")
        for entry in EditorDocumentTab.allEncodings {
            let item = encodingMenu.addItem(withTitle: entry.title, action: #selector(selectEditorEncoding(_:)),
                                            keyEquivalent: "")
            item.target = self
            item.tag = entry.encoding.rawValue
        }
        menu.addItem(withTitle: "Encoding", action: nil, keyEquivalent: "").submenu = encodingMenu
        menu.addItem(.separator())
        addItem(to: menu, title: "Close All Tabs", action: #selector(closeAllEditorTabs(_:)), key: "", modifiers: [])
        return menu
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

    func validateEditorMenuItem(_ menuItem: NSMenuItem) -> Bool? {
        let editor = windowController?.targetEditorController()
        switch menuItem.action {
        case #selector(openSelectedFilename(_:)), #selector(saveCopy(_:)), #selector(closeAllEditorTabs(_:)),
             #selector(editorFindNext(_:)), #selector(editorFindPrevious(_:)),
             #selector(editorUseSelectionForFind(_:)), #selector(editorFindNextSelection(_:)),
             #selector(editorFindPreviousSelection(_:)), #selector(editorIncrementalSearch(_:)),
             #selector(editorGoToLine(_:)), #selector(editorSelectionAddNext(_:)),
             #selector(editorSelectionAddEach(_:)), #selector(editorMatchBrace(_:)),
             #selector(editorSelectToBrace(_:)), #selector(editorToggleBookmark(_:)),
             #selector(editorNextBookmark(_:)), #selector(editorPreviousBookmark(_:)),
             #selector(editorSelectAllBookmarks(_:)), #selector(editorClearAllBookmarks(_:)):
            return editor != nil
        case #selector(revertDocument(_:)), #selector(copyDocumentPath(_:)):
            return editor?.activeTab?.path != nil
        case #selector(toggleEditorReadOnly(_:)):
            menuItem.state = editor?.activeTab?.isReadOnly == true ? .on : .off
            return editor != nil
        case #selector(selectEditorEncoding(_:)):
            menuItem.state = editor?.activeTab?.encoding.rawValue == menuItem.tag ? .on : .off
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

    @objc func selectEditorEncoding(_ sender: NSMenuItem) {
        if let encoding = BlitterEditorEncoding(rawValue: sender.tag) {
            windowController?.targetEditorController()?.setEncoding(encoding)
        }
    }
}
