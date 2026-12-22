import AppKit
import BlitterModel

/// Parses `file(line):` and `file:line:` locations in Output / Find-in-Files lines so clicking
/// jumps straight to the file and 1-based line number in the integrated editor.
enum OutputLineParser {
    struct Location: Equatable, Sendable {
        let path: String
        let line: Int
    }

    static func parse(_ lineText: String) -> Location? {
        let trimmed = lineText.trimmingCharacters(in: .whitespacesAndNewlines)
        guard !trimmed.isEmpty, !trimmed.hasPrefix(">") else { return nil }
        // Match `/path/file.ext(123):` or `/path/file.ext(123,4):`
        let parenPattern = #/^(.+?)\((\d+)(?:,\d+)?\):/#
        if let match = trimmed.firstMatch(of: parenPattern), let lineNum = Int(match.output.2), lineNum > 0 {
            return Location(path: String(match.output.1), line: lineNum)
        }
        // Match `/path/file.ext:123:` or `/path/file.ext:123:4:`
        let colonPattern = #/^(.+?):(\d+)(?::\d+)?:/#
        if let match = trimmed.firstMatch(of: colonPattern), let lineNum = Int(match.output.2), lineNum > 0 {
            return Location(path: String(match.output.1), line: lineNum)
        }
        return nil
    }
}

/// Dockable Output & Find-in-Files pane (`spec/features.md`: `editor-output-pane`), supporting
/// bottom or right docking, background Find-in-Files streaming, and clickable `file(line):` jumps.
@MainActor
final class OutputPaneController: NSViewController {
    enum DockSide {
        case bottom
        case right
    }

    let workspace: Workspace
    private(set) var dockSide: DockSide = .bottom
    var lines: [String] = []
    var searchTask: Task<Void, Never>?
    var runningProcess: Process?
    var runningWorkingDir = ""
    var lastMessageRow = -1

    private let headerBar = NSView()
    private var headerLayoutConstraints: [NSLayoutConstraint] = []
    private var headerHeightConstraint: NSLayoutConstraint?
    let queryField = NSSearchField()
    let folderField = NSTextField()
    private let matchCaseCheck = NSButton(checkboxWithTitle: "Aa", target: nil, action: nil)
    let searchButton = NSButton(title: "Find in Files", target: nil, action: nil)
    private let clearButton = NSButton(title: "Clear", target: nil, action: nil)
    private let dockButton = NSButton(title: "Dock Right", target: nil, action: nil)
    private let closeButton = NSButton()
    let statusLabel = NSTextField(labelWithString: "")
    private let scrollView = NSScrollView()
    let tableView = NSTableView()

    var onOpenLocation: ((String, Int) -> Void)?
    var onDockChanged: ((DockSide) -> Void)?
    var onClose: (() -> Void)?

    init(workspace: Workspace) {
        self.workspace = workspace
        super.init(nibName: nil, bundle: nil)
    }

    @available(*, unavailable)
    required init?(coder _: NSCoder) {
        fatalError("init(coder:) is not supported")
    }

    override func loadView() {
        view = NSView()
        view.isHidden = true
    }

    override func viewDidLoad() {
        super.viewDidLoad()
        setUpControls()
        setUpTable()
        setUpConstraints()
    }

    private func setUpControls() {
        headerBar.translatesAutoresizingMaskIntoConstraints = false
        queryField.placeholderString = "Find in Files…"
        queryField.target = self
        queryField.action = #selector(searchClicked(_:))
        queryField.translatesAutoresizingMaskIntoConstraints = false

        folderField.placeholderString = "Folder path"
        folderField.font = NSFont.systemFont(ofSize: 11)
        folderField.translatesAutoresizingMaskIntoConstraints = false

        matchCaseCheck.controlSize = .small
        matchCaseCheck.toolTip = "Match Case"
        matchCaseCheck.translatesAutoresizingMaskIntoConstraints = false

        searchButton.controlSize = .small
        searchButton.target = self
        searchButton.action = #selector(searchClicked(_:))
        searchButton.translatesAutoresizingMaskIntoConstraints = false

        clearButton.controlSize = .small
        clearButton.target = self
        clearButton.action = #selector(clearClicked(_:))
        clearButton.translatesAutoresizingMaskIntoConstraints = false

        dockButton.controlSize = .small
        dockButton.target = self
        dockButton.action = #selector(toggleDockClicked(_:))
        dockButton.translatesAutoresizingMaskIntoConstraints = false

        closeButton.isBordered = false
        closeButton.image = NSImage(systemSymbolName: "xmark", accessibilityDescription: "Hide Output")
        closeButton.target = self
        closeButton.action = #selector(closeClicked(_:))
        closeButton.translatesAutoresizingMaskIntoConstraints = false

        statusLabel.font = NSFont.systemFont(ofSize: 11)
        statusLabel.textColor = .secondaryLabelColor
        statusLabel.translatesAutoresizingMaskIntoConstraints = false

        for sub in [queryField, folderField, matchCaseCheck, searchButton, clearButton, dockButton,
                    closeButton] as [NSView]
        {
            headerBar.addSubview(sub)
        }
    }

    private func setUpTable() {
        let column = NSTableColumn(identifier: NSUserInterfaceItemIdentifier("output"))
        column.resizingMask = .autoresizingMask
        tableView.addTableColumn(column)
        tableView.headerView = nil
        tableView.rowHeight = 19
        tableView.usesAlternatingRowBackgroundColors = true
        tableView.dataSource = self
        tableView.delegate = self
        tableView.target = self
        tableView.doubleAction = #selector(rowActivated(_:))

        scrollView.documentView = tableView
        scrollView.hasVerticalScroller = true
        scrollView.hasHorizontalScroller = true
        scrollView.borderType = .noBorder
        scrollView.translatesAutoresizingMaskIntoConstraints = false
    }

    private func setUpConstraints() {
        let topDivider = NSBox()
        topDivider.boxType = .separator
        topDivider.translatesAutoresizingMaskIntoConstraints = false

        view.addSubview(topDivider)
        view.addSubview(headerBar)
        view.addSubview(scrollView)
        view.addSubview(statusLabel)

        let height = headerBar.heightAnchor.constraint(equalToConstant: 32)
        headerHeightConstraint = height

        NSLayoutConstraint.activate([
            topDivider.topAnchor.constraint(equalTo: view.topAnchor),
            topDivider.leadingAnchor.constraint(equalTo: view.leadingAnchor),
            topDivider.trailingAnchor.constraint(equalTo: view.trailingAnchor),

            headerBar.topAnchor.constraint(equalTo: topDivider.bottomAnchor),
            headerBar.leadingAnchor.constraint(equalTo: view.leadingAnchor),
            headerBar.trailingAnchor.constraint(equalTo: view.trailingAnchor),
            height,

            scrollView.topAnchor.constraint(equalTo: headerBar.bottomAnchor),
            scrollView.leadingAnchor.constraint(equalTo: view.leadingAnchor),
            scrollView.trailingAnchor.constraint(equalTo: view.trailingAnchor),
            scrollView.bottomAnchor.constraint(equalTo: statusLabel.topAnchor),

            statusLabel.leadingAnchor.constraint(equalTo: view.leadingAnchor, constant: 8),
            statusLabel.trailingAnchor.constraint(equalTo: view.trailingAnchor, constant: -8),
            statusLabel.bottomAnchor.constraint(equalTo: view.bottomAnchor, constant: -4),
            statusLabel.heightAnchor.constraint(equalToConstant: 18),
        ])
        applyHeaderLayout()
    }

    private func applyHeaderLayout() {
        NSLayoutConstraint.deactivate(headerLayoutConstraints)
        if dockSide == .right {
            headerHeightConstraint?.constant = 62
            dockButton.title = "Bottom"
            headerLayoutConstraints = [
                queryField.topAnchor.constraint(equalTo: headerBar.topAnchor, constant: 5),
                queryField.leadingAnchor.constraint(equalTo: headerBar.leadingAnchor, constant: 8),
                queryField.trailingAnchor.constraint(equalTo: matchCaseCheck.leadingAnchor, constant: -6),

                matchCaseCheck.centerYAnchor.constraint(equalTo: queryField.centerYAnchor),
                matchCaseCheck.trailingAnchor.constraint(equalTo: closeButton.leadingAnchor, constant: -6),

                closeButton.trailingAnchor.constraint(equalTo: headerBar.trailingAnchor, constant: -8),
                closeButton.centerYAnchor.constraint(equalTo: queryField.centerYAnchor),
                closeButton.widthAnchor.constraint(equalToConstant: 20),
                closeButton.heightAnchor.constraint(equalToConstant: 20),

                folderField.topAnchor.constraint(equalTo: queryField.bottomAnchor, constant: 6),
                folderField.leadingAnchor.constraint(equalTo: headerBar.leadingAnchor, constant: 8),
                folderField.trailingAnchor.constraint(equalTo: searchButton.leadingAnchor, constant: -6),

                searchButton.centerYAnchor.constraint(equalTo: folderField.centerYAnchor),
                searchButton.trailingAnchor.constraint(equalTo: clearButton.leadingAnchor, constant: -4),

                clearButton.centerYAnchor.constraint(equalTo: folderField.centerYAnchor),
                clearButton.trailingAnchor.constraint(equalTo: dockButton.leadingAnchor, constant: -4),

                dockButton.centerYAnchor.constraint(equalTo: folderField.centerYAnchor),
                dockButton.trailingAnchor.constraint(equalTo: headerBar.trailingAnchor, constant: -8),
            ]
        } else {
            headerHeightConstraint?.constant = 32
            dockButton.title = "Dock Right"
            headerLayoutConstraints = [
                queryField.leadingAnchor.constraint(equalTo: headerBar.leadingAnchor, constant: 8),
                queryField.centerYAnchor.constraint(equalTo: headerBar.centerYAnchor),
                queryField.widthAnchor.constraint(equalToConstant: 180),

                folderField.leadingAnchor.constraint(equalTo: queryField.trailingAnchor, constant: 6),
                folderField.centerYAnchor.constraint(equalTo: headerBar.centerYAnchor),
                folderField.trailingAnchor.constraint(equalTo: matchCaseCheck.leadingAnchor, constant: -6),

                matchCaseCheck.centerYAnchor.constraint(equalTo: headerBar.centerYAnchor),
                matchCaseCheck.trailingAnchor.constraint(equalTo: searchButton.leadingAnchor, constant: -6),

                searchButton.centerYAnchor.constraint(equalTo: headerBar.centerYAnchor),
                searchButton.trailingAnchor.constraint(equalTo: clearButton.leadingAnchor, constant: -6),

                clearButton.centerYAnchor.constraint(equalTo: headerBar.centerYAnchor),
                clearButton.trailingAnchor.constraint(equalTo: dockButton.leadingAnchor, constant: -6),

                dockButton.centerYAnchor.constraint(equalTo: headerBar.centerYAnchor),
                dockButton.trailingAnchor.constraint(equalTo: closeButton.leadingAnchor, constant: -6),

                closeButton.trailingAnchor.constraint(equalTo: headerBar.trailingAnchor, constant: -8),
                closeButton.centerYAnchor.constraint(equalTo: headerBar.centerYAnchor),
                closeButton.widthAnchor.constraint(equalToConstant: 20),
                closeButton.heightAnchor.constraint(equalToConstant: 20),
            ]
        }
        NSLayoutConstraint.activate(headerLayoutConstraints)
    }

    func show(defaultFolder: String) {
        if folderField.stringValue.isEmpty {
            folderField.stringValue = defaultFolder
        }
        view.isHidden = false
        view.window?.makeFirstResponder(queryField)
    }

    func appendLine(_ line: String) {
        lines.append(line)
        tableView.reloadData()
    }

    func clearOutput() {
        searchTask?.cancel()
        searchTask = nil
        lastMessageRow = -1
        lines.removeAll()
        tableView.reloadData()
        statusLabel.stringValue = ""
        searchButton.title = "Find in Files"
    }

    func startFindInFiles(query: String, folder: String, matchCase: Bool) {
        let trimmed = query.trimmingCharacters(in: .whitespacesAndNewlines)
        guard !trimmed.isEmpty, !folder.isEmpty else { return }
        clearOutput()
        statusLabel.stringValue = "Searching \(folder)…"
        searchButton.title = "Stop"

        searchTask = Task.detached(priority: .userInitiated) { [weak self] in
            let hits = Self.runSearch(rootFolder: folder, needle: trimmed, matchCase: matchCase)
            await MainActor.run {
                guard let self, !Task.isCancelled else { return }
                self.lines = hits.lines
                self.tableView.reloadData()
                self.statusLabel.stringValue = "Found \(hits.lines.count) matches across \(hits.filesScanned) files."
                self.searchButton.title = "Find in Files"
                self.searchTask = nil
            }
        }
    }

    @objc private func rowActivated(_: Any?) {
        let row = tableView.selectedRow
        guard lines.indices.contains(row), let loc = resolveLocation(for: lines[row]) else { return }
        lastMessageRow = row
        onOpenLocation?(loc.path, loc.line)
    }

    @objc private func searchClicked(_: Any?) {
        if searchTask != nil {
            searchTask?.cancel()
            searchTask = nil
            searchButton.title = "Find in Files"
            statusLabel.stringValue = "Search cancelled."
            return
        }
        let folder = folderField.stringValue.isEmpty
            ? workspace.state(of: workspace.activeSide).location
            : folderField.stringValue
        folderField.stringValue = folder
        startFindInFiles(query: queryField.stringValue, folder: folder, matchCase: matchCaseCheck.state == .on)
    }

    @objc private func clearClicked(_: Any?) { clearOutput() }
    @objc private func closeClicked(_: Any?) { view.isHidden = true; onClose?() }

    @objc private func toggleDockClicked(_: Any?) {
        dockSide = dockSide == .bottom ? .right : .bottom
        applyHeaderLayout()
        onDockChanged?(dockSide)
    }
}

extension OutputPaneController: NSTableViewDataSource, NSTableViewDelegate {
    private nonisolated static func runSearch(rootFolder: String, needle: String, matchCase: Bool)
        -> (lines: [String], filesScanned: Int)
    {
        let skipped: Set = [".git", ".vs", "bin", "obj", "build", "node_modules", "packages", "DerivedData"]
        let maxHits = 2000
        let maxBytes = 16 * 1024 * 1024
        let needleCmp = matchCase ? needle : needle.lowercased()
        var results: [String] = []
        var scanned = 0
        let rootURL = URL(fileURLWithPath: rootFolder)
        guard let enumerator = FileManager.default.enumerator(
            at: rootURL,
            includingPropertiesForKeys: [.isDirectoryKey, .fileSizeKey],
            options: [.skipsPackageDescendants]
        ) else {
            return ([], 0)
        }

        while let url = enumerator.nextObject() as? URL {
            if Task.isCancelled || results.count >= maxHits {
                break
            }
            let values = try? url.resourceValues(forKeys: [.isDirectoryKey, .fileSizeKey])
            if values?.isDirectory == true {
                if skipped.contains(url.lastPathComponent) {
                    enumerator.skipDescendants()
                }
                continue
            }
            guard let size = values?.fileSize, size > 0, size <= maxBytes, let data = try? Data(
                contentsOf: url,
                options: [.mappedIfSafe]
            ) else { continue }
            let probeCount = min(data.count, 1024)
            if data.prefix(probeCount).contains(0) { continue } // skip binary files
            guard let text = String(data: data, encoding: .utf8) else { continue }
            scanned += 1

            var lineNum = 0
            text.enumerateLines { line, stop in
                lineNum += 1
                let haystack = matchCase ? line : line.lowercased()
                if haystack.contains(needleCmp) {
                    let snippet = line.trimmingCharacters(in: .whitespaces)
                    results.append("\(url.path)(\(lineNum)): \(snippet)")
                    if results.count >= maxHits {
                        stop = true
                    }
                }
            }
        }
        return (results, scanned)
    }

    func numberOfRows(in _: NSTableView) -> Int {
        lines.count
    }

    func tableView(_: NSTableView, viewFor _: NSTableColumn?, row: Int) -> NSView? {
        let id = NSUserInterfaceItemIdentifier("OutputCell")
        let label = (tableView.makeView(withIdentifier: id, owner: self) as? NSTextField)
            ?? NSTextField(labelWithString: "")
        label.identifier = id
        label.font = NSFont.monospacedSystemFont(ofSize: 11, weight: .regular)
        label.lineBreakMode = .byTruncatingTail
        label.stringValue = lines[row]
        return label
    }
}
