import AppKit
import BlitterModel

/// Editor & Output pane coordination for `MainWindowController`: `F4` open-in-editor, Find/Replace,
/// Filter Lines, Save/Save As, and bottom/right dockable Output / Find-in-Files pane.
extension MainWindowController {
    func wireEditorAndOutputCallbacks() {
        for sideController in sideControllers {
            let side = sideController.side
            let editor = sideController.editorController
            editor.onRequestFind = { [weak self] _ in self?.showEditorFind() }
            editor.onRequestReplace = { [weak self] _ in self?.showEditorReplace() }
            editor.onRequestFilterLines = { [weak self] _ in self?.showEditorFilterLines() }
            editor.onToggleOutputPane = { [weak self] in self?.toggleOutputPane() }
            editor.onTabsChanged = { [weak self] in self?.syncSavedEditorTabs(for: side) }
            editor.restoreSavedTabs(workspace.savedEditorTabs(of: side),
                                    activeIndex: workspace.savedActiveEditorTabIndex(of: side))
        }
        outputController.onOpenLocation = { [weak self] path, line in
            self?.openFileInEditor(path: path, gotoLine: line)
        }
        outputController.onDockChanged = { [weak self] dock in
            self?.applyOutputDock(dock)
        }
        outputController.onClose = { [weak self] in
            self?.applyOutputVisibility()
        }
    }

    private func findPanel() -> EditorFindReplacePanelController {
        if let existing = editorFindPanel {
            return existing
        }
        let panel = EditorFindReplacePanelController(state: editorSearchState, includesReplace: false)
        panel.targetProvider = { [weak self] in self?.targetEditorController() }
        editorFindPanel = panel
        return panel
    }

    private func replacePanel() -> EditorFindReplacePanelController {
        if let existing = editorReplacePanel {
            return existing
        }
        let panel = EditorFindReplacePanelController(state: editorSearchState, includesReplace: true)
        panel.targetProvider = { [weak self] in self?.targetEditorController() }
        editorReplacePanel = panel
        return panel
    }

    private func filterPanel() -> EditorFilterLinesPanelController {
        if let existing = editorFilterPanel {
            return existing
        }
        let panel = EditorFilterLinesPanelController()
        panel.targetProvider = { [weak self] in self?.targetEditorController() }
        editorFilterPanel = panel
        return panel
    }

    private func goToLinePanel() -> EditorGoToLinePanelController {
        if let existing = editorGoToLinePanel {
            return existing
        }
        let panel = EditorGoToLinePanelController()
        panel.targetProvider = { [weak self] in self?.targetEditorController() }
        editorGoToLinePanel = panel
        return panel
    }

    private func indentationPanel() -> EditorIndentationPanelController {
        if let existing = editorIndentationPanel {
            return existing
        }
        let panel = EditorIndentationPanelController()
        panel.targetProvider = { [weak self] in self?.targetEditorController() }
        editorIndentationPanel = panel
        return panel
    }

    private func runCommandPanel() -> EditorRunCommandPanelController {
        if let existing = editorRunCommandPanel {
            return existing
        }
        let panel = EditorRunCommandPanelController()
        panel.onRun = { [weak self] command, folder in
            guard let self else { return }
            if outputController.view.isHidden {
                outputController.show(defaultFolder: folder)
                applyOutputVisibility()
            }
            outputController.runShellCommand(command, in: folder)
        }
        editorRunCommandPanel = panel
        return panel
    }

    func windowDidBecomeKey(_: Notification) {
        for sideController in sideControllers {
            sideController.editorController.checkExternalChanges()
        }
    }

    func syncSavedEditorTabs(for side: Side) {
        guard let editor = sideController(of: side)?.editorController else {
            return
        }
        let state = editor.savedTabStates()
        workspace.perform(.setEditorTabs(side, state.tabs, activeIndex: state.activeIndex))
    }

    func windowWillClose(_: Notification) {
        for sideController in sideControllers {
            syncSavedEditorTabs(for: sideController.side)
        }
        editorFindPanel?.close()
        editorReplacePanel?.close()
        editorFilterPanel?.close()
        editorGoToLinePanel?.close()
        editorIndentationPanel?.close()
        editorRunCommandPanel?.close()
        outputController.stopCommand()
    }

    /// Whether either side's integrated editor has unsaved changes (#133).
    var hasDirtyEditorTabs: Bool {
        sideControllers.contains { $0.editorController.hasDirtyTabs }
    }

    /// Prompts to save/discard dirty tabs in both sides' editors; returns false if cancelled (#133).
    func confirmClosingDirtyEditors() -> Bool {
        for sideController in sideControllers where !sideController.editorController.confirmClosingDirtyTabs() {
            return false
        }
        return true
    }

    func windowShouldClose(_: NSWindow) -> Bool {
        confirmClosingDirtyEditors()
    }

    /// The editor controller that receives Find/Replace/Save/Filter commands: the active side if it
    /// is in `.editor` mode, otherwise the opposite side if that one is in `.editor` mode.
    func targetEditorController() -> EditorPaneController? {
        if workspace.paneMode(of: workspace.activeSide) == .editor {
            return sideController(of: workspace.activeSide)?.editorController
        }
        let other = workspace.activeSide.opposite
        if workspace.paneMode(of: other) == .editor {
            return sideController(of: other)?.editorController
        }
        return nil
    }

    /// Opens files in the integrated editor. When `targetSide` is specified (e.g. `Edit in Other Pane`
    /// or `Edit in This Pane`), ensures Dual layout if needed so the target side is visible.
    func openFilesInEditor(_ paths: [String], targetSide explicitSide: Side? = nil, gotoLine: Int? = nil) {
        guard !paths.isEmpty else { return }
        let targetSide: Side = if let explicitSide {
            explicitSide
        } else if workspace.paneMode(of: workspace.activeSide) == .editor {
            workspace.activeSide
        } else if workspace.splitLayout == .dual {
            workspace.activeSide.opposite
        } else {
            workspace.activeSide
        }
        if workspace.splitLayout != .dual {
            let isHidden = (workspace.splitLayout == .singleLeft && targetSide == .right)
                || (workspace.splitLayout == .singleRight && targetSide == .left)
            if isHidden {
                workspace.perform(.setSplitLayout(.dual))
            }
        }
        workspace.perform(.setPaneMode(targetSide, .editor))
        workspace.perform(.activate(targetSide))
        guard let editor = sideController(of: targetSide)?.editorController else { return }
        for (index, path) in paths.enumerated() {
            editor.openFile(path: path, gotoLine: index == 0 ? gotoLine : nil)
        }
        editor.host.focusEditor()
    }

    func openFileInEditor(path: String, gotoLine: Int? = nil) {
        openFilesInEditor([path], gotoLine: gotoLine)
    }

    func openFileInEditorDialog() {
        let side = workspace.paneMode(of: workspace.activeSide) == .editor
            ? workspace.activeSide
            : (workspace.splitLayout == .dual ? workspace.activeSide.opposite : workspace.activeSide)
        workspace.perform(.setPaneMode(side, .editor))
        workspace.perform(.activate(side))
        sideController(of: side)?.editorController.openFileDialog()
    }

    func saveActiveEditor(saveAs: Bool) {
        targetEditorController()?.saveActiveDocument(saveAs: saveAs)
    }

    func showEditorFind() {
        let prefill = targetEditorController()?.host.selectedText
        findPanel().show(prefill: prefill)
    }

    func showEditorReplace() {
        let prefill = targetEditorController()?.host.selectedText
        replacePanel().show(prefill: prefill)
    }

    func showEditorFilterLines() {
        filterPanel().show()
    }

    func showEditorGoToLine() {
        goToLinePanel().show()
    }

    func showEditorIndentationSettings() {
        indentationPanel().show()
    }

    func showEditorRunCommand() {
        let docDir = targetEditorController()?.activeTab?.path.map { ($0 as NSString).deletingLastPathComponent }
        let defaultFolder = docDir ?? workspace.state(of: workspace.activeSide).location
        runCommandPanel().show(defaultFolder: defaultFolder)
    }

    @discardableResult
    func stepOutputMessage(forward: Bool) -> Bool {
        if outputController.view.isHidden {
            outputController.show(defaultFolder: workspace.state(of: workspace.activeSide).location)
            applyOutputVisibility()
        }
        return outputController.stepMessage(forward: forward)
    }

    func switchEditorOutputFocus() {
        if let responderView = window?.firstResponder as? NSView,
           responderView.isDescendant(of: outputController.view)
        {
            targetEditorController()?.host.focusEditor()
            return
        }
        if outputController.view.isHidden {
            let folder = workspace.state(of: workspace.activeSide).location
            outputController.show(defaultFolder: folder)
            applyOutputVisibility()
        }
        outputController.focusOutput()
    }

    func showEditorIncrementalSearch() {
        guard let editor = targetEditorController() else { return }
        editor.showIncrementalSearch(prefill: editor.host.selectedText)
    }

    @discardableResult
    func editorFindNext(reverse: Bool) -> Bool {
        guard let editor = targetEditorController() else { return false }
        return editor.findNext(reverse: reverse, using: editorSearchState)
    }

    @discardableResult
    func editorUseSelectionForFind() -> Bool {
        guard let editor = targetEditorController() else { return false }
        return editor.useSelectionForFind(using: editorSearchState)
    }

    @discardableResult
    func editorFindSelected(reverse: Bool) -> Bool {
        guard let editor = targetEditorController() else { return false }
        return editor.findSelected(reverse: reverse, using: editorSearchState)
    }

    func toggleOutputPane() {
        if outputController.view.isHidden {
            let folder = workspace.state(of: workspace.activeSide).location
            outputController.show(defaultFolder: folder)
        } else {
            outputController.view.isHidden = true
        }
        applyOutputVisibility()
    }

    func applyOutputDock(_: OutputPaneController.DockSide) {
        applyOutputVisibility()
    }

    func applyOutputVisibility() {
        NSLayoutConstraint.deactivate(outputLayoutConstraints)
        let host = workspaceOutputHost
        let split = mainSplit.view
        let out = outputController.view
        if out.isHidden {
            outputLayoutConstraints = [
                split.topAnchor.constraint(equalTo: host.topAnchor),
                split.leadingAnchor.constraint(equalTo: host.leadingAnchor),
                split.trailingAnchor.constraint(equalTo: host.trailingAnchor),
                split.bottomAnchor.constraint(equalTo: host.bottomAnchor),
            ]
        } else if outputController.dockSide == .right {
            outputLayoutConstraints = [
                split.topAnchor.constraint(equalTo: host.topAnchor),
                split.leadingAnchor.constraint(equalTo: host.leadingAnchor),
                split.bottomAnchor.constraint(equalTo: host.bottomAnchor),
                split.trailingAnchor.constraint(equalTo: out.leadingAnchor),
                out.topAnchor.constraint(equalTo: host.topAnchor),
                out.trailingAnchor.constraint(equalTo: host.trailingAnchor),
                out.bottomAnchor.constraint(equalTo: host.bottomAnchor),
                out.widthAnchor.constraint(equalToConstant: 360),
            ]
        } else {
            outputLayoutConstraints = [
                split.topAnchor.constraint(equalTo: host.topAnchor),
                split.leadingAnchor.constraint(equalTo: host.leadingAnchor),
                split.trailingAnchor.constraint(equalTo: host.trailingAnchor),
                split.bottomAnchor.constraint(equalTo: out.topAnchor),
                out.leadingAnchor.constraint(equalTo: host.leadingAnchor),
                out.trailingAnchor.constraint(equalTo: host.trailingAnchor),
                out.bottomAnchor.constraint(equalTo: host.bottomAnchor),
                out.heightAnchor.constraint(equalToConstant: 210),
            ]
        }
        NSLayoutConstraint.activate(outputLayoutConstraints)
    }

    func handleEditorKeyEquivalent(_ event: NSEvent) -> Bool {
        let flags = event.modifierFlags.intersection(.deviceIndependentFlagsMask)
        let chars = event.charactersIgnoringModifiers ?? ""
        let f4Key = String(Character(UnicodeScalar(NSF4FunctionKey)!)) // swiftlint:disable:this force_unwrapping

        if flags.isEmpty, chars == f4Key, workspace.paneMode(of: workspace.activeSide) == .files {
            workspace.perform(.runAction("edit-in-other-pane", workspace.activeSide))
            return true
        }
        if flags == .command, chars.lowercased() == "s", targetEditorController() != nil {
            saveActiveEditor(saveAs: false)
            return true
        }
        if flags == [.command, .shift], chars.lowercased() == "s", targetEditorController() != nil {
            saveActiveEditor(saveAs: true)
            return true
        }
        if flags == [.command, .option], chars.lowercased() == "f", targetEditorController() != nil {
            showEditorReplace()
            return true
        }
        if flags == [.command, .shift], chars.lowercased() == "l", targetEditorController() != nil {
            showEditorFilterLines()
            return true
        }
        if flags == .option, chars.lowercased() == "z", let editor = targetEditorController() {
            editor.toggleWrapClicked(nil)
            return true
        }
        if flags == [.command, .shift], chars.lowercased() == "o" {
            toggleOutputPane()
            return true
        }
        return handleEditorNavigationKeyEquivalent(flags: flags, chars: chars)
    }

    private func handleEditorNavigationKeyEquivalent(flags: NSEvent.ModifierFlags, chars: String) -> Bool {
        guard let editor = targetEditorController() else {
            return false
        }
        let f2Key = String(Character(UnicodeScalar(NSF2FunctionKey)!)) // swiftlint:disable:this force_unwrapping
        let f3Key = String(Character(UnicodeScalar(NSF3FunctionKey)!)) // swiftlint:disable:this force_unwrapping
        if flags.isEmpty, chars == f3Key {
            _ = editorFindNext(reverse: false)
            return true
        }
        if flags == .shift, chars == f3Key {
            _ = editorFindNext(reverse: true)
            return true
        }
        // F2 / Shift+F2 act as Bookmark Next/Previous and Option+Up/Down move lines in Editor mode.
        if workspace.paneMode(of: workspace.activeSide) == .editor {
            let upKey = AppDelegate.keyEquivalent(Shortcut(.upArrow))
            let downKey = AppDelegate.keyEquivalent(Shortcut(.downArrow))
            if flags.isEmpty, chars == f2Key {
                editor.nextBookmark()
                return true
            }
            if flags == .shift, chars == f2Key {
                editor.previousBookmark()
                return true
            }
            if flags == .option, chars == upKey {
                editor.moveSelectedLinesUp()
                return true
            }
            if flags == .option, chars == downKey {
                editor.moveSelectedLinesDown()
                return true
            }
        }
        return false
    }
}
