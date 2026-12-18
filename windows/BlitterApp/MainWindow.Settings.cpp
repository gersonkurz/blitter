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
    StackPanel panel;
    panel.Spacing(12);
    panel.MinWidth(480);

    // Normal UI Font
    Grid fontGrid;
    fontGrid.ColumnSpacing(10);
    fontGrid.RowSpacing(8);
    RowDefinition fgr0; fgr0.Height(GridLength{1, GridUnitType::Auto});
    RowDefinition fgr1; fgr1.Height(GridLength{1, GridUnitType::Auto});
    fontGrid.RowDefinitions().Append(fgr0);
    fontGrid.RowDefinitions().Append(fgr1);
    ColumnDefinition fgc0; fgc0.Width(GridLength{1, GridUnitType::Star});
    ColumnDefinition fgc1; fgc1.Width(GridLength{1, GridUnitType::Auto});
    fontGrid.ColumnDefinitions().Append(fgc0);
    fontGrid.ColumnDefinitions().Append(fgc1);

    TextBlock fontLabel;
    fontLabel.Text(hstring(L"Normal Font: " + fontFamilyName_ + L" (" + std::to_wstring(static_cast<int>(fontSize_)) + L" pt)"));
    fontLabel.VerticalAlignment(VerticalAlignment::Center);
    Grid::SetRow(fontLabel, 0); Grid::SetColumn(fontLabel, 0);

    Button chooseFontBtn;
    chooseFontBtn.Content(box_value(L"Choose Normal Font\u2026"));
    chooseFontBtn.Click([this, fontLabel](auto&&, auto&&) {
        chooseFontDialog(false);
        fontLabel.Text(hstring(L"Normal Font: " + fontFamilyName_ + L" (" + std::to_wstring(static_cast<int>(fontSize_)) + L" pt)"));
    });
    Grid::SetRow(chooseFontBtn, 0); Grid::SetColumn(chooseFontBtn, 1);

    // Fixed-Width Font
    TextBlock monoLabel;
    monoLabel.Text(hstring(L"Fixed-Width Font: " + monoFontFamilyName_));
    monoLabel.VerticalAlignment(VerticalAlignment::Center);
    Grid::SetRow(monoLabel, 1); Grid::SetColumn(monoLabel, 0);

    Button chooseMonoBtn;
    chooseMonoBtn.Content(box_value(L"Choose Fixed-Width Font\u2026"));
    chooseMonoBtn.Click([this, monoLabel](auto&&, auto&&) {
        chooseFontDialog(true);
        monoLabel.Text(hstring(L"Fixed-Width Font: " + monoFontFamilyName_));
    });
    Grid::SetRow(chooseMonoBtn, 1); Grid::SetColumn(chooseMonoBtn, 1);

    fontGrid.Children().Append(fontLabel);
    fontGrid.Children().Append(chooseFontBtn);
    fontGrid.Children().Append(monoLabel);
    fontGrid.Children().Append(chooseMonoBtn);

    Slider fontSlider;
    fontSlider.Header(box_value(L"Font Size (also Ctrl+Mousewheel)"));
    fontSlider.Minimum(8.0); fontSlider.Maximum(28.0); fontSlider.StepFrequency(1.0); fontSlider.Value(fontSize_);
    fontSlider.ValueChanged([this, fontLabel](auto&&, RangeBaseValueChangedEventArgs const& e) {
        setFontSize(e.NewValue());
        fontLabel.Text(hstring(L"Normal Font: " + fontFamilyName_ + L" (" + std::to_wstring(static_cast<int>(fontSize_)) + L" pt)"));
    });

    const std::wstring originalRowSpacing = rowSpacing_;
    ComboBox spacingCombo;
    spacingCombo.Header(box_value(L"Vertical Row Spacing (File List & Folder Tree)"));
    spacingCombo.HorizontalAlignment(HorizontalAlignment::Stretch);
    spacingCombo.Items().Append(box_value(L"Low (Compact)"));
    spacingCombo.Items().Append(box_value(L"Medium (Default)"));
    spacingCombo.Items().Append(box_value(L"High (Comfortable)"));
    if (rowSpacing_ == L"low") spacingCombo.SelectedIndex(0);
    else if (rowSpacing_ == L"high") spacingCombo.SelectedIndex(2);
    else spacingCombo.SelectedIndex(1);

    auto spacingFromIndex = [](int32_t idx) -> std::wstring {
        if (idx == 0) return L"low";
        if (idx == 2) return L"high";
        return L"medium";
    };
    spacingCombo.SelectionChanged([this, spacingCombo, spacingFromIndex](auto&&, auto&&) {
        setRowSpacing(spacingFromIndex(spacingCombo.SelectedIndex()));
    });

    CheckBox confirmDelCheck;
    confirmDelCheck.Content(box_value(L"Ask before Delete Immediately"));
    confirmDelCheck.IsChecked(workspace_.settings().files.confirmDelete);

    const auto diffTool = blitter::core::DiffTools::detectAuto();
    TextBlock diffInfo;
    diffInfo.Text(hstring(L"Auto-detected Diff Tool: " + (diffTool.has_value() ? diffTool->name + L" (" + diffTool->executablePath + L")" : L"None detected")));
    diffInfo.TextWrapping(TextWrapping::Wrap);
    diffInfo.Opacity(0.8);

    panel.Children().Append(fontGrid);
    panel.Children().Append(fontSlider);
    panel.Children().Append(spacingCombo);
    panel.Children().Append(confirmDelCheck);
    panel.Children().Append(diffInfo);

    ContentDialog dlg;
    dlg.XamlRoot(RootGrid().XamlRoot());
    dlg.Title(box_value(L"Blitter Settings"));
    dlg.Content(panel);
    dlg.PrimaryButtonText(L"Save");
    dlg.CloseButtonText(L"Close");
    dlg.DefaultButton(ContentDialogButton::Primary);

    auto weakSelf = get_weak();
    dlg.ShowAsync().Completed([weakSelf, confirmDelCheck, spacingCombo, spacingFromIndex, originalRowSpacing](auto const& op, auto const&) {
        auto strong = weakSelf.get();
        if (!strong) return;
        if (op.GetResults() != ContentDialogResult::Primary) {
            strong->setRowSpacing(originalRowSpacing);
            return;
        }
        auto s = strong->workspace_.settings();
        s.files.confirmDelete = confirmDelCheck.IsChecked().Value();
        s.files.rowSpacing = spacingFromIndex(spacingCombo.SelectedIndex());
        strong->setRowSpacing(s.files.rowSpacing);
        strong->workspace_.setSettings(std::move(s));
        strong->saveWindowState();
        strong->reloadBothSides();
    });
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
    StackPanel panel; panel.Spacing(8); panel.MinWidth(420);
    TextBlock heading; heading.Text(L"Blitter " BLITTER_VERSION_WSTR L" for Windows"); heading.FontSize(18); heading.FontWeight(Windows::UI::Text::FontWeights::SemiBold());
    TextBlock desc; desc.TextWrapping(TextWrapping::Wrap); desc.Text(L"A fast, keyboard-driven, two-sided native file manager built with C++20 and WinUI 3.");
    TextBlock authors; authors.TextWrapping(TextWrapping::Wrap); authors.Text(L"Copyright \u00A9 2026 Gerson Kurz (MIT License).\nCo-authored with Gemini 4 Neon.");
    HyperlinkButton docsLink; docsLink.Content(box_value(L"Blitter Manual (gersonkurz.github.io/blitter)")); docsLink.NavigateUri(Windows::Foundation::Uri(L"https://gersonkurz.github.io/blitter/"));
    panel.Children().Append(heading); panel.Children().Append(desc); panel.Children().Append(authors); panel.Children().Append(docsLink);

    ContentDialog dlg;
    dlg.XamlRoot(RootGrid().XamlRoot());
    dlg.Title(box_value(L"About Blitter"));
    dlg.Content(panel);
    dlg.CloseButtonText(L"OK");
    dlg.DefaultButton(ContentDialogButton::Close);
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
