import AppKit
import BlitterCore
import BlitterGit
import BlitterModel

/// Syntax-colored monospaced unified diff viewer shared by Git Commit, Git Log,
/// Git Diff, and Git Stash (#155, #157).
@MainActor
final class GitDiffTextView: NSScrollView {
    let textView = NSTextView()
    private var lastRenderedText: String?

    override init(frame frameRect: NSRect) {
        super.init(frame: frameRect)
        hasVerticalScroller = true
        hasHorizontalScroller = true
        autohidesScrollers = true
        borderType = .bezelBorder

        textView.isEditable = false
        textView.isSelectable = true
        textView.isRichText = false
        textView.isVerticallyResizable = true
        textView.isHorizontallyResizable = true
        textView.minSize = .zero
        textView.maxSize = NSSize(width: CGFloat.greatestFiniteMagnitude, height: .greatestFiniteMagnitude)
        textView.textContainer?.widthTracksTextView = false
        textView.textContainer?.containerSize = NSSize(width: CGFloat.greatestFiniteMagnitude,
                                                       height: .greatestFiniteMagnitude)
        textView.textContainerInset = NSSize(width: 6, height: 6)
        documentView = textView
    }

    @available(*, unavailable)
    required init?(coder _: NSCoder) {
        fatalError("init(coder:) is not supported")
    }

    func render(diff: String?, emptyPlaceholder: String = "Select a file to preview its diff.") {
        let content = (diff?.isEmpty == false) ? (diff ?? "") : emptyPlaceholder
        guard content != lastRenderedText else { return }
        lastRenderedText = content
        let isPlaceholder = (diff?.isEmpty != false)
        let attributed = Self.colorize(content, isPlaceholder: isPlaceholder)
        textView.textStorage?.setAttributedString(attributed)
        textView.scrollToBeginningOfDocument(nil)
    }

    static func colorize(_ text: String, isPlaceholder: Bool = false) -> NSAttributedString {
        let font = NSFont.monospacedSystemFont(ofSize: NSFont.smallSystemFontSize, weight: .regular)
        let boldFont = NSFont.monospacedSystemFont(ofSize: NSFont.smallSystemFontSize, weight: .semibold)
        if isPlaceholder {
            return NSAttributedString(string: text, attributes: [
                .font: font,
                .foregroundColor: NSColor.secondaryLabelColor,
            ])
        }
        let result = NSMutableAttributedString()
        let lines = text.split(omittingEmptySubsequences: false, whereSeparator: \.isNewline)
        for (index, rawLine) in lines.enumerated() {
            let line = String(rawLine) + (index + 1 < lines.count ? "\n" : "")
            var attrs: [NSAttributedString.Key: Any] = [
                .font: font,
                .foregroundColor: NSColor.labelColor,
            ]
            if line.hasPrefix("+++") || line.hasPrefix("---") || line.hasPrefix("diff --git") {
                attrs[.font] = boldFont
                attrs[.foregroundColor] = NSColor.labelColor
            } else if line.hasPrefix("@@") {
                attrs[.foregroundColor] = NSColor.systemBlue
                attrs[.backgroundColor] = NSColor.systemBlue.withAlphaComponent(0.08)
            } else if line.hasPrefix("+") {
                attrs[.foregroundColor] = NSColor.systemGreen
                attrs[.backgroundColor] = NSColor.systemGreen.withAlphaComponent(0.10)
            } else if line.hasPrefix("-") {
                attrs[.foregroundColor] = NSColor.systemRed
                attrs[.backgroundColor] = NSColor.systemRed.withAlphaComponent(0.10)
            }
            result.append(NSAttributedString(string: line, attributes: attrs))
        }
        return result
    }
}

/// Standalone Git Diff window showing unified working-tree changes for a file or folder (#155).
@MainActor
final class GitDiffWindowController: NSWindowController {
    private let workspace: Workspace
    private let path: String
    private let root: String?
    private let diffView = GitDiffTextView()
    private let statusLabel = NSTextField(labelWithString: "")
    private var loadTask: Task<Void, Never>?

    init(workspace: Workspace, path: String) {
        self.workspace = workspace
        self.path = path
        root = workspace.workingCopyRoot(containing: path)
        let window = NSWindow(
            contentRect: NSRect(x: 0, y: 0, width: 820, height: 600),
            styleMask: [.titled, .closable, .miniaturizable, .resizable],
            backing: .buffered,
            defer: false
        )
        window.title = "Git Diff — " + (path as NSString).lastPathComponent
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
        let refreshButton = NSButton(title: "Refresh", target: self, action: #selector(refreshClicked(_:)))
        let commitButton = NSButton(title: "Open Git Commit…", target: self, action: #selector(openCommitClicked(_:)))
        statusLabel.textColor = .secondaryLabelColor
        statusLabel.lineBreakMode = .byTruncatingTail

        let top = NSStackView(views: [statusLabel, NSView(), refreshButton, commitButton])
        top.spacing = 8

        let stack = NSStackView(views: [top, diffView])
        stack.orientation = .vertical
        stack.alignment = .leading
        stack.spacing = 8
        stack.edgeInsets = NSEdgeInsets(top: 12, left: 12, bottom: 12, right: 12)
        top.widthAnchor.constraint(equalTo: stack.widthAnchor, constant: -24).isActive = true
        diffView.widthAnchor.constraint(equalTo: stack.widthAnchor, constant: -24).isActive = true
        diffView.heightAnchor.constraint(greaterThanOrEqualToConstant: 240).isActive = true
        return stack
    }

    func reload() {
        loadTask?.cancel()
        guard let root else {
            statusLabel.stringValue = "“\(path)” is not in a git working copy."
            diffView.render(diff: nil, emptyPlaceholder: "Not in a git working copy.")
            return
        }
        let relative: String? = path == root ? nil : String(path.dropFirst(root == "/" ? 1 : root.count + 1))
        statusLabel.stringValue = "Loading diff…"
        loadTask = Task { [weak self] in
            let text = await Task.detached(priority: .userInitiated) {
                Git.workingTreeDiff(in: root, relativePath: relative)
            }.value
            guard let self, !Task.isCancelled else { return }
            if let text, !text.isEmpty {
                statusLabel.stringValue = relative ?? (root as NSString).lastPathComponent
                diffView.render(diff: text)
            } else {
                statusLabel.stringValue = "No working-tree changes."
                diffView.render(diff: nil, emptyPlaceholder: "No working-tree diff for \(relative ?? "working copy").")
            }
        }
    }

    @objc private func refreshClicked(_: Any?) { reload() }

    @objc private func openCommitClicked(_: Any?) {
        DialogHost.present(DialogRequest(kind: DialogRequest.gitCommit, path: path), for: workspace)
    }
}
