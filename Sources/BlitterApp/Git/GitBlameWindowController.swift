import AppKit
import BlitterCore
import BlitterModel

/// Line-by-line Git Blame / Annotate viewer (`git blame --porcelain`, #158), with filter,
/// jump-to-editor, and inspect-commit in Git Log.
@MainActor
final class GitBlameWindowController: NSWindowController, NSTableViewDataSource, NSTableViewDelegate,
    NSSearchFieldDelegate
{
    private let workspace: Workspace
    private let filePath: String
    private let root: String?
    private let dateFormatter: DateFormatter
    private let filterField = NSSearchField()
    private let statusLabel = NSTextField(labelWithString: "")
    private let openEditorButton = NSButton(title: "Open in Editor", target: nil, action: nil)
    private let openLogButton = NSButton(title: "Show Commit in Log", target: nil, action: nil)
    private let tableView = NSTableView()
    private var allLines: [GitBlameLine] = []
    private var shownLines: [GitBlameLine] = []
    private var loadTask: Task<Void, Never>?

    init(workspace: Workspace, path: String) {
        self.workspace = workspace
        filePath = path
        root = workspace.workingCopyRoot(containing: path)
        dateFormatter = Formatting.dateFormatter(workspace.settings.dateFormat)
        let window = NSWindow(
            contentRect: NSRect(x: 0, y: 0, width: 980, height: 640),
            styleMask: [.titled, .closable, .miniaturizable, .resizable],
            backing: .buffered,
            defer: false
        )
        window.title = "Git Blame — " + (path as NSString).lastPathComponent
        window.isReleasedWhenClosed = false
        super.init(window: window)
        window.contentView = makeContent()
        window.center()
        reload()
    }

    @available(*, unavailable)
    required init?(coder _: NSCoder) {
        fatalError("init(coder:) is not supported")
    }

    isolated deinit {
        loadTask?.cancel()
    }

    private func makeContent() -> NSView {
        filterField.placeholderString = "Filter by author, hash, or code…"
        filterField.sendsSearchStringImmediately = true
        filterField.delegate = self
        statusLabel.textColor = .secondaryLabelColor
        statusLabel.lineBreakMode = .byTruncatingTail

        openEditorButton.target = self
        openEditorButton.action = #selector(openInEditorClicked(_:))
        openLogButton.target = self
        openLogButton.action = #selector(openCommitInLogClicked(_:))

        let top = NSStackView(views: [filterField, statusLabel, NSView(), openLogButton, openEditorButton])
        top.spacing = 8
        filterField.widthAnchor.constraint(equalToConstant: 260).isActive = true

        configureTable()
        let scroll = NSScrollView()
        scroll.documentView = tableView
        scroll.hasVerticalScroller = true
        scroll.hasHorizontalScroller = true
        scroll.borderType = .bezelBorder

        let stack = NSStackView(views: [top, scroll])
        stack.orientation = .vertical
        stack.alignment = .leading
        stack.spacing = 8
        stack.edgeInsets = NSEdgeInsets(top: 12, left: 12, bottom: 12, right: 12)
        top.widthAnchor.constraint(equalTo: stack.widthAnchor, constant: -24).isActive = true
        scroll.widthAnchor.constraint(equalTo: stack.widthAnchor, constant: -24).isActive = true
        scroll.heightAnchor.constraint(greaterThanOrEqualToConstant: 320).isActive = true
        return stack
    }

    private struct Column {
        let id: String
        let title: String
        let width: CGFloat
    }

    private func configureTable() {
        let specs = [
            Column(id: "line", title: "Ln", width: 48),
            Column(id: "hash", title: "Hash", width: 76),
            Column(id: "author", title: "Author", width: 130),
            Column(id: "date", title: "Date", width: 120),
            Column(id: "code", title: "Code", width: 540),
        ]
        for spec in specs {
            let col = NSTableColumn(identifier: NSUserInterfaceItemIdentifier(spec.id))
            col.title = spec.title
            col.width = spec.width
            tableView.addTableColumn(col)
        }
        tableView.rowSizeStyle = .small
        tableView.usesAlternatingRowBackgroundColors = true
        tableView.columnAutoresizingStyle = .lastColumnOnlyAutoresizingStyle
        tableView.dataSource = self
        tableView.delegate = self
        tableView.target = self
        tableView.doubleAction = #selector(openInEditorClicked(_:))
    }

    func reload() {
        loadTask?.cancel()
        guard let root, filePath != root else {
            statusLabel.stringValue = "Select a tracked file inside a git working copy."
            return
        }
        var isDir: ObjCBool = false
        guard FileManager.default.fileExists(atPath: filePath, isDirectory: &isDir), !isDir.boolValue else {
            statusLabel.stringValue = "Git Blame requires a file, not a folder."
            return
        }
        let relative = String(filePath.dropFirst(root == "/" ? 1 : root.count + 1))
        statusLabel.stringValue = "Running git blame…"
        loadTask = Task { [weak self] in
            let loaded = await Task.detached(priority: .userInitiated) {
                Git.blame(of: relative, in: root)
            }.value
            guard let self, !Task.isCancelled else { return }
            if let loaded {
                allLines = loaded
                applyFilter()
            } else {
                statusLabel.stringValue = "Could not run git blame on \(relative) (is it tracked?)."
            }
        }
    }

    private func applyFilter() {
        let query = filterField.stringValue.trimmingCharacters(in: .whitespacesAndNewlines).lowercased()
        if query.isEmpty {
            shownLines = allLines
        } else {
            shownLines = allLines.filter {
                $0.author.lowercased().contains(query) || $0.hash.lowercased().hasPrefix(query)
                    || $0.content.lowercased().contains(query) || $0.summary.lowercased().contains(query)
            }
        }
        tableView.reloadData()
        statusLabel.stringValue = shownLines.count == allLines.count
            ? "\(allLines.count) lines"
            : "\(shownLines.count) of \(allLines.count) lines"
        updateButtons()
    }

    private func selectedBlameLine() -> GitBlameLine? {
        let row = tableView.selectedRow
        return (row >= 0 && row < shownLines.count) ? shownLines[row] : nil
    }

    private func updateButtons() {
        let selected = selectedBlameLine()
        openEditorButton.isEnabled = selected != nil
        openLogButton.isEnabled = selected != nil && !(selected?.hash.hasPrefix("00000000") ?? true)
    }

    func controlTextDidChange(_: Notification) { applyFilter() }
    func tableViewSelectionDidChange(_: Notification) { updateButtons() }

    @objc private func openInEditorClicked(_: Any?) {
        let lineNum = selectedBlameLine()?.lineNumber ?? 1
        if let delegate = NSApp.delegate as? AppDelegate {
            delegate.windowController?.openFileInEditor(path: filePath, gotoLine: lineNum)
        } else {
            workspace.perform(.editInBlitter([filePath], targetSide: nil))
        }
    }

    @objc private func openCommitInLogClicked(_: Any?) {
        guard let line = selectedBlameLine(), !line.hash.hasPrefix("00000000") else { return }
        let request = DialogRequest(kind: DialogRequest.gitLog, path: filePath)
        DialogHost.present(request, for: workspace)
        if let logWindow = DialogHost.open.last as? GitLogWindowController {
            let short = String(line.hash.prefix(10))
            logWindow.filterField.stringValue = "hash:\(short)"
            logWindow.log.perform(.filter("hash:\(short)"))
        }
    }

    func numberOfRows(in _: NSTableView) -> Int { shownLines.count }

    func tableView(_ tableView: NSTableView, viewFor tableColumn: NSTableColumn?, row: Int) -> NSView? {
        guard let column = tableColumn, row < shownLines.count else { return nil }
        let item = shownLines[row]
        let label = (tableView.makeView(withIdentifier: column.identifier, owner: self) as? NSTextField)
            ?? NSTextField(labelWithString: "")
        label.identifier = column.identifier
        label.lineBreakMode = .byTruncatingTail
        label.toolTip = item.summary
        let mono = NSFont.monospacedSystemFont(ofSize: NSFont.smallSystemFontSize, weight: .regular)
        switch column.identifier.rawValue {
        case "line":
            label.font = mono
            label.alignment = .right
            label.textColor = .secondaryLabelColor
            label.stringValue = "\(item.lineNumber)"
        case "hash":
            label.font = mono
            label.alignment = .left
            label.textColor = .systemBlue
            label.stringValue = String(item.hash.prefix(8))
        case "author":
            label.font = .systemFont(ofSize: NSFont.smallSystemFontSize)
            label.alignment = .left
            label.textColor = .labelColor
            label.stringValue = item.author
        case "date":
            label.font = .systemFont(ofSize: NSFont.smallSystemFontSize)
            label.alignment = .left
            label.textColor = .secondaryLabelColor
            label.stringValue = dateFormatter.string(from: item.date)
        default:
            label.font = mono
            label.alignment = .left
            label.textColor = .labelColor
            label.stringValue = item.content
        }
        return label
    }
}
