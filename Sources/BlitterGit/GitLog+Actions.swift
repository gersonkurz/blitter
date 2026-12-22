import BlitterCore
import BlitterModel
import Foundation

/// Power Git Log commit actions (#158): create branch/tag at commit, revert commit,
/// reset branch (soft/mixed/hard), and compare two commits inline.
extension GitLog {
    func runCherryPick(_ hashes: [String]) {
        guard let root, !hashes.isEmpty else { return }
        problem = nil
        notice = "Cherry-picking \(hashes.count) commit\(hashes.count == 1 ? "" : "s")…"
        onChange?()
        let access = access
        run("cherry-pick") { _ in
            access.cherryPick(root, hashes)
        } then: { [weak self] result in
            guard let self else { return }
            if result.ok {
                problem = nil
                notice = "Cherry-picked \(hashes.count) commit\(hashes.count == 1 ? "" : "s")."
                load()
            } else {
                notice = nil
                problem = result.output.isEmpty ? "Cherry-pick failed." : "Cherry-pick failed: \(result.output)"
            }
        }
    }

    func runCreateBranch(name: String, at hash: String, switchTo: Bool) {
        runCommitAction(pending: "Creating branch \(name)…",
                        done: "Created branch \(name).",
                        failurePrefix: "Create branch failed")
        { access, root in
            access.createBranch(root, name, hash, switchTo)
        }
    }

    func runCreateTag(name: String, at hash: String, message: String?) {
        runCommitAction(pending: "Creating tag \(name)…",
                        done: "Created tag \(name).",
                        failurePrefix: "Create tag failed")
        { access, root in
            access.createTag(root, name, hash, message)
        }
    }

    func runRevertCommit(_ hash: String) {
        runCommitAction(pending: "Reverting \(hash.prefix(8))…",
                        done: "Reverted \(hash.prefix(8)).",
                        failurePrefix: "Revert failed")
        { access, root in
            access.revertCommit(root, hash)
        }
    }

    func runResetBranch(to hash: String, mode: GitResetMode) {
        runCommitAction(pending: "Resetting (\(mode.rawValue)) to \(hash.prefix(8))…",
                        done: "Reset (\(mode.rawValue)) to \(hash.prefix(8)).",
                        failurePrefix: "Reset failed")
        { access, root in
            access.resetBranch(root, hash, mode)
        }
    }

    func runCompareTwoCommits(older: String, newer: String) {
        guard let root else { return }
        problem = nil
        notice = "Comparing \(older.prefix(8))…\(newer.prefix(8))…"
        onChange?()
        let access = access
        run("diff") { cancelled in
            access.diffCommits(root, older, newer, cancelled)
        } then: { [weak self] text in
            guard let self else { return }
            if let text {
                diffText = text.isEmpty ? "No differences between \(older.prefix(8)) and \(newer.prefix(8))." : text
                notice = "Showing diff \(older.prefix(8)) → \(newer.prefix(8))."
            } else {
                notice = nil
                problem = "Could not diff \(older.prefix(8)) and \(newer.prefix(8))."
            }
        }
    }

    private func runCommitAction(
        pending: String,
        done: String,
        failurePrefix: String,
        action: @escaping @Sendable (GitHistoryAccess, String) -> (ok: Bool, output: String)
    ) {
        guard let root else { return }
        problem = nil
        notice = pending
        onChange?()
        let access = access
        run("commit-action") { _ in
            action(access, root)
        } then: { [weak self] result in
            guard let self else { return }
            if result.ok {
                problem = nil
                notice = done
                workspace.perform(.refresh(.left))
                workspace.perform(.refresh(.right))
                load()
            } else {
                notice = nil
                problem = result.output.isEmpty ? "\(failurePrefix)." : "\(failurePrefix): \(result.output)"
            }
        }
    }
}
