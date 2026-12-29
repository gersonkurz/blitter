#include "blitter/core/AutomationPipe.hpp"
#include "blitter/core/ContentSearch.hpp"
#include "blitter/core/DirectoryListing.hpp"
#include "blitter/core/FileOperations.hpp"
#include "blitter/core/JobQueue.hpp"
#include "blitter/core/Paths.hpp"
#include "blitter/core/StateStore.hpp"
#include "blitter/core/Volumes.hpp"
#include "blitter/git/GitRepository.hpp"
#include "blitter/git/GitStatus.hpp"
#include "blitter/model/Actions.hpp"
#include "blitter/model/BatchRename.hpp"
#include "blitter/model/CompareAndSelect.hpp"
#include "blitter/model/QuickFilter.hpp"
#include "blitter/model/Settings.hpp"
#include "blitter/model/Sorting.hpp"
#include "blitter/model/Theme.hpp"
#include "blitter/model/UndoJournal.hpp"
#include "blitter/model/Workspace.hpp"

#include <Windows.h>

#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <thread>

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

    const auto desc = Listing::visibleEntries(entries, false, ListSort{SortColumn::Name, false});
    CHECK(desc[0].entry.name == L"z_folder");
    CHECK(desc[1].entry.name == L"a_folder");
    CHECK(desc[2].entry.name == L"file10.txt");
    CHECK(desc[3].entry.name == L"file2.txt");

    CHECK(Listing::visibleEntries(entries, true, ListSort{SortColumn::Name, true}).size() == 5);
}

void testQuickFilterConformanceFixture() {
    const std::filesystem::path fixture = std::filesystem::path(BLITTER_SPEC_DIR) / L"fixtures" / L"quick-filter-cases.tsv";
    std::ifstream in(fixture);
    CHECK(in.is_open());

    int casesRun = 0;
    std::string line;
    while (std::getline(in, line)) {
        if (line.empty() || line[0] == '#') continue;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        const auto t1 = line.find('\t');
        const auto t2 = line.find('\t', t1 + 1);
        if (t1 == std::string::npos || t2 == std::string::npos) continue;

        blitter::model::QuickFilterMatcher matcher(utf8ToWide(line.substr(0, t1)));
        CHECK(matcher.matches(utf8ToWide(line.substr(t1 + 1, t2 - t1 - 1))) == (line.substr(t2 + 1) == "true"));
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
    CHECK(settings.files.dragDrop == L"copy");
    CHECK(settings.favoriteFolders.size() == 3);
    CHECK(settings.font.size == 13);
    CHECK(settings.theme.dark == L"nord");
    CHECK(settings.theme.rows == L"stripes");

    const auto darkTheme = blitter::model::ThemeCatalog::resolve(settings.theme, true);
    CHECK(!darkTheme.isSystem);
    CHECK(darkTheme.background == (blitter::model::RgbColor{0x2E, 0x34, 0x40}));
}

void testBatchRenameAndCompare() {
    using namespace blitter::model;
    BatchRenameRule rule;
    rule.findText = L"IMG_";
    rule.replaceText = L"Iceland_";
    rule.numberPadding = 3;
    rule.startNumber = 1;

    const auto rows = BatchRename::preview({L"IMG_1.jpg", L"IMG_2.jpg"}, rule);
    CHECK(rows.size() == 2);
    CHECK(rows[0].proposedName == L"Iceland_1001.jpg");
    CHECK(rows[1].proposedName == L"Iceland_2002.jpg");
    CHECK(!rows[0].hasConflict && !rows[1].hasConflict);

    // Conflict detection
    BatchRenameRule dupRule;
    dupRule.findText = L"1";
    dupRule.replaceText = L"2";
    const auto dupRows = BatchRename::preview({L"a1.txt", L"a2.txt"}, dupRule);
    CHECK(dupRows[0].hasConflict && dupRows[1].hasConflict);

    // Select Differences
    SideState left, right;
    left.visibleEntries = {
        {blitter::core::DirectoryEntry{L"only_left.txt", blitter::core::EntryKind::File, 10, 100, false, false, false, false, 0, 0}, L"TXT"},
        {blitter::core::DirectoryEntry{L"shared.txt", blitter::core::EntryKind::File, 10, 200, false, false, false, false, 0, 0}, L"TXT"},
    };
    right.visibleEntries = {
        {blitter::core::DirectoryEntry{L"shared.txt", blitter::core::EntryKind::File, 10, 100, false, false, false, false, 0, 0}, L"TXT"},
        {blitter::core::DirectoryEntry{L"only_right.txt", blitter::core::EntryKind::File, 10, 100, false, false, false, false, 0, 0}, L"TXT"},
    };
    const auto [lDiff, rDiff] = CompareAndSelect::selectDifferences(left, right);
    CHECK(lDiff.contains(L"only_left.txt"));
    CHECK(lDiff.contains(L"shared.txt"));
    CHECK(rDiff.contains(L"only_right.txt"));
    CHECK(!rDiff.contains(L"shared.txt"));
}

void testFileOpsJobsUndoAndSearch() {
    const auto tempRoot = std::filesystem::temp_directory_path() / L"blitter_win_tests";
    std::error_code ec;
    std::filesystem::remove_all(tempRoot, ec);
    const auto srcDir = tempRoot / L"src";
    const auto dstDir = tempRoot / L"dst";
    std::filesystem::create_directories(srcDir);
    std::filesystem::create_directories(dstDir);

    const auto sampleFile = srcDir / L"hello.txt";
    {
        std::ofstream out(sampleFile);
        out << "Blitter Windows C++20 WinUI 3 test payload";
    }

    // Content search
    blitter::core::SearchQuery sq;
    sq.rootFolder = tempRoot.wstring();
    sq.namePattern = L"*.txt";
    sq.contentText = L"WinUI 3";
    const auto searchRes = blitter::core::runSearch(sq);
    CHECK(searchRes.hits.size() == 1);

    // Copy + Folder size + Rename + Undo
    const auto copyRes = blitter::core::FileOperations::copyItems({sampleFile.wstring()}, dstDir.wstring());
    CHECK(copyRes.ok());
    CHECK(std::filesystem::exists(dstDir / L"hello.txt"));
    CHECK(blitter::core::FileOperations::calculateFolderSize(dstDir.wstring()) > 0);

    blitter::model::UndoJournal journal;
    const auto renameRes = blitter::core::FileOperations::renameItem((dstDir / L"hello.txt").wstring(), L"renamed.txt");
    CHECK(renameRes.ok());
    CHECK(std::filesystem::exists(dstDir / L"renamed.txt"));
    journal.record({blitter::model::UndoKind::Rename, L"Rename", renameRes.affectedPairs});
    CHECK(journal.canUndo());
    journal.undoLast();
    CHECK(std::filesystem::exists(dstDir / L"hello.txt"));

    // JobQueue turns
    blitter::core::JobQueue queue;
    std::atomic<int> doneCount{0};
    queue.enqueue(L"Test Job", [&](const blitter::core::ProgressCallback&, const blitter::core::CancellationFlag&) {
        ++doneCount;
        return blitter::core::FileOpResult{};
    });
    for (int i = 0; i < 40 && doneCount.load() == 0; ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    CHECK(doneCount.load() == 1);

    // Safety edge cases (#126):
    // 1. Copy into same path (case-insensitive on NTFS) must fail.
    const auto upperDstDir = std::filesystem::path(tempRoot / L"DST");
    const auto sameCopyRes = blitter::core::FileOperations::copyItems({(dstDir / L"hello.txt").wstring()}, upperDstDir.wstring());
    CHECK(!sameCopyRes.ok());

    // 2. Copy/move a folder into itself or a descendant must fail without recursing.
    const auto nestedDir = srcDir / L"nested";
    std::filesystem::create_directories(nestedDir);
    const auto selfCopyRes = blitter::core::FileOperations::copyItems({srcDir.wstring()}, nestedDir.wstring());
    CHECK(!selfCopyRes.ok());
    const auto selfMoveRes = blitter::core::FileOperations::moveItems({srcDir.wstring()}, nestedDir.wstring());
    CHECK(!selfMoveRes.ok());

    // 3. Move onto an existing destination must NOT silently overwrite destination or delete source.
    const auto collideSrc = srcDir / L"collide.txt";
    const auto collideDst = dstDir / L"collide.txt";
    {
        std::ofstream f1(collideSrc);
        f1 << "source-data";
        std::ofstream f2(collideDst);
        f2 << "existing-dest-data";
    }
    const auto collideMoveRes = blitter::core::FileOperations::moveItems({collideSrc.wstring()}, dstDir.wstring());
    CHECK(!collideMoveRes.ok());
    CHECK(std::filesystem::exists(collideSrc));
    CHECK(std::filesystem::exists(collideDst));
    {
        std::ifstream f2(collideDst);
        std::string content;
        std::getline(f2, content);
        CHECK(content == "existing-dest-data");
    }

    const auto delRes = blitter::core::FileOperations::deleteImmediately({tempRoot.wstring()});
    CHECK(delRes.ok());
    CHECK(!std::filesystem::exists(tempRoot));
}

void testGitRepositoryAndAutomationPipe() {
    // Git deriveFolderName
    CHECK(blitter::git::GitRepository::deriveFolderName(L"https://github.com/gersonkurz/blitter.git") == L"blitter");
    CHECK(blitter::git::GitRepository::deriveFolderName(L"git@github.com:me/project.git") == L"project");

    // Live git repo query on this very repository!
    const auto repoDir = std::filesystem::path(BLITTER_SPEC_DIR).parent_path().wstring();
    const auto status = blitter::git::GitRepository::queryFolderStatus(repoDir);
    CHECK(status.isWorkingCopy);
    CHECK(!status.branch.empty());

    const auto log = blitter::git::GitRepository::loadLog(status.repoRoot, {}, 5);
    CHECK(!log.empty());

    // Named-pipe JSON-RPC round-trip (unique PID-scoped pipe, retry instead of fixed sleep)
    const std::wstring testPipe = L"\\\\.\\pipe\\blitter-test-pipe-" + std::to_wstring(GetCurrentProcessId());
    blitter::core::AutomationServer server;
    CHECK(server.start([](const std::string& req) {
        if (req.find("\"hello\"") != std::string::npos) {
            return std::string(R"({"jsonrpc":"2.0","id":1,"result":{"app":"Blitter"}})");
        }
        return std::string(R"({"error":"unknown"})");
    }, testPipe));

    std::optional<std::string> resp;
    for (int attempt = 0; attempt < 20 && !resp.has_value(); ++attempt) {
        resp = blitter::core::AutomationClient::sendRequest(R"({"jsonrpc":"2.0","id":1,"method":"hello","params":{}})", testPipe);
        if (!resp.has_value()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
    }
    CHECK(resp.has_value() && resp->find("Blitter") != std::string::npos);
    server.stop();

    // StateStore round-trip
    const auto stateFile = (std::filesystem::temp_directory_path() / L"blitter_state_test.ini").wstring();
    blitter::core::AppWindowState savedState;
    savedState.x = 120;
    savedState.y = 80;
    savedState.width = 1600;
    savedState.height = 900;
    savedState.maximized = true;
    savedState.leftPath = L"C:\\Projects";
    savedState.rightPath = L"C:\\Windows";
    savedState.activeSide = L"right";
    savedState.showHidden = true;
    savedState.fontSize = 15.0;
    savedState.fontFamily = L"Cascadia Code";
    savedState.monoFontFamily = L"JetBrains Mono";
    savedState.rowSpacing = L"low";
    savedState.themeDark = L"nord";
    savedState.leftTreeWidth = 260.0;
    savedState.editorFollowSelection = false;
    CHECK(blitter::core::StateStore::save(savedState, stateFile));
    const auto loadedState = blitter::core::StateStore::load(stateFile);
    CHECK(loadedState.x == 120 && loadedState.y == 80);
    CHECK(loadedState.width == 1600 && loadedState.height == 900 && loadedState.maximized);
    CHECK(loadedState.leftPath == L"C:\\Projects" && loadedState.rightPath == L"C:\\Windows");
    CHECK(loadedState.activeSide == L"right" && loadedState.showHidden);
    CHECK(loadedState.fontSize == 15.0 && loadedState.fontFamily == L"Cascadia Code");
    CHECK(loadedState.monoFontFamily == L"JetBrains Mono" && loadedState.rowSpacing == L"low" && loadedState.leftTreeWidth == 260.0);
    CHECK(loadedState.hasEditorFollowSelection && !loadedState.editorFollowSelection);
    const auto parsedSpacing = blitter::model::Settings::parseToml("[files]\nrow_spacing = \"high\"\n[editor]\nfollow_selection = false\n");
    CHECK(parsedSpacing.files.rowSpacing == L"high");
    CHECK(!parsedSpacing.editor.followSelection);
    CHECK(blitter::model::Settings::defaults().editor.followSelection);
    std::error_code ec;
    std::filesystem::remove(stateFile, ec);

    // Base16 catalog parity (all 21+ built-in schemes)
    CHECK(blitter::model::ThemeCatalog::allBuiltIn().size() >= 21);
    CHECK(blitter::model::ThemeCatalog::findBuiltIn(L"catppuccin-mocha").has_value());
    CHECK(blitter::model::ThemeCatalog::findBuiltIn(L"gruvbox-dark-hard").has_value());

    // Child-folder Git working copy detection (e.g. parent of this repo)
    const auto parentOfRepo = std::filesystem::path(BLITTER_SPEC_DIR).parent_path().parent_path().wstring();
    const auto parentListing = blitter::core::listDirectory(parentOfRepo);
    const auto parentGit = blitter::git::GitRepository::queryFolderStatus(parentOfRepo, parentListing.entries);
    CHECK(!parentGit.entryStates.empty());

    // [tools.<id>] TOML parsing
    const std::string toolsToml = R"(
[tools.notepad]
title = "Open in Notepad"
app = "notepad.exe"
on = "files"
extensions = ["txt", "md"]

[tools.custom_script]
title = "Run Custom Script"
command = ["pwsh.exe", "-NoProfile", "-Command", "echo {folder}"]
on = "folder"
)";
    const auto parsedTools = blitter::model::Settings::parseToml(toolsToml);
    CHECK(parsedTools.tools.size() == 2);
    CHECK(parsedTools.tools[0].id == L"notepad");
    CHECK(parsedTools.tools[0].title == L"Open in Notepad");
    CHECK(parsedTools.tools[0].app == L"notepad.exe");
    CHECK(parsedTools.tools[0].on == L"files");
    CHECK(parsedTools.tools[0].extensions.size() == 2);
    CHECK(parsedTools.tools[1].id == L"custom_script");
    CHECK(parsedTools.tools[1].command.size() == 4);

    // ejectVolume safely refuses non-removable fixed drive C:
    std::wstring ejectErr;
    CHECK(!blitter::core::ejectVolume(L"C:\\", ejectErr));
    CHECK(!ejectErr.empty());

    // QuickFilter filter-mode parity: '*' enters empty filter mode, then "Mu" filters to "Music"
    blitter::model::Workspace qfWs(L"C:\\", L"C:\\");
    blitter::core::ListingOutcome sampleOut;
    sampleOut.entries = {
        blitter::core::DirectoryEntry{L"Documents", blitter::core::EntryKind::Directory, 0, 100, false, false, false, false, 0, 0},
        blitter::core::DirectoryEntry{L"Music", blitter::core::EntryKind::Directory, 0, 100, false, false, false, false, 0, 0},
        blitter::core::DirectoryEntry{L"Pictures", blitter::core::EntryKind::Directory, 0, 100, false, false, false, false, 0, 0},
    };
    qfWs.applyListing(blitter::model::Side::Right, L"C:\\", sampleOut, std::nullopt);
    qfWs.setQuickFilter(blitter::model::Side::Right, L"", true);
    CHECK(qfWs.state(blitter::model::Side::Right).quickFilter.has_value());
    CHECK(qfWs.state(blitter::model::Side::Right).quickFilter->filterMode);
    CHECK(qfWs.state(blitter::model::Side::Right).visibleEntries.size() == 3);
    qfWs.setQuickFilter(blitter::model::Side::Right, L"Mu", true);
    CHECK(qfWs.state(blitter::model::Side::Right).visibleEntries.size() == 1);
    CHECK(qfWs.state(blitter::model::Side::Right).visibleEntries[0].entry.name == L"Music");

    // Smart Git Log filter syntax: date>dd.mm.yyyy, date<=yyyy-mm-dd, author:, -negation, "quoted"
    blitter::git::GitCommitEntry c1;
    c1.hash = L"abcdef1234567890";
    c1.shortHash = L"abcdef1";
    c1.author = L"Gerson Kurz";
    c1.date = L"04.12.2026 13:45";
    c1.timestamp = 0; // test calendar-date fallback parsing from dd.mm.yyyy
    c1.subject = L"Add MSI installer setup";
    c1.body = L"Uses MSIS and WiX 7";

    CHECK(blitter::git::GitRepository::matchesLogFilter(c1, L"date>01.12.2026"));
    CHECK(!blitter::git::GitRepository::matchesLogFilter(c1, L"date>04.12.2026"));
    CHECK(blitter::git::GitRepository::matchesLogFilter(c1, L"date>=04.12.2026"));
    CHECK(blitter::git::GitRepository::matchesLogFilter(c1, L"date<2026-12-10"));
    CHECK(blitter::git::GitRepository::matchesLogFilter(c1, L"date=04.12.2026"));
    CHECK(blitter::git::GitRepository::matchesLogFilter(c1, L"author:gerson \"MSI installer\" -broken"));
    CHECK(!blitter::git::GitRepository::matchesLogFilter(c1, L"author:gerson -MSI"));
    CHECK(blitter::git::GitRepository::matchesLogFilter(c1, L"hash:abcdef"));

    // exportRevisionToTemp must produce DISTINCT temp files for <full-hash> vs <full-hash>~1!
    if (!log.empty()) {
        const auto files = blitter::git::GitRepository::loadCommitFiles(status.repoRoot, log[0].hash);
        if (!files.empty()) {
            const auto before = blitter::git::GitRepository::exportRevisionToTemp(status.repoRoot, log[0].hash + L"~1", files[0].relativePath, true);
            const auto after = blitter::git::GitRepository::exportRevisionToTemp(status.repoRoot, log[0].hash, files[0].relativePath, true);
            CHECK(before.has_value() && after.has_value());
            CHECK(*before != *after);
        }
    }

    // Git Sync details & local branch enumeration
    const auto syncDetails = blitter::git::GitRepository::loadSyncDetails(status.repoRoot);
    CHECK(!syncDetails.branch.empty());
    CHECK(!syncDetails.localBranches.empty());
}

void testTabsPaneModesAndSplitLayout() {
    using namespace blitter::model;

    Workspace ws(L"C:\\Users", L"C:\\Windows");
    CHECK(ws.tabCount(Side::Left) == 1);
    CHECK(ws.tabCount(Side::Right) == 1);
    CHECK(ws.activeTabIndex(Side::Left) == 0);
    CHECK(ws.tabTitle(Side::Left, 0) == L"Users");

    // Cannot close the last remaining tab on a side
    CHECK(!ws.closeActiveTab(Side::Left));
    CHECK(ws.tabCount(Side::Left) == 1);

    // Open new tabs on Left, verify independent navigation & titles
    const auto idx1 = ws.newTab(Side::Left, L"C:\\Projects");
    CHECK(idx1 == 1);
    CHECK(ws.tabCount(Side::Left) == 2);
    CHECK(ws.activeTabIndex(Side::Left) == 1);
    CHECK(ws.state(Side::Left).location == L"C:\\Projects");
    CHECK(ws.tabTitle(Side::Left, 1) == L"Projects");

    // Duplicate active tab when path is omitted
    const auto idx2 = ws.newTab(Side::Left);
    CHECK(idx2 == 2);
    CHECK(ws.state(Side::Left).location == L"C:\\Projects");
    ws.navigate(Side::Left, L"C:\\");
    CHECK(ws.tabTitle(Side::Left, 2) == L"C:\\");

    // Tab cycling & selection
    ws.nextTab(Side::Left);
    CHECK(ws.activeTabIndex(Side::Left) == 0);
    CHECK(ws.state(Side::Left).location == L"C:\\Users");
    ws.prevTab(Side::Left);
    CHECK(ws.activeTabIndex(Side::Left) == 2);
    CHECK(ws.state(Side::Left).location == L"C:\\");

    // Close middle tab and verify active index shifts properly
    CHECK(ws.closeTab(Side::Left, 1));
    CHECK(ws.tabCount(Side::Left) == 2);
    CHECK(ws.activeTabIndex(Side::Left) == 1);
    CHECK(ws.state(Side::Left).location == L"C:\\");

    // Close other tabs
    ws.closeOtherTabs(Side::Left, 0);
    CHECK(ws.tabCount(Side::Left) == 1);
    CHECK(ws.activeTabIndex(Side::Left) == 0);
    CHECK(ws.state(Side::Left).location == L"C:\\Users");

    // Pane modes and per-mode split ratios
    CHECK(ws.paneMode(Side::Left) == PaneMode::Files);
    CHECK(ws.paneMode(Side::Right) == PaneMode::Files);
    CHECK(ws.splitRatio() > 0.49 && ws.splitRatio() < 0.51);

    ws.setSplitRatio(0.62);
    CHECK(ws.splitRatio() > 0.61 && ws.splitRatio() < 0.63);

    // Switch right pane to Editor -> uses independent Files|Editor ratio (default 0.28)
    ws.setPaneMode(Side::Right, PaneMode::Editor);
    CHECK(ws.paneMode(Side::Right) == PaneMode::Editor);
    CHECK(ws.splitRatio() > 0.27 && ws.splitRatio() < 0.29);
    ws.setSplitRatio(0.35);
    CHECK(ws.splitRatio() > 0.34 && ws.splitRatio() < 0.36);

    // Clamping bounds [0.15, 0.85]
    ws.setSplitRatio(0.01);
    CHECK(ws.splitRatio() >= 0.149 && ws.splitRatio() <= 0.151);
    ws.setSplitRatio(0.99);
    CHECK(ws.splitRatio() >= 0.849 && ws.splitRatio() <= 0.851);
    ws.resetSplitRatio();
    CHECK(ws.splitRatio() > 0.27 && ws.splitRatio() < 0.29);

    // Switch back to Files|Files -> remembers 0.62!
    ws.setPaneMode(Side::Right, PaneMode::Files);
    CHECK(ws.splitRatio() > 0.61 && ws.splitRatio() < 0.63);

    // Single-pane toggle & active side clamping
    ws.activate(Side::Right);
    ws.toggleSinglePane();
    CHECK(ws.splitLayout() == SplitLayoutMode::SingleRight);
    CHECK(ws.activeSide() == Side::Right);
    ws.toggleActiveSide(); // no-op in single-pane mode
    CHECK(ws.activeSide() == Side::Right);
    ws.toggleSinglePane();
    CHECK(ws.splitLayout() == SplitLayoutMode::Dual);

    // Built-in actions registered
    CHECK(ActionRegistry::find("new-tab") != nullptr);
    CHECK(ActionRegistry::find("close-tab") != nullptr);
    CHECK(ActionRegistry::find("toggle-single-pane") != nullptr);
    CHECK(ActionRegistry::find("toggle-pane-mode") != nullptr);

    // StateStore round-trip persistence for tabs, pane modes, and per-mode split ratios
    const auto tmpState = std::filesystem::temp_directory_path() / L"blitter_phase1_state_test.ini";
    blitter::core::AppWindowState outSt;
    outSt.leftTabs = {L"C:\\Users", L"C:\\Projects"};
    outSt.rightTabs = {L"C:\\Windows"};
    outSt.leftActiveTab = 1;
    outSt.rightActiveTab = 0;
    outSt.leftPaneMode = L"files";
    outSt.rightPaneMode = L"editor";
    outSt.splitLayout = L"dual";
    outSt.splitRatioFilesFiles = 0.60;
    outSt.splitRatioFilesEditor = 0.30;
    outSt.splitRatioEditorFiles = 0.70;
    outSt.splitRatioEditorEditor = 0.45;
    CHECK(blitter::core::StateStore::save(outSt, tmpState.wstring()));

    const auto inSt = blitter::core::StateStore::load(tmpState.wstring());
    CHECK(inSt.leftTabs.size() == 2);
    CHECK(inSt.leftTabs[1] == L"C:\\Projects");
    CHECK(inSt.leftActiveTab == 1);
    CHECK(inSt.rightPaneMode == L"editor");
    CHECK(inSt.splitLayout == L"dual");
    CHECK(inSt.splitRatioFilesFiles > 0.59 && inSt.splitRatioFilesFiles < 0.61);
    CHECK(inSt.splitRatioFilesEditor > 0.29 && inSt.splitRatioFilesEditor < 0.31);
    CHECK(inSt.splitRatioEditorFiles > 0.69 && inSt.splitRatioEditorFiles < 0.71);
    CHECK(inSt.splitRatioEditorEditor > 0.44 && inSt.splitRatioEditorEditor < 0.46);
    std::error_code ec;
    std::filesystem::remove(tmpState, ec);
}

} // namespace

int main() {
    testPaths();
    testSortingFoldersFirstAndNatural();
    testQuickFilterConformanceFixture();
    testSettingsConformanceFixture();
    testBatchRenameAndCompare();
    testFileOpsJobsUndoAndSearch();
    testGitRepositoryAndAutomationPipe();
    testTabsPaneModesAndSplitLayout();

    if (gFailures == 0) {
        std::cout << "All Blitter Windows C++ unit tests & spec conformance fixtures passed!\n";
        return 0;
    }
    std::cerr << gFailures << " test assertion(s) failed.\n";
    return 1;
}
