import AppKit

/// Clickable ancestor breadcrumb bar sitting in the path bar slot (#143, #149). Clicking a segment
/// navigates directly to that ancestor folder; clicking empty background space switches to the
/// editable text field.
@MainActor
final class PathBreadcrumbBar: NSView {
    struct Segment: Equatable {
        let title: String
        let path: String
    }

    private let scrollView = NSScrollView()
    private let stack = NSStackView()
    private var renderedPath = ""
    private var renderedIsActive = false
    private var renderedPalette: Palette?

    var onNavigate: ((String) -> Void)?
    var onRequestEdit: (() -> Void)?

    override init(frame frameRect: NSRect) {
        super.init(frame: frameRect)
        wantsLayer = true
        layer?.cornerRadius = 5
        layer?.borderWidth = 1
        setUpViews()
    }

    @available(*, unavailable)
    required init?(coder _: NSCoder) {
        fatalError("init(coder:) is not supported")
    }

    private func setUpViews() {
        stack.orientation = .horizontal
        stack.spacing = 1
        stack.alignment = .centerY
        stack.translatesAutoresizingMaskIntoConstraints = false

        scrollView.drawsBackground = false
        scrollView.hasHorizontalScroller = false
        scrollView.hasVerticalScroller = false
        scrollView.borderType = .noBorder
        scrollView.documentView = stack
        scrollView.translatesAutoresizingMaskIntoConstraints = false

        addSubview(scrollView)
        NSLayoutConstraint.activate([
            scrollView.leadingAnchor.constraint(equalTo: leadingAnchor, constant: 4),
            scrollView.trailingAnchor.constraint(equalTo: trailingAnchor, constant: -4),
            scrollView.topAnchor.constraint(equalTo: topAnchor),
            scrollView.bottomAnchor.constraint(equalTo: bottomAnchor),
        ])
    }

    /// Splits a POSIX path into clickable ancestor segments from root `/` down to the leaf folder.
    static func segments(for path: String) -> [Segment] {
        guard !path.isEmpty else {
            return []
        }
        guard path.hasPrefix("/") else {
            return [Segment(title: path, path: path)]
        }
        var result = [Segment(title: "/", path: "/")]
        let parts = path.split(separator: "/", omittingEmptySubsequences: true)
        var current = ""
        for part in parts {
            current += "/" + part
            result.append(Segment(title: String(part), path: current))
        }
        return result
    }

    func render(path: String, isActive: Bool, palette: Palette?, accentColor: NSColor) {
        applySurface(palette: palette)
        guard path != renderedPath || isActive != renderedIsActive || palette != renderedPalette else {
            return
        }
        renderedPath = path
        renderedIsActive = isActive
        renderedPalette = palette

        for sub in stack.arrangedSubviews {
            stack.removeArrangedSubview(sub)
            sub.removeFromSuperview()
        }

        let items = Self.segments(for: path)
        let normalColor: NSColor = if let palette, palette.isThemed {
            palette.color(isActive ? .text : .dimText)
        } else {
            isActive ? .labelColor : .secondaryLabelColor
        }
        let sepColor: NSColor = (palette?.isThemed == true ? palette?.color(.dimText) : nil) ?? .tertiaryLabelColor

        for (index, segment) in items.enumerated() {
            if index > 0 {
                let chevron = NSTextField(labelWithString: "›")
                chevron.font = NSFont.systemFont(ofSize: NSFont.smallSystemFontSize)
                chevron.textColor = sepColor
                stack.addArrangedSubview(chevron)
            }
            let isLast = index == items.count - 1
            let button = BreadcrumbButton(title: segment.title, target: self, action: #selector(segmentClicked(_:)))
            button.targetPath = segment.path
            button.isBordered = false
            button.bezelStyle = .inline
            button.font = NSFont.systemFont(ofSize: NSFont.smallSystemFontSize, weight: isLast ? .semibold : .regular)
            button.contentTintColor = isLast ? accentColor : normalColor
            button.toolTip = segment.path
            button.lineBreakMode = .byTruncatingTail
            stack.addArrangedSubview(button)
        }
        stack.layoutSubtreeIfNeeded()
        // Keep the current (trailing) folder visible when paths are deep.
        if let last = stack.arrangedSubviews.last {
            last.scrollToVisible(last.bounds)
        }
    }

    private func applySurface(palette: Palette?) {
        if let palette, palette.isThemed {
            layer?.backgroundColor = palette.color(.stripe).cgColor
            layer?.borderColor = palette.color(.selection).cgColor
        } else {
            layer?.backgroundColor = NSColor.textBackgroundColor.cgColor
            layer?.borderColor = NSColor.separatorColor.cgColor
        }
    }

    override func mouseDown(with _: NSEvent) {
        onRequestEdit?()
    }

    @objc private func segmentClicked(_ sender: BreadcrumbButton) {
        if let path = sender.targetPath {
            onNavigate?(path)
        }
    }

    /// Exposed for tests inspecting the rendered breadcrumb segments.
    var segmentButtons: [(title: String, path: String)] {
        stack.arrangedSubviews.compactMap { view in
            guard let button = view as? BreadcrumbButton, let path = button.targetPath else {
                return nil
            }
            return (button.title, path)
        }
    }
}

private final class BreadcrumbButton: NSButton {
    var targetPath: String?
}
