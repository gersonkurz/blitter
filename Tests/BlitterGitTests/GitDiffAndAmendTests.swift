import BlitterCore
@testable import BlitterGit
import BlitterModel
import Foundation
import Testing

/// Git GM1 tests (#155): Amend commit, inline working-tree & commit unified diff, and
/// working-tree file revert (tracked restored to HEAD, untracked moved to Trash).
@MainActor
struct GitDiffAndAmendTests {
    private func makeRepo() throws -> (root: String, git: String) {
        let git = try #require(Git.executable)
        let root = FileManager.default.temporaryDirectory.path + "/BlitterGM1-" + UUID().uuidString
        try FileManager.default.createDirectory(atPath: root, withIntermediateDirectories: true)
        #expect(Git.runCapture(git, ["init", "-q", "-b", "main"], in: root).ok)
        #expect(Git.runCapture(git, ["config", "user.name", "Test"], in: root).ok)
        #expect(Git.runCapture(git, ["config", "user.email", "test@example.invalid"], in: root).ok)
        try "line1\nline2\n".write(toFile: root + "/a.txt", atomically: true, encoding: .utf8)
        #expect(Git.runCapture(git, ["add", "a.txt"], in: root).ok)
        #expect(Git.runCapture(git, ["commit", "-q", "-m", "Initial commit"], in: root).ok)
        return (root, git)
    }

    @Test func workingDiffCommitDiffAndRevertWorkOnRealRepo() throws {
        let (root, git) = try makeRepo()
        defer { try? FileManager.default.removeItem(atPath: root) }

        try "line1\nline2-edited\n".write(toFile: root + "/a.txt", atomically: true, encoding: .utf8)
        try "brand new\n".write(toFile: root + "/new.txt", atomically: true, encoding: .utf8)

        let modifiedDiff = try #require(Git.workingDiff(
            of: GitFileChange(path: "a.txt", unstaged: "M"),
            in: root,
            hasCommits: true,
            git: git
        ))
        #expect(modifiedDiff.contains("-line2"))
        #expect(modifiedDiff.contains("+line2-edited"))

        let untrackedDiff = try #require(Git.workingDiff(
            of: GitFileChange(path: "new.txt", unstaged: "?"),
            in: root,
            hasCommits: true,
            git: git
        ))
        #expect(untrackedDiff.contains("+brand new"))

        let treeDiff = try #require(Git.workingTreeDiff(in: root, relativePath: nil, git: git))
        #expect(treeDiff.contains("+line2-edited"))

        // Commit file diff on the initial commit shows +line1.
        let commits = try #require(Git.log(of: root, git: git))
        let first = try #require(commits.first)
        let commitDiff = try #require(Git.commitFileDiff(
            of: GitChange(status: "A", path: "a.txt"),
            in: root,
            commit: first,
            git: git
        ))
        #expect(commitDiff.contains("+line1"))

        // Revert modified tracked file restores HEAD content; revert untracked moves to Trash.
        #expect(Git.revertWorkingFile(GitFileChange(path: "a.txt", unstaged: "M"), in: root, hasCommits: true,
                                      git: git).ok)
        #expect(try String(contentsOfFile: root + "/a.txt", encoding: .utf8) == "line1\nline2\n")

        #expect(Git.revertWorkingFile(GitFileChange(path: "new.txt", unstaged: "?"), in: root, hasCommits: true,
                                      git: git).ok)
        #expect(!FileManager.default.fileExists(atPath: root + "/new.txt"))
    }

    @Test func commitPlanSupportsAmendWithAndWithoutFiles() throws {
        let dir = FileManager.default.temporaryDirectory.path + "/BlitterAmendPlan-" + UUID().uuidString
        defer { try? FileManager.default.removeItem(atPath: dir) }

        // Message-only amend uses --amend --only without pathspec file.
        let rewordPlan = try GitCommitPlan.prepare(
            message: "Updated message",
            chosen: [],
            root: dir,
            git: "/usr/bin/git",
            push: false,
            amend: true,
            folder: dir + "/reword"
        ).get()
        #expect(rewordPlan.steps.count == 1)
        let rewordArgs = rewordPlan.steps[0].arguments
        #expect(rewordArgs.contains("--amend"))
        #expect(rewordArgs.contains("--only"))
        #expect(!rewordArgs.contains("--pathspec-file-nul"))

        // Amend with selected file includes --amend and --pathspec-file-nul.
        let withFilesPlan = try GitCommitPlan.prepare(
            message: "Amended with file",
            chosen: [GitFileChange(path: "a.txt", unstaged: "M")],
            root: dir,
            git: "/usr/bin/git",
            push: false,
            amend: true,
            folder: dir + "/with-files"
        ).get()
        let fileArgs = withFilesPlan.steps[0].arguments
        #expect(fileArgs.contains("--amend"))
        #expect(fileArgs.contains("--pathspec-file-nul"))
    }
}
