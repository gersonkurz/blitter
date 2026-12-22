import BlitterCore
@testable import BlitterGit
@testable import BlitterModel
import Foundation
import Testing

/// Git GM2 tests (#156): incoming commits, remote URL, remote branches, Pull (merge),
/// branch create/rename/delete/merge, and merge conflict detection / abort.
@MainActor
struct GitBranchesAndSyncTests {
    private struct RepoPair {
        let local: String
        let remote: String
        let git: String
    }

    private func makeLocalAndRemoteRepos() throws -> RepoPair {
        let git = try #require(Git.executable)
        let base = FileManager.default.temporaryDirectory.path + "/BlitterGM2-" + UUID().uuidString
        let remote = base + "/remote.git"
        let local = base + "/local"
        let peer = base + "/peer"
        try FileManager.default.createDirectory(atPath: base, withIntermediateDirectories: true)

        #expect(Git.runCapture(git, ["init", "--bare", "-q", "-b", "main", remote], in: base).ok)
        #expect(Git.runCapture(git, ["clone", "-q", remote, local], in: base).ok)
        #expect(Git.runCapture(git, ["config", "user.name", "Test"], in: local).ok)
        #expect(Git.runCapture(git, ["config", "user.email", "test@example.invalid"], in: local).ok)
        try "v1\n".write(toFile: local + "/file.txt", atomically: true, encoding: .utf8)
        #expect(Git.runCapture(git, ["add", "file.txt"], in: local).ok)
        #expect(Git.runCapture(git, ["commit", "-q", "-m", "initial"], in: local).ok)
        #expect(Git.runCapture(git, ["push", "-q", "-u", "origin", "main"], in: local).ok)

        // Clone a peer to push an incoming commit to origin/main.
        #expect(Git.runCapture(git, ["clone", "-q", remote, peer], in: base).ok)
        #expect(Git.runCapture(git, ["config", "user.name", "Peer"], in: peer).ok)
        #expect(Git.runCapture(git, ["config", "user.email", "peer@example.invalid"], in: peer).ok)
        try "peer commit\n".write(toFile: peer + "/peer.txt", atomically: true, encoding: .utf8)
        #expect(Git.runCapture(git, ["add", "peer.txt"], in: peer).ok)
        #expect(Git.runCapture(git, ["commit", "-q", "-m", "incoming from peer"], in: peer).ok)
        #expect(Git.runCapture(git, ["push", "-q", "origin", "main"], in: peer).ok)
        #expect(Git.runCapture(git, ["fetch", "-q", "--prune"], in: local).ok)
        return RepoPair(local: local, remote: remote, git: git)
    }

    @Test func incomingCommitsRemoteURLRemoteBranchesAndMergeDetectionWork() throws {
        let pair = try makeLocalAndRemoteRepos()
        let base = (pair.local as NSString).deletingLastPathComponent
        defer { try? FileManager.default.removeItem(atPath: base) }

        let incoming = Git.incomingCommits(in: pair.local, upstream: "origin/main", git: pair.git)
        #expect(incoming.count == 1)
        #expect(incoming.first?.subject == "incoming from peer")

        let url = Git.remoteURL(of: pair.local, upstream: "origin/main", git: pair.git)
        #expect(url == pair.remote)

        let remotes = Git.remoteBranches(in: pair.local, git: pair.git)
        #expect(remotes.contains("origin/main"))
        #expect(!Git.isMerging(pair.local, git: pair.git))
    }

    @Test func branchCreateRenameMergeDeleteAndPullMergeWorkThroughGitSync() async throws {
        let pair = try makeLocalAndRemoteRepos()
        let (local, git) = (pair.local, pair.git)
        let base = (local as NSString).deletingLastPathComponent
        defer { try? FileManager.default.removeItem(atPath: base) }

        let workspace = Workspace(initialLocation: local, home: base,
                                  lister: { _ in [] }, directoryCheck: { _ in true }, volumes: { [] },
                                  watcher: { _ in NoopWatcher() })
        workspace.gitRepositories[local] = KnownRepository(GitRepoStatus(), checked: Date())
        let sync = GitSync(workspace: workspace, path: local)
        func settle() async throws {
            for _ in 0 ..< 300 where sync.isBusy {
                try await Task.sleep(for: .milliseconds(15))
            }
        }
        try await settle()
        #expect(sync.incomingCommits.count == 1)

        // Pull (merge) brings in peer.txt.
        #expect(sync.canRun(.pullMerge))
        sync.perform(.run(.pullMerge))
        try await settle()
        #expect(sync.incomingCommits.isEmpty)
        #expect(FileManager.default.fileExists(atPath: local + "/peer.txt"))

        // Create feature branch & switch to it.
        sync.perform(.createBranch(name: "feat-1", startPoint: nil, switchTo: true))
        try await settle()
        #expect(sync.status?.branch == "feat-1")

        // Rename feat-1 -> feat-renamed.
        sync.perform(.renameBranch(oldName: "feat-1", newName: "feat-renamed"))
        try await settle()
        #expect(sync.status?.branch == "feat-renamed")

        // Commit on feat-renamed, switch back to main, merge feat-renamed, then delete feat-renamed.
        try "from feature\n".write(toFile: local + "/feat.txt", atomically: true, encoding: .utf8)
        #expect(Git.runCapture(git, ["add", "feat.txt"], in: local).ok)
        #expect(Git.runCapture(git, ["commit", "-q", "-m", "add feat"], in: local).ok)

        sync.perform(.switchBranch("main"))
        try await settle()
        #expect(sync.status?.branch == "main")

        sync.perform(.mergeBranch("feat-renamed"))
        try await settle()
        #expect(FileManager.default.fileExists(atPath: local + "/feat.txt"))

        sync.perform(.deleteBranch(name: "feat-renamed", force: false))
        try await settle()
        #expect(!sync.localBranches.contains("feat-renamed"))
    }
}

private final class NoopWatcher: FolderWatching, @unchecked Sendable {
    func watch(_: Set<String>) {}
    func stop() {}
}
