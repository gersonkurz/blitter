import AppKit

/// Document lifecycle, async ILoader loading, saving, tab closing, and Filter Lines for `EditorPaneController`.
extension EditorPaneController {
    enum DirtyTabDecision {
        case save
        case discard
        case cancel
    }

    /// Test hook overriding the modal dirty-tab alert (#133).
    static var confirmDirtyTabHandler: (@MainActor (EditorDocumentTab) -> DirtyTabDecision)?

    var hasDirtyTabs: Bool {
        tabs.contains { $0.isDirty }
    }

    /// Prompts for every dirty tab before closing the window or quitting; returns false if cancelled.
    func confirmClosingDirtyTabs() -> Bool {
        for index in tabs.indices where tabs[index].isDirty {
            if !confirmCloseDirtyTab(at: index) {
                return false
            }
        }
        return true
    }

    var activeTab: EditorDocumentTab? {
        tabs.indices.contains(activeTabIndex) ? tabs[activeTabIndex] : nil
    }

    func newUntitledDocument() {
        untitledCounter += 1
        let docPtr = host.createDocumentLarge(false)
        let tab = EditorDocumentTab(
            path: nil,
            title: "Untitled \(untitledCounter)",
            docPtr: docPtr,
            lexerName: "null"
        )
        tabs.append(tab)
        activeTabIndex = tabs.count - 1
        activateCurrentTab()
    }

    func openFile(path: String, gotoLine: Int? = nil) {
        let standardized = (path as NSString).standardizingPath
        if let existingIndex = tabs.firstIndex(where: { $0.path == standardized }) {
            selectTab(at: existingIndex)
            if let gotoLine {
                host.gotoLine(gotoLine)
            }
            return
        }
        if loadingPaths.contains(standardized) {
            if let gotoLine {
                pendingGotoLines[standardized] = gotoLine
            }
            return
        }

        // Reuse a clean, empty single untitled tab when opening the first real file.
        let reuseUntitled = tabs.count == 1 && tabs[0].path == nil && !tabs[0].isDirty && host.text.isEmpty
        loadingPaths.insert(standardized)
        if let gotoLine {
            pendingGotoLines[standardized] = gotoLine
        }

        positionLabel.stringValue = "Loading \((standardized as NSString).lastPathComponent)…"
        let host = host
        let threshold = Self.largeFileThresholdBytes
        host.loadFile(atPath: standardized, largeThresholdBytes: threshold) { [weak self, host] result in
            MainActor.assumeIsolated {
                guard let self else {
                    if let docPtr = result.documentPointer {
                        host.releaseDocumentPointer(docPtr)
                    }
                    return
                }
                self.finishLoadingFile(path: standardized, result: result, reuseUntitled: reuseUntitled,
                                       gotoLine: gotoLine)
            }
        }
    }

    private func finishLoadingFile(path: String, result: BlitterEditorLoadResult,
                                   reuseUntitled: Bool, gotoLine: Int?)
    {
        loadingPaths.remove(path)
        let targetLine = pendingGotoLines.removeValue(forKey: path) ?? gotoLine
        if let error = result.errorMessage {
            workspace.perform(.showNotice("Could not open \((path as NSString).lastPathComponent): \(error)"))
            updateStatusBar()
            return
        }
        guard let docPtr = result.documentPointer else {
            return
        }
        if let existingIndex = tabs.firstIndex(where: { $0.path == path }) {
            host.releaseDocumentPointer(docPtr)
            selectTab(at: existingIndex)
            if let targetLine {
                host.gotoLine(targetLine)
            }
            return
        }
        let lexer = BlitterScintillaHost.detectLexer(forPath: path)
        let tab = EditorDocumentTab(
            path: path,
            title: (path as NSString).lastPathComponent,
            docPtr: docPtr,
            lexerName: lexer,
            isDirty: false,
            isLargeFile: result.isLargeFile,
            eolMode: result.eolMode
        )
        if reuseUntitled, tabs.count == 1, tabs[0].path == nil, !tabs[0].isDirty {
            if let oldPtr = tabs[0].docPtr {
                host.releaseDocumentPointer(oldPtr)
            }
            tabs[0] = tab
            activeTabIndex = 0
        } else {
            tabs.append(tab)
            activeTabIndex = tabs.count - 1
        }
        activateCurrentTab()
        host.setSavePoint()
        host.emptyUndoBuffer()
        if let targetLine {
            host.gotoLine(targetLine)
        }
    }

    func selectTab(at index: Int) {
        guard tabs.indices.contains(index) else { return }
        activeTabIndex = index
        activateCurrentTab()
    }

    func nextTab() {
        guard tabs.count > 1 else { return }
        selectTab(at: (activeTabIndex + 1) % tabs.count)
    }

    func previousTab() {
        guard tabs.count > 1 else { return }
        selectTab(at: (activeTabIndex + tabs.count - 1) % tabs.count)
    }

    @discardableResult
    func saveActiveDocument(saveAs: Bool) -> Bool {
        guard tabs.indices.contains(activeTabIndex) else { return false }
        var targetPath = saveAs ? nil : tabs[activeTabIndex].path
        if targetPath == nil {
            let panel = NSSavePanel()
            panel.nameFieldStringValue = tabs[activeTabIndex].title
            guard panel.runModal() == .OK, let url = panel.url else {
                return false
            }
            targetPath = url.path
        }
        guard let path = targetPath else { return false }
        if let error = host.saveDocument(toPath: path) {
            workspace.perform(.showNotice("Could not save \((path as NSString).lastPathComponent): \(error)"))
            return false
        }
        tabs[activeTabIndex].path = (path as NSString).standardizingPath
        tabs[activeTabIndex].title = (path as NSString).lastPathComponent
        tabs[activeTabIndex].lexerName = BlitterScintillaHost.detectLexer(forPath: path)
        tabs[activeTabIndex].isDirty = false
        appliedThemeKey = ""
        applyThemeAndLexer()
        refreshTabBar()
        updateStatusBar()
        return true
    }

    func closeTab(at index: Int, force: Bool = false) {
        guard tabs.indices.contains(index) else { return }
        if !force, tabs[index].isDirty, !confirmCloseDirtyTab(at: index) {
            return
        }
        let removed = tabs.remove(at: index)
        if let ptr = removed.docPtr {
            host.releaseDocumentPointer(ptr)
        }
        if tabs.isEmpty {
            newUntitledDocument()
            return
        }
        if activeTabIndex >= tabs.count {
            activeTabIndex = tabs.count - 1
        } else if index < activeTabIndex {
            activeTabIndex -= 1
        }
        activateCurrentTab()
    }

    func closeActiveTab() {
        closeTab(at: activeTabIndex)
    }

    func closeOtherTabs(keepIndex: Int) {
        guard tabs.indices.contains(keepIndex), tabs.count > 1 else { return }
        for idx in tabs.indices.reversed() where idx != keepIndex {
            closeTab(at: idx)
        }
    }

    private func confirmCloseDirtyTab(at index: Int) -> Bool {
        let tab = tabs[index]
        let decision: DirtyTabDecision
        if let handler = Self.confirmDirtyTabHandler {
            decision = handler(tab)
        } else {
            let alert = NSAlert()
            alert.alertStyle = .warning
            alert.messageText = "Save changes to “\(tab.title)”?"
            alert.informativeText = "Your changes will be lost if you close without saving."
            alert.addButton(withTitle: "Save")
            alert.addButton(withTitle: "Don't Save")
            alert.addButton(withTitle: "Cancel")
            switch alert.runModal() {
            case .alertFirstButtonReturn:
                decision = .save
            case .alertSecondButtonReturn:
                decision = .discard
            default:
                decision = .cancel
            }
        }
        switch decision {
        case .save:
            selectTab(at: index)
            return saveActiveDocument(saveAs: false)
        case .discard:
            return true
        case .cancel:
            return false
        }
    }

    @discardableResult
    func applyFilterLines(pattern: String, matchCase: Bool, regex: Bool, invert: Bool) -> BlitterEditorFilterResult {
        let res = host.filterLines(matching: pattern, matchCase: matchCase, regex: regex, invert: invert)
        if tabs.indices.contains(activeTabIndex) {
            tabs[activeTabIndex].filterPattern = pattern.isEmpty ? nil : pattern
            tabs[activeTabIndex].filterMatchCase = matchCase
            tabs[activeTabIndex].filterRegex = regex
            tabs[activeTabIndex].filterInvert = invert
            tabs[activeTabIndex].filteredVisibleLines = res.visibleLineCount
            tabs[activeTabIndex].filteredTotalLines = res.totalLineCount
        }
        updateStatusBar()
        return res
    }

    func showAllLines() {
        host.showAllLines()
        if tabs.indices.contains(activeTabIndex) {
            tabs[activeTabIndex].filterPattern = nil
            tabs[activeTabIndex].filterMatchCase = false
            tabs[activeTabIndex].filterRegex = false
            tabs[activeTabIndex].filterInvert = false
            tabs[activeTabIndex].filteredVisibleLines = 0
            tabs[activeTabIndex].filteredTotalLines = 0
        }
        updateStatusBar()
    }

    func activateCurrentTab() {
        guard tabs.indices.contains(activeTabIndex) else { return }
        let tab = tabs[activeTabIndex]
        if let docPtr = tab.docPtr {
            host.setDocumentPointer(docPtr)
        }
        host.eolMode = tab.eolMode
        if let pattern = tab.filterPattern, !pattern.isEmpty {
            let res = host.filterLines(matching: pattern, matchCase: tab.filterMatchCase,
                                       regex: tab.filterRegex, invert: tab.filterInvert)
            tabs[activeTabIndex].filteredVisibleLines = res.visibleLineCount
            tabs[activeTabIndex].filteredTotalLines = res.totalLineCount
        } else {
            host.showAllLines()
        }
        appliedThemeKey = ""
        applyThemeAndLexer()
        refreshTabBar()
        updateStatusBar()
    }

    func openFileDialog() {
        let panel = NSOpenPanel()
        panel.canChooseFiles = true
        panel.canChooseDirectories = false
        panel.allowsMultipleSelection = true
        let defaultDir = workspace.state(of: side).location
        if !defaultDir.isEmpty {
            panel.directoryURL = URL(fileURLWithPath: defaultDir, isDirectory: true)
        }
        guard panel.runModal() == .OK else { return }
        for url in panel.urls {
            openFile(path: url.path)
        }
    }

    func makeEditorContextMenu() -> NSMenu {
        let menu = NSMenu(title: "Editor")
        let add: (String, Selector) -> NSMenuItem = { title, action in
            let item = menu.addItem(withTitle: title, action: action, keyEquivalent: "")
            item.target = self
            return item
        }
        _ = add("Undo", #selector(editorUndo(_:)))
        _ = add("Redo", #selector(editorRedo(_:)))
        menu.addItem(.separator())
        _ = add("Cut", #selector(editorCut(_:)))
        _ = add("Copy", #selector(editorCopy(_:)))
        _ = add("Paste", #selector(editorPaste(_:)))
        _ = add("Select All", #selector(editorSelectAll(_:)))
        menu.addItem(.separator())
        _ = add("Find…", #selector(findClicked(_:)))
        _ = add("Replace…", #selector(replaceClicked(_:)))
        _ = add("Filter Lines…", #selector(filterClicked(_:)))
        if activeTab?.filterPattern != nil {
            _ = add("Show All Lines", #selector(showAllLinesClicked(_:)))
        }
        menu.addItem(.separator())
        let wrapItem = add("Word Wrap", #selector(toggleWrapClicked(_:)))
        wrapItem.state = host.wordWrap ? .on : .off
        let wsItem = add("Show Whitespace", #selector(toggleWhitespaceClicked(_:)))
        wsItem.state = host.showWhitespace ? .on : .off
        menu.addItem(.separator())
        _ = add("Save", #selector(saveClicked(_:)))
        _ = add("Save As…", #selector(saveAsClicked(_:)))
        if activeTab?.path != nil {
            _ = add("Reveal in Finder", #selector(revealActiveDocument(_:)))
        }
        return menu
    }

    @objc private func editorUndo(_: Any?) { host.undoEditor() }
    @objc private func editorRedo(_: Any?) { host.redoEditor() }
    @objc private func editorCut(_: Any?) { host.cutEditor() }
    @objc private func editorCopy(_: Any?) { host.copyEditor() }
    @objc private func editorPaste(_: Any?) { host.pasteEditor() }
    @objc private func editorSelectAll(_: Any?) { host.selectAllEditor() }

    @objc private func revealActiveDocument(_: Any?) {
        guard let path = activeTab?.path else { return }
        NSWorkspace.shared.activateFileViewerSelecting([URL(fileURLWithPath: path)])
    }
}
