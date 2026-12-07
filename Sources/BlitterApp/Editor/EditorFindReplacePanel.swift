import AppKit
import SwiftUI

/// SciTE-style search options shared by the modeless Find and Replace panels.
@MainActor
@Observable
final class EditorSearchState {
    var query = ""
    var replacement = ""
    var matchCase = false
    var wholeWord = false
    var regex = false
    var backslash = false
    var wrapAround = true
    var inSelection = false
    var reverse = false
    var statusMessage = ""
}

/// Modeless floating always-on-top panel for Editor Find (`⌘F`) or Replace (`⌥⌘F`).
@MainActor
final class EditorFindReplacePanelController: NSWindowController {
    let state: EditorSearchState
    let includesReplace: Bool
    var targetProvider: (() -> EditorPaneController?)?

    init(state: EditorSearchState, includesReplace: Bool) {
        self.state = state
        self.includesReplace = includesReplace
        let height: CGFloat = includesReplace ? 300 : 250
        let panel = NSPanel(
            contentRect: NSRect(x: 0, y: 0, width: 460, height: height),
            styleMask: [.titled, .closable, .utilityWindow, .nonactivatingPanel],
            backing: .buffered,
            defer: false
        )
        panel.title = includesReplace ? "Replace" : "Find"
        panel.isFloatingPanel = true
        panel.level = .floating
        panel.hidesOnDeactivate = false
        panel.isReleasedWhenClosed = false
        super.init(window: panel)

        let view = EditorFindReplaceView(
            state: state,
            includesReplace: includesReplace,
            onFindNext: { [weak self] reverse in self?.performFind(reverseOverride: reverse) },
            onReplace: { [weak self] in self?.performReplace() },
            onReplaceAll: { [weak self] in self?.performReplaceAll() },
            onMarkAll: { [weak self] in self?.performMarkAll() },
            onClearMarks: { [weak self] in self?.performClearMarks() }
        )
        panel.contentViewController = NSHostingController(rootView: view)
        panel.setContentSize(NSSize(width: 460, height: height))
        panel.center()
    }

    @available(*, unavailable)
    required init?(coder _: NSCoder) {
        fatalError("init(coder:) is not supported")
    }

    func show(prefill: String?) {
        if let prefill, !prefill.isEmpty, !prefill.contains("\n") {
            state.query = prefill
        }
        state.statusMessage = ""
        showWindow(nil)
        window?.makeKeyAndOrderFront(nil)
    }

    private func performFind(reverseOverride: Bool?) {
        guard let editor = targetProvider?() else { return }
        let reverse = reverseOverride ?? state.reverse
        let found = editor.host.findNext(
            state.query,
            matchCase: state.matchCase,
            wholeWord: state.wholeWord,
            regex: state.regex,
            backslash: state.backslash,
            wrap: state.wrapAround,
            inSelection: state.inSelection,
            reverse: reverse
        )
        state.statusMessage = found ? "Match found." : "No match found."
    }

    private func performReplace() {
        guard let editor = targetProvider?() else { return }
        let replaced = editor.host.replaceSelection(
            with: state.replacement,
            regex: state.regex,
            backslash: state.backslash
        )
        if replaced {
            performFind(reverseOverride: false)
            state.statusMessage = "Replaced selection."
        } else {
            performFind(reverseOverride: false)
        }
    }

    private func performReplaceAll() {
        guard let editor = targetProvider?() else { return }
        let count = editor.host.replaceAll(
            state.query,
            with: state.replacement,
            matchCase: state.matchCase,
            wholeWord: state.wholeWord,
            regex: state.regex,
            backslash: state.backslash,
            inSelection: state.inSelection
        )
        state.statusMessage = "Replaced \(count) occurrence\(count == 1 ? "" : "s")."
    }

    private func performMarkAll() {
        guard let editor = targetProvider?() else { return }
        let count = editor.host.markAll(
            state.query,
            matchCase: state.matchCase,
            wholeWord: state.wholeWord,
            regex: state.regex,
            backslash: state.backslash
        )
        state.statusMessage = "Marked \(count) match\(count == 1 ? "" : "es")."
    }

    private func performClearMarks() {
        targetProvider?()?.host.clearMarks()
        state.statusMessage = "Cleared marks."
    }
}

private struct EditorFindReplaceView: View {
    @Bindable var state: EditorSearchState
    let includesReplace: Bool
    let onFindNext: (Bool?) -> Void
    let onReplace: () -> Void
    let onReplaceAll: () -> Void
    let onMarkAll: () -> Void
    let onClearMarks: () -> Void

    var body: some View {
        VStack(alignment: .leading, spacing: 10) {
            HStack {
                Text("Find:").frame(width: 64, alignment: .trailing)
                TextField("Search text…", text: $state.query)
                    .textFieldStyle(.roundedBorder)
                    .onSubmit { onFindNext(nil) }
            }
            if includesReplace {
                HStack {
                    Text("Replace:").frame(width: 64, alignment: .trailing)
                    TextField("Replacement…", text: $state.replacement)
                        .textFieldStyle(.roundedBorder)
                        .onSubmit { onReplace() }
                }
            }
            HStack(alignment: .top, spacing: 20) {
                VStack(alignment: .leading, spacing: 6) {
                    Toggle("Match case", isOn: $state.matchCase)
                    Toggle("Whole word", isOn: $state.wholeWord)
                    Toggle("Regular expression", isOn: $state.regex)
                    Toggle("Transform backslash expressions", isOn: $state.backslash)
                }
                VStack(alignment: .leading, spacing: 6) {
                    Toggle("Wrap around", isOn: $state.wrapAround)
                    Toggle("Search in selection", isOn: $state.inSelection)
                    Toggle("Reverse direction", isOn: $state.reverse)
                }
            }
            .toggleStyle(.checkbox)
            .padding(.leading, 8)

            HStack(spacing: 8) {
                Button("Find Next") { onFindNext(nil) }.keyboardShortcut(.defaultAction)
                Button("Prev") { onFindNext(true) }
                if includesReplace {
                    Button("Replace", action: onReplace)
                    Button("Replace All", action: onReplaceAll)
                }
                Button("Mark All", action: onMarkAll)
                Button("Clear", action: onClearMarks)
            }
            if !state.statusMessage.isEmpty {
                Text(state.statusMessage).font(.caption).foregroundStyle(.secondary)
            }
        }
        .padding(14)
        .frame(minWidth: 440)
    }
}

/// Modeless floating panel for in-place Filter Lines (`SCI_HIDELINES` / `Show All Lines`).
@MainActor
final class EditorFilterLinesPanelController: NSWindowController {
    @Observable
    final class State {
        var pattern = ""
        var matchCase = false
        var regex = false
        var invert = false
        var status = ""
    }

    let state = State()
    var targetProvider: (() -> EditorPaneController?)?

    init() {
        let panel = NSPanel(
            contentRect: NSRect(x: 0, y: 0, width: 420, height: 185),
            styleMask: [.titled, .closable, .utilityWindow, .nonactivatingPanel],
            backing: .buffered,
            defer: false
        )
        panel.title = "Filter Lines"
        panel.isFloatingPanel = true
        panel.level = .floating
        panel.hidesOnDeactivate = false
        panel.isReleasedWhenClosed = false
        super.init(window: panel)

        panel.contentViewController = NSHostingController(rootView: EditorFilterLinesView(
            state: state,
            onApply: { [weak self] in self?.applyFilter() },
            onShowAll: { [weak self] in self?.showAll() }
        ))
        panel.setContentSize(NSSize(width: 420, height: 185))
        panel.center()
    }

    @available(*, unavailable)
    required init?(coder _: NSCoder) {
        fatalError("init(coder:) is not supported")
    }

    func show() {
        showWindow(nil)
        window?.makeKeyAndOrderFront(nil)
    }

    private func applyFilter() {
        guard let editor = targetProvider?() else { return }
        let res = editor.applyFilterLines(
            pattern: state.pattern,
            matchCase: state.matchCase,
            regex: state.regex,
            invert: state.invert
        )
        state.status = "Showing \(res.visibleLineCount) of \(res.totalLineCount) lines."
    }

    private func showAll() {
        targetProvider?()?.showAllLines()
        state.status = "All lines visible."
    }
}

private struct EditorFilterLinesView: View {
    @Bindable var state: EditorFilterLinesPanelController.State
    let onApply: () -> Void
    let onShowAll: () -> Void

    var body: some View {
        VStack(alignment: .leading, spacing: 10) {
            HStack {
                Text("Pattern:")
                TextField("Keep lines matching…", text: $state.pattern)
                    .textFieldStyle(.roundedBorder)
                    .onSubmit { onApply() }
            }
            HStack(spacing: 16) {
                Toggle("Match case", isOn: $state.matchCase)
                Toggle("Regex", isOn: $state.regex)
                Toggle("Invert (hide matching)", isOn: $state.invert)
            }
            .toggleStyle(.checkbox)
            HStack {
                Button("Filter", action: onApply).keyboardShortcut(.defaultAction)
                Button("Show All Lines", action: onShowAll)
                Spacer()
                if !state.status.isEmpty {
                    Text(state.status).font(.caption).foregroundStyle(.secondary)
                }
            }
        }
        .padding(14)
        .frame(width: 420)
    }
}
