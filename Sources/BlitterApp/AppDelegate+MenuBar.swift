import AppKit
import BlitterModel

/// The menu bar's action items (#24): the File menu, and the Edit menu after its own items, are
/// built from the settings and rebuilt when they change.
extension AppDelegate {
    /// Marks the Edit menu's items that come from the settings, so a rebuild replaces only them.
    private static let fromSettings = 24

    /// Go → Favorites (#72): each favorite as the tree shows it, the first nine with ⌃1 … ⌃9.
    /// Rebuilt only when they change, so the shortcuts are always in place.
    func updateFavoritesMenu() {
        let favorites = workspace.treeRoots.filter { $0.section == .favorites }
        guard favorites != renderedFavorites else {
            return
        }
        renderedFavorites = favorites
        favoritesMenu.removeAllItems()
        for (index, favorite) in favorites.enumerated() {
            let item = favoritesMenu.addItem(withTitle: favorite.title, action: #selector(goToFavorite(_:)),
                                             keyEquivalent: index < 9 ? String(index + 1) : "")
            item.keyEquivalentModifierMask = .control
            item.target = self
            item.representedObject = favorite.path
            item.toolTip = favorite.path
        }
        if favorites.isEmpty {
            favoritesMenu.addItem(withTitle: "No Favorites", action: nil, keyEquivalent: "")
        }
    }

    /// The active side goes to the favorite.
    @objc func goToFavorite(_ sender: NSMenuItem) {
        if let path = sender.representedObject as? String {
            workspace.perform(.navigate(workspace.activeSide, path: path))
        }
    }

    /// The Blitter menu: About, Settings…, Open Settings File, the command-line tool (#97), Quit.
    func makeAppMenu() -> NSMenu {
        let appMenu = NSMenu()
        let about = appMenu.addItem(withTitle: "About Blitter", action: #selector(showAbout(_:)), keyEquivalent: "")
        about.target = self
        appMenu.addItem(.separator())
        let settings = appMenu.addItem(withTitle: "Settings…", action: #selector(openSettings(_:)), keyEquivalent: ",")
        settings.target = self
        let settingsFile = appMenu.addItem(withTitle: "Open Settings File", action: #selector(openSettingsFile(_:)),
                                           keyEquivalent: "")
        settingsFile.target = self
        appMenu.addItem(.separator())
        // #97: its title follows the tool's state (validateMenuItem).
        appMenu.addItem(withTitle: Self.commandLineToolTitle(commandLineToolStatus),
                        action: #selector(toggleCommandLineTool(_:)), keyEquivalent: "").target = self
        appMenu.addItem(.separator())
        appMenu.addItem(withTitle: "Quit Blitter", action: #selector(NSApplication.terminate(_:)), keyEquivalent: "q")
        return appMenu
    }

    func makeViewMenu() -> NSMenu {
        let viewMenu = NSMenu(title: "View")
        addItem(to: viewMenu, title: "Switch Active Side", action: #selector(switchActiveSide(_:)),
                key: "\t", modifiers: [])
        addItem(to: viewMenu, title: "Show Hidden Files", action: #selector(toggleHiddenFiles(_:)),
                key: ".", modifiers: [.command, .shift])
        // #107: checked while a plain drag copies; the action, so the toolbar can show it too.
        addActionItem(to: viewMenu, "toggle-drag-copies", key: "m", modifiers: [.command, .shift])
        addItem(to: viewMenu, title: "Refresh", action: #selector(refresh(_:)), key: "r", modifiers: [.command])
        viewMenu.addItem(.separator())
        addItem(to: viewMenu, title: "New Tab", action: #selector(newTab(_:)), key: "t", modifiers: [.command])
        addItem(to: viewMenu, title: "Close Tab", action: #selector(closeTab(_:)), key: "w", modifiers: [.command])
        addItem(to: viewMenu, title: "Next Tab", action: #selector(nextTab(_:)), key: "\t", modifiers: [.control])
        addItem(to: viewMenu, title: "Previous Tab", action: #selector(previousTab(_:)), key: "\t",
                modifiers: [.control, .shift])
        viewMenu.addItem(withTitle: "Layout", action: nil, keyEquivalent: "").submenu = makeLayoutMenu()
        viewMenu.addItem(.separator())
        addItem(to: viewMenu, title: "Select Theme…", action: #selector(openThemePicker(_:)), key: "", modifiers: [])
        addItem(to: viewMenu, title: "Toggle Output / Find in Files", action: #selector(toggleOutputPane(_:)),
                key: "o", modifiers: [.command, .shift])
        // The lists' font (#63); Ctrl+mouse wheel over a list or tree does the same.
        addItem(to: viewMenu, title: "Zoom In", action: #selector(zoomIn(_:)), key: "+", modifiers: [.command])
        addItem(to: viewMenu, title: "Zoom Out", action: #selector(zoomOut(_:)), key: "-", modifiers: [.command])
        addItem(to: viewMenu, title: "Actual Size", action: #selector(actualSize(_:)), key: "0", modifiers: [.command])
        viewMenu.addItem(.separator())
        addItem(to: viewMenu, title: "Jobs…", action: #selector(showJobs(_:)), key: "", modifiers: [])
        return viewMenu
    }

    private func makeLayoutMenu() -> NSMenu {
        let layout = NSMenu(title: "Layout")
        addItem(to: layout, title: "Dual Pane", action: #selector(setDualPane(_:)), key: "\\", modifiers: [.command])
        addItem(to: layout, title: "Single Pane (Active Side)", action: #selector(toggleSinglePane(_:)),
                key: "", modifiers: [])
        layout.addItem(.separator())
        addItem(to: layout, title: "Reset Split Ratio", action: #selector(resetSplitRatio(_:)),
                key: "0", modifiers: [.command, .shift])
        addItem(to: layout, title: "Split 30 / 70", action: #selector(split3070(_:)), key: "", modifiers: [])
        addItem(to: layout, title: "Split 50 / 50", action: #selector(split5050(_:)), key: "", modifiers: [])
        addItem(to: layout, title: "Split 70 / 30", action: #selector(split7030(_:)), key: "", modifiers: [])
        layout.addItem(.separator())
        addItem(to: layout, title: "Toggle Active Pane Mode (Files / Editor)", action: #selector(togglePaneMode(_:)),
                key: "e", modifiers: [.command, .shift])
        return layout
    }

    @objc func newTab(_: Any?) {
        let side = workspace.activeSide
        if workspace.paneMode(of: side) == .editor {
            windowController?.sideController(of: side)?.editorController.newUntitledDocument()
        } else {
            workspace.perform(.newTab(side))
        }
    }

    @objc func closeTab(_: Any?) {
        let side = workspace.activeSide
        if workspace.paneMode(of: side) == .editor,
           let editor = windowController?.sideController(of: side)?.editorController
        {
            editor.closeActiveTab()
        } else if workspace.tabCount(of: side) > 1 {
            workspace.perform(.closeTab(side))
        } else {
            NSApp.keyWindow?.performClose(nil)
        }
    }

    @objc func nextTab(_: Any?) {
        let side = workspace.activeSide
        if workspace.paneMode(of: side) == .editor {
            windowController?.sideController(of: side)?.editorController.nextTab()
        } else {
            workspace.perform(.nextTab(side))
        }
    }

    @objc func previousTab(_: Any?) {
        let side = workspace.activeSide
        if workspace.paneMode(of: side) == .editor {
            windowController?.sideController(of: side)?.editorController.previousTab()
        } else {
            workspace.perform(.previousTab(side))
        }
    }

    @objc func toggleOutputPane(_: Any?) {
        windowController?.toggleOutputPane()
    }

    @objc func openInEditor(_: Any?) {
        windowController?.openFileInEditorDialog()
    }

    @objc func saveDocument(_: Any?) {
        windowController?.saveActiveEditor(saveAs: false)
    }

    @objc func saveDocumentAs(_: Any?) {
        windowController?.saveActiveEditor(saveAs: true)
    }

    @objc func showReplace(_: Any?) {
        windowController?.showEditorReplace()
    }

    @objc func showFilterLines(_: Any?) {
        windowController?.showEditorFilterLines()
    }

    @objc func setDualPane(_: Any?) {
        if workspace.splitLayout == .dual {
            workspace.perform(.toggleSinglePane)
        } else {
            workspace.perform(.setSplitLayout(.dual))
        }
    }

    @objc func toggleSinglePane(_: Any?) {
        workspace.perform(.toggleSinglePane)
    }

    @objc func resetSplitRatio(_: Any?) {
        workspace.perform(.resetSplitRatio)
    }

    @objc func split3070(_: Any?) {
        workspace.perform(.setSplitLayout(.dual))
        workspace.perform(.setSplitRatio(0.30))
    }

    @objc func split5050(_: Any?) {
        workspace.perform(.setSplitLayout(.dual))
        workspace.perform(.setSplitRatio(0.50))
    }

    @objc func split7030(_: Any?) {
        workspace.perform(.setSplitLayout(.dual))
        workspace.perform(.setSplitRatio(0.70))
    }

    @objc func togglePaneMode(_: Any?) {
        workspace.perform(.togglePaneMode(workspace.activeSide))
    }

    func makeGitMenu() -> NSMenu {
        let gitMenu = NSMenu(title: "Git")
        for id in ["git-log", "git-diff", "git-blame", "git-commit", "git-sync", "git-stash", "git-clone",
                   "git-clean"]
        {
            addActionItem(to: gitMenu, id, key: "", modifiers: [])
        }
        return gitMenu
    }

    func makeHelpMenu() -> NSMenu {
        let helpMenu = NSMenu(title: "Help")
        addItem(to: helpMenu, title: "Blitter Manual", action: #selector(openManual(_:)), key: "", modifiers: [])
        helpMenu.addItem(.separator())
        addItem(to: helpMenu, title: "About Blitter…", action: #selector(showAbout(_:)), key: "", modifiers: [])
        NSApp.helpMenu = helpMenu
        return helpMenu
    }

    @objc func openSettingsFile(_: Any?) {
        workspace.perform(.openSettingsFile)
    }

    @objc func openThemePicker(_: Any?) {
        ThemePickerWindowController.show(workspace)
    }

    @objc func showAbout(_: Any?) {
        AboutWindowController.show()
    }

    @objc func openManual(_: Any?) {
        if let url = URL(string: "https://gersonkurz.github.io/blitter/") {
            NSWorkspace.shared.open(url)
        }
    }

    /// Rebuilds when the menus or the tools change: an item's title can come from a tool.
    func updateMenuBar() {
        updateFavoritesMenu()
        let menus = workspace.settings.menuBar
        let tools = workspace.settings.tools
        guard menus != renderedMenuBar || tools != renderedTools, let fileMenu = fileMenuItems,
              let editMenu = editMenuItems
        else {
            return
        }
        renderedMenuBar = menus
        renderedTools = tools
        fileMenu.removeAllItems()
        // The File menu's own (#96), above the settings' items: a settings file of before keeps it.
        let newWindow = fileMenu.addItem(withTitle: "New Window", action: #selector(newWindow(_:)), keyEquivalent: "n")
        newWindow.target = self
        addItem(to: fileMenu, title: "Open in Editor…", action: #selector(openInEditor(_:)),
                key: "o", modifiers: [.command])
        addItem(to: fileMenu, title: "Save", action: #selector(saveDocument(_:)), key: "s", modifiers: [.command])
        addItem(to: fileMenu, title: "Save As…", action: #selector(saveDocumentAs(_:)),
                key: "s", modifiers: [.command, .shift])
        fileMenu.addItem(.separator())
        // Ensure existing v0.5.0 settings.toml files still expose built-in editor items in File menu.
        let hasEditItems = menus.file.contains {
            if case let .action(id, _, _) = $0 {
                return id == "edit-in-other-pane" || id == "edit-in-this-pane"
            }
            return false
        }
        if !hasEditItems {
            let f4Key = Self.keyEquivalent(Shortcut(.function(4)))
            addActionItem(to: fileMenu, "edit-in-other-pane", key: f4Key, modifiers: [])
            addActionItem(to: fileMenu, "edit-in-this-pane", key: f4Key, modifiers: [.shift])
            fileMenu.addItem(.separator())
        }
        add(menus.file, to: fileMenu)
        for item in editMenu.items where item.tag == Self.fromSettings {
            editMenu.removeItem(item)
        }
        if !menus.edit.isEmpty {
            editMenu.addItem(.separator())
            editMenu.items.last?.tag = Self.fromSettings
            add(menus.edit, to: editMenu)
        }
    }

    private func add(_ items: [MenuBarItem], to menu: NSMenu) {
        for item in items {
            switch item {
            case .separator:
                menu.addItem(.separator())
            case let .action(id, shortcut, alternate):
                let key = shortcut.map(Self.keyEquivalent) ?? ""
                addActionItem(to: menu, id, key: key, modifiers: shortcut.map(Self.modifiers) ?? [])
                menu.items.last?.isAlternate = alternate
            }
            menu.items.last?.tag = Self.fromSettings
        }
    }

    static func keyEquivalent(_ shortcut: Shortcut) -> String {
        func function(_ key: Int) -> String {
            UnicodeScalar(UInt32(key)).map { String(Character($0)) } ?? ""
        }
        return switch shortcut.key {
        case let .character(character): String(character)
        case let .function(number): function(NSF1FunctionKey + number - 1)
        case .backspace: "\u{8}"
        case .forwardDelete: function(NSDeleteFunctionKey)
        case .returnKey: "\r"
        case .tab: "\t"
        case .space: " "
        case .escape: "\u{1b}"
        case .upArrow: function(NSUpArrowFunctionKey)
        case .downArrow: function(NSDownArrowFunctionKey)
        case .leftArrow: function(NSLeftArrowFunctionKey)
        case .rightArrow: function(NSRightArrowFunctionKey)
        case .home: function(NSHomeFunctionKey)
        case .end: function(NSEndFunctionKey)
        case .pageUp: function(NSPageUpFunctionKey)
        case .pageDown: function(NSPageDownFunctionKey)
        }
    }

    static func modifiers(_ shortcut: Shortcut) -> NSEvent.ModifierFlags {
        var flags: NSEvent.ModifierFlags = []
        for modifier in shortcut.modifiers {
            switch modifier {
            case .command: flags.insert(.command)
            case .shift: flags.insert(.shift)
            case .option: flags.insert(.option)
            case .control: flags.insert(.control)
            }
        }
        return flags
    }
}
