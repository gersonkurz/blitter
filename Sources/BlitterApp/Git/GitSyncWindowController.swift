import AppKit
import BlitterCore
import BlitterGit
import BlitterModel

/// The Git Sync window (#43, #156): branch & merge management, remote URL, outgoing & incoming
/// commits, Fetch, Pull (rebase), Pull (merge), Fetch & Rebase, Push, and command output.
@MainActor
final class GitSyncWindowController: NSWindowController, NSWindowDelegate {
    let sync: GitSync
    let branchLabel = NSTextField(labelWithString: "")
    let branchPopup = NSPopUpButton(frame: .zero, pullsDown: false)
    let switchBranchButton = NSButton(title: "Switch", target: nil, action: nil)
    let newBranchButton = NSButton(title: "New…", target: nil, action: nil)
    let renameBranchButton = NSButton(title: "Rename…", target: nil, action: nil)
    let deleteBranchButton = NSButton(title: "Delete…", target: nil, action: nil)
    let mergeBranchButton = NSButton(title: "Merge…", target: nil, action: nil)
    let upstreamLabel = NSTextField(labelWithString: "")
    let remoteURLLabel = NSTextField(labelWithString: "")
    let stateLabel = NSTextField(labelWithString: "")
    let fetchedLabel = NSTextField(labelWithString: "")
    let outgoingHeader = NSTextField(labelWithString: "Outgoing commits")
    let incomingHeader = NSTextField(labelWithString: "Incoming commits")
    let outgoingTable = NSTableView()
    let incomingTable = NSTableView()
    let statusLabel = NSTextField(labelWithString: "")
    let outputView = NSTextView()
    private(set) var operationButtons: [GitSync.Operation: NSButton] = [:]
    let cancelButton = NSButton(title: "Cancel", target: nil, action: nil)
    let terminalButton = NSButton(title: "Open in Terminal", target: nil, action: nil)
    /// Abort Rebase / Abort Merge and Open in Terminal, shown during a conflict.
    let conflictRow = NSStackView()
    let dateFormatter: DateFormatter
    var renderedLocalBranches: [String] = []
    var renderedRemoteBranches: [String] = []
    var renderedCurrentBranch: String?
    var renderedOutgoing: [GitCommit] = []
    var renderedIncoming: [GitCommit] = []

    /// Alias kept for existing tests referencing `rebaseRow`.
    var rebaseRow: NSStackView { conflictRow }

    init(workspace: Workspace, path: String, access: GitSyncAccess = .real) {
        sync = GitSync(workspace: workspace, path: path, access: access)
        dateFormatter = Formatting.dateFormatter(workspace.settings.dateFormat)
        let window = NSWindow(contentRect: NSRect(x: 0, y: 0, width: 880, height: 640),
                              styleMask: [.titled, .closable, .miniaturizable, .resizable], backing: .buffered,
                              defer: false)
        window.title = "Git Sync — " + ((sync.root ?? path) as NSString).lastPathComponent
        window.isReleasedWhenClosed = false
        super.init(window: window)
        window.delegate = self
        window.contentView = makeContent()
        window.center()
        sync.onChange = { [weak self] in self?.render() }
        render()
    }

    @available(*, unavailable)
    required init?(coder _: NSCoder) {
        fatalError("init(coder:) is not supported")
    }

    // MARK: Layout

    private func makeContent() -> NSView {
        let facts = makeFactsGrid()
        let operationsRow = makeOperationsRow()
        let commitsSplit = makeCommitsSplit()
        let outputScroll = makeOutputPane()
        statusLabel.lineBreakMode = .byTruncatingTail

        let stack = NSStackView(views: [facts, operationsRow, conflictRow, commitsSplit, outputScroll, statusLabel])
        stack.orientation = .vertical
        stack.alignment = .leading
        stack.spacing = 10
        stack.edgeInsets = NSEdgeInsets(top: 16, left: 16, bottom: 16, right: 16)
        commitsSplit.widthAnchor.constraint(equalTo: stack.widthAnchor, constant: -32).isActive = true
        commitsSplit.heightAnchor.constraint(greaterThanOrEqualToConstant: 140).isActive = true
        outputScroll.widthAnchor.constraint(equalTo: stack.widthAnchor, constant: -32).isActive = true
        outputScroll.heightAnchor.constraint(greaterThanOrEqualToConstant: 130).isActive = true
        return stack
    }

    private func makeFactsGrid() -> NSGridView {
        branchPopup.target = self
        branchPopup.action = #selector(branchSelectionChanged(_:))
        switchBranchButton.target = self
        switchBranchButton.action = #selector(switchBranchClicked(_:))
        newBranchButton.target = self
        newBranchButton.action = #selector(newBranchClicked(_:))
        renameBranchButton.target = self
        renameBranchButton.action = #selector(renameBranchClicked(_:))
        deleteBranchButton.target = self
        deleteBranchButton.action = #selector(deleteBranchClicked(_:))
        mergeBranchButton.target = self
        mergeBranchButton.action = #selector(mergeBranchClicked(_:))
        let branchRow = NSStackView(views: [
            branchLabel, branchPopup, switchBranchButton, newBranchButton,
            renameBranchButton, deleteBranchButton, mergeBranchButton,
        ])
        branchRow.spacing = 6
        remoteURLLabel.textColor = .secondaryLabelColor
        remoteURLLabel.lineBreakMode = .byTruncatingMiddle

        let facts = NSGridView(views: [
            [NSTextField(labelWithString: "Branch:"), branchRow],
            [NSTextField(labelWithString: "Upstream:"), upstreamLabel],
            [NSTextField(labelWithString: "Remote:"), remoteURLLabel],
            [NSTextField(labelWithString: "State:"), stateLabel],
            [NSTextField(labelWithString: "Last fetch:"), fetchedLabel],
        ])
        facts.column(at: 0).xPlacement = .trailing
        facts.rowSpacing = 4
        return facts
    }

    private func makeOperationsRow() -> NSStackView {
        for operation in GitSync.Operation.allCases {
            let button = NSButton(title: operation.title, target: self, action: #selector(runOperation(_:)))
            button.identifier = NSUserInterfaceItemIdentifier(operation.rawValue)
            operationButtons[operation] = button
        }
        cancelButton.target = self
        cancelButton.action = #selector(cancelRunning(_:))
        let row = NSStackView(views: GitSync.Operation.syncing.compactMap { operationButtons[$0] } + [cancelButton])
        row.spacing = 8
        terminalButton.target = self
        terminalButton.action = #selector(openTerminal(_:))
        for view in [operationButtons[.abortRebase], operationButtons[.abortMerge], terminalButton].compactMap(\.self) {
            conflictRow.addArrangedSubview(view)
        }
        conflictRow.spacing = 8
        return row
    }

    private func makeCommitsSplit() -> NSSplitView {
        let outBox = makeCommitPane(header: outgoingHeader, table: outgoingTable, title: "Outgoing Commit")
        let inBox = makeCommitPane(header: incomingHeader, table: incomingTable, title: "Incoming Commit")
        let split = NSSplitView()
        split.isVertical = true
        split.dividerStyle = .thin
        split.addArrangedSubview(outBox)
        split.addArrangedSubview(inBox)
        return split
    }

    private func makeCommitPane(header: NSTextField, table: NSTableView, title: String) -> NSView {
        header.font = NSFont.systemFont(ofSize: NSFont.smallSystemFontSize, weight: .semibold)
        header.textColor = .secondaryLabelColor
        for (id, colTitle, width) in [("subject", title, 220), ("author", "Author", 100), ("hash", "Hash", 72)] {
            let col = NSTableColumn(identifier: NSUserInterfaceItemIdentifier(id))
            col.title = colTitle
            col.width = CGFloat(width)
            table.addTableColumn(col)
        }
        table.rowSizeStyle = .small
        table.usesAlternatingRowBackgroundColors = true
        table.dataSource = self
        table.delegate = self
        let scroll = NSScrollView()
        scroll.documentView = table
        scroll.hasVerticalScroller = true
        scroll.borderType = .bezelBorder

        let container = NSStackView(views: [header, scroll])
        container.orientation = .vertical
        container.alignment = .leading
        container.spacing = 4
        scroll.widthAnchor.constraint(equalTo: container.widthAnchor).isActive = true
        return container
    }

    private func makeOutputPane() -> NSScrollView {
        outputView.isEditable = false
        outputView.font = .monospacedSystemFont(ofSize: NSFont.smallSystemFontSize, weight: .regular)
        outputView.textContainerInset = NSSize(width: 4, height: 4)
        outputView.autoresizingMask = [.width]
        let scroll = NSScrollView()
        scroll.documentView = outputView
        scroll.hasVerticalScroller = true
        scroll.borderType = .bezelBorder
        return scroll
    }

    // MARK: Rendering

    func render() {
        let status = sync.status
        branchLabel.stringValue = status.map { $0.branch ?? "(detached HEAD)" } ?? "…"
        upstreamLabel.stringValue = status.map { $0.upstream ?? "none" } ?? "…"
        remoteURLLabel.stringValue = sync.remoteURL ?? "none"
        stateLabel.stringValue = status.map(Self.describe) ?? "…"
        fetchedLabel.stringValue = sync.lastFetch.map(dateFormatter.string(from:)) ?? "never"

        renderBranches(current: status?.branch)
        renderCommits()

        for (operation, button) in operationButtons {
            button.isEnabled = sync.canRun(operation)
        }
        operationButtons[.abortRebase]?.isHidden = !sync.isRebasing
        operationButtons[.abortMerge]?.isHidden = !sync.isMerging
        conflictRow.isHidden = !sync.hasConflictState
        terminalButton.isEnabled = sync.hasConflictState
        cancelButton.isEnabled = sync.running != nil || sync.isSwitchingBranch
        if outputView.string != sync.output {
            outputView.string = sync.output
            outputView.scrollToEndOfDocument(nil)
        }
        let (text, failed) = Self.statusLine(sync)
        statusLabel.stringValue = text
        statusLabel.textColor = failed ? .systemRed : .secondaryLabelColor
    }

    static func describe(_ status: GitRepoStatus) -> String {
        guard status.upstream != nil else {
            return "no upstream: Pull and Push need one"
        }
        switch (status.ahead, status.behind) {
        case (0, 0): return "up to date with its upstream"
        case let (ahead, 0): return "\(ahead) to push"
        case let (0, behind): return "\(behind) to pull"
        case let (ahead, behind): return "\(ahead) to push, \(behind) to pull"
        }
    }

    static func statusLine(_ sync: GitSync) -> (String, failed: Bool) {
        if let problem = sync.problem {
            return (problem, true)
        }
        if sync.isSwitchingBranch {
            return ("\(sync.activeBranchAction ?? "Switching branch")…", false)
        }
        if let running = sync.running {
            return ("\(running.title)…", false)
        }
        if sync.isRebasing {
            return ("A rebase has stopped, most likely on a conflict: abort it, or finish it in the terminal.", true)
        }
        if sync.isMerging {
            return ("A merge has stopped on conflicts: abort it, or finish it in the terminal.", true)
        }
        switch sync.outcome {
        case let .succeeded(operation): return ("\(operation.title) done.", false)
        case let .failed(operation, message): return ("\(operation.title) failed: \(message)", true)
        case let .cancelled(operation): return ("\(operation.title) cancelled.", false)
        case nil: return ("", false)
        }
    }

    func windowDidBecomeKey(_: Notification) {
        sync.perform(.refresh)
    }
}
