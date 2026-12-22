import AppKit
import SwiftUI

/// Language-aware block and stream comment tokens matching SciTE's lexer properties (#153).
enum EditorCommentStyle {
    struct Tokens: Equatable {
        let block: String?
        let streamStart: String?
        let streamEnd: String?
    }

    static func tokens(forLexer lexer: String) -> Tokens {
        switch lexer {
        case "cpp", "rust", "json":
            Tokens(block: "//", streamStart: "/*", streamEnd: "*/")
        case "python", "yaml", "toml", "bash", "makefile", "cmake", "props":
            Tokens(block: "#", streamStart: nil, streamEnd: nil)
        case "powershell":
            Tokens(block: "#", streamStart: "<#", streamEnd: "#>")
        case "sql":
            Tokens(block: "--", streamStart: "/*", streamEnd: "*/")
        case "lua":
            Tokens(block: "--", streamStart: "--[[", streamEnd: "]]")
        case "xml", "hypertext", "markdown":
            Tokens(block: nil, streamStart: "<!--", streamEnd: "-->")
        case "css":
            Tokens(block: nil, streamStart: "/*", streamEnd: "*/")
        case "batch":
            Tokens(block: "REM", streamStart: nil, streamEnd: nil)
        default:
            Tokens(block: "#", streamStart: "/*", streamEnd: "*/")
        }
    }
}

/// Modeless floating panel for SciTE-style Change Indentation Settings… (#153).
@MainActor
final class EditorIndentationPanelController: NSWindowController {
    @Observable
    final class State {
        var tabWidth = 4
        var indentWidth = 4
        var useTabs = false
        var status = ""
    }

    let state = State()
    var targetProvider: (() -> EditorPaneController?)?

    init() {
        let panel = NSPanel(
            contentRect: NSRect(x: 0, y: 0, width: 320, height: 180),
            styleMask: [.titled, .closable, .utilityWindow, .nonactivatingPanel],
            backing: .buffered,
            defer: false
        )
        panel.title = "Indentation Settings"
        panel.isFloatingPanel = true
        panel.level = .floating
        panel.hidesOnDeactivate = false
        panel.isReleasedWhenClosed = false
        super.init(window: panel)

        panel.contentViewController = NSHostingController(rootView: EditorIndentationView(
            state: state,
            onApply: { [weak self] in self?.apply(convert: false) },
            onConvert: { [weak self] in self?.apply(convert: true) },
            onClose: { [weak self] in self?.close() }
        ))
        panel.setContentSize(NSSize(width: 320, height: 180))
        panel.center()
    }

    @available(*, unavailable)
    required init?(coder _: NSCoder) {
        fatalError("init(coder:) is not supported")
    }

    func show() {
        if let editor = targetProvider?() {
            state.tabWidth = editor.host.tabWidth
            state.indentWidth = editor.host.indentWidth
            state.useTabs = editor.host.useTabs
        }
        state.status = ""
        showWindow(nil)
        window?.makeKeyAndOrderFront(nil)
    }

    func apply(convert: Bool) {
        guard let editor = targetProvider?() else { return }
        editor.applyIndentation(tabWidth: state.tabWidth, indentWidth: state.indentWidth,
                                useTabs: state.useTabs, convert: convert)
        state.status = convert ? "Indentation converted." : "Indentation settings applied."
        if !convert {
            close()
        }
    }
}

private struct EditorIndentationView: View {
    @Bindable var state: EditorIndentationPanelController.State
    let onApply: () -> Void
    let onConvert: () -> Void
    let onClose: () -> Void

    var body: some View {
        VStack(alignment: .leading, spacing: 10) {
            Stepper("Tab size: \(state.tabWidth)", value: $state.tabWidth, in: 1 ... 16)
            Stepper("Indent size: \(state.indentWidth)", value: $state.indentWidth, in: 1 ... 16)
            Toggle("Use tabs instead of spaces", isOn: $state.useTabs)
                .toggleStyle(.checkbox)
            if !state.status.isEmpty {
                Text(state.status).font(.caption).foregroundStyle(.secondary)
            }
            HStack {
                Button("Convert", action: onConvert)
                Spacer()
                Button("Cancel", action: onClose).keyboardShortcut(.cancelAction)
                Button("Apply", action: onApply).keyboardShortcut(.defaultAction)
            }
        }
        .padding(14)
        .frame(width: 320)
    }
}
