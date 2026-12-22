import BlitterCore
import BlitterModel
import Foundation

/// What Git Stash asks of git; the real one runs it, tests can supply their own (#157).
public struct GitStashAccess: Sendable {
    public var list: @Sendable (_ root: String, _ cancelled: CancellationFlag) -> [GitStashEntry]?
    public var diff: @Sendable (_ root: String, _ ref: String, _ cancelled: CancellationFlag) -> String?
    public var save: @Sendable (_ root: String, _ message: String, _ includeUntracked: Bool) -> (
        ok: Bool,
        output: String
    )
    public var apply: @Sendable (_ root: String, _ ref: String) -> (ok: Bool, output: String)
    public var pop: @Sendable (_ root: String, _ ref: String) -> (ok: Bool, output: String)
    public var drop: @Sendable (_ root: String, _ ref: String) -> (ok: Bool, output: String)

    public static let real = GitStashAccess(
        list: { Git.stashList(in: $0, cancelled: $1) },
        diff: { Git.stashDiff(of: $1, in: $0, cancelled: $2) },
        save: { Git.stashSave(message: $1, includeUntracked: $2, in: $0) },
        apply: { Git.stashApply($1, in: $0) },
        pop: { Git.stashPop($1, in: $0) },
        drop: { Git.stashDrop($1, in: $0) }
    )

    public init(list: @escaping @Sendable (String, CancellationFlag) -> [GitStashEntry]?,
                diff: @escaping @Sendable (String, String, CancellationFlag) -> String?,
                save: @escaping @Sendable (String, String, Bool) -> (Bool, String),
                apply: @escaping @Sendable (String, String) -> (Bool, String),
                pop: @escaping @Sendable (String, String) -> (Bool, String),
                drop: @escaping @Sendable (String, String) -> (Bool, String))
    {
        self.list = list
        self.diff = diff
        self.save = save
        self.apply = apply
        self.pop = pop
        self.drop = drop
    }
}

/// View model for the Git Stash window (#157).
@MainActor
public final class GitStasher {
    public enum Command: Equatable, Sendable {
        case refresh
        case select(String?)
        case save(message: String, includeUntracked: Bool)
        case apply(String)
        case pop(String)
        case drop(String)
    }

    public let root: String?
    public private(set) var entries: [GitStashEntry] = []
    public private(set) var selectedRef: String?
    public private(set) var diffText: String?
    public private(set) var statusMessage: String?
    public private(set) var problem: String?
    public var onChange: (() -> Void)?

    private let workspace: Workspace
    private let access: GitStashAccess
    private let work = BackgroundWork()

    public init(workspace: Workspace, path: String, access: GitStashAccess = .real) {
        self.workspace = workspace
        self.access = access
        root = workspace.workingCopyRoot(containing: path)
        if root == nil {
            problem = "“\(path)” is not in a git working copy."
        }
        refresh()
    }

    public var isBusy: Bool {
        !work.isEmpty
    }

    public func perform(_ command: Command) {
        switch command {
        case .refresh: refresh()
        case let .select(ref): select(ref)
        case let .save(message, untracked):
            runMutation(label: "Stash saved.", failurePrefix: "Stash save failed") { access, root in
                access.save(root, message, untracked)
            }
        case let .apply(ref):
            runMutation(label: "Applied \(ref).", failurePrefix: "Apply failed") { access, root in
                access.apply(root, ref)
            }
        case let .pop(ref):
            runMutation(label: "Popped \(ref).", failurePrefix: "Pop failed") { access, root in
                access.pop(root, ref)
            }
        case let .drop(ref):
            runMutation(label: "Dropped \(ref).", failurePrefix: "Drop failed") { access, root in
                access.drop(root, ref)
            }
        }
    }

    private func refresh() {
        guard let root else { return }
        let access = access
        work.run("list") { cancelled in
            access.list(root, cancelled)
        } then: { [weak self] list in
            guard let self else { return }
            if let list {
                entries = list
                if let current = selectedRef, !list.contains(where: { $0.ref == current }) {
                    selectedRef = nil
                    diffText = nil
                }
            } else {
                problem = "Could not read git stash list."
            }
            onChange?()
        }
    }

    private func select(_ ref: String?) {
        selectedRef = ref
        guard let root, let ref else {
            work.cancel("diff")
            diffText = nil
            onChange?()
            return
        }
        let access = access
        work.run("diff") { cancelled in
            access.diff(root, ref, cancelled)
        } then: { [weak self] diff in
            guard let self, selectedRef == ref else { return }
            diffText = diff
            onChange?()
        }
    }

    private func runMutation(
        label: String,
        failurePrefix: String,
        operation: @escaping @Sendable (GitStashAccess, String) -> (ok: Bool, output: String)
    ) {
        guard let root else { return }
        problem = nil
        statusMessage = "Running git stash…"
        onChange?()
        let access = access
        work.run("mutate") { _ in
            operation(access, root)
        } then: { [weak self] result in
            guard let self else { return }
            if result.ok {
                problem = nil
                statusMessage = result.output.isEmpty ? label : result.output
                workspace.perform(.refresh(.left))
                workspace.perform(.refresh(.right))
            } else {
                statusMessage = nil
                problem = result.output.isEmpty ? "\(failurePrefix)." : "\(failurePrefix): \(result.output)"
            }
            refresh()
            onChange?()
        }
    }
}
