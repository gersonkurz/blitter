import BlitterCore
@testable import BlitterGit
@testable import BlitterModel
import Foundation
import Testing

/// Git GM4 tests (#158): All Branches / Ref scoping, ref decoration badges, commit actions
/// (create branch, create tag, revert commit, reset branch, compare two commits), and Git Blame.
@MainActor
struct GitPowerLogAndBlameTests {
    private func makeRepo() throws -> (root: String, git: String) {
        let git = try #require(Git.executable)
        let root = FileManager.default.temporaryDirectory.path + "/BlitterGM4-" + UUID().uuidString
        try FileManager.default.createDirectory(atPath: root, withIntermediateDirectories: true)
        #expect(Git.runCapture(git, ["init", "-q", "-b", "main"], in: root).ok)
        #expect(Git.runCapture(git, ["config", "user.name", "Alice"], in: root).ok)
        #expect(Git.runCapture(git, ["config", "user.email", "alice@example.invalid"], in: root).ok)
        try "first\n".write(toFile: root + "/code.txt", atomically: true, encoding: .utf8)
        #expect(Git.runCapture(git, ["add", "code.txt"], in: root).ok)
        #expect(Git.runCapture(git, ["commit", "-q", "-m", "First commit"], in: root).ok)
        try "first\nsecond\n".write(toFile: root + "/code.txt", atomically: true, encoding: .utf8)
        #expect(Git.runCapture(git, ["add", "code.txt"], in: root).ok)
        #expect(Git.runCapture(git, ["commit", "-q", "-m", "Second commit"], in: root).ok)
        return (root, git)
    }

    @Test func refBadgesAllBranchesAndCommitActionsWork() async throws {
        let (root, git) = try makeRepo()
        defer { try? FileManager.default.removeItem(atPath: root) }

        #expect(Git.runCapture(git, ["checkout", "-q", "-b", "side"], in: root).ok)
        try "side work\n".write(toFile: root + "/side.txt", atomically: true, encoding: .utf8)
        #expect(Git.runCapture(git, ["add", "side.txt"], in: root).ok)
        #expect(Git.runCapture(git, ["commit", "-q", "-m", "Side commit"], in: root).ok)
        #expect(Git.runCapture(git, ["checkout", "-q", "main"], in: root).ok)

        let workspace = Workspace(initialLocation: root, home: root,
                                  lister: { _ in [] }, directoryCheck: { _ in true }, volumes: { [] },
                                  watcher: { _ in DummyLogWatcher() })
        workspace.gitRepositories[root] = KnownRepository(GitRepoStatus(), checked: Date())
        let log = GitLog(workspace: workspace, path: root)
        func settle() async throws {
            for _ in 0 ..< 300 where log.isBusy {
                try await Task.sleep(for: .milliseconds(10))
            }
        }
        try await settle()

        #expect(log.commits.count == 2)
        #expect(log.commits[0].refs.contains { $0.contains("main") })
        #expect(log.availableRefs.contains("side"))

        log.perform(.setAllBranches(true))
        try await settle()
        #expect(log.commits.count == 3)
        #expect(log.commits.contains { $0.subject == "Side commit" })

        let mainCommits = try #require(Git.log(of: root, ref: "main", git: git))
        let (newer, older) = (mainCommits[0].hash, mainCommits[1].hash)
        log.perform(.compareTwoCommits(older: older, newer: newer))
        try await settle()
        #expect(log.diffText?.contains("+second") == true)

        log.perform(.createTag(name: "v1.0", commit: older, message: nil))
        try await settle()
        #expect(log.availableRefs.contains("v1.0"))

        log.perform(.createBranch(name: "from-first", commit: older, switchTo: false))
        try await settle()
        #expect(log.availableRefs.contains("from-first"))

        log.perform(.setAllBranches(false))
        try await settle()
        log.perform(.revertCommit(newer))
        try await settle()
        #expect(try String(contentsOfFile: root + "/code.txt", encoding: .utf8) == "first\n")

        log.perform(.resetBranch(commit: newer, mode: .hard))
        try await settle()
        #expect(try String(contentsOfFile: root + "/code.txt", encoding: .utf8) == "first\nsecond\n")
    }

    @Test func gitBlameParsesPorcelainLineByLine() throws {
        let (root, git) = try makeRepo()
        defer { try? FileManager.default.removeItem(atPath: root) }

        let blame = try #require(Git.blame(of: "code.txt", in: root, git: git))
        #expect(blame.count == 2)
        #expect(blame[0].lineNumber == 1)
        #expect(blame[0].author == "Alice")
        #expect(blame[0].content == "first")
        #expect(blame[0].summary == "First commit")
        #expect(blame[1].lineNumber == 2)
        #expect(blame[1].content == "second")
        #expect(blame[1].summary == "Second commit")
    }
}

private final class DummyLogWatcher: FolderWatching, @unchecked Sendable {
    func watch(_: Set<String>) {}
    func stop() {}
}
