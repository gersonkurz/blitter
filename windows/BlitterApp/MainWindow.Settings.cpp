#include "pch.h"
#include <winrt/Microsoft.UI.Xaml.Shapes.h>
#include "App.xaml.h"
#include "MainWindow.xaml.h"
#include "MainWindowHelpers.h"

#include "blitter/core/ContentSearch.hpp"
#include "blitter/core/DiffTools.hpp"
#include "blitter/core/FileOperations.hpp"
#include "blitter/core/GitProcess.hpp"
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
// Settings Dialog, Font Picker, Elevation & About
// ---------------------------------------------------------------------------

void MainWindow::OnSelectThemeClick(Windows::Foundation::IInspectable const&, RoutedEventArgs const&) {
    struct ThemeOption {
        std::wstring id;
        std::wstring title;
        std::wstring category; // L"System", L"Light", L"Dark"
        bool isDark = false;
        std::optional<blitter::model::Base16Scheme> scheme;
    };

    std::vector<ThemeOption> allOptions;
    allOptions.push_back({L"system", L"Use Windows setting", L"System", false, std::nullopt});
    allOptions.push_back({L"light", L"Windows Light", L"Light", false, std::nullopt});
    allOptions.push_back({L"dark", L"Windows Dark", L"Dark", true, std::nullopt});

    auto builtIn = blitter::model::ThemeCatalog::allBuiltIn();
    std::sort(builtIn.begin(), builtIn.end(), [](const auto& a, const auto& b) {
        if (a.isDark != b.isDark) return !a.isDark; // Light first, then Dark
        return lowerStr(a.title) < lowerStr(b.title);
    });
    for (const auto& s : builtIn) {
        allOptions.push_back({s.name, s.title, s.isDark ? L"Dark" : L"Light", s.isDark, s});
    }

    const std::wstring originalLight = workspace_.settings().theme.light;
    const std::wstring originalDark = workspace_.settings().theme.dark;
    const std::wstring originalId = lowerStr(originalDark.empty() ? L"system" : originalDark);

    StackPanel root;
    root.Spacing(10);
    root.MinWidth(520);

    // Filter row: All / Light / Dark + Search box
    Grid filterRow;
    filterRow.ColumnSpacing(8);
    ColumnDefinition fc0; fc0.Width(GridLength{1, GridUnitType::Auto});
    ColumnDefinition fc1; fc1.Width(GridLength{1, GridUnitType::Star});
    filterRow.ColumnDefinitions().Append(fc0);
    filterRow.ColumnDefinitions().Append(fc1);

    StackPanel modeBtns;
    modeBtns.Orientation(Orientation::Horizontal);
    modeBtns.Spacing(4);
    ToggleButton allBtn; allBtn.Content(box_value(L"All")); allBtn.IsChecked(true);
    ToggleButton lightBtn; lightBtn.Content(box_value(L"Light"));
    ToggleButton darkBtn; darkBtn.Content(box_value(L"Dark"));
    modeBtns.Children().Append(allBtn);
    modeBtns.Children().Append(lightBtn);
    modeBtns.Children().Append(darkBtn);
    Grid::SetColumn(modeBtns, 0);

    TextBox searchBox;
    searchBox.PlaceholderText(L"Filter themes\u2026");
    Grid::SetColumn(searchBox, 1);

    filterRow.Children().Append(modeBtns);
    filterRow.Children().Append(searchBox);
    root.Children().Append(filterRow);

    ListView themeList;
    themeList.Height(290);
    themeList.SelectionMode(ListViewSelectionMode::Single);
    root.Children().Append(themeList);

    // Live mini-preview card inside the dialog
    Border previewCard;
    previewCard.CornerRadius(CornerRadiusHelper::FromUniformRadius(6));
    previewCard.Padding(ThicknessHelper::FromUniformLength(10));
    previewCard.BorderThickness(ThicknessHelper::FromUniformLength(1));

    StackPanel previewStack;
    previewStack.Spacing(3);
    TextBlock previewHeading; previewHeading.FontWeight(Windows::UI::Text::FontWeights::SemiBold()); previewHeading.FontSize(12);
    TextBlock previewFolder; previewFolder.FontFamily(FontFamily(L"Consolas")); previewFolder.FontSize(12);
    TextBlock previewFile; previewFile.FontFamily(FontFamily(L"Consolas")); previewFile.FontSize(12);
    TextBlock previewGitClean; previewGitClean.FontFamily(FontFamily(L"Consolas")); previewGitClean.FontSize(12);
    TextBlock previewGitMod; previewGitMod.FontFamily(FontFamily(L"Consolas")); previewGitMod.FontSize(12);
    TextBlock previewGitAb; previewGitAb.FontFamily(FontFamily(L"Consolas")); previewGitAb.FontSize(12);
    previewStack.Children().Append(previewHeading);
    previewStack.Children().Append(previewFolder);
    previewStack.Children().Append(previewFile);
    previewStack.Children().Append(previewGitClean);
    previewStack.Children().Append(previewGitMod);
    previewStack.Children().Append(previewGitAb);
    previewCard.Child(previewStack);
    root.Children().Append(previewCard);

    auto visibleOptions = std::make_shared<std::vector<ThemeOption>>();
    auto currentMode = std::make_shared<std::wstring>(L"all");
    auto selectedId = std::make_shared<std::wstring>(originalId);
    auto populating = std::make_shared<bool>(false);

    ContentDialog dlg;
    dlg.XamlRoot(RootGrid().XamlRoot());
    dlg.Title(box_value(L"Select Theme (Live Preview)"));
    dlg.Content(root);
    dlg.PrimaryButtonText(L"Apply");
    dlg.CloseButtonText(L"Cancel");
    dlg.DefaultButton(ContentDialogButton::Primary);

    auto updatePreviewCard = [this, previewCard, previewHeading, previewFolder, previewFile, previewGitClean, previewGitMod, previewGitAb](const ThemeOption& opt) {
        previewHeading.Text(hstring(L"Preview: " + opt.title + L" (" + opt.category + L")"));
        previewFolder.Text(L"  [Folder]  Projects/");
        previewFile.Text(L"  [File]    README.md              4.2 KB");
        previewGitClean.Text(L"  [Git OK]  blitter-gemini/        Unchanged");
        previewGitMod.Text(L"  [Git Mod] MainWindow.xaml.cpp    Modified");
        previewGitAb.Text(L"  [Git Sync] repo-sync/            \u21912 \u21931");

        previewCard.Background(makeBrush(resolvedTheme_.background));
        previewCard.BorderBrush(makeBrush(resolvedTheme_.selection));
        previewHeading.Foreground(makeBrush(resolvedTheme_.text));
        previewFolder.Foreground(makeBrush(resolvedTheme_.folder));
        previewFile.Foreground(makeBrush(resolvedTheme_.text));
        previewGitClean.Foreground(makeBrush(resolvedTheme_.gitClean));
        previewGitMod.Foreground(makeBrush(resolvedTheme_.gitModified));
        previewGitAb.Foreground(makeBrush(resolvedTheme_.gitAheadBehind));
    };

    auto applyLive = [this, dlg, updatePreviewCard](const ThemeOption& opt) {
        auto s = workspace_.settings();
        s.theme.light = opt.id;
        s.theme.dark = opt.id;
        workspace_.setSettings(std::move(s));
        applyTheme();
        dlg.RequestedTheme(RootGrid().ActualTheme());
        updatePreviewCard(opt);
    };

    auto populateList = [allOptions, visibleOptions, currentMode, selectedId, populating, themeList, searchBox]() {
        *populating = true;
        themeList.Items().Clear();
        visibleOptions->clear();
        const std::wstring q = lowerStr(searchBox.Text().c_str());

        int matchIndex = -1;
        for (const auto& opt : allOptions) {
            if (*currentMode == L"light" && opt.category != L"Light") continue;
            if (*currentMode == L"dark" && opt.category != L"Dark") continue;
            if (!q.empty() && lowerStr(opt.title).find(q) == std::wstring::npos && lowerStr(opt.id).find(q) == std::wstring::npos) continue;

            const int idx = static_cast<int>(visibleOptions->size());
            visibleOptions->push_back(opt);

            Grid row;
            row.Padding(ThicknessHelper::FromLengths(4, 5, 4, 5));
            row.ColumnSpacing(8);
            ColumnDefinition c0; c0.Width(GridLength{1, GridUnitType::Star});
            ColumnDefinition c1; c1.Width(GridLength{1, GridUnitType::Auto});
            ColumnDefinition c2; c2.Width(GridLength{1, GridUnitType::Auto});
            row.ColumnDefinitions().Append(c0);
            row.ColumnDefinitions().Append(c1);
            row.ColumnDefinitions().Append(c2);

            TextBlock titleTb;
            titleTb.Text(hstring(opt.title));
            titleTb.VerticalAlignment(VerticalAlignment::Center);
            Grid::SetColumn(titleTb, 0);
            row.Children().Append(titleTb);

            Border badge;
            badge.CornerRadius(CornerRadiusHelper::FromUniformRadius(3));
            badge.Padding(ThicknessHelper::FromLengths(6, 1, 6, 1));
            badge.VerticalAlignment(VerticalAlignment::Center);
            badge.Opacity(0.75);
            TextBlock badgeTb;
            badgeTb.Text(hstring(opt.category));
            badgeTb.FontSize(11);
            badge.Child(badgeTb);
            Grid::SetColumn(badge, 1);
            row.Children().Append(badge);

            StackPanel swatches;
            swatches.Orientation(Orientation::Horizontal);
            swatches.Spacing(2);
            swatches.VerticalAlignment(VerticalAlignment::Center);
            if (opt.scheme.has_value()) {
                static constexpr int kSwatchIndices[] = {0x0, 0x1, 0x2, 0x5, 0x8, 0xB, 0xD, 0xE};
                for (int si : kSwatchIndices) {
                    Border chip;
                    chip.Width(14);
                    chip.Height(14);
                    chip.CornerRadius(CornerRadiusHelper::FromUniformRadius(2));
                    chip.Background(makeBrush(opt.scheme->base[static_cast<std::size_t>(si)]));
                    chip.BorderThickness(ThicknessHelper::FromUniformLength(0.5));
                    chip.BorderBrush(SolidColorBrush(Windows::UI::ColorHelper::FromArgb(90, 128, 128, 128)));
                    swatches.Children().Append(chip);
                }
            }
            Grid::SetColumn(swatches, 2);
            row.Children().Append(swatches);

            themeList.Items().Append(row);
            if (lowerStr(opt.id) == lowerStr(*selectedId)) matchIndex = idx;
        }
        if (matchIndex >= 0) {
            themeList.SelectedIndex(matchIndex);
            themeList.ScrollIntoView(themeList.Items().GetAt(static_cast<uint32_t>(matchIndex)));
        }
        *populating = false;
    };

    allBtn.Click([allBtn, lightBtn, darkBtn, currentMode, populateList](auto&&, auto&&) {
        allBtn.IsChecked(true); lightBtn.IsChecked(false); darkBtn.IsChecked(false);
        *currentMode = L"all";
        populateList();
    });
    lightBtn.Click([allBtn, lightBtn, darkBtn, currentMode, populateList](auto&&, auto&&) {
        allBtn.IsChecked(false); lightBtn.IsChecked(true); darkBtn.IsChecked(false);
        *currentMode = L"light";
        populateList();
    });
    darkBtn.Click([allBtn, lightBtn, darkBtn, currentMode, populateList](auto&&, auto&&) {
        allBtn.IsChecked(false); lightBtn.IsChecked(false); darkBtn.IsChecked(true);
        *currentMode = L"dark";
        populateList();
    });
    searchBox.TextChanged([populateList](auto&&, auto&&) { populateList(); });

    themeList.SelectionChanged([visibleOptions, selectedId, populating, themeList, applyLive](auto&&, auto&&) {
        if (*populating) return;
        const int idx = themeList.SelectedIndex();
        if (idx >= 0 && static_cast<std::size_t>(idx) < visibleOptions->size()) {
            const auto& opt = (*visibleOptions)[static_cast<std::size_t>(idx)];
            *selectedId = opt.id;
            applyLive(opt);
        }
    });

    populateList();
    for (const auto& opt : allOptions) {
        if (lowerStr(opt.id) == originalId) {
            updatePreviewCard(opt);
            break;
        }
    }

    auto weakSelf = get_weak();
    dlg.ShowAsync().Completed([weakSelf, originalLight, originalDark](auto const& op, auto const& status) {
        if (auto strong = weakSelf.get()) {
            if (status == Windows::Foundation::AsyncStatus::Completed && op.GetResults() == ContentDialogResult::Primary) {
                strong->saveWindowState();
            } else {
                auto s = strong->workspace_.settings();
                s.theme.light = originalLight;
                s.theme.dark = originalDark;
                strong->workspace_.setSettings(std::move(s));
                strong->applyTheme();
            }
        }
    });
}

void MainWindow::chooseFontDialog(bool fixedPitchOnly) {
    LOGFONTW lf{};
    const auto& currentName = fixedPitchOnly ? monoFontFamilyName_ : fontFamilyName_;
    wcsncpy_s(lf.lfFaceName, currentName.c_str(), _TRUNCATE);
    const UINT dpi = hwnd_ ? GetDpiForWindow(hwnd_) : 96;
    lf.lfHeight = -MulDiv(static_cast<int>(std::lround(fontSize_)), static_cast<int>(dpi), 72);

    CHOOSEFONTW cf{};
    cf.lStructSize = sizeof(cf);
    cf.hwndOwner = hwnd_;
    cf.lpLogFont = &lf;
    cf.Flags = CF_INITTOLOGFONTSTRUCT | CF_SCREENFONTS | CF_NOSCRIPTSEL | (fixedPitchOnly ? CF_FIXEDPITCHONLY : 0);

    if (ChooseFontW(&cf)) {
        if (fixedPitchOnly) {
            setMonoFontFamily(lf.lfFaceName);
        } else {
            setFontFamily(lf.lfFaceName);
            if (cf.iPointSize > 0) setFontSize(static_cast<double>(cf.iPointSize) / 10.0);
        }
        saveWindowState();
    }
}

void MainWindow::OnSettingsClick(Windows::Foundation::IInspectable const&, RoutedEventArgs const&) {
    openSettingsWindow(0);
}

void MainWindow::openSettingsWindow(int initialTab) {
    const std::wstring winKey = L"settings";
    if (focusChildWindowIfOpen(winKey)) return;

    struct SettingsSnapshot {
        double fontSize = 13.0;
        std::wstring fontFamily;
        std::wstring monoFontFamily;
        std::wstring rowSpacing;
        std::wstring themeLight;
        std::wstring themeDark;
        std::wstring dateFormat;
        std::wstring dragDrop;
        std::vector<std::wstring> favoriteFolders;
        bool confirmDelete = true;
        bool gitColors = true;
        bool editorFollowSelection = true;
        bool showHidden = false;
        bool showSizeCol = true;
        bool showModCol = true;
        bool showKindCol = true;
        bool showAttrCol = false;
        bool showGitCol = true;
    };

    auto captureSnapshot = [this]() -> SettingsSnapshot {
        SettingsSnapshot s;
        s.fontSize = fontSize_;
        s.fontFamily = fontFamilyName_;
        s.monoFontFamily = monoFontFamilyName_;
        s.rowSpacing = rowSpacing_;
        s.themeLight = workspace_.settings().theme.light;
        s.themeDark = workspace_.settings().theme.dark;
        s.dateFormat = workspace_.settings().files.dateFormat;
        s.dragDrop = workspace_.settings().files.dragDrop;
        s.favoriteFolders = workspace_.settings().favoriteFolders;
        s.confirmDelete = workspace_.settings().files.confirmDelete;
        s.gitColors = workspace_.settings().files.gitColors;
        s.editorFollowSelection = editorFollowSelection_;
        s.showHidden = workspace_.showsHiddenFiles();
        s.showSizeCol = showSizeCol_;
        s.showModCol = showModCol_;
        s.showKindCol = showKindCol_;
        s.showAttrCol = showAttrCol_;
        s.showGitCol = showGitCol_;
        return s;
    };

    auto baseline = std::make_shared<SettingsSnapshot>(captureSnapshot());
    auto draft = std::make_shared<SettingsSnapshot>(*baseline);
    auto dirty = std::make_shared<bool>(false);
    auto closingFromSave = std::make_shared<bool>(false);
    auto suppressEvents = std::make_shared<bool>(false);

    Microsoft::UI::Xaml::Window settingsWin;
    settingsWin.Title(L"Blitter Settings");
    settingsWin.SystemBackdrop(Microsoft::UI::Xaml::Media::MicaBackdrop{});
    settingsWin.ExtendsContentIntoTitleBar(true);

    const UINT dpi = hwnd_ ? GetDpiForWindow(hwnd_) : 96;
    const double scale = static_cast<double>(dpi) / 96.0;
    if (auto aw = settingsWin.AppWindow()) {
        applyAppIcon(aw);
        const int32_t w = static_cast<int32_t>(std::lround(880.0 * scale));
        const int32_t h = static_cast<int32_t>(std::lround(640.0 * scale));
        RECT pr{};
        if (hwnd_ && GetWindowRect(hwnd_, &pr)) {
            const int32_t cx = pr.left + ((pr.right - pr.left) - w) / 2;
            const int32_t cy = pr.top + ((pr.bottom - pr.top) - h) / 2;
            aw.MoveAndResize({cx, cy, w, h});
        } else {
            aw.Resize({w, h});
        }
    }

    auto cardBg = Application::Current().Resources().Lookup(box_value(L"CardBackgroundFillColorDefaultBrush")).try_as<Brush>();
    auto cardBorder = Application::Current().Resources().Lookup(box_value(L"CardStrokeColorDefaultBrush")).try_as<Brush>();
    auto dividerBrush = Application::Current().Resources().Lookup(box_value(L"DividerStrokeColorDefaultBrush")).try_as<Brush>();
    auto layerBg = Application::Current().Resources().Lookup(box_value(L"LayerFillColorDefaultBrush")).try_as<Brush>();

    // Root layout: Row 0 = Title bar, Row 1 = Sidebar | Content, Row 2 = Cancel / Apply / Save footer
    Grid outerRoot;
    RowDefinition or0; or0.Height(GridLength{40.0, GridUnitType::Pixel});
    RowDefinition or1; or1.Height(GridLength{1.0, GridUnitType::Star});
    RowDefinition or2; or2.Height(GridLength{0.0, GridUnitType::Auto});
    outerRoot.RowDefinitions().Append(or0);
    outerRoot.RowDefinitions().Append(or1);
    outerRoot.RowDefinitions().Append(or2);

    HWND settingsHwnd = nullptr;
    if (auto native = settingsWin.try_as<IWindowNative>()) {
        native->get_WindowHandle(&settingsHwnd);
    }

    // Custom Title Bar
    Grid titleBar;
    titleBar.Padding({14, 0, 140, 0});
    StackPanel titleStack;
    titleStack.Orientation(Orientation::Horizontal);
    titleStack.Spacing(8);
    titleStack.VerticalAlignment(VerticalAlignment::Center);
    FontIcon titleIcon; titleIcon.Glyph(L"\uE713"); titleIcon.FontSize(14);
    TextBlock titleText; titleText.Text(L"Blitter Settings"); titleText.FontSize(13);
    titleText.FontWeight(Windows::UI::Text::FontWeights::SemiBold());
    titleStack.Children().Append(titleIcon);
    titleStack.Children().Append(titleText);
    titleBar.Children().Append(titleStack);
    Grid::SetRow(titleBar, 0);
    outerRoot.Children().Append(titleBar);
    settingsWin.SetTitleBar(titleBar);

    // Body: Left sidebar (228px) + Right content pane
    Grid bodyGrid;
    ColumnDefinition bc0; bc0.Width(GridLength{228.0, GridUnitType::Pixel});
    ColumnDefinition bc1; bc1.Width(GridLength{1.0, GridUnitType::Star});
    bodyGrid.ColumnDefinitions().Append(bc0);
    bodyGrid.ColumnDefinitions().Append(bc1);
    Grid::SetRow(bodyGrid, 1);
    outerRoot.Children().Append(bodyGrid);

    // Left Sidebar
    Border sidebarBorder;
    sidebarBorder.Padding({12, 8, 12, 12});
    sidebarBorder.BorderThickness({0, 1, 1, 0});
    if (dividerBrush) sidebarBorder.BorderBrush(dividerBrush);
    if (layerBg) sidebarBorder.Background(layerBg);
    Grid::SetColumn(sidebarBorder, 0);

    Grid sidebarGrid;
    RowDefinition sr0; sr0.Height(GridLength{0.0, GridUnitType::Auto});
    RowDefinition sr1; sr1.Height(GridLength{1.0, GridUnitType::Star});
    sidebarGrid.RowDefinitions().Append(sr0);
    sidebarGrid.RowDefinitions().Append(sr1);
    sidebarGrid.RowSpacing(10);

    TextBox searchBox;
    searchBox.PlaceholderText(L"Search settings\u2026");
    Grid::SetRow(searchBox, 0);
    sidebarGrid.Children().Append(searchBox);

    struct CategoryDef {
        const wchar_t* title;
        const wchar_t* glyph;
    };
    const std::vector<CategoryDef> categories = {
        {L"General & Files", L"\uE8B7"},
        {L"Favorites",       L"\uE734"},
        {L"Appearance",      L"\uE790"},
        {L"Editor",          L"\uE70F"},
        {L"Tools & Diff",    L"\uE756"},
        {L"Git",             L"\uE895"},
    };

    ListView navList;
    navList.SelectionMode(ListViewSelectionMode::Single);
    for (const auto& cat : categories) {
        StackPanel row;
        row.Orientation(Orientation::Horizontal);
        row.Spacing(10);
        row.Padding({4, 6, 4, 6});
        FontIcon ic; ic.Glyph(cat.glyph); ic.FontSize(14); ic.VerticalAlignment(VerticalAlignment::Center);
        TextBlock lbl; lbl.Text(cat.title); lbl.FontSize(13); lbl.VerticalAlignment(VerticalAlignment::Center);
        row.Children().Append(ic);
        row.Children().Append(lbl);
        navList.Items().Append(row);
    }
    navList.SelectedIndex(std::clamp(initialTab, 0, static_cast<int>(categories.size()) - 1));
    Grid::SetRow(navList, 1);
    sidebarGrid.Children().Append(navList);
    sidebarBorder.Child(sidebarGrid);
    bodyGrid.Children().Append(sidebarBorder);

    // Right Content Area
    Border contentBorder;
    contentBorder.BorderThickness({0, 1, 0, 0});
    if (dividerBrush) contentBorder.BorderBrush(dividerBrush);
    Grid::SetColumn(contentBorder, 1);

    ScrollViewer contentScroll;
    contentScroll.Padding({24, 16, 24, 24});
    StackPanel contentStack;
    contentStack.Spacing(10);
    contentScroll.Content(contentStack);
    contentBorder.Child(contentScroll);
    bodyGrid.Children().Append(contentBorder);

    // Footer Bar: status on left, Cancel / Apply / Save on right
    Border footerBorder;
    footerBorder.Padding({18, 12, 18, 12});
    footerBorder.BorderThickness({0, 1, 0, 0});
    if (dividerBrush) footerBorder.BorderBrush(dividerBrush);
    if (layerBg) footerBorder.Background(layerBg);
    Grid::SetRow(footerBorder, 2);

    Grid footerGrid;
    ColumnDefinition fc0; fc0.Width(GridLength{1.0, GridUnitType::Star});
    ColumnDefinition fc1; fc1.Width(GridLength{0.0, GridUnitType::Auto});
    footerGrid.ColumnDefinitions().Append(fc0);
    footerGrid.ColumnDefinitions().Append(fc1);

    TextBlock statusText;
    statusText.Text(L"");
    statusText.FontSize(12);
    statusText.Opacity(0.75);
    statusText.VerticalAlignment(VerticalAlignment::Center);
    Grid::SetColumn(statusText, 0);

    StackPanel btnRow;
    btnRow.Orientation(Orientation::Horizontal);
    btnRow.Spacing(8);
    Grid::SetColumn(btnRow, 1);

    Button cancelBtn; cancelBtn.Content(box_value(L"Cancel")); cancelBtn.MinWidth(88);
    Button applyBtn; applyBtn.Content(box_value(L"Apply")); applyBtn.MinWidth(88); applyBtn.IsEnabled(false);
    Button saveBtn; saveBtn.Content(box_value(L"Save")); saveBtn.MinWidth(88);
    if (auto accentStyle = Application::Current().Resources().TryLookup(box_value(L"AccentButtonStyle")).try_as<Style>()) {
        saveBtn.Style(accentStyle);
    }
    btnRow.Children().Append(cancelBtn);
    btnRow.Children().Append(applyBtn);
    btnRow.Children().Append(saveBtn);

    footerGrid.Children().Append(statusText);
    footerGrid.Children().Append(btnRow);
    footerBorder.Child(footerGrid);
    outerRoot.Children().Append(footerBorder);

    // Helper: mark dirty
    auto markDirty = [dirty, applyBtn, statusText, suppressEvents]() {
        if (*suppressEvents) return;
        *dirty = true;
        applyBtn.IsEnabled(true);
        statusText.Text(L"Unsaved changes");
    };

    // Helper: apply a snapshot live to MainWindow (optionally persisting)
    auto weakSelf = get_weak();
    auto applySnapshotToMain = [weakSelf](const SettingsSnapshot& snap, bool persist) {
        auto strong = weakSelf.get();
        if (!strong) return;
        auto s = strong->workspace_.settings();
        s.files.confirmDelete = snap.confirmDelete;
        s.files.gitColors = snap.gitColors;
        s.files.dateFormat = snap.dateFormat;
        s.files.dragDrop = snap.dragDrop;
        s.files.rowSpacing = snap.rowSpacing;
        s.theme.light = snap.themeLight;
        s.theme.dark = snap.themeDark;
        s.editor.followSelection = snap.editorFollowSelection;
        strong->workspace_.setSettings(std::move(s));

        if (strong->editorFollowSelection_ != snap.editorFollowSelection) {
            strong->setEditorFollowSelection(snap.editorFollowSelection, false);
        }

        if (strong->workspace_.showsHiddenFiles() != snap.showHidden) {
            strong->workspace_.toggleHiddenFiles();
        }
        strong->dragCopies_ = (lowerStr(snap.dragDrop) == L"copy");
        strong->DragCopiesMenuItem().IsChecked(strong->dragCopies_);

        strong->showSizeCol_ = snap.showSizeCol;
        strong->showModCol_ = snap.showModCol;
        strong->showKindCol_ = snap.showKindCol;
        strong->showAttrCol_ = snap.showAttrCol;
        strong->showGitCol_ = snap.showGitCol;
        strong->applyColumnWidths();

        strong->setFontFamily(snap.fontFamily);
        strong->setMonoFontFamily(snap.monoFontFamily);
        strong->setFontSize(snap.fontSize);
        strong->setRowSpacing(snap.rowSpacing);
        if (strong->workspace_.settings().favoriteFolders != snap.favoriteFolders) {
            strong->setFavoriteFolders(snap.favoriteFolders, false);
        }
        strong->applyTheme();

        if (persist) {
            strong->saveWindowState();
            strong->reloadBothSides();
        }
    };

    // Card registry for tab switching & live cross-category search
    struct SettingCard {
        int categoryIndex = 0;
        std::wstring categoryName;
        std::wstring title;
        std::wstring description;
        std::wstring keywords;
        Border card{nullptr};
    };
    auto cards = std::make_shared<std::vector<SettingCard>>();

    auto addCard = [&](int catIdx, const wchar_t* title, const wchar_t* desc, const wchar_t* keywords, UIElement const& control) {
        Border b;
        b.CornerRadius({6, 6, 6, 6});
        b.Padding({14, 12, 14, 12});
        b.BorderThickness({1, 1, 1, 1});
        if (cardBg) b.Background(cardBg);
        if (cardBorder) b.BorderBrush(cardBorder);

        Grid g;
        g.ColumnSpacing(16);
        ColumnDefinition gc0; gc0.Width(GridLength{1.0, GridUnitType::Star});
        ColumnDefinition gc1; gc1.Width(GridLength{0.0, GridUnitType::Auto});
        g.ColumnDefinitions().Append(gc0);
        g.ColumnDefinitions().Append(gc1);

        StackPanel textCol;
        textCol.Spacing(2);
        textCol.VerticalAlignment(VerticalAlignment::Center);
        TextBlock t; t.Text(title); t.FontSize(13.5); t.FontWeight(Windows::UI::Text::FontWeights::SemiBold());
        TextBlock d; d.Text(desc); d.FontSize(12); d.Opacity(0.75); d.TextWrapping(TextWrapping::Wrap);
        textCol.Children().Append(t);
        textCol.Children().Append(d);
        Grid::SetColumn(textCol, 0);

        if (auto fe = control.try_as<FrameworkElement>()) {
            fe.VerticalAlignment(VerticalAlignment::Center);
        }
        Grid::SetColumn(control.as<FrameworkElement>(), 1);

        g.Children().Append(textCol);
        g.Children().Append(control);
        b.Child(g);

        SettingCard sc;
        sc.categoryIndex = catIdx;
        sc.categoryName = categories[static_cast<std::size_t>(catIdx)].title;
        sc.title = title;
        sc.description = desc;
        sc.keywords = keywords;
        sc.card = b;
        cards->push_back(std::move(sc));
    };

    auto themeListRef = std::make_shared<ListView>(nullptr);
    auto favListRef = std::make_shared<ListView>(nullptr);

    auto syncSettingsWindowTheme = [weakSelf, settingsWin, settingsHwnd, outerRoot, sidebarBorder, contentBorder, footerBorder, cards, themeListRef, favListRef]() {
        auto strong = weakSelf.get();
        if (!strong) return;
        const auto targetTheme = strong->RootGrid().ActualTheme();
        const bool isDark = (targetTheme == ElementTheme::Dark);

        auto freshCardBg = Application::Current().Resources().TryLookup(box_value(L"CardBackgroundFillColorDefaultBrush")).try_as<Brush>();
        auto freshCardBorder = Application::Current().Resources().TryLookup(box_value(L"CardStrokeColorDefaultBrush")).try_as<Brush>();
        auto freshDivider = Application::Current().Resources().TryLookup(box_value(L"DividerStrokeColorDefaultBrush")).try_as<Brush>();
        auto freshLayerBg = Application::Current().Resources().TryLookup(box_value(L"LayerFillColorDefaultBrush")).try_as<Brush>();

        if (!strong->resolvedTheme_.isSystem) {
            outerRoot.Background(makeBrush(strong->resolvedTheme_.background));
        } else {
            outerRoot.ClearValue(Panel::BackgroundProperty());
        }

        // Flip through opposite theme so WinUI re-resolves all control ThemeResources immediately
        outerRoot.RequestedTheme(isDark ? ElementTheme::Light : ElementTheme::Dark);
        outerRoot.RequestedTheme(targetTheme);

        if (freshDivider) {
            sidebarBorder.BorderBrush(freshDivider);
            contentBorder.BorderBrush(freshDivider);
            footerBorder.BorderBrush(freshDivider);
        }
        if (freshLayerBg) {
            sidebarBorder.Background(freshLayerBg);
            footerBorder.Background(freshLayerBg);
        }
        for (const auto& sc : *cards) {
            if (sc.card) {
                if (freshCardBg) sc.card.Background(freshCardBg);
                if (freshCardBorder) sc.card.BorderBrush(freshCardBorder);
            }
        }
        if (*themeListRef && freshCardBorder) (*themeListRef).BorderBrush(freshCardBorder);
        if (*favListRef && freshCardBorder) (*favListRef).BorderBrush(freshCardBorder);

        // Update DWM dark mode + titlebar caption buttons + Mica backdrop
        if (settingsHwnd) {
            const BOOL darkFlag = isDark ? TRUE : FALSE;
            DwmSetWindowAttribute(settingsHwnd, DWMWA_USE_IMMERSIVE_DARK_MODE, &darkFlag, sizeof(darkFlag));
        }
        if (auto aw = settingsWin.AppWindow()) {
            Windows::UI::Color textCol = isDark
                ? Windows::UI::ColorHelper::FromArgb(255, 240, 240, 240)
                : Windows::UI::ColorHelper::FromArgb(255, 28, 28, 28);
            Windows::UI::Color pageCol = isDark
                ? Windows::UI::ColorHelper::FromArgb(255, 32, 32, 32)
                : Windows::UI::ColorHelper::FromArgb(255, 243, 243, 243);
            if (!strong->resolvedTheme_.isSystem) {
                textCol = Windows::UI::ColorHelper::FromArgb(255, strong->resolvedTheme_.text.r, strong->resolvedTheme_.text.g, strong->resolvedTheme_.text.b);
                pageCol = Windows::UI::ColorHelper::FromArgb(255, strong->resolvedTheme_.background.r, strong->resolvedTheme_.background.g, strong->resolvedTheme_.background.b);
            }
            auto mix = [&](int percent) {
                auto ch = [percent](uint8_t a, uint8_t b) {
                    return static_cast<uint8_t>((a * (100 - percent) + b * percent) / 100);
                };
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
        settingsWin.SystemBackdrop(nullptr);
        settingsWin.SystemBackdrop(Microsoft::UI::Xaml::Media::MicaBackdrop{});
    };

    // ---- Tab 0: General & Files ----
    ComboBox spacingCombo;
    spacingCombo.MinWidth(180);
    spacingCombo.Items().Append(box_value(L"Low (Compact)"));
    spacingCombo.Items().Append(box_value(L"Medium (Default)"));
    spacingCombo.Items().Append(box_value(L"High (Comfortable)"));
    spacingCombo.SelectedIndex(draft->rowSpacing == L"low" ? 0 : (draft->rowSpacing == L"high" ? 2 : 1));
    spacingCombo.SelectionChanged([draft, spacingCombo, markDirty, weakSelf, suppressEvents](auto&&, auto&&) {
        if (*suppressEvents) return;
        const int idx = spacingCombo.SelectedIndex();
        draft->rowSpacing = (idx == 0) ? L"low" : (idx == 2 ? L"high" : L"medium");
        if (auto s = weakSelf.get()) s->setRowSpacing(draft->rowSpacing);
        markDirty();
    });
    addCard(0, L"Vertical Row Spacing", L"Controls row height and padding in both file lists and folder trees.", L"density height compact padding rows", spacingCombo);

    ToggleSwitch hiddenToggle;
    hiddenToggle.OnContent(box_value(L"Shown"));
    hiddenToggle.OffContent(box_value(L"Hidden"));
    hiddenToggle.IsOn(draft->showHidden);
    hiddenToggle.Toggled([draft, hiddenToggle, markDirty, weakSelf, suppressEvents](auto&&, auto&&) {
        if (*suppressEvents) return;
        draft->showHidden = hiddenToggle.IsOn();
        if (auto s = weakSelf.get(); s && s->workspace_.showsHiddenFiles() != draft->showHidden) {
            s->workspace_.toggleHiddenFiles();
        }
        markDirty();
    });
    addCard(0, L"Show Hidden Files", L"Display hidden files, dotfiles, and system items in both panes.", L"dotfiles hidden files visibility", hiddenToggle);

    ToggleSwitch confirmDelToggle;
    confirmDelToggle.OnContent(box_value(L"Ask"));
    confirmDelToggle.OffContent(box_value(L"Direct"));
    confirmDelToggle.IsOn(draft->confirmDelete);
    confirmDelToggle.Toggled([draft, confirmDelToggle, markDirty, suppressEvents](auto&&, auto&&) {
        if (*suppressEvents) return;
        draft->confirmDelete = confirmDelToggle.IsOn();
        markDirty();
    });
    addCard(0, L"Confirm Delete Immediately", L"Prompt for confirmation before permanently deleting items (Shift+Del).", L"delete trash recycle safety confirm", confirmDelToggle);

    ComboBox dragCombo;
    dragCombo.MinWidth(180);
    dragCombo.Items().Append(box_value(L"Move"));
    dragCombo.Items().Append(box_value(L"Copy"));
    dragCombo.SelectedIndex(lowerStr(draft->dragDrop) == L"copy" ? 1 : 0);
    dragCombo.SelectionChanged([draft, dragCombo, markDirty, suppressEvents](auto&&, auto&&) {
        if (*suppressEvents) return;
        draft->dragDrop = (dragCombo.SelectedIndex() == 1) ? L"copy" : L"move";
        markDirty();
    });
    addCard(0, L"Default Drag & Drop Action", L"Choose whether dragging items between panes moves or copies by default.", L"drag drop copy move mouse", dragCombo);

    StackPanel colsPanel;
    colsPanel.Orientation(Orientation::Horizontal);
    colsPanel.Spacing(10);
    auto makeColCheck = [&](const wchar_t* label, bool initial, std::function<void(bool)> onToggle) {
        CheckBox cb;
        cb.Content(box_value(label));
        cb.MinWidth(0);
        cb.IsChecked(initial);
        cb.Click([cb, onToggle = std::move(onToggle), markDirty, suppressEvents](auto&&, auto&&) {
            if (*suppressEvents) return;
            onToggle(cb.IsChecked().Value());
            markDirty();
        });
        colsPanel.Children().Append(cb);
    };
    makeColCheck(L"Size", draft->showSizeCol, [draft, weakSelf](bool v) { draft->showSizeCol = v; if (auto s = weakSelf.get()) { s->showSizeCol_ = v; s->applyColumnWidths(); } });
    makeColCheck(L"Modified", draft->showModCol, [draft, weakSelf](bool v) { draft->showModCol = v; if (auto s = weakSelf.get()) { s->showModCol_ = v; s->applyColumnWidths(); } });
    makeColCheck(L"Kind", draft->showKindCol, [draft, weakSelf](bool v) { draft->showKindCol = v; if (auto s = weakSelf.get()) { s->showKindCol_ = v; s->applyColumnWidths(); } });
    makeColCheck(L"Attr", draft->showAttrCol, [draft, weakSelf](bool v) { draft->showAttrCol = v; if (auto s = weakSelf.get()) { s->showAttrCol_ = v; s->applyColumnWidths(); } });
    makeColCheck(L"Git", draft->showGitCol, [draft, weakSelf](bool v) { draft->showGitCol = v; if (auto s = weakSelf.get()) { s->showGitCol_ = v; s->applyColumnWidths(); } });
    addCard(0, L"Visible Columns", L"Toggle detail columns shown in the left and right file lists.", L"columns size modified kind attributes git", colsPanel);

    TextBox dateFormatBox;
    dateFormatBox.Width(180);
    dateFormatBox.Text(hstring(draft->dateFormat));
    dateFormatBox.TextChanged([draft, dateFormatBox, markDirty, suppressEvents](auto&&, auto&&) {
        if (*suppressEvents) return;
        draft->dateFormat = dateFormatBox.Text().c_str();
        markDirty();
    });
    addCard(0, L"Date Format", L"Format pattern for modified timestamps (e.g. dd.MM.yyyy HH:mm).", L"date time timestamp modified format", dateFormatBox);

    // ---- Tab 1: Favorites ----
    {
        Border favCard;
        favCard.CornerRadius({6, 6, 6, 6});
        favCard.Padding({14, 12, 14, 12});
        favCard.BorderThickness({1, 1, 1, 1});
        if (cardBg) favCard.Background(cardBg);
        if (cardBorder) favCard.BorderBrush(cardBorder);

        StackPanel favLayout;
        favLayout.Spacing(10);

        TextBlock favHdr; favHdr.Text(L"Favorite Folders"); favHdr.FontSize(13.5); favHdr.FontWeight(Windows::UI::Text::FontWeights::SemiBold());
        TextBlock favSub; favSub.Text(L"Favorites appear at the top of both folder trees and in every path dropdown. Reorder, add, or remove folders below.");
        favSub.FontSize(12); favSub.Opacity(0.75); favSub.TextWrapping(TextWrapping::Wrap);
        favLayout.Children().Append(favHdr);
        favLayout.Children().Append(favSub);

        ListView favList;
        *favListRef = favList;
        favList.Height(220);
        favList.SelectionMode(ListViewSelectionMode::Single);
        favList.BorderThickness({1, 1, 1, 1});
        if (cardBorder) favList.BorderBrush(cardBorder);
        favList.CornerRadius({4, 4, 4, 4});

        auto rebuildFavList = [draft, favList](int selectIdx = -1) {
            favList.Items().Clear();
            for (const auto& f : draft->favoriteFolders) {
                const auto parsed = parseFavoriteEntry(f);
                StackPanel row;
                row.Orientation(Orientation::Horizontal);
                row.Spacing(8);
                row.Padding({4, 2, 4, 2});
                FontIcon ic; ic.Glyph(L"\uE735"); ic.FontSize(12); ic.VerticalAlignment(VerticalAlignment::Center);
                TextBlock title; title.Text(hstring(parsed.name));
                title.FontWeight(Windows::UI::Text::FontWeights::SemiBold()); title.VerticalAlignment(VerticalAlignment::Center);
                TextBlock pathTxt; pathTxt.Text(hstring(parsed.path)); pathTxt.Opacity(0.7); pathTxt.FontSize(11.5); pathTxt.VerticalAlignment(VerticalAlignment::Center);
                row.Children().Append(ic);
                row.Children().Append(title);
                row.Children().Append(pathTxt);
                favList.Items().Append(row);
            }
            if (selectIdx >= 0 && selectIdx < static_cast<int>(draft->favoriteFolders.size())) {
                favList.SelectedIndex(selectIdx);
            }
        };
        rebuildFavList();
        favLayout.Children().Append(favList);

        // Quick add bar: Add Left / Add Right / Move Up / Move Down / Remove
        StackPanel actionRow;
        actionRow.Orientation(Orientation::Horizontal);
        actionRow.Spacing(6);

        auto addFavoritePath = [draft, rebuildFavList, markDirty](const std::wstring& customName, const std::wstring& rawPath) {
            const auto norm = blitter::core::Paths::normalize(rawPath);
            if (norm.empty()) return;
            const auto normLow = lowerStr(norm);
            for (std::size_t i = 0; i < draft->favoriteFolders.size(); ++i) {
                if (lowerStr(parseFavoriteEntry(draft->favoriteFolders[i]).path) == normLow) {
                    if (!customName.empty()) {
                        draft->favoriteFolders[i] = formatFavoriteEntry(customName, norm);
                        rebuildFavList(static_cast<int>(i));
                        markDirty();
                    }
                    return;
                }
            }
            draft->favoriteFolders.push_back(formatFavoriteEntry(customName, norm));
            rebuildFavList(static_cast<int>(draft->favoriteFolders.size()) - 1);
            markDirty();
        };

        Button addLeftBtn; addLeftBtn.Content(box_value(L"+ Current Left"));
        addLeftBtn.Click([weakSelf, addFavoritePath](auto&&, auto&&) {
            if (auto s = weakSelf.get()) addFavoritePath(L"", s->workspace_.state(blitter::model::Side::Left).location);
        });
        Button addRightBtn; addRightBtn.Content(box_value(L"+ Current Right"));
        addRightBtn.Click([weakSelf, addFavoritePath](auto&&, auto&&) {
            if (auto s = weakSelf.get()) addFavoritePath(L"", s->workspace_.state(blitter::model::Side::Right).location);
        });
        Button upBtn; upBtn.Content(box_value(L"Move Up"));
        upBtn.Click([draft, favList, rebuildFavList, markDirty](auto&&, auto&&) {
            const int idx = favList.SelectedIndex();
            if (idx <= 0 || idx >= static_cast<int>(draft->favoriteFolders.size())) return;
            std::swap(draft->favoriteFolders[static_cast<std::size_t>(idx)], draft->favoriteFolders[static_cast<std::size_t>(idx - 1)]);
            rebuildFavList(idx - 1);
            markDirty();
        });
        Button downBtn; downBtn.Content(box_value(L"Move Down"));
        downBtn.Click([draft, favList, rebuildFavList, markDirty](auto&&, auto&&) {
            const int idx = favList.SelectedIndex();
            if (idx < 0 || idx + 1 >= static_cast<int>(draft->favoriteFolders.size())) return;
            std::swap(draft->favoriteFolders[static_cast<std::size_t>(idx)], draft->favoriteFolders[static_cast<std::size_t>(idx + 1)]);
            rebuildFavList(idx + 1);
            markDirty();
        });
        Button removeBtn; removeBtn.Content(box_value(L"Remove"));
        removeBtn.Click([draft, favList, rebuildFavList, markDirty](auto&&, auto&&) {
            const int idx = favList.SelectedIndex();
            if (idx < 0 || idx >= static_cast<int>(draft->favoriteFolders.size())) return;
            draft->favoriteFolders.erase(draft->favoriteFolders.begin() + idx);
            rebuildFavList(std::min(idx, static_cast<int>(draft->favoriteFolders.size()) - 1));
            markDirty();
        });
        actionRow.Children().Append(addLeftBtn);
        actionRow.Children().Append(addRightBtn);
        actionRow.Children().Append(upBtn);
        actionRow.Children().Append(downBtn);
        actionRow.Children().Append(removeBtn);
        favLayout.Children().Append(actionRow);

        // Edit selected favorite or add a new one with custom Name + Path
        Grid editGrid;
        editGrid.ColumnSpacing(8);
        ColumnDefinition ec0; ec0.Width(GridLength{170.0, GridUnitType::Pixel});
        ColumnDefinition ec1; ec1.Width(GridLength{1.0, GridUnitType::Star});
        ColumnDefinition ec2; ec2.Width(GridLength{0.0, GridUnitType::Auto});
        ColumnDefinition ec3; ec3.Width(GridLength{0.0, GridUnitType::Auto});
        editGrid.ColumnDefinitions().Append(ec0);
        editGrid.ColumnDefinitions().Append(ec1);
        editGrid.ColumnDefinitions().Append(ec2);
        editGrid.ColumnDefinitions().Append(ec3);

        TextBox nameBox;
        nameBox.Header(box_value(L"Display Name"));
        nameBox.PlaceholderText(L"Auto from folder");
        Grid::SetColumn(nameBox, 0);

        TextBox pathBox;
        pathBox.Header(box_value(L"Folder Path"));
        pathBox.PlaceholderText(L"e.g. C:\\Projects");
        Grid::SetColumn(pathBox, 1);

        Button updateBtn;
        updateBtn.Content(box_value(L"Update"));
        updateBtn.VerticalAlignment(VerticalAlignment::Bottom);
        updateBtn.IsEnabled(false);
        Grid::SetColumn(updateBtn, 2);

        Button addCustomBtn;
        addCustomBtn.Content(box_value(L"Add New"));
        addCustomBtn.VerticalAlignment(VerticalAlignment::Bottom);
        Grid::SetColumn(addCustomBtn, 3);

        favList.SelectionChanged([draft, favList, nameBox, pathBox, updateBtn](auto&&, auto&&) {
            const int idx = favList.SelectedIndex();
            if (idx >= 0 && idx < static_cast<int>(draft->favoriteFolders.size())) {
                const auto parsed = parseFavoriteEntry(draft->favoriteFolders[static_cast<std::size_t>(idx)]);
                nameBox.Text(hstring(parsed.name));
                pathBox.Text(hstring(parsed.path));
                updateBtn.IsEnabled(true);
            } else {
                updateBtn.IsEnabled(false);
            }
        });

        updateBtn.Click([draft, favList, nameBox, pathBox, rebuildFavList, markDirty](auto&&, auto&&) {
            const int idx = favList.SelectedIndex();
            if (idx < 0 || idx >= static_cast<int>(draft->favoriteFolders.size())) return;
            const auto formatted = formatFavoriteEntry(nameBox.Text().c_str(), pathBox.Text().c_str());
            if (formatted.empty()) return;
            draft->favoriteFolders[static_cast<std::size_t>(idx)] = formatted;
            rebuildFavList(idx);
            markDirty();
        });

        addCustomBtn.Click([nameBox, pathBox, addFavoritePath](auto&&, auto&&) {
            addFavoritePath(nameBox.Text().c_str(), pathBox.Text().c_str());
            nameBox.Text(L"");
            pathBox.Text(L"");
        });

        editGrid.Children().Append(nameBox);
        editGrid.Children().Append(pathBox);
        editGrid.Children().Append(updateBtn);
        editGrid.Children().Append(addCustomBtn);
        favLayout.Children().Append(editGrid);

        favCard.Child(favLayout);
        SettingCard sc;
        sc.categoryIndex = 1;
        sc.categoryName = categories[1].title;
        sc.title = L"Favorite Folders";
        sc.description = L"Manage favorite folders shown in folder trees and path dropdowns.";
        sc.keywords = L"favorites bookmarks folders star pin reorder";
        sc.card = favCard;
        cards->push_back(std::move(sc));
    }

    // ---- Tab 2: Appearance ----
    StackPanel uiFontCtrl;
    uiFontCtrl.Orientation(Orientation::Horizontal);
    uiFontCtrl.Spacing(8);
    TextBlock uiFontVal; uiFontVal.Text(hstring(draft->fontFamily)); uiFontVal.Opacity(0.85); uiFontVal.VerticalAlignment(VerticalAlignment::Center);
    Button chooseUiFontBtn; chooseUiFontBtn.Content(box_value(L"Choose\u2026"));
    chooseUiFontBtn.Click([this, draft, uiFontVal, markDirty](auto&&, auto&&) {
        chooseFontDialog(false);
        draft->fontFamily = fontFamilyName_;
        draft->fontSize = fontSize_;
        uiFontVal.Text(hstring(draft->fontFamily));
        markDirty();
    });
    uiFontCtrl.Children().Append(uiFontVal);
    uiFontCtrl.Children().Append(chooseUiFontBtn);
    addCard(2, L"Normal UI Font", L"Font family used for file names, folder trees, and chrome.", L"font typeface ui normal family", uiFontCtrl);

    StackPanel monoFontCtrl;
    monoFontCtrl.Orientation(Orientation::Horizontal);
    monoFontCtrl.Spacing(8);
    TextBlock monoFontVal; monoFontVal.Text(hstring(draft->monoFontFamily)); monoFontVal.Opacity(0.85); monoFontVal.VerticalAlignment(VerticalAlignment::Center);
    Button chooseMonoFontBtn; chooseMonoFontBtn.Content(box_value(L"Choose\u2026"));
    chooseMonoFontBtn.Click([this, draft, monoFontVal, markDirty](auto&&, auto&&) {
        chooseFontDialog(true);
        draft->monoFontFamily = monoFontFamilyName_;
        monoFontVal.Text(hstring(draft->monoFontFamily));
        markDirty();
    });
    monoFontCtrl.Children().Append(monoFontVal);
    monoFontCtrl.Children().Append(chooseMonoFontBtn);
    addCard(2, L"Fixed-Width Font", L"Monospace font used for file sizes, dates, paths, and the integrated editor.", L"font monospace fixed width consolas editor", monoFontCtrl);

    StackPanel fontSizeCtrl;
    fontSizeCtrl.Orientation(Orientation::Horizontal);
    fontSizeCtrl.Spacing(10);
    TextBlock fontSizeLbl; fontSizeLbl.Text(hstring(std::to_wstring(static_cast<int>(std::lround(draft->fontSize))) + L" pt"));
    fontSizeLbl.MinWidth(38); fontSizeLbl.VerticalAlignment(VerticalAlignment::Center);
    Slider fontSizeSlider;
    fontSizeSlider.Width(160);
    fontSizeSlider.Minimum(8.0); fontSizeSlider.Maximum(28.0); fontSizeSlider.StepFrequency(1.0);
    fontSizeSlider.Value(draft->fontSize);
    fontSizeSlider.ValueChanged([draft, fontSizeLbl, markDirty, weakSelf, suppressEvents](auto&&, RangeBaseValueChangedEventArgs const& e) {
        if (*suppressEvents) return;
        draft->fontSize = e.NewValue();
        fontSizeLbl.Text(hstring(std::to_wstring(static_cast<int>(std::lround(draft->fontSize))) + L" pt"));
        if (auto s = weakSelf.get()) s->setFontSize(draft->fontSize);
        markDirty();
    });
    fontSizeCtrl.Children().Append(fontSizeSlider);
    fontSizeCtrl.Children().Append(fontSizeLbl);
    addCard(2, L"Font Size", L"Adjust list, tree, and editor font size (also Ctrl+Mousewheel).", L"font size zoom scale pt", fontSizeCtrl);

    // Rich visual Color Scheme picker (All/Light/Dark filter, search, Base16 swatches, live mini-preview)
    {
        struct ThemeOpt {
            std::wstring id;
            std::wstring title;
            std::wstring category;
            std::optional<blitter::model::Base16Scheme> scheme;
        };
        auto allOpts = std::make_shared<std::vector<ThemeOpt>>();
        allOpts->push_back({L"system", L"Use Windows setting", L"System", std::nullopt});
        allOpts->push_back({L"light", L"Windows Light", L"Light", std::nullopt});
        allOpts->push_back({L"dark", L"Windows Dark", L"Dark", std::nullopt});
        auto builtInThemes = blitter::model::ThemeCatalog::allBuiltIn();
        std::sort(builtInThemes.begin(), builtInThemes.end(), [](const auto& a, const auto& b) {
            if (a.isDark != b.isDark) return !a.isDark;
            return lowerStr(a.title) < lowerStr(b.title);
        });
        for (const auto& t : builtInThemes) {
            allOpts->push_back({t.name, t.title, t.isDark ? L"Dark" : L"Light", t});
        }

        Border themeCard;
        themeCard.CornerRadius({6, 6, 6, 6});
        themeCard.Padding({14, 12, 14, 12});
        themeCard.BorderThickness({1, 1, 1, 1});
        if (cardBg) themeCard.Background(cardBg);
        if (cardBorder) themeCard.BorderBrush(cardBorder);

        StackPanel themeLayout;
        themeLayout.Spacing(10);

        TextBlock thTitle; thTitle.Text(L"Color Scheme (Live Preview)"); thTitle.FontSize(13.5); thTitle.FontWeight(Windows::UI::Text::FontWeights::SemiBold());
        TextBlock thSub; thSub.Text(L"Base16 / Base24 color palette synced across file lists, chrome, and Scintilla. Click any theme to preview live.");
        thSub.FontSize(12); thSub.Opacity(0.75); thSub.TextWrapping(TextWrapping::Wrap);
        themeLayout.Children().Append(thTitle);
        themeLayout.Children().Append(thSub);

        Grid filterRow;
        filterRow.ColumnSpacing(8);
        ColumnDefinition tfc0; tfc0.Width(GridLength{0.0, GridUnitType::Auto});
        ColumnDefinition tfc1; tfc1.Width(GridLength{1.0, GridUnitType::Star});
        filterRow.ColumnDefinitions().Append(tfc0);
        filterRow.ColumnDefinitions().Append(tfc1);

        StackPanel modeBtns;
        modeBtns.Orientation(Orientation::Horizontal);
        modeBtns.Spacing(4);
        ToggleButton allBtn; allBtn.Content(box_value(L"All")); allBtn.IsChecked(true);
        ToggleButton lightBtn; lightBtn.Content(box_value(L"Light"));
        ToggleButton darkBtn; darkBtn.Content(box_value(L"Dark"));
        modeBtns.Children().Append(allBtn);
        modeBtns.Children().Append(lightBtn);
        modeBtns.Children().Append(darkBtn);
        Grid::SetColumn(modeBtns, 0);

        TextBox themeSearchBox;
        themeSearchBox.PlaceholderText(L"Filter themes\u2026");
        Grid::SetColumn(themeSearchBox, 1);
        filterRow.Children().Append(modeBtns);
        filterRow.Children().Append(themeSearchBox);
        themeLayout.Children().Append(filterRow);

        ListView themeList;
        *themeListRef = themeList;
        themeList.Height(220);
        themeList.SelectionMode(ListViewSelectionMode::Single);
        themeList.BorderThickness({1, 1, 1, 1});
        if (cardBorder) themeList.BorderBrush(cardBorder);
        themeList.CornerRadius({4, 4, 4, 4});
        themeLayout.Children().Append(themeList);

        // Live mini-preview card
        Border previewCard;
        previewCard.CornerRadius({6, 6, 6, 6});
        previewCard.Padding({10, 10, 10, 10});
        previewCard.BorderThickness({1, 1, 1, 1});
        StackPanel previewStack;
        previewStack.Spacing(2);
        TextBlock previewHeading; previewHeading.FontWeight(Windows::UI::Text::FontWeights::SemiBold()); previewHeading.FontSize(12);
        TextBlock previewFolder; previewFolder.FontFamily(FontFamily(hstring(draft->monoFontFamily))); previewFolder.FontSize(12);
        TextBlock previewFile; previewFile.FontFamily(FontFamily(hstring(draft->monoFontFamily))); previewFile.FontSize(12);
        TextBlock previewGitClean; previewGitClean.FontFamily(FontFamily(hstring(draft->monoFontFamily))); previewGitClean.FontSize(12);
        TextBlock previewGitMod; previewGitMod.FontFamily(FontFamily(hstring(draft->monoFontFamily))); previewGitMod.FontSize(12);
        TextBlock previewGitAb; previewGitAb.FontFamily(FontFamily(hstring(draft->monoFontFamily))); previewGitAb.FontSize(12);
        previewStack.Children().Append(previewHeading);
        previewStack.Children().Append(previewFolder);
        previewStack.Children().Append(previewFile);
        previewStack.Children().Append(previewGitClean);
        previewStack.Children().Append(previewGitMod);
        previewStack.Children().Append(previewGitAb);
        previewCard.Child(previewStack);
        themeLayout.Children().Append(previewCard);

        auto visibleOpts = std::make_shared<std::vector<ThemeOpt>>();
        auto currentMode = std::make_shared<std::wstring>(L"all");
        auto selectedId = std::make_shared<std::wstring>(lowerStr(draft->themeDark.empty() ? L"system" : draft->themeDark));
        auto populating = std::make_shared<bool>(false);

        auto updatePreview = [weakSelf, previewCard, previewHeading, previewFolder, previewFile, previewGitClean, previewGitMod, previewGitAb](const ThemeOpt& opt) {
            auto strong = weakSelf.get();
            if (!strong) return;
            previewHeading.Text(hstring(L"Preview: " + opt.title + L" (" + opt.category + L")"));
            previewFolder.Text(L"  [Folder]   Projects/");
            previewFile.Text(L"  [File]     README.md              4.2 KB");
            previewGitClean.Text(L"  [Git OK]   blitter/               Unchanged");
            previewGitMod.Text(L"  [Git Mod]  MainWindow.xaml.cpp    Modified");
            previewGitAb.Text(L"  [Git Sync] repo-sync/             \u21912 \u21931");

            previewCard.Background(makeBrush(strong->resolvedTheme_.background));
            previewCard.BorderBrush(makeBrush(strong->resolvedTheme_.selection));
            previewHeading.Foreground(makeBrush(strong->resolvedTheme_.text));
            previewFolder.Foreground(makeBrush(strong->resolvedTheme_.folder));
            previewFile.Foreground(makeBrush(strong->resolvedTheme_.text));
            previewGitClean.Foreground(makeBrush(strong->resolvedTheme_.gitClean));
            previewGitMod.Foreground(makeBrush(strong->resolvedTheme_.gitModified));
            previewGitAb.Foreground(makeBrush(strong->resolvedTheme_.gitAheadBehind));
        };

        auto populateThemeList = [allOpts, visibleOpts, currentMode, selectedId, populating, themeList, themeSearchBox]() {
            *populating = true;
            themeList.Items().Clear();
            visibleOpts->clear();
            const std::wstring q = lowerStr(themeSearchBox.Text().c_str());

            int matchIdx = -1;
            for (const auto& opt : *allOpts) {
                if (*currentMode == L"light" && opt.category != L"Light") continue;
                if (*currentMode == L"dark" && opt.category != L"Dark") continue;
                if (!q.empty() && lowerStr(opt.title).find(q) == std::wstring::npos && lowerStr(opt.id).find(q) == std::wstring::npos) continue;

                const int idx = static_cast<int>(visibleOpts->size());
                visibleOpts->push_back(opt);

                Grid row;
                row.Padding({4, 4, 4, 4});
                row.ColumnSpacing(8);
                ColumnDefinition rc0; rc0.Width(GridLength{1.0, GridUnitType::Star});
                ColumnDefinition rc1; rc1.Width(GridLength{0.0, GridUnitType::Auto});
                ColumnDefinition rc2; rc2.Width(GridLength{0.0, GridUnitType::Auto});
                row.ColumnDefinitions().Append(rc0);
                row.ColumnDefinitions().Append(rc1);
                row.ColumnDefinitions().Append(rc2);

                TextBlock nameTxt; nameTxt.Text(hstring(opt.title)); nameTxt.VerticalAlignment(VerticalAlignment::Center);
                Grid::SetColumn(nameTxt, 0);
                row.Children().Append(nameTxt);

                StackPanel swatches;
                swatches.Orientation(Orientation::Horizontal);
                swatches.Spacing(3);
                swatches.VerticalAlignment(VerticalAlignment::Center);
                if (opt.scheme.has_value()) {
                    static constexpr int kIndices[] = {0x0, 0x1, 0x5, 0x8, 0x9, 0xB, 0xD, 0xE};
                    for (int bi : kIndices) {
                        Border sw;
                        sw.Width(13); sw.Height(13);
                        sw.CornerRadius({3, 3, 3, 3});
                        sw.BorderThickness({1, 1, 1, 1});
                        sw.BorderBrush(SolidColorBrush(Windows::UI::ColorHelper::FromArgb(80, 128, 128, 128)));
                        sw.Background(makeBrush(opt.scheme->base[static_cast<std::size_t>(bi)]));
                        swatches.Children().Append(sw);
                    }
                }
                Grid::SetColumn(swatches, 1);
                row.Children().Append(swatches);

                TextBlock catTxt; catTxt.Text(hstring(opt.category)); catTxt.Opacity(0.6); catTxt.FontSize(11); catTxt.VerticalAlignment(VerticalAlignment::Center);
                Grid::SetColumn(catTxt, 2);
                row.Children().Append(catTxt);

                themeList.Items().Append(row);
                if (lowerStr(opt.id) == *selectedId) matchIdx = idx;
            }
            if (matchIdx >= 0) themeList.SelectedIndex(matchIdx);
            *populating = false;
        };

        themeList.SelectionChanged([weakSelf, draft, visibleOpts, selectedId, populating, themeList, updatePreview, markDirty, syncSettingsWindowTheme](auto&&, auto&&) {
            if (*populating) return;
            const int idx = themeList.SelectedIndex();
            if (idx < 0 || static_cast<std::size_t>(idx) >= visibleOpts->size()) return;
            const auto& opt = (*visibleOpts)[static_cast<std::size_t>(idx)];
            *selectedId = lowerStr(opt.id);
            draft->themeLight = opt.id;
            draft->themeDark = opt.id;
            if (auto s = weakSelf.get()) {
                auto st = s->workspace_.settings();
                st.theme.light = opt.id;
                st.theme.dark = opt.id;
                s->workspace_.setSettings(std::move(st));
                s->applyTheme();
            }
            syncSettingsWindowTheme();
            updatePreview(opt);
            markDirty();
        });

        auto setMode = [currentMode, allBtn, lightBtn, darkBtn, populateThemeList](const std::wstring& mode) {
            *currentMode = mode;
            allBtn.IsChecked(mode == L"all");
            lightBtn.IsChecked(mode == L"light");
            darkBtn.IsChecked(mode == L"dark");
            populateThemeList();
        };
        allBtn.Click([setMode](auto&&, auto&&) { setMode(L"all"); });
        lightBtn.Click([setMode](auto&&, auto&&) { setMode(L"light"); });
        darkBtn.Click([setMode](auto&&, auto&&) { setMode(L"dark"); });
        themeSearchBox.TextChanged([populateThemeList](auto&&, auto&&) { populateThemeList(); });

        populateThemeList();
        for (const auto& opt : *allOpts) {
            if (lowerStr(opt.id) == *selectedId) {
                updatePreview(opt);
                break;
            }
        }

        themeCard.Child(themeLayout);
        SettingCard sc;
        sc.categoryIndex = 2;
        sc.categoryName = categories[2].title;
        sc.title = L"Color Scheme";
        sc.description = L"Base16 / Base24 color palette with live preview and color swatches.";
        sc.keywords = L"theme colors dark light base16 palette swatch preview";
        sc.card = themeCard;
        cards->push_back(std::move(sc));
    }

    // ---- Tab 3: Editor ----
    ToggleSwitch followSelToggle;
    followSelToggle.OnContent(box_value(L"Enabled"));
    followSelToggle.OffContent(box_value(L"Disabled"));
    followSelToggle.IsOn(draft->editorFollowSelection);
    followSelToggle.Toggled([draft, followSelToggle, markDirty, suppressEvents](auto&&, auto&&) {
        if (*suppressEvents) return;
        draft->editorFollowSelection = followSelToggle.IsOn();
        markDirty();
    });
    addCard(3, L"Follow File Selection", L"Automatically preview the selected file from the opposite Files pane in the editor (reuses a preview tab until edited or pinned).", L"editor follow selection preview sync vscode", followSelToggle);

    Button toggleWrapBtn; toggleWrapBtn.Content(box_value(L"Toggle Word Wrap"));
    toggleWrapBtn.Click([weakSelf](auto&&, auto&&) {
        if (auto s = weakSelf.get()) {
            if (s->leftEditor_) s->leftEditor_->toggleWordWrap();
            if (s->rightEditor_) s->rightEditor_->toggleWordWrap();
        }
    });
    addCard(3, L"Editor Word Wrap", L"Toggle soft word wrapping in embedded Scintilla editor panes (Alt+Z).", L"editor scintilla wrap lines", toggleWrapBtn);

    Button resetZoomBtn; resetZoomBtn.Content(box_value(L"Reset Editor Zoom"));
    resetZoomBtn.Click([weakSelf](auto&&, auto&&) {
        if (auto s = weakSelf.get()) {
            if (s->leftEditor_) s->leftEditor_->resetZoom();
            if (s->rightEditor_) s->rightEditor_->resetZoom();
        }
    });
    addCard(3, L"Editor Zoom", L"Reset Scintilla zoom level to match the configured Fixed-Width Font size.", L"editor zoom scintilla reset", resetZoomBtn);

    TextBlock largeFileInfo; largeFileInfo.Text(L"20 MB (auto)"); largeFileInfo.Opacity(0.8);
    addCard(3, L"Large File Mode", L"Files above 20 MB stream asynchronously via Scintilla ILoader with lexing/wrap disabled.", L"editor large file threshold performance iloader", largeFileInfo);

    // ---- Tab 4: Tools & Diff ----
    const auto diffTool = blitter::core::DiffTools::detectAuto();
    TextBlock diffVal;
    diffVal.Text(hstring(diffTool.has_value() ? diffTool->name : L"None detected"));
    diffVal.Opacity(0.85);
    const std::wstring diffDesc = diffTool.has_value()
        ? (L"Detected at: " + diffTool->executablePath)
        : L"Install Beyond Compare, WinMerge, or VS Code to enable Compare Files & Folders.";
    addCard(4, L"Compare / Diff Tool", diffDesc.c_str(), L"diff compare beyond compare winmerge vscode", diffVal);

    TextBlock toolsCountLbl;
    toolsCountLbl.Text(hstring(std::to_wstring(workspace_.settings().tools.size()) + L" configured"));
    toolsCountLbl.Opacity(0.85);
    addCard(4, L"External Tools", L"Custom tools defined in [tools.*] sections of settings.toml appear in the Tools and context menus.", L"tools external terminal vscode", toolsCountLbl);

    Button openTomlBtn; openTomlBtn.Content(box_value(L"Open settings.toml"));
    openTomlBtn.Click([weakSelf](auto&&, auto&&) {
        if (auto s = weakSelf.get()) s->OnOpenSettingsFileClick(nullptr, nullptr);
    });
    addCard(4, L"Settings File (settings.toml)", blitter::core::Paths::defaultSettingsPath().c_str(), L"toml config file settings path", openTomlBtn);

    // ---- Tab 5: Git ----
    ToggleSwitch gitColorsToggle;
    gitColorsToggle.OnContent(box_value(L"Enabled"));
    gitColorsToggle.OffContent(box_value(L"Disabled"));
    gitColorsToggle.IsOn(draft->gitColors);
    gitColorsToggle.Toggled([draft, gitColorsToggle, markDirty, suppressEvents](auto&&, auto&&) {
        if (*suppressEvents) return;
        draft->gitColors = gitColorsToggle.IsOn();
        markDirty();
    });
    addCard(5, L"Git Status Colors & Column", L"Color working-copy files and folders by Git status and show ahead/behind counts.", L"git colors status column working copy", gitColorsToggle);

    TextBlock gitExeLbl; gitExeLbl.Text(L"Detecting\u2026"); gitExeLbl.Opacity(0.85);
    addCard(5, L"Git Executable", L"Blitter invokes git.exe in background tasks for status, Log, Commit, Sync, Clone, and Clean.", L"git exe path binary", gitExeLbl);
    {
        auto disp = settingsWin.DispatcherQueue();
        std::thread([disp, gitExeLbl]() {
            const auto found = blitter::core::GitProcess::findGitExecutable();
            disp.TryEnqueue([gitExeLbl, found]() {
                gitExeLbl.Text(hstring(found.has_value() ? *found : L"git.exe not found"));
            });
        }).detach();
    }

    // Render active category or live search results
    auto renderContent = [contentStack, cards, navList, searchBox, categories]() {
        contentStack.Children().Clear();
        const std::wstring query = lowerStr(searchBox.Text().c_str());
        const bool searching = !query.empty();

        TextBlock heading;
        heading.FontSize(20);
        heading.FontWeight(Windows::UI::Text::FontWeights::SemiBold());
        heading.Margin({0, 0, 0, 6});

        if (searching) {
            heading.Text(hstring(L"Search Results for \"" + std::wstring(searchBox.Text().c_str()) + L"\""));
            contentStack.Children().Append(heading);

            int matchCount = 0;
            int lastCat = -1;
            for (const auto& sc : *cards) {
                const std::wstring hay = lowerStr(sc.title + L" " + sc.description + L" " + sc.keywords + L" " + sc.categoryName);
                if (hay.find(query) == std::wstring::npos) continue;
                if (sc.categoryIndex != lastCat) {
                    TextBlock catHeader;
                    catHeader.Text(hstring(sc.categoryName));
                    catHeader.FontSize(12);
                    catHeader.FontWeight(Windows::UI::Text::FontWeights::SemiBold());
                    catHeader.Opacity(0.7);
                    catHeader.Margin({2, matchCount > 0 ? 10.0 : 2.0, 0, 2});
                    contentStack.Children().Append(catHeader);
                    lastCat = sc.categoryIndex;
                }
                contentStack.Children().Append(sc.card);
                ++matchCount;
            }
            if (matchCount == 0) {
                TextBlock empty;
                empty.Text(L"No settings match your search.");
                empty.Opacity(0.65);
                empty.Margin({2, 8, 0, 0});
                contentStack.Children().Append(empty);
            }
        } else {
            const int activeCat = std::max(0, navList.SelectedIndex());
            heading.Text(categories[static_cast<std::size_t>(activeCat)].title);
            contentStack.Children().Append(heading);
            for (const auto& sc : *cards) {
                if (sc.categoryIndex == activeCat) {
                    contentStack.Children().Append(sc.card);
                }
            }
        }
    };

    navList.SelectionChanged([renderContent, searchBox](auto&&, auto&&) {
        if (!searchBox.Text().empty()) searchBox.Text(L"");
        else renderContent();
    });
    searchBox.TextChanged([renderContent](auto&&, auto&&) { renderContent(); });

    // Footer button handlers: Apply / Save / Cancel
    applyBtn.Click([draft, baseline, dirty, applyBtn, statusText, applySnapshotToMain](auto&&, auto&&) {
        applySnapshotToMain(*draft, true);
        *baseline = *draft;
        *dirty = false;
        applyBtn.IsEnabled(false);
        statusText.Text(L"Changes applied");
    });

    saveBtn.Click([draft, baseline, dirty, closingFromSave, applySnapshotToMain, settingsWin](auto&&, auto&&) {
        applySnapshotToMain(*draft, true);
        *baseline = *draft;
        *dirty = false;
        *closingFromSave = true;
        settingsWin.Close();
    });

    cancelBtn.Click([settingsWin](auto&&, auto&&) {
        settingsWin.Close();
    });

    settingsWin.Closed([baseline, dirty, closingFromSave, applySnapshotToMain](auto&&, auto&&) {
        if (!*closingFromSave && *dirty) {
            applySnapshotToMain(*baseline, false);
        }
    });

    outerRoot.PreviewKeyDown([settingsWin](auto&&, KeyRoutedEventArgs const& e) {
        if (e.Key() == Windows::System::VirtualKey::Escape) {
            settingsWin.Close();
            e.Handled(true);
        }
    });

    renderContent();
    syncSettingsWindowTheme();
    settingsWin.Content(outerRoot);
    registerChildWindow(winKey, L"Blitter Settings", settingsWin);
    settingsWin.Activate();
}

void MainWindow::OnElevateClick(Windows::Foundation::IInspectable const&, RoutedEventArgs const&) {
    saveWindowState();
    if (blitter::core::StateStore::relaunchElevated()) Close();
    else showInfoDialog(L"Elevation Cancelled", L"Could not restart Blitter as Administrator (UAC prompt was cancelled or denied).");
}

void MainWindow::OnZoomInClick(Windows::Foundation::IInspectable const&, RoutedEventArgs const&) { adjustFontSize(1.0); }
void MainWindow::OnZoomOutClick(Windows::Foundation::IInspectable const&, RoutedEventArgs const&) { adjustFontSize(-1.0); }
void MainWindow::OnZoomResetClick(Windows::Foundation::IInspectable const&, RoutedEventArgs const&) { setFontSize(13.0); }

void MainWindow::OnRootPointerWheelChanged(Windows::Foundation::IInspectable const&, PointerRoutedEventArgs const& e) {
    if (isKeyDown(Windows::System::VirtualKey::Control)) {
        const auto delta = e.GetCurrentPoint(nullptr).Properties().MouseWheelDelta();
        if (delta > 0) adjustFontSize(1.0);
        else if (delta < 0) adjustFontSize(-1.0);
        e.Handled(true);
    }
}

void MainWindow::OnAboutClick(Windows::Foundation::IInspectable const&, RoutedEventArgs const&) {
    using namespace Microsoft::UI::Xaml::Shapes;

    StackPanel panel; panel.Spacing(10); panel.MinWidth(440);

    // ---- Amiga Boing Ball + Copper Bars + 8372A Blitter Tribute Stage ----
    constexpr double stageW = 440.0;
    constexpr double stageH = 156.0;
    constexpr double floorY = 132.0;

    Border stageBorder;
    stageBorder.Width(stageW);
    stageBorder.Height(stageH);
    stageBorder.CornerRadius({6, 6, 6, 6});
    stageBorder.BorderThickness({1, 1, 1, 1});
    stageBorder.BorderBrush(SolidColorBrush(Windows::UI::ColorHelper::FromArgb(255, 110, 58, 155)));
    stageBorder.Background(SolidColorBrush(Windows::UI::ColorHelper::FromArgb(255, 18, 14, 34)));

    Canvas stage;
    stage.Width(stageW);
    stage.Height(stageH);
    RectangleGeometry clipGeom;
    clipGeom.Rect({0.0f, 0.0f, static_cast<float>(stageW), static_cast<float>(stageH)});
    stage.Clip(clipGeom);

    // 1. Animated Copper raster bars (behind the Amiga grid)
    struct CopperBar {
        Rectangle rect;
        double phase = 0.0;
        double speed = 1.0;
        double amp = 32.0;
        double centerY = 64.0;
    };
    auto copperBars = std::make_shared<std::vector<CopperBar>>();
    const Windows::UI::Color copperCols[3][3] = {
        {Windows::UI::ColorHelper::FromArgb(0, 255, 60, 120), Windows::UI::ColorHelper::FromArgb(140, 255, 90, 160), Windows::UI::ColorHelper::FromArgb(0, 255, 60, 120)},
        {Windows::UI::ColorHelper::FromArgb(0, 40, 200, 255), Windows::UI::ColorHelper::FromArgb(135, 70, 230, 255), Windows::UI::ColorHelper::FromArgb(0, 40, 200, 255)},
        {Windows::UI::ColorHelper::FromArgb(0, 255, 195, 40), Windows::UI::ColorHelper::FromArgb(130, 255, 220, 80), Windows::UI::ColorHelper::FromArgb(0, 255, 195, 40)},
    };
    for (int i = 0; i < 3; ++i) {
        LinearGradientBrush grad;
        grad.StartPoint({0.0, 0.0});
        grad.EndPoint({0.0, 1.0});
        GradientStop s0; s0.Offset(0.0); s0.Color(copperCols[i][0]);
        GradientStop s1; s1.Offset(0.5); s1.Color(copperCols[i][1]);
        GradientStop s2; s2.Offset(1.0); s2.Color(copperCols[i][2]);
        grad.GradientStops().Append(s0);
        grad.GradientStops().Append(s1);
        grad.GradientStops().Append(s2);

        Rectangle r;
        r.Width(stageW);
        r.Height(22.0);
        r.Fill(grad);
        Canvas::SetLeft(r, 0.0);
        Canvas::SetTop(r, 40.0 + i * 24.0);
        stage.Children().Append(r);
        copperBars->push_back(CopperBar{r, i * 2.1, 1.6 + i * 0.35, 38.0, 66.0});
    }

    // 2. Classic Amiga purple grid (back wall + perspective floor)
    auto gridBrush = SolidColorBrush(Windows::UI::ColorHelper::FromArgb(170, 168, 72, 220));
    for (double y = 16.0; y <= floorY; y += 22.0) {
        Line l;
        l.X1(24.0); l.Y1(y); l.X2(stageW - 24.0); l.Y2(y);
        l.Stroke(gridBrush); l.StrokeThickness(1.0);
        stage.Children().Append(l);
    }
    for (double x = 24.0; x <= stageW - 24.0; x += 32.0) {
        Line l;
        l.X1(x); l.Y1(16.0); l.X2(x); l.Y2(floorY);
        l.Stroke(gridBrush); l.StrokeThickness(1.0);
        stage.Children().Append(l);

        // Perspective floor ray
        const double spread = (x - stageW * 0.5) * 1.38;
        Line fl;
        fl.X1(x); fl.Y1(floorY); fl.X2(stageW * 0.5 + spread); fl.Y2(stageH);
        fl.Stroke(gridBrush); fl.StrokeThickness(1.0);
        stage.Children().Append(fl);
    }
    {
        Line flh;
        flh.X1(0.0); flh.Y1(floorY + 12.0); flh.X2(stageW); flh.Y2(floorY + 12.0);
        flh.Stroke(gridBrush); flh.StrokeThickness(1.0);
        stage.Children().Append(flh);
    }

    // 3. Soft shadow ellipse on the floor
    Ellipse shadow;
    shadow.Width(64.0);
    shadow.Height(14.0);
    shadow.Fill(SolidColorBrush(Windows::UI::ColorHelper::FromArgb(130, 0, 0, 0)));
    stage.Children().Append(shadow);

    // 4. 3D Rotating Red & White Amiga Boing Ball (pre-allocated Polygon pool)
    constexpr int kLatBands = 6;
    constexpr int kLonSegs = 12;
    constexpr double kRadius = 34.0;
    auto redLight = SolidColorBrush(Windows::UI::ColorHelper::FromArgb(255, 232, 34, 34));
    auto redDark = SolidColorBrush(Windows::UI::ColorHelper::FromArgb(255, 168, 18, 22));
    auto whiteLight = SolidColorBrush(Windows::UI::ColorHelper::FromArgb(255, 248, 248, 250));
    auto whiteDark = SolidColorBrush(Windows::UI::ColorHelper::FromArgb(255, 186, 186, 198));

    auto ballPolys = std::make_shared<std::vector<Polygon>>();
    ballPolys->reserve(kLatBands * kLonSegs);
    for (int i = 0; i < kLatBands * kLonSegs; ++i) {
        Polygon p;
        p.StrokeThickness(0.0);
        stage.Children().Append(p);
        ballPolys->push_back(p);
    }

    // 5. Mini MOS 8372A "BLITTER" chip badge in the corner
    Border chipBadge;
    chipBadge.CornerRadius({3, 3, 3, 3});
    chipBadge.Padding({7, 2, 7, 2});
    chipBadge.Background(SolidColorBrush(Windows::UI::ColorHelper::FromArgb(215, 26, 26, 36)));
    chipBadge.BorderThickness({1, 1, 1, 1});
    chipBadge.BorderBrush(SolidColorBrush(Windows::UI::ColorHelper::FromArgb(180, 190, 190, 210)));
    TextBlock chipLabel;
    chipLabel.Text(L"MOS 8372A  \u2022  AGNUS BLITTER  \u2022  50 Hz");
    chipLabel.FontFamily(FontFamily(L"Consolas"));
    chipLabel.FontSize(9.5);
    chipLabel.Foreground(SolidColorBrush(Windows::UI::ColorHelper::FromArgb(235, 225, 225, 240)));
    chipBadge.Child(chipLabel);
    Canvas::SetLeft(chipBadge, 10.0);
    Canvas::SetTop(chipBadge, stageH - 22.0);
    stage.Children().Append(chipBadge);

    stageBorder.Child(stage);
    panel.Children().Append(stageBorder);

    // Animate at ~60fps until the About dialog closes
    struct BoingState {
        double x = 110.0;
        double y = 58.0;
        double vx = 2.55;
        double vy = 0.0;
        double spin = 0.0;
        double spinDir = 1.0;
        double t = 0.0;
    };
    auto animState = std::make_shared<BoingState>();
    auto timer = DispatcherQueue().CreateTimer();
    timer.Interval(std::chrono::milliseconds(16));
    timer.IsRepeating(true);

    auto renderFrame = [animState, copperBars, ballPolys, shadow, redLight, redDark, whiteLight, whiteDark]() {
        constexpr double pi = 3.14159265358979323846;
        constexpr double tilt = 0.28; // classic ~16-degree Amiga Boing Ball axial tilt
        const double cosTilt = std::cos(tilt);
        const double sinTilt = std::sin(tilt);

        // Update copper bars
        animState->t += 0.032;
        for (auto& bar : *copperBars) {
            const double by = bar.centerY + std::sin(animState->t * bar.speed + bar.phase) * bar.amp;
            Canvas::SetTop(bar.rect, by);
        }

        // Update bouncing ball physics
        animState->x += animState->vx;
        animState->vy += 0.30; // gravity
        animState->y += animState->vy;

        const double minX = kRadius + 24.0;
        const double maxX = stageW - kRadius - 24.0;
        const double bounceY = floorY - kRadius + 6.0;
        if (animState->x < minX) {
            animState->x = minX;
            animState->vx = std::abs(animState->vx);
            animState->spinDir = 1.0;
        } else if (animState->x > maxX) {
            animState->x = maxX;
            animState->vx = -std::abs(animState->vx);
            animState->spinDir = -1.0;
        }
        if (animState->y > bounceY) {
            animState->y = bounceY;
            animState->vy = -6.9;
        }
        animState->spin += 0.055 * animState->spinDir;

        // Ground shadow scales with height
        const double heightRatio = std::clamp((bounceY - animState->y) / 90.0, 0.0, 1.0);
        const double shW = 62.0 * (1.0 - 0.32 * heightRatio);
        const double shH = 12.0 * (1.0 - 0.25 * heightRatio);
        shadow.Width(shW);
        shadow.Height(shH);
        shadow.Opacity(0.85 - 0.45 * heightRatio);
        Canvas::SetLeft(shadow, animState->x - shW * 0.5 + 10.0);
        Canvas::SetTop(shadow, floorY + 2.0 - shH * 0.5);

        // Project spherical checkerboard patches
        auto project = [&](double lat, double lon, double& outX, double& outY, double& outZ) {
            const double cl = std::cos(lat);
            const double x0 = cl * std::sin(lon);
            const double y0 = std::sin(lat);
            const double z0 = cl * std::cos(lon);
            // Apply axial Z-tilt
            outX = x0 * cosTilt - y0 * sinTilt;
            outY = x0 * sinTilt + y0 * cosTilt;
            outZ = z0;
        };

        std::size_t idx = 0;
        for (int latI = 0; latI < kLatBands; ++latI) {
            const double lat0 = -pi * 0.5 + (pi * latI) / kLatBands;
            const double lat1 = -pi * 0.5 + (pi * (latI + 1)) / kLatBands;
            const double latMid = 0.5 * (lat0 + lat1);
            for (int lonI = 0; lonI < kLonSegs; ++lonI, ++idx) {
                const double lon0 = animState->spin + (2.0 * pi * lonI) / kLonSegs;
                const double lon1 = animState->spin + (2.0 * pi * (lonI + 1)) / kLonSegs;
                const double lonMid = 0.5 * (lon0 + lon1);

                double nx, ny, nz;
                project(latMid, lonMid, nx, ny, nz);
                auto& poly = (*ballPolys)[idx];
                if (nz <= -0.05) {
                    poly.Visibility(Visibility::Collapsed);
                    continue;
                }
                poly.Visibility(Visibility::Visible);

                // Simple directional light from top-left-front
                const double shade = nx * -0.45 + ny * 0.45 + nz * 0.77;
                const bool isRed = ((latI + lonI) % 2) == 0;
                poly.Fill(isRed ? (shade > 0.22 ? redLight : redDark) : (shade > 0.22 ? whiteLight : whiteDark));

                PointCollection pts;
                const double lats[4] = {lat0, lat0, lat1, lat1};
                const double lons[4] = {lon0, lon1, lon1, lon0};
                for (int k = 0; k < 4; ++k) {
                    double px, py, pz;
                    project(lats[k], lons[k], px, py, pz);
                    pts.Append({
                        static_cast<float>(animState->x + px * kRadius),
                        static_cast<float>(animState->y - py * kRadius)
                    });
                }
                poly.Points(pts);
            }
        }
    };

    renderFrame();
    timer.Tick([renderFrame](auto&&, auto&&) { renderFrame(); });
    timer.Start();

    TextBlock heading; heading.Text(L"Blitter " BLITTER_VERSION_WSTR L" for Windows"); heading.FontSize(18); heading.FontWeight(Windows::UI::Text::FontWeights::SemiBold());
    TextBlock desc; desc.TextWrapping(TextWrapping::Wrap); desc.Text(L"A fast, keyboard-driven, two-sided native file manager & integrated editor built with C++20 and WinUI 3.");
    TextBlock authors; authors.TextWrapping(TextWrapping::Wrap); authors.Text(L"Copyright \u00A9 2026 Gerson Kurz (MIT License).\nCo-authored with Gemini 4 Neon. Named in honor of the Commodore Amiga Blitter.");
    HyperlinkButton docsLink; docsLink.Content(box_value(L"Blitter Manual (gersonkurz.github.io/blitter)")); docsLink.NavigateUri(Windows::Foundation::Uri(L"https://gersonkurz.github.io/blitter/"));
    panel.Children().Append(heading); panel.Children().Append(desc); panel.Children().Append(authors); panel.Children().Append(docsLink);

    ContentDialog dlg;
    dlg.XamlRoot(RootGrid().XamlRoot());
    dlg.Title(box_value(L"About Blitter"));
    dlg.Content(panel);
    dlg.CloseButtonText(L"OK");
    dlg.DefaultButton(ContentDialogButton::Close);
    dlg.Closed([timer](auto&&, auto&&) { timer.Stop(); });
    dlg.ShowAsync();
}


// ---------------------------------------------------------------------------
// Multiple Windows, Eject, External Tools, Settings Reload & Automation Server
// ---------------------------------------------------------------------------

void MainWindow::OnNewWindowClick(Windows::Foundation::IInspectable const&, RoutedEventArgs const&) {
    saveWindowState();
    App::OpenNewWindow();
}

void MainWindow::OnEjectClick(Windows::Foundation::IInspectable const&, RoutedEventArgs const&) {
    const auto side = workspace_.activeSide();
    const auto folder = workspace_.state(side).entriesLocation;
    auto dispatcher = DispatcherQueue();
    auto weakSelf = get_weak();
    std::thread([dispatcher, weakSelf, side, folder]() {
        std::wstring err;
        const bool ok = blitter::core::ejectVolume(folder, err);
        dispatcher.TryEnqueue([weakSelf, side, ok, err]() {
            if (auto strong = weakSelf.get()) {
                if (ok) {
                    const auto home = blitter::core::Paths::userHomeDir();
                    const auto dest = strong->workspace_.navigate(side, home);
                    strong->loadSideAsync(side, dest);
                    strong->populateTreeRoots(strong->LeftTreeView());
                    strong->populateTreeRoots(strong->RightTreeView());
                    strong->showInfoDialog(L"Eject Volume", L"Volume safely ejected.");
                } else {
                    strong->showInfoDialog(L"Eject Volume", err);
                }
            }
        });
    }).detach();
}

void MainWindow::OnToggleDragCopiesClick(Windows::Foundation::IInspectable const&, RoutedEventArgs const&) {
    dragCopies_ = !dragCopies_;
    DragCopiesMenuItem().IsChecked(dragCopies_);
}

void MainWindow::rebuildToolsMenu() {
    auto menu = ToolsMenu();
    if (!menu) return;
    menu.Items().Clear();

    menu.Items().Append(makeFlyoutItem(L"Open in Windows Terminal", L"\uE756", [this]() { OnOpenTerminalClick(nullptr, nullptr); }));
    menu.Items().Append(makeFlyoutItem(L"Open in VS Code", L"\uE943", [this]() { OnOpenCodeClick(nullptr, nullptr); }));

    const auto& tools = workspace_.settings().tools;
    if (!tools.empty()) {
        menu.Items().Append(MenuFlyoutSeparator{});
        for (const auto& tool : tools) {
            menu.Items().Append(makeFlyoutItem(tool.title.c_str(), L"\uE756", [this, tool]() { runExternalTool(tool); }));
        }
    }

    menu.Items().Append(MenuFlyoutSeparator{});
    auto settingsItem = makeFlyoutItem(L"Settings\u2026", L"\uE713", [this]() { OnSettingsClick(nullptr, nullptr); });
    settingsItem.KeyboardAcceleratorTextOverride(L"Ctrl+,");
    menu.Items().Append(settingsItem);
    menu.Items().Append(makeFlyoutItem(L"Open settings.toml", L"\uE8A5", [this]() { OnOpenSettingsFileClick(nullptr, nullptr); }));
}

void MainWindow::startSettingsWatcher() {
    const auto settingsDir = blitter::core::Paths::parent(blitter::core::Paths::defaultSettingsPath());
    std::error_code ec;
    std::filesystem::create_directories(settingsDir, ec);
    auto dispatcher = DispatcherQueue();
    auto weakSelf = get_weak();
    settingsWatcher_.watch(settingsDir, [weakSelf, dispatcher](const std::wstring&) {
        dispatcher.TryEnqueue([weakSelf]() {
            if (auto strong = weakSelf.get()) {
                auto loaded = blitter::model::Settings::loadFromFile(blitter::core::Paths::defaultSettingsPath());
                strong->dragCopies_ = (lowerStr(loaded.files.dragDrop) == L"copy");
                strong->DragCopiesMenuItem().IsChecked(strong->dragCopies_);
                strong->workspace_.setSettings(std::move(loaded));
                strong->rebuildToolsMenu();
                strong->applyTheme();
            }
        });
    });
}

void MainWindow::runExternalTool(const blitter::model::ExternalToolConfig& tool) {
    const auto side = workspace_.activeSide();
    const auto folder = workspace_.state(side).entriesLocation;
    const auto sel = selectedFullPaths(side);

    if (!tool.app.empty()) {
        std::wstring args;
        if (tool.on == L"folder" || sel.empty()) {
            args = L"\"" + folder + L"\"";
        } else {
            for (const auto& p : sel) {
                if (!args.empty()) args += L" ";
                args += L"\"" + p + L"\"";
            }
        }
        ShellExecuteW(nullptr, L"open", tool.app.c_str(), args.c_str(), folder.c_str(), SW_SHOWNORMAL);
        return;
    }

    if (!tool.command.empty()) {
        const auto exe = tool.command.front();
        std::wstring args;
        for (std::size_t i = 1; i < tool.command.size(); ++i) {
            std::wstring tok = tool.command[i];
            if (tok == L"{folder}") {
                tok = L"\"" + folder + L"\"";
            } else if (tok == L"{paths}") {
                tok.clear();
                const auto& list = sel.empty() ? std::vector<std::wstring>{folder} : sel;
                for (const auto& p : list) {
                    if (!tok.empty()) tok += L" ";
                    tok += L"\"" + p + L"\"";
                }
            }
            if (!args.empty()) args += L" ";
            args += tok;
        }
        ShellExecuteW(nullptr, L"open", exe.c_str(), args.c_str(), folder.c_str(), SW_SHOWNORMAL);
    }
}

void MainWindow::OnOpenTerminalClick(Windows::Foundation::IInspectable const&, RoutedEventArgs const&) {
    const auto folder = workspace_.state(workspace_.activeSide()).entriesLocation;
    const auto args = L"-d \"" + folder + L"\"";
    const auto rc = reinterpret_cast<std::intptr_t>(ShellExecuteW(nullptr, L"open", L"wt.exe", args.c_str(), folder.c_str(), SW_SHOWNORMAL));
    if (rc <= 32) ShellExecuteW(nullptr, L"open", L"pwsh.exe", nullptr, folder.c_str(), SW_SHOWNORMAL);
}

void MainWindow::OnOpenCodeClick(Windows::Foundation::IInspectable const&, RoutedEventArgs const&) {
    const auto side = workspace_.activeSide();
    const auto sel = selectedFullPaths(side);
    const auto target = sel.empty() ? workspace_.state(side).entriesLocation : sel.front();
    const auto args = L"\"" + target + L"\"";
    ShellExecuteW(nullptr, L"open", L"code.cmd", args.c_str(), workspace_.state(side).entriesLocation.c_str(), SW_HIDE);
}

void MainWindow::OnOpenSettingsFileClick(Windows::Foundation::IInspectable const&, RoutedEventArgs const&) {
    const auto path = blitter::core::Paths::defaultSettingsPath();
    std::filesystem::create_directories(blitter::core::Paths::parent(path));
    if (!std::filesystem::exists(path)) {
        std::ofstream out(path);
        out << "# Blitter settings\n[files]\ngit_colors = true\ndrag_drop = \"move\"\n\n[theme]\nlight = \"system\"\ndark = \"system\"\n";
    }
    ShellExecuteW(nullptr, L"open", path.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}


} // namespace winrt::BlitterApp::implementation
