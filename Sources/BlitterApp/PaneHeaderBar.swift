import AppKit
import BlitterModel

/// Per-side header bar showing file tabs (`+`, close `×`, context menu) and the `[Files | Editor]`
/// mode switcher.
@MainActor
final class PaneHeaderBar: NSView {
    private let side: Side
    private let workspace: Workspace

    private let activeBar = NSView()
    private let tabsScroll = NSScrollView()
    private let tabsStack = NSStackView()
    private let addTabButton = NSButton()
    private let modeControl = NSSegmentedControl(labels: ["Files", "Editor"], trackingMode: .selectOne,
                                                 target: nil, action: nil)
    private let singlePaneButton = NSButton()
    private let divider = NSBox()

    private var renderedTitles: [String] = []
    private var renderedActiveIndex = -1
    private var renderedMode: PaneMode = .files
    private var renderedLayout: SplitLayoutMode = .dual
    private var renderedIsActiveSide = false
    private var renderedPalette: Palette?

    /// Optional callback when the side is in `.editor` mode and the editor supplies its own tab bar.
    var editorBarView: NSView? {
        didSet {
            oldValue?.removeFromSuperview()
            if let editorBarView {
                editorBarView.translatesAutoresizingMaskIntoConstraints = false
                addSubview(editorBarView)
                NSLayoutConstraint.activate([
                    editorBarView.leadingAnchor.constraint(equalTo: leadingAnchor, constant: 6),
                    editorBarView.trailingAnchor.constraint(equalTo: modeControl.leadingAnchor, constant: -8),
                    editorBarView.centerYAnchor.constraint(equalTo: centerYAnchor),
                    editorBarView.heightAnchor.constraint(equalToConstant: 24),
                ])
            }
            updateVisibilityForMode()
        }
    }

    init(workspace: Workspace, side: Side) {
        self.workspace = workspace
        self.side = side
        super.init(frame: .zero)
        wantsLayer = true
        setUpViews()
    }

    @available(*, unavailable)
    required init?(coder _: NSCoder) {
        fatalError("init(coder:) is not supported")
    }

    private func setUpViews() {
        activeBar.wantsLayer = true
        activeBar.translatesAutoresizingMaskIntoConstraints = false

        tabsStack.orientation = .horizontal
        tabsStack.spacing = 4
        tabsStack.alignment = .centerY
        tabsStack.translatesAutoresizingMaskIntoConstraints = false

        tabsScroll.drawsBackground = false
        tabsScroll.hasHorizontalScroller = false
        tabsScroll.hasVerticalScroller = false
        tabsScroll.borderType = .noBorder
        tabsScroll.documentView = tabsStack
        tabsScroll.translatesAutoresizingMaskIntoConstraints = false

        addTabButton.bezelStyle = .inline
        addTabButton.isBordered = false
        addTabButton.image = NSImage(systemSymbolName: "plus", accessibilityDescription: "New Tab")
        addTabButton.toolTip = "New Tab (⌘T)"
        addTabButton.target = self
        addTabButton.action = #selector(addTabClicked(_:))
        addTabButton.translatesAutoresizingMaskIntoConstraints = false

        modeControl.controlSize = .small
        modeControl.segmentStyle = .rounded
        modeControl.target = self
        modeControl.action = #selector(modeChanged(_:))
        modeControl.translatesAutoresizingMaskIntoConstraints = false

        singlePaneButton.isBordered = false
        singlePaneButton.image = NSImage(systemSymbolName: "arrow.up.left.and.arrow.down.right",
                                         accessibilityDescription: "Toggle Single Pane")
        singlePaneButton.symbolConfiguration = NSImage.SymbolConfiguration(pointSize: 10, weight: .medium)
        singlePaneButton.toolTip = "Maximize / Restore Pane (⌘\\)"
        singlePaneButton.target = self
        singlePaneButton.action = #selector(toggleSinglePaneClicked(_:))
        singlePaneButton.translatesAutoresizingMaskIntoConstraints = false

        divider.boxType = .separator
        divider.translatesAutoresizingMaskIntoConstraints = false

        for subview in [activeBar, tabsScroll, addTabButton, modeControl, singlePaneButton, divider] as [NSView] {
            addSubview(subview)
        }
        setUpConstraints()
    }

    private func setUpConstraints() {
        tabsScroll.setContentHuggingPriority(.defaultLow, for: .horizontal)
        tabsScroll.setContentCompressionResistancePriority(.defaultLow, for: .horizontal)
        modeControl.setContentCompressionResistancePriority(.required, for: .horizontal)
        singlePaneButton.setContentCompressionResistancePriority(.required, for: .horizontal)
        addTabButton.setContentCompressionResistancePriority(.required, for: .horizontal)
        NSLayoutConstraint.activate([
            heightAnchor.constraint(equalToConstant: 32),
            activeBar.topAnchor.constraint(equalTo: topAnchor),
            activeBar.leadingAnchor.constraint(equalTo: leadingAnchor),
            activeBar.trailingAnchor.constraint(equalTo: trailingAnchor),
            activeBar.heightAnchor.constraint(equalToConstant: 2),

            tabsScroll.leadingAnchor.constraint(equalTo: leadingAnchor, constant: 6),
            tabsScroll.centerYAnchor.constraint(equalTo: centerYAnchor),
            tabsScroll.heightAnchor.constraint(equalToConstant: 24),
            tabsScroll.trailingAnchor.constraint(equalTo: addTabButton.leadingAnchor, constant: -4),

            addTabButton.centerYAnchor.constraint(equalTo: centerYAnchor),
            addTabButton.widthAnchor.constraint(equalToConstant: 22),
            addTabButton.heightAnchor.constraint(equalToConstant: 22),
            addTabButton.trailingAnchor.constraint(equalTo: modeControl.leadingAnchor, constant: -8),

            modeControl.trailingAnchor.constraint(equalTo: singlePaneButton.leadingAnchor, constant: -6),
            modeControl.centerYAnchor.constraint(equalTo: centerYAnchor),

            singlePaneButton.trailingAnchor.constraint(equalTo: trailingAnchor, constant: -6),
            singlePaneButton.centerYAnchor.constraint(equalTo: centerYAnchor),
            singlePaneButton.widthAnchor.constraint(equalToConstant: 20),
            singlePaneButton.heightAnchor.constraint(equalToConstant: 20),

            divider.leadingAnchor.constraint(equalTo: leadingAnchor),
            divider.trailingAnchor.constraint(equalTo: trailingAnchor),
            divider.bottomAnchor.constraint(equalTo: bottomAnchor),
        ])
    }

    func render(palette: Palette?) {
        let mode = workspace.paneMode(of: side)
        let count = workspace.tabCount(of: side)
        let activeIndex = workspace.activeTabIndex(of: side)
        let isActiveSide = workspace.activeSide == side
        let titles = (0 ..< count).map { workspace.tabTitle(of: side, at: $0) }

        if mode != renderedMode {
            renderedMode = mode
            modeControl.selectedSegment = mode == .files ? 0 : 1
            updateVisibilityForMode()
        }

        if workspace.splitLayout != renderedLayout {
            renderedLayout = workspace.splitLayout
            let isMaximized = (renderedLayout == .singleLeft && side == .left)
                || (renderedLayout == .singleRight && side == .right)
            let symbol = isMaximized ? "arrow.down.right.and.arrow.up.left" : "arrow.up.left.and.arrow.down.right"
            singlePaneButton.image = NSImage(systemSymbolName: symbol, accessibilityDescription: "Toggle Single Pane")
        }

        let paletteChanged = palette != renderedPalette
        if paletteChanged {
            renderedPalette = palette
            layer?.backgroundColor = palette?.isThemed == true ? palette?.color(.stripe).cgColor : nil
            appearance = palette?.appearance
        }
        let accentColor: NSColor = if isActiveSide {
            (palette?.isThemed == true ? palette?.color(.selection) : nil) ?? .controlAccentColor
        } else {
            .clear
        }
        activeBar.layer?.backgroundColor = accentColor.cgColor

        if titles != renderedTitles || activeIndex != renderedActiveIndex
            || isActiveSide != renderedIsActiveSide || paletteChanged
        {
            renderedTitles = titles
            renderedActiveIndex = activeIndex
            renderedIsActiveSide = isActiveSide
            rebuildTabs(titles: titles, activeIndex: activeIndex, isActiveSide: isActiveSide, palette: palette)
        }
    }

    private func updateVisibilityForMode() {
        let isFiles = renderedMode == .files
        tabsScroll.isHidden = !isFiles
        addTabButton.isHidden = !isFiles
        editorBarView?.isHidden = isFiles
    }

    private func rebuildTabs(titles: [String], activeIndex: Int, isActiveSide: Bool, palette: Palette?) {
        for arranged in tabsStack.arrangedSubviews {
            tabsStack.removeArrangedSubview(arranged)
            arranged.removeFromSuperview()
        }
        let showClose = titles.count > 1
        for (index, title) in titles.enumerated() {
            let pill = TabPillView(
                index: index,
                title: title,
                tooltip: workspace.tabState(of: side, at: index).location,
                isActive: index == activeIndex,
                isActiveSide: isActiveSide,
                showClose: showClose,
                palette: palette,
                onSelect: { [weak self] idx in
                    guard let self else { return }
                    workspace.perform(.activate(side))
                    workspace.perform(.selectTab(side, index: idx))
                },
                onClose: { [weak self] idx in
                    guard let self else { return }
                    workspace.perform(.closeTab(side, index: idx))
                },
                onContextAction: { [weak self] action, idx in
                    guard let self else { return }
                    switch action {
                    case .newTab: workspace.perform(.newTab(side))
                    case .closeTab: workspace.perform(.closeTab(side, index: idx))
                    case .closeOtherTabs: workspace.perform(.closeOtherTabs(side, keepIndex: idx))
                    }
                }
            )
            tabsStack.addArrangedSubview(pill)
        }
    }

    @objc private func addTabClicked(_: Any?) {
        workspace.perform(.activate(side))
        workspace.perform(.newTab(side))
    }

    @objc private func modeChanged(_ sender: NSSegmentedControl) {
        let mode: PaneMode = sender.selectedSegment == 1 ? .editor : .files
        workspace.perform(.activate(side))
        workspace.perform(.setPaneMode(side, mode))
    }

    @objc private func toggleSinglePaneClicked(_: Any?) {
        workspace.perform(.activate(side))
        workspace.perform(.toggleSinglePane)
    }
}

private enum TabContextAction {
    case newTab
    case closeTab
    case closeOtherTabs
}

@MainActor
private final class TabPillView: NSView {
    private let index: Int
    private let showClose: Bool
    private let onSelect: (Int) -> Void
    private let onClose: (Int) -> Void
    private let onContextAction: (TabContextAction, Int) -> Void

    init(index: Int, title: String, tooltip: String, isActive: Bool, isActiveSide: Bool, showClose: Bool,
         palette: Palette?, onSelect: @escaping (Int) -> Void, onClose: @escaping (Int) -> Void,
         onContextAction: @escaping (TabContextAction, Int) -> Void)
    {
        self.index = index
        self.showClose = showClose
        self.onSelect = onSelect
        self.onClose = onClose
        self.onContextAction = onContextAction
        super.init(frame: .zero)
        wantsLayer = true
        layer?.cornerRadius = 5
        toolTip = tooltip
        translatesAutoresizingMaskIntoConstraints = false
        let fgColor = applyColors(isActive: isActive, isActiveSide: isActiveSide, palette: palette)
        setUpButtons(title: title, isActive: isActive, fgColor: fgColor)
    }

    private func applyColors(isActive: Bool, isActiveSide: Bool, palette: Palette?) -> NSColor {
        let bgColor: NSColor
        let fgColor: NSColor
        if isActive {
            if let palette, palette.isThemed {
                bgColor = isActiveSide ? palette.color(.selection) : palette.color(.background)
                fgColor = palette.color(.text)
            } else {
                bgColor = isActiveSide ? NSColor.controlAccentColor.withAlphaComponent(0.18)
                    : NSColor.quaternaryLabelColor
                fgColor = NSColor.labelColor
            }
        } else {
            bgColor = .clear
            fgColor = (palette?.isThemed == true ? palette?.color(.dimText) : nil) ?? NSColor.secondaryLabelColor
        }
        layer?.backgroundColor = bgColor.cgColor
        return fgColor
    }

    private func setUpButtons(title: String, isActive: Bool, fgColor: NSColor) {
        let titleButton = NSButton(title: title, target: self, action: #selector(selectClicked(_:)))
        titleButton.isBordered = false
        titleButton.font = NSFont.systemFont(ofSize: 11, weight: isActive ? .semibold : .regular)
        titleButton.contentTintColor = fgColor
        titleButton.lineBreakMode = .byTruncatingTail
        titleButton.translatesAutoresizingMaskIntoConstraints = false
        addSubview(titleButton)

        if showClose {
            let closeButton = NSButton()
            closeButton.isBordered = false
            closeButton.image = NSImage(systemSymbolName: "xmark", accessibilityDescription: "Close Tab")
            closeButton.symbolConfiguration = NSImage.SymbolConfiguration(pointSize: 8, weight: .medium)
            closeButton.contentTintColor = fgColor
            closeButton.target = self
            closeButton.action = #selector(closeClicked(_:))
            closeButton.translatesAutoresizingMaskIntoConstraints = false
            addSubview(closeButton)

            NSLayoutConstraint.activate([
                heightAnchor.constraint(equalToConstant: 22),
                titleButton.leadingAnchor.constraint(equalTo: leadingAnchor, constant: 8),
                titleButton.centerYAnchor.constraint(equalTo: centerYAnchor),
                titleButton.widthAnchor.constraint(lessThanOrEqualToConstant: 140),
                closeButton.leadingAnchor.constraint(equalTo: titleButton.trailingAnchor, constant: 4),
                closeButton.trailingAnchor.constraint(equalTo: trailingAnchor, constant: -5),
                closeButton.centerYAnchor.constraint(equalTo: centerYAnchor),
                closeButton.widthAnchor.constraint(equalToConstant: 14),
                closeButton.heightAnchor.constraint(equalToConstant: 14),
            ])
        } else {
            NSLayoutConstraint.activate([
                heightAnchor.constraint(equalToConstant: 22),
                titleButton.leadingAnchor.constraint(equalTo: leadingAnchor, constant: 8),
                titleButton.trailingAnchor.constraint(equalTo: trailingAnchor, constant: -8),
                titleButton.centerYAnchor.constraint(equalTo: centerYAnchor),
                titleButton.widthAnchor.constraint(lessThanOrEqualToConstant: 150),
            ])
        }
    }

    @available(*, unavailable)
    required init?(coder _: NSCoder) {
        fatalError("init(coder:) is not supported")
    }

    override func menu(for _: NSEvent) -> NSMenu? {
        let menu = NSMenu()
        let newItem = menu.addItem(withTitle: "New Tab", action: #selector(contextNewTab(_:)), keyEquivalent: "")
        newItem.target = self
        if showClose {
            let closeItem = menu.addItem(withTitle: "Close Tab", action: #selector(contextCloseTab(_:)),
                                         keyEquivalent: "")
            closeItem.target = self
            let closeOthers = menu.addItem(withTitle: "Close Other Tabs",
                                           action: #selector(contextCloseOtherTabs(_:)), keyEquivalent: "")
            closeOthers.target = self
        }
        return menu
    }

    @objc private func selectClicked(_: Any?) {
        onSelect(index)
    }

    @objc private func closeClicked(_: Any?) {
        onClose(index)
    }

    @objc private func contextNewTab(_: Any?) {
        onContextAction(.newTab, index)
    }

    @objc private func contextCloseTab(_: Any?) {
        onContextAction(.closeTab, index)
    }

    @objc private func contextCloseOtherTabs(_: Any?) {
        onContextAction(.closeOtherTabs, index)
    }
}
