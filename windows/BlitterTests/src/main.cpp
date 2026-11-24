#include "blitter/core/DirectoryListing.hpp"
#include "blitter/core/Paths.hpp"
#include "blitter/core/Volumes.hpp"
#include "blitter/git/GitStatus.hpp"
#include "blitter/model/Actions.hpp"
#include "blitter/model/QuickFilter.hpp"
#include "blitter/model/Settings.hpp"
#include "blitter/model/Sorting.hpp"
#include "blitter/model/Theme.hpp"
#include "blitter/model/Workspace.hpp"

#include <Windows.h>

#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>

namespace {

int gFailures = 0;

void check(bool condition, const char* expr, const char* file, int line) {
    if (!condition) {
        ++gFailures;
        std::cerr << "FAIL: " << file << ":" << line << " -> " << expr << "\n";
    }
}

#define CHECK(expr) check((expr), #expr, __FILE__, __LINE__)

std::wstring utf8ToWide(std::string_view utf8) {
    if (utf8.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
    std::wstring out(static_cast<std::size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), out.data(), n);
    return out;
}

void testPaths() {
    using blitter::core::Paths;
    CHECK(Paths::normalize(L"C:/Projects/blitter/") == L"C:\\Projects\\blitter");
    CHECK(Paths::normalize(L"C:") == L"C:\\");
    CHECK(Paths::isRoot(L"C:\\"));
    CHECK(!Paths::isRoot(L"C:\\Projects"));
    CHECK(Paths::parent(L"C:\\Projects\\blitter") == L"C:\\Projects");
    CHECK(Paths::parent(L"C:\\Projects") == L"C:\\");
    CHECK(Paths::parent(L"C:\\") == L"C:\\");
    CHECK(Paths::fileName(L"C:\\Projects\\blitter") == L"blitter");
    CHECK(Paths::extensionLower(L"README.MD") == L"md");
    CHECK(Paths::extensionLower(L".gitignore").empty());
}

void testSortingFoldersFirstAndNatural() {
    using namespace blitter::core;
    using namespace blitter::model;

    std::vector<DirectoryEntry> entries = {
        DirectoryEntry{L"file10.txt", EntryKind::File, 100, 1000, false, false, false, false, 0, 0},
        DirectoryEntry{L"file2.txt", EntryKind::File, 200, 2000, false, false, false, false, 0, 0},
        DirectoryEntry{L"z_folder", EntryKind::Directory, 0, 500, false, false, false, false, 0, 0},
        DirectoryEntry{L"a_folder", EntryKind::Directory, 0, 1500, false, false, false, false, 0, 0},
        DirectoryEntry{L".hidden", EntryKind::File, 10, 100, true, false, false, false, 0, 0},
    };

    const auto asc = Listing::visibleEntries(entries, false, ListSort{SortColumn::Name, true});
    CHECK(asc.size() == 4);
    CHECK(asc[0].entry.name == L"a_folder");
    CHECK(asc[1].entry.name == L"z_folder");
    CHECK(asc[2].entry.name == L"file2.txt");
    CHECK(asc[3].entry.name == L"file10.txt");

    // Folders remain first even when descending.
    const auto desc = Listing::visibleEntries(entries, false, ListSort{SortColumn::Name, false});
    CHECK(desc.size() == 4);
    CHECK(desc[0].entry.name == L"z_folder");
    CHECK(desc[1].entry.name == L"a_folder");
    CHECK(desc[2].entry.name == L"file10.txt");
    CHECK(desc[3].entry.name == L"file2.txt");

    // Show hidden includes ".hidden".
    const auto withHidden = Listing::visibleEntries(entries, true, ListSort{SortColumn::Name, true});
    CHECK(withHidden.size() == 5);
}

void testQuickFilterConformanceFixture() {
    const std::filesystem::path fixture = std::filesystem::path(BLITTER_SPEC_DIR) / L"fixtures" / L"quick-filter-cases.tsv";
    std::ifstream in(fixture);
    CHECK(in.is_open());

    int casesRun = 0;
    std::string line;
    while (std::getline(in, line)) {
        if (line.empty() || line[0] == '#') {
            continue;
        }
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        const auto t1 = line.find('\t');
        const auto t2 = line.find('\t', t1 + 1);
        if (t1 == std::string::npos || t2 == std::string::npos) {
            continue;
        }
        const std::wstring pattern = utf8ToWide(line.substr(0, t1));
        const std::wstring name = utf8ToWide(line.substr(t1 + 1, t2 - t1 - 1));
        const bool expected = (line.substr(t2 + 1) == "true");

        blitter::model::QuickFilterMatcher matcher(pattern);
        CHECK(matcher.matches(name) == expected);
        ++casesRun;
    }
    CHECK(casesRun >= 10);
}

void testSettingsConformanceFixture() {
    const std::filesystem::path fixture = std::filesystem::path(BLITTER_SPEC_DIR) / L"fixtures" / L"settings-sample.toml";
    const auto settings = blitter::model::Settings::loadFromFile(fixture.wstring());

    CHECK(settings.files.dateFormat == L"yyyy-MM-dd HH:mm");
    CHECK(settings.files.confirmDelete == false);
    CHECK(settings.files.columns.size() == 4);
    CHECK(settings.files.columns[3] == L"git");
    CHECK(settings.files.gitColors == true);
    CHECK(settings.files.dragDrop == L"copy");

    CHECK(settings.favoriteFolders.size() == 3);
    CHECK(settings.favoriteFolders[2] == L"~/Projects");

    CHECK(settings.font.face == L"Consolas");
    CHECK(settings.font.mono == L"Cascadia Mono");
    CHECK(settings.font.size == 13);
    CHECK(settings.font.folderStyle == L"bold");

    CHECK(settings.theme.light == L"solarized-light");
    CHECK(settings.theme.dark == L"nord");
    CHECK(settings.theme.rows == L"stripes");

    const auto darkTheme = blitter::model::ThemeCatalog::resolve(settings.theme, true);
    CHECK(!darkTheme.isSystem);
    CHECK(darkTheme.isDark);
    CHECK(darkTheme.stripedRows);
    CHECK(darkTheme.background == (blitter::model::RgbColor{0x2E, 0x34, 0x40}));
}

void testWorkspaceNavigationAndHistory() {
    using namespace blitter::model;
    Workspace ws(L"C:\\Projects", L"C:\\Windows");
    CHECK(ws.activeSide() == Side::Left);

    ws.toggleActiveSide();
    CHECK(ws.activeSide() == Side::Right);

    ws.navigate(Side::Left, L"C:\\Projects\\blitter");
    CHECK(ws.state(Side::Left).location == L"C:\\Projects\\blitter");
    CHECK(ws.state(Side::Left).canGoBack());
    CHECK(!ws.state(Side::Left).canGoForward());

    const auto back = ws.goBack(Side::Left);
    CHECK(back.has_value() && *back == L"C:\\Projects");
    CHECK(ws.state(Side::Left).canGoForward());

    const auto fwd = ws.goForward(Side::Left);
    CHECK(fwd.has_value() && *fwd == L"C:\\Projects\\blitter");

    const auto up = ws.goUp(Side::Left);
    CHECK(up.has_value() && *up == L"C:\\Projects");
}

void testDirectoryListingAndVolumes() {
    const auto volumes = blitter::core::listVolumes();
    CHECK(!volumes.empty());

    const auto outcome = blitter::core::listDirectory(std::filesystem::path(BLITTER_SPEC_DIR).wstring());
    CHECK(outcome.win32Error == 0);
    CHECK(!outcome.cancelled);
    CHECK(!outcome.entries.empty());

    blitter::core::CancellationFlag cancel;
    cancel.cancel();
    const auto cancelled = blitter::core::listDirectory(std::filesystem::path(BLITTER_SPEC_DIR).wstring(), &cancel);
    CHECK(cancelled.cancelled);
    CHECK(cancelled.entries.empty());
}

void testActionsAndGitSummary() {
    CHECK(blitter::model::ActionRegistry::find("copy-to-other-side") != nullptr);
    CHECK(blitter::model::ActionRegistry::find("git-commit") != nullptr);

    blitter::git::GitSummary summary{blitter::git::WorkingCopyState::AheadBehind, 2, 1};
    CHECK(summary.columnText() == L"\u21912 \u21931");
}

} // namespace

int main() {
    testPaths();
    testSortingFoldersFirstAndNatural();
    testQuickFilterConformanceFixture();
    testSettingsConformanceFixture();
    testWorkspaceNavigationAndHistory();
    testDirectoryListingAndVolumes();
    testActionsAndGitSummary();

    if (gFailures == 0) {
        std::cout << "All Blitter Windows C++ tests and spec conformance fixtures passed!\n";
        return 0;
    }
    std::cerr << gFailures << " test assertion(s) failed.\n";
    return 1;
}
