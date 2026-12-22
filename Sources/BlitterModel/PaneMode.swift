import Foundation

/// What a side of the workspace displays: a file manager pane or an integrated editor pane.
public enum PaneMode: String, Codable, Equatable, Sendable {
    case files
    case editor
}

/// How the two sides of a window are arranged horizontally.
public enum SplitLayoutMode: String, Codable, Equatable, Sendable {
    case dual
    case singleLeft
    case singleRight
}

/// All state owned by one side of a window: its active mode (`files` or `editor`) and its
/// ordered list of file-browser tabs.
public struct PaneState: Sendable {
    public internal(set) var mode: PaneMode = .files
    public internal(set) var tabs: [SideState]
    public internal(set) var activeTabIndex = 0
    public internal(set) var editorTabs: [WorkspaceState.EditorTabState] = []
    public internal(set) var activeEditorTabIndex = 0

    init(initialTab: SideState, mode: PaneMode = .files,
         editorTabs: [WorkspaceState.EditorTabState] = [], activeEditorTabIndex: Int = 0)
    {
        self.mode = mode
        tabs = [initialTab]
        activeTabIndex = 0
        self.editorTabs = editorTabs
        self.activeEditorTabIndex = min(max(0, activeEditorTabIndex), max(0, editorTabs.count - 1))
    }

    init(tabs: [SideState], activeTabIndex: Int, mode: PaneMode = .files,
         editorTabs: [WorkspaceState.EditorTabState] = [], activeEditorTabIndex: Int = 0)
    {
        self.mode = mode
        self.tabs = tabs
        self.activeTabIndex = min(max(0, activeTabIndex), max(0, tabs.count - 1))
        self.editorTabs = editorTabs
        self.activeEditorTabIndex = min(max(0, activeEditorTabIndex), max(0, editorTabs.count - 1))
    }

    var activeTab: SideState {
        get { tabs[activeTabIndex] }
        set { tabs[activeTabIndex] = newValue }
    }
}

/// Zero-overhead storage for both sides' `PaneState` while keeping `sides[side]` as direct
/// read/write access to each side's active tab.
struct PaneStore: Sendable {
    var left: PaneState
    var right: PaneState

    init(left: PaneState, right: PaneState) {
        self.left = left
        self.right = right
    }

    init(left: SideState, right: SideState) {
        self.left = PaneState(initialTab: left)
        self.right = PaneState(initialTab: right)
    }

    subscript(pane side: Side) -> PaneState {
        get {
            switch side {
            case .left: left
            case .right: right
            }
        }
        set {
            switch side {
            case .left: left = newValue
            case .right: right = newValue
            }
        }
    }

    subscript(side: Side) -> SideState? {
        get {
            switch side {
            case .left: left.activeTab
            case .right: right.activeTab
            }
        }
        set {
            guard let newValue else {
                return
            }
            switch side {
            case .left: left.activeTab = newValue
            case .right: right.activeTab = newValue
            }
        }
    }

    var values: [SideState] {
        [left.activeTab, right.activeTab]
    }
}
