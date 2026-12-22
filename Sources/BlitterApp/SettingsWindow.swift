import AppKit
import BlitterModel
import SwiftUI

/// The Settings window's state (#64): the settings file as it was read, and the draft the window
/// shows. Save writes what changed into the file as it is then (a command); Revert drops the
/// draft. While nothing is edited, the window follows the file when it changes. While it is open,
/// the whole window shows the draft's colors (#93).
@MainActor
@Observable
final class SettingsWindowModel {
    private let workspace: Workspace
    private(set) var document: SettingsDocument?
    private(set) var original = BlitterModel.Settings()
    var draft = BlitterModel.Settings() {
        didSet {
            if draft != oldValue {
                draftProblems = draft.problems
            }
            if draft.theme != oldValue.theme {
                tryColors()
            }
        }
    }

    var tab = SettingsTab.files
    /// What the Tools & Menus tab edits (#65).
    var toolsPane = ToolsSettings.Pane.tools
    /// The submenu a context menu editor shows: the positions of the submenus on the way.
    var menuPath: [Int] = []
    /// The clock of the date preview; the manual's screenshots fix it (#67).
    var now: () -> Date = Date.init
    /// What the file could not hold, as entered: Save waits until there is none.
    private(set) var draftProblems: [String] = []
    /// What a field holds that is not yet a value (a shortcut half typed, #65), by field: Save
    /// waits for these too.
    var inputProblems: [String: String] = [:]
    /// While a save runs: Save waits, and the file is not read again.
    private(set) var isSaving = false
    /// Why the last save failed; the draft keeps its changes, to save again.
    private(set) var saveProblem: String?
    /// A save worked and the window has nothing left to show (#95): it closes.
    var onSaved: (() -> Void)?
    private var readsSeen = -1
    private var loading: Task<Void, Never>?
    /// How the file is read: the workspace's document (tests make it wait).
    private let read: () async -> SettingsDocument

    init(workspace: Workspace, read: (() async -> SettingsDocument)? = nil) {
        self.workspace = workspace
        self.read = read ?? { await workspace.readSettingsDocument() }
        load()
    }

    var isDirty: Bool {
        draft != original
    }

    var canSave: Bool {
        isDirty && !isSaving && draftProblems.isEmpty && inputProblems.isEmpty && document?.canBeSaved == true
    }

    /// Reads the file and shows it. Edits made while it was being read are kept: they are applied
    /// to what was read, entry by entry, as Save applies them to the file.
    func load() {
        readsSeen = workspace.settingsReads
        loading?.cancel()
        let draftBefore = draft
        loading = Task { [weak self, read] in
            let document = await read()
            guard !Task.isCancelled, let self else {
                return
            }
            self.document = document
            original = document.settings
            draft = document.settings.applying(changesFrom: draftBefore, to: draft)
            draftProblems = isDirty ? draft.problems : []
            loading = nil
            tryColors()
        }
    }

    /// The draft's colors in the whole window, once the file is read (#93): edited, saved,
    /// reverted or as the file has them, what the window shows is what the Colors tab shows —
    /// there is no other state to keep in step with saves and reads (#93 review). Closing the
    /// window ends it.
    private func tryColors() {
        if document != nil, isOpen {
            workspace.perform(.tryTheme(draft.theme))
        }
    }

    /// The window closes: what was not saved is no longer tried, and its model tries nothing more.
    func endTrial() {
        isOpen = false
        workspace.perform(.tryTheme(nil))
    }

    private var isOpen = true

    /// The settings were read again (a save, an editor, a zoom): shown, unless the draft has changes.
    func workspaceChanged() {
        if workspace.settingsReads != readsSeen, !isDirty, !isSaving {
            load()
        }
    }

    /// The draft is clean only once it is in the file: a failed save keeps the changes, and
    /// changes made while saving stay changes.
    func save() {
        guard canSave else {
            return
        }
        let saved = draft
        isSaving = true
        saveProblem = nil
        workspace.perform(.saveSettings(original: original, edited: saved))
        Task { [weak self, workspace] in
            let problem = await workspace.finishSavingSettings()
            guard let self else {
                return
            }
            isSaving = false
            if let problem {
                saveProblem = problem
            } else {
                original = saved
                workspaceChanged() // the file as saved, unless editing went on
                await closeIfDone()
            }
        }
    }

    /// After a save: once the file as saved is applied (so closing never shows the colors from
    /// before), the window closes — unless something was edited meanwhile, which would be lost:
    /// a change, or a field half typed (a shortcut, #95 review).
    private func closeIfDone() async {
        guard !hasEdits else {
            return
        }
        await workspace.finishReadingSettings()
        if !hasEdits, !isSaving {
            onSaved?()
        }
    }

    private var hasEdits: Bool {
        isDirty || !inputProblems.isEmpty
    }

    /// The draft's favorites as written; while the file has none, the ones the tree shows (#72).
    var favoritesBinding: Binding<[String]> {
        Binding(get: { [unowned self] in draft.favorites ?? workspace.favoritesAsWritten },
                set: { [unowned self] in draft.favorites = $0 })
    }

    func abbreviatingHome(_ path: String) -> String {
        workspace.abbreviatingHome(path)
    }

    func revert() {
        draft = original
        inputProblems = [:]
    }

    /// How often a menu was reset: the menu editors are made anew each time, so no field keeps
    /// text typed for the menu that was (#76).
    private(set) var menuResets = 0

    /// Reset to Default (#76): the menu as Blitter has it now, and nothing half typed for the old one.
    func resetMenu(_ menu: EditableMenu) {
        menuPath = []
        if let key = ToolsSettings.inputKey(menu) {
            inputProblems[key] = nil
        }
        draft.resetToDefault(menu)
        menuResets += 1
    }

    func openFile() {
        workspace.perform(.openSettingsFile)
    }

    /// Installed font families, and those of them with fixed-width letters, for the pickers.
    static let families: (all: [String], fixedWidth: [String]) = {
        let manager = NSFontManager.shared
        let all = manager.availableFontFamilies.filter { !$0.hasPrefix(".") }.sorted()
        let fixed = all.filter { manager.font(withFamily: $0, traits: [], weight: 5, size: 12)?.isFixedPitch == true }
        return (all, fixed)
    }()
}

enum SettingsTab: CaseIterable {
    case files, favorites, fonts, colors, compare, tools

    var title: String {
        switch self {
        case .files: "Files"
        case .favorites: "Favorites"
        case .fonts: "Fonts"
        case .colors: "Colors"
        case .compare: "Compare"
        case .tools: "Tools & Menus"
        }
    }
}

/// One window, opened by Settings… (⌘,).
@MainActor
final class SettingsWindowController: NSWindowController, NSWindowDelegate {
    let model: SettingsWindowModel
    private(set) static var current: SettingsWindowController?

    static func show(_ workspace: Workspace, tab: SettingsTab? = nil) {
        let controller = current ?? SettingsWindowController(workspace: workspace)
        current = controller
        if let tab {
            controller.model.tab = tab
        }
        controller.showWindow(nil)
        controller.window?.makeKeyAndOrderFront(nil)
    }

    private init(workspace: Workspace) {
        model = SettingsWindowModel(workspace: workspace)
        let window = NSWindow(contentRect: NSRect(x: 0, y: 0, width: 760, height: 600),
                              styleMask: [.titled, .closable, .resizable], backing: .buffered, defer: false)
        window.title = "Settings"
        window.isReleasedWhenClosed = false
        window.contentViewController = NSHostingController(rootView: SettingsView(model: model))
        window.setContentSize(NSSize(width: 760, height: 600))
        window.center()
        super.init(window: window)
        window.delegate = self
        model.onSaved = { [weak self] in self?.close() }
    }

    @available(*, unavailable)
    required init?(coder _: NSCoder) {
        fatalError("init(coder:) is not supported")
    }

    func windowWillClose(_: Notification) {
        model.endTrial() // colors not saved go (#93)
        Self.current = nil // a new window reads the file again
    }
}

struct SettingsView: View {
    @Bindable var model: SettingsWindowModel

    var body: some View {
        VStack(spacing: 0) {
            // A segmented control, not a TabView: a window's TabView moves its tabs into the title
            // bar, where they collapse behind an overflow button.
            Picker("", selection: $model.tab) {
                ForEach(SettingsTab.allCases, id: \.self) { Text($0.title).tag($0) }
            }
            .pickerStyle(.segmented)
            .labelsHidden()
            .fixedSize()
            .padding(.top, 12)
            Group {
                switch model.tab {
                case .files: FilesSettings(draft: $model.draft, now: model.now())
                case .favorites: FavoritesSettings(favorites: model.favoritesBinding,
                                                   abbreviate: model.abbreviatingHome)
                case .fonts: FontSettingsView(font: $model.draft.font)
                case .colors: ColorSettings(theme: $model.draft.theme)
                case .compare: CompareSettings(tool: $model.draft.diffTool)
                case .tools: ToolsSettings(draft: $model.draft, inputProblems: $model.inputProblems,
                                           pane: $model.toolsPane, menuPath: $model.menuPath,
                                           resets: model.menuResets, reset: model.resetMenu)
                }
            }
            .frame(maxWidth: .infinity, maxHeight: .infinity)
            Divider().padding(.top, 8)
            footer.padding()
        }
        .frame(minWidth: 700, minHeight: 540)
    }

    private var footer: some View {
        VStack(alignment: .leading, spacing: 6) {
            if let document = model.document, !document.canBeSaved {
                Label("The settings file cannot be read as a whole; fix it in a text editor first.",
                      systemImage: "exclamationmark.triangle").foregroundStyle(.red)
            } else if let problems = model.document?.problems, !problems.isEmpty {
                Label("Problems in the settings file; saving writes these entries with their defaults: "
                    + problems.joined(separator: " "), systemImage: "exclamationmark.triangle")
                    .foregroundStyle(.orange)
            }
            if let problem = model.saveProblem {
                Label(problem, systemImage: "xmark.octagon").foregroundStyle(.red)
            }
            ForEach(model.draftProblems + model.inputProblems.values.sorted(), id: \.self) { problem in
                Label(problem, systemImage: "xmark.octagon").foregroundStyle(.red)
            }
            HStack {
                Text("Saving writes the whole settings file; comments of your own in it are not kept.")
                    .font(.caption).foregroundStyle(.secondary)
                Spacer()
                Button("Open Settings File", action: model.openFile)
                Button("Revert", action: model.revert).disabled(!model.isDirty)
                Button("Save", action: model.save).keyboardShortcut("s").disabled(!model.canSave)
            }
        }
        .font(.callout)
        .lineLimit(3)
    }
}
