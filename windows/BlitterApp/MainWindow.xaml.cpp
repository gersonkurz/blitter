#include "pch.h"
#include "App.xaml.h"
#include "MainWindow.xaml.h"
#include "MainWindow.g.cpp"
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
#include <unordered_set>

using namespace winrt;
using namespace Microsoft::UI::Xaml;
using namespace Microsoft::UI::Xaml::Controls;
using namespace Microsoft::UI::Xaml::Controls::Primitives;
using namespace Microsoft::UI::Xaml::Input;
using namespace Microsoft::UI::Xaml::Media;

namespace winrt::BlitterApp::implementation {

namespace {

struct WinUiThemeKey {
    const wchar_t* key;
    int baseIndex;
    std::uint8_t alpha = 255;
};

constexpr WinUiThemeKey kWinUiThemeKeys[] = {
    // Surfaces
    {L"ApplicationPageBackgroundThemeBrush", 0x0},
    {L"SolidBackgroundFillColorBaseBrush", 0x0},
    {L"LayerFillColorDefaultBrush", 0x1},
    {L"CardBackgroundFillColorDefaultBrush", 0x1},
    {L"MenuFlyoutPresenterBackground", 0x1},
    {L"ContentDialogBackground", 0x0},
    {L"ContentDialogTopOverlay", 0x1},
    {L"ControlFillColorDefaultBrush", 0x1},
    {L"ControlFillColorSecondaryBrush", 0x2},
    {L"SubtleFillColorSecondaryBrush", 0x2, 140},
    {L"SubtleFillColorTertiaryBrush", 0x2, 90},
    {L"ControlAltFillColorSecondaryBrush", 0x1, 120},
    {L"ButtonBackground", 0x1},
    {L"ButtonBackgroundPointerOver", 0x2},
    {L"ButtonBackgroundPressed", 0x2},
    {L"TextControlBackground", 0x1},
    {L"TextControlBackgroundPointerOver", 0x2},
    {L"TextControlBackgroundFocused", 0x0},
    {L"ComboBoxBackground", 0x1},
    {L"ComboBoxBackgroundPointerOver", 0x2},
    {L"ComboBoxDropDownBackground", 0x1},
    {L"MenuFlyoutItemBackgroundPointerOver", 0x2},
    {L"MenuFlyoutSubItemBackgroundPointerOver", 0x2},
    {L"MenuFlyoutSubItemBackgroundSubMenuOpened", 0x2},
    {L"MenuBarItemBackgroundPointerOver", 0x2},
    {L"MenuBarItemBackgroundSelected", 0x2},
    {L"ListViewItemBackgroundPointerOver", 0x2, 120},
    {L"ListViewItemBackgroundSelected", 0x2, 220},
    {L"ListViewItemBackgroundSelectedPointerOver", 0x2, 245},
    {L"TreeViewItemBackgroundPointerOver", 0x2, 120},
    {L"TreeViewItemBackgroundSelected", 0x2, 220},
    {L"TreeViewItemBackgroundSelectedPointerOver", 0x2, 245},
    // Text
    {L"TextFillColorPrimaryBrush", 0x5},
    {L"TextFillColorSecondaryBrush", 0x4},
    {L"TextFillColorTertiaryBrush", 0x3},
    {L"TextFillColorDisabledBrush", 0x3},
    {L"ButtonForeground", 0x5},
    {L"ButtonForegroundPointerOver", 0x5},
    {L"ButtonForegroundPressed", 0x4},
    {L"TextControlForeground", 0x5},
    {L"TextControlForegroundPointerOver", 0x5},
    {L"TextControlForegroundFocused", 0x5},
    {L"TextControlPlaceholderForeground", 0x4},
    {L"TextControlPlaceholderForegroundPointerOver", 0x4},
    {L"TextControlPlaceholderForegroundFocused", 0x3},
    {L"ComboBoxForeground", 0x5},
    {L"MenuFlyoutItemForeground", 0x5},
    {L"MenuFlyoutItemForegroundPointerOver", 0x5},
    {L"MenuFlyoutSubItemForeground", 0x5},
    {L"MenuFlyoutSubItemForegroundPointerOver", 0x5},
    {L"MenuFlyoutSubItemChevron", 0x4},
    {L"TreeViewItemForeground", 0x5},
    {L"TreeViewItemForegroundPointerOver", 0x5},
    {L"TreeViewItemForegroundSelected", 0xD},
    {L"TreeViewItemForegroundSelectedPointerOver", 0xD},
    {L"ToggleSwitchContentForeground", 0x5},
    // Strokes, accent, destructive
    {L"DividerStrokeColorDefaultBrush", 0x2},
    {L"CardStrokeColorDefaultBrush", 0x2},
    {L"ControlStrokeColorDefaultBrush", 0x3, 180},
    {L"ControlStrongStrokeColorDefaultBrush", 0x3},
    {L"MenuFlyoutPresenterBorderBrush", 0x2},
    {L"ContentDialogBorderBrush", 0x3},
    {L"TextControlBorderBrush", 0x2},
    {L"ButtonBorderBrush", 0x2},
    {L"AccentFillColorDefaultBrush", 0xD},
    {L"AccentTextFillColorPrimaryBrush", 0xD},
    {L"ListViewItemSelectionIndicatorBrush", 0xD},
    {L"ToggleSwitchFillOn", 0xD},
    {L"ToggleSwitchFillOnPointerOver", 0xD},
    {L"SystemFillColorCriticalBrush", 0x8},
};


} // namespace

MainWindow::MainWindow()
    : workspace_(blitter::core::Paths::userHomeDir(), blitter::core::Paths::userHomeDir()) {
    InitializeComponent();

    if (auto native = try_as<IWindowNative>()) {
        native->get_WindowHandle(&hwnd_);
    }

    const bool elevated = blitter::core::StateStore::isProcessElevated();
    Title(elevated ? L"Blitter " BLITTER_VERSION_WSTR L" [Administrator]" : L"Blitter " BLITTER_VERSION_WSTR);
    TitleText().Text(L"Blitter " BLITTER_VERSION_WSTR);
    AdminBadge().Visibility(elevated ? Visibility::Visible : Visibility::Collapsed);
    ElevateButton().Visibility(elevated ? Visibility::Collapsed : Visibility::Visible);
    ElevateMenuItem().Visibility(elevated ? Visibility::Collapsed : Visibility::Visible);

    auto settings = blitter::model::Settings::loadFromFile(blitter::core::Paths::defaultSettingsPath());
    const auto saved = blitter::core::StateStore::load();
    fontSize_ = saved.fontSize;
    fontFamilyName_ = saved.fontFamily.empty() ? L"Segoe UI" : saved.fontFamily;
    monoFontFamilyName_ = saved.monoFontFamily.empty() ? L"Consolas" : saved.monoFontFamily;
    rowSpacing_ = !saved.rowSpacing.empty() ? saved.rowSpacing : settings.files.rowSpacing;
    if (rowSpacing_ != L"low" && rowSpacing_ != L"medium" && rowSpacing_ != L"high") rowSpacing_ = L"medium";
    colSizeWidth_ = saved.colSizeWidth;
    colModWidth_ = saved.colModWidth;
    colKindWidth_ = saved.colKindWidth;
    colGitWidth_ = saved.colGitWidth;

    if (!saved.themeLight.empty()) settings.theme.light = saved.themeLight;
    if (!saved.themeDark.empty()) settings.theme.dark = saved.themeDark;
    if (saved.hasSavedFavorites) {
        hasCustomFavorites_ = true;
        settings.favoriteFolders = saved.favoriteFolders;
    }
    dragCopies_ = (lowerStr(settings.files.dragDrop) == L"copy");
    DragCopiesMenuItem().IsChecked(dragCopies_);
    editorFollowSelection_ = saved.hasEditorFollowSelection ? saved.editorFollowSelection : settings.editor.followSelection;
    settings.editor.followSelection = editorFollowSelection_;
    EditorFollowSelectionMenuItem().IsChecked(editorFollowSelection_);
    workspace_.setSettings(std::move(settings));

    LeftTreeCol().Width(GridLength{saved.leftTreeWidth, GridUnitType::Pixel});
    RightTreeCol().Width(GridLength{saved.rightTreeWidth, GridUnitType::Pixel});

    workspace_.mutableState(blitter::model::Side::Left).recentFolders = saved.leftRecent;
    workspace_.mutableState(blitter::model::Side::Right).recentFolders = saved.rightRecent;

    if (saved.showHidden && !workspace_.showsHiddenFiles()) workspace_.toggleHiddenFiles();

    // Restore tabs without synchronous filesystem probes (loadSideAsync handles missing/offline paths off-thread).
    auto filterNonEmptyPaths = [](const std::vector<std::wstring>& raw, const std::wstring& fallback) {
        std::vector<std::wstring> out;
        for (const auto& p : raw) {
            if (!p.empty()) out.push_back(p);
        }
        if (out.empty() && !fallback.empty()) {
            out.push_back(fallback);
        }
        return out;
    };
    const auto leftTabs = filterNonEmptyPaths(saved.leftTabs, saved.leftPath);
    const auto rightTabs = filterNonEmptyPaths(saved.rightTabs, saved.rightPath);
    if (!leftTabs.empty()) {
        workspace_.restoreTabs(blitter::model::Side::Left, leftTabs, static_cast<std::size_t>(std::max(0, saved.leftActiveTab)));
    }
    if (!rightTabs.empty()) {
        workspace_.restoreTabs(blitter::model::Side::Right, rightTabs, static_cast<std::size_t>(std::max(0, saved.rightActiveTab)));
    }

    // Restore pane modes, per-mode split ratios, and split layout
    workspace_.setSplitRatioFor(blitter::model::PaneMode::Files, blitter::model::PaneMode::Files, saved.splitRatioFilesFiles);
    workspace_.setSplitRatioFor(blitter::model::PaneMode::Files, blitter::model::PaneMode::Editor, saved.splitRatioFilesEditor);
    workspace_.setSplitRatioFor(blitter::model::PaneMode::Editor, blitter::model::PaneMode::Files, saved.splitRatioEditorFiles);
    workspace_.setSplitRatioFor(blitter::model::PaneMode::Editor, blitter::model::PaneMode::Editor, saved.splitRatioEditorEditor);
    if (saved.leftPaneMode == L"editor") workspace_.setPaneMode(blitter::model::Side::Left, blitter::model::PaneMode::Editor);
    if (saved.rightPaneMode == L"editor") workspace_.setPaneMode(blitter::model::Side::Right, blitter::model::PaneMode::Editor);
    if (saved.splitLayout == L"single_left") workspace_.setSplitLayout(blitter::model::SplitLayoutMode::SingleLeft);
    else if (saved.splitLayout == L"single_right") workspace_.setSplitLayout(blitter::model::SplitLayoutMode::SingleRight);
    else workspace_.setSplitLayout(blitter::model::SplitLayoutMode::Dual);

    if (saved.activeSide == L"right") workspace_.activate(blitter::model::Side::Right);

    if (auto appWindow = AppWindow()) {
        applyAppIcon(appWindow);
        if (saved.x >= 0 && saved.y >= 0) appWindow.MoveAndResize({saved.x, saved.y, saved.width, saved.height});
        else appWindow.Resize({saved.width, saved.height});
        if (saved.maximized) {
            if (auto presenter = appWindow.Presenter().try_as<Microsoft::UI::Windowing::OverlappedPresenter>()) presenter.Maximize();
        }
    }

    setupTitleBar();
    rebuildToolsMenu();
    rebuildWindowMenu();
    startSettingsWatcher();

    Closed([this](auto&&, auto&&) {
        isClosing_ = true;
        saveWindowState();
    });
    RootGrid().ActualThemeChanged([this](auto&&, auto&&) { applyThemeToChrome(); });
    workspace_.onChange = [this]() { render(); };

    auto dispatcher = DispatcherQueue();
    auto weakSelf = get_weak();
    jobQueue_.setOnChange([weakSelf, dispatcher]() {
        dispatcher.TryEnqueue([weakSelf]() { if (auto strong = weakSelf.get()) strong->renderJobsStrip(); });
    });

    leftItems_ = single_threaded_observable_vector<Windows::Foundation::IInspectable>();
    rightItems_ = single_threaded_observable_vector<Windows::Foundation::IInspectable>();
    auto configureFileListView = [](ListView const& lv) {
        if (auto transitions = lv.ItemContainerTransitions()) {
            transitions.Clear();
        }
        Style st{xaml_typename<ListViewItem>()};
        st.Setters().Append(Setter{FrameworkElement::MinHeightProperty(), box_value(0.0)});
        st.Setters().Append(Setter{Control::PaddingProperty(), box_value(Thickness{0.0, 0.0, 0.0, 0.0})});
        st.Setters().Append(Setter{FrameworkElement::MarginProperty(), box_value(Thickness{0.0, 0.0, 0.0, 0.0})});
        st.Setters().Append(Setter{Control::HorizontalContentAlignmentProperty(), box_value(HorizontalAlignment::Stretch)});
        st.Setters().Append(Setter{Control::VerticalContentAlignmentProperty(), box_value(VerticalAlignment::Center)});
        lv.ItemContainerStyle(st);
    };
    configureFileListView(LeftListView());
    configureFileListView(RightListView());
    LeftListView().ItemsSource(leftItems_);
    RightListView().ItemsSource(rightItems_);

    applyColumnWidths();
    applyRowSpacing();
    applyTheme();

    // Assign native WinUI 3 horizontal resize cursors to primary draggable splitters up front
    {
        auto ewCursor = Microsoft::UI::Input::InputSystemCursor::Create(
            Microsoft::UI::Input::InputSystemCursorShape::SizeWestEast);
        auto setSplitterCursor = [&](UIElement const& el) {
            if (auto prot = el.try_as<Microsoft::UI::Xaml::IUIElementProtected>()) {
                prot.ProtectedCursor(ewCursor);
            }
        };
        setSplitterCursor(CenterSideSplitter());
        setSplitterCursor(LeftTreeSplitter());
        setSplitterCursor(RightTreeSplitter());
    }

    LeftPaneGrid().AddHandler(
        UIElement::PointerPressedEvent(),
        box_value(PointerEventHandler([this](auto&&, auto&&) {
            if (workspace_.activeSide() != blitter::model::Side::Left) {
                workspace_.activate(blitter::model::Side::Left);
            }
        })),
        true);
    RightPaneGrid().AddHandler(
        UIElement::PointerPressedEvent(),
        box_value(PointerEventHandler([this](auto&&, auto&&) {
            if (workspace_.activeSide() != blitter::model::Side::Right) {
                workspace_.activate(blitter::model::Side::Right);
            }
        })),
        true);

    // Create embedded Scintilla editor panes for Left & Right sides
    leftEditor_ = std::make_unique<blitter::editor::EditorPaneController>(LeftEditorHost(), DispatcherQueue(), hwnd_);
    rightEditor_ = std::make_unique<blitter::editor::EditorPaneController>(RightEditorHost(), DispatcherQueue(), hwnd_);
    auto wireEditor = [this](blitter::model::Side side, blitter::editor::EditorPaneController* ed) {
        if (!ed) return;
        ed->onTabsChanged = [this, side]() { renderTabBar(side); syncEditorMenuStates(); };
        ed->onLastTabClosed = [this, side]() {
            if (workspace_.paneMode(side) == blitter::model::PaneMode::Editor) {
                workspace_.setPaneMode(side, blitter::model::PaneMode::Files);
                saveWindowState();
            }
        };
        ed->onFocused = [this, side]() {
            if (workspace_.activeSide() != side) {
                workspace_.activate(side);
            }
        };
        ed->onRequestFind = [this, side]() { workspace_.activate(side); showEditorFindWindow(false); };
        ed->onRequestReplace = [this, side]() { workspace_.activate(side); showEditorFindWindow(true); };
        ed->onRequestOutput = [this]() { toggleOutputPane(); };
        ed->setFollowSelectionChecked(editorFollowSelection_);
        ed->onFollowSelectionToggled = [this](bool enabled) { setEditorFollowSelection(enabled); };
    };
    wireEditor(blitter::model::Side::Left, leftEditor_.get());
    wireEditor(blitter::model::Side::Right, rightEditor_.get());
    buildEditorMenus();
    syncEditorsThemeAndFont();

    followPreviewTimer_ = DispatcherQueue().CreateTimer();
    followPreviewTimer_.Interval(std::chrono::milliseconds(120));
    followPreviewTimer_.IsRepeating(false);
    followPreviewTimer_.Tick([weakSelf](auto&&, auto&&) {
        if (auto strong = weakSelf.get()) {
            strong->executeEditorFollowPreview();
        }
    });

    FontFamily monoInit{hstring(monoFontFamilyName_)};
    LeftQuickFilterText().FontFamily(monoInit);
    RightQuickFilterText().FontFamily(monoInit);
    auto hookPathBox = [this](ComboBox const& box) {
        box.Loaded([this](auto&&, auto&&) { applyPathBoxStyling(); });
        box.GotFocus([this](auto&&, auto&&) { applyPathBoxStyling(); });
    };
    hookPathBox(LeftPathBox());
    hookPathBox(RightPathBox());
    applyPathBoxStyling();
    populateTreeRoots(LeftTreeView());
    populateTreeRoots(RightTreeView());

    loadSideAsync(blitter::model::Side::Left, workspace_.state(blitter::model::Side::Left).location);
    loadSideAsync(blitter::model::Side::Right, workspace_.state(blitter::model::Side::Right).location);
    updateWindowTitle();
    render();
    if (App::selfTestMode()) {
        DispatcherQueue().TryEnqueue([weakSelf]() {
            if (auto strong = weakSelf.get()) strong->runSelfTest();
        });
    }
}

MainWindow::~MainWindow() {
    if (followPreviewTimer_) followPreviewTimer_.Stop();
    if (followPreviewGen_) followPreviewGen_->fetch_add(1, std::memory_order_relaxed);
    closeEditorToolWindows();
    if (outputCancel_) outputCancel_->store(true, std::memory_order_relaxed);
    if (leftEditor_) leftEditor_->shutdown();
    if (rightEditor_) rightEditor_->shutdown();
    settingsWatcher_.stop();
    leftWatcher_.stop();
    rightWatcher_.stop();
    if (leftCancel_) leftCancel_->cancel();
    if (rightCancel_) rightCancel_->cancel();
    if (searchCancel_) searchCancel_->cancel();
}

void MainWindow::setupTitleBar() {
    ExtendsContentIntoTitleBar(true);
    SetTitleBar(TitleBarRow());
    wchar_t exePath[MAX_PATH]{};
    if (GetModuleFileNameW(nullptr, exePath, MAX_PATH) > 0) {
        const std::wstring pngPath = blitter::core::Paths::join(blitter::core::Paths::parent(exePath), L"BlitterApp.png");
        std::ifstream in(pngPath, std::ios::binary);
        if (in.is_open()) {
            std::vector<std::uint8_t> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
            if (!bytes.empty()) {
                auto loadIcon = [](winrt::weak_ref<MainWindow> weakSelf, std::vector<std::uint8_t> data) -> winrt::fire_and_forget {
                    try {
                        Windows::Storage::Streams::InMemoryRandomAccessStream mem;
                        Windows::Storage::Streams::DataWriter writer(mem);
                        writer.WriteBytes(data);
                        co_await writer.StoreAsync();
                        writer.DetachStream();
                        mem.Seek(0);
                        if (auto strong = weakSelf.get(); strong && !strong->isClosing_) {
                            Microsoft::UI::Xaml::Media::Imaging::BitmapImage bmp;
                            bmp.SetSource(mem);
                            strong->TitleBarIcon().Source(bmp);
                        }
                    } catch (...) {
                    }
                };
                loadIcon(get_weak(), std::move(bytes));
            }
        }
    }
    if (auto appWindow = AppWindow()) {
        appWindow.TitleBar().PreferredHeightOption(Microsoft::UI::Windowing::TitleBarHeightOption::Tall);
    }
    TitleBarRow().SizeChanged([this](auto&&, auto&&) { updateTitleBarRegions(); });
    TitleToolBar().SizeChanged([this](auto&&, auto&&) { updateTitleBarRegions(); });
}

void MainWindow::updateTitleBarRegions() {
    auto appWindow = AppWindow();
    if (!appWindow || !RootGrid().XamlRoot()) return;
    const double scale = RootGrid().XamlRoot().RasterizationScale();
    const double rightInset = appWindow.TitleBar().RightInset() / scale;
    if (rightInset > 0) CaptionInset().Width(rightInset);

    std::vector<Windows::Graphics::RectInt32> rects;
    auto addPassthrough = [&](FrameworkElement const& el) {
        if (!el || el.Visibility() != Visibility::Visible || el.ActualWidth() <= 0 || el.ActualHeight() <= 0) return;
        const auto pt = el.TransformToVisual(nullptr).TransformPoint({0, 0});
        rects.push_back(Windows::Graphics::RectInt32{
            static_cast<int32_t>(std::floor(pt.X * scale)),
            static_cast<int32_t>(std::floor(pt.Y * scale)),
            static_cast<int32_t>(std::ceil(el.ActualWidth() * scale)),
            static_cast<int32_t>(std::ceil(el.ActualHeight() * scale)),
        });
    };
    addPassthrough(MainMenuBar());
    addPassthrough(TitleToolBar());
    addPassthrough(ElevateButton());

    auto nonClient = Microsoft::UI::Input::InputNonClientPointerSource::GetForWindowId(appWindow.Id());
    nonClient.SetRegionRects(Microsoft::UI::Input::NonClientRegionKind::Passthrough, rects);
}

void MainWindow::selectThemeScheme(const std::wstring& schemeId) {
    auto s = workspace_.settings();
    s.theme.light = schemeId;
    s.theme.dark = schemeId;
    workspace_.setSettings(std::move(s));
    applyTheme();
    saveWindowState();
}

void MainWindow::saveWindowState() {
    if (App::selfTestMode()) return;
    blitter::core::AppWindowState st;
    if (auto appWindow = AppWindow()) {
        if (auto presenter = appWindow.Presenter().try_as<Microsoft::UI::Windowing::OverlappedPresenter>()) {
            st.maximized = (presenter.State() == Microsoft::UI::Windowing::OverlappedPresenterState::Maximized);
        }
        const auto pos = appWindow.Position();
        const auto sz = appWindow.Size();
        st.x = pos.X; st.y = pos.Y; st.width = sz.Width; st.height = sz.Height;
    }
    st.leftPath = workspace_.state(blitter::model::Side::Left).location;
    st.rightPath = workspace_.state(blitter::model::Side::Right).location;
    st.activeSide = (workspace_.activeSide() == blitter::model::Side::Right) ? L"right" : L"left";
    st.showHidden = workspace_.showsHiddenFiles();
    st.fontSize = fontSize_;
    st.fontFamily = fontFamilyName_;
    st.monoFontFamily = monoFontFamilyName_;
    st.rowSpacing = rowSpacing_;
    st.themeLight = workspace_.settings().theme.light;
    st.themeDark = workspace_.settings().theme.dark;
    st.leftTreeWidth = LeftTreeCol().Width().Value;
    st.rightTreeWidth = RightTreeCol().Width().Value;
    st.colSizeWidth = colSizeWidth_;
    st.colModWidth = colModWidth_;
    st.colKindWidth = colKindWidth_;
    st.colGitWidth = colGitWidth_;
    st.leftRecent = workspace_.state(blitter::model::Side::Left).recentFolders;
    st.rightRecent = workspace_.state(blitter::model::Side::Right).recentFolders;
    if (hasCustomFavorites_) {
        st.hasSavedFavorites = true;
        st.favoriteFolders = workspace_.settings().favoriteFolders;
    }
    for (std::size_t i = 0; i < workspace_.tabCount(blitter::model::Side::Left); ++i) {
        st.leftTabs.push_back(workspace_.tabState(blitter::model::Side::Left, i).location);
    }
    for (std::size_t i = 0; i < workspace_.tabCount(blitter::model::Side::Right); ++i) {
        st.rightTabs.push_back(workspace_.tabState(blitter::model::Side::Right, i).location);
    }
    st.leftActiveTab = static_cast<int>(workspace_.activeTabIndex(blitter::model::Side::Left));
    st.rightActiveTab = static_cast<int>(workspace_.activeTabIndex(blitter::model::Side::Right));
    st.leftPaneMode = (workspace_.paneMode(blitter::model::Side::Left) == blitter::model::PaneMode::Editor) ? L"editor" : L"files";
    st.rightPaneMode = (workspace_.paneMode(blitter::model::Side::Right) == blitter::model::PaneMode::Editor) ? L"editor" : L"files";
    switch (workspace_.splitLayout()) {
        case blitter::model::SplitLayoutMode::SingleLeft: st.splitLayout = L"single_left"; break;
        case blitter::model::SplitLayoutMode::SingleRight: st.splitLayout = L"single_right"; break;
        default: st.splitLayout = L"dual"; break;
    }
    st.splitRatioFilesFiles = workspace_.splitRatioFor(blitter::model::PaneMode::Files, blitter::model::PaneMode::Files);
    st.splitRatioFilesEditor = workspace_.splitRatioFor(blitter::model::PaneMode::Files, blitter::model::PaneMode::Editor);
    st.splitRatioEditorFiles = workspace_.splitRatioFor(blitter::model::PaneMode::Editor, blitter::model::PaneMode::Files);
    st.splitRatioEditorEditor = workspace_.splitRatioFor(blitter::model::PaneMode::Editor, blitter::model::PaneMode::Editor);
    st.hasEditorFollowSelection = true;
    st.editorFollowSelection = editorFollowSelection_;
    blitter::core::StateStore::save(st);
}

void MainWindow::showInfoDialog(const std::wstring& title, const std::wstring& message) {
    ContentDialog dlg;
    dlg.XamlRoot(RootGrid().XamlRoot());
    dlg.Title(box_value(hstring(title)));
    dlg.Content(box_value(hstring(message)));
    dlg.CloseButtonText(L"OK");
    dlg.ShowAsync();
}

void MainWindow::applyTheme() {
    const auto activeId = lowerStr(workspace_.settings().theme.dark);

    const bool highContrast = Windows::UI::ViewManagement::AccessibilitySettings{}.HighContrast();
    const auto schemeOpt = highContrast ? std::nullopt : blitter::model::ThemeCatalog::findBuiltIn(activeId);

    const bool sysDark = (Application::Current().RequestedTheme() == ApplicationTheme::Dark);
    const ElementTheme target = schemeOpt.has_value()
        ? (schemeOpt->isDark ? ElementTheme::Dark : ElementTheme::Light)
        : (activeId == L"light" ? ElementTheme::Light : (activeId == L"dark" ? ElementTheme::Dark : ElementTheme::Default));
    const bool effectiveDark = (target == ElementTheme::Default) ? sysDark : (target == ElementTheme::Dark);

    resolvedTheme_ = blitter::model::ThemeCatalog::resolve(workspace_.settings().theme, effectiveDark);

    auto resources = Application::Current().Resources();
    for (const auto& k : kWinUiThemeKeys) {
        if (schemeOpt.has_value()) {
            const auto c = schemeOpt->base[static_cast<std::size_t>(k.baseIndex)];
            resources.Insert(box_value(k.key), SolidColorBrush(Windows::UI::ColorHelper::FromArgb(k.alpha, c.r, c.g, c.b)));
        } else {
            resources.TryRemove(box_value(k.key));
        }
    }

    if (schemeOpt.has_value()) {
        RootGrid().Background(makeBrush(schemeOpt->base[0]));
    } else {
        RootGrid().ClearValue(Panel::BackgroundProperty());
    }

    // Force WinUI to re-resolve control theme dictionaries by stepping through the opposite theme first (pserv6 technique)
    RootGrid().RequestedTheme(effectiveDark ? ElementTheme::Light : ElementTheme::Dark);
    RootGrid().RequestedTheme(target);

    // Re-attach MicaBackdrop so its tint tracks the new theme
    SystemBackdrop(nullptr);
    SystemBackdrop(Microsoft::UI::Xaml::Media::MicaBackdrop{});

    applyThemeToChrome();
    applyPathBoxStyling();
    syncEditorsThemeAndFont();
    leftForceRefresh_ = true;
    rightForceRefresh_ = true;
    render();
}

void MainWindow::applyThemeToChrome() {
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

    auto mix = [&](int percent) {
        auto ch = [percent](uint8_t a, uint8_t b) {
            return static_cast<uint8_t>((a * (100 - percent) + b * percent) / 100);
        };
        return Windows::UI::ColorHelper::FromArgb(255, ch(pageCol.R, textCol.R), ch(pageCol.G, textCol.G), ch(pageCol.B, textCol.B));
    };

    if (auto appWindow = AppWindow()) {
        auto titleBar = appWindow.TitleBar();
        titleBar.ButtonBackgroundColor(Windows::UI::Colors::Transparent());
        titleBar.ButtonInactiveBackgroundColor(Windows::UI::Colors::Transparent());
        titleBar.ButtonForegroundColor(textCol);
        titleBar.ButtonInactiveForegroundColor(mix(50));
        titleBar.ButtonHoverForegroundColor(textCol);
        titleBar.ButtonHoverBackgroundColor(mix(12));
        titleBar.ButtonPressedForegroundColor(textCol);
        titleBar.ButtonPressedBackgroundColor(mix(20));
    }

    if (hwnd_) {
        const BOOL darkFlag = isDark ? TRUE : FALSE;
        DwmSetWindowAttribute(hwnd_, DWMWA_USE_IMMERSIVE_DARK_MODE, &darkFlag, sizeof(darkFlag));
    }
}

void MainWindow::applyPathBoxStyling() {
    FontFamily uiFont{hstring(fontFamilyName_.empty() ? L"Segoe UI" : fontFamilyName_)};
    auto surfaceBrush = Application::Current().Resources().TryLookup(box_value(L"TextControlBackgroundFocused")).try_as<Brush>();
    auto hoverBrush = Application::Current().Resources().TryLookup(box_value(L"ComboBoxBackground")).try_as<Brush>();
    auto textBrush = Application::Current().Resources().TryLookup(box_value(L"TextFillColorPrimaryBrush")).try_as<Brush>();

    auto styleOne = [&](ComboBox const& box) {
        box.FontFamily(uiFont);
        auto res = box.Resources();
        res.Insert(box_value(L"ContentControlThemeFontFamily"), uiFont);
        if (surfaceBrush) {
            box.Background(surfaceBrush);
            res.Insert(box_value(L"ComboBoxBackground"), surfaceBrush);
            res.Insert(box_value(L"ComboBoxBackgroundPointerOver"), hoverBrush ? hoverBrush : surfaceBrush);
            res.Insert(box_value(L"ComboBoxBackgroundPressed"), surfaceBrush);
            res.Insert(box_value(L"ComboBoxBackgroundFocused"), surfaceBrush);
            res.Insert(box_value(L"ComboBoxDropDownBackground"), surfaceBrush);
            res.Insert(box_value(L"TextControlBackground"), surfaceBrush);
            res.Insert(box_value(L"TextControlBackgroundPointerOver"), surfaceBrush);
            res.Insert(box_value(L"TextControlBackgroundFocused"), surfaceBrush);
        }
        if (textBrush) {
            box.Foreground(textBrush);
            res.Insert(box_value(L"ComboBoxForeground"), textBrush);
            res.Insert(box_value(L"TextControlForeground"), textBrush);
            res.Insert(box_value(L"TextControlForegroundFocused"), textBrush);
        }
        if (auto tb = findDescendantTextBox(box)) {
            tb.FontFamily(uiFont);
            if (surfaceBrush) tb.Background(surfaceBrush);
            if (textBrush) tb.Foreground(textBrush);
        }
    };
    styleOne(LeftPathBox());
    styleOne(RightPathBox());
    if (surfaceBrush) {
        LeftBreadcrumbBar().Background(surfaceBrush);
        RightBreadcrumbBar().Background(surfaceBrush);
    }
    leftBreadcrumbSignature_.clear();
    rightBreadcrumbSignature_.clear();
    renderBreadcrumbs(blitter::model::Side::Left);
    renderBreadcrumbs(blitter::model::Side::Right);
}

bool MainWindow::isFavoriteFolder(const std::wstring& path) const {
    const std::wstring norm = lowerStr(blitter::core::Paths::normalize(path));
    if (norm.empty()) return false;
    for (const auto& fav : workspace_.settings().favoriteFolders) {
        const auto parsed = parseFavoriteEntry(fav);
        if (lowerStr(parsed.path) == norm) return true;
    }
    return false;
}

void MainWindow::setFavoriteFolders(std::vector<std::wstring> folders, bool persist) {
    auto s = workspace_.settings();
    s.favoriteFolders = std::move(folders);
    workspace_.setSettings(std::move(s));
    hasCustomFavorites_ = true;
    populateTreeRoots(LeftTreeView());
    populateTreeRoots(RightTreeView());
    leftBreadcrumbSignature_.clear();
    rightBreadcrumbSignature_.clear();
    renderBreadcrumbs(blitter::model::Side::Left);
    renderBreadcrumbs(blitter::model::Side::Right);
    if (persist) saveWindowState();
}

void MainWindow::toggleFavoriteFolder(const std::wstring& path) {
    const std::wstring norm = blitter::core::Paths::normalize(path);
    const std::wstring normLow = lowerStr(norm);
    if (normLow.empty()) return;

    auto favs = workspace_.settings().favoriteFolders;
    auto it = std::find_if(favs.begin(), favs.end(), [&](const std::wstring& f) {
        return lowerStr(parseFavoriteEntry(f).path) == normLow;
    });
    if (it != favs.end()) {
        favs.erase(it);
    } else {
        favs.push_back(norm);
    }
    setFavoriteFolders(std::move(favs), true);
}

void MainWindow::renderBreadcrumbs(blitter::model::Side side) {
    const bool isLeft = (side == blitter::model::Side::Left);
    const std::wstring loc = blitter::core::Paths::normalize(workspace_.state(side).location);
    const bool isFav = isFavoriteFolder(loc);

    auto favIcon = isLeft ? LeftFavoriteIcon() : RightFavoriteIcon();
    auto favBtn = isLeft ? LeftFavoriteButton() : RightFavoriteButton();
    favIcon.Glyph(isFav ? L"\uE735" : L"\uE734");
    if (isFav) {
        if (auto accent = Application::Current().Resources().TryLookup(box_value(L"AccentTextFillColorPrimaryBrush")).try_as<Brush>()) {
            favIcon.Foreground(accent);
        }
        ToolTipService::SetToolTip(favBtn, box_value(L"Remove from Favorites"));
    } else {
        favIcon.ClearValue(IconElement::ForegroundProperty());
        ToolTipService::SetToolTip(favBtn, box_value(L"Add to Favorites"));
    }

    auto& sig = isLeft ? leftBreadcrumbSignature_ : rightBreadcrumbSignature_;
    const std::wstring nextSig = loc + L"|" + fontFamilyName_ + L"|" + (isFav ? L"1" : L"0");
    if (sig == nextSig) return;
    sig = nextSig;

    auto stack = isLeft ? LeftBreadcrumbStack() : RightBreadcrumbStack();
    stack.Children().Clear();

    // Split path into clickable ancestor segments (supports C:\a\b and \\server\share\a\b)
    std::vector<std::pair<std::wstring, std::wstring>> segments;
    if (loc.size() >= 2 && loc[0] == L'\\' && loc[1] == L'\\') {
        const auto s1 = loc.find(L'\\', 2);
        const auto s2 = (s1 != std::wstring::npos) ? loc.find(L'\\', s1 + 1) : std::wstring::npos;
        const std::wstring uncRoot = (s2 != std::wstring::npos) ? loc.substr(0, s2) : loc;
        segments.emplace_back(uncRoot, uncRoot);
        if (s2 != std::wstring::npos) {
            std::wstring cur = uncRoot;
            std::size_t pos = s2 + 1;
            while (pos < loc.size()) {
                const auto next = loc.find(L'\\', pos);
                const auto part = (next == std::wstring::npos) ? loc.substr(pos) : loc.substr(pos, next - pos);
                if (!part.empty()) {
                    cur += L"\\" + part;
                    segments.emplace_back(part, cur);
                }
                if (next == std::wstring::npos) break;
                pos = next + 1;
            }
        }
    } else if (loc.size() >= 2 && loc[1] == L':') {
        const std::wstring driveRoot = loc.substr(0, 2) + L"\\";
        segments.emplace_back(driveRoot, driveRoot);
        std::wstring cur = driveRoot;
        std::size_t pos = (loc.size() > 2 && loc[2] == L'\\') ? 3 : 2;
        while (pos < loc.size()) {
            const auto next = loc.find(L'\\', pos);
            const auto part = (next == std::wstring::npos) ? loc.substr(pos) : loc.substr(pos, next - pos);
            if (!part.empty()) {
                cur = blitter::core::Paths::join(cur, part);
                segments.emplace_back(part, cur);
            }
            if (next == std::wstring::npos) break;
            pos = next + 1;
        }
    } else if (!loc.empty()) {
        segments.emplace_back(loc, loc);
    }

    FontFamily uiFont{hstring(fontFamilyName_.empty() ? L"Segoe UI" : fontFamilyName_)};
    auto transparent = SolidColorBrush(Windows::UI::Colors::Transparent());

    for (std::size_t i = 0; i < segments.size(); ++i) {
        if (i > 0) {
            FontIcon sep;
            sep.Glyph(L"\uE76C");
            sep.FontSize(9);
            sep.Opacity(0.5);
            sep.VerticalAlignment(VerticalAlignment::Center);
            sep.Margin({1, 0, 1, 0});
            stack.Children().Append(sep);
        }
        const bool isLast = (i + 1 == segments.size());
        Button segBtn;
        segBtn.Content(box_value(hstring(segments[i].first)));
        segBtn.FontFamily(uiFont);
        segBtn.FontSize(12.5);
        segBtn.FontWeight(isLast ? Windows::UI::Text::FontWeights::SemiBold() : Windows::UI::Text::FontWeights::Normal());
        segBtn.Background(transparent);
        segBtn.BorderThickness({0, 0, 0, 0});
        segBtn.Padding({5, 2, 5, 2});
        segBtn.MinHeight(24);
        segBtn.VerticalAlignment(VerticalAlignment::Center);
        ToolTipService::SetToolTip(segBtn, box_value(hstring(segments[i].second)));
        const std::wstring targetPath = segments[i].second;
        segBtn.Click([this, side, targetPath](auto&&, auto&&) {
            workspace_.activate(side);
            if (lowerStr(blitter::core::Paths::normalize(workspace_.state(side).location)) != lowerStr(targetPath)) {
                const auto dest = workspace_.navigate(side, targetPath);
                loadSideAsync(side, dest);
            }
        });
        stack.Children().Append(segBtn);
    }
}

void MainWindow::enterPathEditMode(blitter::model::Side side) {
    workspace_.activate(side);
    const bool isLeft = (side == blitter::model::Side::Left);
    auto bar = isLeft ? LeftBreadcrumbBar() : RightBreadcrumbBar();
    auto box = isLeft ? LeftPathBox() : RightPathBox();

    bar.Visibility(Visibility::Collapsed);
    box.Visibility(Visibility::Visible);
    updatingPathBox_ = true;
    box.Text(hstring(workspace_.state(side).location));
    updatingPathBox_ = false;
    box.Focus(FocusState::Programmatic);
    applyPathBoxStyling();
    auto dispatcher = DispatcherQueue();
    dispatcher.TryEnqueue([box]() {
        if (auto tb = findDescendantTextBox(box)) {
            tb.Focus(FocusState::Programmatic);
            tb.SelectAll();
        }
    });
}

void MainWindow::exitPathEditMode(blitter::model::Side side) {
    const bool isLeft = (side == blitter::model::Side::Left);
    auto bar = isLeft ? LeftBreadcrumbBar() : RightBreadcrumbBar();
    auto box = isLeft ? LeftPathBox() : RightPathBox();
    box.Visibility(Visibility::Collapsed);
    bar.Visibility(Visibility::Visible);
}

void MainWindow::showPathDropdown(blitter::model::Side side) {
    workspace_.activate(side);
    const bool isLeft = (side == blitter::model::Side::Left);
    const auto& st = workspace_.state(side);
    const std::wstring curNorm = lowerStr(blitter::core::Paths::normalize(st.location));

    // Helper: true if `candidateLow` is the current path or an ancestor of it (already in clickable breadcrumbs).
    auto isSameOrAncestorOfCurrent = [&](const std::wstring& candidateLow) -> bool {
        if (candidateLow == curNorm) return true;
        if (curNorm.size() > candidateLow.size() && curNorm.starts_with(candidateLow)) {
            if (!candidateLow.empty() && (candidateLow.back() == L'\\' || curNorm[candidateLow.size()] == L'\\')) {
                return true;
            }
        }
        return false;
    };

    MenuFlyout flyout;
    std::unordered_set<std::wstring> shownPaths;

    // 1. Favorites section
    const auto& favs = workspace_.settings().favoriteFolders;
    if (!favs.empty()) {
        MenuFlyoutItem hdr;
        hdr.Text(L"Favorites");
        hdr.IsEnabled(false);
        flyout.Items().Append(hdr);

        for (const auto& rawFav : favs) {
            const auto parsed = parseFavoriteEntry(rawFav);
            const std::wstring low = lowerStr(parsed.path);
            if (low.empty() || !shownPaths.insert(low).second) continue;
            const std::wstring label = (parsed.name == parsed.path) ? parsed.path : (parsed.name + L"   (" + parsed.path + L")");
            flyout.Items().Append(makeFlyoutItem(label.c_str(), L"\uE735", [this, side, target = parsed.path]() {
                const auto dest = workspace_.navigate(side, target);
                loadSideAsync(side, dest);
            }));
        }
    }

    // 2. Smart Recent section (only paths different from current & its ancestors, and not already in Favorites)
    std::vector<std::wstring> distinctRecent;
    for (const auto& rec : st.recentFolders) {
        const std::wstring norm = blitter::core::Paths::normalize(rec);
        const std::wstring low = lowerStr(norm);
        if (low.empty() || isSameOrAncestorOfCurrent(low) || shownPaths.contains(low)) continue;
        shownPaths.insert(low);
        distinctRecent.push_back(norm);
    }
    if (!distinctRecent.empty()) {
        if (flyout.Items().Size() > 0) flyout.Items().Append(MenuFlyoutSeparator{});
        MenuFlyoutItem hdr;
        hdr.Text(L"Recent Locations");
        hdr.IsEnabled(false);
        flyout.Items().Append(hdr);
        for (const auto& rec : distinctRecent) {
            flyout.Items().Append(makeFlyoutItem(rec.c_str(), L"\uE81C", [this, side, rec]() {
                const auto dest = workspace_.navigate(side, rec);
                loadSideAsync(side, dest);
            }));
        }
    }

    // 3. Actions footer
    if (flyout.Items().Size() > 0) flyout.Items().Append(MenuFlyoutSeparator{});
    const bool isFav = isFavoriteFolder(st.location);
    flyout.Items().Append(makeFlyoutItem(
        isFav ? L"Remove Current Folder from Favorites" : L"Add Current Folder to Favorites",
        isFav ? L"\uE735" : L"\uE734",
        [this, loc = st.location]() { toggleFavoriteFolder(loc); }));
    flyout.Items().Append(makeFlyoutItem(L"Edit Path\u2026 (Ctrl+L)", L"\uE70F", [this, side]() {
        enterPathEditMode(side);
    }));
    flyout.Items().Append(makeFlyoutItem(L"Manage Favorites\u2026", L"\uE713", [this]() {
        openSettingsWindow(1);
    }));

    FlyoutShowOptions opts;
    opts.Placement(FlyoutPlacementMode::BottomEdgeAlignedRight);
    flyout.ShowAt(isLeft ? LeftPathDropdownButton() : RightPathDropdownButton(), opts);
}

void MainWindow::applyColumnWidths() {
    const GridLength sz{showSizeCol_ ? colSizeWidth_ : 0.0, GridUnitType::Pixel};
    const GridLength mod{showModCol_ ? colModWidth_ : 0.0, GridUnitType::Pixel};
    const GridLength kind{showKindCol_ ? colKindWidth_ : 0.0, GridUnitType::Pixel};
    const GridLength attr{showAttrCol_ ? colAttrWidth_ : 0.0, GridUnitType::Pixel};
    const GridLength git{showGitCol_ ? colGitWidth_ : 0.0, GridUnitType::Pixel};

    LeftSizeCol().Width(sz);
    LeftModCol().Width(mod);
    LeftKindCol().Width(kind);
    LeftAttrCol().Width(attr);
    LeftGitCol().Width(git);

    RightSizeCol().Width(sz);
    RightModCol().Width(mod);
    RightKindCol().Width(kind);
    RightAttrCol().Width(attr);
    RightGitCol().Width(git);

    auto updateRows = [&](Windows::Foundation::Collections::IObservableVector<Windows::Foundation::IInspectable> const& list) {
        if (!list) return;
        for (auto const& obj : list) {
            if (auto vm = obj.try_as<BlitterApp::FileEntryViewModel>()) {
                vm.SizeColWidth(sz);
                vm.ModColWidth(mod);
                vm.KindColWidth(kind);
                vm.AttrColWidth(attr);
                vm.GitColWidth(git);
            }
        }
    };
    updateRows(leftItems_);
    updateRows(rightItems_);
}

void MainWindow::updateSortHeaders(blitter::model::Side side) {
    const auto& sort = workspace_.state(side).sort;
    const bool isLeft = (side == blitter::model::Side::Left);
    const std::wstring arrow = sort.ascending ? L" \u25B2" : L" \u25BC";

    auto setHeader = [&](Button const& btn, const wchar_t* label, blitter::model::SortColumn col) {
        const bool active = (sort.column == col);
        btn.Content(box_value(hstring(active ? (std::wstring(label) + arrow) : std::wstring(label))));
        btn.FontWeight(active ? Windows::UI::Text::FontWeights::SemiBold() : Windows::UI::Text::FontWeights::Normal());
    };

    setHeader(isLeft ? LeftNameHeader() : RightNameHeader(), L"Name", blitter::model::SortColumn::Name);
    setHeader(isLeft ? LeftSizeHeader() : RightSizeHeader(), L"Size", blitter::model::SortColumn::Size);
    setHeader(isLeft ? LeftModHeader() : RightModHeader(), L"Modified", blitter::model::SortColumn::Modified);
    setHeader(isLeft ? LeftKindHeader() : RightKindHeader(), L"Kind", blitter::model::SortColumn::Kind);
}

void MainWindow::updateTreeFontRecursive(Windows::Foundation::Collections::IObservableVector<BlitterApp::FolderNodeViewModel> const& nodes) {
    if (!nodes) return;
    FontFamily ff{hstring(fontFamilyName_)};
    for (auto const& node : nodes) {
        node.FontSize(fontSize_);
        node.FontFamily(ff);
        updateTreeFontRecursive(node.Children());
    }
}

void MainWindow::adjustFontSize(double delta) { setFontSize(fontSize_ + delta); }

void MainWindow::setFontSize(double newSize) {
    const double clamped = std::clamp(newSize, 8.0, 28.0);
    if (clamped == fontSize_) return;
    fontSize_ = clamped;
    if (auto leftRoots = LeftTreeView().ItemsSource().try_as<Windows::Foundation::Collections::IObservableVector<BlitterApp::FolderNodeViewModel>>()) updateTreeFontRecursive(leftRoots);
    if (auto rightRoots = RightTreeView().ItemsSource().try_as<Windows::Foundation::Collections::IObservableVector<BlitterApp::FolderNodeViewModel>>()) updateTreeFontRecursive(rightRoots);

    auto updateRows = [&](Windows::Foundation::Collections::IObservableVector<Windows::Foundation::IInspectable> const& list) {
        if (!list) return;
        for (auto const& obj : list) {
            if (auto vm = obj.try_as<BlitterApp::FileEntryViewModel>()) {
                vm.FontSize(fontSize_);
            }
        }
    };
    updateRows(leftItems_);
    updateRows(rightItems_);

    applyRowSpacing();
    syncEditorsThemeAndFont();
}

void MainWindow::setRowSpacing(const std::wstring& spacing) {
    const std::wstring norm = lowerStr(spacing);
    if (norm != L"low" && norm != L"medium" && norm != L"high") return;
    if (norm == rowSpacing_) return;
    rowSpacing_ = norm;
    applyRowSpacing();
}

void MainWindow::applyRowSpacing() {
    double listMinH = std::max(24.0, fontSize_ + 11.0);
    double vPad = 2.0;
    double treeMinH = std::max(24.0, fontSize_ + 11.0);
    if (rowSpacing_ == L"low") {
        listMinH = std::max(20.0, fontSize_ + 7.0);
        vPad = 1.0;
        treeMinH = std::max(20.0, fontSize_ + 7.0);
    } else if (rowSpacing_ == L"high") {
        listMinH = std::max(32.0, fontSize_ + 19.0);
        vPad = 4.0;
        treeMinH = std::max(32.0, fontSize_ + 19.0);
    }

    const Thickness rowPad{8.0, vPad, 8.0, vPad};
    auto updateRows = [&](Windows::Foundation::Collections::IObservableVector<Windows::Foundation::IInspectable> const& list) {
        if (!list) return;
        for (auto const& obj : list) {
            if (auto vm = obj.try_as<BlitterApp::FileEntryViewModel>()) {
                vm.RowMinHeight(listMinH);
                vm.RowPadding(rowPad);
            }
        }
    };
    updateRows(leftItems_);
    updateRows(rightItems_);

    auto applyTreeDensity = [&](TreeView const& tree) {
        tree.Resources().Insert(box_value(L"TreeViewItemMinHeight"), box_value(treeMinH));
        tree.Resources().Insert(box_value(L"TreeViewItemPresenterPadding"), box_value(Thickness{0.0, std::max(0.0, vPad - 1.0), 0.0, std::max(0.0, vPad - 1.0)}));
    };
    applyTreeDensity(LeftTreeView());
    applyTreeDensity(RightTreeView());
}

void MainWindow::setFontFamily(const std::wstring& family) {
    if (family.empty() || family == fontFamilyName_) return;
    fontFamilyName_ = family;
    if (auto leftRoots = LeftTreeView().ItemsSource().try_as<Windows::Foundation::Collections::IObservableVector<BlitterApp::FolderNodeViewModel>>()) updateTreeFontRecursive(leftRoots);
    if (auto rightRoots = RightTreeView().ItemsSource().try_as<Windows::Foundation::Collections::IObservableVector<BlitterApp::FolderNodeViewModel>>()) updateTreeFontRecursive(rightRoots);
    FontFamily ff{hstring(fontFamilyName_)};
    auto updateRows = [&](Windows::Foundation::Collections::IObservableVector<Windows::Foundation::IInspectable> const& list) {
        if (!list) return;
        for (auto const& obj : list) {
            if (auto vm = obj.try_as<BlitterApp::FileEntryViewModel>()) {
                vm.FontFamily(ff);
            }
        }
    };
    updateRows(leftItems_);
    updateRows(rightItems_);
    applyPathBoxStyling();
}

void MainWindow::setMonoFontFamily(const std::wstring& family) {
    if (family.empty() || family == monoFontFamilyName_) return;
    monoFontFamilyName_ = family;
    FontFamily mono{hstring(monoFontFamilyName_)};
    LeftQuickFilterText().FontFamily(mono);
    RightQuickFilterText().FontFamily(mono);
    auto updateRows = [&](Windows::Foundation::Collections::IObservableVector<Windows::Foundation::IInspectable> const& list) {
        if (!list) return;
        for (auto const& obj : list) {
            if (auto vm = obj.try_as<BlitterApp::FileEntryViewModel>()) {
                vm.MonoFontFamily(mono);
            }
        }
    };
    updateRows(leftItems_);
    updateRows(rightItems_);
    applyPathBoxStyling();
    syncEditorsThemeAndFont();
}

void MainWindow::populateTreeRoots(TreeView const& tree) {
    auto roots = single_threaded_observable_vector<BlitterApp::FolderNodeViewModel>();
    FontFamily ff{hstring(fontFamilyName_)};

    for (const auto& fav : workspace_.settings().favoriteFolders) {
        const auto parsed = parseFavoriteEntry(fav);
        roots.Append(make<FolderNodeViewModel>(hstring(parsed.name), hstring(parsed.path), L"\uE734", true, fontSize_, ff));
    }
    tree.ItemsSource(roots);

    // Enumerate cloud drives and mounted volumes off the UI thread so sleeping/network drives never stall startup.
    auto dispatcher = DispatcherQueue();
    auto weakSelf = get_weak();
    const double sz = fontSize_;
    const std::wstring ffName = fontFamilyName_;
    const bool isLeftTree = (tree == LeftTreeView());
    std::thread([dispatcher, weakSelf, roots, sz, ffName, isLeftTree]() {
        auto clouds = blitter::core::listCloudRoots();
        auto vols = blitter::core::listVolumes();
        dispatcher.TryEnqueue([weakSelf, roots, clouds = std::move(clouds), vols = std::move(vols), sz, ffName, isLeftTree]() {
            auto strong = weakSelf.get();
            if (!strong || strong->isClosing_) return;
            FontFamily ffBg{hstring(ffName)};
            for (const auto& cloud : clouds) {
                roots.Append(make<FolderNodeViewModel>(hstring(cloud.label), hstring(cloud.path), cloud.isSharePoint ? L"\uE774" : L"\uE753", true, sz, ffBg));
            }
            for (const auto& vol : vols) {
                roots.Append(make<FolderNodeViewModel>(hstring(vol.label), hstring(vol.rootPath), vol.isNetwork ? L"\uE8CE" : L"\uEDA2", true, sz, ffBg));
            }
            const auto side = isLeftTree ? blitter::model::Side::Left : blitter::model::Side::Right;
            strong->syncTreeToPath(side, strong->workspace_.state(side).location);
        });
    }).detach();
}

void MainWindow::syncTreeToPath(blitter::model::Side side, const std::wstring& targetPath) {
    if (targetPath.empty()) return;
    auto tree = (side == blitter::model::Side::Left) ? LeftTreeView() : RightTreeView();
    auto roots = tree.ItemsSource().try_as<Windows::Foundation::Collections::IObservableVector<BlitterApp::FolderNodeViewModel>>();
    if (!roots || roots.Size() == 0) return;

    const std::wstring normTarget = blitter::core::Paths::normalize(targetPath);
    const std::wstring lowerTarget = lowerStr(normTarget);

    // Find the longest-prefix matching root node (prefers Drive/Cloud/Favorite closest to targetPath)
    BlitterApp::FolderNodeViewModel bestRoot{nullptr};
    std::size_t bestLen = 0;
    for (auto const& r : roots) {
        const std::wstring rNorm = blitter::core::Paths::normalize(r.FullPath().c_str());
        const std::wstring rLow = lowerStr(rNorm);
        if (lowerTarget == rLow ||
            (lowerTarget.size() > rLow.size() && lowerTarget.starts_with(rLow) &&
             (rLow.back() == L'\\' || lowerTarget[rLow.size()] == L'\\'))) {
            if (rLow.size() > bestLen) {
                bestLen = rLow.size();
                bestRoot = r;
            }
        }
    }
    if (!bestRoot) return;

    const std::wstring rootPath = blitter::core::Paths::normalize(bestRoot.FullPath().c_str());
    std::vector<std::wstring> segments;
    if (lowerTarget.size() > bestLen) {
        std::wstring rem = normTarget.substr(rootPath.size());
        while (!rem.empty() && rem.front() == L'\\') rem.erase(rem.begin());
        std::size_t pos = 0;
        while (pos < rem.size()) {
            const auto slash = rem.find(L'\\', pos);
            const auto seg = (slash == std::wstring::npos) ? rem.substr(pos) : rem.substr(pos, slash - pos);
            if (!seg.empty()) segments.push_back(seg);
            if (slash == std::wstring::npos) break;
            pos = slash + 1;
        }
    }

    auto dispatcher = DispatcherQueue();
    const bool showHidden = workspace_.showsHiddenFiles();
    const double sz = fontSize_;
    const std::wstring ffName = fontFamilyName_;

    std::thread([dispatcher, tree, bestRoot, rootPath, segments, showHidden, sz, ffName]() {
        // Pre-list subdirectories along each ancestor level PLUS the target folder itself
        // so the target folder also expands to show its own subfolders!
        std::vector<std::pair<std::wstring, std::vector<std::wstring>>> levels;
        std::wstring cur = rootPath;
        for (std::size_t lvl = 0; lvl <= segments.size(); ++lvl) {
            auto outcome = blitter::core::listDirectory(cur);
            std::vector<std::wstring> subs;
            for (const auto& entry : outcome.entries) {
                if (entry.kind == blitter::core::EntryKind::Directory && (showHidden || !entry.isHidden)) {
                    subs.push_back(entry.name);
                }
            }
            std::sort(subs.begin(), subs.end(), [](const auto& a, const auto& b) {
                return blitter::model::Listing::naturalCompare(a, b) < 0;
            });
            levels.emplace_back(cur, std::move(subs));
            if (lvl < segments.size()) {
                cur = blitter::core::Paths::join(cur, segments[lvl]);
            }
        }

        dispatcher.TryEnqueue([dispatcher, tree, bestRoot, segments, levels = std::move(levels), sz, ffName]() {
            FontFamily ff{hstring(ffName)};
            BlitterApp::FolderNodeViewModel node = bestRoot;
            for (std::size_t lvl = 0; lvl < levels.size() && node; ++lvl) {
                if (node.HasUnrealizedChildren() || node.Children().Size() == 0) {
                    node.HasUnrealizedChildren(false);
                    node.Children().Clear();
                    for (const auto& name : levels[lvl].second) {
                        node.Children().Append(make<FolderNodeViewModel>(
                            hstring(name),
                            hstring(blitter::core::Paths::join(levels[lvl].first, name)),
                            L"\uE8B7", true, sz, ff));
                    }
                }
                if (node.Children().Size() > 0) {
                    node.IsExpanded(true);
                    tree.UpdateLayout();
                }
                if (lvl < segments.size()) {
                    const std::wstring segLow = lowerStr(segments[lvl]);
                    BlitterApp::FolderNodeViewModel nextNode{nullptr};
                    for (auto const& ch : node.Children()) {
                        if (lowerStr(ch.Name().c_str()) == segLow) {
                            nextNode = ch;
                            break;
                        }
                    }
                    if (!nextNode) break;
                    node = nextNode;
                }
            }
            if (node) {
                tree.UpdateLayout();
                tree.SelectedItem(node);
                if (auto tvi = tree.ContainerFromItem(node).try_as<TreeViewItem>()) {
                    tvi.IsSelected(true);
                    BringIntoViewOptions opts;
                    opts.VerticalAlignmentRatio(0.35);
                    tvi.StartBringIntoView(opts);
                }
                // Deferred pass after WinUI TreeView finishes realizing newly expanded containers
                std::thread([dispatcher, tree, node]() {
                    std::this_thread::sleep_for(std::chrono::milliseconds(150));
                    dispatcher.TryEnqueue([tree, node]() {
                        tree.UpdateLayout();
                        tree.SelectedItem(node);
                        if (auto tvi = tree.ContainerFromItem(node).try_as<TreeViewItem>()) {
                            tvi.IsSelected(true);
                            BringIntoViewOptions opts;
                            opts.VerticalAlignmentRatio(0.35);
                            tvi.StartBringIntoView(opts);
                        }
                    });
                }).detach();
            }
        });
    }).detach();
}

void MainWindow::updateWindowTitle() {
    const bool elevated = blitter::core::StateStore::isProcessElevated();
    const auto activeLoc = workspace_.state(workspace_.activeSide()).location;
    std::wstring t = L"Blitter " BLITTER_VERSION_WSTR;
    if (!activeLoc.empty()) t += L" \u2014 " + activeLoc;
    if (elevated) t += L" [Administrator]";
    Title(hstring(t));
    rebuildWindowMenu();
}

bool MainWindow::focusChildWindowIfOpen(const std::wstring& key) {
    for (auto& cw : childWindows_) {
        if (cw.key == key && cw.window) {
            cw.window.Activate();
            if (auto native = cw.window.try_as<IWindowNative>()) {
                HWND h = nullptr;
                native->get_WindowHandle(&h);
                if (h) {
                    if (IsIconic(h)) ShowWindow(h, SW_RESTORE);
                    SetForegroundWindow(h);
                }
            }
            return true;
        }
    }
    return false;
}

void MainWindow::registerChildWindow(const std::wstring& key, const std::wstring& label, Microsoft::UI::Xaml::Window const& win) {
    childWindows_.push_back({key, label, win});
    rebuildWindowMenu();
    auto weakSelf = get_weak();
    win.Closed([weakSelf, key](auto&&, auto&&) {
        if (auto strong = weakSelf.get()) {
            auto& vec = strong->childWindows_;
            vec.erase(std::remove_if(vec.begin(), vec.end(), [&](const TrackedChildWindow& cw) { return cw.key == key; }), vec.end());
            strong->rebuildWindowMenu();
        }
    });
}

void MainWindow::rebuildWindowMenu() {
    auto menu = WindowMenu();
    if (!menu) return;
    menu.Items().Clear();

    const auto leftLoc = workspace_.state(blitter::model::Side::Left).location;
    const auto rightLoc = workspace_.state(blitter::model::Side::Right).location;
    const std::wstring mainLabel = L"Main Window  (" + blitter::core::Paths::fileName(leftLoc) + L"  |  " + blitter::core::Paths::fileName(rightLoc) + L")";
    menu.Items().Append(makeFlyoutItem(mainLabel.c_str(), L"\uE737", [this]() { Activate(); }));

    if (!childWindows_.empty()) {
        menu.Items().Append(MenuFlyoutSeparator{});
        for (const auto& cw : childWindows_) {
            menu.Items().Append(makeFlyoutItem(cw.label.c_str(), L"\uE8A7", [w = cw.window]() {
                if (w) w.Activate();
            }));
        }
        menu.Items().Append(MenuFlyoutSeparator{});
        menu.Items().Append(makeFlyoutItem(L"Close All Tool Windows", L"\uE711", [this]() {
            auto copy = childWindows_;
            for (auto& cw : copy) {
                if (cw.window) cw.window.Close();
            }
        }));
    } else {
        menu.Items().Append(MenuFlyoutSeparator{});
        MenuFlyoutItem none;
        none.Text(L"No open Git / Diff windows");
        none.IsEnabled(false);
        menu.Items().Append(none);
    }
    updateTaskbarJumpList();
}

void MainWindow::updateTaskbarJumpList() {
    wchar_t exePathBuf[MAX_PATH]{};
    if (GetModuleFileNameW(nullptr, exePathBuf, MAX_PATH) == 0) return;
    const std::wstring exePath(exePathBuf);

    struct JumpEntry {
        std::wstring title;
        std::wstring args;
    };
    std::vector<JumpEntry> entries;
    const auto leftLoc = workspace_.state(blitter::model::Side::Left).location;
    const auto rightLoc = workspace_.state(blitter::model::Side::Right).location;
    entries.push_back({L"Main: " + leftLoc + L" | " + rightLoc, L"--focus-window \"main\""});
    for (const auto& cw : childWindows_) {
        entries.push_back({cw.label, L"--focus-window \"" + cw.key + L"\""});
    }

    // Update the Windows Taskbar Jump List off the UI thread (AddUserTasks accepts .exe links without registry file associations)
    std::thread([exePath, entries = std::move(entries)]() {
        const HRESULT hrInit = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        ICustomDestinationList* pcdl = nullptr;
        if (SUCCEEDED(CoCreateInstance(CLSID_DestinationList, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&pcdl))) && pcdl) {
            pcdl->SetAppID(L"com.p-nand-q.Blitter");
            UINT minSlots = 0;
            IObjectArray* removed = nullptr;
            if (SUCCEEDED(pcdl->BeginList(&minSlots, IID_PPV_ARGS(&removed)))) {
                if (removed) removed->Release();
                IObjectCollection* poc = nullptr;
                if (SUCCEEDED(CoCreateInstance(CLSID_EnumerableObjectCollection, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&poc))) && poc) {
                    for (const auto& e : entries) {
                        IShellLinkW* psl = nullptr;
                        if (SUCCEEDED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&psl))) && psl) {
                            psl->SetPath(exePath.c_str());
                            psl->SetArguments(e.args.c_str());
                            psl->SetIconLocation(exePath.c_str(), 0);
                            psl->SetDescription(e.title.c_str());
                            IPropertyStore* pps = nullptr;
                            if (SUCCEEDED(psl->QueryInterface(IID_PPV_ARGS(&pps))) && pps) {
                                PROPVARIANT pv{};
                                if (SUCCEEDED(InitPropVariantFromString(e.title.c_str(), &pv))) {
                                    pps->SetValue(PKEY_Title, pv);
                                    pps->Commit();
                                    PropVariantClear(&pv);
                                }
                                pps->Release();
                            }
                            poc->AddObject(psl);
                            psl->Release();
                        }
                    }
                    IObjectArray* poa = nullptr;
                    if (SUCCEEDED(poc->QueryInterface(IID_PPV_ARGS(&poa))) && poa) {
                        pcdl->AddUserTasks(poa);
                        poa->Release();
                    }
                    poc->Release();
                }
                pcdl->CommitList();
            }
            pcdl->Release();
        }
        if (SUCCEEDED(hrInit)) CoUninitialize();
    }).detach();
}

void MainWindow::OnToolbarContextRequested(UIElement const& sender, ContextRequestedEventArgs const& args) {
    MenuFlyout flyout;
    const auto leftLoc = workspace_.state(blitter::model::Side::Left).location;
    const auto rightLoc = workspace_.state(blitter::model::Side::Right).location;
    const std::wstring mainLabel = L"Blitter Main  \u2014  " + leftLoc + L"  |  " + rightLoc;
    flyout.Items().Append(makeFlyoutItem(mainLabel.c_str(), L"\uE737", [this]() { Activate(); }));

    if (!childWindows_.empty()) {
        flyout.Items().Append(MenuFlyoutSeparator{});
        for (const auto& cw : childWindows_) {
            flyout.Items().Append(makeFlyoutItem(cw.label.c_str(), L"\uE8A7", [w = cw.window]() {
                if (w) w.Activate();
            }));
        }
        flyout.Items().Append(MenuFlyoutSeparator{});
        flyout.Items().Append(makeFlyoutItem(L"Close All Tool Windows", L"\uE711", [this]() {
            auto copy = childWindows_;
            for (auto& cw : copy) {
                if (cw.window) cw.window.Close();
            }
        }));
    } else {
        flyout.Items().Append(MenuFlyoutSeparator{});
        MenuFlyoutItem none;
        none.Text(L"No open Git / Diff windows");
        none.IsEnabled(false);
        flyout.Items().Append(none);
    }

    Windows::Foundation::Point pt{};
    if (args.TryGetPosition(sender, pt)) {
        FlyoutShowOptions opts; opts.Position(pt);
        flyout.ShowAt(sender, opts);
    } else if (auto fe = sender.try_as<FrameworkElement>()) {
        flyout.ShowAt(fe);
    }
    args.Handled(true);
}

void MainWindow::loadSideAsync(blitter::model::Side side, const std::wstring& folderPath) {
    syncTreeToPath(side, folderPath);
    updateWindowTitle();
    auto& cancelSlot = (side == blitter::model::Side::Left) ? leftCancel_ : rightCancel_;
    if (cancelSlot) cancelSlot->cancel();
    auto cancelFlag = std::make_shared<blitter::core::CancellationFlag>();
    cancelSlot = cancelFlag;

    auto& watcher = (side == blitter::model::Side::Left) ? leftWatcher_ : rightWatcher_;
    auto dispatcher = DispatcherQueue();
    auto weakSelf = get_weak();

    watcher.watch(folderPath, [weakSelf, dispatcher, side](const std::wstring& changedFolder) {
        dispatcher.TryEnqueue([weakSelf, side, changedFolder]() {
            if (auto strong = weakSelf.get()) {
                if (strong->workspace_.state(side).location == changedFolder) {
                    strong->loadSideAsync(side, changedFolder);
                }
            }
        });
    });

    const bool gitEnabled = workspace_.settings().files.gitColors;

    std::thread([weakSelf, dispatcher, side, folderPath, cancelFlag, gitEnabled]() {
        auto outcome = blitter::core::listDirectory(folderPath, cancelFlag.get());
        auto freeSpace = blitter::core::queryFreeSpace(folderPath);
        blitter::git::FolderGitStatus gitStatus;
        if (gitEnabled && !cancelFlag->isCancelled()) {
            gitStatus = blitter::git::GitRepository::queryFolderStatus(folderPath, outcome.entries, cancelFlag.get());
        }
        if (cancelFlag->isCancelled()) return;

        dispatcher.TryEnqueue([weakSelf, side, folderPath, outcome = std::move(outcome), freeSpace = std::move(freeSpace), gitStatus = std::move(gitStatus)]() mutable {
            if (auto strong = weakSelf.get(); strong && !strong->isClosing_) {
                auto& prevGit = (side == blitter::model::Side::Left) ? strong->leftGit_ : strong->rightGit_;
                const bool gitChanged = !gitStatusEqual(prevGit, gitStatus);
                prevGit = std::move(gitStatus);
                if (gitChanged) {
                    if (side == blitter::model::Side::Left) strong->leftForceRefresh_ = true;
                    else strong->rightForceRefresh_ = true;
                }
                strong->workspace_.applyListing(side, folderPath, outcome, std::move(freeSpace));
            }
        });
    }).detach();
}

void MainWindow::reloadBothSides() {
    loadSideAsync(blitter::model::Side::Left, workspace_.state(blitter::model::Side::Left).location);
    loadSideAsync(blitter::model::Side::Right, workspace_.state(blitter::model::Side::Right).location);
}

void MainWindow::render() {
    HiddenToggleButton().IsChecked(workspace_.showsHiddenFiles());

    const bool canUndo = undoJournal_.canUndo();
    UndoMenuItem().IsEnabled(canUndo);
    UndoMenuItem().Text(hstring(undoJournal_.undoTitle()));
    UndoToolbarButton().IsEnabled(canUndo);

    const bool leftActive = (workspace_.activeSide() == blitter::model::Side::Left);
    auto accent = Application::Current().Resources().Lookup(box_value(L"AccentFillColorDefaultBrush")).try_as<Brush>();
    auto transparent = SolidColorBrush(Windows::UI::Colors::Transparent());
    LeftActiveBar().Background(leftActive && accent ? accent : transparent);
    RightActiveBar().Background(!leftActive && accent ? accent : transparent);

    applySplitLayout();
    syncEditorMenuBar();
    syncFilesActionStates();
    renderTabBar(blitter::model::Side::Left);
    renderTabBar(blitter::model::Side::Right);

    const bool leftEditor = (workspace_.paneMode(blitter::model::Side::Left) == blitter::model::PaneMode::Editor);
    const bool rightEditor = (workspace_.paneMode(blitter::model::Side::Right) == blitter::model::PaneMode::Editor);
    LeftFilesHost().Visibility(leftEditor ? Visibility::Collapsed : Visibility::Visible);
    LeftEditorHost().Visibility(leftEditor ? Visibility::Visible : Visibility::Collapsed);
    RightFilesHost().Visibility(rightEditor ? Visibility::Collapsed : Visibility::Visible);
    RightEditorHost().Visibility(rightEditor ? Visibility::Visible : Visibility::Collapsed);

    renderSide(blitter::model::Side::Left);
    renderSide(blitter::model::Side::Right);
    renderJobsStrip();
}

void MainWindow::syncFilesActionStates() {
    const auto side = workspace_.activeSide();
    const auto other = blitter::model::opposite(side);
    const bool activeFilesMode = (workspace_.paneMode(side) == blitter::model::PaneMode::Files);
    const bool bothFilesDual = (workspace_.splitLayout() == blitter::model::SplitLayoutMode::Dual &&
                                workspace_.paneMode(blitter::model::Side::Left) == blitter::model::PaneMode::Files &&
                                workspace_.paneMode(blitter::model::Side::Right) == blitter::model::PaneMode::Files);

    const auto& st = workspace_.state(side);
    const std::size_t selCount = activeFilesMode ? st.selection.size() : 0;
    const std::size_t otherSelCount = bothFilesDual ? workspace_.state(other).selection.size() : 0;

    auto countSelected = [&](blitter::model::Side s) -> std::pair<std::size_t, std::size_t> {
        std::size_t files = 0, folders = 0;
        const auto& sideSt = workspace_.state(s);
        for (const auto& name : sideSt.selection) {
            if (auto it = sideSt.visibleIndex.find(name); it != sideSt.visibleIndex.end() && it->second < sideSt.visibleEntries.size()) {
                if (sideSt.visibleEntries[it->second].isFolder()) ++folders;
                else ++files;
            }
        }
        return {files, folders};
    };

    const auto [activeFiles, activeFolders] = activeFilesMode ? countSelected(side) : std::pair<std::size_t, std::size_t>{0, 0};
    const auto [otherFiles, otherFolders] = bothFilesDual ? countSelected(other) : std::pair<std::size_t, std::size_t>{0, 0};

    const bool hasSelection = selCount > 0;
    const bool singleSel = selCount == 1;
    const bool canTransferOther = hasSelection && bothFilesDual;
    const bool canCompareFiles = activeFilesMode && (
        (activeFiles == 2 && selCount == 2) ||
        (bothFilesDual && activeFiles == 1 && selCount == 1 && otherFiles == 1 && otherSelCount == 1));
    const bool canCompareFolders = bothFilesDual || (activeFilesMode && activeFolders == 2 && selCount == 2);

    RenameMenuItem().IsEnabled(singleSel);
    BatchRenameMenuItem().IsEnabled(hasSelection);
    CopyToOtherSideMenuItem().IsEnabled(canTransferOther);
    MoveToOtherSideMenuItem().IsEnabled(canTransferOther);
    CompareFilesMenuItem().IsEnabled(canCompareFiles);
    CompareFoldersMenuItem().IsEnabled(canCompareFolders);
    TrashMenuItem().IsEnabled(hasSelection);
    DeleteImmediatelyMenuItem().IsEnabled(hasSelection);
    CopyNameMenuItem().IsEnabled(hasSelection);
    SelectDifferencesMenuItem().IsEnabled(bothFilesDual);

    GoBackMenuItem().IsEnabled(activeFilesMode && st.canGoBack());
    GoForwardMenuItem().IsEnabled(activeFilesMode && st.canGoForward());
    GoUpMenuItem().IsEnabled(activeFilesMode && st.canGoToParent());

    CopyToolbarButton().IsEnabled(canTransferOther);
    MoveToolbarButton().IsEnabled(canTransferOther);
    RenameToolbarButton().IsEnabled(singleSel);
    TrashToolbarButton().IsEnabled(hasSelection);
}

void MainWindow::applySplitLayout() {
    const auto layout = workspace_.splitLayout();
    if (layout == blitter::model::SplitLayoutMode::Dual) {
        const double ratio = workspace_.splitRatio();
        LeftPaneGrid().Visibility(Visibility::Visible);
        RightPaneGrid().Visibility(Visibility::Visible);
        CenterSideSplitter().Visibility(Visibility::Visible);
        CenterSplitterCol().Width(GridLength{6.0, GridUnitType::Pixel});
        LeftSideCol().MinWidth(200.0);
        RightSideCol().MinWidth(200.0);
        LeftSideCol().Width(GridLength{ratio, GridUnitType::Star});
        RightSideCol().Width(GridLength{1.0 - ratio, GridUnitType::Star});
    } else if (layout == blitter::model::SplitLayoutMode::SingleLeft) {
        LeftPaneGrid().Visibility(Visibility::Visible);
        RightPaneGrid().Visibility(Visibility::Collapsed);
        CenterSideSplitter().Visibility(Visibility::Collapsed);
        CenterSplitterCol().Width(GridLength{0.0, GridUnitType::Pixel});
        LeftSideCol().MinWidth(200.0);
        RightSideCol().MinWidth(0.0);
        LeftSideCol().Width(GridLength{1.0, GridUnitType::Star});
        RightSideCol().Width(GridLength{0.0, GridUnitType::Pixel});
    } else {
        LeftPaneGrid().Visibility(Visibility::Collapsed);
        RightPaneGrid().Visibility(Visibility::Visible);
        CenterSideSplitter().Visibility(Visibility::Collapsed);
        CenterSplitterCol().Width(GridLength{0.0, GridUnitType::Pixel});
        LeftSideCol().MinWidth(0.0);
        RightSideCol().MinWidth(200.0);
        LeftSideCol().Width(GridLength{0.0, GridUnitType::Pixel});
        RightSideCol().Width(GridLength{1.0, GridUnitType::Star});
    }
}

void MainWindow::renderTabBar(blitter::model::Side side) {
    const bool isLeft = (side == blitter::model::Side::Left);
    auto strip = isLeft ? LeftTabStrip() : RightTabStrip();
    auto modeBtn = isLeft ? LeftPaneModeButton() : RightPaneModeButton();
    auto singleIcon = isLeft ? LeftSinglePaneIcon() : RightSinglePaneIcon();
    auto& prevSig = isLeft ? leftTabStripSignature_ : rightTabStripSignature_;

    const auto mode = workspace_.paneMode(side);
    const auto layout = workspace_.splitLayout();
    const bool isEditorMode = (mode == blitter::model::PaneMode::Editor);
    auto* ed = editorForSide(side);

    const std::size_t count = (isEditorMode && ed) ? ed->tabCount() : workspace_.tabCount(side);
    const std::size_t activeIdx = (isEditorMode && ed) ? ed->activeTabIndex() : workspace_.activeTabIndex(side);

    modeBtn.Content(box_value(isEditorMode ? L"Editor" : L"Files"));
    singleIcon.Glyph(layout == blitter::model::SplitLayoutMode::Dual ? L"\uE740" : L"\uE73F");

    std::wostringstream sig;
    sig << static_cast<int>(mode) << L"|" << static_cast<int>(layout) << L"|"
        << (workspace_.activeSide() == side ? 1 : 0) << L"|" << activeIdx << L"|" << count;
    for (std::size_t i = 0; i < count; ++i) {
        sig << L"|" << ((isEditorMode && ed) ? ed->tabTitle(i) : workspace_.tabTitle(side, i));
        if (isEditorMode && ed && ed->isTabPreview(i)) sig << L"~p";
    }
    const std::wstring nextSig = sig.str();
    if (nextSig == prevSig) {
        return;
    }
    prevSig = nextSig;

    strip.Children().Clear();

    auto accentBrush = Application::Current().Resources().Lookup(box_value(L"AccentFillColorDefaultBrush")).try_as<Brush>();
    auto activeBg = Application::Current().Resources().Lookup(box_value(L"SubtleFillColorSecondaryBrush")).try_as<Brush>();
    auto transparent = SolidColorBrush(Windows::UI::Colors::Transparent());

    for (std::size_t i = 0; i < count; ++i) {
        const bool isTabActive = (i == activeIdx);
        const bool isPreview = (isEditorMode && ed && ed->isTabPreview(i));
        const std::wstring title = (isEditorMode && ed) ? ed->tabTitle(i) : workspace_.tabTitle(side, i);
        const std::wstring fullPath = (isEditorMode && ed) ? ed->tabPath(i) : workspace_.tabState(side, i).location;

        Border tabBorder;
        tabBorder.CornerRadius({4, 4, 0, 0});
        tabBorder.Padding({8, 3, (count > 1 || isEditorMode) ? 4.0 : 8.0, 3});
        tabBorder.Background(isTabActive && activeBg ? activeBg : transparent);
        tabBorder.BorderThickness({0, 0, 0, isTabActive ? 2.0 : 0.0});
        tabBorder.BorderBrush(isTabActive && accentBrush ? accentBrush : transparent);
        if (!fullPath.empty()) {
            ToolTipService::SetToolTip(tabBorder, box_value(hstring(fullPath)));
        }

        StackPanel row;
        row.Orientation(Orientation::Horizontal);
        row.Spacing(6);
        row.VerticalAlignment(VerticalAlignment::Center);

        FontIcon icon;
        icon.Glyph(isEditorMode ? L"\uE8A5" : L"\uE8B7");
        icon.FontSize(11);
        icon.Opacity(isTabActive ? 0.95 : 0.65);
        row.Children().Append(icon);

        TextBlock label;
        label.Text(hstring(title));
        label.FontSize(12);
        if (isPreview) {
            label.FontStyle(Windows::UI::Text::FontStyle::Italic);
        }
        label.MaxWidth(160);
        label.TextTrimming(TextTrimming::CharacterEllipsis);
        label.Opacity(isTabActive ? 1.0 : 0.72);
        row.Children().Append(label);

        if (count > 1 || isEditorMode) {
            Button closeBtn;
            closeBtn.Padding({3, 1, 3, 1});
            closeBtn.Background(transparent);
            closeBtn.BorderThickness({0, 0, 0, 0});
            FontIcon xIcon;
            xIcon.Glyph(L"\uE711");
            xIcon.FontSize(9);
            closeBtn.Content(xIcon);
            ToolTipService::SetToolTip(closeBtn, box_value(L"Close Tab (Ctrl+W)"));
            closeBtn.Click([this, side, i](auto&&, auto&&) {
                closeTabOnSide(side, i);
            });
            row.Children().Append(closeBtn);
        }

        tabBorder.Child(row);
        tabBorder.PointerPressed([this, side, i](auto&&, PointerRoutedEventArgs const& e) {
            const auto props = e.GetCurrentPoint(nullptr).Properties();
            if (props.IsMiddleButtonPressed()) {
                closeTabOnSide(side, i);
                e.Handled(true);
                return;
            }
            if (props.IsLeftButtonPressed()) {
                activateTabOnSide(side, i);
                e.Handled(true);
            }
        });

        if (isEditorMode) {
            tabBorder.DoubleTapped([this, side, i](auto&&, DoubleTappedRoutedEventArgs const& e) {
                if (auto* edCtrl = editorForSide(side)) edCtrl->promoteTab(i);
                e.Handled(true);
            });
        }

        tabBorder.ContextRequested([this, side, i, isEditorMode](UIElement const& sender, ContextRequestedEventArgs const& args) {
            MenuFlyout menu;
            if (isEditorMode) {
                if (auto* edCtrl = editorForSide(side); edCtrl && edCtrl->isTabPreview(i)) {
                    MenuFlyoutItem pinItem;
                    pinItem.Text(L"Keep Open (Pin Tab)");
                    pinItem.Click([this, side, i](auto&&, auto&&) {
                        if (auto* ec = editorForSide(side)) ec->promoteTab(i);
                    });
                    menu.Items().Append(pinItem);
                    menu.Items().Append(MenuFlyoutSeparator{});
                }

                MenuFlyoutItem newItem;
                newItem.Text(L"New File");
                newItem.Click([this, side](auto&&, auto&&) { openNewTabOnSide(side); });
                menu.Items().Append(newItem);

                MenuFlyoutItem openItem;
                openItem.Text(L"Open File\u2026");
                openItem.Click([this, side](auto&&, auto&&) {
                    workspace_.activate(side);
                    if (auto* edCtrl = editorForSide(side)) edCtrl->openFileDialog();
                });
                menu.Items().Append(openItem);

                MenuFlyoutItem saveItem;
                saveItem.Text(L"Save");
                saveItem.Click([this, side, i](auto&&, auto&&) {
                    activateTabOnSide(side, i);
                    if (auto* edCtrl = editorForSide(side)) edCtrl->saveActive();
                });
                menu.Items().Append(saveItem);

                menu.Items().Append(MenuFlyoutSeparator{});
                MenuFlyoutItem closeItem;
                closeItem.Text(L"Close Tab");
                closeItem.Click([this, side, i](auto&&, auto&&) { closeTabOnSide(side, i); });
                menu.Items().Append(closeItem);

                MenuFlyoutItem closeOthers;
                closeOthers.Text(L"Close Other Tabs");
                closeOthers.Click([this, side, i](auto&&, auto&&) {
                    workspace_.activate(side);
                    if (auto* edCtrl = editorForSide(side)) edCtrl->closeOtherTabs(i);
                });
                menu.Items().Append(closeOthers);
            } else {
                MenuFlyoutItem newItem;
                newItem.Text(L"New Tab");
                newItem.Click([this, side](auto&&, auto&&) { openNewTabOnSide(side); });
                menu.Items().Append(newItem);

                MenuFlyoutItem dupItem;
                dupItem.Text(L"Duplicate Tab");
                dupItem.Click([this, side, i](auto&&, auto&&) {
                    openNewTabOnSide(side, workspace_.tabState(side, i).location);
                });
                menu.Items().Append(dupItem);

                if (workspace_.tabCount(side) > 1) {
                    menu.Items().Append(MenuFlyoutSeparator{});
                    MenuFlyoutItem closeItem;
                    closeItem.Text(L"Close Tab");
                    closeItem.Click([this, side, i](auto&&, auto&&) { closeTabOnSide(side, i); });
                    menu.Items().Append(closeItem);

                    MenuFlyoutItem closeOthers;
                    closeOthers.Text(L"Close Other Tabs");
                    closeOthers.Click([this, side, i](auto&&, auto&&) {
                        workspace_.activate(side);
                        workspace_.closeOtherTabs(side, i);
                        loadSideAsync(side, workspace_.state(side).location);
                        saveWindowState();
                    });
                    menu.Items().Append(closeOthers);
                }
            }

            Windows::Foundation::Point pt{};
            if (args.TryGetPosition(sender, pt)) {
                menu.ShowAt(sender, pt);
            } else {
                menu.ShowAt(sender.as<FrameworkElement>());
            }
            args.Handled(true);
        });

        strip.Children().Append(tabBorder);
    }
}

void MainWindow::activateTabOnSide(blitter::model::Side side, std::size_t index) {
    workspace_.activate(side);
    if (workspace_.paneMode(side) == blitter::model::PaneMode::Editor) {
        if (auto* ed = editorForSide(side)) {
            ed->selectTab(index);
            ed->focusActiveEditor();
        }
        return;
    }
    workspace_.selectTab(side, index);
    if (workspace_.state(side).status != blitter::model::LoadStatus::Loaded) {
        loadSideAsync(side, workspace_.state(side).location);
    }
    saveWindowState();
}

void MainWindow::openNewTabOnSide(blitter::model::Side side, std::optional<std::wstring> path) {
    workspace_.activate(side);
    if (workspace_.paneMode(side) == blitter::model::PaneMode::Editor) {
        if (auto* ed = editorForSide(side)) {
            if (path.has_value() && !path->empty()) ed->openFile(*path);
            else ed->newDocument();
            ed->focusActiveEditor();
        }
        return;
    }
    workspace_.newTab(side, std::move(path));
    loadSideAsync(side, workspace_.state(side).location);
    saveWindowState();
}

void MainWindow::closeTabOnSide(blitter::model::Side side, std::size_t index) {
    workspace_.activate(side);
    if (workspace_.paneMode(side) == blitter::model::PaneMode::Editor) {
        if (auto* ed = editorForSide(side)) {
            ed->closeTab(index);
        }
        return;
    }
    if (workspace_.closeTab(side, index)) {
        if (workspace_.state(side).status != blitter::model::LoadStatus::Loaded) {
            loadSideAsync(side, workspace_.state(side).location);
        }
        saveWindowState();
    }
}


void MainWindow::renderSide(blitter::model::Side side) {
    const auto& st = workspace_.state(side);
    const bool isLeft = (side == blitter::model::Side::Left);
    const auto& gitInfo = isLeft ? leftGit_ : rightGit_;
    const auto& folderSizes = isLeft ? leftFolderSizes_ : rightFolderSizes_;

    auto pathBox = isLeft ? LeftPathBox() : RightPathBox();
    auto backBtn = isLeft ? LeftBackButton() : RightBackButton();
    auto fwdBtn = isLeft ? LeftForwardButton() : RightForwardButton();
    auto upBtn = isLeft ? LeftUpButton() : RightUpButton();
    auto statusText = isLeft ? LeftStatusText() : RightStatusText();
    auto qfBar = isLeft ? LeftQuickFilterBar() : RightQuickFilterBar();
    auto qfText = isLeft ? LeftQuickFilterText() : RightQuickFilterText();
    auto& renderedVersion = isLeft ? leftRenderedVersion_ : rightRenderedVersion_;
    auto& renderedLocation = isLeft ? leftRenderedLocation_ : rightRenderedLocation_;
    auto& renderedTabIndex = isLeft ? leftRenderedTabIndex_ : rightRenderedTabIndex_;
    auto& forceRefresh = isLeft ? leftForceRefresh_ : rightForceRefresh_;
    auto items = isLeft ? leftItems_ : rightItems_;

    if (renderedTabIndex != workspace_.activeTabIndex(side)) {
        renderedTabIndex = workspace_.activeTabIndex(side);
        forceRefresh = true;
    }

    updateSortHeaders(side);

    // QuickFilter bar visibility & status (Highlight vs Filter mode)
    if (st.quickFilter.has_value()) {
        qfBar.Visibility(Visibility::Visible);
        const std::size_t matches = st.quickFilter->filterMode ? st.visibleEntries.size() : st.highlighted.size();
        std::wostringstream qss;
        qss << (st.quickFilter->filterMode ? L"Filter: " : L"Highlight: ")
            << L"\"" << st.quickFilter->pattern << L"\"  (" << matches << L" match" << (matches == 1 ? L"" : L"es") << L")";
        if (!st.quickFilter->filterMode) qss << L"  \u2014  \u2191/\u2193 next/prev, start with * to filter";
        else if (st.quickFilter->pattern.empty()) qss << L"  \u2014  type to filter, Esc to clear";
        qfText.Text(hstring(qss.str()));
    } else {
        qfBar.Visibility(Visibility::Collapsed);
    }

    if (pathBox.Text().c_str() != st.location || pathBox.Items().Size() != st.recentFolders.size()) {
        updatingPathBox_ = true;
        pathBox.Items().Clear();
        for (const auto& rec : st.recentFolders) pathBox.Items().Append(box_value(hstring(rec)));
        pathBox.Text(hstring(st.location));
        updatingPathBox_ = false;
    }
    renderBreadcrumbs(side);

    backBtn.IsEnabled(st.canGoBack());
    fwdBtn.IsEnabled(st.canGoForward());
    upBtn.IsEnabled(st.canGoToParent());

    if (items && (renderedVersion != st.entriesVersion || forceRefresh)) {
        const bool sameFolder = (renderedLocation == st.entriesLocation);
        const bool forced = forceRefresh;
        renderedVersion = st.entriesVersion;
        renderedLocation = st.entriesLocation;
        forceRefresh = false;

        FontFamily ff{hstring(fontFamilyName_)};
        FontFamily monoFf{hstring(monoFontFamilyName_)};
        const GridLength szCol{showSizeCol_ ? colSizeWidth_ : 0.0, GridUnitType::Pixel};
        const GridLength modCol{showModCol_ ? colModWidth_ : 0.0, GridUnitType::Pixel};
        const GridLength kindCol{showKindCol_ ? colKindWidth_ : 0.0, GridUnitType::Pixel};
        const GridLength attrColLen{showAttrCol_ ? colAttrWidth_ : 0.0, GridUnitType::Pixel};
        const GridLength gitColLen{showGitCol_ ? colGitWidth_ : 0.0, GridUnitType::Pixel};
        double listMinH = std::max(24.0, fontSize_ + 11.0);
        double vPad = 2.0;
        if (rowSpacing_ == L"low") {
            listMinH = std::max(20.0, fontSize_ + 7.0);
            vPad = 1.0;
        } else if (rowSpacing_ == L"high") {
            listMinH = std::max(32.0, fontSize_ + 19.0);
            vPad = 4.0;
        }
        const Thickness rowPad{8.0, vPad, 8.0, vPad};

        auto textBrush = makeBrush(resolvedTheme_.text);
        auto folderBrush = makeBrush(resolvedTheme_.folder);
        auto execBrush = makeBrush(resolvedTheme_.executable);
        auto symlinkBrush = makeBrush(resolvedTheme_.symlink);
        auto gitCleanBrush = makeBrush(resolvedTheme_.gitClean);
        auto gitModBrush = makeBrush(resolvedTheme_.gitModified);
        auto gitAbBrush = makeBrush(resolvedTheme_.gitAheadBehind);

        std::vector<BlitterApp::FileEntryViewModel> nextRows;
        nextRows.reserve(st.visibleEntries.size());

        for (const auto& listed : st.visibleEntries) {
            const bool isFolder = listed.isFolder();
            const std::wstring glyph = isFolder ? L"\uE8B7" : (listed.entry.kind == blitter::core::EntryKind::Symlink ? L"\uE71B" : L"\uE8A5");

            // macOS parity: folders show "--" until measured
            std::wstring sizeStr = L"--";
            if (isFolder) {
                const auto szIt = folderSizes.find(blitter::core::Paths::join(st.entriesLocation, listed.entry.name));
                if (szIt != folderSizes.end()) sizeStr = formatBytes(szIt->second);
            } else {
                sizeStr = formatBytes(listed.entry.size);
            }

            std::wstring gitCol;
            Brush nameBrush = isFolder ? folderBrush : (listed.entry.kind == blitter::core::EntryKind::Symlink ? symlinkBrush : (listed.entry.isExecutable() ? execBrush : textBrush));

            const auto gitIt = gitInfo.entryStates.find(lowerStr(listed.entry.name));
            if (gitIt != gitInfo.entryStates.end()) {
                gitCol = gitIt->second.columnText();
                if (gitIt->second.state == blitter::git::WorkingCopyState::Clean) nameBrush = gitCleanBrush;
                else if (gitIt->second.state == blitter::git::WorkingCopyState::Modified) nameBrush = gitModBrush;
                else if (gitIt->second.state == blitter::git::WorkingCopyState::AheadBehind) nameBrush = gitAbBrush;
            } else if (gitInfo.isWorkingCopy) {
                gitCol = L"Unchanged";
                nameBrush = gitCleanBrush;
            }

            nextRows.push_back(make<FileEntryViewModel>(
                hstring(listed.entry.name),
                hstring(glyph),
                hstring(sizeStr),
                hstring(formatTimestamp(listed.entry.modifiedEpochSeconds)),
                hstring(listed.kindDescription),
                hstring(formatAttributes(listed.entry.attributes)),
                hstring(gitCol),
                nameBrush,
                isFolder,
                st.highlighted.contains(listed.entry.name),
                listed.entry.isHidden,
                fontSize_,
                ff,
                monoFf,
                listMinH,
                rowPad,
                szCol,
                modCol,
                kindCol,
                attrColLen,
                gitColLen));
        }

        updatingSelection_ = true;
        if (!sameFolder) {
            items.Clear();
            for (const auto& row : nextRows) items.Append(row);
        } else {
            const auto newCount = static_cast<uint32_t>(nextRows.size());
            while (items.Size() > newCount) items.RemoveAtEnd();
            const uint32_t existing = items.Size();
            for (uint32_t i = 0; i < existing; ++i) {
                auto oldVm = items.GetAt(i).try_as<BlitterApp::FileEntryViewModel>();
                const auto& newVm = nextRows[i];
                const bool changed = forced || !oldVm ||
                    oldVm.Name() != newVm.Name() ||
                    oldVm.SizeText() != newVm.SizeText() ||
                    oldVm.ModifiedText() != newVm.ModifiedText() ||
                    oldVm.KindText() != newVm.KindText() ||
                    oldVm.AttrText() != newVm.AttrText() ||
                    oldVm.GitText() != newVm.GitText() ||
                    oldVm.IsHighlighted() != newVm.IsHighlighted() ||
                    oldVm.IsHidden() != newVm.IsHidden() ||
                    oldVm.FontSize() != newVm.FontSize();
                if (changed) items.SetAt(i, newVm);
            }
            for (uint32_t i = existing; i < newCount; ++i) items.Append(nextRows[i]);
        }
        updatingSelection_ = false;
    }

    if (st.status == blitter::model::LoadStatus::Loading) {
        statusText.Text(L"Loading\u2026");
    } else if (st.status == blitter::model::LoadStatus::Failed) {
        statusText.Text(hstring(L"Error: " + st.errorMessage));
    } else {
        std::wostringstream ss;
        ss << st.totals.folders << L" folders, " << st.totals.files << L" files (" << formatBytes(st.totals.bytes) << L")";
        if (!st.selection.empty()) {
            const auto sel = st.selectedTotals();
            ss << L"  |  Selected: " << st.selection.size() << L" (" << formatBytes(sel.bytes) << L")";
        }
        if (gitInfo.isWorkingCopy && !gitInfo.branch.empty()) {
            ss << L"  |  git: " << gitInfo.branch;
            if (gitInfo.ahead > 0 || gitInfo.behind > 0) ss << L" (\u2191" << gitInfo.ahead << L" \u2193" << gitInfo.behind << L")";
        }
        if (st.freeSpace.has_value()) {
            ss << L"  |  Free: " << formatBytes(static_cast<std::int64_t>(st.freeSpace->availableBytes));
        }
        statusText.Text(hstring(ss.str()));
    }
}

void MainWindow::renderJobsStrip() {
    const auto snaps = jobQueue_.snapshots();
    const bool active = jobQueue_.hasActiveJobs();
    JobsStrip().Visibility(active ? Visibility::Visible : Visibility::Collapsed);
    if (!active) return;

    std::size_t waiting = 0;
    std::wstring summary;
    for (const auto& j : snaps) {
        if (j.state == blitter::core::JobState::Running) {
            summary = j.title + L" (" + std::to_wstring(j.completedItems) + L"/" + std::to_wstring(j.totalItems) + L")";
            if (!j.currentItem.empty()) summary += L" \u2014 " + j.currentItem;
        } else if (j.state == blitter::core::JobState::Waiting) {
            ++waiting;
        }
    }
    if (waiting > 0) summary += L"  (+" + std::to_wstring(waiting) + L" waiting)";
    JobsStripText().Text(hstring(summary));
}

std::vector<std::wstring> MainWindow::selectedFullPaths(blitter::model::Side side) const {
    const auto& st = workspace_.state(side);
    std::vector<std::wstring> paths;
    for (const auto& name : st.selection) paths.push_back(blitter::core::Paths::join(st.entriesLocation, name));
    return paths;
}

std::wstring MainWindow::activeGitTargetPath() const {
    const auto side = workspace_.activeSide();
    const auto& st = workspace_.state(side);
    if (st.selection.size() == 1) {
        const auto& name = *st.selection.begin();
        const auto it = st.visibleIndex.find(name);
        if (it != st.visibleIndex.end() && it->second < st.visibleEntries.size() && st.visibleEntries[it->second].isFolder()) {
            return blitter::core::Paths::join(st.entriesLocation, name);
        }
    }
    return st.entriesLocation;
}

void MainWindow::openSelectedOnSide(blitter::model::Side side) {
    const auto& st = workspace_.state(side);
    if (st.selection.size() != 1) return;
    const auto& name = *st.selection.begin();
    const auto it = st.visibleIndex.find(name);
    if (it == st.visibleIndex.end() || it->second >= st.visibleEntries.size()) return;

    const auto& item = st.visibleEntries[it->second];
    const auto fullPath = blitter::core::Paths::join(st.entriesLocation, item.entry.name);
    if (item.isFolder()) {
        const auto dest = workspace_.navigate(side, fullPath);
        loadSideAsync(side, dest);
    } else {
        ShellExecuteW(nullptr, L"open", fullPath.c_str(), nullptr, st.entriesLocation.c_str(), SW_SHOWNORMAL);
    }
}


// ---------------------------------------------------------------------------
// Standard Navigation, Keyboard, & Side Handlers
// ---------------------------------------------------------------------------

void MainWindow::OnToggleHiddenClick(Windows::Foundation::IInspectable const&, RoutedEventArgs const&) { workspace_.toggleHiddenFiles(); }
void MainWindow::OnRefreshClick(Windows::Foundation::IInspectable const&, RoutedEventArgs const&) { reloadBothSides(); }
void MainWindow::OnSwitchSideClick(Windows::Foundation::IInspectable const&, RoutedEventArgs const&) { workspace_.toggleActiveSide(); }

void MainWindow::OnRevealInExplorerClick(Windows::Foundation::IInspectable const&, RoutedEventArgs const&) {
    const auto side = workspace_.activeSide();
    const auto& st = workspace_.state(side);
    const auto target = st.selection.empty() ? st.entriesLocation : blitter::core::Paths::join(st.entriesLocation, *st.selection.begin());
    const auto args = L"/select,\"" + target + L"\"";
    ShellExecuteW(nullptr, L"open", L"explorer.exe", args.c_str(), nullptr, SW_SHOWNORMAL);
}

void MainWindow::OnActiveBackClick(Windows::Foundation::IInspectable const&, RoutedEventArgs const&) {
    const auto side = workspace_.activeSide();
    if (auto dest = workspace_.goBack(side)) loadSideAsync(side, *dest);
}
void MainWindow::OnActiveForwardClick(Windows::Foundation::IInspectable const&, RoutedEventArgs const&) {
    const auto side = workspace_.activeSide();
    if (auto dest = workspace_.goForward(side)) loadSideAsync(side, *dest);
}
void MainWindow::OnActiveUpClick(Windows::Foundation::IInspectable const&, RoutedEventArgs const&) {
    const auto side = workspace_.activeSide();
    if (auto dest = workspace_.goUp(side)) loadSideAsync(side, *dest);
}
void MainWindow::OnOpenRecentClick(Windows::Foundation::IInspectable const&, RoutedEventArgs const&) {
    showPathDropdown(workspace_.activeSide());
}

void MainWindow::OnRootPreviewKeyDown(Windows::Foundation::IInspectable const&, KeyRoutedEventArgs const& e) {
    if (editingVm_) return; // Let inline rename TextBox handle keys

    const bool ctrl = isKeyDown(Windows::System::VirtualKey::Control);
    const bool alt = isKeyDown(Windows::System::VirtualKey::Menu);
    const bool shift = isKeyDown(Windows::System::VirtualKey::Shift);
    const auto side = workspace_.activeSide();
    const bool inEditor = (workspace_.paneMode(side) == blitter::model::PaneMode::Editor);
    const bool inTextInput = isTextInputFocused(RootGrid().XamlRoot());

    // Global tab, layout, and pane-mode shortcuts (work in both Files and Editor panes)
    if (ctrl && e.Key() == Windows::System::VirtualKey::Tab && !alt) {
        if (shift) OnPrevTabClick(nullptr, nullptr); else OnNextTabClick(nullptr, nullptr);
        e.Handled(true); return;
    }
    if (ctrl && !alt && !shift && e.Key() == Windows::System::VirtualKey::L && !inEditor) {
        enterPathEditMode(side); e.Handled(true); return;
    }
    if (ctrl && !alt && !shift && e.Key() == Windows::System::VirtualKey::T) {
        OnNewTabClick(nullptr, nullptr); e.Handled(true); return;
    }
    if (ctrl && !alt && !shift && e.Key() == Windows::System::VirtualKey::W) {
        OnCloseTabClick(nullptr, nullptr); e.Handled(true); return;
    }
    if (ctrl && !alt && !shift && e.Key() == static_cast<Windows::System::VirtualKey>(220)) {
        OnToggleSinglePaneClick(nullptr, nullptr); e.Handled(true); return;
    }
    if (ctrl && shift && !alt && e.Key() == Windows::System::VirtualKey::E) {
        OnTogglePaneModeClick(nullptr, nullptr); e.Handled(true); return;
    }
    if (ctrl && shift && !alt && (e.Key() == Windows::System::VirtualKey::Number0 || e.Key() == Windows::System::VirtualKey::NumberPad0)) {
        OnSplitResetClick(nullptr, nullptr); e.Handled(true); return;
    }
    if (ctrl && !alt && !shift && e.Key() >= Windows::System::VirtualKey::Number1 && e.Key() <= Windows::System::VirtualKey::Number9) {
        const std::size_t idx = static_cast<std::size_t>(e.Key()) - static_cast<std::size_t>(Windows::System::VirtualKey::Number1);
        const std::size_t maxTabs = inEditor && editorForSide(side) ? editorForSide(side)->tabCount() : workspace_.tabCount(side);
        if (idx < maxTabs) {
            activateTabOnSide(side, idx);
            e.Handled(true); return;
        }
    }

    // Editor-pane keyboard routing: Scintilla owns typing, Tab, Enter, Del, Ctrl+A/Z/Y, Escape.
    if (inEditor && !inTextInput) {
        auto* ed = editorForSide(side);
        if (ctrl && !alt && e.Key() == Windows::System::VirtualKey::S) {
            if (ed) { if (shift) ed->saveAsActive(); else ed->saveActive(); }
            e.Handled(true); return;
        }
        if (ctrl && !alt && !shift && e.Key() == Windows::System::VirtualKey::O) {
            if (ed) ed->openFileDialog();
            e.Handled(true); return;
        }
        if (ctrl && !alt && !shift && e.Key() == Windows::System::VirtualKey::F) {
            showEditorFindWindow(false); e.Handled(true); return;
        }
        if (ctrl && !alt && !shift && e.Key() == Windows::System::VirtualKey::H) {
            showEditorFindWindow(true); e.Handled(true); return;
        }
        if (!ctrl && !alt && e.Key() == Windows::System::VirtualKey::F3) {
            if (ed) ed->findMatch(editorFindState_, !shift);
            e.Handled(true); return;
        }
        if (ctrl && !alt && !shift && e.Key() == Windows::System::VirtualKey::G) {
            showGoToLineDialog(); e.Handled(true); return;
        }
        if (ctrl && !alt && !shift && e.Key() == Windows::System::VirtualKey::D) {
            if (ed) ed->duplicateSelectionOrLine(); e.Handled(true); return;
        }
        if (ctrl && shift && !alt && e.Key() == Windows::System::VirtualKey::D) {
            if (ed) ed->selectionAddNext(); e.Handled(true); return;
        }
        if (ctrl && !alt && !shift && e.Key() == Windows::System::VirtualKey::Q) {
            if (ed) ed->toggleBlockComment(); e.Handled(true); return;
        }
        if (ctrl && shift && !alt && e.Key() == Windows::System::VirtualKey::Q) {
            if (ed) ed->toggleStreamComment(); e.Handled(true); return;
        }
        if (ctrl && !alt && !shift && e.Key() == Windows::System::VirtualKey::E) {
            if (ed) ed->matchBrace(false); e.Handled(true); return;
        }
        if (ctrl && !alt && !shift && e.Key() == Windows::System::VirtualKey::F2) {
            if (ed) ed->toggleBookmark(); e.Handled(true); return;
        }
        if (!ctrl && !alt && e.Key() == Windows::System::VirtualKey::F2) {
            if (ed) { if (shift) ed->prevBookmark(); else ed->nextBookmark(); }
            e.Handled(true); return;
        }
        if (!ctrl && !alt && !shift && e.Key() == Windows::System::VirtualKey::F8) {
            toggleOutputPane(); e.Handled(true); return;
        }
        if (alt && !ctrl && !shift && e.Key() == Windows::System::VirtualKey::Z) {
            if (ed) ed->toggleWordWrap();
            syncEditorMenuStates();
            e.Handled(true); return;
        }
        if (!ctrl && !alt && !shift && e.Key() == Windows::System::VirtualKey::F6) {
            workspace_.toggleActiveSide(); e.Handled(true); return;
        }
        if (ctrl && (e.Key() == Windows::System::VirtualKey::Add || e.Key() == static_cast<Windows::System::VirtualKey>(187))) {
            if (ed) ed->adjustZoom(1); e.Handled(true); return;
        }
        if (ctrl && (e.Key() == Windows::System::VirtualKey::Subtract || e.Key() == static_cast<Windows::System::VirtualKey>(189))) {
            if (ed) ed->adjustZoom(-1); e.Handled(true); return;
        }
        if (ctrl && (e.Key() == Windows::System::VirtualKey::Number0 || e.Key() == Windows::System::VirtualKey::NumberPad0)) {
            if (ed) ed->resetZoom(); e.Handled(true); return;
        }
        if (ctrl && e.Key() == static_cast<Windows::System::VirtualKey>(188)) {
            OnSettingsClick(nullptr, nullptr); e.Handled(true); return;
        }
        return; // Let ScintillaControl handle all other keys natively
    }

    if (!inTextInput && workspace_.state(side).quickFilter.has_value()) {
        const auto& qf = *workspace_.state(side).quickFilter;
        if (e.Key() == Windows::System::VirtualKey::Escape) {
            workspace_.clearQuickFilter(side); e.Handled(true); return;
        }
        if (e.Key() == Windows::System::VirtualKey::Back) {
            if (qf.pattern.empty()) {
                workspace_.clearQuickFilter(side);
            } else {
                auto next = qf.pattern;
                next.pop_back();
                workspace_.setQuickFilter(side, next, qf.filterMode);
            }
            e.Handled(true); return;
        }
        if (!qf.filterMode && e.Key() == Windows::System::VirtualKey::Down) {
            jumpQuickFilterMatch(side, true); e.Handled(true); return;
        }
        if (!qf.filterMode && e.Key() == Windows::System::VirtualKey::Up) {
            jumpQuickFilterMatch(side, false); e.Handled(true); return;
        }
    }

    if (e.Key() == Windows::System::VirtualKey::F4 && !ctrl && !alt && !shift && !inTextInput) {
        const auto& st = workspace_.state(side);
        if (st.selection.size() == 1) {
            const auto selName = *st.selection.begin();
            const auto it = st.visibleIndex.find(selName);
            if (it != st.visibleIndex.end() && it->second < st.visibleEntries.size() && !st.visibleEntries[it->second].isFolder()) {
                openFileInEditor(blitter::model::opposite(side), blitter::core::Paths::join(st.entriesLocation, selName));
                e.Handled(true); return;
            }
        }
    } else if (e.Key() == Windows::System::VirtualKey::Tab && !ctrl && !alt && !inTextInput) {
        workspace_.toggleActiveSide(); e.Handled(true);
    } else if (e.Key() == Windows::System::VirtualKey::Enter && !ctrl && !alt && !inTextInput) {
        openSelectedOnSide(side); e.Handled(true);
    } else if (e.Key() == Windows::System::VirtualKey::F2 && !ctrl && !alt) {
        if (shift) OnBatchRenameClick(nullptr, nullptr); else OnRenameClick(nullptr, nullptr);
        e.Handled(true);
    } else if (e.Key() == Windows::System::VirtualKey::F5 && !ctrl && !alt) {
        OnCopyToOtherSideClick(nullptr, nullptr); e.Handled(true);
    } else if (e.Key() == Windows::System::VirtualKey::F6 && !ctrl && !alt) {
        OnMoveToOtherSideClick(nullptr, nullptr); e.Handled(true);
    } else if (e.Key() == Windows::System::VirtualKey::Delete && !ctrl && !alt && !inTextInput) {
        if (shift) OnDeleteImmediatelyClick(nullptr, nullptr); else OnTrashClick(nullptr, nullptr);
        e.Handled(true);
    } else if (ctrl && shift && e.Key() == Windows::System::VirtualKey::N) {
        OnNewFolderClick(nullptr, nullptr); e.Handled(true);
    } else if (ctrl && !shift && e.Key() == Windows::System::VirtualKey::N) {
        OnNewWindowClick(nullptr, nullptr); e.Handled(true);
    } else if (ctrl && shift && e.Key() == Windows::System::VirtualKey::M) {
        OnToggleDragCopiesClick(nullptr, nullptr); e.Handled(true);
    } else if (ctrl && e.Key() == Windows::System::VirtualKey::E) {
        OnEjectClick(nullptr, nullptr); e.Handled(true);
    } else if (ctrl && e.Key() == Windows::System::VirtualKey::A && !inTextInput) {
        OnSelectAllClick(nullptr, nullptr); e.Handled(true);
    } else if (ctrl && e.Key() == Windows::System::VirtualKey::Z && !inTextInput) {
        OnUndoClick(nullptr, nullptr); e.Handled(true);
    } else if (ctrl && e.Key() == Windows::System::VirtualKey::F) {
        OnToggleFindClick(nullptr, nullptr); e.Handled(true);
    } else if (ctrl && e.Key() == Windows::System::VirtualKey::H) {
        workspace_.toggleHiddenFiles(); e.Handled(true);
    } else if (ctrl && e.Key() == Windows::System::VirtualKey::R) {
        reloadBothSides(); e.Handled(true);
    } else if (ctrl && e.Key() == Windows::System::VirtualKey::Y) {
        OnOpenRecentClick(nullptr, nullptr); e.Handled(true);
    } else if (ctrl && e.Key() == static_cast<Windows::System::VirtualKey>(188)) {
        OnSettingsClick(nullptr, nullptr); e.Handled(true);
    } else if (ctrl && (e.Key() == Windows::System::VirtualKey::Add || e.Key() == static_cast<Windows::System::VirtualKey>(187))) {
        adjustFontSize(1.0); e.Handled(true);
    } else if (ctrl && (e.Key() == Windows::System::VirtualKey::Subtract || e.Key() == static_cast<Windows::System::VirtualKey>(189))) {
        adjustFontSize(-1.0); e.Handled(true);
    } else if (ctrl && (e.Key() == Windows::System::VirtualKey::Number0 || e.Key() == Windows::System::VirtualKey::NumberPad0)) {
        setFontSize(13.0); e.Handled(true);
    } else if (alt && e.Key() == Windows::System::VirtualKey::Left) {
        if (auto dest = workspace_.goBack(side)) loadSideAsync(side, *dest); e.Handled(true);
    } else if (alt && e.Key() == Windows::System::VirtualKey::Right) {
        if (auto dest = workspace_.goForward(side)) loadSideAsync(side, *dest); e.Handled(true);
    } else if (alt && e.Key() == Windows::System::VirtualKey::Up) {
        if (auto dest = workspace_.goUp(side)) loadSideAsync(side, *dest); e.Handled(true);
    }
}

void MainWindow::OnLeftPanePointerPressed(Windows::Foundation::IInspectable const&, PointerRoutedEventArgs const&) { workspace_.activate(blitter::model::Side::Left); }
void MainWindow::OnRightPanePointerPressed(Windows::Foundation::IInspectable const&, PointerRoutedEventArgs const&) { workspace_.activate(blitter::model::Side::Right); }

void MainWindow::OnLeftBackClick(Windows::Foundation::IInspectable const&, RoutedEventArgs const&) {
    workspace_.activate(blitter::model::Side::Left);
    if (auto dest = workspace_.goBack(blitter::model::Side::Left)) loadSideAsync(blitter::model::Side::Left, *dest);
}
void MainWindow::OnLeftForwardClick(Windows::Foundation::IInspectable const&, RoutedEventArgs const&) {
    workspace_.activate(blitter::model::Side::Left);
    if (auto dest = workspace_.goForward(blitter::model::Side::Left)) loadSideAsync(blitter::model::Side::Left, *dest);
}
void MainWindow::OnLeftUpClick(Windows::Foundation::IInspectable const&, RoutedEventArgs const&) {
    workspace_.activate(blitter::model::Side::Left);
    if (auto dest = workspace_.goUp(blitter::model::Side::Left)) loadSideAsync(blitter::model::Side::Left, *dest);
}
void MainWindow::OnLeftPathSubmitted(ComboBox const&, ComboBoxTextSubmittedEventArgs const& args) {
    workspace_.activate(blitter::model::Side::Left);
    const auto dest = workspace_.navigate(blitter::model::Side::Left, args.Text().c_str());
    loadSideAsync(blitter::model::Side::Left, dest);
    exitPathEditMode(blitter::model::Side::Left);
    args.Handled(true);
}
void MainWindow::OnLeftBreadcrumbEmptyPressed(Windows::Foundation::IInspectable const&, PointerRoutedEventArgs const& e) {
    enterPathEditMode(blitter::model::Side::Left);
    e.Handled(true);
}
void MainWindow::OnLeftPathLostFocus(Windows::Foundation::IInspectable const&, RoutedEventArgs const&) {
    if (!LeftPathBox().IsDropDownOpen()) exitPathEditMode(blitter::model::Side::Left);
}
void MainWindow::OnLeftPathKeyDown(Windows::Foundation::IInspectable const&, KeyRoutedEventArgs const& e) {
    if (e.Key() == Windows::System::VirtualKey::Escape) {
        exitPathEditMode(blitter::model::Side::Left);
        e.Handled(true);
    }
}
void MainWindow::OnLeftFavoriteToggleClick(Windows::Foundation::IInspectable const&, RoutedEventArgs const&) {
    workspace_.activate(blitter::model::Side::Left);
    toggleFavoriteFolder(workspace_.state(blitter::model::Side::Left).location);
}
void MainWindow::OnLeftPathDropdownClick(Windows::Foundation::IInspectable const&, RoutedEventArgs const&) {
    showPathDropdown(blitter::model::Side::Left);
}
void MainWindow::OnLeftPathSelectionChanged(Windows::Foundation::IInspectable const&, SelectionChangedEventArgs const&) {
    if (updatingPathBox_) return;
    if (auto sel = LeftPathBox().SelectedItem()) {
        const std::wstring path = unbox_value_or<hstring>(sel, L"").c_str();
        if (!path.empty() && path != workspace_.state(blitter::model::Side::Left).location) {
            workspace_.activate(blitter::model::Side::Left);
            const auto dest = workspace_.navigate(blitter::model::Side::Left, path);
            loadSideAsync(blitter::model::Side::Left, dest);
        }
    }
}
void MainWindow::OnLeftTreeItemInvoked(TreeView const&, TreeViewItemInvokedEventArgs const& args) {
    workspace_.activate(blitter::model::Side::Left);
    if (auto vm = args.InvokedItem().try_as<BlitterApp::FolderNodeViewModel>()) {
        const std::wstring path = vm.FullPath().c_str();
        if (!path.empty()) {
            const auto dest = workspace_.navigate(blitter::model::Side::Left, path);
            loadSideAsync(blitter::model::Side::Left, dest);
        }
    }
}
void MainWindow::OnLeftListDoubleTapped(Windows::Foundation::IInspectable const&, DoubleTappedRoutedEventArgs const&) {
    if (editingVm_) return;
    workspace_.activate(blitter::model::Side::Left);
    openSelectedOnSide(blitter::model::Side::Left);
}
void MainWindow::OnLeftSelectionChanged(Windows::Foundation::IInspectable const&, SelectionChangedEventArgs const&) {
    if (updatingSelection_) return;
    workspace_.activate(blitter::model::Side::Left);
    std::set<std::wstring> names;
    for (auto const& item : LeftListView().SelectedItems()) {
        if (auto vm = item.try_as<BlitterApp::FileEntryViewModel>()) names.insert(vm.Name().c_str());
    }
    workspace_.setSelection(blitter::model::Side::Left, std::move(names));
    scheduleEditorFollowPreview(blitter::model::Side::Left);
}
void MainWindow::OnLeftSortName(Windows::Foundation::IInspectable const&, RoutedEventArgs const&) { workspace_.setSort(blitter::model::Side::Left, blitter::model::SortColumn::Name); }
void MainWindow::OnLeftSortSize(Windows::Foundation::IInspectable const&, RoutedEventArgs const&) { workspace_.setSort(blitter::model::Side::Left, blitter::model::SortColumn::Size); }
void MainWindow::OnLeftSortModified(Windows::Foundation::IInspectable const&, RoutedEventArgs const&) { workspace_.setSort(blitter::model::Side::Left, blitter::model::SortColumn::Modified); }
void MainWindow::OnLeftSortKind(Windows::Foundation::IInspectable const&, RoutedEventArgs const&) { workspace_.setSort(blitter::model::Side::Left, blitter::model::SortColumn::Kind); }

void MainWindow::OnRightBackClick(Windows::Foundation::IInspectable const&, RoutedEventArgs const&) {
    workspace_.activate(blitter::model::Side::Right);
    if (auto dest = workspace_.goBack(blitter::model::Side::Right)) loadSideAsync(blitter::model::Side::Right, *dest);
}
void MainWindow::OnRightForwardClick(Windows::Foundation::IInspectable const&, RoutedEventArgs const&) {
    workspace_.activate(blitter::model::Side::Right);
    if (auto dest = workspace_.goForward(blitter::model::Side::Right)) loadSideAsync(blitter::model::Side::Right, *dest);
}
void MainWindow::OnRightUpClick(Windows::Foundation::IInspectable const&, RoutedEventArgs const&) {
    workspace_.activate(blitter::model::Side::Right);
    if (auto dest = workspace_.goUp(blitter::model::Side::Right)) loadSideAsync(blitter::model::Side::Right, *dest);
}
void MainWindow::OnRightPathSubmitted(ComboBox const&, ComboBoxTextSubmittedEventArgs const& args) {
    workspace_.activate(blitter::model::Side::Right);
    const auto dest = workspace_.navigate(blitter::model::Side::Right, args.Text().c_str());
    loadSideAsync(blitter::model::Side::Right, dest);
    exitPathEditMode(blitter::model::Side::Right);
    args.Handled(true);
}
void MainWindow::OnRightBreadcrumbEmptyPressed(Windows::Foundation::IInspectable const&, PointerRoutedEventArgs const& e) {
    enterPathEditMode(blitter::model::Side::Right);
    e.Handled(true);
}
void MainWindow::OnRightPathLostFocus(Windows::Foundation::IInspectable const&, RoutedEventArgs const&) {
    if (!RightPathBox().IsDropDownOpen()) exitPathEditMode(blitter::model::Side::Right);
}
void MainWindow::OnRightPathKeyDown(Windows::Foundation::IInspectable const&, KeyRoutedEventArgs const& e) {
    if (e.Key() == Windows::System::VirtualKey::Escape) {
        exitPathEditMode(blitter::model::Side::Right);
        e.Handled(true);
    }
}
void MainWindow::OnRightFavoriteToggleClick(Windows::Foundation::IInspectable const&, RoutedEventArgs const&) {
    workspace_.activate(blitter::model::Side::Right);
    toggleFavoriteFolder(workspace_.state(blitter::model::Side::Right).location);
}
void MainWindow::OnRightPathDropdownClick(Windows::Foundation::IInspectable const&, RoutedEventArgs const&) {
    showPathDropdown(blitter::model::Side::Right);
}
void MainWindow::OnRightPathSelectionChanged(Windows::Foundation::IInspectable const&, SelectionChangedEventArgs const&) {
    if (updatingPathBox_) return;
    if (auto sel = RightPathBox().SelectedItem()) {
        const std::wstring path = unbox_value_or<hstring>(sel, L"").c_str();
        if (!path.empty() && path != workspace_.state(blitter::model::Side::Right).location) {
            workspace_.activate(blitter::model::Side::Right);
            const auto dest = workspace_.navigate(blitter::model::Side::Right, path);
            loadSideAsync(blitter::model::Side::Right, dest);
        }
    }
}
void MainWindow::OnRightTreeItemInvoked(TreeView const&, TreeViewItemInvokedEventArgs const& args) {
    workspace_.activate(blitter::model::Side::Right);
    if (auto vm = args.InvokedItem().try_as<BlitterApp::FolderNodeViewModel>()) {
        const std::wstring path = vm.FullPath().c_str();
        if (!path.empty()) {
            const auto dest = workspace_.navigate(blitter::model::Side::Right, path);
            loadSideAsync(blitter::model::Side::Right, dest);
        }
    }
}
void MainWindow::OnRightListDoubleTapped(Windows::Foundation::IInspectable const&, DoubleTappedRoutedEventArgs const&) {
    if (editingVm_) return;
    workspace_.activate(blitter::model::Side::Right);
    openSelectedOnSide(blitter::model::Side::Right);
}
void MainWindow::OnRightSelectionChanged(Windows::Foundation::IInspectable const&, SelectionChangedEventArgs const&) {
    if (updatingSelection_) return;
    workspace_.activate(blitter::model::Side::Right);
    std::set<std::wstring> names;
    for (auto const& item : RightListView().SelectedItems()) {
        if (auto vm = item.try_as<BlitterApp::FileEntryViewModel>()) names.insert(vm.Name().c_str());
    }
    workspace_.setSelection(blitter::model::Side::Right, std::move(names));
    scheduleEditorFollowPreview(blitter::model::Side::Right);
}
void MainWindow::OnRightSortName(Windows::Foundation::IInspectable const&, RoutedEventArgs const&) { workspace_.setSort(blitter::model::Side::Right, blitter::model::SortColumn::Name); }
void MainWindow::OnRightSortSize(Windows::Foundation::IInspectable const&, RoutedEventArgs const&) { workspace_.setSort(blitter::model::Side::Right, blitter::model::SortColumn::Size); }
void MainWindow::OnRightSortModified(Windows::Foundation::IInspectable const&, RoutedEventArgs const&) { workspace_.setSort(blitter::model::Side::Right, blitter::model::SortColumn::Modified); }
void MainWindow::OnRightSortKind(Windows::Foundation::IInspectable const&, RoutedEventArgs const&) { workspace_.setSort(blitter::model::Side::Right, blitter::model::SortColumn::Kind); }

void MainWindow::OnTreeExpanding(TreeView const&, TreeViewExpandingEventArgs const& args) {
    auto vm = args.Item().try_as<BlitterApp::FolderNodeViewModel>();
    if (!vm || !vm.HasUnrealizedChildren()) return;
    vm.HasUnrealizedChildren(false);
    const std::wstring folderPath = vm.FullPath().c_str();
    if (folderPath.empty()) return;

    auto dispatcher = DispatcherQueue();
    const double sz = fontSize_;
    const std::wstring ffName = fontFamilyName_;
    std::thread([dispatcher, vm, folderPath, showHidden = workspace_.showsHiddenFiles(), sz, ffName]() {
        auto outcome = blitter::core::listDirectory(folderPath);
        std::vector<std::wstring> subfolders;
        for (const auto& entry : outcome.entries) {
            if (entry.kind == blitter::core::EntryKind::Directory && (showHidden || !entry.isHidden)) subfolders.push_back(entry.name);
        }
        std::sort(subfolders.begin(), subfolders.end(), [](const auto& a, const auto& b) { return blitter::model::Listing::naturalCompare(a, b) < 0; });
        dispatcher.TryEnqueue([vm, folderPath, subfolders = std::move(subfolders), sz, ffName]() {
            vm.Children().Clear();
            FontFamily ff{hstring(ffName)};
            for (const auto& name : subfolders) {
                vm.Children().Append(make<FolderNodeViewModel>(hstring(name), hstring(blitter::core::Paths::join(folderPath, name)), L"\uE8B7", true, sz, ff));
            }
        });
    }).detach();
}


} // namespace winrt::BlitterApp::implementation
