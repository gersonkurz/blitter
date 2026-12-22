import BlitterModel
import SwiftUI

/// The Colors tab (#73): a scheme for light mode and one for dark mode, picked from the schemes
/// that come with Blitter, each shown with its colors; the chosen one shows in the whole window
/// at once (#93).
/// Any other scheme (a tinted-theming name, a file, an address) can be typed; the roles each
/// color takes stay in the settings file. Above them: lines or stripes (#91).
struct ColorSettings: View {
    @Binding var theme: ThemeSettings
    @State private var filter = ""

    var body: some View {
        VStack(alignment: .leading, spacing: 12) {
            HStack {
                Picker("Rows:", selection: $theme.rows) {
                    Text("Lines").tag(RowStyle.lines)
                    Text("Stripes").tag(RowStyle.stripes)
                }
                .pickerStyle(.segmented)
                .fixedSize()
                .help("Lines: a thin line under each row of the lists; the folder tree has none. "
                    + "Stripes: every other row colored.")
                Spacer()
                TextField("Filter themes…", text: $filter)
                    .textFieldStyle(.roundedBorder)
                    .frame(maxWidth: 220)
            }
            HStack(alignment: .top, spacing: 16) {
                SchemeChooser(title: "Light mode", name: $theme.light, isDark: false, theme: theme, filter: filter)
                SchemeChooser(title: "Dark mode", name: $theme.dark, isDark: true, theme: theme, filter: filter)
            }
            HStack(spacing: 16) {
                ThemePreviewCard(modeTitle: "Light Preview", schemeName: theme.light, isDark: false, theme: theme)
                ThemePreviewCard(modeTitle: "Dark Preview", schemeName: theme.dark, isDark: true, theme: theme)
            }
        }
        .padding()
    }
}

/// One mode's scheme: System, then the built-in schemes of that mode (#78), then those of the
/// other mode (#94), searchable by name, id, or author (#150).
struct SchemeChooser: View {
    let title: String
    @Binding var name: String
    let isDark: Bool
    /// For the roles, and the settings' own schemes, which win over built-in ones of the same name.
    let theme: ThemeSettings
    let filter: String
    @State private var other = ""

    static func filtered(_ schemes: [BuiltInScheme], query: String) -> [BuiltInScheme] {
        let trimmed = query.trimmingCharacters(in: .whitespaces).lowercased()
        guard !trimmed.isEmpty else {
            return schemes
        }
        return schemes.filter { scheme in
            scheme.title.lowercased().contains(trimmed)
                || scheme.id.lowercased().contains(trimmed)
                || scheme.author.lowercased().contains(trimmed)
        }
    }

    var body: some View {
        let query = filter.trimmingCharacters(in: .whitespaces).lowercased()
        let choices = BuiltInScheme.choices(dark: isDark)
        let own = Self.filtered(choices.own, query: query)
        let otherMode = Self.filtered(choices.other, query: query)
        VStack(alignment: .leading, spacing: 8) {
            Text(title).font(.headline)
            ScrollViewReader { scroller in
                List(selection: Binding<String?>(get: { name }, set: { $0.map { name = $0 } })) {
                    if query.isEmpty || "system".contains(query) {
                        Text("System (macOS's colors)").tag("system").id("system")
                    }
                    if !own.isEmpty {
                        Section(isDark ? "Dark" : "Light") {
                            ForEach(own, content: row)
                        }
                    }
                    if !otherMode.isEmpty {
                        Section(isDark ? "Light" : "Dark") {
                            ForEach(otherMode, content: row)
                        }
                    }
                }
                .frame(minHeight: 160)
                .onAppear { scroller.scrollTo(name, anchor: .center) } // the chosen one in sight
            }
            TextField("Other", text: $other, prompt: Text("a tinted-theming name, a file or an https address"))
                .onSubmit {
                    let typed = other.trimmingCharacters(in: .whitespaces)
                    if !typed.isEmpty {
                        name = typed
                    }
                }
            Link(
                "The tinted-theming gallery",
                destination: URL(string: "https://tinted-theming.github.io/tinted-gallery/")!
            )
            .font(.caption)
        }
        .onAppear { other = isBuiltIn ? "" : name }
        .onChange(of: name) { other = isBuiltIn ? "" : name }
    }

    private func row(_ scheme: BuiltInScheme) -> some View {
        HStack {
            Swatches(scheme: theme.scheme(named: scheme.id) ?? scheme.scheme)
            Text(scheme.title)
        }
        .help(scheme.author)
        .tag(scheme.id)
        .id(scheme.id)
    }

    private var isBuiltIn: Bool {
        name == "system" || BuiltInScheme.all.contains { $0.id == name }
    }
}

/// Compact live preview card showing sample folder, file, and git-colored items for a scheme (#150).
struct ThemePreviewCard: View {
    let modeTitle: String
    let schemeName: String
    let isDark: Bool
    let theme: ThemeSettings

    private var resolved: Theme? {
        theme.theme(dark: isDark)
    }

    private func roleColor(_ role: ThemeRole, fallback: Color) -> Color {
        guard let resolved else {
            return fallback
        }
        return Color(resolved.color(role))
    }

    var body: some View {
        let bgColor = roleColor(.background, fallback: Color(nsColor: .textBackgroundColor))
        let fallbackStripe = Color(nsColor: .alternatingContentBackgroundColors.last ?? .gray)
        let stripeColor = roleColor(.stripe, fallback: fallbackStripe)
        let borderColor = roleColor(.selection, fallback: Color.secondary.opacity(0.35))
        VStack(alignment: .leading, spacing: 3) {
            HStack {
                Text("\(modeTitle): \(schemeName == "system" ? "System" : schemeName)")
                    .font(.caption.weight(.semibold))
                    .foregroundStyle(roleColor(.text, fallback: .primary))
                    .lineLimit(1)
                Spacer()
                if let resolved {
                    Swatches(scheme: resolved.scheme)
                }
            }
            HStack(spacing: 10) {
                Text("Documents/")
                    .foregroundStyle(roleColor(.folder, fallback: .accentColor))
                Text("README.md")
                    .foregroundStyle(roleColor(.text, fallback: .primary))
                Text("clean.swift")
                    .foregroundStyle(roleColor(.gitClean, fallback: .green))
                Text("dirty.swift")
                    .foregroundStyle(roleColor(.gitModified, fallback: .red))
                Text("sync/")
                    .foregroundStyle(roleColor(.gitAheadOrBehind, fallback: .orange))
            }
            .font(.caption.monospaced())
            .lineLimit(1)
            .padding(.vertical, 2)
            .padding(.horizontal, 4)
            .frame(maxWidth: .infinity, alignment: .leading)
            .background(theme.rows == .stripes ? stripeColor : bgColor)
            .clipShape(RoundedRectangle(cornerRadius: 3))
        }
        .padding(8)
        .frame(maxWidth: .infinity, alignment: .leading)
        .background(bgColor)
        .clipShape(RoundedRectangle(cornerRadius: 6))
        .overlay(RoundedRectangle(cornerRadius: 6).stroke(borderColor, lineWidth: 1))
    }
}

/// A scheme's background colors, then its accents, as small squares.
struct Swatches: View {
    let scheme: Base24Scheme

    var body: some View {
        HStack(spacing: 0) {
            ForEach([0, 1, 3, 5, 8, 9, 10, 11, 12, 13, 14, 15], id: \.self) { slot in
                Rectangle().fill(Color(scheme.colors[slot])).frame(width: 9, height: 14)
            }
        }
        .border(Color.secondary.opacity(0.4))
    }
}

extension Color {
    init(_ rgb: RGB) {
        self.init(red: Double(rgb.red) / 255, green: Double(rgb.green) / 255, blue: Double(rgb.blue) / 255)
    }
}
