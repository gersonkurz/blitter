import BlitterCore
import BlitterModel
import Foundation

/// The Git Log (#42): the history of a working copy, or of a file or folder in it, a filter
/// over it, and the selected commit's message and the files it changed (#89); a file, or the
/// whole commit, is shown in the diff tool on request.
/// Everything git does runs in the background; a newer request cancels the older one. The
/// window renders this and changes it only through `perform`.
@MainActor
public final class GitLog {
    public enum Status: Equatable, Sendable {
        case loading
        /// `truncated`: the history is longer than what was read.
        case loaded(truncated: Bool)
        case failed(String)
    }

    public enum SortColumn: String, Equatable, Sendable {
        case subject
        case author
        case date
        case hash
    }

    public enum Command: Equatable, Sendable {
        /// Show only commits matching the smart filter syntax.
        case filter(String)
        /// Sort the displayed commits by a column.
        case sort(SortColumn, ascending: Bool)
        /// Select a commit by hash (nil: none) and read the files it changed.
        case select(String?)
        /// Select a changed file within the selected commit to load its inline unified diff (#155).
        case selectChange(GitChange?)
        /// Show a changed file of the selected commit, before and after, in the diff tool.
        case compare(GitChange)
        /// Show the selected commit as a whole in the diff tool (#89): its changed files before
        /// and after, as two folders.
        case compareCommit
        /// Cherry-pick one or more commits into the current branch.
        case cherryPick([String])
        /// Toggle `--all` branches view in Git Log (#158).
        case setAllBranches(Bool)
        /// View history of a specific branch/tag ref (nil = current HEAD) (#158).
        case setRef(String?)
        /// Create a branch at a commit (#158).
        case createBranch(name: String, commit: String, switchTo: Bool)
        /// Create a tag at a commit (#158).
        case createTag(name: String, commit: String, message: String?)
        /// Revert a commit (`git revert --no-edit`) (#158).
        case revertCommit(String)
        /// Reset the current branch to a commit (#158).
        case resetBranch(commit: String, mode: GitResetMode)
        /// Compare two commits inline via unified diff (#158).
        case compareTwoCommits(older: String, newer: String)
    }

    /// How many commits are read, newest first.
    public static let limit = 20000

    public let path: String
    /// The working copy's top folder; nil if `path` is in none the workspace knows.
    public let root: String?
    public private(set) var status = Status.loading
    public private(set) var commits: [GitCommit] = []
    /// `commits` after the filter.
    public private(set) var shown: [GitCommit] = []
    public private(set) var filter = ""
    public private(set) var sortColumn: SortColumn?
    public private(set) var sortAscending = false
    public private(set) var allBranches = false
    public private(set) var selectedRef: String?
    public private(set) var availableRefs: [String] = []
    public private(set) var selected: GitCommit?
    /// Feedback from the last commit action, cleared on the next action.
    public var notice: String?
    /// The files `selected` changed; nil while they are read.
    public private(set) var changes: [GitChange]? = []
    /// The selected changed file and its inline unified diff (#155).
    public private(set) var selectedChange: GitChange?
    public var diffText: String?
    /// `selected`'s whole message (#89); nil while it is read, or if it could not be.
    public private(set) var message: String?
    /// Whether the whole commit is being written out for the diff tool (#89).
    public private(set) var isPreparingComparison = false
    /// Whether `changes` is empty because they could not be read, not because there are none
    /// (#89 review): a comparison then reads them itself, never shows an empty commit.
    private var changesFailed = false
    /// Why the last comparison could not be shown, until the next one.
    public var problem: String?
    public var onChange: (() -> Void)?

    let workspace: Workspace
    let access: GitHistoryAccess
    private let work = BackgroundWork()

    public init(workspace: Workspace, path: String, access: GitHistoryAccess = .real) {
        self.workspace = workspace
        self.path = path
        self.access = access
        root = workspace.workingCopyRoot(containing: path)
        load()
    }

    /// The part of `path` below the working copy's top folder; nil for the whole working copy.
    public var relativePath: String? {
        guard let root, path != root else {
            return nil
        }
        return String(path.dropFirst(root == "/" ? 1 : root.count + 1))
    }

    /// Whether anything is still running (tests wait for it).
    public var isBusy: Bool {
        !work.isEmpty
    }

    public func perform(_ command: Command) {
        switch command {
        case let .filter(text): setFilter(text)
        case let .sort(column, ascending): setSort(column, ascending: ascending)
        case let .select(hash): select(hash)
        case let .selectChange(change): selectChange(change)
        case let .compare(change): compare(change)
        case .compareCommit: compareCommit()
        case let .cherryPick(hashes): runCherryPick(hashes)
        case let .setAllBranches(all): setAllBranches(all)
        case let .setRef(ref): setRef(ref)
        case let .createBranch(name, hash, switchTo):
            runCreateBranch(name: name, at: hash, switchTo: switchTo)
        case let .createTag(name, hash, message):
            runCreateTag(name: name, at: hash, message: message)
        case let .revertCommit(hash): runRevertCommit(hash)
        case let .resetBranch(hash, mode): runResetBranch(to: hash, mode: mode)
        case let .compareTwoCommits(older, newer): runCompareTwoCommits(older: older, newer: newer)
        }
    }

    // MARK: Reading

    func load() {
        guard let root else {
            status = .failed("“\(path)” is not in a git working copy.")
            return
        }
        let (access, relative, ref, all) = (access, relativePath, selectedRef, allBranches)
        run("log") { cancelled -> (commits: [GitCommit]?, refs: [String]) in
            let loaded: [GitCommit]? = if let scoped = access.logScoped {
                scoped(root, relative, ref, all, cancelled)
            } else {
                access.log(root, relative, cancelled)
            }
            let refs = cancelled.isSet ? [] : access.refs(root, cancelled)
            return (loaded, refs)
        } then: { [weak self] result in
            guard let self else {
                return
            }
            availableRefs = result.refs
            guard let commits = result.commits else {
                status = .failed("The history could not be read.")
                return
            }
            self.commits = commits
            status = .loaded(truncated: commits.count >= Self.limit)
            setFilter(filter, force: true)
        }
    }

    private func setAllBranches(_ all: Bool) {
        guard all != allBranches else { return }
        allBranches = all
        if all { selectedRef = nil }
        load()
    }

    private func setRef(_ ref: String?) {
        guard ref != selectedRef else { return }
        selectedRef = ref
        if ref != nil { allBranches = false }
        load()
    }

    private func setFilter(_ text: String, force: Bool = false) {
        guard force || text != filter else {
            return
        }
        filter = text
        let commits = commits
        let (column, ascending) = (sortColumn, sortAscending)
        run("filter") { _ in
            Self.sorted(Self.matching(commits, text), by: column, ascending: ascending)
        } then: { [weak self] shown in
            self?.shown = shown
        }
    }

    private func setSort(_ column: SortColumn, ascending: Bool) {
        sortColumn = column
        sortAscending = ascending
        setFilter(filter, force: true)
    }

    private func selectChange(_ change: GitChange?) {
        selectedChange = change
        guard let root, let commit = selected, let change else {
            work.cancel("diff")
            diffText = nil
            onChange?()
            return
        }
        let access = access
        run("diff") { cancelled in
            access.diff(root, commit, change, cancelled)
        } then: { [weak self] text in
            if self?.selected?.hash == commit.hash, self?.selectedChange == change {
                self?.diffText = text
            }
        }
    }

    private func select(_ hash: String?) {
        guard hash != selected?.hash else {
            return
        }
        selected = hash.flatMap { hash in commits.first { $0.hash == hash } }
        selectedChange = nil
        diffText = nil
        work.cancel("diff")
        message = nil
        changesFailed = false
        // A comparison being prepared is for the commit that was selected: it ends (#89 review).
        work.cancel("compare-commit")
        isPreparingComparison = false
        guard let root, let commit = selected else {
            work.cancel("changes")
            work.cancel("message")
            changes = []
            onChange?()
            return
        }
        changes = nil
        onChange?()
        let access = access
        run("changes") { cancelled in
            access.changes(root, commit, cancelled)
        } then: { [weak self] changes in
            self?.changes = changes ?? []
            self?.changesFailed = changes == nil
        }
        run("message") { cancelled in
            access.message(root, commit.hash, cancelled)
        } then: { [weak self] message in
            self?.message = message
        }
    }

    /// Runs `body` in the background under `key`, then `apply` and tells the window.
    func run<Result: Sendable>(_ key: String, _ body: @escaping @Sendable (CancellationFlag) -> Result,
                               then apply: @escaping @MainActor (Result) -> Void)
    {
        work.run(key, body) { [weak self] result in
            apply(result)
            self?.onChange?()
        }
    }
}

// MARK: Comparing

extension GitLog {
    /// The file before and after the selected commit, written to temporary files, then shown in
    /// the diff tool. A side the commit says is not there (an added file before, a deleted one
    /// after) is an empty file; a side that should be there but cannot be read is a problem,
    /// never shown as empty (#42 review).
    func compare(_ change: GitChange) {
        guard let root, let commit = selected else {
            return
        }
        problem = nil
        let (access, workspace) = (access, workspace)
        run("compare-" + change.path) { cancelled in
            Self.writeVersions(of: change, in: commit, root: root, access: access, cancelled: cancelled)
        } then: { [weak self] result in
            switch result {
            case let .success(files): workspace.perform(.compare(left: files.before, right: files.after))
            case let .failure(failure): self?.problem = failure.message
            case nil: break // cancelled
            }
        }
    }

    /// Off the main actor: both versions as files, in a folder of the comparison's own
    /// (`CompareCopies`), named by the short revision. Nil when cancelled (nothing more is read or
    /// written then).
    private nonisolated static func writeVersions(
        of change: GitChange, in commit: GitCommit, root: String, access: GitHistoryAccess, cancelled: CancellationFlag
    ) -> Result<(before: String, after: String), GitFailure>? {
        let name = (change.path as NSString).lastPathComponent
        let folder = CompareCopies.newFolder()
        let beforeIsAbsent = change.status == "A" || commit.parent == nil
        let afterIsAbsent = change.status == "D"
        func read(_ path: String, at revision: String?, absent: Bool) -> Result<Data, GitFailure>? {
            guard !absent, let revision else {
                return .success(Data())
            }
            let data = access.contents(root, path, revision, cancelled)
            if cancelled.isSet {
                return nil
            }
            return data.map { .success($0) }
                ?? .failure(GitFailure(message: "“\(path)” could not be read at \(revision.prefix(10))."))
        }
        func write(_ data: Data, revision: String) -> Result<String, GitFailure> {
            CompareCopies.write(data, name: name, label: String(revision.prefix(10)), in: folder)
        }
        guard let before = read(change.oldPath ?? change.path, at: commit.parent, absent: beforeIsAbsent),
              let after = read(change.path, at: commit.hash, absent: afterIsAbsent), !cancelled.isSet
        else {
            return nil
        }
        return before.flatMap { before in
            after.flatMap { after in
                write(before, revision: commit.parent ?? "none").flatMap { left in
                    write(after, revision: commit.hash).map { right in (left, right) }
                }
            }
        }
    }

    /// The selected commit's changed files, before and after, in two folders named by the short
    /// revisions, then the two folders in the diff tool (#89), as `git difftool --dir-diff` shows
    /// a commit. An added file is only in the "after" folder, a deleted one only in "before". The
    /// files are read a few at a time; selecting another commit cancels it. While it is prepared,
    /// asking again does nothing (#89 review).
    func compareCommit() {
        guard let root, let commit = selected, !isPreparingComparison else {
            return
        }
        problem = nil
        isPreparingComparison = true
        onChange?() // the window shows it at once: the button off, the status line says why
        let (access, workspace) = (access, workspace)
        let known = changesFailed ? nil : changes
        run("compare-commit") { cancelled -> Result<(before: String, after: String), GitFailure>? in
            let changes = known ?? access.changes(root, commit, cancelled)
            guard let changes, !cancelled.isSet else {
                return cancelled.isSet ? nil : .failure(GitFailure(message: "The commit's files could not be read."))
            }
            return CommitCopies.write(changes, of: commit, root: root, access: access, cancelled: cancelled)
        } then: { [weak self] result in
            self?.isPreparingComparison = false
            switch result {
            case let .success(folders): workspace.perform(.compare(left: folders.before, right: folders.after))
            case let .failure(failure): self?.problem = failure.message
            case nil: break // cancelled
            }
        }
    }
}

extension GitLog {
    /// Off the main actor: a long history takes a moment to search.
    nonisolated static func matching(_ commits: [GitCommit], _ text: String) -> [GitCommit] {
        guard !text.trimmingCharacters(in: .whitespaces).isEmpty else {
            return commits
        }
        return commits.filter { GitLogFilter.matches($0, query: text) }
    }

    nonisolated static func sorted(_ commits: [GitCommit], by column: SortColumn?,
                                   ascending: Bool) -> [GitCommit]
    {
        guard let column else {
            return commits
        }
        return commits.sorted { lhs, rhs in
            let ordered: Bool = switch column {
            case .subject: lhs.subject.localizedCaseInsensitiveCompare(rhs.subject) == .orderedAscending
            case .author: lhs.author.localizedCaseInsensitiveCompare(rhs.author) == .orderedAscending
            case .date: lhs.date < rhs.date
            case .hash: lhs.hash < rhs.hash
            }
            return ascending ? ordered : !ordered
        }
    }
}
