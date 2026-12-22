import BlitterCore
@testable import BlitterGit
@testable import BlitterModel
import Foundation
import Testing

/// Git GM3 tests (#157): Stash Save (with message & `-u`), Stash List, Stash Diff,
/// Apply, Pop, and Drop on a real repository.
@MainActor
struct GitStashTests {
    private func makeRepo() throws -> (root: String, git: String) {
        let git = try #require(Git.executable)
        let root = FileManager.default.temporaryDirectory.path + "/BlitterGM3-" + UUID().uuidString
        try FileManager.default.createDirectory(atPath: root, withIntermediateDirectories: true)
        #expect(Git.runCapture(git, ["init", "-q", "-b", "main"], in: root).ok)
        #expect(Git.runCapture(git, ["config", "user.name", "Test"], in: root).ok)
        #expect(Git.runCapture(git, ["config", "user.email", "test@example.invalid"], in: root).ok)
        try "base\n".write(toFile: root + "/file.txt", atomically: true, encoding: .utf8)
        #expect(Git.runCapture(git, ["add", "file.txt"], in: root).ok)
        #expect(Git.runCapture(git, ["commit", "-q", "-m", "initial"], in: root).ok)
        return (root, git)
    }

    @Test func stashSaveListDiffApplyDropAndPopWorkThroughGitStasher() async throws {
        let (root, _) = try makeRepo()
        defer { try? FileManager.default.removeItem(atPath: root) }

        let workspace = Workspace(initialLocation: root, home: root,
                                  lister: { _ in [] }, directoryCheck: { _ in true }, volumes: { [] },
                                  watcher: { _ in DummyStashWatcher() })
        workspace.gitRepositories[root] = KnownRepository(GitRepoStatus(), checked: Date())
        let stasher = GitStasher(workspace: workspace, path: root)
        func settle() async throws {
            for _ in 0 ..< 300 where stasher.isBusy {
                try await Task.sleep(for: .milliseconds(10))
            }
        }
        try await settle()
        #expect(stasher.entries.isEmpty)

        // Modify tracked file and create an untracked file, then stash with -u.
        try "stashed edit\n".write(toFile: root + "/file.txt", atomically: true, encoding: .utf8)
        try "untracked content\n".write(toFile: root + "/extra.txt", atomically: true, encoding: .utf8)
        stasher.perform(.save(message: "wip feature", includeUntracked: true))
        try await settle()
        #expect(stasher.entries.count == 1)
        #expect(stasher.entries[0].ref == "stash@{0}")
        #expect(stasher.entries[0].message.contains("wip feature"))
        #expect(try String(contentsOfFile: root + "/file.txt", encoding: .utf8) == "base\n")
        #expect(!FileManager.default.fileExists(atPath: root + "/extra.txt"))

        // Selecting stash@{0} loads its unified diff.
        stasher.perform(.select("stash@{0}"))
        try await settle()
        #expect(stasher.diffText?.contains("+stashed edit") == true)

        // Apply restores files while keeping stash@{0}.
        stasher.perform(.apply("stash@{0}"))
        try await settle()
        #expect(stasher.entries.count == 1)
        #expect(try String(contentsOfFile: root + "/file.txt", encoding: .utf8) == "stashed edit\n")
        #expect(FileManager.default.fileExists(atPath: root + "/extra.txt"))

        // Drop removes stash@{0}.
        stasher.perform(.drop("stash@{0}"))
        try await settle()
        #expect(stasher.entries.isEmpty)

        // Save again and Pop restores & removes it in one step.
        stasher.perform(.save(message: "second wip", includeUntracked: true))
        try await settle()
        #expect(stasher.entries.count == 1)

        stasher.perform(.pop("stash@{0}"))
        try await settle()
        #expect(stasher.entries.isEmpty)
        #expect(try String(contentsOfFile: root + "/file.txt", encoding: .utf8) == "stashed edit\n")
    }
}

private final class DummyStashWatcher: FolderWatching, @unchecked Sendable {
    func watch(_: Set<String>) {}
    func stop() {}
}
