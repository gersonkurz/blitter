import AppKit
import BlitterModel

/// State of one open document tab inside an `EditorPaneController`.
struct EditorDocumentTab {
    static let allEncodings: [(encoding: BlitterEditorEncoding, title: String)] = [
        (.UTF8, "UTF-8"),
        (.UTF8BOM, "UTF-8 with BOM"),
        (.UTF16LE, "UTF-16 LE"),
        (.UTF16BE, "UTF-16 BE"),
        (.latin1, "Latin-1"),
    ]

    let id = UUID()
    var path: String?
    var title: String
    var docPtr: UnsafeMutableRawPointer?
    var lexerName: String
    var isDirty = false
    var isLargeFile = false
    var isReadOnly = false
    var eolMode = 2 // SC_EOL_LF
    var encoding: BlitterEditorEncoding = .UTF8
    var diskModDate: Date?
    var diskFileSize: UInt64?
    var lastCursorLine = 1
    var filterPattern: String?
    var filterMatchCase = false
    var filterRegex = false
    var filterInvert = false
    var filteredVisibleLines = 0
    var filteredTotalLines = 0

    var displayTitle: String {
        let prefix = isReadOnly ? "[RO] " : ""
        return isDirty ? "\(prefix)\(title) •" : "\(prefix)\(title)"
    }

    var eolLabel: String {
        switch eolMode {
        case 0: "CRLF"
        case 1: "CR"
        default: "LF"
        }
    }

    var encodingLabel: String {
        switch encoding {
        case .UTF8: "UTF-8"
        case .UTF8BOM: "UTF-8 BOM"
        case .UTF16LE: "UTF-16 LE"
        case .UTF16BE: "UTF-16 BE"
        case .latin1: "Latin-1"
        @unknown default: "UTF-8"
        }
    }
}

/// Horizontal document tab bar rendered inside `PaneHeaderBar.editorBarView` while the side is in
/// `.editor` mode.
@MainActor
final class EditorTabBarView: NSView {
    private let scrollView = NSScrollView()
    private let stack = NSStackView()
    private let addButton = NSButton()

    var onSelectTab: ((Int) -> Void)?
    var onCloseTab: ((Int) -> Void)?
    var onCloseOtherTabs: ((Int) -> Void)?
    var onNewDocument: (() -> Void)?
    var onSaveDocument: (() -> Void)?

    init() {
        super.init(frame: .zero)
        stack.orientation = .horizontal
        stack.spacing = 4
        stack.alignment = .centerY
        stack.translatesAutoresizingMaskIntoConstraints = false

        scrollView.drawsBackground = false
        scrollView.hasHorizontalScroller = false
        scrollView.hasVerticalScroller = false
        scrollView.borderType = .noBorder
        scrollView.documentView = stack
        scrollView.translatesAutoresizingMaskIntoConstraints = false

        addButton.bezelStyle = .inline
        addButton.isBordered = false
        addButton.image = NSImage(systemSymbolName: "plus", accessibilityDescription: "New Document")
        addButton.toolTip = "New Untitled Document (⌘T)"
        addButton.target = self
        addButton.action = #selector(addClicked(_:))
        addButton.translatesAutoresizingMaskIntoConstraints = false

        addSubview(scrollView)
        addSubview(addButton)

        NSLayoutConstraint.activate([
            scrollView.leadingAnchor.constraint(equalTo: leadingAnchor),
            scrollView.topAnchor.constraint(equalTo: topAnchor),
            scrollView.bottomAnchor.constraint(equalTo: bottomAnchor),
            scrollView.trailingAnchor.constraint(equalTo: addButton.leadingAnchor, constant: -4),

            addButton.trailingAnchor.constraint(equalTo: trailingAnchor),
            addButton.centerYAnchor.constraint(equalTo: centerYAnchor),
            addButton.widthAnchor.constraint(equalToConstant: 22),
            addButton.heightAnchor.constraint(equalToConstant: 22),
        ])
    }

    @available(*, unavailable)
    required init?(coder _: NSCoder) {
        fatalError("init(coder:) is not supported")
    }

    func update(tabs: [EditorDocumentTab], activeIndex: Int, isActiveSide: Bool, palette: Palette?) {
        for subview in stack.arrangedSubviews {
            stack.removeArrangedSubview(subview)
            subview.removeFromSuperview()
        }
        for (index, tab) in tabs.enumerated() {
            let pill = EditorTabPill(
                index: index,
                title: tab.displayTitle,
                tooltip: tab.path ?? tab.title,
                isActive: index == activeIndex,
                isActiveSide: isActiveSide,
                canCloseOthers: tabs.count > 1,
                palette: palette,
                onSelect: { [weak self] in self?.onSelectTab?($0) },
                onClose: { [weak self] in self?.onCloseTab?($0) },
                onCloseOthers: { [weak self] in self?.onCloseOtherTabs?($0) },
                onNew: { [weak self] in self?.onNewDocument?() },
                onSave: { [weak self] in self?.onSaveDocument?() }
            )
            stack.addArrangedSubview(pill)
        }
    }

    @objc private func addClicked(_: Any?) {
        onNewDocument?()
    }
}

@MainActor
private final class EditorTabPill: NSView {
    private let index: Int
    private let canCloseOthers: Bool
    private let onSelect: (Int) -> Void
    private let onClose: (Int) -> Void
    private let onCloseOthers: (Int) -> Void
    private let onNew: () -> Void
    private let onSave: () -> Void

    init(index: Int, title: String, tooltip: String, isActive: Bool, isActiveSide: Bool,
         canCloseOthers: Bool, palette: Palette?, onSelect: @escaping (Int) -> Void,
         onClose: @escaping (Int) -> Void, onCloseOthers: @escaping (Int) -> Void,
         onNew: @escaping () -> Void, onSave: @escaping () -> Void)
    {
        self.index = index
        self.canCloseOthers = canCloseOthers
        self.onSelect = onSelect
        self.onClose = onClose
        self.onCloseOthers = onCloseOthers
        self.onNew = onNew
        self.onSave = onSave
        super.init(frame: .zero)
        wantsLayer = true
        layer?.cornerRadius = 5
        toolTip = tooltip
        translatesAutoresizingMaskIntoConstraints = false
        let fgColor = resolveColors(isActive: isActive, isActiveSide: isActiveSide, palette: palette)
        setUpControls(title: title, isActive: isActive, fgColor: fgColor)
    }

    @available(*, unavailable)
    required init?(coder _: NSCoder) {
        fatalError("init(coder:) is not supported")
    }

    private func resolveColors(isActive: Bool, isActiveSide: Bool, palette: Palette?) -> NSColor {
        if isActive {
            if let palette, palette.isThemed {
                layer?.backgroundColor = (isActiveSide ? palette.color(.selection) : palette.color(.background)).cgColor
                return palette.color(.text)
            }
            let bgColor = isActiveSide ? NSColor.controlAccentColor.withAlphaComponent(0.18)
                : NSColor.quaternaryLabelColor
            layer?.backgroundColor = bgColor.cgColor
            return .labelColor
        }
        layer?.backgroundColor = NSColor.clear.cgColor
        return (palette?.isThemed == true ? palette?.color(.dimText) : nil) ?? .secondaryLabelColor
    }

    private func setUpControls(title: String, isActive: Bool, fgColor: NSColor) {
        let titleButton = NSButton(title: title, target: self, action: #selector(selectClicked(_:)))
        titleButton.isBordered = false
        titleButton.font = NSFont.systemFont(ofSize: 11, weight: isActive ? .semibold : .regular)
        titleButton.contentTintColor = fgColor
        titleButton.lineBreakMode = .byTruncatingTail
        titleButton.translatesAutoresizingMaskIntoConstraints = false

        let closeButton = NSButton()
        closeButton.isBordered = false
        closeButton.image = NSImage(systemSymbolName: "xmark", accessibilityDescription: "Close Document")
        closeButton.symbolConfiguration = NSImage.SymbolConfiguration(pointSize: 8, weight: .medium)
        closeButton.contentTintColor = fgColor
        closeButton.target = self
        closeButton.action = #selector(closeClicked(_:))
        closeButton.translatesAutoresizingMaskIntoConstraints = false

        addSubview(titleButton)
        addSubview(closeButton)
        NSLayoutConstraint.activate([
            heightAnchor.constraint(equalToConstant: 22),
            titleButton.leadingAnchor.constraint(equalTo: leadingAnchor, constant: 8),
            titleButton.centerYAnchor.constraint(equalTo: centerYAnchor),
            titleButton.widthAnchor.constraint(lessThanOrEqualToConstant: 160),
            closeButton.leadingAnchor.constraint(equalTo: titleButton.trailingAnchor, constant: 4),
            closeButton.trailingAnchor.constraint(equalTo: trailingAnchor, constant: -5),
            closeButton.centerYAnchor.constraint(equalTo: centerYAnchor),
            closeButton.widthAnchor.constraint(equalToConstant: 14),
            closeButton.heightAnchor.constraint(equalToConstant: 14),
        ])
    }

    override func menu(for _: NSEvent) -> NSMenu? {
        let menu = NSMenu()
        menu.addItem(withTitle: "New Document", action: #selector(contextNew(_:)), keyEquivalent: "").target = self
        menu.addItem(withTitle: "Save", action: #selector(contextSave(_:)), keyEquivalent: "").target = self
        menu.addItem(.separator())
        menu.addItem(withTitle: "Close Tab", action: #selector(closeClicked(_:)), keyEquivalent: "").target = self
        if canCloseOthers {
            menu.addItem(withTitle: "Close Other Tabs", action: #selector(contextCloseOthers(_:)),
                         keyEquivalent: "").target = self
        }
        return menu
    }

    @objc private func selectClicked(_: Any?) { onSelect(index) }
    @objc private func closeClicked(_: Any?) { onClose(index) }
    @objc private func contextNew(_: Any?) { onNew() }
    @objc private func contextSave(_: Any?) { onSave() }
    @objc private func contextCloseOthers(_: Any?) { onCloseOthers(index) }
}
