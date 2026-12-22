import AppKit
import BlitterModel

/// One side of the window: a header bar (per-side tabs + `Files | Editor` mode switcher) above
/// either the folder tree + file list split view (`Files` mode) or the embedded Scintilla/Lexilla
/// editor (`Editor` mode).
@MainActor
final class SideViewController: NSViewController {
    let side: Side
    private let workspace: Workspace
    let headerBar: PaneHeaderBar
    private let filesSplit = NSSplitViewController()
    private let tree: FolderTreeViewController
    let fileList: FileListViewController
    let editorController: EditorPaneController
    private let contentHost = NSView()
    private var lastFocusedSide: Side?
    private var lastFocusedMode: PaneMode?

    /// Exposed for existing split-view layout helpers and tests.
    var splitView: NSSplitView {
        filesSplit.splitView
    }

    var splitViewItems: [NSSplitViewItem] {
        filesSplit.splitViewItems
    }

    init(workspace: Workspace, side: Side) {
        self.workspace = workspace
        self.side = side
        headerBar = PaneHeaderBar(workspace: workspace, side: side)
        tree = FolderTreeViewController(workspace: workspace, side: side)
        fileList = FileListViewController(workspace: workspace, side: side)
        editorController = EditorPaneController(workspace: workspace, side: side)
        super.init(nibName: nil, bundle: nil)
    }

    @available(*, unavailable)
    required init?(coder _: NSCoder) {
        fatalError("init(coder:) is not supported")
    }

    override func loadView() {
        view = NSView()
    }

    override func viewDidLoad() {
        super.viewDidLoad()
        filesSplit.splitView.isVertical = true
        filesSplit.splitView.dividerStyle = .thin
        let treeItem = NSSplitViewItem(viewController: tree)
        treeItem.minimumThickness = 140
        treeItem.maximumThickness = 500
        // The tree keeps its width when the window is resized; the file list takes the rest.
        treeItem.holdingPriority = .defaultLow + 1
        filesSplit.addSplitViewItem(treeItem)
        filesSplit.addSplitViewItem(NSSplitViewItem(viewController: fileList))
        // Set after the items exist, so the saved position applies to them.
        filesSplit.splitView.autosaveName = AppEnvironment.autosaveName("Side-\(side)")

        addChild(filesSplit)
        addChild(editorController)
        headerBar.editorBarView = editorController.tabBar
        headerBar.translatesAutoresizingMaskIntoConstraints = false
        contentHost.translatesAutoresizingMaskIntoConstraints = false
        filesSplit.view.translatesAutoresizingMaskIntoConstraints = false
        editorController.view.translatesAutoresizingMaskIntoConstraints = false

        view.addSubview(headerBar)
        view.addSubview(contentHost)
        contentHost.addSubview(filesSplit.view)
        contentHost.addSubview(editorController.view)

        NSLayoutConstraint.activate([
            headerBar.topAnchor.constraint(equalTo: view.topAnchor),
            headerBar.leadingAnchor.constraint(equalTo: view.leadingAnchor),
            headerBar.trailingAnchor.constraint(equalTo: view.trailingAnchor),

            contentHost.topAnchor.constraint(equalTo: headerBar.bottomAnchor),
            contentHost.leadingAnchor.constraint(equalTo: view.leadingAnchor),
            contentHost.trailingAnchor.constraint(equalTo: view.trailingAnchor),
            contentHost.bottomAnchor.constraint(equalTo: view.bottomAnchor),

            filesSplit.view.topAnchor.constraint(equalTo: contentHost.topAnchor),
            filesSplit.view.leadingAnchor.constraint(equalTo: contentHost.leadingAnchor),
            filesSplit.view.trailingAnchor.constraint(equalTo: contentHost.trailingAnchor),
            filesSplit.view.bottomAnchor.constraint(equalTo: contentHost.bottomAnchor),

            editorController.view.topAnchor.constraint(equalTo: contentHost.topAnchor),
            editorController.view.leadingAnchor.constraint(equalTo: contentHost.leadingAnchor),
            editorController.view.trailingAnchor.constraint(equalTo: contentHost.trailingAnchor),
            editorController.view.bottomAnchor.constraint(equalTo: contentHost.bottomAnchor),
        ])
        updateVisiblePane()
    }

    func render() {
        let palette = Palette(workspace.shownTheme,
                              appearance: view.window?.effectiveAppearance ?? NSApp.effectiveAppearance)
        headerBar.render(palette: palette)
        updateVisiblePane()
        tree.render()
        fileList.render()
        editorController.render()
        let mode = workspace.paneMode(of: side)
        let focusChanged = lastFocusedSide != workspace.activeSide || lastFocusedMode != mode
        lastFocusedSide = workspace.activeSide
        lastFocusedMode = mode
        // Move focus into the active side only when active side or pane mode changed (or when
        // nothing inside the window owns focus), never stealing focus from Find/Output panes (#134).
        if workspace.activeSide == side, let window = view.window,
           (window.firstResponder as? NSView)?.isDescendant(of: view) != true,
           focusChanged || window.firstResponder === window || window.firstResponder == nil
        {
            if mode == .editor {
                editorController.host.focusEditor()
            } else {
                fileList.focusList()
            }
        }
    }

    private func updateVisiblePane() {
        let isEditor = workspace.paneMode(of: side) == .editor
        filesSplit.view.isHidden = isEditor
        filesSplit.splitView.isHidden = isEditor
        editorController.view.isHidden = !isEditor
    }

    func togglePreview() {
        fileList.toggleQuickLook()
    }

    func focusPathField() {
        fileList.focusPathField()
    }

    func focusList() {
        fileList.focusList()
    }
}
