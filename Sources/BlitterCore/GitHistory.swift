import Foundation

/// A commit as the Git Log lists it (#42).
public struct GitCommit: Equatable, Sendable {
    public let hash: String
    /// The first parent, nil for a first commit: what the commit's changes are shown against.
    public let parent: String?
    public let author: String
    public let date: Date
    public let subject: String
    /// Branch and tag ref decorations (`%D`), e.g. `["HEAD -> main", "origin/main", "tag: v0.6.0"]` (#158).
    public let refs: [String]

    public init(hash: String, parent: String?, author: String, date: Date, subject: String, refs: [String] = []) {
        self.hash = hash
        self.parent = parent
        self.author = author
        self.date = date
        self.subject = subject
        self.refs = refs
    }
}

/// A file a commit changed: "A" added, "M" modified, "D" deleted, "R" renamed (from `oldPath`),
/// and git's other letters. Paths are relative to the working copy's top folder.
public struct GitChange: Equatable, Sendable {
    public let status: String
    public let path: String
    public let oldPath: String?

    public init(status: String, path: String, oldPath: String? = nil) {
        self.status = status
        self.path = path
        self.oldPath = oldPath
    }
}

/// A working copy's history (#42). Everything here runs git: call it off the main thread.
public extension Git {
    /// The latest `limit` commits, newest first, of the working copy or of `path` in it.
    static func log(of root: String, path: String? = nil, ref: String? = nil, allBranches: Bool = false,
                    limit: Int = 20000, git: String? = executable, timeout: TimeInterval = 30,
                    cancelled: CancellationFlag = CancellationFlag()) -> [GitCommit]?
    {
        guard let git else {
            return nil
        }
        // A name is a name: "a*.txt" must not match "abc.txt" (#42 review).
        var arguments = ["--literal-pathspecs", "log", "-z", "--format=%H%x1f%P%x1f%an%x1f%at%x1f%D%x1f%s",
                         "-n", String(limit)]
        if allBranches {
            arguments.append("--all")
        } else if let ref, !ref.isEmpty {
            arguments.append(ref)
        }
        arguments.append("--")
        if let path {
            arguments.append(path)
        }
        return run(git, arguments, in: root, until: Date().addingTimeInterval(timeout), cancelled: cancelled)
            .map(parseLog)
    }

    /// The files `commit` changed against its first parent (a merge: what it brought in), or
    /// all its files for a first commit. Renames are found.
    static func changes(in root: String, commit: GitCommit, git: String? = executable, timeout: TimeInterval = 30,
                        cancelled: CancellationFlag = CancellationFlag()) -> [GitChange]?
    {
        guard let git else {
            return nil
        }
        let range = commit.parent.map { [$0, commit.hash] } ?? ["--root", commit.hash]
        let arguments = ["diff-tree", "--no-commit-id", "-r", "-z", "-M", "--name-status"] + range
        return run(git, arguments, in: root, until: Date().addingTimeInterval(timeout), cancelled: cancelled)
            .map(parseChanges)
    }

    /// A commit's whole message (#89): the subject, then the body, as written. Nil if git fails or
    /// `cancelled` is set.
    static func message(of hash: String, in root: String, git: String? = executable, timeout: TimeInterval = 30,
                        cancelled: CancellationFlag = CancellationFlag()) -> String?
    {
        guard let git else {
            return nil
        }
        return run(git, ["log", "-1", "--format=%B", hash, "--"], in: root, until: Date().addingTimeInterval(timeout),
                   cancelled: cancelled)
            // Lossy on purpose, as the log's subjects: a message that is not UTF-8 still shows.
            // swiftlint:disable:next optional_data_string_conversion
            .map { String(decoding: $0, as: UTF8.self).trimmingCharacters(in: .whitespacesAndNewlines) }
    }

    /// A file's contents at a revision; nil if it was not there (added or deleted), git fails,
    /// or `cancelled` is set (git is stopped then).
    static func contents(of path: String, at revision: String, in root: String, git: String? = executable,
                         timeout: TimeInterval = 30, cancelled: CancellationFlag = CancellationFlag()) -> Data?
    {
        guard let git else {
            return nil
        }
        return run(git, ["show", revision + ":" + path], in: root, until: Date().addingTimeInterval(timeout),
                   cancelled: cancelled)
    }

    /// When the working copy was last fetched (#43): the time of its `FETCH_HEAD`, wherever git
    /// keeps it (a worktree's or a submodule's `.git` is a file pointing elsewhere). Nil if never.
    /// Stops git when `cancelled` is set.
    static func lastFetch(of root: String, git: String? = executable, timeout: TimeInterval = 10,
                          cancelled: CancellationFlag = CancellationFlag()) -> Date?
    {
        guard let git, !cancelled.isSet,
              let data = run(git, ["rev-parse", "--git-path", "FETCH_HEAD"], in: root,
                             until: Date().addingTimeInterval(timeout), cancelled: cancelled),
              let text = String(bytes: data, encoding: .utf8)?.trimmingCharacters(in: .whitespacesAndNewlines),
              !text.isEmpty
        else {
            return nil
        }
        let path = text.hasPrefix("/") ? text : root + "/" + text
        return (try? FileManager.default.attributesOfItem(atPath: path))?[.modificationDate] as? Date
    }

    /// Whether a rebase is under way (#45), stopped on a conflict or otherwise: git keeps its
    /// state in `rebase-merge` or `rebase-apply`, wherever the working copy's git folder is.
    /// False when git fails or is cancelled.
    static func isRebasing(_ root: String, git: String? = executable, timeout: TimeInterval = 10,
                           cancelled: CancellationFlag = CancellationFlag()) -> Bool
    {
        guard let git, !cancelled.isSet,
              let data = run(git, ["rev-parse", "--git-path", "rebase-merge", "--git-path", "rebase-apply"],
                             in: root, until: Date().addingTimeInterval(timeout), cancelled: cancelled),
              let text = String(bytes: data, encoding: .utf8)
        else {
            return false
        }
        return text.split(separator: "\n").contains { line in
            let path = line.hasPrefix("/") ? String(line) : root + "/" + line
            var isFolder: ObjCBool = false
            return FileManager.default.fileExists(atPath: path, isDirectory: &isFolder) && isFolder.boolValue
        }
    }

    /// Local branches sorted by most recent committer date.
    static func localBranches(in root: String, git: String? = executable, timeout: TimeInterval = 10,
                              cancelled: CancellationFlag = CancellationFlag()) -> [String]
    {
        guard let git, !cancelled.isSet,
              let data = run(git, ["for-each-ref", "--sort=-committerdate", "--format=%(refname:short)", "refs/heads/"],
                             in: root, until: Date().addingTimeInterval(timeout), cancelled: cancelled),
              let text = String(bytes: data, encoding: .utf8)
        else {
            return []
        }
        return text.split(separator: "\n").map(String.init).filter { !$0.isEmpty }
    }

    /// Local commits not yet pushed to `upstream` (or not on any remote when `upstream` is nil).
    static func outgoingCommits(in root: String, upstream: String?, limit: Int = 100, git: String? = executable,
                                timeout: TimeInterval = 15, cancelled: CancellationFlag = CancellationFlag())
        -> [GitCommit]
    {
        guard let git, !cancelled.isSet else {
            return []
        }
        var arguments = ["log", "-z", "--format=%H%x1f%P%x1f%an%x1f%at%x1f%s", "-n", String(limit)]
        if let upstream, !upstream.isEmpty {
            arguments.append("\(upstream)..HEAD")
        } else {
            arguments.append(contentsOf: ["HEAD", "--not", "--remotes"])
        }
        return run(git, arguments, in: root, until: Date().addingTimeInterval(timeout), cancelled: cancelled)
            .map(parseLog) ?? []
    }

    /// Cherry-picks one or more commits into the current working tree.
    static func cherryPick(_ hashes: [String], in root: String, git: String? = executable)
        -> (ok: Bool, output: String)
    {
        guard let git, !hashes.isEmpty else {
            return (false, "No commits selected.")
        }
        let process = Process()
        process.executableURL = URL(fileURLWithPath: git)
        process.arguments = ["cherry-pick"] + hashes
        process.currentDirectoryURL = URL(fileURLWithPath: root)
        let pipe = Pipe()
        process.standardOutput = pipe
        process.standardError = pipe
        do {
            try process.run()
            let data = pipe.fileHandleForReading.readDataToEndOfFile()
            process.waitUntilExit()
            let text = (String(bytes: data, encoding: .utf8) ?? "").trimmingCharacters(in: .whitespacesAndNewlines)
            return (process.terminationStatus == 0, text)
        } catch {
            return (false, error.localizedDescription)
        }
    }

    /// `git log -z --format=%H%x1f%P%x1f%an%x1f%at%x1f%s`: commits separated by NUL, fields
    /// by 0x1F. A subject cannot hold either.
    internal static func parseLog(_ data: Data) -> [GitCommit] {
        data.split(separator: 0).compactMap { record in
            // Lossy on purpose: a name that is not UTF-8 shows with "�", it is not dropped.
            let fields = record.split(separator: 0x1F, omittingEmptySubsequences: false).map {
                // swiftlint:disable:next optional_data_string_conversion
                String(decoding: $0, as: UTF8.self)
            }
            guard fields.count == 5 || fields.count == 6, !fields[0].isEmpty,
                  let seconds = TimeInterval(fields[3])
            else {
                return nil
            }
            let parent = fields[1].split(separator: " ").first.map(String.init)
            let refs: [String]
            let subject: String
            if fields.count == 6 {
                refs = fields[4].split(separator: ",").map { $0.trimmingCharacters(in: .whitespaces) }
                    .filter { !$0.isEmpty }
                subject = fields[5]
            } else {
                refs = []
                subject = fields[4]
            }
            return GitCommit(hash: fields[0], parent: parent, author: fields[2],
                             date: Date(timeIntervalSince1970: seconds), subject: subject, refs: refs)
        }
    }

    /// `git diff-tree -z --name-status`: a status, then its path, or two for a rename or copy
    /// ("R100", old, new), each NUL-terminated.
    internal static func parseChanges(_ data: Data) -> [GitChange] {
        // Lossy on purpose: a path that is not UTF-8 shows with "�", it is not dropped.
        // swiftlint:disable:next optional_data_string_conversion
        var fields = data.split(separator: 0).map { String(decoding: $0, as: UTF8.self) }[...]
        var changes: [GitChange] = []
        while let status = fields.popFirst(), let first = fields.popFirst() {
            let letter = String(status.prefix(1))
            if letter == "R" || letter == "C" {
                guard let second = fields.popFirst() else {
                    break
                }
                changes.append(GitChange(status: letter, path: second, oldPath: first))
            } else {
                changes.append(GitChange(status: letter, path: first))
            }
        }
        return changes
    }
}
