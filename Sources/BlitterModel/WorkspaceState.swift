/// What a later launch restores: each side's folder(s), pane mode, sort order, split layout,
/// whether hidden files are shown, and the tree's favorites.
public struct WorkspaceState: Codable, Equatable, Sendable {
    /// Persisted file-backed editor tab for restoring open editor sessions across launches (#151).
    public struct EditorTabState: Codable, Equatable, Sendable {
        public var path: String
        public var line: Int?

        public init(path: String, line: Int? = nil) {
            self.path = path
            self.line = line
        }
    }

    public struct SideSettings: Codable, Equatable, Sendable {
        public var location: String
        public var sort: ListSort
        /// The file list's columns if the user changed them (#25), else nil. Names, so a column
        /// a later version drops cannot make the whole state unreadable.
        public var columns: [String]?
        /// The recent folders (#74, #90); nil in a state saved before it.
        public var recentFolders: RecentFolders?
        /// All tab locations on this side when more than one tab is open; nil for a single tab.
        public var tabLocations: [String]?
        /// Active tab index when `tabLocations` is present.
        public var activeTabIndex: Int?
        /// Pane mode (`files` or `editor`); nil means `.files`.
        public var paneMode: PaneMode?
        /// Open file-backed editor tabs on this side (#151); nil when none.
        public var editorTabs: [EditorTabState]?
        /// Active editor tab index when `editorTabs` is present.
        public var activeEditorTabIndex: Int?

        public init(location: String, sort: ListSort, columns: [String]? = nil, recentFolders: RecentFolders? = nil,
                    tabLocations: [String]? = nil, activeTabIndex: Int? = nil, paneMode: PaneMode? = nil,
                    editorTabs: [EditorTabState]? = nil, activeEditorTabIndex: Int? = nil)
        {
            self.location = location
            self.sort = sort
            self.columns = columns
            self.recentFolders = recentFolders
            self.tabLocations = tabLocations
            self.activeTabIndex = activeTabIndex
            self.paneMode = paneMode
            self.editorTabs = editorTabs
            self.activeEditorTabIndex = activeEditorTabIndex
        }
    }

    public var left: SideSettings
    public var right: SideSettings
    public var showsHiddenFiles: Bool
    /// The tree's favorites; nil (a state saved before they could change) means the defaults.
    public var favorites: [String]?
    /// Dual / SingleLeft / SingleRight; nil means `.dual`.
    public var splitLayout: SplitLayoutMode?
    /// Per-(leftMode, rightMode) split ratios; nil means defaults.
    public var splitRatios: [Double]?

    public init(left: SideSettings, right: SideSettings, showsHiddenFiles: Bool, favorites: [String]? = nil,
                splitLayout: SplitLayoutMode? = nil, splitRatios: [Double]? = nil)
    {
        self.left = left
        self.right = right
        self.showsHiddenFiles = showsHiddenFiles
        self.favorites = favorites
        self.splitLayout = splitLayout
        self.splitRatios = splitRatios
    }
}

public extension Workspace {
    /// The state to save for the next launch.
    var savedState: WorkspaceState {
        func settings(_ side: Side) -> WorkspaceState.SideSettings {
            let pane = sides[pane: side]
            let state = pane.activeTab
            let tabs = pane.tabs.count > 1 ? pane.tabs.map(\.location) : nil
            let activeIndex = pane.tabs.count > 1 ? pane.activeTabIndex : nil
            let mode = pane.mode == .files ? nil : pane.mode
            let edTabs = pane.editorTabs.isEmpty ? nil : pane.editorTabs
            let edActive = pane.editorTabs.isEmpty ? nil : pane.activeEditorTabIndex
            return WorkspaceState.SideSettings(location: state.location, sort: state.sort,
                                               columns: state.columns.map(ListColumn.names(of:)),
                                               recentFolders: state.recentFolders == RecentFolders() ? nil
                                                   : state.recentFolders,
                                               tabLocations: tabs, activeTabIndex: activeIndex, paneMode: mode,
                                               editorTabs: edTabs, activeEditorTabIndex: edActive)
        }
        // Left out while they are the defaults, so a later version's defaults reach whoever never
        // changed them.
        let changed = stateFavorites == TreeRoots.defaultFavorites(home: home) ? nil : stateFavorites
        let layout = splitLayout == .dual ? nil : splitLayout
        let ratios = splitRatios == Self.defaultSplitRatios ? nil : splitRatios
        return WorkspaceState(left: settings(.left), right: settings(.right), showsHiddenFiles: showsHiddenFiles,
                              favorites: changed, splitLayout: layout, splitRatios: ratios)
    }
}

extension SideState {
    init(restoring settings: WorkspaceState.SideSettings) {
        self.init(location: settings.location)
        columns = settings.columns.map(ListColumn.set(named:))
        // A sort by a column that turns out hidden (Kind, by default since #13) becomes the
        // default sort once the settings are known: `Workspace.keepSortVisible` (#25).
        sort = settings.sort
        recentFolders = settings.recentFolders ?? RecentFolders()
        fallsBackToHome = true
    }
}

extension PaneState {
    init(restoring settings: WorkspaceState.SideSettings) {
        let mode = settings.paneMode ?? .files
        let restoredEditorTabs = settings.editorTabs ?? []
        let restoredEditorActive = settings.activeEditorTabIndex ?? 0
        if let paths = settings.tabLocations, !paths.isEmpty {
            let restoredTabs = paths.map { path -> SideState in
                var tab = SideState(restoring: settings)
                tab.location = path
                tab.entriesLocation = path
                return tab
            }
            self.init(tabs: restoredTabs, activeTabIndex: settings.activeTabIndex ?? 0, mode: mode,
                      editorTabs: restoredEditorTabs, activeEditorTabIndex: restoredEditorActive)
        } else {
            self.init(initialTab: SideState(restoring: settings), mode: mode,
                      editorTabs: restoredEditorTabs, activeEditorTabIndex: restoredEditorActive)
        }
    }
}
