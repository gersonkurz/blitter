import AppKit
import SwiftUI

/// Modeless floating panel for SciTE-style Go to Line (`⌘L`, #152).
/// Accepts `line` or `line:col` (1-based) and shows current line / total lines.
@MainActor
final class EditorGoToLinePanelController: NSWindowController {
    @Observable
    final class State {
        var input = ""
        var summary = ""
        var error = ""
    }

    let state = State()
    var targetProvider: (() -> EditorPaneController?)?

    init() {
        let panel = NSPanel(
            contentRect: NSRect(x: 0, y: 0, width: 320, height: 120),
            styleMask: [.titled, .closable, .utilityWindow, .nonactivatingPanel],
            backing: .buffered,
            defer: false
        )
        panel.title = "Go to Line"
        panel.isFloatingPanel = true
        panel.level = .floating
        panel.hidesOnDeactivate = false
        panel.isReleasedWhenClosed = false
        super.init(window: panel)

        panel.contentViewController = NSHostingController(rootView: EditorGoToLineView(
            state: state,
            onGo: { [weak self] in self?.performGo() },
            onCancel: { [weak self] in self?.close() }
        ))
        panel.setContentSize(NSSize(width: 320, height: 120))
        panel.center()
    }

    @available(*, unavailable)
    required init?(coder _: NSCoder) {
        fatalError("init(coder:) is not supported")
    }

    func show() {
        if let editor = targetProvider?() {
            let line = editor.host.currentLine
            let col = editor.host.currentColumn
            state.input = String(line)
            state.summary = "Current: Ln \(line), Col \(col) of \(editor.host.lineCount)"
        } else {
            state.input = ""
            state.summary = ""
        }
        state.error = ""
        showWindow(nil)
        window?.makeKeyAndOrderFront(nil)
    }

    static func parseLineAndColumn(_ text: String) -> (line: Int, column: Int)? {
        let trimmed = text.trimmingCharacters(in: .whitespacesAndNewlines)
        guard !trimmed.isEmpty else { return nil }
        let parts = trimmed.split(separator: ":", maxSplits: 1, omittingEmptySubsequences: false)
        guard let line = Int(parts[0]), line > 0 else { return nil }
        if parts.count == 2 {
            guard let col = Int(parts[1]), col > 0 else { return nil }
            return (line, col)
        }
        return (line, 1)
    }

    @discardableResult
    func performGo() -> Bool {
        guard let editor = targetProvider?() else { return false }
        guard let parsed = Self.parseLineAndColumn(state.input) else {
            state.error = "Enter a line number or line:column (e.g. 42 or 42:8)."
            return false
        }
        editor.host.gotoLine(parsed.line, column: parsed.column)
        editor.host.focusEditor()
        close()
        return true
    }
}

private struct EditorGoToLineView: View {
    @Bindable var state: EditorGoToLinePanelController.State
    let onGo: () -> Void
    let onCancel: () -> Void

    var body: some View {
        VStack(alignment: .leading, spacing: 8) {
            if !state.summary.isEmpty {
                Text(state.summary).font(.caption).foregroundStyle(.secondary)
            }
            HStack {
                Text("Line[:Col]:")
                TextField("e.g. 42 or 42:10", text: $state.input)
                    .textFieldStyle(.roundedBorder)
                    .onSubmit(onGo)
            }
            if !state.error.isEmpty {
                Text(state.error).font(.caption).foregroundStyle(.red)
            }
            HStack {
                Spacer()
                Button("Cancel", action: onCancel).keyboardShortcut(.cancelAction)
                Button("Go", action: onGo).keyboardShortcut(.defaultAction)
            }
        }
        .padding(12)
        .frame(width: 320)
    }
}

/// Inline SciTE-style Incremental Search strip embedded above Scintilla (`⌥⌘I`, #152).
@MainActor
final class EditorIncrementalSearchBar: NSView, NSTextFieldDelegate {
    let field = NSTextField()
    private let label = NSTextField(labelWithString: "Incremental:")
    private let prevButton = NSButton()
    private let nextButton = NSButton()
    private let closeButton = NSButton()
    private let bottomSep = NSBox()

    var onQueryChanged: ((String) -> Void)?
    var onStepNext: ((Bool) -> Void)? // true = reverse
    var onDismiss: (() -> Void)?

    override init(frame frameRect: NSRect) {
        super.init(frame: frameRect)
        wantsLayer = true
        isHidden = true
        setUpSubviews()
    }

    @available(*, unavailable)
    required init?(coder _: NSCoder) {
        fatalError("init(coder:) is not supported")
    }

    private func setUpSubviews() {
        label.font = NSFont.systemFont(ofSize: 11, weight: .medium)
        label.textColor = .secondaryLabelColor
        label.translatesAutoresizingMaskIntoConstraints = false

        field.placeholderString = "Type to search incrementally…"
        field.font = NSFont.systemFont(ofSize: 12)
        field.controlSize = .small
        field.delegate = self
        field.translatesAutoresizingMaskIntoConstraints = false

        configureIconButton(prevButton, symbol: "chevron.up", tip: "Previous Match (⇧Return)",
                            action: #selector(prevClicked(_:)))
        configureIconButton(nextButton, symbol: "chevron.down", tip: "Next Match (Return)",
                            action: #selector(nextClicked(_:)))
        configureIconButton(closeButton, symbol: "xmark", tip: "Close Incremental Search (Esc)",
                            action: #selector(closeClicked(_:)))

        bottomSep.boxType = .separator
        bottomSep.translatesAutoresizingMaskIntoConstraints = false

        for sub in [label, field, prevButton, nextButton, closeButton, bottomSep] as [NSView] {
            addSubview(sub)
        }
        NSLayoutConstraint.activate([
            label.leadingAnchor.constraint(equalTo: leadingAnchor, constant: 8),
            label.centerYAnchor.constraint(equalTo: centerYAnchor),

            field.leadingAnchor.constraint(equalTo: label.trailingAnchor, constant: 6),
            field.centerYAnchor.constraint(equalTo: centerYAnchor),
            field.trailingAnchor.constraint(equalTo: prevButton.leadingAnchor, constant: -6),

            prevButton.trailingAnchor.constraint(equalTo: nextButton.leadingAnchor, constant: -2),
            prevButton.centerYAnchor.constraint(equalTo: centerYAnchor),

            nextButton.trailingAnchor.constraint(equalTo: closeButton.leadingAnchor, constant: -4),
            nextButton.centerYAnchor.constraint(equalTo: centerYAnchor),

            closeButton.trailingAnchor.constraint(equalTo: trailingAnchor, constant: -6),
            closeButton.centerYAnchor.constraint(equalTo: centerYAnchor),

            bottomSep.leadingAnchor.constraint(equalTo: leadingAnchor),
            bottomSep.trailingAnchor.constraint(equalTo: trailingAnchor),
            bottomSep.bottomAnchor.constraint(equalTo: bottomAnchor),
        ])
    }

    private func configureIconButton(_ button: NSButton, symbol: String, tip: String, action: Selector) {
        button.isBordered = false
        button.image = NSImage(systemSymbolName: symbol, accessibilityDescription: tip)
        button.symbolConfiguration = NSImage.SymbolConfiguration(pointSize: 11, weight: .regular)
        button.toolTip = tip
        button.target = self
        button.action = action
        button.translatesAutoresizingMaskIntoConstraints = false
        button.widthAnchor.constraint(equalToConstant: 20).isActive = true
        button.heightAnchor.constraint(equalToConstant: 20).isActive = true
    }

    func applyPalette(_ palette: Palette) {
        layer?.backgroundColor = palette.isThemed ? palette.color(.stripe).cgColor : nil
        appearance = palette.appearance
    }

    func setMatchFound(_ matched: Bool) {
        field.textColor = matched ? .labelColor : .systemRed
    }

    func controlTextDidChange(_: Notification) {
        onQueryChanged?(field.stringValue)
    }

    func control(_: NSControl, textView _: NSTextView, doCommandBy commandSelector: Selector) -> Bool {
        if commandSelector == #selector(NSResponder.insertNewline(_:)) {
            let reverse = NSApp.currentEvent?.modifierFlags.contains(.shift) == true
            onStepNext?(reverse)
            return true
        }
        if commandSelector == #selector(NSResponder.cancelOperation(_:)) {
            onDismiss?()
            return true
        }
        return false
    }

    @objc private func prevClicked(_: Any?) { onStepNext?(true) }
    @objc private func nextClicked(_: Any?) { onStepNext?(false) }
    @objc private func closeClicked(_: Any?) { onDismiss?() }
}
