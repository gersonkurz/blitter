import BlitterCore
import Foundation
import UniformTypeIdentifiers

/// Going to folders: typed paths, the parent, back and forward, opening entries.
extension Workspace {
    /// A typed path. The path field shows a search as `search://…` (#48): that text is not a
    /// path, so it changes nothing (searches are typed in the Find panel), whether it is the
    /// side's own search entered again or one pasted from elsewhere.
    func navigate(_ side: Side, _ input: String) -> Bool {
        guard let state = sides[side], !input.hasPrefix(FindState.scheme), let path = Paths.resolve(
            input,
            relativeTo: state.location,
            home: home
        ) else {
            return false
        }
        return go(side, .path(path))
    }

    func goToParent(_ side: Side) -> Bool {
        guard let parent = sides[side].flatMap({ Paths.parent(of: $0.location) }) else {
            return false
        }
        return go(side, .path(parent))
    }

    enum Destination {
        case path(String)
        case back
        case forward

        func isPossible(from state: SideState) -> Bool {
            switch self {
            case .path: true
            case .back: !state.backStack.isEmpty
            case .forward: !state.forwardStack.isEmpty
            }
        }
    }

    /// Moves the side to another folder, records it in the history, starts reading it and reveals
    /// it in the tree, under `treeRoot` if given. The old listing stays visible until the new one
    /// arrives. Returns false if there is nowhere to go.
    @discardableResult
    func go(_ side: Side, _ destination: Destination, treeRoot: String? = nil) -> Bool {
        guard let current = sides[side], destination.isPossible(from: current) else {
            return false // nowhere to go: a search shown stays as it is (#48 review)
        }
        leaveFind(side) // any navigation ends a search, even to the folder it searched (#48)
        dropViewWork(side)
        guard var state = sides[side] else {
            return false
        }
        let previous = state.location
        let location: String
        switch destination {
        case let .path(path):
            guard path != previous else {
                cancelPendingOpen(side)
                load(side)
                return true
            }
            state.backStack.append(previous)
            state.forwardStack.removeAll()
            location = path
        case .back:
            guard let target = state.backStack.popLast() else {
                return false
            }
            state.forwardStack.append(previous)
            location = target
        case .forward:
            guard let target = state.forwardStack.popLast() else {
                return false
            }
            state.backStack.append(previous)
            location = target
        }
        state.location = location
        remember(location, comingFrom: previous, in: &state)
        // Coming up out of a folder selects it once the parent's listing is there, so the user sees
        // where they came from. Until then the old rows are shown, with nothing selected.
        state.selection = []
        state.renameRequest = nil
        state.quickFilter = nil // it was for the folder we leave (#39)
        state.highlighted = []
        state.selectsFirstMatch = false
        state.fallsBackToHome = false
        state.pendingSelection = Paths.parent(of: previous) == location
            ? PendingSelection(folder: location, name: Paths.lastComponent(of: previous)) : nil
        state.pendingAction = nil
        sides[side] = state
        cancelPendingOpen(side)
        cancelHighlightSearch(side)
        load(side)
        revealInTree(side, preferredRoot: treeRoot)
        return true
    }

    /// The arrival in `location`, counted in the side's recent folders (#74), which also count the
    /// folder the side started in once it leaves it.
    private func remember(_ location: String, comingFrom previous: String, in state: inout SideState) {
        if state.recentFolders.visits[previous] == nil {
            state.recentFolders.visit(previous, at: clock())
        }
        state.recentFolders.visit(location, at: clock())
    }

    /// A navigation the user asked for wins over a symbolic link still being checked.
    private func cancelPendingOpen(_ side: Side) {
        pendingOpen[side]?.cancel()
        pendingOpen[side] = nil
    }

    /// Opens a folder entry in this side. Returns true if the state changed now; a symbolic link
    /// is first checked in the background and opened only if it leads to a folder.
    func open(_ side: Side, _ name: String) -> Bool {
        guard let state = sides[side],
              let listed = state.listed(name)
        else {
            return false
        }
        let path = Paths.appending(name, to: state.entriesLocation)
        switch listed.entry.kind {
        case .directory where !listed.contentType.conforms(to: .package):
            return go(side, .path(path))
        case .symlink:
            let directoryCheck = directoryCheck
            pendingOpen[side]?.cancel()
            pendingOpen[side] = Task { [weak self] in
                let isFolder = await directoryCheck(path)
                guard !Task.isCancelled, let self else {
                    return
                }
                pendingOpen[side] = nil
                guard isFolder else {
                    system.open(path)
                    return
                }
                go(side, .path(path))
                notifyChange()
            }
            return false
        default:
            if listed.entry.kind == .file, paneMode(of: side.opposite) == .editor,
               Self.isEditableTextFile(listed)
            {
                system.editInBlitter([path], side.opposite)
            } else {
                system.open(path) // a file or a package: its default app opens it
            }
            return false
        }
    }

    private static let editableTextExtensions: Set = [
        "c", "cc", "cpp", "cxx", "h", "hh", "hpp", "hxx", "inl", "idl", "m", "mm", "swift", "rs", "py", "pyw",
        "js", "jsx", "ts", "tsx", "cs", "java", "kt", "go", "rb", "php", "lua", "sh", "bash", "zsh", "ps1", "psm1",
        "bat", "cmd", "json", "jsonc", "yaml", "yml", "toml", "xml", "xaml", "html", "htm", "css", "scss", "md",
        "markdown", "txt", "log", "ini", "cfg", "conf", "properties", "env", "sql", "cmake", "diff", "patch",
        "csv", "tsv", "plist", "vcxproj", "props", "targets", "sln", "gitignore", "gitattributes", "editorconfig",
    ]

    private static let editableTextNames: Set = [
        "justfile", "makefile", "dockerfile", "cmakelists.txt", "readme", "license", "version", "gemfile", "podfile",
    ]

    private static func isEditableTextFile(_ listed: ListedEntry) -> Bool {
        guard !listed.contentType.conforms(to: .package) else {
            return false
        }
        if listed.contentType.conforms(to: .text) || listed.contentType.conforms(to: .sourceCode)
            || listed.contentType.conforms(to: .json) || listed.contentType.conforms(to: .xml)
            || listed.contentType.conforms(to: .yaml) || listed.contentType.conforms(to: .propertyList)
        {
            return true
        }
        let name = listed.entry.name.lowercased()
        if editableTextNames.contains(name) {
            return true
        }
        let ext = (name as NSString).pathExtension
        return !ext.isEmpty && editableTextExtensions.contains(ext)
    }
}
