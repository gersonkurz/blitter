import AppKit
import BlitterModel

/// The side's Favorites & Recent Folders dropdown (#74, #90, #143, #149) and inline Favorite star
/// toggle at the path bar's right. Combines Favorite folders (with custom display names), smart
/// Recent Locations (excluding the current folder, its breadcrumb ancestors, and Favorites; pinned
/// first with a pin; ⌥ offers Unpin or Remove), plus Pin/Unpin, Add/Remove Favorite, Edit Path…,
/// and Manage Favorites….
extension FileListViewController {
    func installViews(in root: NSView, scrollView: NSScrollView) {
        navigationButtons.onCommand = { [weak self] command in self?.workspace.perform(command) }
        for subview in [
            navigationButtons,
            breadcrumbBar,
            pathField,
            favoriteButton,
            recentFoldersButton,
            scrollView,
            quickFilterBar,
            statusBar,
            statusLabel,
        ] {
            subview.translatesAutoresizingMaskIntoConstraints = false
            root.addSubview(subview)
        }
        NSLayoutConstraint.activate([
            navigationButtons.leadingAnchor.constraint(equalTo: root.leadingAnchor, constant: 6),
            navigationButtons.centerYAnchor.constraint(equalTo: pathField.centerYAnchor),
            pathField.topAnchor.constraint(equalTo: root.topAnchor, constant: 6),
            pathField.leadingAnchor.constraint(equalTo: navigationButtons.trailingAnchor, constant: 6),
            pathField.trailingAnchor.constraint(equalTo: favoriteButton.leadingAnchor, constant: -2),
            breadcrumbBar.topAnchor.constraint(equalTo: pathField.topAnchor),
            breadcrumbBar.bottomAnchor.constraint(equalTo: pathField.bottomAnchor),
            breadcrumbBar.leadingAnchor.constraint(equalTo: pathField.leadingAnchor),
            breadcrumbBar.trailingAnchor.constraint(equalTo: pathField.trailingAnchor),
            favoriteButton.trailingAnchor.constraint(equalTo: recentFoldersButton.leadingAnchor, constant: -2),
            favoriteButton.centerYAnchor.constraint(equalTo: pathField.centerYAnchor),
            recentFoldersButton.trailingAnchor.constraint(equalTo: root.trailingAnchor, constant: -6),
            recentFoldersButton.centerYAnchor.constraint(equalTo: pathField.centerYAnchor),
            scrollView.topAnchor.constraint(equalTo: pathField.bottomAnchor, constant: 6),
            scrollView.leadingAnchor.constraint(equalTo: root.leadingAnchor),
            scrollView.trailingAnchor.constraint(equalTo: root.trailingAnchor),
            scrollView.bottomAnchor.constraint(equalTo: quickFilterBar.topAnchor),
            quickFilterBar.leadingAnchor.constraint(equalTo: root.leadingAnchor),
            quickFilterBar.trailingAnchor.constraint(equalTo: root.trailingAnchor),
            quickFilterBar.bottomAnchor.constraint(equalTo: statusBar.topAnchor),
            statusBar.leadingAnchor.constraint(equalTo: root.leadingAnchor),
            statusBar.trailingAnchor.constraint(equalTo: root.trailingAnchor),
            statusBar.bottomAnchor.constraint(equalTo: root.bottomAnchor),
            statusLabel.centerYAnchor.constraint(equalTo: scrollView.centerYAnchor),
            statusLabel.leadingAnchor.constraint(equalTo: root.leadingAnchor, constant: 20),
            statusLabel.trailingAnchor.constraint(equalTo: root.trailingAnchor, constant: -20),
            root.widthAnchor.constraint(greaterThanOrEqualToConstant: 300),
        ])
    }

    func renderPathBar(state: SideState, isActive: Bool) {
        if pathField.currentEditor() == nil {
            pathField.stringValue = Self.shownLocation(state)
        }
        let accent = pathFieldColor(isActive: isActive)
        pathField.textColor = accent
        let showTextField = isEditingPath || state.find != nil
        pathField.isHidden = !showTextField
        breadcrumbBar.isHidden = showTextField
        if !showTextField {
            breadcrumbBar.render(path: state.location, isActive: isActive, palette: palette, accentColor: accent)
        }
        renderFavoriteButton(location: state.location)
    }

    func enterPathEditMode() {
        workspace.perform(.activate(side))
        isEditingPath = true
        breadcrumbBar.isHidden = true
        pathField.isHidden = false
        pathField.stringValue = Self.shownLocation(workspace.state(of: side))
        view.window?.makeFirstResponder(pathField)
    }

    func exitPathEditMode() {
        isEditingPath = false
        let state = workspace.state(of: side)
        let showTextField = state.find != nil
        pathField.isHidden = !showTextField
        breadcrumbBar.isHidden = showTextField
        if !showTextField {
            let isActive = workspace.activeSide == side
            breadcrumbBar.render(path: state.location, isActive: isActive, palette: palette,
                                 accentColor: pathFieldColor(isActive: isActive))
        }
    }

    func configureFavoriteButton() {
        let button = favoriteButton
        button.image = NSImage(systemSymbolName: "star", accessibilityDescription: "Add to Favorites")
        button.toolTip = "Add to Favorites"
        button.bezelStyle = .accessoryBarAction
        button.isBordered = true
        button.controlSize = .small
        button.target = self
        button.action = #selector(favoriteToggleClicked(_:))
    }

    func renderFavoriteButton(location: String) {
        let isFav = workspace.favorites.contains(location)
        let symbol = isFav ? "star.fill" : "star"
        favoriteButton.image = NSImage(systemSymbolName: symbol, accessibilityDescription: "Toggle Favorite")
        favoriteButton.contentTintColor = isFav ? .controlAccentColor : nil
        favoriteButton.toolTip = isFav ? "Remove from Favorites" : "Add to Favorites"
    }

    @objc private func favoriteToggleClicked(_: Any?) {
        workspace.perform(.activate(side))
        let loc = workspace.state(of: side).location
        if workspace.favorites.contains(loc) {
            workspace.perform(.removeFavorite(loc))
        } else {
            workspace.perform(.addFavorite(loc))
        }
    }

    func configureRecentFoldersButton() {
        let button = recentFoldersButton
        button.image = NSImage(systemSymbolName: "chevron.down", accessibilityDescription: "Favorites & Recent Folders")
        button.toolTip = "Favorites & Recent Folders (⌘Y)"
        button.bezelStyle = .accessoryBarAction
        button.isBordered = true
        button.controlSize = .small
        button.target = self
        button.action = #selector(recentFoldersClicked(_:))
    }

    @objc private func recentFoldersClicked(_: Any?) {
        showRecentFolders()
    }

    /// Opens the menu below the path bar; it closes when a folder is picked or the menu is left.
    func showRecentFolders() {
        workspace.perform(.activate(side)) // as a click anywhere else in the side does
        let menu = makeRecentFoldersMenu()
        menu.minimumWidth = recentFoldersButton.frame.maxX - pathField.frame.minX
        let anchor: NSView = breadcrumbBar.isHidden ? pathField : breadcrumbBar
        let below = anchor.isFlipped ? anchor.bounds.maxY + 2 : anchor.bounds.minY - 2
        menu.popUp(positioning: nil, at: NSPoint(x: 0, y: below), in: anchor)
    }

    /// True if `candidate` is equal to `current` or an ancestor already clickable in breadcrumbs.
    static func isSameOrAncestor(_ candidate: String, of current: String) -> Bool {
        if candidate == current {
            return true
        }
        if candidate == "/" {
            return current.hasPrefix("/")
        }
        return current.hasPrefix(candidate + "/")
    }

    /// The smart Favorites + Recent Folders menu as the side stands now (tests read it).
    func makeRecentFoldersMenu() -> NSMenu {
        let state = workspace.state(of: side)
        let pinned = Set(state.recentFolders.pinned)
        let menu = NSMenu(title: "Favorites & Recent Folders")
        menu.autoenablesItems = false

        var shownPaths: Set<String> = []
        let hasFavorites = appendFavoriteItems(to: menu, shownPaths: &shownPaths)
        let hasRecent = appendRecentItems(to: menu, state: state, pinned: pinned, shownPaths: &shownPaths)
        if !hasFavorites, !hasRecent {
            menu.addItem(withTitle: "No Recent Folders", action: nil, keyEquivalent: "").isEnabled = false
        }
        appendPathMenuFooter(to: menu, state: state, pinned: pinned)
        return menu
    }

    private func appendFavoriteItems(to menu: NSMenu, shownPaths: inout Set<String>) -> Bool {
        let favorites = workspace.treeRoots.filter { $0.section == .favorites }
        guard !favorites.isEmpty else {
            return false
        }
        let header = menu.addItem(withTitle: "Favorites", action: nil, keyEquivalent: "")
        header.isEnabled = false
        for favorite in favorites where shownPaths.insert(favorite.path).inserted {
            let shortPath = workspace.abbreviatingHome(favorite.path)
            let label = favorite.title == shortPath ? shortPath : "\(favorite.title)  (\(shortPath))"
            let item = menu.addItem(withTitle: label, action: #selector(recentFolderChosen(_:)), keyEquivalent: "")
            item.target = self
            item.representedObject = favorite.path
            item.toolTip = favorite.path
            item.image = NSImage(systemSymbolName: "star.fill", accessibilityDescription: "Favorite")
        }
        return true
    }

    private func appendRecentItems(to menu: NSMenu, state: SideState, pinned: Set<String>,
                                   shownPaths: inout Set<String>) -> Bool
    {
        let recent = workspace.recentFolders(of: side).filter { folder in
            !Self.isSameOrAncestor(folder, of: state.location) && shownPaths.insert(folder).inserted
        }
        guard !recent.isEmpty else {
            return false
        }
        if !menu.items.isEmpty {
            menu.addItem(.separator())
        }
        let header = menu.addItem(withTitle: "Recent Locations", action: nil, keyEquivalent: "")
        header.isEnabled = false
        for folder in recent {
            let isPinned = pinned.contains(folder)
            let item = menu.addItem(withTitle: folder, action: #selector(recentFolderChosen(_:)), keyEquivalent: "")
            item.target = self
            item.representedObject = folder
            if isPinned {
                item.image = NSImage(systemSymbolName: "pin.fill", accessibilityDescription: "Pinned")
            }
            let change: RecentFolderChange = isPinned ? .unpin : .remove
            let alternate = addRecentFolderChange(
                isPinned ? "Unpin “\(folder)”" : "Remove “\(folder)” from Recent Folders", change, folder, to: menu
            )
            alternate.isAlternate = true
            alternate.keyEquivalentModifierMask = .option
        }
        return true
    }

    private func appendPathMenuFooter(to menu: NSMenu, state: SideState, pinned: Set<String>) {
        menu.addItem(.separator())
        let isPinned = pinned.contains(state.location)
        addRecentFolderChange(isPinned ? "Unpin This Folder" : "Pin This Folder", isPinned ? .unpin : .pin,
                              state.location, to: menu)
        let isFav = workspace.favorites.contains(state.location)
        let favAction = menu.addItem(
            withTitle: isFav ? "Remove Current Folder from Favorites" : "Add Current Folder to Favorites",
            action: #selector(favoriteToggleClicked(_:)),
            keyEquivalent: ""
        )
        favAction.target = self
        let editAction = menu.addItem(withTitle: "Edit Path…", action: #selector(editPathClicked(_:)),
                                      keyEquivalent: "")
        editAction.target = self
        let manageAction = menu.addItem(withTitle: "Manage Favorites…", action: #selector(manageFavoritesClicked(_:)),
                                        keyEquivalent: "")
        manageAction.target = self
    }

    @objc private func editPathClicked(_: Any?) {
        enterPathEditMode()
    }

    @objc private func manageFavoritesClicked(_: Any?) {
        SettingsWindowController.show(workspace, tab: .favorites)
    }

    @discardableResult
    private func addRecentFolderChange(_ title: String, _ change: RecentFolderChange, _ folder: String,
                                       to menu: NSMenu) -> NSMenuItem
    {
        let item = menu.addItem(withTitle: title, action: #selector(recentFolderChanged(_:)), keyEquivalent: "")
        item.target = self
        item.representedObject = RecentFolderMenuChange(folder: folder, change: change)
        return item
    }

    @objc private func recentFolderChosen(_ sender: NSMenuItem) {
        if let folder = sender.representedObject as? String {
            view.window?.makeFirstResponder(tableView) // as after a path typed in the field
            exitPathEditMode()
            workspace.perform(.navigate(side, path: folder))
        }
    }

    @objc private func recentFolderChanged(_ sender: NSMenuItem) {
        if let change = sender.representedObject as? RecentFolderMenuChange {
            workspace.perform(.recentFolder(side, change.folder, change.change))
        }
    }
}

/// What a recent folder's menu item changes, carried by the item.
private final class RecentFolderMenuChange {
    let folder: String
    let change: RecentFolderChange

    init(folder: String, change: RecentFolderChange) {
        self.folder = folder
        self.change = change
    }
}
