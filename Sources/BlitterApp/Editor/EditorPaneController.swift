import AppKit
import BlitterModel

/// Manages one side's integrated Scintilla/Lexilla editor pane with a 3-row layout matching Windows:
/// top icon action toolbar, Scintilla editor canvas (with drag-drop & context menu), and bottom
/// status bar (`Ln/Col`, colored `LARGE FILE` / `FILTERED` pills, EOL/UTF-8/Language).
@MainActor
final class EditorPaneController: NSViewController {
    static let largeFileThresholdBytes: UInt64 = 20 * 1024 * 1024

    let side: Side
    let workspace: Workspace
    let host = BlitterScintillaHost(frame: .zero)
    let tabBar = EditorTabBarView()

    var tabs: [EditorDocumentTab] = []
    var activeTabIndex = 0
    var untitledCounter = 0
    var loadingPaths: Set<String> = []
    var pendingGotoLines: [String: Int] = [:]
    var isCheckingExternalChanges = false
    var isRestoringTabs = false

    let topToolbar = NSView()
    let incrementalSearchBar = EditorIncrementalSearchBar()
    var incrementalSearchHeightConstraint: NSLayoutConstraint?
    var incrementalSearchAnchor = 0
    private let toolbarStack = NSStackView()
    private let wrapButton = NSButton()
    private let whitespaceButton = NSButton()
    private let showAllLinesButton = NSButton(title: "Show All Lines", target: nil, action: nil)

    let statusBar = NSView()
    let positionLabel = NSTextField(labelWithString: "Ln 1, Col 1")
    let largeFileBadge = NSTextField(labelWithString: " LARGE FILE ")
    let filteredBadge = NSButton(title: "", target: nil, action: nil)
    let infoLabel = NSTextField(labelWithString: "LF  UTF-8  Plain Text")

    var appliedThemeKey = ""
    var renderedPalette: Palette?
    var useMonospacedFont = true

    var onRequestFind: ((EditorPaneController) -> Void)?
    var onRequestReplace: ((EditorPaneController) -> Void)?
    var onRequestFilterLines: ((EditorPaneController) -> Void)?
    var onToggleOutputPane: (() -> Void)?
    var onTabsChanged: (() -> Void)?

    init(workspace: Workspace, side: Side) {
        self.workspace = workspace
        self.side = side
        super.init(nibName: nil, bundle: nil)
    }

    @available(*, unavailable)
    required init?(coder _: NSCoder) {
        fatalError("init(coder:) is not supported")
    }

    isolated deinit {
        for tab in tabs {
            if let ptr = tab.docPtr {
                host.releaseDocumentPointer(ptr)
            }
        }
    }

    override func loadView() {
        view = NSView()
    }

    override func viewDidLoad() {
        super.viewDidLoad()
        setUpHostCallbacks()
        setUpIncrementalSearchCallbacks()
        setUpTabBarCallbacks()
        setUpTopToolbar()
        setUpStatusBar()
        setUpLayoutConstraints()
        newUntitledDocument()
    }

    private func setUpHostCallbacks() {
        host.onModified = { [weak self] isDirty in
            guard let self, activeTabIndex < tabs.count else { return }
            if tabs[activeTabIndex].isDirty != isDirty {
                tabs[activeTabIndex].isDirty = isDirty
                refreshTabBar()
            }
        }
        host.onUpdateUI = { [weak self] line, col, _, selLen in
            guard let self else { return }
            if tabs.indices.contains(activeTabIndex) {
                tabs[activeTabIndex].lastCursorLine = max(1, line)
            }
            updatePositionLabel(line: line, column: col, selectionLength: selLen)
        }
        host.onFocus = { [weak self] in
            guard let self else { return }
            workspace.perform(.activate(side))
        }
        host.onFilesDropped = { [weak self] paths in
            for path in paths {
                self?.openFile(path: path)
            }
        }
        host.contextMenuProvider = { [weak self] in
            self?.makeEditorContextMenu()
        }
    }

    private func setUpTabBarCallbacks() {
        tabBar.onSelectTab = { [weak self] idx in
            guard let self else { return }
            workspace.perform(.activate(side))
            selectTab(at: idx)
        }
        tabBar.onCloseTab = { [weak self] idx in self?.closeTab(at: idx) }
        tabBar.onCloseOtherTabs = { [weak self] keep in self?.closeOtherTabs(keepIndex: keep) }
        tabBar.onNewDocument = { [weak self] in
            guard let self else { return }
            workspace.perform(.activate(side))
            newUntitledDocument()
        }
        tabBar.onSaveDocument = { [weak self] in self?.saveActiveDocument(saveAs: false) }
    }

    private func setUpTopToolbar() {
        topToolbar.translatesAutoresizingMaskIntoConstraints = false
        topToolbar.wantsLayer = true
        toolbarStack.orientation = .horizontal
        toolbarStack.spacing = 4
        toolbarStack.alignment = .centerY
        toolbarStack.translatesAutoresizingMaskIntoConstraints = false

        addIconButton(symbol: "doc.badge.plus", tip: "New File (⌘T)", action: #selector(newDocumentClicked(_:)))
        addIconButton(symbol: "folder", tip: "Open File… (⌘O)", action: #selector(openFileClicked(_:)))
        addIconButton(symbol: "square.and.arrow.down", tip: "Save (⌘S)", action: #selector(saveClicked(_:)))
        addToolbarSeparator()
        addIconButton(symbol: "magnifyingglass", tip: "Find (⌘F)", action: #selector(findClicked(_:)))
        addIconButton(symbol: "arrow.2.squarepath", tip: "Replace (⌥⌘F)", action: #selector(replaceClicked(_:)))
        addIconButton(symbol: "line.3.horizontal.decrease.circle", tip: "Filter Lines (⇧⌘L)",
                      action: #selector(filterClicked(_:)))
        addToolbarSeparator()
        configureToggle(wrapButton, symbol: "text.word.spacing", tip: "Toggle Word Wrap (⌥Z)",
                        action: #selector(toggleWrapClicked(_:)))
        configureToggle(whitespaceButton, symbol: "paragraphsign", tip: "Show Whitespace",
                        action: #selector(toggleWhitespaceClicked(_:)))
        addIconButton(symbol: "terminal", tip: "Toggle Output / Find in Files (⇧⌘O)",
                      action: #selector(outputClicked(_:)))

        showAllLinesButton.bezelStyle = .inline
        showAllLinesButton.controlSize = .small
        showAllLinesButton.font = NSFont.systemFont(ofSize: 10, weight: .semibold)
        showAllLinesButton.target = self
        showAllLinesButton.action = #selector(showAllLinesClicked(_:))
        showAllLinesButton.isHidden = true
        toolbarStack.addArrangedSubview(showAllLinesButton)

        let bottomSep = NSBox()
        bottomSep.boxType = .separator
        bottomSep.translatesAutoresizingMaskIntoConstraints = false
        topToolbar.addSubview(toolbarStack)
        topToolbar.addSubview(bottomSep)
        NSLayoutConstraint.activate([
            toolbarStack.leadingAnchor.constraint(equalTo: topToolbar.leadingAnchor, constant: 8),
            toolbarStack.centerYAnchor.constraint(equalTo: topToolbar.centerYAnchor),
            bottomSep.leadingAnchor.constraint(equalTo: topToolbar.leadingAnchor),
            bottomSep.trailingAnchor.constraint(equalTo: topToolbar.trailingAnchor),
            bottomSep.bottomAnchor.constraint(equalTo: topToolbar.bottomAnchor),
        ])
    }

    private func setUpStatusBar() {
        host.translatesAutoresizingMaskIntoConstraints = false
        statusBar.translatesAutoresizingMaskIntoConstraints = false
        statusBar.wantsLayer = true

        positionLabel.font = NSFont.monospacedDigitSystemFont(ofSize: 11, weight: .regular)
        positionLabel.translatesAutoresizingMaskIntoConstraints = false

        largeFileBadge.font = NSFont.systemFont(ofSize: 10, weight: .semibold)
        largeFileBadge.textColor = .white
        largeFileBadge.wantsLayer = true
        largeFileBadge.layer?.backgroundColor = NSColor.systemPurple.cgColor
        largeFileBadge.layer?.cornerRadius = 3
        largeFileBadge.isHidden = true
        largeFileBadge.translatesAutoresizingMaskIntoConstraints = false

        filteredBadge.bezelStyle = .inline
        filteredBadge.font = NSFont.systemFont(ofSize: 10, weight: .semibold)
        filteredBadge.contentTintColor = .systemOrange
        filteredBadge.target = self
        filteredBadge.action = #selector(showAllLinesClicked(_:))
        filteredBadge.toolTip = "Click to Show All Lines"
        filteredBadge.isHidden = true
        filteredBadge.translatesAutoresizingMaskIntoConstraints = false

        infoLabel.font = NSFont.systemFont(ofSize: 11, weight: .regular)
        infoLabel.textColor = .secondaryLabelColor
        infoLabel.translatesAutoresizingMaskIntoConstraints = false
    }

    private func setUpLayoutConstraints() {
        let sep = NSBox()
        sep.boxType = .separator
        sep.translatesAutoresizingMaskIntoConstraints = false

        for sub in [sep, positionLabel, filteredBadge, largeFileBadge, infoLabel] as [NSView] {
            statusBar.addSubview(sub)
        }
        incrementalSearchBar.translatesAutoresizingMaskIntoConstraints = false
        view.addSubview(topToolbar)
        view.addSubview(incrementalSearchBar)
        view.addSubview(host)
        view.addSubview(statusBar)

        let incHeight = incrementalSearchBar.heightAnchor.constraint(equalToConstant: 0)
        incrementalSearchHeightConstraint = incHeight

        NSLayoutConstraint.activate([
            topToolbar.topAnchor.constraint(equalTo: view.topAnchor),
            topToolbar.leadingAnchor.constraint(equalTo: view.leadingAnchor),
            topToolbar.trailingAnchor.constraint(equalTo: view.trailingAnchor),
            topToolbar.heightAnchor.constraint(equalToConstant: 28),

            incrementalSearchBar.topAnchor.constraint(equalTo: topToolbar.bottomAnchor),
            incrementalSearchBar.leadingAnchor.constraint(equalTo: view.leadingAnchor),
            incrementalSearchBar.trailingAnchor.constraint(equalTo: view.trailingAnchor),
            incHeight,

            host.topAnchor.constraint(equalTo: incrementalSearchBar.bottomAnchor),
            host.leadingAnchor.constraint(equalTo: view.leadingAnchor),
            host.trailingAnchor.constraint(equalTo: view.trailingAnchor),
            host.bottomAnchor.constraint(equalTo: statusBar.topAnchor),

            statusBar.leadingAnchor.constraint(equalTo: view.leadingAnchor),
            statusBar.trailingAnchor.constraint(equalTo: view.trailingAnchor),
            statusBar.bottomAnchor.constraint(equalTo: view.bottomAnchor),
            statusBar.heightAnchor.constraint(equalToConstant: 26),

            sep.topAnchor.constraint(equalTo: statusBar.topAnchor),
            sep.leadingAnchor.constraint(equalTo: statusBar.leadingAnchor),
            sep.trailingAnchor.constraint(equalTo: statusBar.trailingAnchor),

            positionLabel.leadingAnchor.constraint(equalTo: statusBar.leadingAnchor, constant: 8),
            positionLabel.centerYAnchor.constraint(equalTo: statusBar.centerYAnchor),

            infoLabel.trailingAnchor.constraint(equalTo: statusBar.trailingAnchor, constant: -8),
            infoLabel.centerYAnchor.constraint(equalTo: statusBar.centerYAnchor),

            largeFileBadge.trailingAnchor.constraint(equalTo: infoLabel.leadingAnchor, constant: -8),
            largeFileBadge.centerYAnchor.constraint(equalTo: statusBar.centerYAnchor),

            filteredBadge.trailingAnchor.constraint(equalTo: largeFileBadge.leadingAnchor, constant: -8),
            filteredBadge.centerYAnchor.constraint(equalTo: statusBar.centerYAnchor),
        ])
    }

    private func addIconButton(symbol: String, tip: String, action: Selector) {
        let button = NSButton()
        button.isBordered = false
        button.image = NSImage(systemSymbolName: symbol, accessibilityDescription: tip)
        button.symbolConfiguration = NSImage.SymbolConfiguration(pointSize: 12, weight: .regular)
        button.toolTip = tip
        button.target = self
        button.action = action
        button.widthAnchor.constraint(equalToConstant: 24).isActive = true
        button.heightAnchor.constraint(equalToConstant: 22).isActive = true
        toolbarStack.addArrangedSubview(button)
    }

    private func configureToggle(_ button: NSButton, symbol: String, tip: String, action: Selector) {
        button.setButtonType(.toggle)
        button.bezelStyle = .recessed
        button.isBordered = false
        button.image = NSImage(systemSymbolName: symbol, accessibilityDescription: tip)
        button.symbolConfiguration = NSImage.SymbolConfiguration(pointSize: 12, weight: .regular)
        button.toolTip = tip
        button.target = self
        button.action = action
        button.widthAnchor.constraint(equalToConstant: 24).isActive = true
        button.heightAnchor.constraint(equalToConstant: 22).isActive = true
        toolbarStack.addArrangedSubview(button)
    }

    private func addToolbarSeparator() {
        let sep = NSBox()
        sep.boxType = .separator
        sep.widthAnchor.constraint(equalToConstant: 1).isActive = true
        sep.heightAnchor.constraint(equalToConstant: 14).isActive = true
        toolbarStack.addArrangedSubview(sep)
    }
}

extension EditorPaneController {
    func render() {
        let appearance = view.window?.effectiveAppearance ?? NSApp.effectiveAppearance
        let palette = Palette(workspace.shownTheme, appearance: appearance)
        renderedPalette = palette
        let surface = palette.isThemed ? palette.color(.stripe).cgColor : nil
        topToolbar.layer?.backgroundColor = surface
        topToolbar.appearance = palette.appearance
        incrementalSearchBar.applyPalette(palette)
        statusBar.layer?.backgroundColor = surface
        statusBar.appearance = palette.appearance
        applyThemeAndLexer()
        refreshTabBar()
    }

    func applyThemeAndLexer() {
        guard let tab = activeTab else { return }
        let appearance = view.window?.effectiveAppearance ?? NSApp.effectiveAppearance
        let fontName = EditorThemeHelper.editorFontName(from: workspace.settings.font,
                                                        monospaced: useMonospacedFont)
        let fontSize = EditorThemeHelper.fontSize(from: workspace.settings.font)
        let rgb16 = EditorThemeHelper.base16RGB(from: workspace.shownTheme, appearance: appearance)
        let key = "\(rgb16.map(\.uint32Value))|\(fontName)|\(fontSize)|\(tab.lexerName)|\(tab.isLargeFile)"
        guard key != appliedThemeKey else { return }
        appliedThemeKey = key
        host.applyBase16Palette(rgb16, fontName: fontName, fontSize: fontSize,
                                lexerName: tab.lexerName, isLargeFile: tab.isLargeFile)
    }

    func refreshTabBar() {
        tabBar.update(tabs: tabs, activeIndex: activeTabIndex,
                      isActiveSide: workspace.activeSide == side, palette: renderedPalette)
    }

    func updatePositionLabel(line: Int, column: Int, selectionLength: Int) {
        positionLabel.stringValue = selectionLength > 0
            ? "Ln \(line), Col \(column) (\(selectionLength) sel)"
            : "Ln \(line), Col \(column)"
    }

    func updateStatusBar() {
        guard let tab = activeTab else { return }
        updatePositionLabel(line: host.currentLine, column: host.currentColumn, selectionLength: host.selectionLength)
        largeFileBadge.isHidden = !tab.isLargeFile
        let isFiltered = tab.filterPattern != nil
        showAllLinesButton.isHidden = !isFiltered
        filteredBadge.isHidden = !isFiltered
        if isFiltered {
            filteredBadge.title = "FILTERED (\(tab.filteredVisibleLines) / \(tab.filteredTotalLines) lines) ×"
        }
        wrapButton.state = host.wordWrap ? .on : .off
        wrapButton.contentTintColor = host.wordWrap ? .controlAccentColor : nil
        whitespaceButton.state = host.showWhitespace ? .on : .off
        whitespaceButton.contentTintColor = host.showWhitespace ? .controlAccentColor : nil
        let lang = tab.isLargeFile ? "Large File" : BlitterScintillaHost.displayName(forLexer: tab.lexerName)
        let roTag = tab.isReadOnly ? "RO  " : ""
        infoLabel.stringValue = "\(roTag)\(tab.eolLabel)  \(tab.encodingLabel)  \(lang)"
    }

    @objc func newDocumentClicked(_: Any?) { newUntitledDocument() }
    @objc func openFileClicked(_: Any?) { openFileDialog() }
    @objc func saveClicked(_: Any?) { saveActiveDocument(saveAs: false) }
    @objc func saveAsClicked(_: Any?) { saveActiveDocument(saveAs: true) }
    @objc func findClicked(_: Any?) { onRequestFind?(self) }
    @objc func replaceClicked(_: Any?) { onRequestReplace?(self) }
    @objc func filterClicked(_: Any?) { onRequestFilterLines?(self) }
    @objc func showAllLinesClicked(_: Any?) { showAllLines() }
    @objc func outputClicked(_: Any?) { onToggleOutputPane?() }

    @objc func toggleWrapClicked(_: Any?) {
        host.wordWrap.toggle()
        updateStatusBar()
    }

    @objc func toggleWhitespaceClicked(_: Any?) {
        host.showWhitespace.toggle()
        updateStatusBar()
    }
}
