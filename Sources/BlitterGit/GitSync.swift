import BlitterCore
import BlitterModel
import Foundation

/// Git Sync (#43, #156): branch & remote status, outgoing/incoming commits, Fetch, Pull (rebase),
/// Pull (merge), Fetch & Rebase, Push (never `--force`), and Branch/Merge management.
@MainActor
public final class GitSync {
    public enum Operation: String, CaseIterable, Sendable {
        case fetch
        case pull
        case pullMerge
        case fetchAndRebase
        case push
        case abortRebase
        case abortMerge

        /// The ones that bring the branch and its upstream together, in the window's order.
        public static let syncing: [Operation] = [.fetch, .pull, .pullMerge, .fetchAndRebase, .push]

        public var title: String {
            switch self {
            case .fetch: "Fetch"
            case .pull: "Pull (rebase)"
            case .pullMerge: "Pull (merge)"
            case .fetchAndRebase: "Fetch & Rebase"
            case .push: "Push"
            case .abortRebase: "Abort Rebase"
            case .abortMerge: "Abort Merge"
            }
        }

        /// git's arguments, one list per step: a step runs only if the one before succeeded.
        var steps: [[String]] {
            switch self {
            case .fetch: [["fetch", "--prune"]]
            case .pull: [["pull", "--rebase"]]
            case .pullMerge: [["pull"]]
            case .fetchAndRebase: [["fetch", "--prune"], ["rebase", "@{upstream}"]]
            case .push: [["push"]]
            case .abortRebase: [["rebase", "--abort"]]
            case .abortMerge: [["merge", "--abort"]]
            }
        }
    }

    public enum Command: Equatable, Sendable {
        case run(Operation)
        /// Switch to a local branch (`git switch`) or track a remote branch (`git switch --track`).
        case switchBranch(String)
        /// Create a new branch, optionally from a start point, and switch to it if requested (#156).
        case createBranch(name: String, startPoint: String?, switchTo: Bool)
        /// Delete a local branch (`-d`, or `-D` when forced after confirmation) (#156).
        case deleteBranch(name: String, force: Bool)
        /// Rename a local branch (`git branch -m`) (#156).
        case renameBranch(oldName: String, newName: String)
        /// Merge another branch into the current branch (`git merge`) (#156).
        case mergeBranch(String)
        /// Open the working copy with the terminal tool, to finish a rebase or merge there (#45).
        case openTerminal
        /// Cancel the running operation's job.
        case cancel
        /// Read the status again.
        case refresh
    }

    /// How the last operation ended.
    public enum Outcome: Equatable, Sendable {
        case succeeded(Operation)
        case failed(Operation, String)
        case cancelled(Operation)
    }

    public let root: String?
    public private(set) var status: GitRepoStatus?
    public private(set) var lastFetch: Date?
    public private(set) var localBranches: [String] = []
    public private(set) var remoteBranches: [String] = []
    public private(set) var remoteURL: String?
    public private(set) var outgoingCommits: [GitCommit] = []
    public private(set) var incomingCommits: [GitCommit] = []
    /// A rebase is under way, most likely stopped on a conflict (#45).
    public private(set) var isRebasing = false
    /// A merge is under way, stopped on a conflict (#156).
    public private(set) var isMerging = false
    /// Whether a branch or merge operation is currently running.
    public private(set) var isSwitchingBranch = false
    /// Human-readable status of a running branch/merge command.
    public private(set) var activeBranchAction: String?
    /// Why the status could not be read, or an operation not started.
    public private(set) var problem: String?
    /// The operation running now.
    public private(set) var running: Operation?
    public private(set) var outcome: Outcome?
    public var onChange: (() -> Void)?

    private let workspace: Workspace
    let access: GitSyncAccess
    let commands: CommandSequence
    private var statusWork: Task<Void, Never>?

    public init(workspace: Workspace, path: String, access: GitSyncAccess = .real) {
        self.workspace = workspace
        self.access = access
        root = workspace.workingCopyRoot(containing: path)
        commands = CommandSequence(workspace: workspace, folder: root ?? "/")
        if root == nil {
            problem = "“\(path)” is not in a git working copy."
        }
        commands.onChange = { [weak self] in self?.onChange?() }
        refresh()
    }

    /// The running or last operation's output.
    public var output: String {
        commands.output
    }

    /// Whether anything is still running (tests wait for it).
    public var isBusy: Bool {
        statusWork != nil || running != nil || isSwitchingBranch
    }

    /// Whether a conflict state (rebase or merge) blocks normal operations.
    public var hasConflictState: Bool {
        isRebasing || isMerging
    }

    /// Whether `.run(operation)` would start now.
    public func canRun(_ operation: Operation) -> Bool {
        guard root != nil, running == nil, !isSwitchingBranch, statusWork == nil else {
            return false
        }
        return switch operation {
        case .abortRebase: isRebasing
        case .abortMerge: isMerging
        case .fetch: !hasConflictState
        case .pull, .pullMerge, .fetchAndRebase, .push: !hasConflictState && status?.upstream != nil
        }
    }

    public func perform(_ command: Command) {
        switch command {
        case let .run(operation): run(operation)
        case let .switchBranch(branch): switchBranch(to: branch)
        case let .createBranch(name, start, switchTo):
            createBranch(name: name, startPoint: start, switchTo: switchTo)
        case let .deleteBranch(name, force): deleteBranch(name: name, force: force)
        case let .renameBranch(oldName, newName): renameBranch(from: oldName, to: newName)
        case let .mergeBranch(branch): mergeBranch(branch)
        case .openTerminal:
            if let root, let open = workspace.terminalCommand(for: root) {
                workspace.perform(open)
            }
        case .cancel: commands.cancel()
        case .refresh: refresh()
        }
    }

    // MARK: Status

    func refresh() {
        guard let root else { return }
        statusWork?.cancel()
        let access = access
        statusWork = Task { [weak self] in
            let cancelled = CancellationFlag()
            let worker = Task.detached(priority: .userInitiated) {
                let status = access.status(root, cancelled)
                let lastFetch = cancelled.isSet ? nil : access.lastFetch(root, cancelled)
                let rebasing = !cancelled.isSet && access.rebasing(root, cancelled)
                let merging = !cancelled.isSet && access.merging(root, cancelled)
                let branches = cancelled.isSet ? [] : access.branches(root, cancelled)
                let remotes = cancelled.isSet ? [] : access.remoteBranches(root, cancelled)
                let url = cancelled.isSet ? nil : access.remoteURL(root, status?.upstream, cancelled)
                let outgoing = cancelled.isSet ? [] : access.outgoing(root, status?.upstream, cancelled)
                let incoming = cancelled.isSet ? [] : access.incoming(root, status?.upstream, cancelled)
                return GitSyncSnapshot(status: status, lastFetch: lastFetch, rebasing: rebasing,
                                       merging: merging, branches: branches, remoteBranches: remotes,
                                       remoteURL: url, outgoing: outgoing, incoming: incoming)
            }
            let snap = await withTaskCancellationHandler {
                await worker.value
            } onCancel: {
                cancelled.set()
            }
            guard !Task.isCancelled, let self else { return }
            apply(snap)
        }
    }

    private func apply(_ snap: GitSyncSnapshot) {
        statusWork = nil
        status = snap.status
        lastFetch = snap.lastFetch
        isRebasing = snap.rebasing
        isMerging = snap.merging
        localBranches = snap.branches
        remoteBranches = snap.remoteBranches
        remoteURL = snap.remoteURL
        outgoingCommits = snap.outgoing
        incomingCommits = snap.incoming
        if snap.status == nil, running == nil {
            problem = "The working copy's state could not be read."
        }
        onChange?()
    }

    // MARK: Operations

    private func run(_ operation: Operation) {
        guard canRun(operation) else { return }
        guard let git = access.git else {
            problem = "No git was found (install the Xcode command line tools, or git from Homebrew)."
            onChange?()
            return
        }
        let started = commands.start(operation.steps.map { [git] + $0 }) { [weak self] ending in
            let outcome: Outcome = switch ending {
            case .succeeded: .succeeded(operation)
            case let .failed(_, message): .failed(operation, message)
            case .cancelled: .cancelled(operation)
            }
            self?.finish(outcome)
        }
        guard started else { return }
        problem = nil
        outcome = nil
        running = operation
        onChange?()
    }

    func runBranchCommand(label: String, args: [String]) {
        guard root != nil, running == nil, !isSwitchingBranch, statusWork == nil, !hasConflictState else {
            return
        }
        guard let git = access.git else {
            problem = "No git was found (install the Xcode command line tools, or git from Homebrew)."
            onChange?()
            return
        }
        let started = commands.start([[git] + args]) { [weak self] ending in
            guard let self else { return }
            isSwitchingBranch = false
            activeBranchAction = nil
            switch ending {
            case .succeeded: problem = nil
            case let .failed(_, message): problem = "\(label) failed: \(message)"
            case .cancelled: problem = "\(label) cancelled."
            }
            refresh()
            onChange?()
        }
        guard started else { return }
        problem = nil
        outcome = nil
        isSwitchingBranch = true
        activeBranchAction = label
        onChange?()
    }

    private func finish(_ outcome: Outcome) {
        running = nil
        self.outcome = outcome
        refresh()
        onChange?()
    }
}

// MARK: Branch & Merge Commands (#156)

extension GitSync {
    func switchBranch(to branch: String) {
        let trimmed = branch.trimmingCharacters(in: .whitespacesAndNewlines)
        guard !trimmed.isEmpty else { return }
        if !localBranches.contains(trimmed), remoteBranches.contains(trimmed) {
            runBranchCommand(label: "Track \(trimmed)", args: ["switch", "--track", trimmed])
        } else {
            runBranchCommand(label: "Switch to \(trimmed)", args: ["switch", trimmed])
        }
    }

    func createBranch(name: String, startPoint: String?, switchTo: Bool) {
        let trimmed = name.trimmingCharacters(in: .whitespacesAndNewlines)
        guard !trimmed.isEmpty else { return }
        var args = switchTo ? ["switch", "-c", trimmed] : ["branch", trimmed]
        if let start = startPoint?.trimmingCharacters(in: .whitespacesAndNewlines), !start.isEmpty {
            args.append(start)
        }
        runBranchCommand(label: "Create branch \(trimmed)", args: args)
    }

    func deleteBranch(name: String, force: Bool) {
        let trimmed = name.trimmingCharacters(in: .whitespacesAndNewlines)
        guard !trimmed.isEmpty, trimmed != status?.branch else { return }
        runBranchCommand(label: "Delete branch \(trimmed)", args: ["branch", force ? "-D" : "-d", trimmed])
    }

    func renameBranch(from oldName: String, to newName: String) {
        let oldTrim = oldName.trimmingCharacters(in: .whitespacesAndNewlines)
        let newTrim = newName.trimmingCharacters(in: .whitespacesAndNewlines)
        guard !oldTrim.isEmpty, !newTrim.isEmpty, oldTrim != newTrim else { return }
        runBranchCommand(label: "Rename \(oldTrim) → \(newTrim)", args: ["branch", "-m", oldTrim, newTrim])
    }

    func mergeBranch(_ branch: String) {
        let trimmed = branch.trimmingCharacters(in: .whitespacesAndNewlines)
        guard !trimmed.isEmpty, trimmed != status?.branch else { return }
        runBranchCommand(label: "Merge \(trimmed)", args: ["merge", trimmed])
    }
}
