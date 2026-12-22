import Foundation

/// Branch listing, remote URL, incoming commits, and merge-state inspection for Git Sync (#156).
/// Everything here runs git: call off the main thread.
public extension Git {
    /// Commits present on `upstream` not yet in `HEAD` (`HEAD..<upstream>`).
    static func incomingCommits(in root: String, upstream: String?, limit: Int = 100, git: String? = executable,
                                timeout: TimeInterval = 15, cancelled: CancellationFlag = CancellationFlag())
        -> [GitCommit]
    {
        guard let git, !cancelled.isSet, let upstream, !upstream.isEmpty else {
            return []
        }
        let arguments = ["log", "-z", "--format=%H%x1f%P%x1f%an%x1f%at%x1f%s", "-n", String(limit), "HEAD..\(upstream)"]
        return run(git, arguments, in: root, until: Date().addingTimeInterval(timeout), cancelled: cancelled)
            .map(parseLog) ?? []
    }

    /// Remote-tracking branches sorted by most recent committer date, excluding symbolic `*/HEAD`.
    static func remoteBranches(in root: String, git: String? = executable, timeout: TimeInterval = 10,
                               cancelled: CancellationFlag = CancellationFlag()) -> [String]
    {
        guard let git, !cancelled.isSet,
              let data = run(git, ["for-each-ref", "--sort=-committerdate", "--format=%(refname:short)",
                                   "refs/remotes/"],
                             in: root, until: Date().addingTimeInterval(timeout), cancelled: cancelled),
              let text = String(bytes: data, encoding: .utf8)
        else {
            return []
        }
        return text.split(separator: "\n")
            .map(String.init)
            .filter { !$0.isEmpty && !$0.hasSuffix("/HEAD") && $0.contains("/") }
    }

    /// The fetch URL of the upstream's remote (or `origin` if no upstream is set).
    static func remoteURL(of root: String, upstream: String?, git: String? = executable, timeout: TimeInterval = 10,
                          cancelled: CancellationFlag = CancellationFlag()) -> String?
    {
        guard let git, !cancelled.isSet else {
            return nil
        }
        let remote = if let upstream, let slash = upstream.firstIndex(of: "/") {
            String(upstream[..<slash])
        } else {
            "origin"
        }
        guard let data = run(git, ["remote", "get-url", remote], in: root,
                             until: Date().addingTimeInterval(timeout), cancelled: cancelled),
            let url = String(bytes: data, encoding: .utf8)?.trimmingCharacters(in: .whitespacesAndNewlines),
            !url.isEmpty
        else {
            return nil
        }
        return url
    }

    /// Whether a merge is currently in progress (stopped on conflicts, `MERGE_HEAD` exists).
    static func isMerging(_ root: String, git: String? = executable, timeout: TimeInterval = 10,
                          cancelled: CancellationFlag = CancellationFlag()) -> Bool
    {
        guard let git, !cancelled.isSet,
              let data = run(git, ["rev-parse", "--git-path", "MERGE_HEAD"], in: root,
                             until: Date().addingTimeInterval(timeout), cancelled: cancelled),
              let text = String(bytes: data, encoding: .utf8)?.trimmingCharacters(in: .whitespacesAndNewlines),
              !text.isEmpty
        else {
            return false
        }
        let path = text.hasPrefix("/") ? text : root + "/" + text
        return FileManager.default.fileExists(atPath: path)
    }
}
