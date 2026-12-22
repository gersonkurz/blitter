import BlitterCore
import Foundation

/// What the Git Log asks of git; the real one runs it, tests use their own.
public struct GitHistoryAccess: Sendable {
    public var log: @Sendable (_ root: String, _ path: String?, _ cancelled: CancellationFlag) -> [GitCommit]?
    public var changes: @Sendable (_ root: String, _ commit: GitCommit, _ cancelled: CancellationFlag) -> [GitChange]?
    public var contents: @Sendable (_ root: String, _ path: String, _ revision: String,
                                    _ cancelled: CancellationFlag) -> Data?
    /// A commit's whole message (#89).
    public var message: @Sendable (_ root: String, _ hash: String, _ cancelled: CancellationFlag) -> String?
    /// Cherry-picks one or more commits into the current branch.
    public var cherryPick: @Sendable (_ root: String, _ hashes: [String]) -> (ok: Bool, output: String)
    /// Unified diff of a changed file in a commit (#155).
    public var diff: @Sendable (_ root: String, _ commit: GitCommit, _ change: GitChange,
                                _ cancelled: CancellationFlag) -> String?
    /// Scoped log supporting `--all` and explicit ref selection (#158). Nil falls back to `log`.
    public var logScoped: (@Sendable (_ root: String, _ path: String?, _ ref: String?, _ allBranches: Bool,
                                      _ cancelled: CancellationFlag) -> [GitCommit]?)?
    /// Local/remote branches and tags for the Git Log ref picker (#158).
    public var refs: @Sendable (_ root: String, _ cancelled: CancellationFlag) -> [String]
    public var createBranch: @Sendable (_ root: String, _ name: String, _ hash: String,
                                        _ switchTo: Bool) -> (ok: Bool, output: String)
    public var createTag: @Sendable (_ root: String, _ name: String, _ hash: String,
                                     _ message: String?) -> (ok: Bool, output: String)
    public var revertCommit: @Sendable (_ root: String, _ hash: String) -> (ok: Bool, output: String)
    public var resetBranch: @Sendable (_ root: String, _ hash: String,
                                       _ mode: GitResetMode) -> (ok: Bool, output: String)
    public var diffCommits: @Sendable (_ root: String, _ older: String, _ newer: String,
                                       _ cancelled: CancellationFlag) -> String?

    public static let real = GitHistoryAccess(
        log: { Git.log(of: $0, path: $1, cancelled: $2) },
        changes: { Git.changes(in: $0, commit: $1, cancelled: $2) },
        contents: { Git.contents(of: $1, at: $2, in: $0, cancelled: $3) },
        message: { Git.message(of: $1, in: $0, cancelled: $2) },
        cherryPick: { Git.cherryPick($1, in: $0) },
        diff: { Git.commitFileDiff(of: $2, in: $0, commit: $1, cancelled: $3) },
        logScoped: { Git.log(of: $0, path: $1, ref: $2, allBranches: $3, cancelled: $4) },
        refs: { Git.branchesAndTags(in: $0, cancelled: $1) },
        createBranch: { Git.createBranch(named: $1, at: $2, switchTo: $3, in: $0) },
        createTag: { Git.createTag(named: $1, at: $2, message: $3, in: $0) },
        revertCommit: { Git.revertCommit($1, in: $0) },
        resetBranch: { Git.resetBranch(to: $1, mode: $2, in: $0) },
        diffCommits: { Git.diffBetweenCommits($1, $2, in: $0, cancelled: $3) }
    )

    public init(log: @escaping @Sendable (String, String?, CancellationFlag) -> [GitCommit]?,
                changes: @escaping @Sendable (String, GitCommit, CancellationFlag) -> [GitChange]?,
                contents: @escaping @Sendable (String, String, String, CancellationFlag) -> Data?,
                message: @escaping @Sendable (String, String, CancellationFlag) -> String?,
                cherryPick: @escaping @Sendable (String, [String]) -> (Bool, String) = { _, _ in (false, "") },
                diff: @escaping @Sendable (String, GitCommit, GitChange, CancellationFlag) -> String? = { _, _, _, _ in
                    nil
                },
                logScoped: (@Sendable (String, String?, String?, Bool, CancellationFlag) -> [GitCommit]?)? = nil,
                refs: @escaping @Sendable (String, CancellationFlag) -> [String] = { _, _ in [] },
                createBranch: @escaping @Sendable (String, String, String, Bool) -> (Bool, String) = { _, _, _, _ in
                    (false, "")
                },
                createTag: @escaping @Sendable (String, String, String, String?) -> (Bool, String) = { _, _, _, _ in
                    (false, "")
                },
                revertCommit: @escaping @Sendable (String, String) -> (Bool, String) = { _, _ in (false, "") },
                resetBranch: @escaping @Sendable (String, String, GitResetMode) -> (Bool, String) = { _, _, _ in
                    (false, "")
                },
                diffCommits: @escaping @Sendable (String, String, String, CancellationFlag) -> String? = { _, _, _, _ in
                    nil
                })
    {
        self.log = log
        self.changes = changes
        self.contents = contents
        self.message = message
        self.cherryPick = cherryPick
        self.diff = diff
        self.logScoped = logScoped
        self.refs = refs
        self.createBranch = createBranch
        self.createTag = createTag
        self.revertCommit = revertCommit
        self.resetBranch = resetBranch
        self.diffCommits = diffCommits
    }
}

/// Smart Git Log filter matching Windows `GitRepository::matchesLogFilter`:
/// supports plain tokens (AND), `"quoted phrases"`, `-negation`, `author:<text>`, `hash:<text>`,
/// `msg:<text>`, and `date[> | >= | < | <= | =](yyyy-mm-dd | dd.mm.yyyy)`.
public enum GitLogFilter {
    private static let compareOptions: String.CompareOptions = [.caseInsensitive, .diacriticInsensitive]

    public static func matches(_ commit: GitCommit, query: String) -> Bool {
        let tokens = tokenize(query)
        guard !tokens.isEmpty else {
            return true
        }
        for rawToken in tokens {
            let negated = rawToken.hasPrefix("-") && rawToken.count > 1
            let token = negated ? String(rawToken.dropFirst()) : rawToken
            let matched = matchesToken(commit, token: token)
            if negated ? matched : !matched {
                return false
            }
        }
        return true
    }

    private static func tokenize(_ query: String) -> [String] {
        var tokens: [String] = []
        var current = ""
        var inQuotes = false
        for char in query {
            if char == "\"" {
                inQuotes.toggle()
            } else if char.isWhitespace, !inQuotes {
                if !current.isEmpty {
                    tokens.append(current)
                    current = ""
                }
            } else {
                current.append(char)
            }
        }
        if !current.isEmpty {
            tokens.append(current)
        }
        return tokens
    }

    private static func matchesToken(_ commit: GitCommit, token: String) -> Bool {
        let lower = token.lowercased()
        if lower.hasPrefix("author:") {
            let value = String(token.dropFirst("author:".count))
            return value.isEmpty || commit.author.range(of: value, options: compareOptions) != nil
        }
        if lower.hasPrefix("hash:") {
            let value = String(token.dropFirst("hash:".count)).lowercased()
            return value.isEmpty || commit.hash.lowercased().hasPrefix(value)
        }
        if lower.hasPrefix("msg:") {
            let value = String(token.dropFirst("msg:".count))
            return value.isEmpty || commit.subject.range(of: value, options: compareOptions) != nil
        }
        if lower.hasPrefix("date") {
            let rest = String(token.dropFirst("date".count))
            if let result = matchesDateComparison(commit.date, expression: rest) {
                return result
            }
        }
        return commit.subject.range(of: token, options: compareOptions) != nil
            || commit.author.range(of: token, options: compareOptions) != nil
            || commit.hash.lowercased().hasPrefix(lower)
    }

    private static func matchesDateComparison(_ date: Date, expression: String) -> Bool? {
        let operators = [">=", "<=", ">", "<", "="]
        guard let comparison = operators.first(where: { expression.hasPrefix($0) }) else {
            return nil
        }
        let rawDate = String(expression.dropFirst(comparison.count))
        guard let dayStart = parseDay(rawDate) else {
            return nil
        }
        let calendar = Calendar.current
        let commitDay = calendar.startOfDay(for: date)
        let targetDay = calendar.startOfDay(for: dayStart)
        switch comparison {
        case ">=": return commitDay >= targetDay
        case "<=": return commitDay <= targetDay
        case ">": return commitDay > targetDay
        case "<": return commitDay < targetDay
        case "=": return commitDay == targetDay
        default: return nil
        }
    }

    private static func parseDay(_ text: String) -> Date? {
        let formats = ["yyyy-MM-dd", "dd.MM.yyyy"]
        let formatter = DateFormatter()
        formatter.locale = Locale(identifier: "en_US_POSIX")
        for format in formats {
            formatter.dateFormat = format
            if let parsed = formatter.date(from: text) {
                return parsed
            }
        }
        return nil
    }
}
