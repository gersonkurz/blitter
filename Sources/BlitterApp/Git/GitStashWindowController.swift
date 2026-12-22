import AppKit
import BlitterCore
import BlitterGit
import BlitterModel

/// The Git Stash manager window (#157): save stashes (with optional message and `-u`),
/// inspect stash diffs inline, and Apply / Pop / Drop stashes.
@MainActor
final class GitStashWindowController: NSWindowController, NSTableViewDataSource, NSTableViewDelegate {
    /// Test hook overriding stash drop confirmation (#157).
    static var confirmDropHandler: (@MainActor (String) -> Bool)?

    let stasher: GitStasher
    let rows: Palette
    let messageField = NSTextField()
    let includeUntrackedCheck = NSButton(checkboxWithTitle: "Include untracked (-u)", target: nil, action: nil)
    let saveButton = NSButton(title: "Stash Changes", target: nil, action: nil)
    let refreshButton = NSButton(title: "Refresh", target: nil, action: nil)
    let stashTable = NSTableView()
    let diffView = GitDiffTextView()
    let applyButton = NSButton(title: "Apply", target: nil, action: nil)
    let popButton = NSButton(title: "Pop", target: nil, action: nil)
    let dropButton = NSButton(title: "Drop…", target: nil, action: nil)
    let statusLabel = NSTextField(labelWithString: "")

    private let dateFormatter: DateFormatter
    private var renderedEntries: [GitStashEntry] = []

    init(workspace: Workspace, path: String, access: GitStashAccess = .real) {
        stasher = GitStasher(workspace: workspace, path: path, access: access)
        rows = .system(rows: workspace.shownTheme.rows)
        dateFormatter = Formatting.dateFormatter(workspace.settings.dateFormat)
        let window = NSWindow(
            contentRect: NSRect(x: 0, y: 0, width: 880, height: 580),
            styleMask: [.titled, .closable, .miniaturizable, .resizable],
            backing: .buffered,
            defer: false
        )
        window.title = "Git Stash — " + ((stasher.root ?? path) as NSString).lastPathComponent
        window.isReleasedWhenClosed = false
        super.init(window: window)
        window.contentView = makeContent()
        window.center()
        stasher.onChange = { [weak self] in self?.render() }
        render()
    }

    @available(*, unavailable)
    required init?(coder _: NSCoder) {
        fatalError("init(coder:) is not supported")
    }

    private func makeContent() -> NSView {
        messageField.placeholderString = "Optional stash message…"
        includeUntrackedCheck.state = .on
        saveButton.target = self
        saveButton.action = #selector(saveClicked(_:))
        refreshButton.target = self
        refreshButton.action = #selector(refreshClicked(_:))
        let top = NSStackView(views: [messageField, includeUntrackedCheck, saveButton, refreshButton])
        top.spacing = 8

        configureTable()
        let scroll = NSScrollView()
        scroll.documentView = stashTable
        scroll.hasVerticalScroller = true
        scroll.borderType = .bezelBorder

        let split = NSSplitView()
        split.isVertical = true
        split.dividerStyle = .thin
        split.addArrangedSubview(scroll)
        split.addArrangedSubview(diffView)
        split.heightAnchor.constraint(greaterThanOrEqualToConstant: 320).isActive = true

        applyButton.target = self
        applyButton.action = #selector(applyClicked(_:))
        popButton.target = self
        popButton.action = #selector(popClicked(_:))
        dropButton.target = self
        dropButton.action = #selector(dropClicked(_:))
        statusLabel.lineBreakMode = .byTruncatingTail
        let bottom = NSStackView(views: [statusLabel, NSView(), applyButton, popButton, dropButton])
        bottom.spacing = 8

        let stack = NSStackView(views: [top, split, bottom])
        stack.orientation = .vertical
        stack.alignment = .leading
        stack.spacing = 10
        stack.edgeInsets = NSEdgeInsets(top: 12, left: 12, bottom: 12, right: 12)
        for view in [top, split, bottom] as [NSView] {
            view.widthAnchor.constraint(equalTo: stack.widthAnchor, constant: -24).isActive = true
        }
        return stack
    }

    private func configureTable() {
        for (id, title, width) in [("ref", "Stash", 80.0), ("message", "Message", 220.0), ("date", "Date", 110.0)] {
            let col = NSTableColumn(identifier: NSUserInterfaceItemIdentifier(id))
            col.title = title
            col.width = width
            stashTable.addTableColumn(col)
        }
        stashTable.rowSizeStyle = .small
        stashTable.usesAlternatingRowBackgroundColors = rows.systemStripes
        stashTable.dataSource = self
        stashTable.delegate = self
    }

    func render() {
        if stasher.entries != renderedEntries {
            renderedEntries = stasher.entries
            stashTable.reloadData()
        }
        diffView.render(diff: stasher.diffText,
                        emptyPlaceholder: stasher.selectedRef == nil
                            ? "Select a stash to preview its diff."
                            : "No textual diff available.")
        let hasSelection = selectedRef() != nil
        let idle = !stasher.isBusy && stasher.root != nil
        saveButton.isEnabled = idle
        applyButton.isEnabled = idle && hasSelection
        popButton.isEnabled = idle && hasSelection
        dropButton.isEnabled = idle && hasSelection

        if let problem = stasher.problem {
            statusLabel.stringValue = problem
            statusLabel.textColor = .systemRed
        } else {
            statusLabel.textColor = .secondaryLabelColor
            statusLabel.stringValue = stasher.statusMessage
                ?? (renderedEntries.isEmpty ? "No stashes." : "\(renderedEntries.count) stash(es)")
        }
    }

    private func selectedRef() -> String? {
        let row = stashTable.selectedRow
        return (row >= 0 && row < renderedEntries.count) ? renderedEntries[row].ref : nil
    }

    func tableViewSelectionDidChange(_: Notification) {
        stasher.perform(.select(selectedRef()))
        render()
    }

    @objc private func saveClicked(_: Any?) {
        stasher.perform(.save(message: messageField.stringValue, includeUntracked: includeUntrackedCheck.state == .on))
        messageField.stringValue = ""
    }

    @objc private func refreshClicked(_: Any?) { stasher.perform(.refresh) }

    @objc private func applyClicked(_: Any?) {
        if let ref = selectedRef() { stasher.perform(.apply(ref)) }
    }

    @objc private func popClicked(_: Any?) {
        if let ref = selectedRef() { stasher.perform(.pop(ref)) }
    }

    @objc private func dropClicked(_: Any?) {
        guard let ref = selectedRef(), confirmDrop(ref) else { return }
        stasher.perform(.drop(ref))
    }

    private func confirmDrop(_ ref: String) -> Bool {
        if let handler = Self.confirmDropHandler { return handler(ref) }
        let alert = NSAlert()
        alert.alertStyle = .warning
        alert.messageText = "Drop \(ref)?"
        alert.informativeText = "This permanently removes the stashed changes from the stash stack."
        alert.addButton(withTitle: "Drop")
        alert.addButton(withTitle: "Cancel")
        return alert.runModal() == .alertFirstButtonReturn
    }

    func numberOfRows(in _: NSTableView) -> Int { renderedEntries.count }

    func tableView(_ tableView: NSTableView, viewFor tableColumn: NSTableColumn?, row: Int) -> NSView? {
        guard let column = tableColumn, row < renderedEntries.count else { return nil }
        let entry = renderedEntries[row]
        let label = (tableView.makeView(withIdentifier: column.identifier, owner: self) as? NSTextField)
            ?? NSTextField(labelWithString: "")
        label.identifier = column.identifier
        label.lineBreakMode = .byTruncatingTail
        label.font = column.identifier.rawValue == "ref"
            ? .monospacedSystemFont(ofSize: NSFont.smallSystemFontSize, weight: .regular)
            : .systemFont(ofSize: NSFont.smallSystemFontSize)
        label.stringValue = switch column.identifier.rawValue {
        case "ref": entry.ref
        case "message": entry.message
        default: dateFormatter.string(from: entry.date)
        }
        return label
    }
}
