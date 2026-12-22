import AppKit
import BlitterModel
import SwiftUI

/// A main window: the two sides next to each other, below them the Find panel (#48) while it
/// is shown, and the strip of running file operations, which takes no space while there are none.
/// There can be several (#96), each with a workspace of its own.
@MainActor
final class MainWindowController: NSWindowController, NSWindowDelegate {
    let workspace: Workspace
    let sideControllers: [SideViewController]
    let mainSplit = MainSplitViewController()
    let workspaceOutputHost = NSView()
    let outputController: OutputPaneController
    var outputLayoutConstraints: [NSLayoutConstraint] = []
    let editorSearchState = EditorSearchState()
    lazy var editorFindPanel = EditorFindReplacePanelController(state: editorSearchState, includesReplace: false)
    lazy var editorReplacePanel = EditorFindReplacePanelController(state: editorSearchState, includesReplace: true)
    lazy var editorFilterPanel = EditorFilterLinesPanelController()
    private var lastAppliedLayout: SplitLayoutMode = .dual
    private var lastAppliedModePair: (PaneMode, PaneMode) = (.files, .files)
    private var lastAppliedRatio = Workspace.defaultSplitRatio(left: .files, right: .files)
    private var isApplyingSplitLayout = false
    private let jobsController: JobsViewController
    /// The Jobs window (#112), every window's; tests give each window one of its own.
    var jobsWindow = JobsWindowController.shared
    let findController: FindPanelController
    /// The delete request the window has already asked about.
    private var askedDeleteToken: Int?
    /// Asks about changes automation clients want (#58).
    let automationPrompt = AutomationPrompt()
    /// The Batch Rename request the window has already shown.
    private var shownBatchRenameToken: Int?
    /// The Batch Rename sheet's model while it is open, kept up to date on every render.
    private(set) weak var batchRename: BatchRenameModel?
    /// Light and dark mode take different theme schemes (#21).
    private var appearanceObservation: NSKeyValueObservation?
    /// The toolbar (#88), from the settings.
    private(set) var toolbar: WindowToolbar?
    /// Runs after every render, e.g. to save the state for the next launch.
    var afterRender: (() -> Void)?
    /// Opens another main window at a folder (#96); the app sets it.
    var openWindow: ((String) -> Void)?

    /// "Blitter 0.4.0" (#117): the app's version, from its bundle (MARKETING_VERSION in
    /// project.yml); just "Blitter" without one.
    static func title(version: String? = Bundle.main.infoDictionary?["CFBundleShortVersionString"] as? String)
        -> String
    {
        guard let version, !version.isEmpty else {
            return "Blitter"
        }
        return "Blitter " + version
    }

    /// `frame`: where the window was (`NSWindow.frameDescriptor`); nil: where the first window
    /// was before #96, else centered.
    init(workspace: Workspace, frame: String? = nil) {
        self.workspace = workspace
        sideControllers = Side.allCases.map { SideViewController(workspace: workspace, side: $0) }
        outputController = OutputPaneController(workspace: workspace)
        jobsController = JobsViewController(workspace: workspace)
        findController = FindPanelController(workspace: workspace)
        let window = BlitterWindow(contentRect: NSRect(x: 0, y: 0, width: 1400, height: 800),
                                   styleMask: [.titled, .closable, .miniaturizable, .resizable],
                                   backing: .buffered,
                                   defer: false)
        window.title = Self.title()
        window.isReleasedWhenClosed = false // its controller owns it; a closed one goes with it (#96)
        super.init(window: window)
        window.delegate = self
        window.onKeyEquivalent = { [weak self] event in
            self?.handleWindowKeyEquivalent(event) ?? false
        }
        jobsController.showJobs = { [weak self] in self?.jobsWindow.showByUser() } // #112

        mainSplit.splitView.isVertical = true
        mainSplit.splitView.dividerStyle = .thin
        mainSplit.onDividerDoubleClick = { [weak self] in
            self?.workspace.perform(.resetSplitRatio)
        }
        mainSplit.onUserResize = { [weak self] ratio in
            self?.handleUserSplitResize(ratio)
        }
        for controller in sideControllers {
            let item = NSSplitViewItem(viewController: controller)
            // Above everything inside a side (tree and list hold at about .defaultLow): a side keeps
            // its width while the splitter between its tree and list moves, so that splitter only
            // trades width between the two. At the same priority, the right side's tree could not
            // be widened, and moving it pushed the splitter between the sides (owner's report,
            // 2026-11-01).
            item.holdingPriority = .defaultLow + 10
            item.canCollapse = true
            mainSplit.addSplitViewItem(item)
        }
        // Set after the items exist, so the saved divider position applies to them.
        mainSplit.splitView.autosaveName = AppEnvironment.autosaveName("MainSplit")
        let content = makeContent(mainSplit)
        window.contentViewController = content
        window.setContentSize(NSSize(width: 1400, height: 800))
        if let frame {
            window.setFrame(from: frame)
        } else if let name = AppEnvironment.autosaveName("MainWindow"), window.setFrameUsingName(name) {
            // The single window's place, saved by AppKit before #96.
        } else {
            window.center()
        }

        window.toolbarStyle = .unified
        toolbar = WindowToolbar(workspace: workspace, window: window)
        wireEditorAndOutputCallbacks()
        workspace.onChange = { [weak self] in self?.render() }
        appearanceObservation = window.observe(\.effectiveAppearance) { [weak self] _, _ in
            MainActor.assumeIsolated { self?.render() }
        }
        render()
    }

    /// The sides (+ dockable Output pane), then the Find panel, then the jobs strip, each spanning the window.
    private func makeContent(_ splitViewController: NSSplitViewController) -> NSViewController {
        let content = NSViewController()
        workspaceOutputHost.translatesAutoresizingMaskIntoConstraints = false
        splitViewController.view.translatesAutoresizingMaskIntoConstraints = false
        outputController.view.translatesAutoresizingMaskIntoConstraints = false
        workspaceOutputHost.addSubview(splitViewController.view)
        workspaceOutputHost.addSubview(outputController.view)
        applyOutputVisibility()

        let stack = NSStackView(views: [workspaceOutputHost, findController.view, jobsController.view])
        stack.orientation = .vertical
        stack.spacing = 0
        stack.distribution = .fill
        workspaceOutputHost.setContentHuggingPriority(.defaultLow, for: .vertical)
        // A vertical stack centers its views at their natural width; all span the window.
        for view in [workspaceOutputHost, findController.view, jobsController.view] {
            view.widthAnchor.constraint(equalTo: stack.widthAnchor).isActive = true
        }
        content.view = stack
        content.addChild(splitViewController)
        content.addChild(outputController)
        content.addChild(findController)
        content.addChild(jobsController)
        findController.onVisibilityChange = { [weak self] in
            guard let self, findController.view.isHidden else {
                return
            }
            sideControllers.first { $0.side == workspace.activeSide }?.focusList() // the keys go back
        }
        return content
    }

    @available(*, unavailable)
    required init?(coder _: NSCoder) {
        fatalError("init(coder:) is not supported")
    }

    func togglePreview(on side: Side) {
        sideControllers.first { $0.side == side }?.togglePreview()
    }

    /// Find… (⌘F, #48): Editor Find when active side is in Editor mode, else the file Find panel.
    @objc func showFind(_: Any?) {
        if workspace.paneMode(of: workspace.activeSide) == .editor {
            showEditorFind()
        } else {
            findController.show()
        }
    }

    /// Select by Pattern… (⌥⌘A): a sheet for the active side.
    @objc func showSelectByPattern(_: Any?) {
        guard let content = window?.contentViewController, content.presentedViewControllers?.isEmpty != false else {
            return
        }
        content.presentAsSheet(PatternSelectionSheet(workspace: workspace, side: workspace.activeSide))
    }

    func sideController(of side: Side) -> SideViewController? {
        sideControllers.first { $0.side == side }
    }

    func fileList(of side: Side) -> FileListViewController? {
        sideController(of: side)?.fileList
    }

    func focusPathField(of side: Side) {
        sideController(of: side)?.focusPathField()
    }

    private func handleWindowKeyEquivalent(_ event: NSEvent) -> Bool {
        if handleEditorKeyEquivalent(event) {
            return true
        }
        let flags = event.modifierFlags.intersection(.deviceIndependentFlagsMask)
        if flags == .command, let chars = event.charactersIgnoringModifiers, chars.count == 1,
           let digit = Int(chars), (1 ... 9).contains(digit)
        {
            let side = workspace.activeSide
            if workspace.paneMode(of: side) == .editor,
               let editor = sideController(of: side)?.editorController, digit <= editor.tabs.count
            {
                editor.selectTab(at: digit - 1)
                return true
            }
            if workspace.paneMode(of: side) == .files, digit <= workspace.tabCount(of: side) {
                workspace.perform(.selectTab(side, index: digit - 1))
                return true
            }
        }
        return false
    }

    private func handleUserSplitResize(_ ratio: Double) {
        guard !isApplyingSplitLayout, workspace.splitLayout == .dual else {
            return
        }
        let clamped = min(max(ratio, Workspace.minimumSplitRatio), Workspace.maximumSplitRatio)
        lastAppliedRatio = clamped
        DispatchQueue.main.async { [weak self] in
            guard let self, workspace.splitLayout == .dual else {
                return
            }
            workspace.perform(.setSplitRatio(clamped))
        }
    }

    private func applySplitLayoutIfNeeded() {
        let layout = workspace.splitLayout
        let modePair = (workspace.paneMode(of: .left), workspace.paneMode(of: .right))
        let targetRatio = workspace.splitRatio

        isApplyingSplitLayout = true
        defer { isApplyingSplitLayout = false }

        if layout != lastAppliedLayout {
            lastAppliedLayout = layout
            mainSplit.splitViewItems[0].isCollapsed = (layout == .singleRight)
            mainSplit.splitViewItems[1].isCollapsed = (layout == .singleLeft)
        }

        guard layout == .dual else {
            return
        }
        let modeChanged = modePair != lastAppliedModePair
        let ratioChanged = abs(targetRatio - lastAppliedRatio) > 0.005
        if modeChanged || ratioChanged {
            lastAppliedModePair = modePair
            lastAppliedRatio = targetRatio
            let available = mainSplit.splitView.bounds.width - mainSplit.splitView.dividerThickness
            if available > 100 {
                mainSplit.splitView.setPosition((available * targetRatio).rounded(), ofDividerAt: 0)
            }
        }
    }

    private func render() {
        applySplitLayoutIfNeeded()
        for controller in sideControllers {
            controller.render()
        }
        jobsController.render()
        jobsWindow.render(workspace) // #112: the one for every window
        findController.render()
        toolbar?.render()
        askToDeleteIfNeeded()
        automationPrompt.render(workspace, in: window)
        showBatchRenameIfNeeded()
        batchRename?.refresh()
        afterRender?()
    }

    /// Batch Rename shows in a sheet; it closes itself when done.
    private func showBatchRenameIfNeeded() {
        guard let request = workspace.batchRenameRequest, request.token != shownBatchRenameToken,
              let content = window?.contentViewController
        else {
            return
        }
        shownBatchRenameToken = request.token
        let model = BatchRenameModel(workspace: workspace, side: request.side)
        batchRename = model
        let sheet = NSHostingController(rootView: BatchRenameView(model: model))
        model.onClose = { [weak content, weak sheet] in
            if let sheet {
                content?.dismiss(sheet)
            }
        }
        content.presentAsSheet(sheet)
    }

    /// Delete Immediately asks in a sheet; the answer goes back as a command.
    private func askToDeleteIfNeeded() {
        guard let request = workspace.deleteRequest, request.token != askedDeleteToken, let window else {
            return
        }
        askedDeleteToken = request.token
        let alert = DeleteConfirmation.alert(for: request)
        alert.beginSheetModal(for: window) { [weak self] response in
            self?.workspace.perform(.answerDelete(token: request.token, delete: response == DeleteConfirmation.delete))
        }
    }
}

/// The question before deleting for good. Cancel is the default button (Return and Escape);
/// deleting takes a click on Delete, or ⇧⌥⌘⌫ to skip the question.
enum DeleteConfirmation {
    static let delete = NSApplication.ModalResponse.alertSecondButtonReturn

    /// An AppKit view: built on the main actor, like every caller (#75).
    @MainActor
    static func alert(for request: DeleteRequest) -> NSAlert {
        let alert = NSAlert()
        alert.alertStyle = .warning
        alert.messageText = message(for: request.paths)
        alert.informativeText = request.paths.count == 1
            ? "It is deleted right away, not moved to the Trash. This cannot be undone."
            : "They are deleted right away, not moved to the Trash. This cannot be undone."
        alert.addButton(withTitle: "Cancel")
        alert.addButton(withTitle: "Delete").hasDestructiveAction = true
        return alert
    }

    static func message(for paths: [String]) -> String {
        if paths.count == 1, let path = paths.first {
            return "Delete “\((path as NSString).lastPathComponent)” immediately?"
        }
        return "Delete \(paths.count) items immediately?"
    }
}
