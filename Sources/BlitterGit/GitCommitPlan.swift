import BlitterCore
import Foundation

/// What Git Commit asks of git; the real one runs it, tests use their own.
public struct GitCommitAccess: Sendable {
    public var changes: @Sendable (_ root: String, _ cancelled: CancellationFlag) -> GitWorkingChanges?
    public var messages: @Sendable (_ root: String, _ cancelled: CancellationFlag) -> [String]?
    /// A file's contents at a revision, nil if it cannot be read.
    public var contents: @Sendable (_ root: String, _ path: String, _ revision: String,
                                    _ cancelled: CancellationFlag) -> Data?
    /// Unified diff of a working-tree file for inline preview (#155).
    public var diff: @Sendable (_ root: String, _ file: GitFileChange, _ hasCommits: Bool,
                                _ cancelled: CancellationFlag) -> String?
    /// Reverts a working-tree file back to HEAD or moves an untracked file to Trash (#155).
    public var revert: @Sendable (_ root: String, _ file: GitFileChange,
                                  _ hasCommits: Bool) -> (ok: Bool, output: String)
    /// The git to run: a real one, never `/usr/bin/git` (it only offers to install the tools).
    public var git: String?

    public static let real = GitCommitAccess(
        changes: { Git.workingChanges(of: $0, cancelled: $1) },
        messages: { Git.recentMessages(of: $0, cancelled: $1) },
        contents: { Git.contents(of: $1, at: $2, in: $0, cancelled: $3) },
        diff: { Git.workingDiff(of: $1, in: $0, hasCommits: $2, cancelled: $3) },
        revert: { Git.revertWorkingFile($1, in: $0, hasCommits: $2) },
        git: Git.executable
    )

    public init(changes: @escaping @Sendable (String, CancellationFlag) -> GitWorkingChanges?,
                messages: @escaping @Sendable (String, CancellationFlag) -> [String]?,
                contents: @escaping @Sendable (String, String, String, CancellationFlag) -> Data?,
                diff: @escaping @Sendable (String, GitFileChange, Bool, CancellationFlag) -> String? = { _, _, _, _ in
                    nil
                },
                revert: @escaping @Sendable (String, GitFileChange, Bool) -> (Bool, String) = { _, _, _ in
                    (false, "")
                },
                git: String?)
    {
        self.changes = changes
        self.messages = messages
        self.contents = contents
        self.diff = diff
        self.revert = revert
        self.git = git
    }
}

/// What a commit (#44) runs: its steps, and the files they give git — the message and the paths,
/// in a folder of its own that the plan owns until `discard`. Prepared and discarded off the main
/// actor: it writes to the disk.
struct GitCommitPlan: Sendable {
    let folder: String
    let steps: [Step]

    struct Step: Sendable {
        let step: GitCommitter.Step
        let arguments: [String]
    }

    /// The paths a commit of the chosen files names, each as it is on disk (`--only`): a staged
    /// rename's old path too, so its deletion goes along — but only while nothing at all is at
    /// that path on disk. Anything there (a file listed on its own, a folder with files of its
    /// own, an ignored file) is not part of the rename, and naming the path would commit it
    /// (#44 review). A copy's source is never named: it did not change.
    static func paths(of chosen: [GitFileChange], isOnDisk: (String) -> Bool) -> [String] {
        chosen.flatMap { file in
            guard file.staged == "R", let old = file.oldPath, !isOnDisk(old) else {
                return [file.path]
            }
            return [file.path, old]
        }
    }

    /// Whether anything (a file, folder or link) is at the working copy's relative `path`.
    static func isOnDisk(_ path: String, in root: String) -> Bool {
        var info = stat()
        return lstat(root + "/" + path, &info) == 0
    }

    /// Writes the files into `folder` and returns the plan; nothing is left behind if that fails.
    /// The paths go to git in a file (`--pathspec-from-file`), so any number of them, with any
    /// names, fit; `--literal-pathspecs` takes every name as it is. Checked untracked files are
    /// added first: `--only` refuses paths git does not know.
    static func prepare(
        message: String, chosen: [GitFileChange], root: String, git: String, push: Bool,
        amend: Bool = false,
        folder: String = CompareCopies.newFolder(),
        write: (Data, String) throws -> Void = { try $0.write(to: URL(fileURLWithPath: $1)) }
    ) -> Result<GitCommitPlan, GitFailure> {
        let (messageFile, pathsFile, newFiles) = (folder + "/message", folder + "/paths", folder + "/new")
        var steps: [Step] = []
        do {
            try FileManager.default.createDirectory(atPath: folder, withIntermediateDirectories: true)
            try write(Data(message.utf8), messageFile)
            if !chosen.isEmpty {
                try write(pathList(paths(of: chosen) { isOnDisk($0, in: root) }), pathsFile)
            }
            let untracked = chosen.filter(\.isUntracked).map(\.path)
            if !untracked.isEmpty {
                try write(pathList(untracked), newFiles)
                steps.append(Step(step: .add, arguments: [git, "--literal-pathspecs", "add",
                                                          "--pathspec-from-file=" + newFiles, "--pathspec-file-nul"]))
            }
        } catch {
            try? FileManager.default.removeItem(atPath: folder)
            return .failure(GitFailure(message: "The commit could not be prepared: " + error.localizedDescription))
        }
        var commitArgs = [git, "--literal-pathspecs", "commit"]
        if amend {
            commitArgs.append("--amend")
        }
        commitArgs.append("--file=" + messageFile)
        if chosen.isEmpty, amend {
            commitArgs.append("--only")
        } else {
            commitArgs.append(contentsOf: ["--pathspec-from-file=" + pathsFile, "--pathspec-file-nul"])
        }
        steps.append(Step(step: .commit, arguments: commitArgs))
        if push {
            steps.append(Step(step: .push, arguments: [git, "push"]))
        }
        return .success(GitCommitPlan(folder: folder, steps: steps))
    }

    /// Removes the plan's files, in the background.
    func discard() {
        let folder = folder
        Task.detached(priority: .utility) {
            try? FileManager.default.removeItem(atPath: folder)
        }
    }

    /// NUL after each path, as `--pathspec-file-nul` reads them.
    private static func pathList(_ paths: [String]) -> Data {
        Data(paths.map { $0 + "\0" }.joined().utf8)
    }
}
