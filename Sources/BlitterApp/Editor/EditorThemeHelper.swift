import AppKit
import BlitterModel

/// Maps Blitter's active `ThemeSettings` + `FontSettings` into 16 Base16 RGB values and a
/// monospace font specification for `BlitterScintillaHost`.
@MainActor
enum EditorThemeHelper {
    private static let defaultLightRGB: [UInt32] = [
        0xFFFFFF, 0xF5F5F5, 0xDCE6F2, 0x8C959F,
        0x6E7781, 0x24292F, 0x1F2328, 0x0D1117,
        0xCF222E, 0x953800, 0x9A6700, 0x116329,
        0x1B7C83, 0x0969DA, 0x8250DF, 0xA475F9,
    ]

    private static let defaultDarkRGB: [UInt32] = [
        0x1E1E1E, 0x252526, 0x37373D, 0x6A9955,
        0x858585, 0xD4D4D4, 0xE5E5E5, 0xFFFFFF,
        0xF44747, 0xCE9178, 0xDCDCAA, 0x6A9955,
        0x4EC9B0, 0x569CD6, 0xC586C0, 0xD16969,
    ]

    static func base16RGB(from themeSettings: ThemeSettings, appearance: NSAppearance) -> [NSNumber] {
        let isDark = appearance.bestMatch(from: [.aqua, .darkAqua]) == .darkAqua
        if let theme = themeSettings.theme(dark: isDark) {
            return (0 ..< 16).map { index -> NSNumber in
                let rgb = theme.scheme.colors[index]
                let packed = (UInt32(rgb.red) << 16) | (UInt32(rgb.green) << 8) | UInt32(rgb.blue)
                return NSNumber(value: packed)
            }
        }
        let fallback = isDark ? defaultDarkRGB : defaultLightRGB
        return fallback.map { NSNumber(value: $0) }
    }

    private static let preferredMonospaceFamilies = ["SF Mono", "Menlo", "Monaco", "Courier New"]

    static func editorFontName(from fontSettings: FontSettings, monospaced: Bool) -> String {
        monospaced ? monospaceFontName(from: fontSettings) : proportionalFontName(from: fontSettings)
    }

    /// Resolves a real CoreText-loadable fixed-width font family name for Scintilla.
    /// Avoids `NSFont.monospacedSystemFont(...).familyName` (`.AppleSystemUIFontMonospaced`),
    /// which CoreText rejects via `CTFontDescriptorCreateWithAttributes` and falls back to proportional.
    static func monospaceFontName(from fontSettings: FontSettings) -> String {
        if let mono = fontSettings.mono, !mono.isEmpty, !mono.hasPrefix(".") {
            return mono
        }
        let installed = Set(CTFontManagerCopyAvailableFontFamilyNames() as? [String] ?? [])
        for candidate in preferredMonospaceFamilies where installed.contains(candidate) {
            return candidate
        }
        return "Menlo"
    }

    static func proportionalFontName(from fontSettings: FontSettings) -> String {
        if let face = fontSettings.face, !face.isEmpty, !face.hasPrefix(".") {
            return face
        }
        return "Helvetica Neue"
    }

    static func fontSize(from fontSettings: FontSettings) -> Int {
        max(8, Int(fontSettings.size.rounded()))
    }
}
