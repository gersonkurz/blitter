import BlitterCore
import Foundation

/// What Git Sync asks of git and the disk; the real one reads them, tests use their own (#43, #156).
public struct GitSyncAccess: Sendable {
    /// The working copy's status (branch, upstream, ahead and behind), or nil.
    public var status: @Sendable (_ root: String, _ cancelled: CancellationFlag) -> GitRepoStatus?
    /// When it was last fetched, if ever (the time of its `FETCH_HEAD`).
    public var lastFetch: @Sendable (_ root: String, _ cancelled: CancellationFlag) -> Date?
    /// Whether a rebase is under way (#45).
    public var rebasing: @Sendable (_ root: String, _ cancelled: CancellationFlag) -> Bool
    /// Whether a merge is under way (#156).
    public var merging: @Sendable (_ root: String, _ cancelled: CancellationFlag) -> Bool
    /// Local branches for the branch switcher.
    public var branches: @Sendable (_ root: String, _ cancelled: CancellationFlag) -> [String]
    /// Remote-tracking branches (#156).
    public var remoteBranches: @Sendable (_ root: String, _ cancelled: CancellationFlag) -> [String]
    /// Remote URL for the current upstream or `origin` (#156).
    public var remoteURL: @Sendable (_ root: String, _ upstream: String?, _ cancelled: CancellationFlag) -> String?
    /// Unpushed/outgoing commits for the current branch.
    public var outgoing: @Sendable (_ root: String, _ upstream: String?, _ cancelled: CancellationFlag) -> [GitCommit]
    /// Incoming commits from upstream not yet in HEAD (#156).
    public var incoming: @Sendable (_ root: String, _ upstream: String?, _ cancelled: CancellationFlag) -> [GitCommit]
    /// The git to run: a real one, never `/usr/bin/git` (it only offers to install the tools).
    public var git: String?

    public static let real = GitSyncAccess(
        status: { Git.status(of: $0, cancelled: $1) },
        lastFetch: { Git.lastFetch(of: $0, cancelled: $1) },
        rebasing: { Git.isRebasing($0, cancelled: $1) },
        merging: { Git.isMerging($0, cancelled: $1) },
        branches: { Git.localBranches(in: $0, cancelled: $1) },
        remoteBranches: { Git.remoteBranches(in: $0, cancelled: $1) },
        remoteURL: { Git.remoteURL(of: $0, upstream: $1, cancelled: $2) },
        outgoing: { Git.outgoingCommits(in: $0, upstream: $1, cancelled: $2) },
        incoming: { Git.incomingCommits(in: $0, upstream: $1, cancelled: $2) },
        git: Git.executable
    )

    public init(status: @escaping @Sendable (String, CancellationFlag) -> GitRepoStatus?,
                lastFetch: @escaping @Sendable (String, CancellationFlag) -> Date?,
                rebasing: @escaping @Sendable (String, CancellationFlag) -> Bool = { _, _ in false },
                merging: @escaping @Sendable (String, CancellationFlag) -> Bool = { _, _ in false },
                branches: @escaping @Sendable (String, CancellationFlag) -> [String] = { _, _ in [] },
                remoteBranches: @escaping @Sendable (String, CancellationFlag) -> [String] = { _, _ in [] },
                remoteURL: @escaping @Sendable (String, String?, CancellationFlag) -> String? = { _, _, _ in nil },
                outgoing: @escaping @Sendable (String, String?, CancellationFlag) -> [GitCommit] = { _, _, _ in [] },
                incoming: @escaping @Sendable (String, String?, CancellationFlag) -> [GitCommit] = { _, _, _ in [] },
                git: String?)
    {
        self.status = status
        self.lastFetch = lastFetch
        self.rebasing = rebasing
        self.merging = merging
        self.branches = branches
        self.remoteBranches = remoteBranches
        self.remoteURL = remoteURL
        self.outgoing = outgoing
        self.incoming = incoming
        self.git = git
    }
}

struct GitSyncSnapshot: Sendable {
    let status: GitRepoStatus?
    let lastFetch: Date?
    let rebasing: Bool
    let merging: Bool
    let branches: [String]
    let remoteBranches: [String]
    let remoteURL: String?
    let outgoing: [GitCommit]
    let incoming: [GitCommit]
}
