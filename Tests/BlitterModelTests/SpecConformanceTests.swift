@testable import BlitterModel
import Foundation
import Testing

/// Executes the shared cross-platform conformance fixtures in `spec/fixtures/` so macOS and
/// Windows stay behaviorally identical on core parsing and matching contracts.
struct SpecConformanceTests {
    private static let fixtures = URL(fileURLWithPath: #filePath)
        .deletingLastPathComponent().deletingLastPathComponent().deletingLastPathComponent()
        .appendingPathComponent("spec/fixtures")

    @Test func quickFilterFixtureMatchesEveryCase() throws {
        let url = Self.fixtures.appendingPathComponent("quick-filter-cases.tsv")
        let content = try String(contentsOf: url, encoding: .utf8)
        var casesRun = 0
        for rawLine in content.components(separatedBy: .newlines) {
            let line = rawLine.trimmingCharacters(in: CharacterSet(charactersIn: "\r"))
            if line.isEmpty || line.hasPrefix("#") {
                continue
            }
            let columns = line.split(separator: "\t", maxSplits: 2, omittingEmptySubsequences: false)
            guard columns.count == 3 else { continue }
            let pattern = String(columns[0])
            let name = String(columns[1])
            let expected = columns[2] == "true"
            #expect(QuickFilter(pattern, mode: .filter).matches(name) == expected,
                    "pattern='\(pattern)' name='\(name)'")
            casesRun += 1
        }
        #expect(casesRun >= 10)
    }

    @Test func settingsFixtureParsesCrossPlatformContract() throws {
        let url = Self.fixtures.appendingPathComponent("settings-sample.toml")
        let content = try String(contentsOf: url, encoding: .utf8)
        let (settings, _) = Settings.parse(content)

        #expect(settings.dateFormat == "yyyy-MM-dd HH:mm")
        #expect(!settings.confirmDelete)
        #expect(settings.columns == [.name, .size, .modified, .git])
        #expect(settings.gitColors)
        #expect(settings.dragDrop == .copy)
        #expect(settings.favorites == ["~", "~/Documents", "~/Projects"])
        #expect(settings.font.size == 13)
        #expect(settings.font.folderStyle == .bold)
        #expect(settings.font.fileStyle == .regular)
        #expect(settings.theme.light == "solarized-light")
        #expect(settings.theme.dark == "nord")
        #expect(settings.theme.rows == .stripes)

        let darkTheme = try #require(settings.theme.theme(dark: true))
        #expect(darkTheme.color(.background) == RGB(red: 0x2E, green: 0x34, blue: 0x40))
    }
}
