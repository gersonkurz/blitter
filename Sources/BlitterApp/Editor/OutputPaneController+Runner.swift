import AppKit
import BlitterModel
import SwiftUI

/// SciTE Milestone 4 Output command runner, Next/Previous Error Message navigation,
/// and Editor/Output pane focus switching (#154).
extension OutputPaneController {
    var isCommandRunning: Bool {
        runningProcess?.isRunning == true
    }

    func focusOutput() {
        if lines.isEmpty {
            view.window?.makeFirstResponder(queryField)
        } else {
            view.window?.makeFirstResponder(tableView)
        }
    }

    func resolveLocation(for lineText: String) -> OutputLineParser.Location? {
        guard let parsed = OutputLineParser.parse(lineText) else {
            return nil
        }
        if parsed.path.hasPrefix("/") {
            return parsed
        }
        let base = !runningWorkingDir.isEmpty ? runningWorkingDir : folderField.stringValue
        guard !base.isEmpty else {
            return parsed
        }
        let resolved = ((base as NSString).appendingPathComponent(parsed.path) as NSString).standardizingPath
        return OutputLineParser.Location(path: resolved, line: parsed.line)
    }

    @discardableResult
    func stepMessage(forward: Bool) -> Bool {
        guard !lines.isEmpty else { return false }
        let count = lines.count
        let start = if lastMessageRow >= 0, lastMessageRow < count {
            forward ? (lastMessageRow + 1) % count : (lastMessageRow - 1 + count) % count
        } else {
            forward ? 0 : (count - 1)
        }

        for offset in 0 ..< count {
            let idx = forward ? (start + offset) % count : (start - offset + count) % count
            if let loc = resolveLocation(for: lines[idx]) {
                lastMessageRow = idx
                tableView.selectRowIndexes(IndexSet(integer: idx), byExtendingSelection: false)
                tableView.scrollRowToVisible(idx)
                onOpenLocation?(loc.path, loc.line)
                return true
            }
        }
        return false
    }

    func stopCommand() {
        if let proc = runningProcess, proc.isRunning {
            proc.terminate()
        }
        runningProcess = nil
        statusLabel.stringValue = "Command stopped."
    }

    func runShellCommand(_ command: String, in folder: String) {
        let trimmed = command.trimmingCharacters(in: .whitespacesAndNewlines)
        guard !trimmed.isEmpty else { return }
        clearOutput()
        stopCommand()
        let workDir = folder.isEmpty ? workspace.state(of: workspace.activeSide).location : folder
        runningWorkingDir = workDir
        folderField.stringValue = workDir
        appendLine("> \(trimmed)")
        statusLabel.stringValue = "Running in \(workDir)…"

        let process = Process()
        process.executableURL = URL(fileURLWithPath: "/bin/zsh")
        process.arguments = ["-lc", trimmed]
        if !workDir.isEmpty {
            process.currentDirectoryURL = URL(fileURLWithPath: workDir)
        }
        let pipe = Pipe()
        process.standardOutput = pipe
        process.standardError = pipe
        runningProcess = process
        attachOutputHandlers(to: process, pipe: pipe)

        do {
            try process.run()
        } catch {
            pipe.fileHandleForReading.readabilityHandler = nil
            runningProcess = nil
            appendLine("> Failed to launch: \(error.localizedDescription)")
            statusLabel.stringValue = "Command launch failed."
        }
    }

    private func attachOutputHandlers(to process: Process, pipe: Pipe) {
        let buffer = OutputLineBuffer()
        pipe.fileHandleForReading.readabilityHandler = { [weak self] handle in
            let data = handle.availableData
            guard !data.isEmpty, let chunk = String(data: data, encoding: .utf8) else { return }
            let completed = buffer.append(chunk)
            guard !completed.isEmpty else { return }
            Task { @MainActor [weak self] in
                self?.appendLines(completed)
            }
        }
        process.terminationHandler = { [weak self] proc in
            pipe.fileHandleForReading.readabilityHandler = nil
            let tailData = pipe.fileHandleForReading.readDataToEndOfFile()
            var finalLines: [String] = []
            if !tailData.isEmpty, let chunk = String(data: tailData, encoding: .utf8) {
                finalLines.append(contentsOf: buffer.append(chunk))
            }
            if let rem = buffer.flush() {
                finalLines.append(rem)
            }
            let code = proc.terminationStatus
            Task { @MainActor [weak self] in
                guard let self else { return }
                if !finalLines.isEmpty {
                    appendLines(finalLines)
                }
                appendLine("> Exit code: \(code)")
                statusLabel.stringValue = "Finished (exit code \(code))."
                if runningProcess === proc {
                    runningProcess = nil
                }
            }
        }
    }

    func appendLines(_ newLines: [String]) {
        lines.append(contentsOf: newLines)
        tableView.reloadData()
        if !lines.isEmpty {
            tableView.scrollRowToVisible(lines.count - 1)
        }
    }
}

private final class OutputLineBuffer: @unchecked Sendable {
    private let lock = NSLock()
    private var pending = ""

    func append(_ chunk: String) -> [String] {
        lock.lock()
        defer { lock.unlock() }
        pending += chunk
        var out: [String] = []
        while let range = pending.range(of: "\n") {
            var line = String(pending[..<range.lowerBound])
            if line.hasSuffix("\r") {
                line.removeLast()
            }
            out.append(line)
            pending.removeSubrange(..<range.upperBound)
        }
        return out
    }

    func flush() -> String? {
        lock.lock()
        defer { lock.unlock() }
        guard !pending.isEmpty else { return nil }
        let rem = pending
        pending = ""
        return rem
    }
}

/// Modeless floating panel for running a build/tool command in the Output pane (`⌃⌘R`, #154).
@MainActor
final class EditorRunCommandPanelController: NSWindowController {
    @Observable
    final class State {
        var command = ""
        var folder = ""
    }

    let state = State()
    var onRun: ((String, String) -> Void)?

    init() {
        let panel = NSPanel(
            contentRect: NSRect(x: 0, y: 0, width: 460, height: 140),
            styleMask: [.titled, .closable, .utilityWindow, .nonactivatingPanel],
            backing: .buffered,
            defer: false
        )
        panel.title = "Run Command in Output"
        panel.isFloatingPanel = true
        panel.level = .floating
        panel.hidesOnDeactivate = false
        panel.isReleasedWhenClosed = false
        super.init(window: panel)

        panel.contentViewController = NSHostingController(rootView: EditorRunCommandView(
            state: state,
            onRun: { [weak self] in self?.performRun() },
            onCancel: { [weak self] in self?.close() }
        ))
        panel.setContentSize(NSSize(width: 460, height: 140))
        panel.center()
    }

    @available(*, unavailable)
    required init?(coder _: NSCoder) {
        fatalError("init(coder:) is not supported")
    }

    func show(defaultFolder: String) {
        if state.folder.isEmpty || !defaultFolder.isEmpty {
            state.folder = defaultFolder
        }
        showWindow(nil)
        window?.makeKeyAndOrderFront(nil)
    }

    func performRun() {
        let cmd = state.command.trimmingCharacters(in: .whitespacesAndNewlines)
        guard !cmd.isEmpty else { return }
        onRun?(cmd, state.folder)
        close()
    }
}

private struct EditorRunCommandView: View {
    @Bindable var state: EditorRunCommandPanelController.State
    let onRun: () -> Void
    let onCancel: () -> Void

    var body: some View {
        VStack(alignment: .leading, spacing: 10) {
            HStack {
                Text("Command:").frame(width: 72, alignment: .trailing)
                TextField("e.g. just lint, swift build, python3 script.py", text: $state.command)
                    .textFieldStyle(.roundedBorder)
                    .onSubmit(onRun)
            }
            HStack {
                Text("Folder:").frame(width: 72, alignment: .trailing)
                TextField("Working directory", text: $state.folder)
                    .textFieldStyle(.roundedBorder)
                    .onSubmit(onRun)
            }
            HStack {
                Spacer()
                Button("Cancel", action: onCancel).keyboardShortcut(.cancelAction)
                Button("Run", action: onRun).keyboardShortcut(.defaultAction)
            }
        }
        .padding(14)
        .frame(width: 460)
    }
}
