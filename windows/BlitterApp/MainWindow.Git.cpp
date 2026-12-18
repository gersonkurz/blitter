#include "pch.h"
#include "App.xaml.h"
#include "MainWindow.xaml.h"
#include "MainWindowHelpers.h"

#include "blitter/core/ContentSearch.hpp"
#include "blitter/core/DiffTools.hpp"
#include "blitter/core/FileOperations.hpp"
#include "blitter/core/Paths.hpp"
#include "blitter/core/Volumes.hpp"
#include "blitter/model/BatchRename.hpp"
#include "blitter/model/CompareAndSelect.hpp"
#include "blitter/model/Settings.hpp"
#include "blitter/model/Sorting.hpp"

#include <algorithm>
#include <cmath>
#include <ctime>
#include <cwctype>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <sstream>

using namespace winrt;
using namespace Microsoft::UI::Xaml;
using namespace Microsoft::UI::Xaml::Controls;
using namespace Microsoft::UI::Xaml::Controls::Primitives;
using namespace Microsoft::UI::Xaml::Input;
using namespace Microsoft::UI::Xaml::Media;

namespace winrt::BlitterApp::implementation {

// ---------------------------------------------------------------------------
// TortoiseGit-Grade Git Dialogs
// ---------------------------------------------------------------------------

void MainWindow::OnGitLogClick(Windows::Foundation::IInspectable const&, RoutedEventArgs const&) { openGitLogForPath(activeGitTargetPath()); }
void MainWindow::OnGitCommitClick(Windows::Foundation::IInspectable const&, RoutedEventArgs const&) { openGitCommitForPath(activeGitTargetPath()); }
void MainWindow::OnGitSyncClick(Windows::Foundation::IInspectable const&, RoutedEventArgs const&) { openGitSyncForPath(activeGitTargetPath()); }
void MainWindow::OnGitCloneClick(Windows::Foundation::IInspectable const&, RoutedEventArgs const&) { openGitCloneInPath(workspace_.state(workspace_.activeSide()).entriesLocation); }
void MainWindow::OnGitCleanClick(Windows::Foundation::IInspectable const&, RoutedEventArgs const&) { openGitCleanForPath(activeGitTargetPath()); }

void MainWindow::openGitLogForPath(const std::wstring& folder) {
    const auto rootOpt = blitter::git::GitRepository::findRepoRoot(folder);
    if (!rootOpt.has_value()) {
        showInfoDialog(L"Git Log", folder + L"\n\nis not inside a Git working copy. Select a repository folder or use Git Clone\u2026.");
        return;
    }
    const auto repoRoot = *rootOpt;
    const std::wstring winKey = L"git-log|" + lowerStr(repoRoot);
    if (focusChildWindowIfOpen(winKey)) return;

    Microsoft::UI::Xaml::Window logWin;
    logWin.Title(hstring(L"Git Log \u2014 " + repoRoot));
    logWin.SystemBackdrop(Microsoft::UI::Xaml::Media::MicaBackdrop{});
    logWin.ExtendsContentIntoTitleBar(true);

    // Position centered within the parent MainWindow (clamped to the current monitor's work area)
    if (auto aw = logWin.AppWindow()) {
        applyAppIcon(aw);
        int32_t w = 1160;
        int32_t h = 760;
        int32_t x = 120;
        int32_t y = 80;
        if (auto parentAw = AppWindow()) {
            const auto pPos = parentAw.Position();
            const auto pSz = parentAw.Size();
            w = std::min<int32_t>(w, std::max<int32_t>(760, pSz.Width - 60));
            h = std::min<int32_t>(h, std::max<int32_t>(520, pSz.Height - 60));
            x = pPos.X + (pSz.Width - w) / 2;
            y = pPos.Y + (pSz.Height - h) / 2;
        }
        if (hwnd_) {
            if (HMONITOR mon = MonitorFromWindow(hwnd_, MONITOR_DEFAULTTONEAREST)) {
                MONITORINFO mi{};
                mi.cbSize = sizeof(mi);
                if (GetMonitorInfoW(mon, &mi)) {
                    const auto& wr = mi.rcWork;
                    x = std::clamp<int32_t>(x, wr.left + 16, std::max<int32_t>(wr.left + 16, wr.right - w - 16));
                    y = std::clamp<int32_t>(y, wr.top + 16, std::max<int32_t>(wr.top + 16, wr.bottom - h - 16));
                }
            }
        }
        aw.MoveAndResize({x, y, w, h});

        // Style modern title bar caption buttons to match the active Base16 / System theme
        const bool isDark = (RootGrid().ActualTheme() == ElementTheme::Dark);
        Windows::UI::Color textCol = isDark
            ? Windows::UI::ColorHelper::FromArgb(255, 240, 240, 240)
            : Windows::UI::ColorHelper::FromArgb(255, 28, 28, 28);
        Windows::UI::Color pageCol = isDark
            ? Windows::UI::ColorHelper::FromArgb(255, 32, 32, 32)
            : Windows::UI::ColorHelper::FromArgb(255, 243, 243, 243);
        if (!resolvedTheme_.isSystem) {
            textCol = Windows::UI::ColorHelper::FromArgb(255, resolvedTheme_.text.r, resolvedTheme_.text.g, resolvedTheme_.text.b);
            pageCol = Windows::UI::ColorHelper::FromArgb(255, resolvedTheme_.background.r, resolvedTheme_.background.g, resolvedTheme_.background.b);
        }
        auto mix = [&](int pct) {
            auto ch = [pct](uint8_t a, uint8_t b) { return static_cast<uint8_t>((a * (100 - pct) + b * pct) / 100); };
            return Windows::UI::ColorHelper::FromArgb(255, ch(pageCol.R, textCol.R), ch(pageCol.G, textCol.G), ch(pageCol.B, textCol.B));
        };
        auto tb = aw.TitleBar();
        tb.ButtonBackgroundColor(Windows::UI::Colors::Transparent());
        tb.ButtonInactiveBackgroundColor(Windows::UI::Colors::Transparent());
        tb.ButtonForegroundColor(textCol);
        tb.ButtonInactiveForegroundColor(mix(50));
        tb.ButtonHoverForegroundColor(textCol);
        tb.ButtonHoverBackgroundColor(mix(12));
        tb.ButtonPressedForegroundColor(textCol);
        tb.ButtonPressedBackgroundColor(mix(20));
    }
    HWND logHwnd = nullptr;
    if (auto native = logWin.try_as<IWindowNative>()) {
        native->get_WindowHandle(&logHwnd);
        const BOOL darkFlag = (RootGrid().ActualTheme() == ElementTheme::Dark) ? TRUE : FALSE;
        DwmSetWindowAttribute(logHwnd, DWMWA_USE_IMMERSIVE_DARK_MODE, &darkFlag, sizeof(darkFlag));
    }

    Grid outerRoot;
    outerRoot.RequestedTheme(RootGrid().ActualTheme());
    if (!resolvedTheme_.isSystem) {
        outerRoot.Background(makeBrush(resolvedTheme_.background));
    }
    RowDefinition or0; or0.Height(GridLength{1, GridUnitType::Auto});
    RowDefinition or1; or1.Height(GridLength{1, GridUnitType::Star});
    outerRoot.RowDefinitions().Append(or0);
    outerRoot.RowDefinitions().Append(or1);

    // Modern Integrated Title Bar Row
    Grid titleBarRow;
    titleBarRow.Height(40);
    titleBarRow.Padding(ThicknessHelper::FromLengths(14, 0, 140, 0));
    titleBarRow.BorderThickness(ThicknessHelper::FromLengths(0, 0, 0, 1));
    titleBarRow.BorderBrush(Application::Current().Resources().Lookup(box_value(L"DividerStrokeColorDefaultBrush")).try_as<Brush>());
    StackPanel titleStack;
    titleStack.Orientation(Orientation::Horizontal);
    titleStack.Spacing(8);
    titleStack.VerticalAlignment(VerticalAlignment::Center);
    FontIcon titleIcon;
    titleIcon.Glyph(L"\uE823");
    titleIcon.FontSize(14);
    TextBlock titleMain;
    titleMain.Text(hstring(L"Git Log \u2014 " + blitter::core::Paths::fileName(repoRoot)));
    titleMain.FontWeight(Windows::UI::Text::FontWeights::SemiBold());
    titleMain.FontSize(13);
    titleMain.VerticalAlignment(VerticalAlignment::Center);
    TextBlock titleSub;
    titleSub.Text(hstring(repoRoot));
    titleSub.FontSize(12);
    titleSub.Opacity(0.65);
    titleSub.VerticalAlignment(VerticalAlignment::Center);
    titleStack.Children().Append(titleIcon);
    titleStack.Children().Append(titleMain);
    titleStack.Children().Append(titleSub);
    titleBarRow.Children().Append(titleStack);
    Grid::SetRow(titleBarRow, 0);
    outerRoot.Children().Append(titleBarRow);
    logWin.SetTitleBar(titleBarRow);

    Grid root;
    root.Padding(ThicknessHelper::FromUniformLength(10));
    root.RowSpacing(6);
    Grid::SetRow(root, 1);
    outerRoot.Children().Append(root);

    RowDefinition r0; r0.Height(GridLength{1, GridUnitType::Auto});
    RowDefinition r1; r1.Height(GridLength{1, GridUnitType::Auto});
    RowDefinition r2; r2.Height(GridLength{2, GridUnitType::Star});
    RowDefinition r3; r3.Height(GridLength{1, GridUnitType::Star});
    root.RowDefinitions().Append(r0);
    root.RowDefinitions().Append(r1);
    root.RowDefinitions().Append(r2);
    root.RowDefinitions().Append(r3);

    auto makeIconButton = [](const wchar_t* glyph, const wchar_t* label) {
        Button btn;
        StackPanel sp;
        sp.Orientation(Orientation::Horizontal);
        sp.Spacing(6);
        FontIcon ic;
        ic.Glyph(glyph);
        ic.FontSize(13);
        TextBlock tb;
        tb.Text(label);
        sp.Children().Append(ic);
        sp.Children().Append(tb);
        btn.Content(sp);
        return btn;
    };

    // Row 0: Smart Filter bar + Refresh + Status count
    Grid topBar;
    topBar.ColumnSpacing(8);
    ColumnDefinition tc0; tc0.Width(GridLength{1, GridUnitType::Star});
    ColumnDefinition tc1; tc1.Width(GridLength{1, GridUnitType::Auto});
    ColumnDefinition tc2; tc2.Width(GridLength{1, GridUnitType::Auto});
    topBar.ColumnDefinitions().Append(tc0);
    topBar.ColumnDefinitions().Append(tc1);
    topBar.ColumnDefinitions().Append(tc2);

    TextBox filterBox;
    filterBox.PlaceholderText(L"Filter: text, \"phrase\", -exclude, author:name, hash:abc, date>01.11.2026, date<=2026-12-31");
    ToolTipService::SetToolTip(filterBox, box_value(L"Supported syntax:\n  plain text / \"quoted phrase\"\n  -word or !word (exclude)\n  author:name  |  hash:abc  |  msg:text\n  date>dd.mm.yyyy  date>=dd.mm.yyyy  date<yyyy-mm-dd  date=dd.mm.yyyy\nCtrl+Mousewheel scales font size."));
    Grid::SetColumn(filterBox, 0);

    Button refreshBtn = makeIconButton(L"\uE72C", L"Refresh");
    Grid::SetColumn(refreshBtn, 1);

    TextBlock countText;
    countText.VerticalAlignment(VerticalAlignment::Center);
    countText.Opacity(0.8);
    Grid::SetColumn(countText, 2);

    topBar.Children().Append(filterBox);
    topBar.Children().Append(refreshBtn);
    topBar.Children().Append(countText);
    Grid::SetRow(topBar, 0);
    root.Children().Append(topBar);

    // Row 1: Sortable Multi-Column Header
    Grid headerGrid;
    headerGrid.Padding(ThicknessHelper::FromLengths(12, 2, 16, 4));
    headerGrid.ColumnSpacing(8);
    headerGrid.BorderThickness(ThicknessHelper::FromLengths(0, 0, 0, 1));
    headerGrid.BorderBrush(Application::Current().Resources().Lookup(box_value(L"DividerStrokeColorDefaultBrush")).try_as<Brush>());
    ColumnDefinition hc0; hc0.Width(GridLength{84, GridUnitType::Pixel});
    ColumnDefinition hc1; hc1.Width(GridLength{1, GridUnitType::Star});
    ColumnDefinition hc2; hc2.Width(GridLength{175, GridUnitType::Pixel});
    ColumnDefinition hc3; hc3.Width(GridLength{148, GridUnitType::Pixel});
    headerGrid.ColumnDefinitions().Append(hc0);
    headerGrid.ColumnDefinitions().Append(hc1);
    headerGrid.ColumnDefinitions().Append(hc2);
    headerGrid.ColumnDefinitions().Append(hc3);

    auto makeSortHeader = [](const wchar_t* label) {
        Button b;
        b.Content(box_value(label));
        b.HorizontalAlignment(HorizontalAlignment::Stretch);
        b.HorizontalContentAlignment(HorizontalAlignment::Left);
        b.Background(SolidColorBrush(Windows::UI::Colors::Transparent()));
        b.BorderThickness(ThicknessHelper::FromUniformLength(0));
        b.Padding(ThicknessHelper::FromLengths(4, 2, 4, 2));
        return b;
    };
    Button hashHdr = makeSortHeader(L"Hash"); Grid::SetColumn(hashHdr, 0);
    Button msgHdr = makeSortHeader(L"Message"); Grid::SetColumn(msgHdr, 1);
    Button authorHdr = makeSortHeader(L"Author"); Grid::SetColumn(authorHdr, 2);
    Button dateHdr = makeSortHeader(L"Date \u25BC"); Grid::SetColumn(dateHdr, 3);
    dateHdr.FontWeight(Windows::UI::Text::FontWeights::SemiBold());
    headerGrid.Children().Append(hashHdr);
    headerGrid.Children().Append(msgHdr);
    headerGrid.Children().Append(authorHdr);
    headerGrid.Children().Append(dateHdr);
    Grid::SetRow(headerGrid, 1);
    root.Children().Append(headerGrid);

    // Row 2: Multi-Select Commit ListView
    ListView commitList;
    commitList.SelectionMode(ListViewSelectionMode::Extended);
    Grid::SetRow(commitList, 2);
    root.Children().Append(commitList);

    // Row 3: Commit Message (left) + Changed Files & Diff toolbar (right)
    Grid bottomGrid;
    bottomGrid.ColumnSpacing(10);
    bottomGrid.Padding(ThicknessHelper::FromLengths(0, 6, 0, 0));
    bottomGrid.BorderThickness(ThicknessHelper::FromLengths(0, 1, 0, 0));
    bottomGrid.BorderBrush(Application::Current().Resources().Lookup(box_value(L"DividerStrokeColorDefaultBrush")).try_as<Brush>());
    ColumnDefinition bc0; bc0.Width(GridLength{1, GridUnitType::Star});
    ColumnDefinition bc1; bc1.Width(GridLength{1.3, GridUnitType::Star});
    bottomGrid.ColumnDefinitions().Append(bc0);
    bottomGrid.ColumnDefinitions().Append(bc1);

    TextBox msgBox;
    msgBox.Header(box_value(L"Commit Message"));
    msgBox.IsReadOnly(true);
    msgBox.AcceptsReturn(true);
    msgBox.TextWrapping(TextWrapping::Wrap);
    msgBox.FontFamily(FontFamily(L"Consolas"));
    Grid::SetColumn(msgBox, 0);
    bottomGrid.Children().Append(msgBox);

    Grid filesPane;
    filesPane.RowSpacing(6);
    RowDefinition fr0; fr0.Height(GridLength{1, GridUnitType::Auto});
    RowDefinition fr1; fr1.Height(GridLength{1, GridUnitType::Star});
    filesPane.RowDefinitions().Append(fr0);
    filesPane.RowDefinitions().Append(fr1);

    StackPanel filesToolbar;
    filesToolbar.Orientation(Orientation::Horizontal);
    filesToolbar.Spacing(8);
    TextBlock filesHeading;
    filesHeading.Text(L"Changed Files");
    filesHeading.FontWeight(Windows::UI::Text::FontWeights::SemiBold());
    filesHeading.VerticalAlignment(VerticalAlignment::Center);
    Button diffParentBtn = makeIconButton(L"\uE745", L"Diff with Parent");
    diffParentBtn.IsEnabled(false);
    Button diffWorkingBtn = makeIconButton(L"\uE8A9", L"Diff with Working Copy");
    diffWorkingBtn.IsEnabled(false);
    filesToolbar.Children().Append(filesHeading);
    filesToolbar.Children().Append(diffParentBtn);
    filesToolbar.Children().Append(diffWorkingBtn);
    Grid::SetRow(filesToolbar, 0);
    filesPane.Children().Append(filesToolbar);

    ListView filesList;
    filesList.SelectionMode(ListViewSelectionMode::Single);
    Grid::SetRow(filesList, 1);
    filesPane.Children().Append(filesList);

    Grid::SetColumn(filesPane, 1);
    bottomGrid.Children().Append(filesPane);
    Grid::SetRow(bottomGrid, 3);
    root.Children().Append(bottomGrid);

    struct LogState {
        std::vector<blitter::git::GitCommitEntry> commits;
        std::vector<std::size_t> displayedIndices;
        std::vector<blitter::git::GitChangedFile> currentFiles;
        std::wstring currentHash;
        int sortCol = 3; // 0=Hash, 1=Message, 2=Author, 3=Date
        bool sortAsc = false;
        double logFontSize = 13.0;
        std::wstring logFontFamily = L"Segoe UI";
    };
    auto state = std::make_shared<LogState>();
    state->logFontSize = fontSize_;
    state->logFontFamily = fontFamilyName_;
    state->commits = blitter::git::GitRepository::loadLog(repoRoot, {}, 400);

    auto updateHeaders = [state, hashHdr, msgHdr, authorHdr, dateHdr]() {
        const std::wstring arrow = state->sortAsc ? L" \u25B2" : L" \u25BC";
        auto setHdr = [&](Button const& btn, const wchar_t* label, int col) {
            const bool active = (state->sortCol == col);
            btn.Content(box_value(hstring(active ? (std::wstring(label) + arrow) : std::wstring(label))));
            btn.FontWeight(active ? Windows::UI::Text::FontWeights::SemiBold() : Windows::UI::Text::FontWeights::Normal());
        };
        setHdr(hashHdr, L"Hash", 0);
        setHdr(msgHdr, L"Message", 1);
        setHdr(authorHdr, L"Author", 2);
        setHdr(dateHdr, L"Date", 3);
    };

    auto renderFiles = [state, filesList, filesHeading]() {
        filesList.Items().Clear();
        filesHeading.Text(hstring(L"Changed Files (" + std::to_wstring(state->currentFiles.size()) + L")"));
        FontFamily ff{hstring(state->logFontFamily)};
        FontFamily mono{L"Consolas"};
        for (std::size_t i = 0; i < state->currentFiles.size(); ++i) {
            const auto& f = state->currentFiles[i];
            Grid row;
            row.ColumnSpacing(8);
            row.Tag(box_value(static_cast<uint64_t>(i)));
            ColumnDefinition c0; c0.Width(GridLength{36, GridUnitType::Pixel});
            ColumnDefinition c1; c1.Width(GridLength{1, GridUnitType::Star});
            row.ColumnDefinitions().Append(c0);
            row.ColumnDefinitions().Append(c1);

            TextBlock stTb;
            stTb.Text(hstring(f.statusCode));
            stTb.FontFamily(mono);
            stTb.FontSize(state->logFontSize);
            stTb.FontWeight(Windows::UI::Text::FontWeights::SemiBold());
            Grid::SetColumn(stTb, 0);

            TextBlock pathTb;
            pathTb.Text(hstring(f.relativePath));
            pathTb.FontFamily(ff);
            pathTb.FontSize(state->logFontSize);
            pathTb.TextTrimming(TextTrimming::CharacterEllipsis);
            Grid::SetColumn(pathTb, 1);

            row.Children().Append(stTb);
            row.Children().Append(pathTb);
            filesList.Items().Append(row);
        }
    };

    auto populate = [state, commitList, filterBox, countText, msgBox, updateHeaders]() {
        updateHeaders();
        msgBox.FontSize(state->logFontSize);
        const std::wstring query = filterBox.Text().c_str();

        state->displayedIndices.clear();
        for (std::size_t i = 0; i < state->commits.size(); ++i) {
            if (blitter::git::GitRepository::matchesLogFilter(state->commits[i], query)) {
                state->displayedIndices.push_back(i);
            }
        }

        std::stable_sort(state->displayedIndices.begin(), state->displayedIndices.end(), [&](std::size_t aIdx, std::size_t bIdx) {
            const auto& a = state->commits[aIdx];
            const auto& b = state->commits[bIdx];
            int cmp = 0;
            if (state->sortCol == 0) cmp = lowerStr(a.shortHash).compare(lowerStr(b.shortHash));
            else if (state->sortCol == 1) cmp = lowerStr(a.subject).compare(lowerStr(b.subject));
            else if (state->sortCol == 2) cmp = lowerStr(a.author).compare(lowerStr(b.author));
            else cmp = (a.timestamp < b.timestamp) ? -1 : (a.timestamp > b.timestamp ? 1 : 0);
            return state->sortAsc ? (cmp < 0) : (cmp > 0);
        });

        commitList.Items().Clear();
        FontFamily ff{hstring(state->logFontFamily)};
        FontFamily mono{L"Consolas"};
        for (std::size_t idx : state->displayedIndices) {
            const auto& c = state->commits[idx];
            Grid row;
            row.ColumnSpacing(8);
            row.Padding(ThicknessHelper::FromLengths(0, 1, 0, 1));
            row.Tag(box_value(static_cast<uint64_t>(idx)));
            ColumnDefinition c0; c0.Width(GridLength{84, GridUnitType::Pixel});
            ColumnDefinition c1; c1.Width(GridLength{1, GridUnitType::Star});
            ColumnDefinition c2; c2.Width(GridLength{175, GridUnitType::Pixel});
            ColumnDefinition c3; c3.Width(GridLength{148, GridUnitType::Pixel});
            row.ColumnDefinitions().Append(c0);
            row.ColumnDefinitions().Append(c1);
            row.ColumnDefinitions().Append(c2);
            row.ColumnDefinitions().Append(c3);

            TextBlock hTb; hTb.Text(hstring(c.shortHash)); hTb.FontFamily(mono); hTb.FontSize(state->logFontSize); hTb.Opacity(0.85); Grid::SetColumn(hTb, 0);
            TextBlock sTb; sTb.Text(hstring(c.subject)); sTb.FontFamily(ff); sTb.FontSize(state->logFontSize); sTb.TextTrimming(TextTrimming::CharacterEllipsis); Grid::SetColumn(sTb, 1);
            TextBlock aTb; aTb.Text(hstring(c.author)); aTb.FontFamily(ff); aTb.FontSize(state->logFontSize); aTb.TextTrimming(TextTrimming::CharacterEllipsis); aTb.Opacity(0.85); Grid::SetColumn(aTb, 2);
            TextBlock dTb; dTb.Text(hstring(c.date)); dTb.FontFamily(mono); dTb.FontSize(state->logFontSize); dTb.Opacity(0.85); Grid::SetColumn(dTb, 3);

            row.Children().Append(hTb);
            row.Children().Append(sTb);
            row.Children().Append(aTb);
            row.Children().Append(dTb);
            commitList.Items().Append(row);
        }

        countText.Text(hstring(std::to_wstring(state->displayedIndices.size()) + L" / " + std::to_wstring(state->commits.size()) + L" commits"));
    };

    auto toggleSort = [state, populate](int col) {
        if (state->sortCol == col) state->sortAsc = !state->sortAsc;
        else { state->sortCol = col; state->sortAsc = (col != 3); }
        populate();
    };
    hashHdr.Click([toggleSort](auto&&, auto&&) { toggleSort(0); });
    msgHdr.Click([toggleSort](auto&&, auto&&) { toggleSort(1); });
    authorHdr.Click([toggleSort](auto&&, auto&&) { toggleSort(2); });
    dateHdr.Click([toggleSort](auto&&, auto&&) { toggleSort(3); });

    filterBox.TextChanged([populate](auto&&, auto&&) { populate(); });
    refreshBtn.Click([state, repoRoot, populate](auto&&, auto&&) {
        state->commits = blitter::git::GitRepository::loadLog(repoRoot, {}, 400);
        populate();
    });

    auto getSelectedCommitIndices = [commitList]() {
        std::vector<std::size_t> out;
        for (auto const& item : commitList.SelectedItems()) {
            if (auto fe = item.try_as<FrameworkElement>(); fe && fe.Tag()) {
                out.push_back(static_cast<std::size_t>(unbox_value_or<uint64_t>(fe.Tag(), 0)));
            }
        }
        return out;
    };

    auto diffFileWithParent = [repoRoot, state, filesList, root]() {
        const int idx = filesList.SelectedIndex();
        if (idx < 0 || static_cast<std::size_t>(idx) >= state->currentFiles.size() || state->currentHash.empty()) return;
        const auto& rel = state->currentFiles[static_cast<std::size_t>(idx)].relativePath;
        const auto before = blitter::git::GitRepository::exportRevisionToTemp(repoRoot, state->currentHash + L"~1", rel, true);
        const auto after = blitter::git::GitRepository::exportRevisionToTemp(repoRoot, state->currentHash, rel, true);
        if (!before.has_value() || !after.has_value() || !blitter::core::DiffTools::launchCompare(*before, *after)) {
            ContentDialog dlg;
            dlg.XamlRoot(root.XamlRoot());
            dlg.Title(box_value(L"Compare File"));
            dlg.Content(box_value(L"No diff tool found (install Beyond Compare, WinMerge, or Visual Studio Code)."));
            dlg.CloseButtonText(L"OK");
            dlg.ShowAsync();
        }
    };

    auto diffFileWithWorking = [repoRoot, state, filesList, root]() {
        const int idx = filesList.SelectedIndex();
        if (idx < 0 || static_cast<std::size_t>(idx) >= state->currentFiles.size() || state->currentHash.empty()) return;
        const auto& rel = state->currentFiles[static_cast<std::size_t>(idx)].relativePath;
        const auto revFile = blitter::git::GitRepository::exportRevisionToTemp(repoRoot, state->currentHash, rel, true);
        const auto localFile = blitter::core::Paths::join(repoRoot, rel);
        if (!revFile.has_value() || !blitter::core::DiffTools::launchCompare(*revFile, localFile)) {
            ContentDialog dlg;
            dlg.XamlRoot(root.XamlRoot());
            dlg.Title(box_value(L"Compare with Working Copy"));
            dlg.Content(box_value(L"Could not launch diff tool for " + localFile));
            dlg.CloseButtonText(L"OK");
            dlg.ShowAsync();
        }
    };

    commitList.SelectionChanged([state, repoRoot, msgBox, diffParentBtn, diffWorkingBtn, renderFiles, getSelectedCommitIndices](auto&&, auto&&) {
        const auto sel = getSelectedCommitIndices();
        state->currentFiles.clear();
        state->currentHash.clear();
        diffParentBtn.IsEnabled(false);
        diffWorkingBtn.IsEnabled(false);
        if (sel.size() == 1 && sel[0] < state->commits.size()) {
            const auto& c = state->commits[sel[0]];
            state->currentHash = c.hash;
            msgBox.Text(hstring(c.hash + L"\r\nAuthor: " + c.author + L"  |  Date: " + c.date + L"\r\n\r\n" + c.subject + (c.body.empty() ? L"" : L"\r\n\r\n" + c.body)));
            state->currentFiles = blitter::git::GitRepository::loadCommitFiles(repoRoot, c.hash);
        } else if (sel.size() > 1) {
            msgBox.Text(hstring(std::to_wstring(sel.size()) + L" commits selected. Right-click to Copy to Clipboard or Cherry-Pick."));
        } else {
            msgBox.Text(L"");
        }
        renderFiles();
    });

    // Commit list right-click context menu (Copy to Clipboard, Copy Hash, Cherry-Pick)
    auto weakMain = get_weak();
    auto dispatcher = DispatcherQueue();
    commitList.ContextRequested([state, repoRoot, commitList, root, getSelectedCommitIndices, populate, weakMain, dispatcher](UIElement const& sender, ContextRequestedEventArgs const& args) {
        if (auto src = args.OriginalSource().try_as<DependencyObject>()) {
            DependencyObject cur = src;
            while (cur) {
                if (auto lvi = cur.try_as<ListViewItem>()) {
                    if (!lvi.IsSelected()) {
                        commitList.SelectedItems().Clear();
                        lvi.IsSelected(true);
                    }
                    break;
                }
                cur = VisualTreeHelper::GetParent(cur);
            }
        }

        const auto sel = getSelectedCommitIndices();
        if (sel.empty()) return;

        MenuFlyout flyout;
        flyout.Items().Append(makeFlyoutItem(L"Copy to Clipboard", L"\uE8C8", [state, sel]() {
            std::wostringstream ss;
            for (std::size_t i = 0; i < sel.size(); ++i) {
                if (sel[i] >= state->commits.size()) continue;
                const auto& c = state->commits[sel[i]];
                if (i > 0) ss << L"\r\n---\r\n";
                ss << L"Commit: " << c.hash << L"\r\nAuthor: " << c.author << L"\r\nDate:   " << c.date << L"\r\n\r\n" << c.subject;
                if (!c.body.empty()) ss << L"\r\n\r\n" << c.body;
            }
            copyTextToClipboard(ss.str());
        }));
        flyout.Items().Append(makeFlyoutItem(L"Copy Commit Hash(es)", L"\uE71B", [state, sel]() {
            std::wstring joined;
            for (std::size_t idx : sel) {
                if (idx >= state->commits.size()) continue;
                if (!joined.empty()) joined += L"\r\n";
                joined += state->commits[idx].hash;
            }
            copyTextToClipboard(joined);
        }));
        flyout.Items().Append(MenuFlyoutSeparator{});
        const std::wstring cpLabel = (sel.size() == 1)
            ? L"Cherry-Pick this Commit\u2026"
            : (L"Cherry-Pick " + std::to_wstring(sel.size()) + L" Commits\u2026");
        flyout.Items().Append(makeFlyoutItem(cpLabel.c_str(), L"\uE895", [state, sel, repoRoot, root, populate, weakMain, dispatcher]() {
            // Sort chronologically (oldest first) so multi-commit cherry-pick applies cleanly in order
            auto ordered = sel;
            std::sort(ordered.begin(), ordered.end(), [&](std::size_t a, std::size_t b) {
                return state->commits[a].timestamp < state->commits[b].timestamp;
            });
            std::vector<std::wstring> hashes;
            std::wostringstream summary;
            summary << L"Cherry-pick into current branch of:\n" << repoRoot << L"\n\n";
            for (std::size_t idx : ordered) {
                hashes.push_back(state->commits[idx].hash);
                summary << L"  " << state->commits[idx].shortHash << L"  " << state->commits[idx].subject << L"\n";
            }

            ContentDialog confirm;
            confirm.XamlRoot(root.XamlRoot());
            confirm.Title(box_value(L"Git Cherry-Pick"));
            confirm.Content(box_value(hstring(summary.str())));
            confirm.PrimaryButtonText(L"Cherry-Pick");
            confirm.CloseButtonText(L"Cancel");
            confirm.DefaultButton(ContentDialogButton::Primary);
            confirm.ShowAsync().Completed([hashes, repoRoot, state, root, populate, weakMain, dispatcher](auto const& op, auto const& status) {
                if (status != Windows::Foundation::AsyncStatus::Completed || op.GetResults() != ContentDialogResult::Primary) return;
                std::thread([hashes, repoRoot, state, root, populate, weakMain, dispatcher]() {
                    const auto res = blitter::git::GitRepository::cherryPick(repoRoot, hashes);
                    const auto updated = blitter::git::GitRepository::loadLog(repoRoot, {}, 400);
                    const auto msg = utf8ToWide(res.stdoutUtf8 + (res.stderrUtf8.empty() ? "" : "\n" + res.stderrUtf8));
                    dispatcher.TryEnqueue([resOk = res.ok(), msg, updated, state, root, populate, weakMain]() {
                        state->commits = updated;
                        populate();
                        if (auto strong = weakMain.get()) strong->reloadBothSides();
                        ContentDialog doneDlg;
                        doneDlg.XamlRoot(root.XamlRoot());
                        doneDlg.Title(box_value(resOk ? L"Cherry-Pick Succeeded" : L"Cherry-Pick Failed"));
                        doneDlg.Content(box_value(hstring(msg.empty() ? (resOk ? L"Commit(s) cherry-picked cleanly." : L"Cherry-pick failed.") : msg)));
                        doneDlg.CloseButtonText(L"OK");
                        doneDlg.ShowAsync();
                    });
                }).detach();
            });
        }));

        Windows::Foundation::Point pt{};
        if (args.TryGetPosition(sender, pt)) {
            FlyoutShowOptions opts; opts.Position(pt);
            flyout.ShowAt(sender, opts);
        } else if (auto fe = sender.try_as<FrameworkElement>()) {
            flyout.ShowAt(fe);
        }
        args.Handled(true);
    });

    // Changed files list: selection, double-click diff, and context menu
    filesList.SelectionChanged([filesList, diffParentBtn, diffWorkingBtn](auto&&, auto&&) {
        const bool hasSel = (filesList.SelectedIndex() >= 0);
        diffParentBtn.IsEnabled(hasSel);
        diffWorkingBtn.IsEnabled(hasSel);
    });
    filesList.DoubleTapped([diffFileWithParent](auto&&, auto&&) { diffFileWithParent(); });
    diffParentBtn.Click([diffFileWithParent](auto&&, auto&&) { diffFileWithParent(); });
    diffWorkingBtn.Click([diffFileWithWorking](auto&&, auto&&) { diffFileWithWorking(); });

    filesList.ContextRequested([state, repoRoot, filesList, diffFileWithParent, diffFileWithWorking](UIElement const& sender, ContextRequestedEventArgs const& args) {
        const int idx = filesList.SelectedIndex();
        if (idx < 0 || static_cast<std::size_t>(idx) >= state->currentFiles.size()) return;
        const auto rel = state->currentFiles[static_cast<std::size_t>(idx)].relativePath;
        const auto fullLocal = blitter::core::Paths::join(repoRoot, rel);

        MenuFlyout flyout;
        flyout.Items().Append(makeFlyoutItem(L"Compare with Previous Revision", L"\uE745", [diffFileWithParent]() { diffFileWithParent(); }));
        flyout.Items().Append(makeFlyoutItem(L"Compare with Working Copy", L"\uE8A9", [diffFileWithWorking]() { diffFileWithWorking(); }));
        flyout.Items().Append(MenuFlyoutSeparator{});
        flyout.Items().Append(makeFlyoutItem(L"Copy Relative Path", L"\uE71B", [rel]() { copyTextToClipboard(rel); }));
        flyout.Items().Append(makeFlyoutItem(L"Reveal in Explorer", L"\uE838", [fullLocal]() {
            const auto a = L"/select,\"" + fullLocal + L"\"";
            ShellExecuteW(nullptr, L"open", L"explorer.exe", a.c_str(), nullptr, SW_SHOWNORMAL);
        }));

        Windows::Foundation::Point pt{};
        if (args.TryGetPosition(sender, pt)) {
            FlyoutShowOptions opts; opts.Position(pt);
            flyout.ShowAt(sender, opts);
        } else if (auto fe = sender.try_as<FrameworkElement>()) {
            flyout.ShowAt(fe);
        }
        args.Handled(true);
    });

    // Ctrl+Mousewheel font scaling across the entire Git Log window
    root.PointerWheelChanged([state, populate, renderFiles](auto&&, PointerRoutedEventArgs const& e) {
        if (isKeyDown(Windows::System::VirtualKey::Control)) {
            const auto delta = e.GetCurrentPoint(nullptr).Properties().MouseWheelDelta();
            const double next = std::clamp(state->logFontSize + (delta > 0 ? 1.0 : -1.0), 8.0, 26.0);
            if (next != state->logFontSize) {
                state->logFontSize = next;
                populate();
                renderFiles();
            }
            e.Handled(true);
        }
    });

    populate();
    logWin.Content(outerRoot);
    registerChildWindow(winKey, L"Git Log \u2014 " + repoRoot, logWin);
    logWin.Activate();
}

void MainWindow::openGitCommitForPath(const std::wstring& folder) {
    auto dispatcher = DispatcherQueue();
    auto weakSelf = get_weak();
    std::thread([dispatcher, weakSelf, folder]() {
        const auto rootOpt = blitter::git::GitRepository::findRepoRoot(folder);
        if (!rootOpt.has_value()) {
            dispatcher.TryEnqueue([weakSelf, folder]() {
                if (auto strong = weakSelf.get()) {
                    strong->showInfoDialog(L"Git Commit", folder + L"\n\nis not inside a Git working copy.");
                }
            });
            return;
        }
        const auto repoRoot = *rootOpt;
        auto changes = blitter::git::GitRepository::loadWorkingChanges(repoRoot);
        dispatcher.TryEnqueue([weakSelf, dispatcher, repoRoot, changes = std::move(changes)]() {
            auto strong = weakSelf.get();
            if (!strong) return;
            if (changes.empty()) {
                strong->showInfoDialog(L"Git Commit", L"Working tree is clean \u2014 no modified or untracked files in:\n" + repoRoot);
                return;
            }

            StackPanel panel; panel.Spacing(8); panel.MinWidth(600);
            TextBox msgBox; msgBox.Header(box_value(L"Commit message")); msgBox.AcceptsReturn(true); msgBox.Height(84);
            panel.Children().Append(msgBox);

            auto checkboxes = std::make_shared<std::vector<std::pair<std::wstring, CheckBox>>>();
            StackPanel optRow; optRow.Orientation(Orientation::Horizontal); optRow.Spacing(8);
            Button allBtn; allBtn.Content(box_value(L"Check All")); allBtn.Click([checkboxes](auto&&, auto&&) { for (auto& [p, cb] : *checkboxes) cb.IsChecked(true); });
            Button noneBtn; noneBtn.Content(box_value(L"Uncheck All")); noneBtn.Click([checkboxes](auto&&, auto&&) { for (auto& [p, cb] : *checkboxes) cb.IsChecked(false); });
            CheckBox amendCheck; amendCheck.Content(box_value(L"Amend last commit"));
            optRow.Children().Append(allBtn); optRow.Children().Append(noneBtn); optRow.Children().Append(amendCheck);
            panel.Children().Append(optRow);

            StackPanel filesPanel;
            for (const auto& ch : changes) {
                StackPanel row; row.Orientation(Orientation::Horizontal); row.Spacing(8);
                CheckBox cb; cb.Content(box_value(hstring(ch.statusCode + L"  " + ch.relativePath))); cb.IsChecked(ch.checked);
                Button diffItemBtn; diffItemBtn.Content(box_value(L"Diff"));
                diffItemBtn.Click([repoRoot, rel = ch.relativePath](auto&&, auto&&) {
                    std::thread([repoRoot, rel]() {
                        const auto headFile = blitter::git::GitRepository::exportRevisionToTemp(repoRoot, L"HEAD", rel);
                        if (headFile.has_value()) blitter::core::DiffTools::launchCompare(*headFile, blitter::core::Paths::join(repoRoot, rel));
                    }).detach();
                });
                checkboxes->emplace_back(ch.relativePath, cb);
                row.Children().Append(cb); row.Children().Append(diffItemBtn);
                filesPanel.Children().Append(row);
            }
            ScrollViewer scroll; scroll.MaxHeight(240); scroll.Content(filesPanel);
            panel.Children().Append(scroll);

            ContentDialog dlg;
            dlg.XamlRoot(strong->RootGrid().XamlRoot());
            dlg.Title(box_value(hstring(L"Git Commit \u2014 " + repoRoot)));
            dlg.Content(panel);
            dlg.PrimaryButtonText(L"Commit");
            dlg.SecondaryButtonText(L"Commit & Push");
            dlg.CloseButtonText(L"Cancel");

            dlg.ShowAsync().Completed([weakSelf, dispatcher, repoRoot, msgBox, amendCheck, checkboxes](auto const& op, auto const&) {
                const auto res = op.GetResults();
                if (res != ContentDialogResult::Primary && res != ContentDialogResult::Secondary) return;
                const bool pushAfter = (res == ContentDialogResult::Secondary);
                const bool amend = amendCheck.IsChecked().Value();
                std::vector<std::wstring> selected;
                for (const auto& [path, cb] : *checkboxes) { if (cb.IsChecked().Value()) selected.push_back(path); }
                const std::wstring message = msgBox.Text().c_str();
                if (message.empty() || (selected.empty() && !amend)) return;

                if (auto s = weakSelf.get()) {
                    s->jobQueue_.enqueue(
                        pushAfter ? L"Git Commit & Push" : L"Git Commit",
                        [repoRoot, selected = std::move(selected), message, pushAfter, amend](const blitter::core::ProgressCallback&, const blitter::core::CancellationFlag&) {
                            blitter::core::FileOpResult opRes;
                            const auto gitRes = blitter::git::GitRepository::commitSelected(repoRoot, selected, message, pushAfter, amend);
                            if (!gitRes.ok()) {
                                opRes.errors.push_back({repoRoot, utf8ToWide(gitRes.stderrUtf8 + "\n" + gitRes.stdoutUtf8)});
                            }
                            return opRes;
                        },
                        [weakSelf, dispatcher](const blitter::core::JobSnapshot& snap) {
                            dispatcher.TryEnqueue([weakSelf, snap]() {
                                if (auto s2 = weakSelf.get()) {
                                    s2->reloadBothSides();
                                    if (!snap.errors.empty()) {
                                        s2->showInfoDialog(L"Git Commit Failed", snap.errors.front().message);
                                    }
                                }
                            });
                        });
                }
            });
        });
    }).detach();
}

void MainWindow::openGitSyncForPath(const std::wstring& folder) {
    const auto rootOpt = blitter::git::GitRepository::findRepoRoot(folder);
    if (!rootOpt.has_value()) { showInfoDialog(L"Git Sync", folder + L"\n\nis not inside a Git working copy."); return; }
    const auto repoRoot = *rootOpt;
    const std::wstring winKey = L"git-sync|" + lowerStr(repoRoot);
    if (focusChildWindowIfOpen(winKey)) return;

    Microsoft::UI::Xaml::Window syncWin;
    syncWin.Title(hstring(L"Git Sync \u2014 " + repoRoot));
    syncWin.SystemBackdrop(Microsoft::UI::Xaml::Media::MicaBackdrop{});
    syncWin.ExtendsContentIntoTitleBar(true);

    // Open spacious (~2x size, up to 90% of current monitor work area), centered in parent MainWindow
    if (auto aw = syncWin.AppWindow()) {
        applyAppIcon(aw);
        int32_t w = 2160;
        int32_t h = 1440;
        int32_t x = 80;
        int32_t y = 60;
        if (hwnd_) {
            if (HMONITOR mon = MonitorFromWindow(hwnd_, MONITOR_DEFAULTTONEAREST)) {
                MONITORINFO mi{};
                mi.cbSize = sizeof(mi);
                if (GetMonitorInfoW(mon, &mi)) {
                    const auto& wr = mi.rcWork;
                    const int32_t monW = wr.right - wr.left;
                    const int32_t monH = wr.bottom - wr.top;
                    w = std::min<int32_t>(w, static_cast<int32_t>(monW * 0.90));
                    h = std::min<int32_t>(h, static_cast<int32_t>(monH * 0.90));
                    if (auto parentAw = AppWindow()) {
                        const auto pPos = parentAw.Position();
                        const auto pSz = parentAw.Size();
                        x = pPos.X + (pSz.Width - w) / 2;
                        y = pPos.Y + (pSz.Height - h) / 2;
                    } else {
                        x = wr.left + (monW - w) / 2;
                        y = wr.top + (monH - h) / 2;
                    }
                    x = std::clamp<int32_t>(x, wr.left + 16, std::max<int32_t>(wr.left + 16, wr.right - w - 16));
                    y = std::clamp<int32_t>(y, wr.top + 16, std::max<int32_t>(wr.top + 16, wr.bottom - h - 16));
                }
            }
        }
        aw.MoveAndResize({x, y, w, h});

        const bool isDark = (RootGrid().ActualTheme() == ElementTheme::Dark);
        Windows::UI::Color textCol = isDark
            ? Windows::UI::ColorHelper::FromArgb(255, 240, 240, 240)
            : Windows::UI::ColorHelper::FromArgb(255, 28, 28, 28);
        Windows::UI::Color pageCol = isDark
            ? Windows::UI::ColorHelper::FromArgb(255, 32, 32, 32)
            : Windows::UI::ColorHelper::FromArgb(255, 243, 243, 243);
        if (!resolvedTheme_.isSystem) {
            textCol = Windows::UI::ColorHelper::FromArgb(255, resolvedTheme_.text.r, resolvedTheme_.text.g, resolvedTheme_.text.b);
            pageCol = Windows::UI::ColorHelper::FromArgb(255, resolvedTheme_.background.r, resolvedTheme_.background.g, resolvedTheme_.background.b);
        }
        auto mix = [&](int pct) {
            auto ch = [pct](uint8_t a, uint8_t b) { return static_cast<uint8_t>((a * (100 - pct) + b * pct) / 100); };
            return Windows::UI::ColorHelper::FromArgb(255, ch(pageCol.R, textCol.R), ch(pageCol.G, textCol.G), ch(pageCol.B, textCol.B));
        };
        auto tb = aw.TitleBar();
        tb.ButtonBackgroundColor(Windows::UI::Colors::Transparent());
        tb.ButtonInactiveBackgroundColor(Windows::UI::Colors::Transparent());
        tb.ButtonForegroundColor(textCol);
        tb.ButtonInactiveForegroundColor(mix(50));
        tb.ButtonHoverForegroundColor(textCol);
        tb.ButtonHoverBackgroundColor(mix(12));
        tb.ButtonPressedForegroundColor(textCol);
        tb.ButtonPressedBackgroundColor(mix(20));
    }
    if (auto native = syncWin.try_as<IWindowNative>()) {
        HWND syncHwnd = nullptr;
        native->get_WindowHandle(&syncHwnd);
        const BOOL darkFlag = (RootGrid().ActualTheme() == ElementTheme::Dark) ? TRUE : FALSE;
        DwmSetWindowAttribute(syncHwnd, DWMWA_USE_IMMERSIVE_DARK_MODE, &darkFlag, sizeof(darkFlag));
    }

    Grid outerRoot;
    outerRoot.RequestedTheme(RootGrid().ActualTheme());
    if (!resolvedTheme_.isSystem) {
        outerRoot.Background(makeBrush(resolvedTheme_.background));
    }
    RowDefinition or0; or0.Height(GridLength{1, GridUnitType::Auto});
    RowDefinition or1; or1.Height(GridLength{1, GridUnitType::Star});
    outerRoot.RowDefinitions().Append(or0);
    outerRoot.RowDefinitions().Append(or1);

    // Modern integrated title bar
    Grid titleBarRow;
    titleBarRow.Height(40);
    titleBarRow.Padding(ThicknessHelper::FromLengths(14, 0, 140, 0));
    titleBarRow.BorderThickness(ThicknessHelper::FromLengths(0, 0, 0, 1));
    titleBarRow.BorderBrush(Application::Current().Resources().Lookup(box_value(L"DividerStrokeColorDefaultBrush")).try_as<Brush>());
    StackPanel titleStack;
    titleStack.Orientation(Orientation::Horizontal);
    titleStack.Spacing(8);
    titleStack.VerticalAlignment(VerticalAlignment::Center);
    FontIcon titleIcon; titleIcon.Glyph(L"\uE895"); titleIcon.FontSize(14);
    TextBlock titleMain;
    titleMain.Text(hstring(L"Git Sync \u2014 " + blitter::core::Paths::fileName(repoRoot)));
    titleMain.FontWeight(Windows::UI::Text::FontWeights::SemiBold());
    titleMain.FontSize(13);
    titleMain.VerticalAlignment(VerticalAlignment::Center);
    TextBlock titleSub;
    titleSub.Text(hstring(repoRoot));
    titleSub.FontSize(12);
    titleSub.Opacity(0.65);
    titleSub.VerticalAlignment(VerticalAlignment::Center);
    titleStack.Children().Append(titleIcon);
    titleStack.Children().Append(titleMain);
    titleStack.Children().Append(titleSub);
    titleBarRow.Children().Append(titleStack);
    Grid::SetRow(titleBarRow, 0);
    outerRoot.Children().Append(titleBarRow);
    syncWin.SetTitleBar(titleBarRow);

    Grid root;
    root.Padding(ThicknessHelper::FromUniformLength(12));
    root.RowSpacing(10);
    Grid::SetRow(root, 1);
    outerRoot.Children().Append(root);

    RowDefinition r0; r0.Height(GridLength{1, GridUnitType::Auto}); // Branch / Upstream / Remote controls card
    RowDefinition r1; r1.Height(GridLength{1, GridUnitType::Auto}); // Action toolbar (with icons)
    RowDefinition r2; r2.Height(GridLength{2, GridUnitType::Star}); // Outgoing (Unpushed) & Incoming commit lists
    RowDefinition r3; r3.Height(GridLength{1, GridUnitType::Star}); // Git Output console
    RowDefinition r4; r4.Height(GridLength{1, GridUnitType::Auto}); // Dedicated Status Bar
    root.RowDefinitions().Append(r0);
    root.RowDefinitions().Append(r1);
    root.RowDefinitions().Append(r2);
    root.RowDefinitions().Append(r3);
    root.RowDefinitions().Append(r4);

    auto makeIconButton = [](const wchar_t* glyph, const wchar_t* label) {
        Button btn;
        StackPanel sp;
        sp.Orientation(Orientation::Horizontal);
        sp.Spacing(6);
        FontIcon ic; ic.Glyph(glyph); ic.FontSize(13);
        TextBlock tb; tb.Text(label);
        sp.Children().Append(ic);
        sp.Children().Append(tb);
        btn.Content(sp);
        return btn;
    };

    // Row 0: Structured controls for Local Branch, Upstream, and Remote
    Border headerCard;
    headerCard.Padding(ThicknessHelper::FromUniformLength(10));
    headerCard.CornerRadius(CornerRadiusHelper::FromUniformRadius(6));
    headerCard.BorderThickness(ThicknessHelper::FromUniformLength(1));
    headerCard.BorderBrush(Application::Current().Resources().Lookup(box_value(L"DividerStrokeColorDefaultBrush")).try_as<Brush>());

    Grid controlsGrid;
    controlsGrid.RowSpacing(8);
    controlsGrid.ColumnSpacing(10);
    RowDefinition cgr0; cgr0.Height(GridLength{1, GridUnitType::Auto});
    RowDefinition cgr1; cgr1.Height(GridLength{1, GridUnitType::Auto});
    controlsGrid.RowDefinitions().Append(cgr0);
    controlsGrid.RowDefinitions().Append(cgr1);
    ColumnDefinition cgc0; cgc0.Width(GridLength{1, GridUnitType::Auto});
    ColumnDefinition cgc1; cgc1.Width(GridLength{1, GridUnitType::Star});
    ColumnDefinition cgc2; cgc2.Width(GridLength{1, GridUnitType::Auto});
    ColumnDefinition cgc3; cgc3.Width(GridLength{1.4, GridUnitType::Star});
    controlsGrid.ColumnDefinitions().Append(cgc0);
    controlsGrid.ColumnDefinitions().Append(cgc1);
    controlsGrid.ColumnDefinitions().Append(cgc2);
    controlsGrid.ColumnDefinitions().Append(cgc3);

    TextBlock branchLbl; branchLbl.Text(L"Local Branch:"); branchLbl.FontWeight(Windows::UI::Text::FontWeights::SemiBold()); branchLbl.VerticalAlignment(VerticalAlignment::Center);
    Grid::SetRow(branchLbl, 0); Grid::SetColumn(branchLbl, 0);

    StackPanel branchControls;
    branchControls.Orientation(Orientation::Horizontal);
    branchControls.Spacing(8);
    ComboBox branchCombo; branchCombo.MinWidth(220);
    Button switchBranchBtn = makeIconButton(L"\uE8AB", L"Switch Branch");
    Button refreshBtn = makeIconButton(L"\uE72C", L"Refresh");
    branchControls.Children().Append(branchCombo);
    branchControls.Children().Append(switchBranchBtn);
    branchControls.Children().Append(refreshBtn);
    Grid::SetRow(branchControls, 0); Grid::SetColumn(branchControls, 1); Grid::SetColumnSpan(branchControls, 3);

    TextBlock upstreamLbl; upstreamLbl.Text(L"Upstream:"); upstreamLbl.FontWeight(Windows::UI::Text::FontWeights::SemiBold()); upstreamLbl.VerticalAlignment(VerticalAlignment::Center);
    Grid::SetRow(upstreamLbl, 1); Grid::SetColumn(upstreamLbl, 0);
    TextBox upstreamBox; upstreamBox.IsReadOnly(true); upstreamBox.FontFamily(FontFamily(L"Consolas"));
    Grid::SetRow(upstreamBox, 1); Grid::SetColumn(upstreamBox, 1);

    TextBlock remoteLbl; remoteLbl.Text(L"Remote:"); remoteLbl.FontWeight(Windows::UI::Text::FontWeights::SemiBold()); remoteLbl.VerticalAlignment(VerticalAlignment::Center);
    Grid::SetRow(remoteLbl, 1); Grid::SetColumn(remoteLbl, 2);
    TextBox remoteBox; remoteBox.IsReadOnly(true); remoteBox.FontFamily(FontFamily(L"Consolas"));
    Grid::SetRow(remoteBox, 1); Grid::SetColumn(remoteBox, 3);

    controlsGrid.Children().Append(branchLbl);
    controlsGrid.Children().Append(branchControls);
    controlsGrid.Children().Append(upstreamLbl);
    controlsGrid.Children().Append(upstreamBox);
    controlsGrid.Children().Append(remoteLbl);
    controlsGrid.Children().Append(remoteBox);
    headerCard.Child(controlsGrid);
    Grid::SetRow(headerCard, 0);
    root.Children().Append(headerCard);

    // Row 1: Action buttons with icons inside a horizontal ScrollViewer so nothing ever clips
    ScrollViewer toolbarScroll;
    toolbarScroll.HorizontalScrollBarVisibility(ScrollBarVisibility::Auto);
    toolbarScroll.VerticalScrollBarVisibility(ScrollBarVisibility::Disabled);
    StackPanel buttons;
    buttons.Orientation(Orientation::Horizontal);
    buttons.Spacing(6);

    Button fetchBtn = makeIconButton(L"\uE896", L"Fetch");
    Button pullRebaseBtn = makeIconButton(L"\uE74B", L"Pull (Rebase)");
    Button pullMergeBtn = makeIconButton(L"\uE896", L"Pull (Merge)");
    Button fetchRebaseBtn = makeIconButton(L"\uE895", L"Fetch & Rebase");
    Button pushBtn = makeIconButton(L"\uE74A", L"Push");
    Button logBtn = makeIconButton(L"\uE823", L"Git Log\u2026");
    Button termBtn = makeIconButton(L"\uE756", L"Terminal");
    Button abortBtn = makeIconButton(L"\uE711", L"Abort Rebase");
    abortBtn.Visibility(Visibility::Collapsed);

    buttons.Children().Append(fetchBtn);
    buttons.Children().Append(pullRebaseBtn);
    buttons.Children().Append(pullMergeBtn);
    buttons.Children().Append(fetchRebaseBtn);
    buttons.Children().Append(pushBtn);
    buttons.Children().Append(logBtn);
    buttons.Children().Append(termBtn);
    buttons.Children().Append(abortBtn);
    toolbarScroll.Content(buttons);
    Grid::SetRow(toolbarScroll, 1);
    root.Children().Append(toolbarScroll);

    // Row 2: Full-width Outgoing / Unpushed Commits pane with multi-column header
    Grid outPane;
    outPane.RowSpacing(4);
    RowDefinition orp0; orp0.Height(GridLength{1, GridUnitType::Auto});
    RowDefinition orp1; orp1.Height(GridLength{1, GridUnitType::Auto});
    RowDefinition orp2; orp2.Height(GridLength{1, GridUnitType::Star});
    outPane.RowDefinitions().Append(orp0);
    outPane.RowDefinitions().Append(orp1);
    outPane.RowDefinitions().Append(orp2);

    TextBlock outTitle;
    outTitle.FontWeight(Windows::UI::Text::FontWeights::SemiBold());
    Grid::SetRow(outTitle, 0);

    Grid outHeader;
    outHeader.Padding(ThicknessHelper::FromLengths(12, 2, 16, 4));
    outHeader.ColumnSpacing(8);
    outHeader.BorderThickness(ThicknessHelper::FromLengths(0, 0, 0, 1));
    outHeader.BorderBrush(Application::Current().Resources().Lookup(box_value(L"DividerStrokeColorDefaultBrush")).try_as<Brush>());
    ColumnDefinition oh0; oh0.Width(GridLength{84, GridUnitType::Pixel});
    ColumnDefinition oh1; oh1.Width(GridLength{1, GridUnitType::Star});
    ColumnDefinition oh2; oh2.Width(GridLength{175, GridUnitType::Pixel});
    ColumnDefinition oh3; oh3.Width(GridLength{148, GridUnitType::Pixel});
    outHeader.ColumnDefinitions().Append(oh0);
    outHeader.ColumnDefinitions().Append(oh1);
    outHeader.ColumnDefinitions().Append(oh2);
    outHeader.ColumnDefinitions().Append(oh3);
    auto makeColLabel = [](const wchar_t* text, int col) {
        TextBlock tb; tb.Text(text); tb.FontWeight(Windows::UI::Text::FontWeights::SemiBold()); tb.Opacity(0.75);
        Grid::SetColumn(tb, col);
        return tb;
    };
    outHeader.Children().Append(makeColLabel(L"Hash", 0));
    outHeader.Children().Append(makeColLabel(L"Message", 1));
    outHeader.Children().Append(makeColLabel(L"Author", 2));
    outHeader.Children().Append(makeColLabel(L"Date", 3));
    Grid::SetRow(outHeader, 1);

    ListView outList;
    outList.SelectionMode(ListViewSelectionMode::Extended);
    Grid::SetRow(outList, 2);

    outPane.Children().Append(outTitle);
    outPane.Children().Append(outHeader);
    outPane.Children().Append(outList);
    Grid::SetRow(outPane, 2);
    root.Children().Append(outPane);

    // Row 3: Git Output console
    TextBox consoleBox;
    consoleBox.Header(box_value(L"Git Output"));
    consoleBox.IsReadOnly(true);
    consoleBox.AcceptsReturn(true);
    consoleBox.TextWrapping(TextWrapping::Wrap);
    consoleBox.FontFamily(FontFamily(L"Consolas"));
    Grid::SetRow(consoleBox, 3);
    root.Children().Append(consoleBox);

    // Row 4: Dedicated Status Bar
    Border statusBar;
    statusBar.Padding(ThicknessHelper::FromLengths(8, 5, 8, 5));
    statusBar.BorderThickness(ThicknessHelper::FromLengths(0, 1, 0, 0));
    statusBar.BorderBrush(Application::Current().Resources().Lookup(box_value(L"DividerStrokeColorDefaultBrush")).try_as<Brush>());
    TextBlock statusBarText;
    statusBarText.FontSize(12);
    statusBarText.Opacity(0.9);
    statusBar.Child(statusBarText);
    Grid::SetRow(statusBar, 4);
    root.Children().Append(statusBar);

    struct SyncState {
        blitter::git::GitSyncDetails details;
        double syncFontSize = 13.0;
        std::wstring syncFontFamily = L"Segoe UI";
    };
    auto state = std::make_shared<SyncState>();
    state->syncFontSize = fontSize_;
    state->syncFontFamily = fontFamilyName_;
    state->details = blitter::git::GitRepository::loadSyncDetails(repoRoot);

    auto dispatcher = DispatcherQueue();
    auto weakSelf = get_weak();

    auto showCommitDiffsWindow = [this, repoRoot, syncWin, state, makeIconButton](const blitter::git::GitCommitEntry& commit) {
        const std::wstring diffKey = L"git-diff|" + lowerStr(repoRoot) + L"|" + lowerStr(commit.hash);
        if (focusChildWindowIfOpen(diffKey)) return;

        Microsoft::UI::Xaml::Window diffWin;
        diffWin.Title(hstring(L"Commit Diffs (" + commit.shortHash + L") \u2014 " + repoRoot));
        diffWin.SystemBackdrop(Microsoft::UI::Xaml::Media::MicaBackdrop{});
        diffWin.ExtendsContentIntoTitleBar(true);

        if (auto aw = diffWin.AppWindow()) {
            applyAppIcon(aw);
            int32_t w = 1560;
            int32_t h = 1040;
            int32_t x = 120;
            int32_t y = 80;
            if (hwnd_) {
                if (HMONITOR mon = MonitorFromWindow(hwnd_, MONITOR_DEFAULTTONEAREST)) {
                    MONITORINFO mi{};
                    mi.cbSize = sizeof(mi);
                    if (GetMonitorInfoW(mon, &mi)) {
                        const auto& wr = mi.rcWork;
                        const int32_t monW = wr.right - wr.left;
                        const int32_t monH = wr.bottom - wr.top;
                        w = std::min<int32_t>(w, static_cast<int32_t>(monW * 0.85));
                        h = std::min<int32_t>(h, static_cast<int32_t>(monH * 0.85));
                        if (auto parentAw = syncWin.AppWindow()) {
                            const auto pPos = parentAw.Position();
                            const auto pSz = parentAw.Size();
                            x = pPos.X + (pSz.Width - w) / 2;
                            y = pPos.Y + (pSz.Height - h) / 2;
                        } else {
                            x = wr.left + (monW - w) / 2;
                            y = wr.top + (monH - h) / 2;
                        }
                        x = std::clamp<int32_t>(x, wr.left + 16, std::max<int32_t>(wr.left + 16, wr.right - w - 16));
                        y = std::clamp<int32_t>(y, wr.top + 16, std::max<int32_t>(wr.top + 16, wr.bottom - h - 16));
                    }
                }
            }
            aw.MoveAndResize({x, y, w, h});

            const bool isDark = (RootGrid().ActualTheme() == ElementTheme::Dark);
            Windows::UI::Color textCol = isDark
                ? Windows::UI::ColorHelper::FromArgb(255, 240, 240, 240)
                : Windows::UI::ColorHelper::FromArgb(255, 28, 28, 28);
            Windows::UI::Color pageCol = isDark
                ? Windows::UI::ColorHelper::FromArgb(255, 32, 32, 32)
                : Windows::UI::ColorHelper::FromArgb(255, 243, 243, 243);
            if (!resolvedTheme_.isSystem) {
                textCol = Windows::UI::ColorHelper::FromArgb(255, resolvedTheme_.text.r, resolvedTheme_.text.g, resolvedTheme_.text.b);
                pageCol = Windows::UI::ColorHelper::FromArgb(255, resolvedTheme_.background.r, resolvedTheme_.background.g, resolvedTheme_.background.b);
            }
            auto mix = [&](int pct) {
                auto ch = [pct](uint8_t a, uint8_t b) { return static_cast<uint8_t>((a * (100 - pct) + b * pct) / 100); };
                return Windows::UI::ColorHelper::FromArgb(255, ch(pageCol.R, textCol.R), ch(pageCol.G, textCol.G), ch(pageCol.B, textCol.B));
            };
            auto tb = aw.TitleBar();
            tb.ButtonBackgroundColor(Windows::UI::Colors::Transparent());
            tb.ButtonInactiveBackgroundColor(Windows::UI::Colors::Transparent());
            tb.ButtonForegroundColor(textCol);
            tb.ButtonInactiveForegroundColor(mix(50));
            tb.ButtonHoverForegroundColor(textCol);
            tb.ButtonHoverBackgroundColor(mix(12));
            tb.ButtonPressedForegroundColor(textCol);
            tb.ButtonPressedBackgroundColor(mix(20));
        }
        if (auto native = diffWin.try_as<IWindowNative>()) {
            HWND dh = nullptr;
            native->get_WindowHandle(&dh);
            const BOOL darkFlag = (RootGrid().ActualTheme() == ElementTheme::Dark) ? TRUE : FALSE;
            DwmSetWindowAttribute(dh, DWMWA_USE_IMMERSIVE_DARK_MODE, &darkFlag, sizeof(darkFlag));
        }

        Grid dOuter;
        dOuter.RequestedTheme(RootGrid().ActualTheme());
        if (!resolvedTheme_.isSystem) dOuter.Background(makeBrush(resolvedTheme_.background));
        RowDefinition do0; do0.Height(GridLength{1, GridUnitType::Auto});
        RowDefinition do1; do1.Height(GridLength{1, GridUnitType::Star});
        dOuter.RowDefinitions().Append(do0);
        dOuter.RowDefinitions().Append(do1);

        // Modern integrated title bar
        Grid dTitleBar;
        dTitleBar.Height(40);
        dTitleBar.Padding(ThicknessHelper::FromLengths(14, 0, 140, 0));
        dTitleBar.BorderThickness(ThicknessHelper::FromLengths(0, 0, 0, 1));
        dTitleBar.BorderBrush(Application::Current().Resources().Lookup(box_value(L"DividerStrokeColorDefaultBrush")).try_as<Brush>());
        StackPanel dTitleStack; dTitleStack.Orientation(Orientation::Horizontal); dTitleStack.Spacing(8); dTitleStack.VerticalAlignment(VerticalAlignment::Center);
        FontIcon dIcon; dIcon.Glyph(L"\uE745"); dIcon.FontSize(14);
        TextBlock dMain; dMain.Text(hstring(L"Changed Files \u2014 " + commit.shortHash)); dMain.FontWeight(Windows::UI::Text::FontWeights::SemiBold()); dMain.FontSize(13); dMain.VerticalAlignment(VerticalAlignment::Center);
        TextBlock dSub; dSub.Text(hstring(commit.subject)); dSub.FontSize(12); dSub.Opacity(0.65); dSub.TextTrimming(TextTrimming::CharacterEllipsis); dSub.VerticalAlignment(VerticalAlignment::Center);
        dTitleStack.Children().Append(dIcon); dTitleStack.Children().Append(dMain); dTitleStack.Children().Append(dSub);
        dTitleBar.Children().Append(dTitleStack);
        Grid::SetRow(dTitleBar, 0);
        dOuter.Children().Append(dTitleBar);
        diffWin.SetTitleBar(dTitleBar);

        Grid dBody;
        dBody.Padding(ThicknessHelper::FromUniformLength(12));
        dBody.RowSpacing(8);
        RowDefinition dr0; dr0.Height(GridLength{1, GridUnitType::Auto}); // Commit summary card
        RowDefinition dr1; dr1.Height(GridLength{1, GridUnitType::Auto}); // Filter + Action toolbar
        RowDefinition dr2; dr2.Height(GridLength{1, GridUnitType::Auto}); // Sortable column headers
        RowDefinition dr3; dr3.Height(GridLength{1, GridUnitType::Star}); // Changed files ListView
        RowDefinition dr4; dr4.Height(GridLength{1, GridUnitType::Auto}); // Status bar
        dBody.RowDefinitions().Append(dr0);
        dBody.RowDefinitions().Append(dr1);
        dBody.RowDefinitions().Append(dr2);
        dBody.RowDefinitions().Append(dr3);
        dBody.RowDefinitions().Append(dr4);
        Grid::SetRow(dBody, 1);
        dOuter.Children().Append(dBody);

        // Row 0: Commit metadata card
        Border metaCard;
        metaCard.Padding(ThicknessHelper::FromUniformLength(10));
        metaCard.CornerRadius(CornerRadiusHelper::FromUniformRadius(6));
        metaCard.BorderThickness(ThicknessHelper::FromUniformLength(1));
        metaCard.BorderBrush(Application::Current().Resources().Lookup(box_value(L"DividerStrokeColorDefaultBrush")).try_as<Brush>());
        TextBox metaBox;
        metaBox.IsReadOnly(true);
        metaBox.AcceptsReturn(true);
        metaBox.TextWrapping(TextWrapping::Wrap);
        metaBox.BorderThickness(ThicknessHelper::FromUniformLength(0));
        metaBox.Background(SolidColorBrush(Windows::UI::Colors::Transparent()));
        metaBox.FontFamily(FontFamily(L"Consolas"));
        metaBox.Text(hstring(
            L"Commit: " + commit.hash +
            L"\r\nAuthor: " + commit.author + L"   |   Date: " + commit.date +
            L"\r\n\r\n" + commit.subject + (commit.body.empty() ? L"" : L"\r\n\r\n" + commit.body)));
        metaCard.Child(metaBox);
        Grid::SetRow(metaCard, 0);
        dBody.Children().Append(metaCard);

        // Row 1: Filter + Icon Action Toolbar
        Grid dToolRow;
        dToolRow.ColumnSpacing(8);
        ColumnDefinition dtc0; dtc0.Width(GridLength{1, GridUnitType::Star});
        ColumnDefinition dtc1; dtc1.Width(GridLength{1, GridUnitType::Auto});
        dToolRow.ColumnDefinitions().Append(dtc0);
        dToolRow.ColumnDefinitions().Append(dtc1);

        TextBox fileFilterBox;
        fileFilterBox.PlaceholderText(L"Filter changed files by path or status (M, A, D, R)\u2026");
        Grid::SetColumn(fileFilterBox, 0);

        StackPanel dBtns;
        dBtns.Orientation(Orientation::Horizontal);
        dBtns.Spacing(6);
        Button diffParentBtn = makeIconButton(L"\uE745", L"Diff with Parent"); diffParentBtn.IsEnabled(false);
        Button diffWorkBtn = makeIconButton(L"\uE8A9", L"Diff with Working Copy"); diffWorkBtn.IsEnabled(false);
        Button copyPathBtn = makeIconButton(L"\uE71B", L"Copy Path"); copyPathBtn.IsEnabled(false);
        Button revealBtn = makeIconButton(L"\uE838", L"Reveal"); revealBtn.IsEnabled(false);
        dBtns.Children().Append(diffParentBtn);
        dBtns.Children().Append(diffWorkBtn);
        dBtns.Children().Append(copyPathBtn);
        dBtns.Children().Append(revealBtn);
        Grid::SetColumn(dBtns, 1);

        dToolRow.Children().Append(fileFilterBox);
        dToolRow.Children().Append(dBtns);
        Grid::SetRow(dToolRow, 1);
        dBody.Children().Append(dToolRow);

        // Row 2: Sortable multi-column header
        Grid dHeader;
        dHeader.Padding(ThicknessHelper::FromLengths(12, 2, 16, 4));
        dHeader.ColumnSpacing(8);
        dHeader.BorderThickness(ThicknessHelper::FromLengths(0, 0, 0, 1));
        dHeader.BorderBrush(Application::Current().Resources().Lookup(box_value(L"DividerStrokeColorDefaultBrush")).try_as<Brush>());
        ColumnDefinition dhc0; dhc0.Width(GridLength{72, GridUnitType::Pixel});
        ColumnDefinition dhc1; dhc1.Width(GridLength{1, GridUnitType::Star});
        dHeader.ColumnDefinitions().Append(dhc0);
        dHeader.ColumnDefinitions().Append(dhc1);
        auto makeSortBtn = [](const wchar_t* label) {
            Button b; b.Content(box_value(label)); b.HorizontalAlignment(HorizontalAlignment::Stretch);
            b.HorizontalContentAlignment(HorizontalAlignment::Left); b.Background(SolidColorBrush(Windows::UI::Colors::Transparent()));
            b.BorderThickness(ThicknessHelper::FromUniformLength(0)); b.Padding(ThicknessHelper::FromLengths(4, 2, 4, 2));
            return b;
        };
        Button stHdr = makeSortBtn(L"Status"); Grid::SetColumn(stHdr, 0);
        Button pathHdr = makeSortBtn(L"File Path \u25B2"); pathHdr.FontWeight(Windows::UI::Text::FontWeights::SemiBold()); Grid::SetColumn(pathHdr, 1);
        dHeader.Children().Append(stHdr);
        dHeader.Children().Append(pathHdr);
        Grid::SetRow(dHeader, 2);
        dBody.Children().Append(dHeader);

        // Row 3: Changed files ListView
        ListView fl;
        fl.SelectionMode(ListViewSelectionMode::Single);
        Grid::SetRow(fl, 3);
        dBody.Children().Append(fl);

        // Row 4: Status bar
        Border dStatus;
        dStatus.Padding(ThicknessHelper::FromLengths(8, 5, 8, 5));
        dStatus.BorderThickness(ThicknessHelper::FromLengths(0, 1, 0, 0));
        dStatus.BorderBrush(Application::Current().Resources().Lookup(box_value(L"DividerStrokeColorDefaultBrush")).try_as<Brush>());
        TextBlock dStatusText; dStatusText.FontSize(12); dStatusText.Opacity(0.9);
        dStatus.Child(dStatusText);
        Grid::SetRow(dStatus, 4);
        dBody.Children().Append(dStatus);

        struct DiffState {
            std::vector<blitter::git::GitChangedFile> allFiles;
            std::vector<std::size_t> displayed;
            int sortCol = 1; // 0=Status, 1=Path
            bool sortAsc = true;
            double fSize = 13.0;
            std::wstring fFamily = L"Segoe UI";
        };
        auto dState = std::make_shared<DiffState>();
        dState->allFiles = blitter::git::GitRepository::loadCommitFiles(repoRoot, commit.hash);
        dState->fSize = state->syncFontSize;
        dState->fFamily = state->syncFontFamily;

        auto populateFiles = [dState, fl, fileFilterBox, metaBox, stHdr, pathHdr, dStatusText]() {
            const std::wstring arrow = dState->sortAsc ? L" \u25B2" : L" \u25BC";
            stHdr.Content(box_value(hstring(dState->sortCol == 0 ? (L"Status" + arrow) : L"Status")));
            stHdr.FontWeight(dState->sortCol == 0 ? Windows::UI::Text::FontWeights::SemiBold() : Windows::UI::Text::FontWeights::Normal());
            pathHdr.Content(box_value(hstring(dState->sortCol == 1 ? (L"File Path" + arrow) : L"File Path")));
            pathHdr.FontWeight(dState->sortCol == 1 ? Windows::UI::Text::FontWeights::SemiBold() : Windows::UI::Text::FontWeights::Normal());

            metaBox.FontSize(dState->fSize);
            const auto q = lowerStr(fileFilterBox.Text().c_str());
            dState->displayed.clear();
            for (std::size_t i = 0; i < dState->allFiles.size(); ++i) {
                const auto& f = dState->allFiles[i];
                if (q.empty() || lowerStr(f.relativePath).find(q) != std::wstring::npos || lowerStr(f.statusCode).find(q) != std::wstring::npos) {
                    dState->displayed.push_back(i);
                }
            }
            std::stable_sort(dState->displayed.begin(), dState->displayed.end(), [&](std::size_t a, std::size_t b) {
                const int cmp = (dState->sortCol == 0)
                    ? lowerStr(dState->allFiles[a].statusCode).compare(lowerStr(dState->allFiles[b].statusCode))
                    : lowerStr(dState->allFiles[a].relativePath).compare(lowerStr(dState->allFiles[b].relativePath));
                return dState->sortAsc ? (cmp < 0) : (cmp > 0);
            });

            fl.Items().Clear();
            FontFamily ff{hstring(dState->fFamily)};
            FontFamily mono{L"Consolas"};
            for (std::size_t idx : dState->displayed) {
                const auto& f = dState->allFiles[idx];
                Grid row;
                row.ColumnSpacing(8);
                row.Tag(box_value(static_cast<uint64_t>(idx)));
                ColumnDefinition c0; c0.Width(GridLength{72, GridUnitType::Pixel});
                ColumnDefinition c1; c1.Width(GridLength{1, GridUnitType::Star});
                row.ColumnDefinitions().Append(c0);
                row.ColumnDefinitions().Append(c1);

                TextBlock sTb; sTb.Text(hstring(f.statusCode)); sTb.FontFamily(mono); sTb.FontSize(dState->fSize); sTb.FontWeight(Windows::UI::Text::FontWeights::SemiBold()); Grid::SetColumn(sTb, 0);
                TextBlock pTb; pTb.Text(hstring(f.relativePath)); pTb.FontFamily(ff); pTb.FontSize(dState->fSize); pTb.TextTrimming(TextTrimming::CharacterEllipsis); Grid::SetColumn(pTb, 1);
                row.Children().Append(sTb);
                row.Children().Append(pTb);
                fl.Items().Append(row);
            }
            dStatusText.Text(hstring(
                std::to_wstring(dState->displayed.size()) + L" / " + std::to_wstring(dState->allFiles.size()) +
                L" changed file(s)   |   Double-click or right-click a file to diff   |   Ctrl+Mousewheel scales font"));
        };

        auto getSelectedFile = [fl, dState]() -> std::optional<blitter::git::GitChangedFile> {
            if (auto item = fl.SelectedItem().try_as<FrameworkElement>(); item && item.Tag()) {
                const auto idx = static_cast<std::size_t>(unbox_value_or<uint64_t>(item.Tag(), dState->allFiles.size()));
                if (idx < dState->allFiles.size()) return dState->allFiles[idx];
            }
            return std::nullopt;
        };

        auto runParentDiff = [repoRoot, hash = commit.hash, getSelectedFile]() {
            if (auto f = getSelectedFile()) {
                const auto before = blitter::git::GitRepository::exportRevisionToTemp(repoRoot, hash + L"~1", f->relativePath, true);
                const auto after = blitter::git::GitRepository::exportRevisionToTemp(repoRoot, hash, f->relativePath, true);
                if (before.has_value() && after.has_value()) blitter::core::DiffTools::launchCompare(*before, *after);
            }
        };
        auto runWorkDiff = [repoRoot, hash = commit.hash, getSelectedFile]() {
            if (auto f = getSelectedFile()) {
                const auto rev = blitter::git::GitRepository::exportRevisionToTemp(repoRoot, hash, f->relativePath, true);
                if (rev.has_value()) blitter::core::DiffTools::launchCompare(*rev, blitter::core::Paths::join(repoRoot, f->relativePath));
            }
        };

        stHdr.Click([dState, populateFiles](auto&&, auto&&) {
            if (dState->sortCol == 0) dState->sortAsc = !dState->sortAsc; else { dState->sortCol = 0; dState->sortAsc = true; }
            populateFiles();
        });
        pathHdr.Click([dState, populateFiles](auto&&, auto&&) {
            if (dState->sortCol == 1) dState->sortAsc = !dState->sortAsc; else { dState->sortCol = 1; dState->sortAsc = true; }
            populateFiles();
        });
        fileFilterBox.TextChanged([populateFiles](auto&&, auto&&) { populateFiles(); });

        fl.SelectionChanged([getSelectedFile, diffParentBtn, diffWorkBtn, copyPathBtn, revealBtn](auto&&, auto&&) {
            const bool ok = getSelectedFile().has_value();
            diffParentBtn.IsEnabled(ok);
            diffWorkBtn.IsEnabled(ok);
            copyPathBtn.IsEnabled(ok);
            revealBtn.IsEnabled(ok);
        });
        fl.DoubleTapped([runParentDiff](auto&&, auto&&) { runParentDiff(); });
        diffParentBtn.Click([runParentDiff](auto&&, auto&&) { runParentDiff(); });
        diffWorkBtn.Click([runWorkDiff](auto&&, auto&&) { runWorkDiff(); });
        copyPathBtn.Click([getSelectedFile](auto&&, auto&&) {
            if (auto f = getSelectedFile()) copyTextToClipboard(f->relativePath);
        });
        revealBtn.Click([repoRoot, getSelectedFile](auto&&, auto&&) {
            if (auto f = getSelectedFile()) {
                const auto a = L"/select,\"" + blitter::core::Paths::join(repoRoot, f->relativePath) + L"\"";
                ShellExecuteW(nullptr, L"open", L"explorer.exe", a.c_str(), nullptr, SW_SHOWNORMAL);
            }
        });

        fl.ContextRequested([fl, repoRoot, getSelectedFile, runParentDiff, runWorkDiff](UIElement const& sender, ContextRequestedEventArgs const& args) {
            if (auto src = args.OriginalSource().try_as<DependencyObject>()) {
                DependencyObject cur = src;
                while (cur) {
                    if (auto lvi = cur.try_as<ListViewItem>()) { lvi.IsSelected(true); break; }
                    cur = VisualTreeHelper::GetParent(cur);
                }
            }
            auto f = getSelectedFile();
            if (!f.has_value()) return;
            MenuFlyout flyout;
            flyout.Items().Append(makeFlyoutItem(L"Diff with Parent", L"\uE745", [runParentDiff]() { runParentDiff(); }));
            flyout.Items().Append(makeFlyoutItem(L"Diff with Working Copy", L"\uE8A9", [runWorkDiff]() { runWorkDiff(); }));
            flyout.Items().Append(MenuFlyoutSeparator{});
            flyout.Items().Append(makeFlyoutItem(L"Copy Relative Path", L"\uE71B", [rel = f->relativePath]() { copyTextToClipboard(rel); }));
            flyout.Items().Append(makeFlyoutItem(L"Reveal in Explorer", L"\uE838", [full = blitter::core::Paths::join(repoRoot, f->relativePath)]() {
                const auto a = L"/select,\"" + full + L"\"";
                ShellExecuteW(nullptr, L"open", L"explorer.exe", a.c_str(), nullptr, SW_SHOWNORMAL);
            }));
            Windows::Foundation::Point pt{};
            if (args.TryGetPosition(sender, pt)) { FlyoutShowOptions opts; opts.Position(pt); flyout.ShowAt(sender, opts); }
            else if (auto fe = sender.try_as<FrameworkElement>()) { flyout.ShowAt(fe); }
            args.Handled(true);
        });

        dBody.PointerWheelChanged([dState, populateFiles](auto&&, PointerRoutedEventArgs const& e) {
            if (isKeyDown(Windows::System::VirtualKey::Control)) {
                const auto delta = e.GetCurrentPoint(nullptr).Properties().MouseWheelDelta();
                const double next = std::clamp(dState->fSize + (delta > 0 ? 1.0 : -1.0), 8.0, 26.0);
                if (next != dState->fSize) { dState->fSize = next; populateFiles(); }
                e.Handled(true);
            }
        });

        populateFiles();
        diffWin.Content(dOuter);
        registerChildWindow(diffKey, L"Commit Diffs (" + commit.shortHash + L") \u2014 " + repoRoot, diffWin);
        diffWin.Activate();
    };

    auto getSelectedOutgoing = [outList, state]() {
        std::vector<blitter::git::GitCommitEntry> out;
        const auto& src = state->details.outgoingCommits;
        for (auto const& item : outList.SelectedItems()) {
            if (auto fe = item.try_as<FrameworkElement>(); fe && fe.Tag()) {
                const auto idx = static_cast<std::size_t>(unbox_value_or<uint64_t>(fe.Tag(), src.size()));
                if (idx < src.size()) out.push_back(src[idx]);
            }
        }
        return out;
    };

    outList.DoubleTapped([getSelectedOutgoing, showCommitDiffsWindow](auto&&, auto&&) {
        const auto sel = getSelectedOutgoing();
        if (sel.size() == 1) showCommitDiffsWindow(sel[0]);
    });

    outList.ContextRequested([outList, getSelectedOutgoing, showCommitDiffsWindow](UIElement const& sender, ContextRequestedEventArgs const& args) {
        if (auto src = args.OriginalSource().try_as<DependencyObject>()) {
            DependencyObject cur = src;
            while (cur) {
                if (auto lvi = cur.try_as<ListViewItem>()) {
                    if (!lvi.IsSelected()) {
                        outList.SelectedItems().Clear();
                        lvi.IsSelected(true);
                    }
                    break;
                }
                cur = VisualTreeHelper::GetParent(cur);
            }
        }
        const auto sel = getSelectedOutgoing();
        if (sel.empty()) return;

        MenuFlyout flyout;
        if (sel.size() == 1) {
            flyout.Items().Append(makeFlyoutItem(L"Show Diffs\u2026", L"\uE745", [showCommitDiffsWindow, c = sel[0]]() {
                showCommitDiffsWindow(c);
            }));
            flyout.Items().Append(MenuFlyoutSeparator{});
        }
        flyout.Items().Append(makeFlyoutItem(L"Copy to Clipboard", L"\uE8C8", [sel]() {
            std::wostringstream ss;
            for (std::size_t i = 0; i < sel.size(); ++i) {
                if (i > 0) ss << L"\r\n---\r\n";
                ss << L"Commit: " << sel[i].hash << L"\r\nAuthor: " << sel[i].author << L"\r\nDate:   " << sel[i].date << L"\r\n\r\n" << sel[i].subject;
                if (!sel[i].body.empty()) ss << L"\r\n\r\n" << sel[i].body;
            }
            copyTextToClipboard(ss.str());
        }));
        flyout.Items().Append(makeFlyoutItem(L"Copy Commit Hash(es)", L"\uE71B", [sel]() {
            std::wstring joined;
            for (const auto& c : sel) {
                if (!joined.empty()) joined += L"\r\n";
                joined += c.hash;
            }
            copyTextToClipboard(joined);
        }));

        Windows::Foundation::Point pt{};
        if (args.TryGetPosition(sender, pt)) {
            FlyoutShowOptions opts; opts.Position(pt);
            flyout.ShowAt(sender, opts);
        } else if (auto fe = sender.try_as<FrameworkElement>()) {
            flyout.ShowAt(fe);
        }
        args.Handled(true);
    });

    auto populateCommitList = [state](ListView const& lv, const std::vector<blitter::git::GitCommitEntry>& list, const wchar_t* emptyMsg) {
        lv.Items().Clear();
        FontFamily ff{hstring(state->syncFontFamily)};
        FontFamily mono{L"Consolas"};
        if (list.empty()) {
            TextBlock tb; tb.Text(emptyMsg); tb.Opacity(0.6); tb.FontSize(state->syncFontSize);
            lv.Items().Append(tb);
            return;
        }
        for (std::size_t i = 0; i < list.size(); ++i) {
            const auto& c = list[i];
            Grid row;
            row.ColumnSpacing(8);
            row.Tag(box_value(static_cast<uint64_t>(i)));
            ColumnDefinition c0; c0.Width(GridLength{84, GridUnitType::Pixel});
            ColumnDefinition c1; c1.Width(GridLength{1, GridUnitType::Star});
            ColumnDefinition c2; c2.Width(GridLength{175, GridUnitType::Pixel});
            ColumnDefinition c3; c3.Width(GridLength{148, GridUnitType::Pixel});
            row.ColumnDefinitions().Append(c0);
            row.ColumnDefinitions().Append(c1);
            row.ColumnDefinitions().Append(c2);
            row.ColumnDefinitions().Append(c3);

            TextBlock hTb; hTb.Text(hstring(c.shortHash)); hTb.FontFamily(mono); hTb.FontSize(state->syncFontSize); hTb.Opacity(0.85); Grid::SetColumn(hTb, 0);
            TextBlock sTb; sTb.Text(hstring(c.subject)); sTb.FontFamily(ff); sTb.FontSize(state->syncFontSize); sTb.TextTrimming(TextTrimming::CharacterEllipsis); Grid::SetColumn(sTb, 1);
            TextBlock aTb; aTb.Text(hstring(c.author)); aTb.FontFamily(ff); aTb.FontSize(state->syncFontSize); aTb.TextTrimming(TextTrimming::CharacterEllipsis); aTb.Opacity(0.8); Grid::SetColumn(aTb, 2);
            TextBlock dTb; dTb.Text(hstring(c.date)); dTb.FontFamily(mono); dTb.FontSize(state->syncFontSize); dTb.Opacity(0.75); Grid::SetColumn(dTb, 3);

            row.Children().Append(hTb);
            row.Children().Append(sTb);
            row.Children().Append(aTb);
            row.Children().Append(dTb);
            lv.Items().Append(row);
        }
    };

    auto renderDetails = [state, branchCombo, upstreamBox, remoteBox, statusBarText, outTitle, outList, abortBtn, consoleBox, populateCommitList]() {
        const auto& d = state->details;
        branchCombo.Items().Clear();
        int activeIdx = -1;
        for (std::size_t i = 0; i < d.localBranches.size(); ++i) {
            branchCombo.Items().Append(box_value(hstring(d.localBranches[i])));
            if (d.localBranches[i] == d.branch) activeIdx = static_cast<int>(i);
        }
        if (activeIdx >= 0) branchCombo.SelectedIndex(activeIdx);

        upstreamBox.Text(hstring(d.upstream.empty() ? L"(none \u2014 local branch)" : d.upstream));
        remoteBox.Text(hstring(d.remoteUrl.empty() ? L"(none)" : d.remoteUrl));
        consoleBox.FontSize(state->syncFontSize);

        statusBarText.Text(hstring(
            L"Branch: " + d.branch +
            L"   |   \u2191 " + std::to_wstring(d.ahead) + L" unpushed outgoing" +
            (d.behind > 0 ? (L"   |   \u2193 " + std::to_wstring(d.behind) + L" behind upstream") : L"") +
            (d.rebaseInProgress ? L"   |   [REBASE IN PROGRESS]" : L"") +
            L"   |   Right-click or double-click a commit for Show Diffs & Copy"));

        outTitle.Text(hstring(L"Outgoing / Unpushed Commits (\u2191" + std::to_wstring(d.outgoingCommits.size()) + L")"));
        populateCommitList(outList, d.outgoingCommits, L"(no unpushed local commits)");
        abortBtn.Visibility(d.rebaseInProgress ? Visibility::Visible : Visibility::Collapsed);
    };

    auto runAction = [repoRoot, state, consoleBox, renderDetails, dispatcher, weakSelf](blitter::git::GitSyncAction act, const wchar_t* label) {
        consoleBox.Text(hstring(std::wstring(L"> git ") + label + L"\u2026\r\n"));
        std::thread([repoRoot, act, label, state, consoleBox, renderDetails, dispatcher, weakSelf]() {
            const auto res = blitter::git::GitRepository::runSync(repoRoot, act);
            const auto updated = blitter::git::GitRepository::loadSyncDetails(repoRoot);
            const auto text = utf8ToWide(res.stdoutUtf8 + (res.stderrUtf8.empty() ? "" : "\n" + res.stderrUtf8));
            dispatcher.TryEnqueue([label, state, consoleBox, renderDetails, text, ok = res.ok(), updated, weakSelf]() {
                state->details = updated;
                consoleBox.Text(hstring(std::wstring(L"> git ") + label + (ok ? L" [OK]\r\n" : L" [FAILED]\r\n") + text));
                renderDetails();
                if (auto strong = weakSelf.get()) strong->reloadBothSides();
            });
        }).detach();
    };

    switchBranchBtn.Click([repoRoot, branchCombo, state, consoleBox, renderDetails, dispatcher, weakSelf](auto&&, auto&&) {
        auto sel = branchCombo.SelectedItem();
        if (!sel) return;
        const std::wstring target = unbox_value_or<hstring>(sel, L"").c_str();
        if (target.empty() || target == state->details.branch) return;
        consoleBox.Text(hstring(L"> git switch " + target + L"\u2026\r\n"));
        std::thread([repoRoot, target, state, consoleBox, renderDetails, dispatcher, weakSelf]() {
            const auto res = blitter::git::GitRepository::switchBranch(repoRoot, target);
            const auto updated = blitter::git::GitRepository::loadSyncDetails(repoRoot);
            const auto text = utf8ToWide(res.stdoutUtf8 + (res.stderrUtf8.empty() ? "" : "\n" + res.stderrUtf8));
            dispatcher.TryEnqueue([target, state, consoleBox, renderDetails, text, ok = res.ok(), updated, weakSelf]() {
                state->details = updated;
                consoleBox.Text(hstring(L"> git switch " + target + (ok ? L" [OK]\r\n" : L" [FAILED]\r\n") + text));
                renderDetails();
                if (auto strong = weakSelf.get()) strong->reloadBothSides();
            });
        }).detach();
    });

    refreshBtn.Click([repoRoot, state, renderDetails, dispatcher](auto&&, auto&&) {
        std::thread([repoRoot, state, renderDetails, dispatcher]() {
            const auto updated = blitter::git::GitRepository::loadSyncDetails(repoRoot);
            dispatcher.TryEnqueue([state, updated, renderDetails]() {
                state->details = updated;
                renderDetails();
            });
        }).detach();
    });

    fetchBtn.Click([runAction](auto&&, auto&&) { runAction(blitter::git::GitSyncAction::Fetch, L"fetch --prune"); });
    pullRebaseBtn.Click([runAction](auto&&, auto&&) { runAction(blitter::git::GitSyncAction::PullRebase, L"pull --rebase"); });
    pullMergeBtn.Click([runAction](auto&&, auto&&) { runAction(blitter::git::GitSyncAction::PullMerge, L"pull"); });
    fetchRebaseBtn.Click([runAction](auto&&, auto&&) { runAction(blitter::git::GitSyncAction::FetchAndRebase, L"fetch + rebase"); });
    pushBtn.Click([runAction](auto&&, auto&&) { runAction(blitter::git::GitSyncAction::Push, L"push"); });
    abortBtn.Click([runAction](auto&&, auto&&) { runAction(blitter::git::GitSyncAction::AbortRebase, L"rebase --abort"); });
    logBtn.Click([weakSelf, repoRoot](auto&&, auto&&) {
        if (auto strong = weakSelf.get()) strong->openGitLogForPath(repoRoot);
    });
    termBtn.Click([repoRoot](auto&&, auto&&) {
        const auto a = L"-d \"" + repoRoot + L"\"";
        ShellExecuteW(nullptr, L"open", L"wt.exe", a.c_str(), repoRoot.c_str(), SW_SHOWNORMAL);
    });

    // Ctrl+Mousewheel font scaling
    root.PointerWheelChanged([state, renderDetails](auto&&, PointerRoutedEventArgs const& e) {
        if (isKeyDown(Windows::System::VirtualKey::Control)) {
            const auto delta = e.GetCurrentPoint(nullptr).Properties().MouseWheelDelta();
            const double next = std::clamp(state->syncFontSize + (delta > 0 ? 1.0 : -1.0), 8.0, 26.0);
            if (next != state->syncFontSize) {
                state->syncFontSize = next;
                renderDetails();
            }
            e.Handled(true);
        }
    });

    renderDetails();
    syncWin.Content(outerRoot);
    registerChildWindow(winKey, L"Git Sync \u2014 " + repoRoot, syncWin);
    syncWin.Activate();
}

void MainWindow::openGitCloneInPath(const std::wstring& parentDir) {
    StackPanel panel; panel.Spacing(8); panel.MinWidth(480);
    TextBox urlBox; urlBox.Header(box_value(L"Repository URL or local path"));
    TextBox nameBox; nameBox.Header(box_value(L"Folder name"));
    urlBox.TextChanged([urlBox, nameBox](auto&&, auto&&) { nameBox.Text(hstring(blitter::git::GitRepository::deriveFolderName(urlBox.Text().c_str()))); });
    panel.Children().Append(urlBox); panel.Children().Append(nameBox);

    ContentDialog dlg;
    dlg.XamlRoot(RootGrid().XamlRoot());
    dlg.Title(box_value(hstring(L"Git Clone into " + parentDir)));
    dlg.Content(panel);
    dlg.PrimaryButtonText(L"Clone");
    dlg.CloseButtonText(L"Cancel");

    auto weakSelf = get_weak();
    auto dispatcher = DispatcherQueue();
    dlg.ShowAsync().Completed([weakSelf, dispatcher, parentDir, urlBox, nameBox](auto const& op, auto const&) {
        if (op.GetResults() != ContentDialogResult::Primary) return;
        const std::wstring url = urlBox.Text().c_str();
        const std::wstring name = nameBox.Text().c_str();
        if (url.empty()) return;
        if (auto strong = weakSelf.get()) {
            strong->jobQueue_.enqueue(
                L"Git Clone " + name,
                [url, parentDir, name](const blitter::core::ProgressCallback&, const blitter::core::CancellationFlag& cancel) {
                    const auto res = blitter::git::GitRepository::cloneRepository(url, parentDir, name, &cancel);
                    blitter::core::FileOpResult out; out.cancelled = res.cancelled;
                    if (!res.ok() && !res.cancelled) out.errors.push_back({url, utf8ToWide(res.stderrUtf8)});
                    return out;
                },
                [weakSelf, dispatcher](const blitter::core::JobSnapshot&) {
                    dispatcher.TryEnqueue([weakSelf]() { if (auto strong = weakSelf.get()) strong->reloadBothSides(); });
                });
        }
    });
}

void MainWindow::openGitCleanForPath(const std::wstring& folder) {
    const auto rootOpt = blitter::git::GitRepository::findRepoRoot(folder);
    if (!rootOpt.has_value()) { showInfoDialog(L"Git Clean", folder + L"\n\nis not inside a Git working copy."); return; }
    const auto repoRoot = *rootOpt;
    const auto targetDir = folder.empty() ? repoRoot : folder;
    const std::wstring winKey = L"git-clean|" + lowerStr(targetDir);
    if (focusChildWindowIfOpen(winKey)) return;

    Microsoft::UI::Xaml::Window cleanWin;
    cleanWin.Title(hstring(L"Git Clean \u2014 " + targetDir));
    cleanWin.SystemBackdrop(Microsoft::UI::Xaml::Media::MicaBackdrop{});
    cleanWin.ExtendsContentIntoTitleBar(true);

    if (auto aw = cleanWin.AppWindow()) {
        applyAppIcon(aw);
        int32_t w = 1440;
        int32_t h = 960;
        int32_t x = 120;
        int32_t y = 80;
        if (hwnd_) {
            if (HMONITOR mon = MonitorFromWindow(hwnd_, MONITOR_DEFAULTTONEAREST)) {
                MONITORINFO mi{};
                mi.cbSize = sizeof(mi);
                if (GetMonitorInfoW(mon, &mi)) {
                    const auto& wr = mi.rcWork;
                    const int32_t monW = wr.right - wr.left;
                    const int32_t monH = wr.bottom - wr.top;
                    w = std::min<int32_t>(w, static_cast<int32_t>(monW * 0.85));
                    h = std::min<int32_t>(h, static_cast<int32_t>(monH * 0.85));
                    if (auto parentAw = AppWindow()) {
                        const auto pPos = parentAw.Position();
                        const auto pSz = parentAw.Size();
                        x = pPos.X + (pSz.Width - w) / 2;
                        y = pPos.Y + (pSz.Height - h) / 2;
                    } else {
                        x = wr.left + (monW - w) / 2;
                        y = wr.top + (monH - h) / 2;
                    }
                    x = std::clamp<int32_t>(x, wr.left + 16, std::max<int32_t>(wr.left + 16, wr.right - w - 16));
                    y = std::clamp<int32_t>(y, wr.top + 16, std::max<int32_t>(wr.top + 16, wr.bottom - h - 16));
                }
            }
        }
        aw.MoveAndResize({x, y, w, h});

        const bool isDark = (RootGrid().ActualTheme() == ElementTheme::Dark);
        Windows::UI::Color textCol = isDark
            ? Windows::UI::ColorHelper::FromArgb(255, 240, 240, 240)
            : Windows::UI::ColorHelper::FromArgb(255, 28, 28, 28);
        Windows::UI::Color pageCol = isDark
            ? Windows::UI::ColorHelper::FromArgb(255, 32, 32, 32)
            : Windows::UI::ColorHelper::FromArgb(255, 243, 243, 243);
        if (!resolvedTheme_.isSystem) {
            textCol = Windows::UI::ColorHelper::FromArgb(255, resolvedTheme_.text.r, resolvedTheme_.text.g, resolvedTheme_.text.b);
            pageCol = Windows::UI::ColorHelper::FromArgb(255, resolvedTheme_.background.r, resolvedTheme_.background.g, resolvedTheme_.background.b);
        }
        auto mix = [&](int pct) {
            auto ch = [pct](uint8_t a, uint8_t b) { return static_cast<uint8_t>((a * (100 - pct) + b * pct) / 100); };
            return Windows::UI::ColorHelper::FromArgb(255, ch(pageCol.R, textCol.R), ch(pageCol.G, textCol.G), ch(pageCol.B, textCol.B));
        };
        auto tb = aw.TitleBar();
        tb.ButtonBackgroundColor(Windows::UI::Colors::Transparent());
        tb.ButtonInactiveBackgroundColor(Windows::UI::Colors::Transparent());
        tb.ButtonForegroundColor(textCol);
        tb.ButtonInactiveForegroundColor(mix(50));
        tb.ButtonHoverForegroundColor(textCol);
        tb.ButtonHoverBackgroundColor(mix(12));
        tb.ButtonPressedForegroundColor(textCol);
        tb.ButtonPressedBackgroundColor(mix(20));
    }
    if (auto native = cleanWin.try_as<IWindowNative>()) {
        HWND ch = nullptr;
        native->get_WindowHandle(&ch);
        const BOOL darkFlag = (RootGrid().ActualTheme() == ElementTheme::Dark) ? TRUE : FALSE;
        DwmSetWindowAttribute(ch, DWMWA_USE_IMMERSIVE_DARK_MODE, &darkFlag, sizeof(darkFlag));
    }

    Grid outerRoot;
    outerRoot.RequestedTheme(RootGrid().ActualTheme());
    if (!resolvedTheme_.isSystem) outerRoot.Background(makeBrush(resolvedTheme_.background));
    RowDefinition or0; or0.Height(GridLength{1, GridUnitType::Auto});
    RowDefinition or1; or1.Height(GridLength{1, GridUnitType::Star});
    outerRoot.RowDefinitions().Append(or0);
    outerRoot.RowDefinitions().Append(or1);

    // Modern integrated 40px title bar
    Grid titleBarRow;
    titleBarRow.Height(40);
    titleBarRow.Padding(ThicknessHelper::FromLengths(14, 0, 140, 0));
    titleBarRow.BorderThickness(ThicknessHelper::FromLengths(0, 0, 0, 1));
    titleBarRow.BorderBrush(Application::Current().Resources().Lookup(box_value(L"DividerStrokeColorDefaultBrush")).try_as<Brush>());
    StackPanel titleStack; titleStack.Orientation(Orientation::Horizontal); titleStack.Spacing(8); titleStack.VerticalAlignment(VerticalAlignment::Center);
    FontIcon titleIcon; titleIcon.Glyph(L"\uEA99"); titleIcon.FontSize(14);
    TextBlock titleMain; titleMain.Text(hstring(L"Git Clean \u2014 " + blitter::core::Paths::fileName(targetDir))); titleMain.FontWeight(Windows::UI::Text::FontWeights::SemiBold()); titleMain.FontSize(13); titleMain.VerticalAlignment(VerticalAlignment::Center);
    TextBlock titleSub; titleSub.Text(hstring(targetDir)); titleSub.FontSize(12); titleSub.Opacity(0.65); titleSub.VerticalAlignment(VerticalAlignment::Center);
    titleStack.Children().Append(titleIcon); titleStack.Children().Append(titleMain); titleStack.Children().Append(titleSub);
    titleBarRow.Children().Append(titleStack);
    Grid::SetRow(titleBarRow, 0);
    outerRoot.Children().Append(titleBarRow);
    cleanWin.SetTitleBar(titleBarRow);

    Grid root;
    root.Padding(ThicknessHelper::FromUniformLength(12));
    root.RowSpacing(8);
    Grid::SetRow(root, 1);
    outerRoot.Children().Append(root);

    RowDefinition r0; r0.Height(GridLength{1, GridUnitType::Auto}); // Options + Filter card
    RowDefinition r1; r1.Height(GridLength{1, GridUnitType::Auto}); // Action buttons toolbar
    RowDefinition r2; r2.Height(GridLength{1, GridUnitType::Star}); // Checkable preview ListView
    RowDefinition r3; r3.Height(GridLength{1, GridUnitType::Auto}); // Bottom status bar
    root.RowDefinitions().Append(r0);
    root.RowDefinitions().Append(r1);
    root.RowDefinitions().Append(r2);
    root.RowDefinitions().Append(r3);

    auto makeIconButton = [](const wchar_t* glyph, const wchar_t* label) {
        Button btn;
        StackPanel sp; sp.Orientation(Orientation::Horizontal); sp.Spacing(6);
        FontIcon ic; ic.Glyph(glyph); ic.FontSize(13);
        TextBlock tb; tb.Text(label);
        sp.Children().Append(ic); sp.Children().Append(tb);
        btn.Content(sp);
        return btn;
    };

    // Row 0: Options & Filter card
    Border optCard;
    optCard.Padding(ThicknessHelper::FromUniformLength(10));
    optCard.CornerRadius(CornerRadiusHelper::FromUniformRadius(6));
    optCard.BorderThickness(ThicknessHelper::FromUniformLength(1));
    optCard.BorderBrush(Application::Current().Resources().Lookup(box_value(L"DividerStrokeColorDefaultBrush")).try_as<Brush>());

    Grid optGrid;
    optGrid.RowSpacing(8);
    optGrid.ColumnSpacing(12);
    RowDefinition ogr0; ogr0.Height(GridLength{1, GridUnitType::Auto});
    RowDefinition ogr1; ogr1.Height(GridLength{1, GridUnitType::Auto});
    optGrid.RowDefinitions().Append(ogr0);
    optGrid.RowDefinitions().Append(ogr1);
    ColumnDefinition ogc0; ogc0.Width(GridLength{1, GridUnitType::Star});
    ColumnDefinition ogc1; ogc1.Width(GridLength{1, GridUnitType::Auto});
    optGrid.ColumnDefinitions().Append(ogc0);
    optGrid.ColumnDefinitions().Append(ogc1);

    StackPanel checksRow;
    checksRow.Orientation(Orientation::Horizontal);
    checksRow.Spacing(16);
    CheckBox dirsCheck; dirsCheck.Content(box_value(L"Untracked folders too (-d)")); dirsCheck.IsChecked(true);
    CheckBox ignoredCheck; ignoredCheck.Content(box_value(L"Ignored files too (-x)")); ignoredCheck.IsChecked(false);
    checksRow.Children().Append(dirsCheck);
    checksRow.Children().Append(ignoredCheck);
    Grid::SetRow(checksRow, 0); Grid::SetColumn(checksRow, 0); Grid::SetColumnSpan(checksRow, 2);

    TextBox filterBox;
    filterBox.PlaceholderText(L"Filter previewed items by path\u2026");
    Grid::SetRow(filterBox, 1); Grid::SetColumn(filterBox, 0);

    StackPanel selBtns;
    selBtns.Orientation(Orientation::Horizontal);
    selBtns.Spacing(6);
    Button checkAllBtn = makeIconButton(L"\uE73A", L"Check All");
    Button uncheckAllBtn = makeIconButton(L"\uE739", L"Uncheck All");
    Button refreshBtn = makeIconButton(L"\uE72C", L"Refresh");
    selBtns.Children().Append(checkAllBtn);
    selBtns.Children().Append(uncheckAllBtn);
    selBtns.Children().Append(refreshBtn);
    Grid::SetRow(selBtns, 1); Grid::SetColumn(selBtns, 1);

    optGrid.Children().Append(checksRow);
    optGrid.Children().Append(filterBox);
    optGrid.Children().Append(selBtns);
    optCard.Child(optGrid);
    Grid::SetRow(optCard, 0);
    root.Children().Append(optCard);

    // Row 1: Distinct Safe (Recycle Bin) vs Destructive (Delete Immediately) action bar
    StackPanel actionRow;
    actionRow.Orientation(Orientation::Horizontal);
    actionRow.Spacing(8);
    Button recycleBtn = makeIconButton(L"\uE74D", L"Move Checked to Recycle Bin");
    Button deleteNowBtn = makeIconButton(L"\uE711", L"Delete Checked Immediately\u2026");
    if (auto critBrush = Application::Current().Resources().TryLookup(box_value(L"SystemFillColorCriticalBrush")).try_as<Brush>()) {
        deleteNowBtn.BorderBrush(critBrush);
        deleteNowBtn.Foreground(critBrush);
    }
    actionRow.Children().Append(recycleBtn);
    actionRow.Children().Append(deleteNowBtn);
    Grid::SetRow(actionRow, 1);
    root.Children().Append(actionRow);

    // Row 2: Checkable Preview ListView
    ListView itemsList;
    itemsList.SelectionMode(ListViewSelectionMode::Single);
    Grid::SetRow(itemsList, 2);
    root.Children().Append(itemsList);

    // Row 3: Dedicated Bottom Status Bar
    Border statusBar;
    statusBar.Padding(ThicknessHelper::FromLengths(8, 5, 8, 5));
    statusBar.BorderThickness(ThicknessHelper::FromLengths(0, 1, 0, 0));
    statusBar.BorderBrush(Application::Current().Resources().Lookup(box_value(L"DividerStrokeColorDefaultBrush")).try_as<Brush>());
    TextBlock statusBarText;
    statusBarText.FontSize(12);
    statusBarText.Opacity(0.9);
    statusBar.Child(statusBarText);
    Grid::SetRow(statusBar, 3);
    root.Children().Append(statusBar);

    struct CleanItem {
        std::wstring fullPath;
        bool isDir = false;
        bool checked = true;
    };
    struct CleanState {
        std::vector<CleanItem> items;
        double fSize = 13.0;
        std::wstring fFamily = L"Segoe UI";
    };
    auto state = std::make_shared<CleanState>();
    state->fSize = fontSize_;
    state->fFamily = fontFamilyName_;

    auto updateStatus = [state, statusBarText, recycleBtn, deleteNowBtn, targetDir]() {
        std::size_t checkedCount = 0;
        for (const auto& it : state->items) { if (it.checked) ++checkedCount; }
        const bool anyChecked = (checkedCount > 0);
        recycleBtn.IsEnabled(anyChecked);
        deleteNowBtn.IsEnabled(anyChecked);
        statusBarText.Text(hstring(
            std::to_wstring(checkedCount) + L" of " + std::to_wstring(state->items.size()) +
            L" item(s) checked for removal   |   Folder: " + targetDir +
            L"   |   Ctrl+Mousewheel scales font"));
    };

    auto renderList = [state, itemsList, filterBox, updateStatus]() {
        itemsList.Items().Clear();
        const auto q = lowerStr(filterBox.Text().c_str());
        FontFamily ff{hstring(state->fFamily)};

        if (state->items.empty()) {
            TextBlock emptyTb;
            emptyTb.Text(L"Working copy is clean \u2014 no untracked items match the current options.");
            emptyTb.Opacity(0.65);
            emptyTb.FontSize(state->fSize);
            itemsList.Items().Append(emptyTb);
            updateStatus();
            return;
        }

        for (std::size_t i = 0; i < state->items.size(); ++i) {
            const auto& item = state->items[i];
            if (!q.empty() && lowerStr(item.fullPath).find(q) == std::wstring::npos) continue;

            Grid row;
            row.ColumnSpacing(8);
            row.Tag(box_value(static_cast<uint64_t>(i)));
            ColumnDefinition c0; c0.Width(GridLength{1, GridUnitType::Auto});
            ColumnDefinition c1; c1.Width(GridLength{20, GridUnitType::Pixel});
            ColumnDefinition c2; c2.Width(GridLength{1, GridUnitType::Star});
            row.ColumnDefinitions().Append(c0);
            row.ColumnDefinitions().Append(c1);
            row.ColumnDefinitions().Append(c2);

            CheckBox cb;
            cb.IsChecked(item.checked);
            cb.MinWidth(24);
            cb.Click([state, i, cb, updateStatus](auto&&, auto&&) {
                if (i < state->items.size()) {
                    state->items[i].checked = cb.IsChecked().Value();
                    updateStatus();
                }
            });
            Grid::SetColumn(cb, 0);

            FontIcon ic;
            ic.Glyph(item.isDir ? L"\uE8B7" : L"\uE8A5");
            ic.FontSize(state->fSize);
            ic.VerticalAlignment(VerticalAlignment::Center);
            Grid::SetColumn(ic, 1);

            TextBlock pathTb;
            pathTb.Text(hstring(item.fullPath));
            pathTb.FontFamily(ff);
            pathTb.FontSize(state->fSize);
            pathTb.VerticalAlignment(VerticalAlignment::Center);
            pathTb.TextTrimming(TextTrimming::CharacterEllipsis);
            Grid::SetColumn(pathTb, 2);

            row.Children().Append(cb);
            row.Children().Append(ic);
            row.Children().Append(pathTb);
            itemsList.Items().Append(row);
        }
        updateStatus();
    };

    auto dispatcher = DispatcherQueue();
    auto weakSelf = get_weak();

    auto reloadPreview = [repoRoot, targetDir, dirsCheck, ignoredCheck, state, statusBarText, renderList, dispatcher]() {
        const bool incDirs = dirsCheck.IsChecked().Value();
        const bool incIgnored = ignoredCheck.IsChecked().Value();
        statusBarText.Text(L"Scanning untracked files\u2026");
        std::thread([repoRoot, targetDir, incDirs, incIgnored, state, renderList, dispatcher]() {
            const auto paths = blitter::git::GitRepository::previewClean(repoRoot, targetDir, incDirs, incIgnored);
            std::vector<CleanItem> next;
            next.reserve(paths.size());
            for (const auto& p : paths) {
                const DWORD attrs = GetFileAttributesW(p.c_str());
                const bool isDir = (attrs != INVALID_FILE_ATTRIBUTES) && ((attrs & FILE_ATTRIBUTE_DIRECTORY) != 0);
                next.push_back({p, isDir, true});
            }
            dispatcher.TryEnqueue([state, next = std::move(next), renderList]() mutable {
                state->items = std::move(next);
                renderList();
            });
        }).detach();
    };

    dirsCheck.Click([reloadPreview](auto&&, auto&&) { reloadPreview(); });
    ignoredCheck.Click([reloadPreview](auto&&, auto&&) { reloadPreview(); });
    refreshBtn.Click([reloadPreview](auto&&, auto&&) { reloadPreview(); });
    filterBox.TextChanged([renderList](auto&&, auto&&) { renderList(); });

    checkAllBtn.Click([state, renderList](auto&&, auto&&) {
        for (auto& it : state->items) it.checked = true;
        renderList();
    });
    uncheckAllBtn.Click([state, renderList](auto&&, auto&&) {
        for (auto& it : state->items) it.checked = false;
        renderList();
    });

    auto executeCleanChecked = [state, root, statusBarText, reloadPreview, dispatcher, weakSelf](bool toRecycleBin) {
        std::vector<std::wstring> targets;
        for (const auto& it : state->items) { if (it.checked) targets.push_back(it.fullPath); }
        if (targets.empty()) return;

        auto runNow = [targets, toRecycleBin, statusBarText, reloadPreview, dispatcher, weakSelf]() {
            statusBarText.Text(toRecycleBin ? L"Moving checked items to Recycle Bin\u2026" : L"Deleting checked items immediately\u2026");
            std::thread([targets, toRecycleBin, reloadPreview, dispatcher, weakSelf]() {
                blitter::git::GitRepository::executeClean(targets, toRecycleBin);
                dispatcher.TryEnqueue([reloadPreview, weakSelf]() {
                    reloadPreview();
                    if (auto strong = weakSelf.get()) strong->reloadBothSides();
                });
            }).detach();
        };

        if (toRecycleBin) {
            runNow();
            return;
        }

        ContentDialog confirm;
        confirm.XamlRoot(root.XamlRoot());
        confirm.Title(box_value(L"Delete Immediately"));
        confirm.Content(box_value(hstring(L"Permanently delete " + std::to_wstring(targets.size()) + L" checked item(s)?\n\nThis bypasses the Recycle Bin and cannot be undone.")));
        confirm.PrimaryButtonText(L"Delete Immediately");
        confirm.CloseButtonText(L"Cancel");
        confirm.DefaultButton(ContentDialogButton::Close);
        confirm.ShowAsync().Completed([runNow](auto const& op, auto const& st) {
            if (st == Windows::Foundation::AsyncStatus::Completed && op.GetResults() == ContentDialogResult::Primary) {
                runNow();
            }
        });
    };

    recycleBtn.Click([executeCleanChecked](auto&&, auto&&) { executeCleanChecked(true); });
    deleteNowBtn.Click([executeCleanChecked](auto&&, auto&&) { executeCleanChecked(false); });

    itemsList.ContextRequested([itemsList, state](UIElement const& sender, ContextRequestedEventArgs const& args) {
        if (auto src = args.OriginalSource().try_as<DependencyObject>()) {
            DependencyObject cur = src;
            while (cur) {
                if (auto lvi = cur.try_as<ListViewItem>()) { lvi.IsSelected(true); break; }
                cur = VisualTreeHelper::GetParent(cur);
            }
        }
        auto sel = itemsList.SelectedItem().try_as<FrameworkElement>();
        if (!sel || !sel.Tag()) return;
        const auto idx = static_cast<std::size_t>(unbox_value_or<uint64_t>(sel.Tag(), state->items.size()));
        if (idx >= state->items.size()) return;
        const auto fullPath = state->items[idx].fullPath;

        MenuFlyout flyout;
        flyout.Items().Append(makeFlyoutItem(L"Reveal in Explorer", L"\uE838", [fullPath]() {
            const auto a = L"/select,\"" + fullPath + L"\"";
            ShellExecuteW(nullptr, L"open", L"explorer.exe", a.c_str(), nullptr, SW_SHOWNORMAL);
        }));
        flyout.Items().Append(makeFlyoutItem(L"Copy Path", L"\uE71B", [fullPath]() { copyTextToClipboard(fullPath); }));
        Windows::Foundation::Point pt{};
        if (args.TryGetPosition(sender, pt)) { FlyoutShowOptions opts; opts.Position(pt); flyout.ShowAt(sender, opts); }
        else if (auto fe = sender.try_as<FrameworkElement>()) { flyout.ShowAt(fe); }
        args.Handled(true);
    });

    root.PointerWheelChanged([state, renderList](auto&&, PointerRoutedEventArgs const& e) {
        if (isKeyDown(Windows::System::VirtualKey::Control)) {
            const auto delta = e.GetCurrentPoint(nullptr).Properties().MouseWheelDelta();
            const double next = std::clamp(state->fSize + (delta > 0 ? 1.0 : -1.0), 8.0, 26.0);
            if (next != state->fSize) { state->fSize = next; renderList(); }
            e.Handled(true);
        }
    });

    reloadPreview();
    cleanWin.Content(outerRoot);
    registerChildWindow(winKey, L"Git Clean \u2014 " + targetDir, cleanWin);
    cleanWin.Activate();
}


} // namespace winrt::BlitterApp::implementation
