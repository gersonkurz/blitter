import Foundation

/// Reset modes for `git reset` in Git Log (#158).
public enum GitResetMode: String, Equatable, Sendable {
    case soft
    case mixed
    case hard

    public var title: String {
        switch self {
        case .soft: "Soft (keep staged & working changes)"
        case .mixed: "Mixed (keep working changes unstaged)"
        case .hard: "Hard (discard all working changes)"
        }
    }
}

/// One annotated line from `git blame --porcelain` (#158).
public struct GitBlameLine: Equatable, Sendable {
    public let lineNumber: Int
    public let hash: String
    public let author: String
    public let date: Date
    public let summary: String
    public let content: String

    public init(lineNumber: Int, hash: String, author: String, date: Date, summary: String, content: String) {
        self.lineNumber = lineNumber
        self.hash = hash
        self.author = author
        self.date = date
        self.summary = summary
        self.content = content
    }
}

/// Git Log commit actions (branch/tag/revert/reset/compare-two-commits) and Git Blame (#158).
/// Call off the main thread.
public extension Git {
    /// Local branches, remote branches, and tags for Git Log's ref picker.
    static func branchesAndTags(in root: String, git: String? = executable, timeout: TimeInterval = 10,
                                cancelled: CancellationFlag = CancellationFlag()) -> [String]
    {
        guard let git, !cancelled.isSet,
              let data = run(git, ["for-each-ref", "--sort=-committerdate", "--format=%(refname:short)",
                                   "refs/heads/", "refs/remotes/", "refs/tags/"],
                             in: root, until: Date().addingTimeInterval(timeout), cancelled: cancelled),
              let text = String(bytes: data, encoding: .utf8)
        else {
            return []
        }
        return text.split(separator: "\n")
            .map(String.init)
            .filter { !$0.isEmpty && !$0.hasSuffix("/HEAD") }
    }

    static func createBranch(named name: String, at commitHash: String, switchTo: Bool,
                             in root: String, git: String? = executable) -> (ok: Bool, output: String)
    {
        guard let git, !name.isEmpty, !commitHash.isEmpty else {
            return (false, "Invalid branch name or commit.")
        }
        let args = switchTo ? ["switch", "-c", name, commitHash] : ["branch", name, commitHash]
        return runCapture(git, args, in: root)
    }

    static func createTag(named name: String, at commitHash: String, message: String?,
                          in root: String, git: String? = executable) -> (ok: Bool, output: String)
    {
        guard let git, !name.isEmpty, !commitHash.isEmpty else {
            return (false, "Invalid tag name or commit.")
        }
        let trimmedMessage = message?.trimmingCharacters(in: .whitespacesAndNewlines) ?? ""
        let args = trimmedMessage.isEmpty
            ? ["tag", name, commitHash]
            : ["tag", "-a", name, "-m", trimmedMessage, commitHash]
        return runCapture(git, args, in: root)
    }

    static func revertCommit(_ hash: String, in root: String, git: String? = executable) -> (ok: Bool, output: String) {
        guard let git, !hash.isEmpty else {
            return (false, "No commit selected.")
        }
        return runCapture(git, ["revert", "--no-edit", hash], in: root)
    }

    static func resetBranch(to hash: String, mode: GitResetMode, in root: String,
                            git: String? = executable) -> (ok: Bool, output: String)
    {
        guard let git, !hash.isEmpty else {
            return (false, "No commit selected.")
        }
        return runCapture(git, ["reset", "--" + mode.rawValue, hash], in: root)
    }

    static func diffBetweenCommits(_ olderHash: String, _ newerHash: String, in root: String,
                                   git: String? = executable, timeout: TimeInterval = 20,
                                   cancelled: CancellationFlag = CancellationFlag()) -> String?
    {
        guard let git, !olderHash.isEmpty, !newerHash.isEmpty, let data = run(
            git,
            ["diff", "--no-color", olderHash, newerHash],
            in: root,
            until: Date().addingTimeInterval(timeout),
            cancelled: cancelled
        )
        else {
            return nil
        }
        // swiftlint:disable:next optional_data_string_conversion
        return String(decoding: data, as: UTF8.self)
    }

    /// Annotates each line of `relativePath` via `git blame --porcelain`.
    static func blame(of relativePath: String, in root: String, git: String? = executable,
                      timeout: TimeInterval = 20, cancelled: CancellationFlag = CancellationFlag()) -> [GitBlameLine]?
    {
        guard let git, !relativePath.isEmpty, let data = run(
            git,
            ["--literal-pathspecs", "blame", "--porcelain", "--", relativePath],
            in: root,
            until: Date().addingTimeInterval(timeout),
            cancelled: cancelled
        )
        else {
            return nil
        }
        return parseBlamePorcelain(data)
    }

    private struct BlameHeader {
        let author: String
        let date: Date
        let summary: String
    }

    internal static func parseBlamePorcelain(_ data: Data) -> [GitBlameLine] {
        // swiftlint:disable:next optional_data_string_conversion
        let text = String(decoding: data, as: UTF8.self)
        var lines: [GitBlameLine] = []
        var metaByHash: [String: BlameHeader] = [:]
        var currentHash = ""
        var currentLineNumber = 0
        var currentAuthor = ""
        var currentDate = Date(timeIntervalSince1970: 0)
        var currentSummary = ""

        for rawLine in text.split(omittingEmptySubsequences: false, whereSeparator: \.isNewline) {
            let line = String(rawLine)
            if line.hasPrefix("\t") {
                if !currentHash.isEmpty {
                    let cached = metaByHash[currentHash]
                    let author = currentAuthor.isEmpty ? (cached?.author ?? "") : currentAuthor
                    let date = currentDate.timeIntervalSince1970 > 0
                        ? currentDate : (cached?.date ?? Date(timeIntervalSince1970: 0))
                    let summary = currentSummary.isEmpty ? (cached?.summary ?? "") : currentSummary
                    metaByHash[currentHash] = BlameHeader(author: author, date: date, summary: summary)
                    lines.append(GitBlameLine(lineNumber: currentLineNumber, hash: currentHash,
                                              author: author, date: date, summary: summary,
                                              content: String(line.dropFirst())))
                }
                currentHash = ""
                currentAuthor = ""
                currentDate = Date(timeIntervalSince1970: 0)
                currentSummary = ""
            } else if currentHash.isEmpty {
                let parts = line.split(separator: " ")
                if parts.count >= 3, parts[0].count >= 40, let finalLine = Int(parts[2]) {
                    currentHash = String(parts[0])
                    currentLineNumber = finalLine
                }
            } else if line.hasPrefix("author ") {
                currentAuthor = String(line.dropFirst("author ".count))
            } else if line.hasPrefix("author-time "),
                      let seconds = TimeInterval(line.dropFirst("author-time ".count))
            {
                currentDate = Date(timeIntervalSince1970: seconds)
            } else if line.hasPrefix("summary ") {
                currentSummary = String(line.dropFirst("summary ".count))
            }
        }
        return lines
    }
}
