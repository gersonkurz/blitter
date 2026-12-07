@testable import BlitterCore
@testable import BlitterGit
@testable import BlitterModel
import Foundation
import Synchronization
import Testing

private final class LogFilterTestWatcher: FolderWatching {
    func watch(_: Set<String>) {}
}

@MainActor
struct GitLogFilterAndSyncTests {
    private func date(_ iso: String) -> Date {
        let formatter = DateFormatter()
        formatter.locale = Locale(identifier: "en_US_POSIX")
        formatter.dateFormat = "yyyy-MM-dd"
        return formatter.date(from: iso) ?? Date(timeIntervalSince1970: 0)
    }

    @Test func smartLogFilterSupportsPhrasesNegationFieldsAndDates() {
        let first = GitCommit(hash: "abc1234567", parent: nil, author: "Alice Smith",
                              date: date("2026-11-10"), subject: "Fix build pipeline")
        let second = GitCommit(hash: "def8901234", parent: "abc1234567", author: "Bob Jones",
                               date: date("2026-12-05"), subject: "Merge feature branch")

        #expect(GitLogFilter.matches(first, query: "\"build pipeline\""))
        #expect(!GitLogFilter.matches(second, query: "\"build pipeline\""))
        #expect(GitLogFilter.matches(first, query: "-merge"))
        #expect(!GitLogFilter.matches(second, query: "-merge"))
        #expect(GitLogFilter.matches(first, query: "author:alice msg:fix"))
        #expect(!GitLogFilter.matches(second, query: "author:alice"))
        #expect(GitLogFilter.matches(second, query: "hash:def89"))
        #expect(GitLogFilter.matches(second, query: "date>=2026-12-01"))
        #expect(!GitLogFilter.matches(first, query: "date>=2026-12-01"))
        #expect(GitLogFilter.matches(first, query: "date<01.12.2026"))
    }

    @Test func gitLogSortingAndCherryPickWork() async throws {
        let commits = [
            GitCommit(hash: "b2", parent: "a1", author: "Zoe", date: date("2026-12-02"), subject: "Beta"),
            GitCommit(hash: "a1", parent: nil, author: "Adam", date: date("2026-12-01"), subject: "Alpha"),
        ]
        let picked = Mutex<[String]>([])
        let access = GitHistoryAccess(
            log: { _, _, _ in commits },
            changes: { _, _, _ in [] },
            contents: { _, _, _, _ in nil },
            message: { _, _, _ in "" },
            cherryPick: { _, hashes in
                picked.withLock { $0 = hashes }
                return (true, "")
            }
        )
        let workspace = Workspace(initialLocation: "/", home: "/", lister: { _ in [] },
                                  directoryCheck: { _ in false }, volumes: { [] },
                                  watcher: { _ in LogFilterTestWatcher() })
        workspace.gitRepositories["/repo"] = KnownRepository(GitRepoStatus(), checked: Date())
        let log = GitLog(workspace: workspace, path: "/repo", access: access)
        for _ in 0 ..< 200 where log.isBusy {
            try await Task.sleep(for: .milliseconds(10))
        }
        #expect(log.shown.map(\.hash) == ["b2", "a1"])

        log.perform(.sort(.author, ascending: true))
        for _ in 0 ..< 200 where log.isBusy {
            try await Task.sleep(for: .milliseconds(10))
        }
        #expect(log.shown.map(\.author) == ["Adam", "Zoe"])

        log.perform(.cherryPick(["b2"]))
        for _ in 0 ..< 200 where log.isBusy {
            try await Task.sleep(for: .milliseconds(10))
        }
        #expect(picked.withLock { $0 } == ["b2"])
    }

    @Test func gitSyncListsBranchesOutgoingCommitsAndSwitchesBranch() async throws {
        let remote = try GitTestRemote()
        try remote.run(["checkout", "-b", "feature"], in: remote.path("a"))
        try remote.commit("feat.txt", "feature work", in: "a")

        let workspace = Workspace(initialLocation: "/", home: "/", lister: { _ in [] },
                                  directoryCheck: { _ in false }, volumes: { [] },
                                  watcher: { _ in LogFilterTestWatcher() })
        workspace.gitRepositories[remote.path("a")] = KnownRepository(GitRepoStatus(), checked: Date())
        let sync = GitSync(workspace: workspace, path: remote.path("a"), access: .real)
        for _ in 0 ..< 500 where sync.isBusy {
            try await Task.sleep(for: .milliseconds(10))
        }
        #expect(sync.localBranches.contains("main"))
        #expect(sync.localBranches.contains("feature"))
        #expect(sync.outgoingCommits.count == 1)

        sync.perform(.switchBranch("main"))
        for _ in 0 ..< 500 where sync.isBusy {
            try await Task.sleep(for: .milliseconds(10))
        }
        #expect(sync.status?.branch == "main")
    }
}
