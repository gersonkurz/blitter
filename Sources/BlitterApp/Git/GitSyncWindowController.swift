import AppKit
import BlitterCore
import BlitterGit
import BlitterModel

/// The Git Sync window (#43): branch switcher, upstream status, outgoing/unpushed commits list,
/// Fetch, Pull (rebase), Fetch & Rebase (#45), Push, and command output.
@MainActor
final class GitSyncWindowController: NSWindowController, NSWindowDelegate {
    let sync: GitSync
    let branchLabel = NSTextField(labelWithString: "")
    let branchPopup = NSPopUpButton(frame: .zero, pullsDown: false)
    let switchBranchButton = NSButton(title: "Switch", target: nil, action: nil)
    let upstreamLabel = NSTextField(labelWithString: "")
    let stateLabel = NSTextField(labelWithString: "")
    let fetchedLabel = NSTextField(labelWithString: "")
    let outgoingHeader = NSTextField(labelWithString: "Outgoing commits")
    let outgoingTable = NSTableView()
    let statusLabel = NSTextField(labelWithString: "")
    let outputView = NSTextView()
    private(set) var operationButtons: [GitSync.Operation: NSButton] = [:]
    let cancelButton = NSButton(title: "Cancel", target: nil, action: nil)
    let terminalButton = NSButton(title: "Open in Terminal", target: nil, action: nil)
    /// Abort Rebase and Open in Terminal, shown while a rebase is under way.
    let rebaseRow = NSStackView()
    private let dateFormatter: DateFormatter
    private var renderedBranches: [String] = []
    private var renderedCurrentBranch: String?
    private var renderedOutgoing: [GitCommit] = []

    init(workspace: Workspace, path: String, access: GitSyncAccess = .real) {
        sync = GitSync(workspace: workspace, path: path, access: access)
        dateFormatter = Formatting.dateFormatter(workspace.settings.dateFormat)
        let window = NSWindow(contentRect: NSRect(x: 0, y: 0, width: 780, height: 580),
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
        branchPopup.target = self
        branchPopup.action = #selector(branchSelectionChanged(_:))
        switchBranchButton.target = self
        switchBranchButton.action = #selector(switchBranchClicked(_:))
        let branchRow = NSStackView(views: [branchLabel, branchPopup, switchBranchButton])
        branchRow.spacing = 8

        let facts = NSGridView(views: [
            [NSTextField(labelWithString: "Branch:"), branchRow],
            [NSTextField(labelWithString: "Upstream:"), upstreamLabel],
            [NSTextField(labelWithString: "State:"), stateLabel],
            [NSTextField(labelWithString: "Last fetch:"), fetchedLabel],
        ])
        facts.column(at: 0).xPlacement = .trailing
        facts.rowSpacing = 4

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
        for view in [operationButtons[.abortRebase], terminalButton].compactMap(\.self) {
            rebaseRow.addArrangedSubview(view)
        }
        rebaseRow.spacing = 8

        let outgoingScroll = makeOutgoingPane()
        let outputScroll = makeOutputPane()
        statusLabel.lineBreakMode = .byTruncatingTail

        let stack = NSStackView(views: [
            facts,
            row,
            rebaseRow,
            outgoingHeader,
            outgoingScroll,
            outputScroll,
            statusLabel,
        ])
        stack.orientation = .vertical
        stack.alignment = .leading
        stack.spacing = 10
        stack.edgeInsets = NSEdgeInsets(top: 16, left: 16, bottom: 16, right: 16)
        outgoingScroll.widthAnchor.constraint(equalTo: stack.widthAnchor, constant: -32).isActive = true
        outgoingScroll.heightAnchor.constraint(greaterThanOrEqualToConstant: 110).isActive = true
        outputScroll.widthAnchor.constraint(equalTo: stack.widthAnchor, constant: -32).isActive = true
        outputScroll.heightAnchor.constraint(greaterThanOrEqualToConstant: 140).isActive = true
        return stack
    }

    private func makeOutgoingPane() -> NSScrollView {
        outgoingHeader.font = NSFont.systemFont(ofSize: NSFont.smallSystemFontSize, weight: .semibold)
        outgoingHeader.textColor = .secondaryLabelColor
        for (id, title, width) in [("subject", "Outgoing Commit", 380), ("author", "Author", 140),
                                   ("date", "Date", 120), ("hash", "Hash", 80)]
        {
            let col = NSTableColumn(identifier: NSUserInterfaceItemIdentifier(id))
            col.title = title
            col.width = CGFloat(width)
            outgoingTable.addTableColumn(col)
        }
        outgoingTable.rowSizeStyle = .small
        outgoingTable.usesAlternatingRowBackgroundColors = true
        outgoingTable.dataSource = self
        outgoingTable.delegate = self
        let scroll = NSScrollView()
        scroll.documentView = outgoingTable
        scroll.hasVerticalScroller = true
        scroll.borderType = .bezelBorder
        return scroll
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
        stateLabel.stringValue = status.map(Self.describe) ?? "…"
        fetchedLabel.stringValue = sync.lastFetch.map(dateFormatter.string(from:)) ?? "never"

        renderBranches(current: status?.branch)
        renderOutgoing()

        for (operation, button) in operationButtons {
            button.isEnabled = sync.canRun(operation)
        }
        rebaseRow.isHidden = !sync.isRebasing
        terminalButton.isEnabled = sync.isRebasing
        cancelButton.isEnabled = sync.running != nil || sync.isSwitchingBranch
        if outputView.string != sync.output {
            outputView.string = sync.output
            outputView.scrollToEndOfDocument(nil)
        }
        let (text, failed) = Self.statusLine(sync)
        statusLabel.stringValue = text
        statusLabel.textColor = failed ? .systemRed : .secondaryLabelColor
    }

    private func renderBranches(current: String?) {
        let branches = sync.localBranches
        let hasBranches = !branches.isEmpty
        branchPopup.isHidden = !hasBranches
        switchBranchButton.isHidden = !hasBranches
        let branchesChanged = branches != renderedBranches
        let currentChanged = current != renderedCurrentBranch
        if branchesChanged {
            renderedBranches = branches
            branchPopup.removeAllItems()
            branchPopup.addItems(withTitles: branches)
        }
        if branchesChanged || currentChanged {
            renderedCurrentBranch = current
            if let current, branches.contains(current) {
                branchPopup.selectItem(withTitle: current)
            }
        }
        updateBranchSwitchControls(current: current)
    }

    private func updateBranchSwitchControls(current: String?) {
        let hasBranches = !sync.localBranches.isEmpty
        let canSwitch = !sync.isBusy && !sync.isRebasing && hasBranches
        branchPopup.isEnabled = canSwitch
        switchBranchButton.isEnabled = canSwitch && branchPopup.titleOfSelectedItem != current
    }

    private func renderOutgoing() {
        let count = sync.outgoingCommits.count
        outgoingHeader.stringValue = count == 0 ? "Outgoing commits (none)" : "Outgoing commits (\(count))"
        if sync.outgoingCommits != renderedOutgoing {
            renderedOutgoing = sync.outgoingCommits
            outgoingTable.reloadData()
        }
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
            return ("Switching branch…", false)
        }
        if let running = sync.running {
            return ("\(running.title)…", false)
        }
        if sync.isRebasing {
            return ("A rebase has stopped, most likely on a conflict: abort it, or finish it in the terminal.", true)
        }
        switch sync.outcome {
        case let .succeeded(operation): return ("\(operation.title) done.", false)
        case let .failed(operation, message): return ("\(operation.title) failed: \(message)", true)
        case let .cancelled(operation): return ("\(operation.title) cancelled.", false)
        case nil: return ("", false)
        }
    }

    // MARK: Input

    @objc private func runOperation(_ sender: NSButton) {
        guard let name = sender.identifier?.rawValue, let operation = GitSync.Operation(rawValue: name) else {
            return
        }
        sync.perform(.run(operation))
    }

    @objc private func branchSelectionChanged(_: Any?) {
        updateBranchSwitchControls(current: sync.status?.branch)
    }

    @objc private func switchBranchClicked(_: Any?) {
        guard let branch = branchPopup.titleOfSelectedItem, !branch.isEmpty else {
            return
        }
        sync.perform(.switchBranch(branch))
    }

    @objc private func cancelRunning(_: Any?) {
        sync.perform(.cancel)
    }

    @objc private func openTerminal(_: Any?) {
        sync.perform(.openTerminal)
    }

    /// Back from the terminal (or anywhere): what happened there shows, a rebase finished or
    /// aborted there included (#45 review).
    func windowDidBecomeKey(_: Notification) {
        sync.perform(.refresh)
    }
}

extension GitSyncWindowController: NSTableViewDataSource, NSTableViewDelegate {
    func numberOfRows(in _: NSTableView) -> Int {
        renderedOutgoing.count
    }

    func tableView(_ tableView: NSTableView, viewFor tableColumn: NSTableColumn?, row: Int) -> NSView? {
        guard let column = tableColumn, row < renderedOutgoing.count else {
            return nil
        }
        let commit = renderedOutgoing[row]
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
        case "date": dateFormatter.string(from: commit.date)
        default: String(commit.hash.prefix(10))
        }
        return label
    }
}
