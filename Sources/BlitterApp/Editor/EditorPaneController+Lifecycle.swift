import AppKit
import BlitterModel

/// SciTE Milestone 1 buffer lifecycle features (#151): encoding switching, Read-Only mode,
/// Save a Copy, Open Selected Filename, Copy Path, Revert, external change detection/reload,
/// Close All Tabs, and session persistence.
extension EditorPaneController {
    /// Test hook overriding external-change reload confirmation for dirty tabs.
    static var confirmExternalReloadHandler: (@MainActor (EditorDocumentTab) -> Bool)?
    /// Test hook overriding Revert confirmation for dirty tabs.
    static var confirmRevertHandler: (@MainActor (EditorDocumentTab) -> Bool)?

    // MARK: Encoding & Read-Only

    func setEncoding(_ encoding: BlitterEditorEncoding) {
        guard tabs.indices.contains(activeTabIndex), tabs[activeTabIndex].encoding != encoding else { return }
        tabs[activeTabIndex].encoding = encoding
        tabs[activeTabIndex].isDirty = true
        refreshTabBar()
        updateStatusBar()
    }

    func toggleReadOnly() {
        guard tabs.indices.contains(activeTabIndex) else { return }
        tabs[activeTabIndex].isReadOnly.toggle()
        host.readOnly = tabs[activeTabIndex].isReadOnly
        refreshTabBar()
        updateStatusBar()
    }

    func makeEncodingMenu() -> NSMenu {
        let menu = NSMenu(title: "Encoding")
        let current = activeTab?.encoding ?? .UTF8
        for entry in EditorDocumentTab.allEncodings {
            let item = menu.addItem(withTitle: entry.title, action: #selector(encodingSelected(_:)), keyEquivalent: "")
            item.target = self
            item.tag = entry.encoding.rawValue
            item.state = entry.encoding == current ? .on : .off
        }
        return menu
    }

    // MARK: Buffer commands (Save a Copy, Copy Path, Open Selected Filename, Close All)

    @discardableResult
    func saveCopyOfActiveDocument(to explicitPath: String? = nil) -> Bool {
        guard let tab = activeTab else {
            return false
        }
        let targetPath: String?
        if let explicitPath {
            targetPath = explicitPath
        } else {
            let panel = NSSavePanel()
            panel.title = "Save a Copy"
            panel.nameFieldStringValue = tab.title
            guard panel.runModal() == .OK, let url = panel.url else {
                return false
            }
            targetPath = url.path
        }
        guard let path = targetPath else {
            return false
        }
        if let error = host.saveCopy(toPath: path, encoding: tab.encoding) {
            workspace.perform(.showNotice("Could not save copy \((path as NSString).lastPathComponent): \(error)"))
            return false
        }
        return true
    }

    @discardableResult
    func copyActiveDocumentPath(pasteboard: NSPasteboard = .general) -> Bool {
        guard let path = activeTab?.path else {
            return false
        }
        pasteboard.clearContents()
        pasteboard.setString(path, forType: .string)
        return true
    }

    /// Parses a selected filename or caret token (with optional `:line` or `(line)` suffix) and
    /// resolves it relative to the current document's folder, the side's folder, or `~`.
    static func parseFileReference(_ raw: String, relativeTo baseDirs: [String], home: String)
        -> (path: String, line: Int?)?
    {
        let trimChars = CharacterSet.whitespacesAndNewlines.union(CharacterSet(charactersIn: "\"'<>`()[]{}"))
        var cleaned = raw.trimmingCharacters(in: trimChars)
        guard !cleaned.isEmpty, !cleaned.contains("\n") else {
            return nil
        }
        var lineNumber: Int?
        let parenLine = #/^(.+?)\((\d+)(?:,\d+)?\):?$/#
        let colonLine = #/^(.+?):(\d+)(?::\d+)?:?$/#
        if let match = cleaned.firstMatch(of: parenLine), let parsedLine = Int(match.output.2), parsedLine > 0 {
            cleaned = String(match.output.1)
            lineNumber = parsedLine
        } else if let match = cleaned.firstMatch(of: colonLine), let parsedLine = Int(match.output.2), parsedLine > 0 {
            cleaned = String(match.output.1)
            lineNumber = parsedLine
        }
        if cleaned == "~" {
            cleaned = home
        } else if cleaned.hasPrefix("~/") {
            cleaned = home + cleaned.dropFirst()
        }
        let candidates: [String] = if cleaned.hasPrefix("/") {
            [(cleaned as NSString).standardizingPath]
        } else {
            baseDirs.map { (($0 as NSString).appendingPathComponent(cleaned) as NSString).standardizingPath }
        }
        for candidate in candidates {
            var isDir: ObjCBool = false
            if FileManager.default.fileExists(atPath: candidate, isDirectory: &isDir), !isDir.boolValue {
                return (candidate, lineNumber)
            }
        }
        return nil
    }

    @discardableResult
    func openSelectedFilename() -> Bool {
        let selected = host.selectedText
        let raw = selected.isEmpty ? host.tokenAtCaret : selected
        var baseDirs: [String] = []
        if let docPath = activeTab?.path {
            baseDirs.append((docPath as NSString).deletingLastPathComponent)
        }
        let sideLoc = workspace.state(of: side).location
        if !sideLoc.isEmpty, !baseDirs.contains(sideLoc) {
            baseDirs.append(sideLoc)
        }
        guard let ref = Self.parseFileReference(raw, relativeTo: baseDirs, home: NSHomeDirectory()) else {
            let trimmed = raw.trimmingCharacters(in: .whitespacesAndNewlines)
            workspace.perform(.showNotice("Could not find file “\(trimmed)”."))
            return false
        }
        openFile(path: ref.path, gotoLine: ref.line)
        return true
    }

    func closeAllTabs() {
        guard confirmClosingDirtyTabs() else {
            return
        }
        for tab in tabs {
            if let ptr = tab.docPtr {
                host.releaseDocumentPointer(ptr)
            }
        }
        tabs.removeAll()
        activeTabIndex = 0
        newUntitledDocument()
        notifyTabsChanged()
    }

    // MARK: Revert & External Change Detection

    func revertActiveDocument() {
        guard tabs.indices.contains(activeTabIndex), tabs[activeTabIndex].path != nil else {
            return
        }
        let tab = tabs[activeTabIndex]
        if tab.isDirty, !confirmRevert(tab) {
            return
        }
        reloadTab(at: activeTabIndex, preserveLine: host.currentLine, notice: "Reverted \(tab.title).")
    }

    func reloadTab(at index: Int, preserveLine: Int?, notice: String? = nil) {
        guard tabs.indices.contains(index), let path = tabs[index].path else {
            return
        }
        let tabID = tabs[index].id
        let host = host
        let threshold = Self.largeFileThresholdBytes
        host.loadFile(atPath: path, largeThresholdBytes: threshold) { [weak self, host] result in
            MainActor.assumeIsolated {
                guard let self else {
                    if let docPtr = result.documentPointer {
                        host.releaseDocumentPointer(docPtr)
                    }
                    return
                }
                self.applyReloadResult(result, tabID: tabID, path: path, preserveLine: preserveLine, notice: notice)
            }
        }
    }

    private func applyReloadResult(_ result: BlitterEditorLoadResult, tabID: UUID, path: String,
                                   preserveLine: Int?, notice: String?)
    {
        guard let currentIndex = tabs.firstIndex(where: { $0.id == tabID }) else {
            if let docPtr = result.documentPointer {
                host.releaseDocumentPointer(docPtr)
            }
            return
        }
        if let error = result.errorMessage {
            workspace.perform(.showNotice("Could not reload \((path as NSString).lastPathComponent): \(error)"))
            return
        }
        guard let docPtr = result.documentPointer else {
            return
        }
        if let oldPtr = tabs[currentIndex].docPtr {
            host.releaseDocumentPointer(oldPtr)
        }
        tabs[currentIndex].docPtr = docPtr
        tabs[currentIndex].isDirty = false
        tabs[currentIndex].isLargeFile = result.isLargeFile
        tabs[currentIndex].eolMode = result.eolMode
        tabs[currentIndex].encoding = result.encoding
        tabs[currentIndex].diskModDate = result.modificationDate
        tabs[currentIndex].diskFileSize = result.byteCount
        if currentIndex == activeTabIndex {
            activateCurrentTab()
            host.setSavePoint()
            host.emptyUndoBuffer()
            if let preserveLine {
                host.gotoLine(min(preserveLine, max(1, host.lineCount)))
            }
        } else {
            refreshTabBar()
        }
        if let notice {
            positionLabel.stringValue = notice
        }
    }

    private struct DiskSnapshot: Sendable {
        let id: UUID, path: String, modDate: Date?, fileSize: UInt64?
    }

    private struct DiskChange: Sendable {
        let id: UUID, modDate: Date?, fileSize: UInt64
    }

    /// Checks all file-backed tabs off the main thread for on-disk modifications (#151).
    /// Clean tabs reload automatically; dirty tabs prompt the user before overwriting edits.
    func checkExternalChanges() {
        guard !isCheckingExternalChanges else {
            return
        }
        let snapshot: [DiskSnapshot] = tabs.compactMap { tab in
            guard let path = tab.path else { return nil }
            return DiskSnapshot(id: tab.id, path: path, modDate: tab.diskModDate, fileSize: tab.diskFileSize)
        }
        guard !snapshot.isEmpty else {
            return
        }
        isCheckingExternalChanges = true
        Task.detached(priority: .utility) { [weak self] in
            var changed: [DiskChange] = []
            for item in snapshot {
                guard let attrs = try? FileManager.default.attributesOfItem(atPath: item.path) else {
                    continue
                }
                let diskDate = attrs[.modificationDate] as? Date
                let diskSize = (attrs[.size] as? NSNumber)?.uint64Value ?? 0
                let dateChanged = diskDate != nil && item.modDate != nil && diskDate != item.modDate
                let sizeChanged = item.fileSize != nil && diskSize != item.fileSize
                if dateChanged || sizeChanged {
                    changed.append(DiskChange(id: item.id, modDate: diskDate, fileSize: diskSize))
                }
            }
            await MainActor.run { [weak self] in
                guard let self else { return }
                isCheckingExternalChanges = false
                for change in changed {
                    handleExternalChange(tabID: change.id, diskDate: change.modDate, diskSize: change.fileSize)
                }
            }
        }
    }

    private func handleExternalChange(tabID: UUID, diskDate: Date?, diskSize: UInt64) {
        guard let index = tabs.firstIndex(where: { $0.id == tabID }) else {
            return
        }
        let tab = tabs[index]
        if !tab.isDirty {
            let line = index == activeTabIndex ? host.currentLine : tab.lastCursorLine
            reloadTab(at: index, preserveLine: line, notice: "Reloaded \(tab.title) (changed on disk)")
        } else if confirmExternalReload(tab) {
            let line = index == activeTabIndex ? host.currentLine : tab.lastCursorLine
            reloadTab(at: index, preserveLine: line, notice: "Reloaded \(tab.title)")
        } else {
            // User chose to keep in-memory edits: record current disk stamp so we don't re-prompt.
            tabs[index].diskModDate = diskDate
            tabs[index].diskFileSize = diskSize
        }
    }

    func updateDiskStamp(at index: Int, path: String) {
        guard tabs.indices.contains(index),
              let attrs = try? FileManager.default.attributesOfItem(atPath: path)
        else {
            return
        }
        tabs[index].diskModDate = attrs[.modificationDate] as? Date
        tabs[index].diskFileSize = (attrs[.size] as? NSNumber)?.uint64Value
    }

    private func confirmRevert(_ tab: EditorDocumentTab) -> Bool {
        if let handler = Self.confirmRevertHandler {
            return handler(tab)
        }
        let alert = NSAlert()
        alert.alertStyle = .warning
        alert.messageText = "Revert “\(tab.title)” to the version on disk?"
        alert.informativeText = "Your unsaved changes will be lost."
        alert.addButton(withTitle: "Revert")
        alert.addButton(withTitle: "Cancel")
        return alert.runModal() == .alertFirstButtonReturn
    }

    private func confirmExternalReload(_ tab: EditorDocumentTab) -> Bool {
        if let handler = Self.confirmExternalReloadHandler {
            return handler(tab)
        }
        let alert = NSAlert()
        alert.alertStyle = .warning
        alert.messageText = "“\(tab.title)” changed on disk."
        alert.informativeText = "Reload it from disk and discard your unsaved edits, or keep your changes?"
        alert.addButton(withTitle: "Reload from Disk")
        alert.addButton(withTitle: "Keep My Changes")
        return alert.runModal() == .alertFirstButtonReturn
    }

    // MARK: Session Persistence

    func savedTabStates() -> (tabs: [WorkspaceState.EditorTabState], activeIndex: Int) {
        var result: [WorkspaceState.EditorTabState] = []
        var mappedActive = 0
        for (index, tab) in tabs.enumerated() {
            guard let path = tab.path else { continue }
            if index == activeTabIndex {
                mappedActive = result.count
            }
            let line = index == activeTabIndex ? host.currentLine : tab.lastCursorLine
            result.append(WorkspaceState.EditorTabState(path: path, line: line > 1 ? line : nil))
        }
        return (result, mappedActive)
    }

    func restoreSavedTabs(_ savedTabs: [WorkspaceState.EditorTabState], activeIndex: Int) {
        let existing = savedTabs.filter { FileManager.default.fileExists(atPath: $0.path) }
        guard !existing.isEmpty else {
            return
        }
        isRestoringTabs = true
        let clampedActive = min(max(0, activeIndex), existing.count - 1)
        let activePath = (existing[clampedActive].path as NSString).standardizingPath
        for entry in existing {
            openFile(path: entry.path, gotoLine: entry.line)
        }
        // Once restored tabs finish async loading, select the saved active tab.
        Task { [weak self] in
            for _ in 0 ..< 200 {
                guard let self else { return }
                if loadingPaths.isEmpty {
                    break
                }
                try? await Task.sleep(for: .milliseconds(15))
            }
            guard let self else { return }
            isRestoringTabs = false
            if let idx = tabs.firstIndex(where: { $0.path == activePath }) {
                selectTab(at: idx)
            }
        }
    }

    func notifyTabsChanged() {
        if !isRestoringTabs {
            onTabsChanged?()
        }
    }

    // MARK: Menu Actions

    @objc func encodingSelected(_ sender: NSMenuItem) {
        if let encoding = BlitterEditorEncoding(rawValue: sender.tag) {
            setEncoding(encoding)
        }
    }

    @objc func toggleReadOnlyClicked(_: Any?) { toggleReadOnly() }
    @objc func saveCopyClicked(_: Any?) { saveCopyOfActiveDocument() }
    @objc func revertClicked(_: Any?) { revertActiveDocument() }
    @objc func copyPathClicked(_: Any?) { copyActiveDocumentPath() }
    @objc func openSelectedFilenameClicked(_: Any?) { openSelectedFilename() }
    @objc func closeAllTabsClicked(_: Any?) { closeAllTabs() }
}
