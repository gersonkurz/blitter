import Foundation

/// One entry in `[favorites].folders` (#144, #148): either a plain path (`"~/Projects"`) or a
/// custom display name paired with a path (`"Work|~/Projects"`).
public struct FavoriteEntry: Equatable, Sendable {
    public var customName: String?
    public var path: String

    public init(customName: String? = nil, path: String) {
        let cleaned = customName?
            .replacingOccurrences(of: "|", with: "")
            .trimmingCharacters(in: .whitespaces)
        self.customName = cleaned?.isEmpty == false ? cleaned : nil
        self.path = path
    }

    public static func parse(_ raw: String) -> FavoriteEntry {
        guard let sep = raw.firstIndex(of: "|") else {
            return FavoriteEntry(customName: nil, path: raw)
        }
        let name = String(raw[..<sep])
        let path = String(raw[raw.index(after: sep)...])
        return FavoriteEntry(customName: name, path: path)
    }

    /// Serialized form for `[favorites].folders`: `"path"` unless a distinct custom name is set.
    public var serialized: String {
        guard let name = customName, !name.isEmpty else {
            return path
        }
        let leaf = Paths.lastComponent(of: path)
        if name == leaf {
            return path
        }
        return "\(name)|\(path)"
    }

    public func displayTitle(home: String) -> String {
        if let customName, !customName.isEmpty {
            return customName
        }
        if path == home || path == "~" {
            return "Home"
        }
        return Paths.lastComponent(of: path)
    }
}

/// An entry of the tree's menu that changes the favorites.
public struct FavoriteMenuItem: Sendable {
    public let title: String
    public let command: Command
}

// MARK: Favorites

/// The tree's Favorites section: folders the user keeps at hand, in their order (#72). They are
/// `[favorites] folders` in the settings file; while the file has none, those saved with the
/// window state (set up in the tree before) stay, and the first change writes them to the file —
/// only that line, as zooming does with the font size. Changing them rebuilds the tree's roots
/// and the Go menu.
public extension Workspace {
    /// The favorites parsed with expanded absolute paths, in order, each path once (the first kept).
    var favoriteEntries: [FavoriteEntry] {
        var seen: Set<String> = []
        let rawList = pendingFavorites ?? settings.favorites ?? stateFavorites
        return rawList.compactMap { raw in
            let parsed = FavoriteEntry.parse(raw)
            let expanded = expandingHome(parsed.path)
            guard !expanded.isEmpty, seen.insert(expanded).inserted else {
                return nil
            }
            return FavoriteEntry(customName: parsed.customName, path: expanded)
        }
    }

    /// The favorites as absolute paths, in order, each once (the first kept): the file may name
    /// one twice, also as "~" and as its full path, and each is one root in the tree.
    var favorites: [String] {
        favoriteEntries.map(\.path)
    }

    /// The favorites as the settings file writes them ("~" for the home folder).
    var favoritesAsWritten: [String] {
        pendingFavorites ?? settings.favorites ?? stateFavorites.map { raw in
            let parsed = FavoriteEntry.parse(raw)
            return FavoriteEntry(customName: parsed.customName, path: abbreviatingHome(parsed.path)).serialized
        }
    }

    /// What the tree's menu offers for `folder`: to add it, or, for a favorite, to move it up or
    /// down (where it can go) and to remove it.
    func favoriteMenu(for folder: String) -> [FavoriteMenuItem] {
        guard let index = favorites.firstIndex(of: folder) else {
            return [FavoriteMenuItem(title: "Add to Favorites", command: .addFavorite(folder))]
        }
        var items: [FavoriteMenuItem] = []
        if index > 0 {
            items.append(FavoriteMenuItem(title: "Move Up in Favorites", command: .moveFavorite(folder, offset: -1)))
        }
        if index < favorites.count - 1 {
            items.append(FavoriteMenuItem(title: "Move Down in Favorites", command: .moveFavorite(folder, offset: 1)))
        }
        items.append(FavoriteMenuItem(title: "Remove from Favorites", command: .removeFavorite(folder)))
        return items
    }

    /// "~/Projects" → "/Users/me/Projects"; any other path as it is.
    func expandingHome(_ path: String) -> String {
        path == "~" ? home : path.hasPrefix("~/") ? home + path.dropFirst() : path
    }

    /// "/Users/me/Projects" → "~/Projects": the settings file travels to another Mac.
    func abbreviatingHome(_ path: String) -> String {
        path == home ? "~" : path.hasPrefix(home + "/") ? "~" + path.dropFirst(home.count) : path
    }

    internal func addFavorite(_ path: String) -> Bool {
        guard !favorites.contains(path) else {
            return false
        }
        setFavorites(favoriteEntries + [FavoriteEntry(path: path)])
        return false // rebuilding notifies
    }

    internal func removeFavorite(_ path: String) -> Bool {
        guard favorites.contains(path) else {
            return false
        }
        setFavorites(favoriteEntries.filter { $0.path != path })
        return false
    }

    internal func moveFavorite(_ path: String, by offset: Int) -> Bool {
        var list = favoriteEntries
        guard let index = list.firstIndex(where: { $0.path == path }) else {
            return false
        }
        let (target, overflow) = index.addingReportingOverflow(offset)
        guard !overflow, list.indices.contains(target) else {
            return false // it would leave the list
        }
        list.insert(list.remove(at: index), at: target)
        setFavorites(list)
        return false
    }

    /// A change from the tree or the file list: shown at once, then written to the settings file.
    private func setFavorites(_ entries: [FavoriteEntry]) {
        let before = favorites
        let written = entries.map { entry in
            FavoriteEntry(customName: entry.customName, path: abbreviatingHome(entry.path)).serialized
        }
        settings.favorites = written
        stateFavorites = entries.map(\.serialized)
        pendingFavorites = written
        for window in app.workspaces { // every window's tree has them (#96)
            window.favoritesChanged(from: before)
        }
        saveFavorites()
    }

    /// The list changed (here or in the file): folders no longer among them lose their tree
    /// nodes (collapsed, so nothing is watched or read for them, #55 review), and the roots are
    /// built again. The same folders under other roots stay as they are.
    internal func favoritesChanged(from before: [String]) {
        let now = Set(favorites)
        for gone in before where !now.contains(gone) {
            let root = TreeSection.favorites.rawValue + ":" + gone
            for side in Side.allCases {
                for node in sides[side]?.tree.expanded ?? [] where node.root == root {
                    _ = collapseTreeNode(side, node)
                }
            }
        }
        rebuildTreeRoots()
    }

    /// The favorites, then the volumes and cloud drives read so far. Each side's tree selects its
    /// folder again, under a root that still contains it.
    internal func rebuildTreeRoots() {
        treeRoots = TreeRoots.favorites(favoriteEntries, home: home)
            + TreeRoots.Part.allCases.flatMap { rootParts[$0] ?? [] }
        for side in Side.allCases {
            revealInTree(side, preferredRoot: nil)
        }
        notifyChange()
    }

    /// Writes the newest list into the settings file, one save after the other. Problems become a
    /// notice; the list stays as shown.
    private func saveFavorites() {
        guard let path = settingsFile, let list = pendingFavorites else {
            pendingFavorites = nil // the defaults only (tests): nothing to save
            return
        }
        // Each save is the newest only by its number: a list can come back to an earlier one
        // (#72 review), and an older save must then neither stand in for nor clear the newest.
        favoritesSaves += 1
        let generation = favoritesSaves
        let previous = favoritesSave
        let window = settingsSave // a Settings window save that started before: this one comes after it
        let beforeReplace = settingsFileBeforeReplace
        favoritesSave = Task { [self] in
            // Holds this window until done: the save is every window's (#96 review), so closing
            // the window that started it must not drop it.
            await previous?.value
            await window?.value
            guard generation == favoritesSaves else {
                return // a newer change saves
            }
            let (problem, created) = await Self.editSettingsFile(
                path, what: "favorites", beforeReplace: beforeReplace,
                refusal: "the settings file sets them in a way only a text editor can change; change [favorites] there."
            ) { Settings.settingFavorites(list, in: $0) }
            if created {
                updateWatchedFolders(retry: true)
            }
            if generation == favoritesSaves {
                pendingFavorites = nil // the file has it now
                favoritesSave = nil
            }
            if let problem {
                addNotice(problem)
                notifyChange()
            }
        }
    }

    /// Writes a change still to be written; the app waits for this before it quits.
    func finishSavingFavorites() async {
        while let save = favoritesSave {
            await save.value
            if favoritesSave == save {
                break
            }
        }
    }
}
