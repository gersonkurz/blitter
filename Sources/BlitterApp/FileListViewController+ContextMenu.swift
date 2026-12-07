import AppKit
import BlitterModel

/// The context menu (#19): right-click or ctrl-click on a row shows the menu for the items, on
/// empty space the menu for the side's folder. Which actions it lists comes from the settings.
extension FileListViewController: NSMenuDelegate {
    func configureContextMenu() {
        let menu = NSMenu()
        menu.delegate = self
        menu.autoenablesItems = false // the model lists only actions that can run
        tableView.menu = menu
    }

    func menuNeedsUpdate(_ menu: NSMenu) {
        if menu === tableView.headerView?.menu {
            fillColumnsMenu(menu) // #25
            return
        }
        guard menu === tableView.menu else {
            return
        }
        // From the keyboard the menu is for the selection as it is; the "clicked" row is made up.
        let row = tableView.isShowingContextMenuFromKeyboard ? nil : tableView.clickedRow
        prepareContextMenu(menu, clickedRow: row)
    }

    /// Like Finder: a click on an unselected row selects just that row, a click on empty space
    /// clears the selection; then the menu shows what fits. `nil` (the keyboard) keeps the
    /// selection: its menu, or the folder's if nothing is selected.
    func prepareContextMenu(_ menu: NSMenu, clickedRow: Int?) {
        workspace.perform(.activate(side))
        let selection = workspace.state(of: side).selection
        guard let row = clickedRow else {
            fillItemOrFolderMenu(menu, folder: selection.isEmpty)
            return
        }
        let onFolder = row < 0 || row >= entries.count
        if onFolder, !selection.isEmpty {
            workspace.perform(.select(side, []))
        } else if !onFolder, !selection.contains(entries[row].entry.name) {
            workspace.perform(.select(side, [entries[row].entry.name]))
        }
        fillItemOrFolderMenu(menu, folder: onFolder)
    }

    private func fillItemOrFolderMenu(_ menu: NSMenu, folder: Bool) {
        menu.fill(with: workspace.contextMenu(for: side, folder: folder), target: self,
                  action: #selector(runContextAction(_:)), apps: openWithMenu)
        guard !folder else {
            return
        }
        ensureBuiltInEditorItems(in: menu)
    }

    /// Ensures existing v0.5.0 `settings.toml` files that saved `[context_menu] items` before the
    /// built-in Scintilla editor existed still expose `Edit in Other Pane` and `Edit in This Pane`
    /// right below `Open` whenever regular files are selected.
    private func ensureBuiltInEditorItems(in menu: NSMenu) {
        let existingIDs = Set(menu.items.compactMap { $0.representedObject as? String })
        guard existingIDs.contains("open"),
              !existingIDs.contains("edit-in-other-pane"),
              !existingIDs.contains("edit-in-this-pane"),
              workspace.canRun("edit-in-other-pane", on: side),
              let openIndex = menu.items.firstIndex(where: { ($0.representedObject as? String) == "open" })
        else {
            return
        }
        let otherItem = NSMenuItem(title: "Edit in Other Pane", action: #selector(runContextAction(_:)),
                                   keyEquivalent: "")
        otherItem.target = self
        otherItem.representedObject = "edit-in-other-pane"
        let thisItem = NSMenuItem(title: "Edit in This Pane", action: #selector(runContextAction(_:)),
                                  keyEquivalent: "")
        thisItem.target = self
        thisItem.representedObject = "edit-in-this-pane"
        menu.insertItem(thisItem, at: openIndex + 1)
        menu.insertItem(otherItem, at: openIndex + 1)
    }

    /// Open With's submenus (#109), for this side.
    private func openWithMenu(setsDefault: Bool) -> NSMenu {
        OpenWithMenu(setsDefault: setsDefault) { [weak self] in
            self.map { ($0.workspace, $0.side) }
        }
    }

    @objc private func runContextAction(_ sender: NSMenuItem) {
        guard let id = sender.representedObject as? String else {
            return
        }
        workspace.perform(.runAction(id, side))
    }
}

extension NSMenu {
    /// Replaces the items with the entries; each action item runs `action` on `target` with the
    /// action id as its `representedObject`. `apps` makes the submenus of apps (#109); without
    /// it they are left out.
    func fill(with entries: [ShownMenuEntry], target: AnyObject, action: Selector,
              apps: ((_ setsDefault: Bool) -> NSMenu)? = nil)
    {
        removeAllItems()
        for entry in entries {
            switch entry {
            case let .action(id, title):
                let item = addItem(withTitle: title, action: action, keyEquivalent: "")
                item.target = target
                item.representedObject = id
            case .separator:
                addItem(.separator())
            case let .submenu(title, inner):
                let submenu = NSMenu(title: title)
                submenu.autoenablesItems = false
                submenu.fill(with: inner, target: target, action: action, apps: apps)
                addItem(withTitle: title, action: nil, keyEquivalent: "").submenu = submenu
            case let .apps(id, title, setsDefault):
                guard let apps else {
                    continue
                }
                let item = addItem(withTitle: title, action: nil, keyEquivalent: "")
                item.representedObject = id
                item.submenu = apps(setsDefault)
            }
        }
    }
}
