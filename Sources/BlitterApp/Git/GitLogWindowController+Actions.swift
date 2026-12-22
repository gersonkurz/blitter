import AppKit
import BlitterCore
import BlitterGit

/// Zoom, multi-select commit ordering, ref badges, and commit context actions for `GitLogWindowController` (#158).
extension GitLogWindowController {
    func installZoomMonitor() {
        scrollMonitor = NSEvent.addLocalMonitorForEvents(matching: .scrollWheel) { [weak self] event in
            guard let self, event.window === window, event.modifierFlags.contains(.control),
                  abs(event.scrollingDeltaY) > 0.1
            else {
                return event
            }
            adjustZoom(delta: event.scrollingDeltaY > 0 ? 1 : -1)
            return nil
        }
    }

    func adjustZoom(delta: CGFloat) {
        let next = min(max(fontSize + delta, 9), 22)
        guard next != fontSize else { return }
        fontSize = next
        let rowHeight = ceil(fontSize * 1.65)
        commitsTable.rowHeight = rowHeight
        changesTable.rowHeight = rowHeight
        messageView.font = .monospacedSystemFont(ofSize: fontSize, weight: .regular)
        commitsTable.reloadData()
        changesTable.reloadData()
    }

    /// Formats a commit subject prefixed with colored `[branch]` / `[tag]` badges (#158).
    func formattedSubject(for commit: GitCommit) -> NSAttributedString {
        let baseFont = NSFont.systemFont(ofSize: fontSize)
        let badgeFont = NSFont.systemFont(ofSize: max(9, fontSize - 1), weight: .semibold)
        let result = NSMutableAttributedString()
        for ref in commit.refs {
            let color: NSColor = if ref.hasPrefix("tag:") {
                .systemOrange
            } else if ref.contains("HEAD ->") {
                .systemGreen
            } else {
                .systemBlue
            }
            let badge = NSAttributedString(string: "[\(ref)] ", attributes: [
                .font: badgeFont,
                .foregroundColor: color,
            ])
            result.append(badge)
        }
        result.append(NSAttributedString(string: commit.subject, attributes: [
            .font: baseFont,
            .foregroundColor: NSColor.labelColor,
        ]))
        return result
    }

    /// Selected commit hashes ordered oldest-first according to git log history so multi-commit
    /// cherry-picks and two-commit diffs order parent/older commits before newer ones.
    func selectedCommitHashes() -> [String] {
        let rows = commitsTable.selectedRowIndexes.filter { $0 >= 0 && $0 < renderedCommits.count }
        let selectedHashes: [String] = if !rows.isEmpty {
            rows.map { renderedCommits[$0].hash }
        } else if let selected = log.selected {
            [selected.hash]
        } else {
            []
        }
        guard selectedHashes.count > 1 else {
            return selectedHashes
        }
        let order = Dictionary(uniqueKeysWithValues: log.commits.enumerated().map { ($1.hash, $0) })
        return selectedHashes.sorted { (order[$0] ?? -1) > (order[$1] ?? -1) }
    }

    private func targetCommit() -> GitCommit? {
        let row = commitsTable.clickedRow
        if row >= 0, row < renderedCommits.count {
            return renderedCommits[row]
        }
        return log.selected
    }

    func makeCommitsContextMenu() -> NSMenu {
        let menu = NSMenu(title: "Commit")
        let items: [(String, Selector?)] = [
            ("Compare Two Selected Commits", #selector(compareTwoCommitsAction(_:))),
            ("Compare Commit", #selector(compareCommitContextAction(_:))),
            ("Cherry-Pick", #selector(cherryPickContextAction(_:))),
            ("-", nil),
            ("Create Branch Here…", #selector(createBranchAtCommitAction(_:))),
            ("Create Tag Here…", #selector(createTagAtCommitAction(_:))),
            ("Revert Commit…", #selector(revertCommitAction(_:))),
            ("Reset Branch Here…", #selector(resetBranchToCommitAction(_:))),
            ("-", nil),
            ("Copy Commit Hash", #selector(copyCommitHashAction(_:))),
            ("Copy Commit Message", #selector(copyCommitMessageAction(_:))),
        ]
        for (title, action) in items {
            if let action {
                let item = menu.addItem(withTitle: title, action: action, keyEquivalent: "")
                item.target = self
            } else {
                menu.addItem(.separator())
            }
        }
        return menu
    }

    @objc func allBranchesToggled(_: Any?) {
        log.perform(.setAllBranches(allBranchesCheck.state == .on))
    }

    @objc func refSelectionChanged(_: Any?) {
        let idx = refPopup.indexOfSelectedItem
        log.perform(.setRef(idx > 0 ? refPopup.titleOfSelectedItem : nil))
    }

    @objc private func compareTwoCommitsAction(_: Any?) {
        let hashes = selectedCommitHashes()
        guard hashes.count == 2 else { return }
        log.perform(.compareTwoCommits(older: hashes[0], newer: hashes[1]))
    }

    @objc private func compareCommitContextAction(_: Any?) { log.perform(.compareCommit) }

    @objc private func cherryPickContextAction(_: Any?) {
        let hashes = selectedCommitHashes()
        guard !hashes.isEmpty else { return }
        log.perform(.cherryPick(hashes))
    }

    @objc private func createBranchAtCommitAction(_: Any?) {
        guard let commit = targetCommit() else { return }
        let alert = NSAlert()
        alert.messageText = "Create Branch at \(commit.hash.prefix(8))"
        alert.informativeText = "Enter the new branch name:"
        let input = NSTextField(frame: NSRect(x: 0, y: 0, width: 260, height: 24))
        alert.accessoryView = input
        alert.addButton(withTitle: "Create & Switch")
        alert.addButton(withTitle: "Create Only")
        alert.addButton(withTitle: "Cancel")
        let response = alert.runModal()
        let name = input.stringValue.trimmingCharacters(in: .whitespacesAndNewlines)
        guard !name.isEmpty else { return }
        if response == .alertFirstButtonReturn {
            log.perform(.createBranch(name: name, commit: commit.hash, switchTo: true))
        } else if response == .alertSecondButtonReturn {
            log.perform(.createBranch(name: name, commit: commit.hash, switchTo: false))
        }
    }

    @objc private func createTagAtCommitAction(_: Any?) {
        guard let commit = targetCommit() else { return }
        let alert = NSAlert()
        alert.messageText = "Create Tag at \(commit.hash.prefix(8))"
        alert.informativeText = "Enter the tag name (e.g. v0.7.0):"
        let input = NSTextField(frame: NSRect(x: 0, y: 0, width: 260, height: 24))
        alert.accessoryView = input
        alert.addButton(withTitle: "Create Tag")
        alert.addButton(withTitle: "Cancel")
        guard alert.runModal() == .alertFirstButtonReturn else { return }
        let name = input.stringValue.trimmingCharacters(in: .whitespacesAndNewlines)
        guard !name.isEmpty else { return }
        log.perform(.createTag(name: name, commit: commit.hash, message: nil))
    }

    @objc private func revertCommitAction(_: Any?) {
        guard let commit = targetCommit() else { return }
        let alert = NSAlert()
        alert.alertStyle = .warning
        alert.messageText = "Revert commit \(commit.hash.prefix(8))?"
        alert.informativeText = "Creates a new commit undoing “\(commit.subject)”."
        alert.addButton(withTitle: "Revert")
        alert.addButton(withTitle: "Cancel")
        guard alert.runModal() == .alertFirstButtonReturn else { return }
        log.perform(.revertCommit(commit.hash))
    }

    @objc private func resetBranchToCommitAction(_: Any?) {
        guard let commit = targetCommit() else { return }
        let alert = NSAlert()
        alert.alertStyle = .warning
        alert.messageText = "Reset current branch to \(commit.hash.prefix(8))?"
        alert.informativeText = "“\(commit.subject)”"
        alert.addButton(withTitle: "Mixed (keep edits)")
        alert.addButton(withTitle: "Soft (keep staged)")
        alert.addButton(withTitle: "Hard (discard edits)")
        alert.addButton(withTitle: "Cancel")
        switch alert.runModal() {
        case .alertFirstButtonReturn: log.perform(.resetBranch(commit: commit.hash, mode: .mixed))
        case .alertSecondButtonReturn: log.perform(.resetBranch(commit: commit.hash, mode: .soft))
        case .alertThirdButtonReturn: log.perform(.resetBranch(commit: commit.hash, mode: .hard))
        default: break
        }
    }

    @objc private func copyCommitHashAction(_: Any?) {
        guard let commit = targetCommit() else { return }
        NSPasteboard.general.clearContents()
        NSPasteboard.general.setString(commit.hash, forType: .string)
    }

    @objc private func copyCommitMessageAction(_: Any?) {
        guard let commit = targetCommit() else { return }
        let text = (log.selected?.hash == commit.hash ? log.message : nil) ?? commit.subject
        NSPasteboard.general.clearContents()
        NSPasteboard.general.setString(text, forType: .string)
    }
}
