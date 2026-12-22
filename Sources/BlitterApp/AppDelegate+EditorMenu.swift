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

    func validateEditorMenuItem(_ menuItem: NSMenuItem) -> Bool? {
        let editor = windowController?.targetEditorController()
        switch menuItem.action {
        case #selector(openSelectedFilename(_:)), #selector(saveCopy(_:)), #selector(closeAllEditorTabs(_:)):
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

    @objc func openSelectedFilename(_: Any?) {
        windowController?.targetEditorController()?.openSelectedFilename()
    }

    @objc func revertDocument(_: Any?) {
        windowController?.targetEditorController()?.revertActiveDocument()
    }

    @objc func saveCopy(_: Any?) {
        windowController?.targetEditorController()?.saveCopyOfActiveDocument()
    }

    @objc func copyDocumentPath(_: Any?) {
        windowController?.targetEditorController()?.copyActiveDocumentPath()
    }

    @objc func toggleEditorReadOnly(_: Any?) {
        windowController?.targetEditorController()?.toggleReadOnly()
    }

    @objc func selectEditorEncoding(_ sender: NSMenuItem) {
        if let encoding = BlitterEditorEncoding(rawValue: sender.tag) {
            windowController?.targetEditorController()?.setEncoding(encoding)
        }
    }

    @objc func closeAllEditorTabs(_: Any?) {
        windowController?.targetEditorController()?.closeAllTabs()
    }
}
