import AppKit
import BlitterModel
import SwiftUI

/// Live-preview Base16 Theme Selection window, opened from View → Select Theme….
/// Shows a searchable list of built-in Base16 schemes with swatches, live-previewing immediately
/// in all Blitter windows via `tryTheme` and saving to `settings.toml` only when applied.
@MainActor
final class ThemePickerWindowController: NSWindowController, NSWindowDelegate {
    let model: SettingsWindowModel
    private(set) static var current: ThemePickerWindowController?

    static func show(_ workspace: Workspace) {
        let controller = current ?? ThemePickerWindowController(workspace: workspace)
        current = controller
        controller.showWindow(nil)
        controller.window?.makeKeyAndOrderFront(nil)
    }

    init(workspace: Workspace) {
        model = SettingsWindowModel(workspace: workspace)
        let isDarkNow = NSApp.effectiveAppearance.bestMatch(from: [.darkAqua, .aqua]) == .darkAqua
        let window = NSWindow(
            contentRect: NSRect(x: 0, y: 0, width: 520, height: 540),
            styleMask: [.titled, .closable, .resizable],
            backing: .buffered,
            defer: false
        )
        window.title = "Select Theme"
        window.isReleasedWhenClosed = false
        super.init(window: window)
        let rootView = ThemePickerView(
            model: model,
            editingDark: isDarkNow,
            onCancel: { [weak self] in self?.close() }
        )
        window.contentViewController = NSHostingController(rootView: rootView)
        window.setContentSize(NSSize(width: 520, height: 540))
        window.center()
        window.delegate = self
        model.onSaved = { [weak self] in self?.close() }
    }

    @available(*, unavailable)
    required init?(coder _: NSCoder) {
        fatalError("init(coder:) is not supported")
    }

    func windowWillClose(_: Notification) {
        model.endTrial()
        if Self.current === self {
            Self.current = nil
        }
    }
}

private struct ThemePickerView: View {
    @Bindable var model: SettingsWindowModel
    @State var editingDark: Bool
    @State private var searchText = ""
    let onCancel: () -> Void

    private var selectedName: Binding<String> {
        Binding(
            get: { editingDark ? model.draft.theme.dark : model.draft.theme.light },
            set: { value in
                if editingDark {
                    model.draft.theme.dark = value
                } else {
                    model.draft.theme.light = value
                }
            }
        )
    }

    private var filteredChoices: (own: [BuiltInScheme], other: [BuiltInScheme]) {
        let choices = BuiltInScheme.choices(dark: editingDark)
        let query = searchText.trimmingCharacters(in: .whitespaces).lowercased()
        guard !query.isEmpty else {
            return choices
        }
        let matches: (BuiltInScheme) -> Bool = { scheme in
            scheme.title.lowercased().contains(query)
                || scheme.id.lowercased().contains(query)
                || scheme.author.lowercased().contains(query)
        }
        return (choices.own.filter(matches), choices.other.filter(matches))
    }

    var body: some View {
        VStack(alignment: .leading, spacing: 12) {
            HStack {
                Picker("Mode", selection: $editingDark) {
                    Text("Light Mode").tag(false)
                    Text("Dark Mode").tag(true)
                }
                .pickerStyle(.segmented)
                .labelsHidden()
                .fixedSize()
                Spacer()
                Picker("Rows", selection: $model.draft.theme.rows) {
                    Text("Lines").tag(RowStyle.lines)
                    Text("Stripes").tag(RowStyle.stripes)
                }
                .pickerStyle(.segmented)
                .labelsHidden()
                .fixedSize()
            }
            TextField("Filter themes…", text: $searchText)
                .textFieldStyle(.roundedBorder)
            ScrollViewReader { scroller in
                List(selection: Binding<String?>(
                    get: { selectedName.wrappedValue },
                    set: { if let value = $0 { selectedName.wrappedValue = value } }
                )) {
                    if searchText.trimmingCharacters(in: .whitespaces).isEmpty
                        || "system".contains(searchText.lowercased())
                    {
                        Text("System (macOS's colors)").tag("system").id("system")
                    }
                    let choices = filteredChoices
                    if !choices.own.isEmpty {
                        Section(editingDark ? "Dark Themes" : "Light Themes") {
                            ForEach(choices.own, content: row)
                        }
                    }
                    if !choices.other.isEmpty {
                        Section(editingDark ? "Light Themes" : "Dark Themes") {
                            ForEach(choices.other, content: row)
                        }
                    }
                }
                .frame(minHeight: 320)
                .onAppear { scroller.scrollTo(selectedName.wrappedValue, anchor: .center) }
                .onChange(of: editingDark) { scroller.scrollTo(selectedName.wrappedValue, anchor: .center) }
            }
            HStack {
                if let problem = model.saveProblem {
                    Text(problem).foregroundStyle(.red).font(.caption).lineLimit(2)
                }
                Spacer()
                Button("Cancel", action: onCancel)
                    .keyboardShortcut(.cancelAction)
                Button("OK") {
                    if model.isDirty {
                        model.save()
                    } else {
                        onCancel()
                    }
                }
                .keyboardShortcut(.defaultAction)
                .disabled(model.isDirty && !model.canSave)
            }
        }
        .padding()
        .frame(minWidth: 460, minHeight: 460)
    }

    private func row(_ scheme: BuiltInScheme) -> some View {
        HStack {
            Swatches(scheme: model.draft.theme.scheme(named: scheme.id) ?? scheme.scheme)
            Text(scheme.title)
            Spacer()
            Text(scheme.author).font(.caption).foregroundStyle(.secondary)
        }
        .tag(scheme.id)
        .id(scheme.id)
    }
}
