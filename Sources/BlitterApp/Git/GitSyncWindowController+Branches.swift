import AppKit
import BlitterCore
import BlitterGit

/// Branch/Merge management UI and Outgoing/Incoming commit table rendering for `GitSyncWindowController` (#156).
extension GitSyncWindowController {
    func renderBranches(current: String?) {
        let locals = sync.localBranches
        let remotes = sync.remoteBranches
        let hasAny = !locals.isEmpty || !remotes.isEmpty
        branchPopup.isHidden = !hasAny
        switchBranchButton.isHidden = !hasAny

        let changed = locals != renderedLocalBranches || remotes != renderedRemoteBranches
        if changed {
            renderedLocalBranches = locals
            renderedRemoteBranches = remotes
            branchPopup.removeAllItems()
            branchPopup.addItems(withTitles: locals)
            if !locals.isEmpty, !remotes.isEmpty {
                branchPopup.menu?.addItem(.separator())
            }
            for remote in remotes {
                branchPopup.addItem(withTitle: remote)
            }
        }
        if changed || current != renderedCurrentBranch {
            renderedCurrentBranch = current
            if let current, locals.contains(current) {
                branchPopup.selectItem(withTitle: current)
            }
        }
        updateBranchControls(current: current)
    }

    func updateBranchControls(current: String?) {
        let idle = !sync.isBusy && !sync.hasConflictState
        let selected = branchPopup.titleOfSelectedItem
        let hasBranches = !sync.localBranches.isEmpty || !sync.remoteBranches.isEmpty
        let isLocal = selected.map { sync.localBranches.contains($0) } ?? false

        branchPopup.isEnabled = idle && hasBranches
        switchBranchButton.isEnabled = idle && selected != nil && selected != current
        newBranchButton.isEnabled = idle && sync.root != nil
        renameBranchButton.isEnabled = idle && isLocal
        deleteBranchButton.isEnabled = idle && isLocal && selected != current
        mergeBranchButton.isEnabled = idle && selected != nil && selected != current
    }

    func renderCommits() {
        let outCount = sync.outgoingCommits.count
        outgoingHeader.stringValue = outCount == 0 ? "Outgoing commits (none)" : "Outgoing commits (\(outCount))"
        if sync.outgoingCommits != renderedOutgoing {
            renderedOutgoing = sync.outgoingCommits
            outgoingTable.reloadData()
        }
        let inCount = sync.incomingCommits.count
        incomingHeader.stringValue = inCount == 0 ? "Incoming commits (none)" : "Incoming commits (\(inCount))"
        if sync.incomingCommits != renderedIncoming {
            renderedIncoming = sync.incomingCommits
            incomingTable.reloadData()
        }
    }

    // MARK: Actions

    @objc func runOperation(_ sender: NSButton) {
        guard let name = sender.identifier?.rawValue, let operation = GitSync.Operation(rawValue: name) else {
            return
        }
        sync.perform(.run(operation))
    }

    @objc func branchSelectionChanged(_: Any?) {
        updateBranchControls(current: sync.status?.branch)
    }

    @objc func switchBranchClicked(_: Any?) {
        guard let branch = branchPopup.titleOfSelectedItem, !branch.isEmpty else { return }
        sync.perform(.switchBranch(branch))
    }

    @objc func newBranchClicked(_: Any?) {
        let alert = NSAlert()
        alert.messageText = "Create New Branch"
        alert.informativeText = "Enter a name for the new branch (created from HEAD and switched to):"
        let input = NSTextField(frame: NSRect(x: 0, y: 0, width: 260, height: 24))
        input.placeholderString = "feature/my-branch"
        alert.accessoryView = input
        alert.addButton(withTitle: "Create & Switch")
        alert.addButton(withTitle: "Cancel")
        guard alert.runModal() == .alertFirstButtonReturn else { return }
        let name = input.stringValue.trimmingCharacters(in: .whitespacesAndNewlines)
        guard !name.isEmpty else { return }
        sync.perform(.createBranch(name: name, startPoint: nil, switchTo: true))
    }

    @objc func renameBranchClicked(_: Any?) {
        guard let oldName = branchPopup.titleOfSelectedItem, sync.localBranches.contains(oldName) else { return }
        let alert = NSAlert()
        alert.messageText = "Rename Branch “\(oldName)”"
        alert.informativeText = "Enter the new branch name:"
        let input = NSTextField(frame: NSRect(x: 0, y: 0, width: 260, height: 24))
        input.stringValue = oldName
        alert.accessoryView = input
        alert.addButton(withTitle: "Rename")
        alert.addButton(withTitle: "Cancel")
        guard alert.runModal() == .alertFirstButtonReturn else { return }
        let newName = input.stringValue.trimmingCharacters(in: .whitespacesAndNewlines)
        guard !newName.isEmpty, newName != oldName else { return }
        sync.perform(.renameBranch(oldName: oldName, newName: newName))
    }

    @objc func deleteBranchClicked(_: Any?) {
        guard let target = branchPopup.titleOfSelectedItem,
              sync.localBranches.contains(target), target != sync.status?.branch
        else { return }
        let alert = NSAlert()
        alert.alertStyle = .warning
        alert.messageText = "Delete Branch “\(target)”?"
        alert.informativeText = "Choose Delete (-d) for merged branches, or Force Delete (-D) if unmerged."
        alert.addButton(withTitle: "Delete")
        alert.addButton(withTitle: "Force Delete")
        alert.addButton(withTitle: "Cancel")
        let response = alert.runModal()
        if response == .alertFirstButtonReturn {
            sync.perform(.deleteBranch(name: target, force: false))
        } else if response == .alertSecondButtonReturn {
            sync.perform(.deleteBranch(name: target, force: true))
        }
    }

    @objc func mergeBranchClicked(_: Any?) {
        guard let source = branchPopup.titleOfSelectedItem, source != sync.status?.branch else { return }
        let current = sync.status?.branch ?? "HEAD"
        let alert = NSAlert()
        alert.messageText = "Merge “\(source)” into “\(current)”?"
        alert.informativeText = "If merge conflicts occur, you can abort the merge or finish it in Terminal."
        alert.addButton(withTitle: "Merge")
        alert.addButton(withTitle: "Cancel")
        guard alert.runModal() == .alertFirstButtonReturn else { return }
        sync.perform(.mergeBranch(source))
    }

    @objc func cancelRunning(_: Any?) { sync.perform(.cancel) }
    @objc func openTerminal(_: Any?) { sync.perform(.openTerminal) }
}

extension GitSyncWindowController: NSTableViewDataSource, NSTableViewDelegate {
    func numberOfRows(in tableView: NSTableView) -> Int {
        tableView === incomingTable ? renderedIncoming.count : renderedOutgoing.count
    }

    func tableView(_ tableView: NSTableView, viewFor tableColumn: NSTableColumn?, row: Int) -> NSView? {
        let list = tableView === incomingTable ? renderedIncoming : renderedOutgoing
        guard let column = tableColumn, row < list.count else { return nil }
        let commit = list[row]
        let label = (tableView.makeView(withIdentifier: column.identifier, owner: self) as? NSTextField)
            ?? NSTextField(labelWithString: "")
        label.identifier = column.identifier
        label.lineBreakMode = .byTruncatingTail
        label.font = column.identifier.rawValue == "hash"
            ? .monospacedSystemFont(ofSize: NSFont.smallSystemFontSize, weight: .regular)
            : .systemFont(ofSize: NSFont.smallSystemFontSize)
        label.stringValue = switch column.identifier.rawValue {
        case "subject": commit.subject
        case "author": commit.author
        default: String(commit.hash.prefix(10))
        }
        return label
    }
}
