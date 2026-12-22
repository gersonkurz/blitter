import AppKit
import BlitterCore
import BlitterGit

/// Input actions, Amend toggle, inline diff selection, and Revert confirmation for `GitCommitWindowController`.
extension GitCommitWindowController {
    func textDidChange(_: Notification) {
        renderButtons()
    }

    func tableViewSelectionDidChange(_: Notification) {
        let row = filesTable.selectedRow
        let path = (row >= 0 && row < renderedFiles.count) ? renderedFiles[row].path : nil
        committer.perform(.selectFile(path))
        renderButtons()
    }

    func selectedFilePaths() -> [String] {
        filesTable.selectedRowIndexes.filter { $0 < renderedFiles.count }.map { renderedFiles[$0].path }
    }

    @objc func amendToggled(_: Any?) {
        let enabled = amendCheckbox.state == .on
        committer.perform(.setAmend(enabled))
        if enabled, messageView.string.trimmingCharacters(in: .whitespacesAndNewlines).isEmpty,
           let last = committer.recentMessages.first
        {
            messageView.string = last
        }
        renderButtons()
    }

    @objc func revertSelected(_: Any?) {
        let paths = selectedFilePaths()
        guard !paths.isEmpty, confirmRevert(paths) else { return }
        committer.perform(.revert(paths))
    }

    private func confirmRevert(_ paths: [String]) -> Bool {
        if let handler = Self.confirmRevertHandler {
            return handler(paths)
        }
        let alert = NSAlert()
        alert.alertStyle = .warning
        alert.messageText = paths.count == 1
            ? "Revert changes in “\((paths[0] as NSString).lastPathComponent)”?"
            : "Revert changes in \(paths.count) selected files?"
        alert.informativeText = "Tracked files will be restored to HEAD; untracked files will be moved to Trash."
        alert.addButton(withTitle: "Revert")
        alert.addButton(withTitle: "Cancel")
        return alert.runModal() == .alertFirstButtonReturn
    }

    @objc func checkAll(_: Any?) { committer.perform(.checkAll(true)) }
    @objc func uncheckAll(_: Any?) { committer.perform(.checkAll(false)) }

    @objc func checkboxClicked(_ sender: NSButton) {
        guard sender.tag >= 0, sender.tag < renderedFiles.count else { return }
        committer.perform(.check([renderedFiles[sender.tag].path], sender.state == .on))
    }

    /// Space: checks the selected files, or unchecks them if all of them are checked.
    func toggleSelected() {
        let paths = selectedFilePaths()
        let allChecked = paths.allSatisfy(committer.checked.contains)
        committer.perform(.check(paths, !allChecked))
    }

    @objc func recentChosen(_: Any?) {
        guard let index = recentMenu.selectedItem?.tag, index >= 0, index < renderedMessages.count else { return }
        messageView.string = renderedMessages[index]
        renderButtons()
    }

    @objc func commit(_: Any?) { submit(push: false) }
    @objc func commitAndPush(_: Any?) { submit(push: true) }

    private func submit(push: Bool) {
        submitted = messageView.string
        committer.perform(.commit(message: messageView.string, push: push))
    }

    @objc func cancelRunning(_: Any?) { committer.perform(.cancel) }
    @objc func compareClicked(_: Any?) { compare(row: filesTable.clickedRow) }

    func compare(row: Int) {
        guard row >= 0, row < renderedFiles.count else { return }
        committer.perform(.compare(renderedFiles[row].path))
    }
}
