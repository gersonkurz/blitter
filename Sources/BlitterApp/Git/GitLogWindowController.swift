import AppKit
import BlitterCore
import BlitterGit
import BlitterModel

/// The Git Log window (#42): a filter, the commits, the selected one's message (#89) and the
/// files it changed. A double-click (or Return) on a file shows it before and after in the diff
/// tool; on a commit, or Compare Commit, the whole commit (#89).
@MainActor
final class GitLogWindowController: NSWindowController, NSTableViewDataSource, NSTableViewDelegate,
    NSSearchFieldDelegate
{
    let log: GitLog
    /// The lists' lines or stripes, as the settings say when the window opens (#91).
    let rows: Palette
    let filterField = NSSearchField()
    let allBranchesCheck = NSButton(checkboxWithTitle: "All Branches", target: nil, action: nil)
    let refPopup = NSPopUpButton(frame: .zero, pullsDown: false)
    let statusLabel = NSTextField(labelWithString: "")
    let commitsTable = ActivatingTableView()
    let changesTable = ActivatingTableView()
    /// The selected commit's whole message (#89), to read and copy from.
    let messageView = NSTextView()
    let diffView = GitDiffTextView()
    let compareCommitButton = NSButton(title: "Compare Commit", target: nil, action: nil)
    let cherryPickButton = NSButton(title: "Cherry-Pick", target: nil, action: nil)
    var fontSize: CGFloat = NSFont.smallSystemFontSize
    var scrollMonitor: Any?
    private var renderedMessage: String?
    var renderedCommits: [GitCommit] = []
    private var renderedRefs: [String] = []
    private var renderedChanges: [GitChange]? = []
    var isRendering = false
    private let dateFormatter: DateFormatter

    init(workspace: Workspace, path: String, access: GitHistoryAccess = .real) {
        log = GitLog(workspace: workspace, path: path, access: access)
        dateFormatter = Formatting.dateFormatter(workspace.settings.dateFormat)
        rows = .system(rows: workspace.shownTheme.rows)
        let window = NSWindow(contentRect: NSRect(x: 0, y: 0, width: 960, height: 640),
                              styleMask: [.titled, .closable, .miniaturizable, .resizable], backing: .buffered,
                              defer: false)
        window.title = "Git Log — " + (log.relativePath ?? (path as NSString).lastPathComponent)
        window.isReleasedWhenClosed = false
        super.init(window: window)
        window.contentView = makeContent()
        window.center()
        installZoomMonitor()
        log.onChange = { [weak self] in self?.render() }
        render()
    }

    isolated deinit {
        if let scrollMonitor {
            NSEvent.removeMonitor(scrollMonitor)
        }
    }

    @available(*, unavailable)
    required init?(coder _: NSCoder) {
        fatalError("init(coder:) is not supported")
    }

    // MARK: Layout

    private func makeContent() -> NSView {
        filterField.placeholderString = "Filter (text, \"phrase\", -exclude, author:, hash:, date>=)"
        filterField.sendsSearchStringImmediately = true
        filterField.delegate = self
        allBranchesCheck.target = self
        allBranchesCheck.action = #selector(allBranchesToggled(_:))
        refPopup.target = self
        refPopup.action = #selector(refSelectionChanged(_:))
        refPopup.addItem(withTitle: "HEAD")
        statusLabel.textColor = .secondaryLabelColor
        configureTables()
        commitsTable.menu = makeCommitsContextMenu()
        let messageScroll = makeMessagePane()

        let bottomSplit = NSSplitView()
        bottomSplit.isVertical = true
        bottomSplit.dividerStyle = .thin
        bottomSplit.addArrangedSubview(scrolling(changesTable))
        bottomSplit.addArrangedSubview(diffView)

        let split = NSSplitView()
        split.isVertical = false
        split.dividerStyle = .thin
        split.addArrangedSubview(scrolling(commitsTable))
        split.addArrangedSubview(messageScroll)
        split.addArrangedSubview(bottomSplit)
        split.setHoldingPriority(.defaultLow - 1, forSubviewAt: 0)

        let topBar = NSStackView(views: [filterField, allBranchesCheck, refPopup, statusLabel, NSView(),
                                         cherryPickButton, compareCommitButton])
        topBar.spacing = 8
        filterField.widthAnchor.constraint(equalToConstant: 280).isActive = true
        refPopup.widthAnchor.constraint(lessThanOrEqualToConstant: 150).isActive = true

        let root = NSView()
        for view in [topBar, split] as [NSView] {
            view.translatesAutoresizingMaskIntoConstraints = false
            root.addSubview(view)
        }
        NSLayoutConstraint.activate([
            topBar.topAnchor.constraint(equalTo: root.topAnchor, constant: 10),
            topBar.leadingAnchor.constraint(equalTo: root.leadingAnchor, constant: 10),
            topBar.trailingAnchor.constraint(equalTo: root.trailingAnchor, constant: -10),
            split.topAnchor.constraint(equalTo: topBar.bottomAnchor, constant: 10),
            split.leadingAnchor.constraint(equalTo: root.leadingAnchor),
            split.trailingAnchor.constraint(equalTo: root.trailingAnchor),
            split.bottomAnchor.constraint(equalTo: root.bottomAnchor),
            changesTable.enclosingScrollView?.heightAnchor.constraint(greaterThanOrEqualToConstant: 120),
        ].compactMap(\.self))
        return root
    }

    private func configureTables() {
        configure(commitsTable, columns: [Column("subject", "Message", 460), Column("author", "Author", 160),
                                          Column("date", "Date", 140), Column("hash", "Hash", 90)],
                  sortable: true)
        configure(changesTable, columns: [Column("status", "", 28), Column("path", "File", 700)], sortable: false)
        changesTable.columnAutoresizingStyle = .lastColumnOnlyAutoresizingStyle
        changesTable.target = self
        changesTable.doubleAction = #selector(compareClicked(_:))
        changesTable.onReturn = { [weak self] in self?.compareSelected() }
        commitsTable.allowsMultipleSelection = true
        commitsTable.target = self
        commitsTable.doubleAction = #selector(compareCommitClicked(_:))
        commitsTable.onReturn = { [weak self] in self?.log.perform(.compareCommit) }
        compareCommitButton.target = self
        compareCommitButton.action = #selector(compareCommit(_:))
        compareCommitButton.toolTip = "Show the commit's changed files, before and after, in the diff tool"
        cherryPickButton.target = self
        cherryPickButton.action = #selector(cherryPickSelected(_:))
        cherryPickButton.toolTip = "Apply the selected commit(s) onto the current branch"
    }

    /// The selected commit's message (#89): read-only, selectable, in the fixed-width font commit
    /// messages are written for.
    private func makeMessagePane() -> NSScrollView {
        messageView.isEditable = false
        messageView.isSelectable = true
        messageView.font = .monospacedSystemFont(ofSize: NSFont.smallSystemFontSize, weight: .regular)
        messageView.textContainerInset = NSSize(width: 6, height: 6)
        messageView.autoresizingMask = [.width]
        messageView.isVerticallyResizable = true
        messageView.textContainer?.widthTracksTextView = true
        let scroll = NSScrollView()
        scroll.documentView = messageView
        scroll.hasVerticalScroller = true
        scroll.autohidesScrollers = true
        scroll.heightAnchor.constraint(greaterThanOrEqualToConstant: 60).isActive = true
        // About five lines to start with; the splitters give it more or less.
        let height = scroll.heightAnchor.constraint(equalToConstant: 110)
        height.priority = .defaultLow
        height.isActive = true
        return scroll
    }

    private struct Column {
        let id: String
        let title: String
        let width: CGFloat

        init(_ id: String, _ title: String, _ width: CGFloat) {
            (self.id, self.title, self.width) = (id, title, width)
        }
    }

    private func configure(_ table: NSTableView, columns: [Column], sortable: Bool) {
        for spec in columns {
            let column = NSTableColumn(identifier: NSUserInterfaceItemIdentifier(spec.id))
            column.title = spec.title
            column.width = spec.width
            if sortable {
                column.sortDescriptorPrototype = NSSortDescriptor(key: spec.id, ascending: spec.id != "date")
            }
            table.addTableColumn(column)
        }
        table.style = .fullWidth
        table.rowSizeStyle = .small
        table.usesAlternatingRowBackgroundColors = rows.systemStripes
        table.columnAutoresizingStyle = .firstColumnOnlyAutoresizingStyle
        table.dataSource = self
        table.delegate = self
    }

    private func scrolling(_ table: NSTableView) -> NSScrollView {
        let scroll = NSScrollView()
        scroll.documentView = table
        scroll.hasVerticalScroller = true
        scroll.autohidesScrollers = true
        return scroll
    }

    // MARK: Rendering

    func render() {
        isRendering = true
        defer { isRendering = false }
        statusLabel.textColor = log.problem == nil ? .secondaryLabelColor : .systemRed
        let status = switch log.status {
        case .loading: "Reading the history…"
        case let .failed(message): message
        case let .loaded(truncated):
            (log.shown.count == log.commits.count ? "\(log.commits.count) commits"
                : "\(log.shown.count) of \(log.commits.count) commits")
                + (truncated ? " (the latest \(GitLog.limit.formatted()))" : "")
        }
        statusLabel.stringValue = log.problem
            ?? log.notice
            ?? (log.isPreparingComparison ? "Writing the commit's files for the diff tool…" : status)
        compareCommitButton.isEnabled = log.selected != nil && !log.isPreparingComparison
        cherryPickButton.isEnabled = log.selected != nil && !log.isBusy
        allBranchesCheck.state = log.allBranches ? .on : .off
        renderRefPopup()
        let message = log.selected == nil ? "" : log.message ?? ""
        if message != renderedMessage {
            renderedMessage = message
            messageView.string = message
        }
        let commitsChanged = log.shown != renderedCommits
        if commitsChanged {
            renderedCommits = log.shown
            commitsTable.reloadData()
        }
        let row = log.selected.flatMap { selected in renderedCommits.firstIndex { $0.hash == selected.hash } }
        let selectedRows = commitsTable.selectedRowIndexes
        let keepMultiSelection = !commitsChanged && selectedRows.count > 1 && row.map(selectedRows.contains) == true
        if !keepMultiSelection {
            let expected = row.map { IndexSet(integer: $0) } ?? IndexSet()
            if selectedRows != expected {
                commitsTable.selectRowIndexes(expected, byExtendingSelection: false)
            }
        }
        cherryPickButton.isEnabled = !selectedCommitHashes().isEmpty && !log.isBusy
        if log.changes != renderedChanges {
            renderedChanges = log.changes
            changesTable.reloadData()
        }
        diffView.render(diff: log.diffText,
                        emptyPlaceholder: log.selectedChange == nil
                            ? "Select a changed file to preview its diff."
                            : "No textual diff available.")
    }

    private func renderRefPopup() {
        if log.availableRefs != renderedRefs {
            renderedRefs = log.availableRefs
            refPopup.removeAllItems()
            refPopup.addItem(withTitle: "HEAD")
            refPopup.addItems(withTitles: renderedRefs)
        }
        refPopup.isEnabled = !log.allBranches && !renderedRefs.isEmpty
        if let ref = log.selectedRef, renderedRefs.contains(ref) {
            refPopup.selectItem(withTitle: ref)
        } else {
            refPopup.selectItem(at: 0)
        }
    }
}

// MARK: Input

extension GitLogWindowController {
    func controlTextDidChange(_: Notification) {
        log.perform(.filter(filterField.stringValue))
    }

    func tableViewSelectionDidChange(_ notification: Notification) {
        guard !isRendering else { return }
        if notification.object as? NSTableView === commitsTable {
            let row = commitsTable.selectedRow
            log.perform(.select(row >= 0 && row < renderedCommits.count ? renderedCommits[row].hash : nil))
        } else if notification.object as? NSTableView === changesTable {
            let row = changesTable.selectedRow
            let change = (renderedChanges != nil && row >= 0 && row < (renderedChanges?.count ?? 0))
                ? renderedChanges?[row] : nil
            log.perform(.selectChange(change))
        }
    }

    /// A double-click on a commit: the whole commit (#89). Not on the header.
    @objc func compareCommitClicked(_: Any?) {
        if commitsTable.clickedRow >= 0 {
            log.perform(.compareCommit)
        }
    }

    @objc func compareCommit(_: Any?) {
        log.perform(.compareCommit)
    }

    @objc func cherryPickSelected(_: Any?) {
        let hashes = selectedCommitHashes()
        guard !hashes.isEmpty else { return }
        log.perform(.cherryPick(hashes))
    }

    func tableView(_ tableView: NSTableView, sortDescriptorsDidChange _: [NSSortDescriptor]) {
        guard tableView === commitsTable, let descriptor = tableView.sortDescriptors.first,
              let key = descriptor.key, let column = GitLog.SortColumn(rawValue: key)
        else {
            return
        }
        log.perform(.sort(column, ascending: descriptor.ascending))
    }

    @objc func compareClicked(_: Any?) {
        compare(row: changesTable.clickedRow)
    }

    func compareSelected() {
        compare(row: changesTable.selectedRow)
    }

    private func compare(row: Int) {
        guard let changes = renderedChanges, row >= 0, row < changes.count else {
            return
        }
        log.perform(.compare(changes[row]))
    }
}

extension GitLogWindowController {
    // MARK: Data source

    func numberOfRows(in table: NSTableView) -> Int {
        table === commitsTable ? renderedCommits.count : renderedChanges?.count ?? 0
    }

    func tableView(_ table: NSTableView, viewFor column: NSTableColumn?, row: Int) -> NSView? {
        guard let column else {
            return nil
        }
        let cell = table.makeView(withIdentifier: column.identifier, owner: nil) as? NSTableCellView
            ?? Self.makeCell(column.identifier)
        if table === commitsTable, column.identifier.rawValue == "subject", row < renderedCommits.count {
            cell.textField?.attributedStringValue = formattedSubject(for: renderedCommits[row])
        } else {
            cell.textField?.stringValue = text(table, column.identifier.rawValue, row)
            cell.textField?.font = column.identifier.rawValue == "hash"
                ? .monospacedSystemFont(ofSize: fontSize, weight: .regular)
                : .systemFont(ofSize: fontSize)
        }
        return cell
    }

    private func text(_ table: NSTableView, _ column: String, _ row: Int) -> String {
        if table === commitsTable {
            guard row < renderedCommits.count else {
                return ""
            }
            let commit = renderedCommits[row]
            return switch column {
            case "subject": commit.subject
            case "author": commit.author
            case "date": dateFormatter.string(from: commit.date)
            default: String(commit.hash.prefix(10))
            }
        }
        guard let changes = renderedChanges, row < changes.count else {
            return ""
        }
        let change = changes[row]
        return column == "status" ? change.status
            : change.oldPath.map { "\($0) → \(change.path)" } ?? change.path
    }

    private static func makeCell(_ identifier: NSUserInterfaceItemIdentifier) -> NSTableCellView {
        let cell = NSTableCellView()
        cell.identifier = identifier
        let text = identifier.rawValue == "hash" ? MonospacedTextField(labelWithString: "")
            : NSTextField(labelWithString: "")
        text.lineBreakMode = .byTruncatingTail
        text.translatesAutoresizingMaskIntoConstraints = false
        cell.addSubview(text)
        cell.textField = text
        NSLayoutConstraint.activate([
            text.leadingAnchor.constraint(equalTo: cell.leadingAnchor, constant: 2),
            text.trailingAnchor.constraint(equalTo: cell.trailingAnchor, constant: -2),
            text.centerYAnchor.constraint(equalTo: cell.centerYAnchor),
        ])
        return cell
    }

    func tableView(_ table: NSTableView, rowViewForRow _: Int) -> NSTableRowView? {
        ListRowView.make(in: table, palette: rows, lines: true)
    }
}
