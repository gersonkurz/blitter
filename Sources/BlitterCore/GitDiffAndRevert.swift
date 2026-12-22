import Foundation

/// Unified diff reading and working-tree file revert operations for Git Commit, Git Log,
/// and the standalone Git Diff window (#155). Call off the main thread.
public extension Git {
    /// Unified diff of a working-tree file against `HEAD` (or staged index before the first commit).
    /// Untracked text files render as a synthetic `+` diff; binary files return a short notice.
    static func workingDiff(of file: GitFileChange, in root: String, hasCommits: Bool,
                            git: String? = executable, timeout: TimeInterval = 15,
                            cancelled: CancellationFlag = CancellationFlag()) -> String?
    {
        if file.isUntracked, file.staged == nil {
            return syntheticDiffForUntracked(path: file.path, in: root)
        }
        guard let git else {
            return nil
        }
        let deadline = Date().addingTimeInterval(timeout)
        let args: [String] = if hasCommits {
            ["--literal-pathspecs", "diff", "HEAD", "--no-color", "--", file.path]
        } else {
            ["--literal-pathspecs", "diff", "--cached", "--no-color", "--", file.path]
        }
        guard let data = run(git, args, in: root, until: deadline, cancelled: cancelled) else {
            return nil
        }
        // swiftlint:disable:next optional_data_string_conversion
        let text = String(decoding: data, as: UTF8.self)
        if !text.isEmpty || file.staged == nil {
            return text
        }
        // Fallback for newly staged files before HEAD exists.
        guard let stagedData = run(git, ["--literal-pathspecs", "diff", "--cached", "--no-color", "--", file.path],
                                   in: root, until: deadline, cancelled: cancelled)
        else {
            return text
        }
        // swiftlint:disable:next optional_data_string_conversion
        return String(decoding: stagedData, as: UTF8.self)
    }

    /// Unified diff of an entire working copy or a relative path (file or folder) against `HEAD`.
    static func workingTreeDiff(in root: String, relativePath: String?, git: String? = executable,
                                timeout: TimeInterval = 20,
                                cancelled: CancellationFlag = CancellationFlag()) -> String?
    {
        guard let git else {
            return nil
        }
        let deadline = Date().addingTimeInterval(timeout)
        let hasHead = run(git, ["rev-parse", "-q", "--verify", "HEAD"], in: root,
                          until: deadline, cancelled: cancelled) != nil
        var args = ["--literal-pathspecs", "diff", "--no-color"]
        args.append(hasHead ? "HEAD" : "--cached")
        if let relativePath, !relativePath.isEmpty {
            args.append("--")
            args.append(relativePath)
        }
        guard let data = run(git, args, in: root, until: deadline, cancelled: cancelled) else {
            return nil
        }
        // swiftlint:disable:next optional_data_string_conversion
        return String(decoding: data, as: UTF8.self)
    }

    /// Unified diff of one file changed by `commit` against its first parent (or root).
    static func commitFileDiff(of change: GitChange, in root: String, commit: GitCommit,
                               git: String? = executable, timeout: TimeInterval = 15,
                               cancelled: CancellationFlag = CancellationFlag()) -> String?
    {
        guard let git else {
            return nil
        }
        var args = ["--literal-pathspecs", "diff-tree", "-p", "-M", "--no-commit-id", "--no-color"]
        if let parent = commit.parent {
            args.append(contentsOf: [parent, commit.hash])
        } else {
            args.append(contentsOf: ["--root", commit.hash])
        }
        args.append("--")
        if let oldPath = change.oldPath {
            args.append(oldPath)
        }
        args.append(change.path)
        guard let data = run(git, args, in: root, until: Date().addingTimeInterval(timeout),
                             cancelled: cancelled)
        else {
            return nil
        }
        // swiftlint:disable:next optional_data_string_conversion
        return String(decoding: data, as: UTF8.self)
    }

    /// Reverts a working-tree file back to `HEAD` (or moves an untracked / newly added file to Trash).
    static func revertWorkingFile(_ file: GitFileChange, in root: String, hasCommits: Bool,
                                  git: String? = executable) -> (ok: Bool, output: String)
    {
        let fullURL = URL(fileURLWithPath: root).appendingPathComponent(file.path)
        if file.isUntracked && file.staged == nil {
            do {
                try FileManager.default.trashItem(at: fullURL, resultingItemURL: nil)
                return (true, "Moved \(file.path) to Trash.")
            } catch {
                return (false, error.localizedDescription)
            }
        }
        guard let git else {
            return (false, "No git executable found.")
        }
        if !hasCommits || file.staged == "A" {
            _ = runCapture(git, ["--literal-pathspecs", "rm", "--cached", "--force", "--", file.path], in: root)
            if FileManager.default.fileExists(atPath: fullURL.path) {
                do {
                    try FileManager.default.trashItem(at: fullURL, resultingItemURL: nil)
                } catch {
                    return (false, error.localizedDescription)
                }
            }
            return (true, "Unstaged and moved \(file.path) to Trash.")
        }
        var paths = [file.path]
        if let oldPath = file.oldPath {
            paths.append(oldPath)
        }
        let result = runCapture(git, ["--literal-pathspecs", "checkout", "HEAD", "--"] + paths, in: root)
        if result.ok, file.staged == "R", FileManager.default.fileExists(atPath: fullURL.path) {
            try? FileManager.default.trashItem(at: fullURL, resultingItemURL: nil)
        }
        return result
    }

    /// Runs a git subcommand synchronously and returns exit status + combined stdout/stderr.
    static func runCapture(_ git: String, _ arguments: [String], in root: String) -> (ok: Bool, output: String) {
        let process = Process()
        process.executableURL = URL(fileURLWithPath: git)
        process.arguments = arguments
        process.currentDirectoryURL = URL(fileURLWithPath: root)
        let pipe = Pipe()
        process.standardOutput = pipe
        process.standardError = pipe
        do {
            try process.run()
            let data = pipe.fileHandleForReading.readDataToEndOfFile()
            process.waitUntilExit()
            // swiftlint:disable:next optional_data_string_conversion
            let text = String(decoding: data, as: UTF8.self).trimmingCharacters(in: .whitespacesAndNewlines)
            return (process.terminationStatus == 0, text)
        } catch {
            return (false, error.localizedDescription)
        }
    }

    private static func syntheticDiffForUntracked(path: String, in root: String) -> String {
        let url = URL(fileURLWithPath: root).appendingPathComponent(path)
        guard let data = try? Data(contentsOf: url, options: [.mappedIfSafe]) else {
            return "Unable to read untracked file: \(path)"
        }
        let probe = data.prefix(min(data.count, 1024))
        if probe.contains(0) {
            return "diff --git a/\(path) b/\(path)\nnew file (binary, \(data.count) bytes)\n"
        }
        let maxPreviewBytes = 256 * 1024
        let truncated = data.count > maxPreviewBytes
        let slice = truncated ? data.prefix(maxPreviewBytes) : data
        // swiftlint:disable:next optional_data_string_conversion
        let body = String(decoding: slice, as: UTF8.self)
        let lines = body.split(omittingEmptySubsequences: false, whereSeparator: \.isNewline)
        var out = "diff --git a/\(path) b/\(path)\nnew file\n--- /dev/null\n+++ b/\(path)\n"
        out += "@@ -0,0 +1,\(lines.count) @@\n"
        for line in lines {
            out += "+\(line)\n"
        }
        if truncated {
            out += "\\ Truncated preview at 256 KB\n"
        }
        return out
    }
}
