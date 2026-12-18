#include "pch.h"
#include "App.xaml.h"
#include "MainWindow.xaml.h"
#include "MainWindow.g.cpp"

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

namespace {

std::wstring lowerStr(std::wstring_view s) {
    std::wstring out(s);
    std::transform(out.begin(), out.end(), out.begin(), [](wchar_t c) { return static_cast<wchar_t>(std::towlower(c)); });
    return out;
}

std::wstring utf8ToWide(std::string_view utf8) {
    if (utf8.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
    if (n <= 0) return {};
    std::wstring out(static_cast<std::size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), out.data(), n);
    return out;
}

std::string wideToUtf8(std::wstring_view w) {
    if (w.empty()) return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    if (n <= 0) return {};
    std::string out(static_cast<std::size_t>(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), out.data(), n, nullptr, nullptr);
    return out;
}

std::string jsonEscape(std::string_view s) {
    std::string out;
    out.reserve(s.size() + 8);
    for (char c : s) {
        if (c == '\\') out += "\\\\";
        else if (c == '"') out += "\\\"";
        else if (c == '\n') out += "\\n";
        else if (c == '\r') out += "\\r";
        else out.push_back(c);
    }
    return out;
}

std::wstring formatBytes(std::int64_t bytes) {
    static constexpr const wchar_t* kUnits[] = {L"B", L"KB", L"MB", L"GB", L"TB"};
    double value = static_cast<double>(bytes);
    std::size_t unit = 0;
    while (value >= 1024.0 && unit + 1 < std::size(kUnits)) {
        value /= 1024.0;
        ++unit;
    }
    std::wostringstream ss;
    if (unit == 0) ss << bytes << L" B";
    else ss << std::fixed << std::setprecision(1) << value << L" " << kUnits[unit];
    return ss.str();
}

std::wstring formatTimestamp(std::int64_t epochSeconds) {
    if (epochSeconds <= 0) return {};
    const std::time_t tt = static_cast<std::time_t>(epochSeconds);
    std::tm localTm{};
    if (localtime_s(&localTm, &tt) != 0) return {};
    wchar_t buf[32]{};
    wcsftime(buf, std::size(buf), L"%d.%m.%Y %H:%M", &localTm);
    return buf;
}

std::wstring formatAttributes(std::uint32_t attrs) {
    std::wstring out;
    out.push_back((attrs & FILE_ATTRIBUTE_READONLY) ? L'R' : L'-');
    out.push_back((attrs & FILE_ATTRIBUTE_HIDDEN) ? L'H' : L'-');
    out.push_back((attrs & FILE_ATTRIBUTE_SYSTEM) ? L'S' : L'-');
    out.push_back((attrs & FILE_ATTRIBUTE_ARCHIVE) ? L'A' : L'-');
    out.push_back((attrs & FILE_ATTRIBUTE_COMPRESSED) ? L'C' : L'-');
    return out;
}

bool isKeyDown(Windows::System::VirtualKey key) {
    const auto state = Microsoft::UI::Input::InputKeyboardSource::GetKeyStateForCurrentThread(key);
    return (state & Windows::UI::Core::CoreVirtualKeyStates::Down) == Windows::UI::Core::CoreVirtualKeyStates::Down;
}

SolidColorBrush makeBrush(blitter::model::RgbColor c) {
    return SolidColorBrush(Windows::UI::ColorHelper::FromArgb(255, c.r, c.g, c.b));
}

void applyAppIcon(Microsoft::UI::Windowing::AppWindow const& aw) {
    if (!aw) return;
    wchar_t exePath[MAX_PATH]{};
    if (GetModuleFileNameW(nullptr, exePath, MAX_PATH) == 0) return;
    const auto icoPath = blitter::core::Paths::join(blitter::core::Paths::parent(exePath), L"BlitterApp.ico");
    if (GetFileAttributesW(icoPath.c_str()) != INVALID_FILE_ATTRIBUTES) {
        aw.SetIcon(hstring(icoPath));
    }
}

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

bool gitStatusEqual(const blitter::git::FolderGitStatus& a, const blitter::git::FolderGitStatus& b) {
    if (a.isWorkingCopy != b.isWorkingCopy || a.repoRoot != b.repoRoot || a.branch != b.branch ||
        a.ahead != b.ahead || a.behind != b.behind || a.entryStates.size() != b.entryStates.size()) {
        return false;
    }
    for (const auto& [k, v] : a.entryStates) {
        const auto it = b.entryStates.find(k);
        if (it == b.entryStates.end() || it->second.state != v.state ||
            it->second.ahead != v.ahead || it->second.behind != v.behind) {
            return false;
        }
    }
    return true;
}

void copyTextToClipboard(const std::wstring& text) {
    if (!OpenClipboard(nullptr)) return;
    EmptyClipboard();
    const std::size_t bytes = (text.size() + 1) * sizeof(wchar_t);
    HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, bytes);
    if (mem) {
        void* dst = GlobalLock(mem);
        if (dst) {
            std::memcpy(dst, text.c_str(), bytes);
            GlobalUnlock(mem);
        }
        SetClipboardData(CF_UNICODETEXT, mem);
    }
    CloseClipboard();
}

MenuFlyoutItem makeFlyoutItem(const wchar_t* text, const wchar_t* glyph, std::function<void()> onClick) {
    MenuFlyoutItem item;
    item.Text(text);
    if (glyph != nullptr && glyph[0] != L'\0') {
        FontIcon icon;
        icon.Glyph(glyph);
        item.Icon(icon);
    }
    item.Click([cb = std::move(onClick)](auto&&, auto&&) { if (cb) cb(); });
    return item;
}

template <typename T>
T findDataContextInAncestors(DependencyObject start) {
    DependencyObject cur = start;
    while (cur) {
        if (auto fe = cur.try_as<FrameworkElement>()) {
            if (auto dc = fe.DataContext()) {
                if (auto typed = dc.try_as<T>()) return typed;
            }
        }
        cur = VisualTreeHelper::GetParent(cur);
    }
    return nullptr;
}

TextBox findDescendantTextBox(DependencyObject parent) {
    if (!parent) return nullptr;
    const int count = VisualTreeHelper::GetChildrenCount(parent);
    for (int i = 0; i < count; ++i) {
        auto child = VisualTreeHelper::GetChild(parent, i);
        if (auto tb = child.try_as<TextBox>()) return tb;
        if (auto found = findDescendantTextBox(child)) return found;
    }
    return nullptr;
}

bool isTextInputFocused(XamlRoot const& xamlRoot) {
    if (!xamlRoot) return false;
    auto focused = FocusManager::GetFocusedElement(xamlRoot);
    if (!focused) return false;
    if (focused.try_as<TextBox>() || focused.try_as<ComboBox>() || focused.try_as<RichEditBox>()) {
        return true;
    }
    return false;
}

std::string extractJsonStringField(const std::string& json, const std::string& field) {
    const std::string needle = "\"" + field + "\"";
    auto pos = json.find(needle);
    if (pos == std::string::npos) return {};
    pos = json.find(':', pos + needle.size());
    if (pos == std::string::npos) return {};
    pos = json.find('"', pos + 1);
    if (pos == std::string::npos) return {};
    ++pos;
    std::string out;
    bool esc = false;
    while (pos < json.size()) {
        const char c = json[pos++];
        if (esc) { out.push_back(c); esc = false; }
        else if (c == '\\') esc = true;
        else if (c == '"') break;
        else out.push_back(c);
    }
    return out;
}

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
    colSizeWidth_ = saved.colSizeWidth;
    colModWidth_ = saved.colModWidth;
    colKindWidth_ = saved.colKindWidth;
    colGitWidth_ = saved.colGitWidth;

    if (!saved.themeLight.empty()) settings.theme.light = saved.themeLight;
    if (!saved.themeDark.empty()) settings.theme.dark = saved.themeDark;
    dragCopies_ = (lowerStr(settings.files.dragDrop) == L"copy");
    DragCopiesMenuItem().IsChecked(dragCopies_);
    workspace_.setSettings(std::move(settings));

    LeftTreeCol().Width(GridLength{saved.leftTreeWidth, GridUnitType::Pixel});
    RightTreeCol().Width(GridLength{saved.rightTreeWidth, GridUnitType::Pixel});

    workspace_.mutableState(blitter::model::Side::Left).recentFolders = saved.leftRecent;
    workspace_.mutableState(blitter::model::Side::Right).recentFolders = saved.rightRecent;

    if (saved.showHidden && !workspace_.showsHiddenFiles()) workspace_.toggleHiddenFiles();

    // Restore tabs (backward-compatible fallback to leftPath / rightPath)
    auto filterExistingPaths = [](const std::vector<std::wstring>& raw, const std::wstring& fallback) {
        std::vector<std::wstring> out;
        for (const auto& p : raw) {
            if (!p.empty() && std::filesystem::exists(p)) out.push_back(p);
        }
        if (out.empty() && !fallback.empty() && std::filesystem::exists(fallback)) {
            out.push_back(fallback);
        }
        return out;
    };
    const auto leftTabs = filterExistingPaths(saved.leftTabs, saved.leftPath);
    const auto rightTabs = filterExistingPaths(saved.rightTabs, saved.rightPath);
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

    Closed([this](auto&&, auto&&) { saveWindowState(); });
    RootGrid().ActualThemeChanged([this](auto&&, auto&&) { applyThemeToChrome(); });
    workspace_.onChange = [this]() { render(); };

    auto dispatcher = DispatcherQueue();
    auto weakSelf = get_weak();
    jobQueue_.setOnChange([weakSelf, dispatcher]() {
        dispatcher.TryEnqueue([weakSelf]() { if (auto strong = weakSelf.get()) strong->renderJobsStrip(); });
    });

    leftItems_ = single_threaded_observable_vector<Windows::Foundation::IInspectable>();
    rightItems_ = single_threaded_observable_vector<Windows::Foundation::IInspectable>();
    LeftListView().ItemsSource(leftItems_);
    RightListView().ItemsSource(rightItems_);

    applyColumnWidths();
    applyTheme();

    // Create embedded Scintilla editor panes for Left & Right sides
    leftEditor_ = std::make_unique<blitter::editor::EditorPaneController>(LeftEditorHost(), DispatcherQueue(), hwnd_);
    rightEditor_ = std::make_unique<blitter::editor::EditorPaneController>(RightEditorHost(), DispatcherQueue(), hwnd_);
    auto wireEditor = [this](blitter::model::Side side, blitter::editor::EditorPaneController* ed) {
        if (!ed) return;
        ed->onTabsChanged = [this, side]() { renderTabBar(side); };
        ed->onRequestFind = [this, side]() { workspace_.activate(side); showEditorFindWindow(false); };
        ed->onRequestReplace = [this, side]() { workspace_.activate(side); showEditorFindWindow(true); };
        ed->onRequestOutput = [this]() { toggleOutputPane(); };
    };
    wireEditor(blitter::model::Side::Left, leftEditor_.get());
    wireEditor(blitter::model::Side::Right, rightEditor_.get());
    syncEditorsThemeAndFont();

    FontFamily monoInit{hstring(monoFontFamilyName_)};
    LeftPathBox().FontFamily(monoInit);
    RightPathBox().FontFamily(monoInit);
    LeftQuickFilterText().FontFamily(monoInit);
    RightQuickFilterText().FontFamily(monoInit);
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
    leftForceRefresh_ = true;
    rightForceRefresh_ = true;
    syncEditorsThemeAndFont();
    render();
}

void MainWindow::setFontFamily(const std::wstring& family) {
    if (family.empty() || family == fontFamilyName_) return;
    fontFamilyName_ = family;
    if (auto leftRoots = LeftTreeView().ItemsSource().try_as<Windows::Foundation::Collections::IObservableVector<BlitterApp::FolderNodeViewModel>>()) updateTreeFontRecursive(leftRoots);
    if (auto rightRoots = RightTreeView().ItemsSource().try_as<Windows::Foundation::Collections::IObservableVector<BlitterApp::FolderNodeViewModel>>()) updateTreeFontRecursive(rightRoots);
    leftForceRefresh_ = true;
    rightForceRefresh_ = true;
    render();
}

void MainWindow::setMonoFontFamily(const std::wstring& family) {
    if (family.empty() || family == monoFontFamilyName_) return;
    monoFontFamilyName_ = family;
    FontFamily mono{hstring(monoFontFamilyName_)};
    LeftPathBox().FontFamily(mono);
    RightPathBox().FontFamily(mono);
    LeftQuickFilterText().FontFamily(mono);
    RightQuickFilterText().FontFamily(mono);
    leftForceRefresh_ = true;
    rightForceRefresh_ = true;
    syncEditorsThemeAndFont();
    render();
}

void MainWindow::populateTreeRoots(TreeView const& tree) {
    auto roots = single_threaded_observable_vector<BlitterApp::FolderNodeViewModel>();
    FontFamily ff{hstring(fontFamilyName_)};

    for (const auto& fav : workspace_.settings().favoriteFolders) {
        const auto expanded = blitter::core::Paths::expandTilde(fav);
        const auto label = blitter::core::Paths::fileName(expanded);
        roots.Append(make<FolderNodeViewModel>(hstring(label.empty() ? expanded : label), hstring(expanded), L"\uE734", true, fontSize_, ff));
    }
    for (const auto& cloud : blitter::core::listCloudRoots()) {
        roots.Append(make<FolderNodeViewModel>(hstring(cloud.label), hstring(cloud.path), cloud.isSharePoint ? L"\uE774" : L"\uE753", true, fontSize_, ff));
    }
    for (const auto& vol : blitter::core::listVolumes()) {
        roots.Append(make<FolderNodeViewModel>(hstring(vol.label), hstring(vol.rootPath), vol.isNetwork ? L"\uE8CE" : L"\uEDA2", true, fontSize_, ff));
    }
    tree.ItemsSource(roots);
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
            if (auto strong = weakSelf.get()) {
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

        tabBorder.ContextRequested([this, side, i, isEditorMode](UIElement const& sender, ContextRequestedEventArgs const& args) {
            MenuFlyout menu;
            if (isEditorMode) {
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

blitter::editor::EditorPaneController* MainWindow::editorForSide(blitter::model::Side side) const noexcept {
    return (side == blitter::model::Side::Left) ? leftEditor_.get() : rightEditor_.get();
}

blitter::editor::EditorPaneController* MainWindow::activeOrPreferredEditor() const noexcept {
    const auto active = workspace_.activeSide();
    if (workspace_.paneMode(active) == blitter::model::PaneMode::Editor) {
        return editorForSide(active);
    }
    const auto other = blitter::model::opposite(active);
    if (workspace_.paneMode(other) == blitter::model::PaneMode::Editor) {
        return editorForSide(other);
    }
    return rightEditor_.get();
}

void MainWindow::openFileInEditor(blitter::model::Side targetSide, const std::wstring& filePath, int oneBasedLine) {
    if (filePath.empty()) return;
    if (workspace_.splitLayout() != blitter::model::SplitLayoutMode::Dual) {
        workspace_.setSplitLayout(blitter::model::SplitLayoutMode::Dual);
    }
    workspace_.setPaneMode(targetSide, blitter::model::PaneMode::Editor);
    workspace_.activate(targetSide);
    if (auto* ed = editorForSide(targetSide)) {
        ed->openFile(filePath);
        if (oneBasedLine > 0) {
            ed->gotoLine(oneBasedLine);
        } else {
            ed->focusActiveEditor();
        }
    }
    saveWindowState();
}

void MainWindow::syncEditorsThemeAndFont() {
    const auto activeId = lowerStr(workspace_.settings().theme.dark);
    const auto schemeOpt = blitter::model::ThemeCatalog::findBuiltIn(activeId);

    T27::Base16Palette pal;
    if (schemeOpt.has_value()) {
        pal.id = wideToUtf8(schemeOpt->name);
        pal.name = wideToUtf8(schemeOpt->title);
        pal.isDark = schemeOpt->isDark;
        for (std::size_t i = 0; i < 16; ++i) {
            const auto& c = schemeOpt->base[i];
            pal.base[i] = (static_cast<std::uint32_t>(c.r) << 16) |
                          (static_cast<std::uint32_t>(c.g) << 8) |
                          static_cast<std::uint32_t>(c.b);
        }
    } else {
        pal = T27::FindThemeById(resolvedTheme_.isDark ? "tomorrow-night" : "tomorrow");
    }

    const std::string monoUtf8 = wideToUtf8(monoFontFamilyName_.empty() ? L"Consolas" : monoFontFamilyName_);
    const int pt = std::clamp(static_cast<int>(std::lround(fontSize_ - 1.5)), 8, 28);
    if (leftEditor_) leftEditor_->applyTheme(pal, monoUtf8, pt);
    if (rightEditor_) rightEditor_->applyTheme(pal, monoUtf8, pt);
}

void MainWindow::closeEditorToolWindows() noexcept {
    if (editorFindWindow_) {
        auto copy = editorFindWindow_;
        editorFindWindow_ = nullptr;
        try { copy.Close(); } catch (...) {}
    }
}

void MainWindow::showEditorFindWindow(bool isReplace) {
    auto* ed = activeOrPreferredEditor();
    if (!ed) return;

    const std::string sel = ed->selectedTextUtf8();
    if (!sel.empty() && sel.find('\n') == std::string::npos && sel.find('\r') == std::string::npos) {
        editorFindState_.findText = sel;
    }

    if (editorFindWindow_) {
        if (editorFindWindowIsReplace_ == isReplace) {
            editorFindWindow_.Activate();
            return;
        }
        closeEditorToolWindows();
    }
    editorFindWindowIsReplace_ = isReplace;

    StackPanel root;
    root.Spacing(8);

    TextBox findBox;
    findBox.Header(box_value(L"Find what:"));
    findBox.Text(hstring(utf8ToWide(editorFindState_.findText)));
    root.Children().Append(findBox);

    TextBox replaceBox{nullptr};
    if (isReplace) {
        replaceBox = TextBox();
        replaceBox.Header(box_value(L"Replace with:"));
        replaceBox.Text(hstring(utf8ToWide(editorFindState_.replaceText)));
        root.Children().Append(replaceBox);
    }

    // SciTE options grid (2 columns)
    Grid optsGrid;
    optsGrid.ColumnSpacing(12);
    ColumnDefinition oc0, oc1;
    oc0.Width(GridLength{1, GridUnitType::Star});
    oc1.Width(GridLength{1, GridUnitType::Star});
    optsGrid.ColumnDefinitions().Append(oc0);
    optsGrid.ColumnDefinitions().Append(oc1);

    StackPanel col0, col1;
    col0.Spacing(2);
    col1.Spacing(2);

    CheckBox cbCase; cbCase.Content(box_value(L"Match case")); cbCase.IsChecked(editorFindState_.matchCase);
    CheckBox cbWord; cbWord.Content(box_value(L"Whole word")); cbWord.IsChecked(editorFindState_.wholeWord);
    CheckBox cbRegex; cbRegex.Content(box_value(L"Regular expression")); cbRegex.IsChecked(editorFindState_.useRegex);
    CheckBox cbSlash; cbSlash.Content(box_value(L"Transform backslash expressions")); cbSlash.IsChecked(editorFindState_.transformBackslash);
    col0.Children().Append(cbCase);
    col0.Children().Append(cbWord);
    col0.Children().Append(cbRegex);
    col0.Children().Append(cbSlash);

    CheckBox cbWrap; cbWrap.Content(box_value(L"Wrap around")); cbWrap.IsChecked(editorFindState_.wrapAround);
    CheckBox cbInSel; cbInSel.Content(box_value(L"Search in selection")); cbInSel.IsChecked(editorFindState_.inSelection);
    CheckBox cbRev; cbRev.Content(box_value(L"Reverse direction")); cbRev.IsChecked(editorFindState_.reverseDirection);
    col1.Children().Append(cbWrap);
    col1.Children().Append(cbInSel);
    col1.Children().Append(cbRev);

    Grid::SetColumn(col0, 0);
    Grid::SetColumn(col1, 1);
    optsGrid.Children().Append(col0);
    optsGrid.Children().Append(col1);
    root.Children().Append(optsGrid);

    TextBlock statusLabel;
    statusLabel.FontSize(12);
    statusLabel.Opacity(0.8);

    auto syncState = [this, findBox, replaceBox, cbCase, cbWord, cbRegex, cbSlash, cbWrap, cbInSel, cbRev]() {
        editorFindState_.findText = wideToUtf8(findBox.Text().c_str());
        if (replaceBox) editorFindState_.replaceText = wideToUtf8(replaceBox.Text().c_str());
        editorFindState_.matchCase = cbCase.IsChecked().Value();
        editorFindState_.wholeWord = cbWord.IsChecked().Value();
        editorFindState_.useRegex = cbRegex.IsChecked().Value();
        editorFindState_.transformBackslash = cbSlash.IsChecked().Value();
        editorFindState_.wrapAround = cbWrap.IsChecked().Value();
        editorFindState_.inSelection = cbInSel.IsChecked().Value();
        editorFindState_.reverseDirection = cbRev.IsChecked().Value();
    };

    StackPanel row1;
    row1.Orientation(Orientation::Horizontal);
    row1.Spacing(6);

    Button btnFindNext;
    btnFindNext.Content(box_value(L"Find Next"));
    btnFindNext.Click([this, syncState, statusLabel](auto&&, auto&&) {
        syncState();
        std::wstring st;
        if (auto* target = activeOrPreferredEditor()) {
            target->findMatch(editorFindState_, !editorFindState_.reverseDirection, &st);
        }
        statusLabel.Text(hstring(st));
    });
    row1.Children().Append(btnFindNext);

    Button btnFindPrev;
    btnFindPrev.Content(box_value(L"Find Previous"));
    btnFindPrev.Click([this, syncState, statusLabel](auto&&, auto&&) {
        syncState();
        std::wstring st;
        if (auto* target = activeOrPreferredEditor()) {
            target->findMatch(editorFindState_, editorFindState_.reverseDirection, &st);
        }
        statusLabel.Text(hstring(st));
    });
    row1.Children().Append(btnFindPrev);

    Button btnMarkAll;
    btnMarkAll.Content(box_value(L"Mark All"));
    btnMarkAll.Click([this, syncState, statusLabel](auto&&, auto&&) {
        syncState();
        std::wstring st;
        if (auto* target = activeOrPreferredEditor()) {
            target->markAllMatches(editorFindState_, &st);
        }
        statusLabel.Text(hstring(st));
    });
    row1.Children().Append(btnMarkAll);

    Button btnFilter;
    btnFilter.Content(box_value(L"Filter Lines"));
    btnFilter.Click([this, syncState, statusLabel](auto&&, auto&&) {
        syncState();
        std::wstring st;
        if (auto* target = activeOrPreferredEditor()) {
            target->filterMatchingLines(editorFindState_, &st);
        }
        statusLabel.Text(hstring(st));
    });
    row1.Children().Append(btnFilter);

    Button btnClearFilter;
    btnClearFilter.Content(box_value(L"Show All"));
    btnClearFilter.Click([this, statusLabel](auto&&, auto&&) {
        std::wstring st;
        if (auto* target = activeOrPreferredEditor()) {
            target->clearLineFilter(&st);
        }
        statusLabel.Text(hstring(st));
    });
    row1.Children().Append(btnClearFilter);
    root.Children().Append(row1);

    if (isReplace) {
        StackPanel row2;
        row2.Orientation(Orientation::Horizontal);
        row2.Spacing(6);

        Button btnReplace;
        btnReplace.Content(box_value(L"Replace"));
        btnReplace.Click([this, syncState, statusLabel](auto&&, auto&&) {
            syncState();
            std::wstring st;
            if (auto* target = activeOrPreferredEditor()) {
                target->replaceCurrent(editorFindState_, &st);
            }
            statusLabel.Text(hstring(st));
        });
        row2.Children().Append(btnReplace);

        Button btnReplaceAll;
        btnReplaceAll.Content(box_value(L"Replace All"));
        btnReplaceAll.Click([this, syncState, statusLabel](auto&&, auto&&) {
            syncState();
            std::wstring st;
            if (auto* target = activeOrPreferredEditor()) {
                target->replaceAll(editorFindState_, &st);
            }
            statusLabel.Text(hstring(st));
        });
        row2.Children().Append(btnReplaceAll);
        root.Children().Append(row2);
    }

    root.Children().Append(statusLabel);

    Window win;
    win.Title(isReplace ? L"Replace" : L"Find");
    win.SystemBackdrop(Microsoft::UI::Xaml::Media::MicaBackdrop());

    Border wrapper;
    wrapper.Padding({16, 16, 16, 16});
    wrapper.RequestedTheme(RootGrid().ActualTheme());
    wrapper.Child(root);
    wrapper.KeyDown([this, win, syncState, statusLabel](auto&&, KeyRoutedEventArgs const& e) {
        if (e.Key() == Windows::System::VirtualKey::Escape) {
            win.Close();
            e.Handled(true);
        } else if (e.Key() == Windows::System::VirtualKey::Enter) {
            syncState();
            std::wstring st;
            const bool rev = isKeyDown(Windows::System::VirtualKey::Shift) ? !editorFindState_.reverseDirection : editorFindState_.reverseDirection;
            if (auto* target = activeOrPreferredEditor()) {
                target->findMatch(editorFindState_, !rev, &st);
            }
            statusLabel.Text(hstring(st));
            e.Handled(true);
        }
    });
    win.Content(wrapper);

    const double scale = RootGrid().XamlRoot() ? RootGrid().XamlRoot().RasterizationScale() : 1.0;
    const int pixW = static_cast<int>(std::lround(540 * scale));
    const int pixH = static_cast<int>(std::lround((isReplace ? 420 : 340) * scale));
    if (auto appWin = win.AppWindow()) {
        applyAppIcon(appWin);
        appWin.Resize({pixW, pixH});
        if (auto presenter = appWin.Presenter().try_as<Microsoft::UI::Windowing::OverlappedPresenter>()) {
            presenter.IsMaximizable(false);
            presenter.IsMinimizable(false);
            presenter.IsAlwaysOnTop(true);
        }
    }

    win.Closed([this](auto&&, auto&&) {
        editorFindWindow_ = nullptr;
    });
    editorFindWindow_ = win;
    win.Activate();
    findBox.Focus(FocusState::Programmatic);
    findBox.SelectAll();
}

void MainWindow::toggleOutputPane() {
    const bool show = (OutputPanel().Visibility() != Visibility::Visible);
    OutputPanel().Visibility(show ? Visibility::Visible : Visibility::Collapsed);
    if (outputDockedRight_) {
        RightDockOutputHost().Visibility(show ? Visibility::Visible : Visibility::Collapsed);
        RightDockOutputCol().Width(show ? GridLength{420.0, GridUnitType::Pixel} : GridLength{0.0, GridUnitType::Pixel});
    }
}

void MainWindow::runSelfTest() {
    int failures = 0;
    std::ostringstream log;
    auto check = [&](bool cond, const char* name) {
        if (cond) {
            log << "PASS: " << name << "\n";
        } else {
            ++failures;
            log << "FAIL: " << name << "\n";
        }
    };

    // 1. Switch Right pane to Editor mode and verify split layout & visibility
    workspace_.setSplitLayout(blitter::model::SplitLayoutMode::Dual);
    workspace_.setPaneMode(blitter::model::Side::Left, blitter::model::PaneMode::Files);
    workspace_.setPaneMode(blitter::model::Side::Right, blitter::model::PaneMode::Editor);
    workspace_.activate(blitter::model::Side::Right);
    check(RightEditorHost().Visibility() == Visibility::Visible, "right_editor_host_visible");
    check(RightFilesHost().Visibility() == Visibility::Collapsed, "right_files_host_collapsed");
    check(rightEditor_ && rightEditor_->activeTab() && rightEditor_->activeTab()->editor, "right_scintilla_created");

    if (rightEditor_ && rightEditor_->activeTab() && rightEditor_->activeTab()->editor) {
        auto tab = rightEditor_->activeTab();
        auto& sci = tab->editor->Call();
        const std::string sample =
            "// Header line 0\n"
            "int alpha = 1;\n"
            "int beta_match = 2;\n"
            "int gamma = 3;\n"
            "int delta_match = 4;\n";
        sci.SetText(sample.c_str());
        T27::AttachLexer(sci, "cpp");
        check(sci.LineCount() >= 5, "scintilla_text_loaded");
        check(sci.Length() == static_cast<Scintilla::Position>(sample.size()), "scintilla_length_matches");

        // 2. Find (regex + case)
        blitter::editor::EditorFindState fs;
        fs.findText = "[a-z]+_match";
        fs.useRegex = true;
        fs.matchCase = true;
        std::wstring st;
        check(rightEditor_->findMatch(fs, true, &st), "find_regex_match");

        // 3. Mark All
        check(rightEditor_->markAllMatches(fs, &st) == 2, "mark_all_two_matches");

        // 4. Filter Lines & Clear Line Filter
        check(rightEditor_->filterMatchingLines(fs, &st) == 2, "filter_lines_count");
        check(tab->isFiltered && tab->filteredVisibleLines == 2, "filter_lines_state");
        rightEditor_->clearLineFilter(&st);
        check(!tab->isFiltered, "clear_line_filter_state");

        // 5. Replace All
        fs.findText = "_match";
        fs.replaceText = "_hit";
        fs.useRegex = false;
        check(rightEditor_->replaceAll(fs, &st) == 2, "replace_all_two_occurrences");

        // 6. UnSlash helper
        check(blitter::editor::UnSlash("a\\nb\\tc") == "a\nb\tc", "unslash_transform");

        // 7. Zoom & Word Wrap
        rightEditor_->adjustZoom(2);
        check(sci.Zoom() == 2, "editor_zoom_in");
        rightEditor_->resetZoom();
        check(sci.Zoom() == 0, "editor_zoom_reset");
        rightEditor_->toggleWordWrap();
        check(sci.WrapMode() == Scintilla::Wrap::Word, "editor_word_wrap_on");
        rightEditor_->toggleWordWrap();

        // 8. Editor tabs & single-pane toggle
        const std::size_t beforeTabs = rightEditor_->tabCount();
        rightEditor_->newDocument();
        check(rightEditor_->tabCount() == beforeTabs + 1, "editor_new_tab");
        workspace_.toggleSinglePane();
        check(workspace_.splitLayout() == blitter::model::SplitLayoutMode::SingleRight, "single_pane_toggle");
        workspace_.toggleSinglePane();
        check(workspace_.splitLayout() == blitter::model::SplitLayoutMode::Dual, "dual_pane_restore");
    }

    const auto logPath = std::filesystem::temp_directory_path() / L"blitter-selftest.log";
    std::ofstream out(logPath, std::ios::trunc);
    out << log.str() << (failures == 0 ? "BLITTER SELFTEST PASS\n" : "BLITTER SELFTEST FAIL\n");
    out.close();

    App::selfTestExitCode() = (failures == 0 ? 0 : 1);
    Close();
}

void MainWindow::OnToggleOutputClick(Windows::Foundation::IInspectable const&, RoutedEventArgs const&) {
    toggleOutputPane();
}

void MainWindow::OnOutputToggleDockClick(Windows::Foundation::IInspectable const&, RoutedEventArgs const&) {
    outputDockedRight_ = !outputDockedRight_;
    auto panel = OutputPanel();
    if (outputDockedRight_) {
        BottomDockOutputHost().Children().Clear();
        RightDockOutputHost().Children().Append(panel);
        RightDockOutputHost().Visibility(Visibility::Visible);
        RightDockOutputCol().Width(GridLength{420.0, GridUnitType::Pixel});
        panel.BorderThickness({1, 0, 0, 0});
        OutputListRow().Height(GridLength{1, GridUnitType::Star});
        OutputDockButton().Content(box_value(L"Dock Bottom"));
    } else {
        RightDockOutputHost().Children().Clear();
        RightDockOutputHost().Visibility(Visibility::Collapsed);
        RightDockOutputCol().Width(GridLength{0.0, GridUnitType::Pixel});
        BottomDockOutputHost().Children().Append(panel);
        panel.BorderThickness({0, 1, 0, 0});
        OutputListRow().Height(GridLength{170.0, GridUnitType::Pixel});
        OutputDockButton().Content(box_value(L"Dock Right"));
    }
}

void MainWindow::OnOutputStopClick(Windows::Foundation::IInspectable const&, RoutedEventArgs const&) {
    if (outputCancel_) {
        outputCancel_->store(true, std::memory_order_relaxed);
        OutputStatusText().Text(L"Cancelled.");
    }
}

void MainWindow::OnOutputClearClick(Windows::Foundation::IInspectable const&, RoutedEventArgs const&) {
    OutputResultsList().Items().Clear();
    OutputStatusText().Text(L"");
}

void MainWindow::OnOutputFindInFilesClick(Windows::Foundation::IInspectable const&, RoutedEventArgs const&) {
    const std::string needle = wideToUtf8(OutputSearchBox().Text().c_str());
    if (needle.empty()) return;

    if (outputCancel_) outputCancel_->store(true, std::memory_order_relaxed);
    outputCancel_ = std::make_shared<std::atomic<bool>>(false);
    OutputResultsList().Items().Clear();

    // Pick folder from active Files pane (or Left side's location)
    const auto active = workspace_.activeSide();
    const auto folderSide = (workspace_.paneMode(active) == blitter::model::PaneMode::Files) ? active : blitter::model::Side::Left;
    outputBaseDir_ = workspace_.state(folderSide).location;
    OutputStatusText().Text(hstring(L"Searching " + outputBaseDir_ + L"…"));

    const bool matchCase = OutputMatchCaseCheck().IsChecked().Value();
    auto dispatcher = DispatcherQueue();
    auto weakSelf = get_weak();

    T27::FindInFilesAsync(
        outputBaseDir_,
        needle,
        matchCase,
        outputCancel_,
        [dispatcher, weakSelf](T27::SearchHit hit) {
            dispatcher.TryEnqueue([weakSelf, hit = std::move(hit)]() {
                auto strong = weakSelf.get();
                if (!strong) return;
                const std::wstring line = hit.filePath + L"(" + std::to_wstring(hit.lineNumber) + L"): " + utf8ToWide(hit.preview);
                strong->OutputResultsList().Items().Append(box_value(hstring(line)));
            });
        },
        [dispatcher, weakSelf](int totalHits, int filesScanned) {
            dispatcher.TryEnqueue([weakSelf, totalHits, filesScanned]() {
                auto strong = weakSelf.get();
                if (!strong) return;
                strong->OutputStatusText().Text(hstring(std::format(L"{} hit(s) in {} file(s)", totalHits, filesScanned)));
            });
        });
}

void MainWindow::OnOutputRunCmdClick(Windows::Foundation::IInspectable const&, RoutedEventArgs const&) {
    const std::wstring cmd = OutputCmdBox().Text().c_str();
    if (cmd.empty()) return;

    if (outputCancel_) outputCancel_->store(true, std::memory_order_relaxed);
    outputCancel_ = std::make_shared<std::atomic<bool>>(false);
    OutputResultsList().Items().Clear();

    const auto active = workspace_.activeSide();
    const auto folderSide = (workspace_.paneMode(active) == blitter::model::PaneMode::Files) ? active : blitter::model::Side::Left;
    outputBaseDir_ = workspace_.state(folderSide).location;
    OutputStatusText().Text(hstring(L"Running: " + cmd));

    auto dispatcher = DispatcherQueue();
    auto weakSelf = get_weak();

    T27::RunCommandAsync(
        cmd,
        outputBaseDir_,
        outputCancel_,
        [dispatcher, weakSelf](std::string line) {
            dispatcher.TryEnqueue([weakSelf, line = std::move(line)]() {
                auto strong = weakSelf.get();
                if (!strong) return;
                strong->OutputResultsList().Items().Append(box_value(hstring(utf8ToWide(line))));
            });
        },
        [dispatcher, weakSelf](DWORD exitCode) {
            dispatcher.TryEnqueue([weakSelf, exitCode]() {
                auto strong = weakSelf.get();
                if (!strong) return;
                strong->OutputStatusText().Text(hstring(std::format(L"Exited with code {}", exitCode)));
            });
        });
}

void MainWindow::OnOutputResultDoubleTapped(Windows::Foundation::IInspectable const&, DoubleTappedRoutedEventArgs const&) {
    if (auto sel = OutputResultsList().SelectedItem()) {
        const std::wstring text = unbox_value_or<hstring>(sel, L"").c_str();
        if (auto loc = T27::ParseErrorLocation(wideToUtf8(text), outputBaseDir_)) {
            const auto targetSide = (workspace_.paneMode(blitter::model::Side::Right) == blitter::model::PaneMode::Editor)
                ? blitter::model::Side::Right
                : (workspace_.paneMode(blitter::model::Side::Left) == blitter::model::PaneMode::Editor
                       ? blitter::model::Side::Left
                       : blitter::model::Side::Right);
            openFileInEditor(targetSide, loc->filePath, loc->lineNumber);
        }
    }
}

void MainWindow::OnNewTabClick(Windows::Foundation::IInspectable const&, RoutedEventArgs const&) {
    openNewTabOnSide(workspace_.activeSide());
}
void MainWindow::OnCloseTabClick(Windows::Foundation::IInspectable const&, RoutedEventArgs const&) {
    const auto side = workspace_.activeSide();
    if (workspace_.paneMode(side) == blitter::model::PaneMode::Editor) {
        if (auto* ed = editorForSide(side)) ed->closeActiveTab();
        return;
    }
    closeTabOnSide(side, workspace_.activeTabIndex(side));
}
void MainWindow::OnNextTabClick(Windows::Foundation::IInspectable const&, RoutedEventArgs const&) {
    const auto side = workspace_.activeSide();
    if (workspace_.paneMode(side) == blitter::model::PaneMode::Editor) {
        if (auto* ed = editorForSide(side)) { ed->nextTab(); ed->focusActiveEditor(); }
        return;
    }
    workspace_.nextTab(side);
    if (workspace_.state(side).status != blitter::model::LoadStatus::Loaded) {
        loadSideAsync(side, workspace_.state(side).location);
    }
    saveWindowState();
}
void MainWindow::OnPrevTabClick(Windows::Foundation::IInspectable const&, RoutedEventArgs const&) {
    const auto side = workspace_.activeSide();
    if (workspace_.paneMode(side) == blitter::model::PaneMode::Editor) {
        if (auto* ed = editorForSide(side)) { ed->prevTab(); ed->focusActiveEditor(); }
        return;
    }
    workspace_.prevTab(side);
    if (workspace_.state(side).status != blitter::model::LoadStatus::Loaded) {
        loadSideAsync(side, workspace_.state(side).location);
    }
    saveWindowState();
}
void MainWindow::OnLeftNewTabClick(Windows::Foundation::IInspectable const&, RoutedEventArgs const&) {
    openNewTabOnSide(blitter::model::Side::Left);
}
void MainWindow::OnRightNewTabClick(Windows::Foundation::IInspectable const&, RoutedEventArgs const&) {
    openNewTabOnSide(blitter::model::Side::Right);
}
void MainWindow::OnLayoutDualClick(Windows::Foundation::IInspectable const&, RoutedEventArgs const&) {
    workspace_.setSplitLayout(blitter::model::SplitLayoutMode::Dual);
    saveWindowState();
}
void MainWindow::OnToggleSinglePaneClick(Windows::Foundation::IInspectable const&, RoutedEventArgs const&) {
    workspace_.toggleSinglePane();
    saveWindowState();
}
void MainWindow::OnLeftToggleSinglePaneClick(Windows::Foundation::IInspectable const&, RoutedEventArgs const&) {
    workspace_.activate(blitter::model::Side::Left);
    workspace_.toggleSinglePane();
    saveWindowState();
}
void MainWindow::OnRightToggleSinglePaneClick(Windows::Foundation::IInspectable const&, RoutedEventArgs const&) {
    workspace_.activate(blitter::model::Side::Right);
    workspace_.toggleSinglePane();
    saveWindowState();
}
void MainWindow::OnSplitResetClick(Windows::Foundation::IInspectable const&, RoutedEventArgs const&) {
    workspace_.resetSplitRatio();
    saveWindowState();
}
void MainWindow::OnSplit3070Click(Windows::Foundation::IInspectable const&, RoutedEventArgs const&) {
    workspace_.setSplitLayout(blitter::model::SplitLayoutMode::Dual);
    workspace_.setSplitRatio(0.30);
    saveWindowState();
}
void MainWindow::OnSplit5050Click(Windows::Foundation::IInspectable const&, RoutedEventArgs const&) {
    workspace_.setSplitLayout(blitter::model::SplitLayoutMode::Dual);
    workspace_.setSplitRatio(0.50);
    saveWindowState();
}
void MainWindow::OnSplit7030Click(Windows::Foundation::IInspectable const&, RoutedEventArgs const&) {
    workspace_.setSplitLayout(blitter::model::SplitLayoutMode::Dual);
    workspace_.setSplitRatio(0.70);
    saveWindowState();
}
void MainWindow::OnTogglePaneModeClick(Windows::Foundation::IInspectable const&, RoutedEventArgs const&) {
    workspace_.togglePaneMode(workspace_.activeSide());
    saveWindowState();
}
void MainWindow::OnLeftTogglePaneModeClick(Windows::Foundation::IInspectable const&, RoutedEventArgs const&) {
    workspace_.activate(blitter::model::Side::Left);
    workspace_.togglePaneMode(blitter::model::Side::Left);
    saveWindowState();
}
void MainWindow::OnRightTogglePaneModeClick(Windows::Foundation::IInspectable const&, RoutedEventArgs const&) {
    workspace_.activate(blitter::model::Side::Right);
    workspace_.togglePaneMode(blitter::model::Side::Right);
    saveWindowState();
}
void MainWindow::OnCenterSplitterDoubleTapped(Windows::Foundation::IInspectable const&, DoubleTappedRoutedEventArgs const&) {
    workspace_.resetSplitRatio();
    saveWindowState();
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
// Inline Rename (F2 directly in the ListView row!)
// ---------------------------------------------------------------------------

void MainWindow::OnRenameClick(Windows::Foundation::IInspectable const&, RoutedEventArgs const&) {
    const auto side = workspace_.activeSide();
    const auto& st = workspace_.state(side);
    if (st.selection.size() != 1) return;

    auto listView = (side == blitter::model::Side::Left) ? LeftListView() : RightListView();
    auto items = (side == blitter::model::Side::Left) ? leftItems_ : rightItems_;
    const auto targetName = *st.selection.begin();

    for (uint32_t i = 0; i < items.Size(); ++i) {
        if (auto vm = items.GetAt(i).try_as<BlitterApp::FileEntryViewModel>()) {
            if (vm.Name().c_str() == targetName) {
                editingVm_ = vm;
                editingSide_ = side;
                vm.EditText(vm.Name());
                vm.IsEditing(true);

                auto dispatcher = DispatcherQueue();
                dispatcher.TryEnqueue([listView, i, targetName]() {
                    if (auto container = listView.ContainerFromIndex(static_cast<int32_t>(i))) {
                        if (auto tb = findDescendantTextBox(container)) {
                            tb.Focus(FocusState::Programmatic);
                            const auto dot = targetName.find_last_of(L'.');
                            const int32_t selLen = static_cast<int32_t>((dot != std::wstring::npos && dot > 0) ? dot : targetName.size());
                            tb.Select(0, selLen);
                        }
                    }
                });
                return;
            }
        }
    }
}

void MainWindow::commitInlineRename(BlitterApp::FileEntryViewModel const& vm, bool commit) {
    if (!vm || !vm.IsEditing()) return;
    const std::wstring oldName = vm.Name().c_str();
    const std::wstring newName = vm.EditText().c_str();
    vm.IsEditing(false);
    editingVm_ = nullptr;

    if (!commit || newName.empty() || newName == oldName) return;

    const auto folder = workspace_.state(editingSide_).entriesLocation;
    const auto res = blitter::core::FileOperations::renameItem(blitter::core::Paths::join(folder, oldName), newName);
    if (res.ok()) {
        undoJournal_.record({blitter::model::UndoKind::Rename, L"Rename", res.affectedPairs});
        reloadBothSides();
    } else if (!res.errors.empty()) {
        showInfoDialog(L"Rename Failed", res.errors.front().message);
    }
}

void MainWindow::OnInlineRenameKeyDown(Windows::Foundation::IInspectable const& sender, KeyRoutedEventArgs const& e) {
    auto tb = sender.try_as<TextBox>();
    if (!tb) return;
    auto vm = tb.DataContext().try_as<BlitterApp::FileEntryViewModel>();
    if (!vm) return;

    if (e.Key() == Windows::System::VirtualKey::Enter) {
        commitInlineRename(vm, true);
        e.Handled(true);
    } else if (e.Key() == Windows::System::VirtualKey::Escape) {
        commitInlineRename(vm, false);
        e.Handled(true);
    }
}

void MainWindow::OnInlineRenameLostFocus(Windows::Foundation::IInspectable const& sender, RoutedEventArgs const&) {
    if (auto tb = sender.try_as<TextBox>()) {
        if (auto vm = tb.DataContext().try_as<BlitterApp::FileEntryViewModel>()) {
            commitInlineRename(vm, true);
        }
    }
}

// ---------------------------------------------------------------------------
// Fast Filter (macOS Blitter parity: type to Highlight, * to Filter, Up/Down to jump)
// ---------------------------------------------------------------------------

void MainWindow::OnRootCharacterReceived(UIElement const&, CharacterReceivedRoutedEventArgs const& args) {
    if (editingVm_ || isTextInputFocused(RootGrid().XamlRoot())) return;
    if (workspace_.paneMode(workspace_.activeSide()) == blitter::model::PaneMode::Editor) return;
    if (isKeyDown(Windows::System::VirtualKey::Control) || isKeyDown(Windows::System::VirtualKey::Menu)) return;

    const wchar_t ch = args.Character();
    if (ch < 32 || ch == 127) return;

    const auto side = workspace_.activeSide();
    const auto& existing = workspace_.state(side).quickFilter;

    std::wstring nextPattern;
    bool filterMode = false;
    if (existing.has_value()) {
        nextPattern = existing->pattern;
        filterMode = existing->filterMode;
        nextPattern.push_back(ch);
    } else if (ch == L'*') {
        // '*' enters Filter mode with an empty pattern (macOS Blitter parity)
        filterMode = true;
    } else {
        nextPattern.push_back(ch);
    }
    workspace_.setQuickFilter(side, nextPattern, filterMode);
    if (!filterMode) {
        jumpQuickFilterMatch(side, true);
    }
    args.Handled(true);
}

void MainWindow::jumpQuickFilterMatch(blitter::model::Side side, bool forward) {
    const auto& st = workspace_.state(side);
    if (st.highlighted.empty()) return;

    std::vector<std::size_t> matchRows;
    for (std::size_t i = 0; i < st.visibleEntries.size(); ++i) {
        if (st.highlighted.contains(st.visibleEntries[i].entry.name)) {
            matchRows.push_back(i);
        }
    }
    if (matchRows.empty()) return;

    std::size_t currentRow = 0;
    bool hasCurrent = false;
    if (!st.selection.empty()) {
        const auto it = st.visibleIndex.find(*st.selection.begin());
        if (it != st.visibleIndex.end()) { currentRow = it->second; hasCurrent = true; }
    }

    std::size_t targetRow = matchRows.front();
    if (hasCurrent) {
        if (forward) {
            auto it = std::upper_bound(matchRows.begin(), matchRows.end(), currentRow);
            targetRow = (it != matchRows.end()) ? *it : matchRows.front();
        } else {
            auto it = std::lower_bound(matchRows.begin(), matchRows.end(), currentRow);
            targetRow = (it != matchRows.begin()) ? *std::prev(it) : matchRows.back();
        }
    }

    auto listView = (side == blitter::model::Side::Left) ? LeftListView() : RightListView();
    auto items = (side == blitter::model::Side::Left) ? leftItems_ : rightItems_;
    if (targetRow < items.Size()) {
        auto item = items.GetAt(static_cast<uint32_t>(targetRow));
        updatingSelection_ = true;
        listView.SelectedItems().Clear();
        listView.SelectedItems().Append(item);
        listView.ScrollIntoView(item);
        updatingSelection_ = false;
        workspace_.setSelection(side, {st.visibleEntries[targetRow].entry.name});
    }
}

void MainWindow::OnLeftToggleFilterModeClick(Windows::Foundation::IInspectable const&, RoutedEventArgs const&) {
    if (const auto& qf = workspace_.state(blitter::model::Side::Left).quickFilter) {
        workspace_.setQuickFilter(blitter::model::Side::Left, qf->pattern, !qf->filterMode);
    }
}
void MainWindow::OnLeftClearFilterClick(Windows::Foundation::IInspectable const&, RoutedEventArgs const&) {
    workspace_.clearQuickFilter(blitter::model::Side::Left);
}
void MainWindow::OnRightToggleFilterModeClick(Windows::Foundation::IInspectable const&, RoutedEventArgs const&) {
    if (const auto& qf = workspace_.state(blitter::model::Side::Right).quickFilter) {
        workspace_.setQuickFilter(blitter::model::Side::Right, qf->pattern, !qf->filterMode);
    }
}
void MainWindow::OnRightClearFilterClick(Windows::Foundation::IInspectable const&, RoutedEventArgs const&) {
    workspace_.clearQuickFilter(blitter::model::Side::Right);
}

// ---------------------------------------------------------------------------
// Splitters & Resize Grab Cursors (Center, Tree, and Columns)
// ---------------------------------------------------------------------------

void MainWindow::OnResizeSplitterEntered(Windows::Foundation::IInspectable const& sender, PointerRoutedEventArgs const&) {
    SetCursor(LoadCursorW(nullptr, IDC_SIZEWE));
    if (auto border = sender.try_as<Border>()) {
        if (auto inner = border.Child().try_as<Border>()) {
            inner.Background(Application::Current().Resources().Lookup(box_value(L"AccentFillColorDefaultBrush")).try_as<Brush>());
        }
    }
}

void MainWindow::OnResizeSplitterExited(Windows::Foundation::IInspectable const& sender, PointerRoutedEventArgs const&) {
    if (!draggingCenter_ && !draggingTree_ && !draggingCol_) {
        SetCursor(LoadCursorW(nullptr, IDC_ARROW));
    }
    if (auto border = sender.try_as<Border>()) {
        if (auto inner = border.Child().try_as<Border>()) {
            inner.Background(Application::Current().Resources().Lookup(box_value(L"DividerStrokeColorDefaultBrush")).try_as<Brush>());
        }
    }
}

void MainWindow::OnCenterSplitterPressed(Windows::Foundation::IInspectable const& sender, PointerRoutedEventArgs const& e) {
    auto border = sender.try_as<Border>();
    if (!border) return;
    draggingCenter_ = true;
    dragStartX_ = e.GetCurrentPoint(RootGrid()).Position().X;
    dragStartWidth_ = LeftPaneGrid().ActualWidth();
    border.CapturePointer(e.Pointer());
    SetCursor(LoadCursorW(nullptr, IDC_SIZEWE));
    e.Handled(true);
}

void MainWindow::OnCenterSplitterMoved(Windows::Foundation::IInspectable const&, PointerRoutedEventArgs const& e) {
    if (!draggingCenter_) return;
    SetCursor(LoadCursorW(nullptr, IDC_SIZEWE));
    const double totalW = SidesGrid().ActualWidth() - 6.0;
    if (totalW <= 400.0) return;
    const double curX = e.GetCurrentPoint(RootGrid()).Position().X;
    const double leftW = std::clamp(dragStartWidth_ + (curX - dragStartX_), 200.0, totalW - 200.0);
    workspace_.setSplitRatio(leftW / totalW);
    e.Handled(true);
}

void MainWindow::OnCenterSplitterReleased(Windows::Foundation::IInspectable const& sender, PointerRoutedEventArgs const& e) {
    if (!draggingCenter_) return;
    draggingCenter_ = false;
    if (auto border = sender.try_as<Border>()) border.ReleasePointerCapture(e.Pointer());
    SetCursor(LoadCursorW(nullptr, IDC_ARROW));
    saveWindowState();
    e.Handled(true);
}

void MainWindow::OnTreeSplitterPressed(Windows::Foundation::IInspectable const& sender, PointerRoutedEventArgs const& e) {
    auto border = sender.try_as<Border>();
    if (!border) return;
    draggingTree_ = true;
    draggingLeftTree_ = (border == LeftTreeSplitter());
    dragStartX_ = e.GetCurrentPoint(RootGrid()).Position().X;
    dragStartWidth_ = (draggingLeftTree_ ? LeftTreeCol() : RightTreeCol()).Width().Value;
    border.CapturePointer(e.Pointer());
    SetCursor(LoadCursorW(nullptr, IDC_SIZEWE));
    e.Handled(true);
}

void MainWindow::OnTreeSplitterMoved(Windows::Foundation::IInspectable const&, PointerRoutedEventArgs const& e) {
    if (!draggingTree_) return;
    SetCursor(LoadCursorW(nullptr, IDC_SIZEWE));
    const double curX = e.GetCurrentPoint(RootGrid()).Position().X;
    const double newWidth = std::clamp(dragStartWidth_ + (curX - dragStartX_), 100.0, 600.0);
    (draggingLeftTree_ ? LeftTreeCol() : RightTreeCol()).Width(GridLength{newWidth, GridUnitType::Pixel});
    e.Handled(true);
}

void MainWindow::OnTreeSplitterReleased(Windows::Foundation::IInspectable const& sender, PointerRoutedEventArgs const& e) {
    if (!draggingTree_) return;
    draggingTree_ = false;
    if (auto border = sender.try_as<Border>()) border.ReleasePointerCapture(e.Pointer());
    SetCursor(LoadCursorW(nullptr, IDC_ARROW));
    e.Handled(true);
}

void MainWindow::OnColSplitterPressed(Windows::Foundation::IInspectable const& sender, PointerRoutedEventArgs const& e) {
    auto border = sender.try_as<Border>();
    if (!border || !border.Tag()) return;
    draggingCol_ = true;
    dragColTag_ = unbox_value_or<hstring>(border.Tag(), L"").c_str();
    dragStartX_ = e.GetCurrentPoint(RootGrid()).Position().X;
    if (dragColTag_ == L"size") dragStartWidth_ = colSizeWidth_;
    else if (dragColTag_ == L"mod") dragStartWidth_ = colModWidth_;
    else if (dragColTag_ == L"kind") dragStartWidth_ = colKindWidth_;
    else if (dragColTag_ == L"attr") dragStartWidth_ = colAttrWidth_;
    else if (dragColTag_ == L"git") dragStartWidth_ = colGitWidth_;
    border.CapturePointer(e.Pointer());
    SetCursor(LoadCursorW(nullptr, IDC_SIZEWE));
    e.Handled(true);
}

void MainWindow::OnColSplitterMoved(Windows::Foundation::IInspectable const&, PointerRoutedEventArgs const& e) {
    if (!draggingCol_) return;
    SetCursor(LoadCursorW(nullptr, IDC_SIZEWE));
    const double curX = e.GetCurrentPoint(RootGrid()).Position().X;
    const double delta = dragStartX_ - curX;
    if (dragColTag_ == L"size") colSizeWidth_ = std::clamp(dragStartWidth_ + delta, 48.0, 320.0);
    else if (dragColTag_ == L"mod") colModWidth_ = std::clamp(dragStartWidth_ + delta, 70.0, 320.0);
    else if (dragColTag_ == L"kind") colKindWidth_ = std::clamp(dragStartWidth_ + delta, 50.0, 320.0);
    else if (dragColTag_ == L"attr") colAttrWidth_ = std::clamp(dragStartWidth_ + delta, 44.0, 160.0);
    else if (dragColTag_ == L"git") colGitWidth_ = std::clamp(dragStartWidth_ + delta, 48.0, 320.0);
    applyColumnWidths();
    e.Handled(true);
}

void MainWindow::OnColSplitterReleased(Windows::Foundation::IInspectable const& sender, PointerRoutedEventArgs const& e) {
    if (!draggingCol_) return;
    draggingCol_ = false;
    if (auto border = sender.try_as<Border>()) border.ReleasePointerCapture(e.Pointer());
    SetCursor(LoadCursorW(nullptr, IDC_ARROW));
    saveWindowState();
    e.Handled(true);
}

void MainWindow::OnHeaderContextRequested(UIElement const& sender, ContextRequestedEventArgs const& args) {
    MenuFlyout flyout;
    auto addToggle = [&](const wchar_t* label, bool& flag) {
        ToggleMenuFlyoutItem item;
        item.Text(label);
        item.IsChecked(flag);
        item.Click([this, &flag](auto&&, auto&&) {
            flag = !flag;
            applyColumnWidths();
        });
        flyout.Items().Append(item);
    };
    addToggle(L"Size", showSizeCol_);
    addToggle(L"Modified", showModCol_);
    addToggle(L"Kind", showKindCol_);
    addToggle(L"Attributes (RHSAC)", showAttrCol_);
    addToggle(L"Git", showGitCol_);
    flyout.Items().Append(MenuFlyoutSeparator{});
    flyout.Items().Append(makeFlyoutItem(L"Default Columns", L"", [this]() {
        showSizeCol_ = showModCol_ = showKindCol_ = showGitCol_ = true;
        showAttrCol_ = false;
        colSizeWidth_ = 82.0; colModWidth_ = 128.0; colKindWidth_ = 96.0; colAttrWidth_ = 64.0; colGitWidth_ = 84.0;
        applyColumnWidths();
    }));

    Windows::Foundation::Point pt{};
    if (args.TryGetPosition(sender, pt)) {
        FlyoutShowOptions opts; opts.Position(pt);
        flyout.ShowAt(sender, opts);
    } else if (auto fe = sender.try_as<FrameworkElement>()) {
        flyout.ShowAt(fe);
    }
    args.Handled(true);
}

// ---------------------------------------------------------------------------
// Context Menus (File List & Folder Tree)
// ---------------------------------------------------------------------------

void MainWindow::OnLeftListContextRequested(UIElement const& sender, ContextRequestedEventArgs const& args) { showListContextMenu(blitter::model::Side::Left, sender, args); }
void MainWindow::OnRightListContextRequested(UIElement const& sender, ContextRequestedEventArgs const& args) { showListContextMenu(blitter::model::Side::Right, sender, args); }
void MainWindow::OnLeftTreeContextRequested(UIElement const& sender, ContextRequestedEventArgs const& args) { showTreeContextMenu(blitter::model::Side::Left, sender, args); }
void MainWindow::OnRightTreeContextRequested(UIElement const& sender, ContextRequestedEventArgs const& args) { showTreeContextMenu(blitter::model::Side::Right, sender, args); }

void MainWindow::showListContextMenu(blitter::model::Side side, UIElement const& sender, ContextRequestedEventArgs const& args) {
    workspace_.activate(side);
    auto listView = (side == blitter::model::Side::Left) ? LeftListView() : RightListView();

    if (auto src = args.OriginalSource().try_as<DependencyObject>()) {
        if (auto clicked = findDataContextInAncestors<BlitterApp::FileEntryViewModel>(src)) {
            const std::wstring clickedName = clicked.Name().c_str();
            if (!workspace_.state(side).selection.contains(clickedName)) {
                updatingSelection_ = true;
                listView.SelectedItems().Clear();
                listView.SelectedItems().Append(clicked);
                updatingSelection_ = false;
                workspace_.setSelection(side, {clickedName});
            }
        }
    }

    const auto& st = workspace_.state(side);
    const bool hasSelection = !st.selection.empty();
    const bool singleSel = (st.selection.size() == 1);
    const auto gitTarget = activeGitTargetPath();
    const bool isGitTarget = blitter::git::GitRepository::findRepoRoot(gitTarget).has_value();

    MenuFlyout flyout;
    if (singleSel) {
        flyout.Items().Append(makeFlyoutItem(L"Open", L"\uE8E5", [this, side]() { openSelectedOnSide(side); }));
        const auto selName = *st.selection.begin();
        const auto selIt = st.visibleIndex.find(selName);
        if (selIt != st.visibleIndex.end() && selIt->second < st.visibleEntries.size() && !st.visibleEntries[selIt->second].isFolder()) {
            const auto full = blitter::core::Paths::join(st.entriesLocation, selName);
            flyout.Items().Append(makeFlyoutItem(L"Edit in Other Pane (F4)", L"\uE70F", [this, side, full]() {
                openFileInEditor(blitter::model::opposite(side), full);
            }));
            flyout.Items().Append(makeFlyoutItem(L"Edit in This Pane", L"\uE943", [this, side, full]() {
                openFileInEditor(side, full);
            }));
            flyout.Items().Append(makeFlyoutItem(L"Open With\u2026", L"\uE7AC", [full]() {
                const auto argsStr = L"shell32.dll,OpenAs_RunDLL \"" + full + L"\"";
                ShellExecuteW(nullptr, L"open", L"rundll32.exe", argsStr.c_str(), nullptr, SW_SHOWNORMAL);
            }));
        }
    }
    flyout.Items().Append(makeFlyoutItem(L"Reveal in Explorer", L"\uE838", [this]() { OnRevealInExplorerClick(nullptr, nullptr); }));
    flyout.Items().Append(MenuFlyoutSeparator{});

    if (hasSelection) {
        flyout.Items().Append(makeFlyoutItem(L"Copy to Other Side (F5)", L"\uE8C8", [this]() { OnCopyToOtherSideClick(nullptr, nullptr); }));
        flyout.Items().Append(makeFlyoutItem(L"Move to Other Side (F6)", L"\uE8DE", [this]() { OnMoveToOtherSideClick(nullptr, nullptr); }));
        if (singleSel) flyout.Items().Append(makeFlyoutItem(L"Rename (F2)", L"\uE70F", [this]() { OnRenameClick(nullptr, nullptr); }));
        flyout.Items().Append(makeFlyoutItem(L"Batch Rename\u2026 (Shift+F2)", L"\uE8AC", [this]() { OnBatchRenameClick(nullptr, nullptr); }));
        flyout.Items().Append(MenuFlyoutSeparator{});
        flyout.Items().Append(makeFlyoutItem(L"Copy Path", L"\uE71B", [this]() { OnCopyPathClick(nullptr, nullptr); }));
        flyout.Items().Append(makeFlyoutItem(L"Copy Name", L"\uE8C8", [this]() { OnCopyNameClick(nullptr, nullptr); }));
        flyout.Items().Append(makeFlyoutItem(L"Compare Files", L"\uE745", [this]() { OnCompareFilesClick(nullptr, nullptr); }));
        flyout.Items().Append(MenuFlyoutSeparator{});
        flyout.Items().Append(makeFlyoutItem(L"Move to Recycle Bin (Del)", L"\uE74D", [this]() { OnTrashClick(nullptr, nullptr); }));
        flyout.Items().Append(makeFlyoutItem(L"Delete Immediately\u2026 (Shift+Del)", L"\uE711", [this]() { OnDeleteImmediatelyClick(nullptr, nullptr); }));
    } else {
        flyout.Items().Append(makeFlyoutItem(L"New Folder\u2026", L"\uE8F4", [this]() { OnNewFolderClick(nullptr, nullptr); }));
        flyout.Items().Append(makeFlyoutItem(L"Copy Folder Path", L"\uE71B", [this]() { OnCopyPathClick(nullptr, nullptr); }));
        flyout.Items().Append(makeFlyoutItem(L"Compare Folders", L"\uE8A9", [this]() { OnCompareFoldersClick(nullptr, nullptr); }));
    }

    flyout.Items().Append(makeFlyoutItem(L"Calculate Folder Sizes", L"\uE9D9", [this]() { OnFolderSizesClick(nullptr, nullptr); }));
    flyout.Items().Append(MenuFlyoutSeparator{});

    if (isGitTarget) {
        flyout.Items().Append(makeFlyoutItem(L"Git Log\u2026", L"\uE823", [this, gitTarget]() { openGitLogForPath(gitTarget); }));
        flyout.Items().Append(makeFlyoutItem(L"Git Commit\u2026", L"\uE73E", [this, gitTarget]() { openGitCommitForPath(gitTarget); }));
        flyout.Items().Append(makeFlyoutItem(L"Git Sync\u2026", L"\uE895", [this, gitTarget]() { openGitSyncForPath(gitTarget); }));
        flyout.Items().Append(makeFlyoutItem(L"Git Clean\u2026", L"\uEA99", [this, gitTarget]() { openGitCleanForPath(gitTarget); }));
    } else {
        flyout.Items().Append(makeFlyoutItem(L"Git Clone\u2026", L"\uE896", [this, folder = st.entriesLocation]() { openGitCloneInPath(folder); }));
    }

    flyout.Items().Append(MenuFlyoutSeparator{});
    flyout.Items().Append(makeFlyoutItem(L"Open in Windows Terminal", L"\uE756", [gitTarget]() {
        const auto a = L"-d \"" + gitTarget + L"\"";
        ShellExecuteW(nullptr, L"open", L"wt.exe", a.c_str(), gitTarget.c_str(), SW_SHOWNORMAL);
    }));
    flyout.Items().Append(makeFlyoutItem(L"Open in VS Code", L"\uE943", [this]() { OnOpenCodeClick(nullptr, nullptr); }));

    for (const auto& tool : workspace_.settings().tools) {
        if (tool.on == L"selection" && !hasSelection) continue;
        if (tool.on == L"files" && !hasSelection) continue;
        flyout.Items().Append(makeFlyoutItem(tool.title.c_str(), L"\uE756", [this, tool]() { runExternalTool(tool); }));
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

void MainWindow::showTreeContextMenu(blitter::model::Side side, UIElement const& sender, ContextRequestedEventArgs const& args) {
    workspace_.activate(side);
    std::wstring folderPath = workspace_.state(side).entriesLocation;
    if (auto src = args.OriginalSource().try_as<DependencyObject>()) {
        if (auto vm = findDataContextInAncestors<BlitterApp::FolderNodeViewModel>(src)) folderPath = vm.FullPath().c_str();
    }
    if (folderPath.empty()) return;

    const bool isRoot = blitter::core::Paths::isRoot(folderPath);
    const std::wstring folderName = blitter::core::Paths::fileName(folderPath);
    const std::wstring parentFolder = blitter::core::Paths::parent(folderPath);
    const std::wstring otherSideFolder = workspace_.state(blitter::model::opposite(side)).entriesLocation;
    const bool isGitRepo = blitter::git::GitRepository::findRepoRoot(folderPath).has_value();

    MenuFlyout flyout;
    flyout.Items().Append(makeFlyoutItem(L"Open in Left Side", L"\uE8B7", [this, folderPath]() {
        const auto dest = workspace_.navigate(blitter::model::Side::Left, folderPath);
        loadSideAsync(blitter::model::Side::Left, dest);
    }));
    flyout.Items().Append(makeFlyoutItem(L"Open in Right Side", L"\uE8B7", [this, folderPath]() {
        const auto dest = workspace_.navigate(blitter::model::Side::Right, folderPath);
        loadSideAsync(blitter::model::Side::Right, dest);
    }));
    flyout.Items().Append(makeFlyoutItem(L"Reveal in Explorer", L"\uE838", [folderPath]() {
        const auto a = L"/select,\"" + folderPath + L"\"";
        ShellExecuteW(nullptr, L"open", L"explorer.exe", a.c_str(), nullptr, SW_SHOWNORMAL);
    }));
    if (folderPath.size() >= 2 && folderPath[1] == L':') {
        const std::wstring root = folderPath.substr(0, 2) + L"\\";
        const UINT dtype = GetDriveTypeW(root.c_str());
        if (dtype == DRIVE_REMOVABLE || dtype == DRIVE_CDROM) {
            flyout.Items().Append(makeFlyoutItem(L"Eject Volume", L"\uF847", [this, root]() {
                std::wstring err;
                if (blitter::core::ejectVolume(root, err)) {
                    populateTreeRoots(LeftTreeView());
                    populateTreeRoots(RightTreeView());
                    showInfoDialog(L"Eject Volume", L"Safely ejected " + root);
                } else {
                    showInfoDialog(L"Eject Volume Failed", err);
                }
            }));
        }
    }
    flyout.Items().Append(MenuFlyoutSeparator{});

    flyout.Items().Append(makeFlyoutItem(L"New Folder\u2026", L"\uE8F4", [this, folderPath]() {
        TextBox nameBox; nameBox.Text(L"New Folder"); nameBox.SelectAll();
        ContentDialog dlg;
        dlg.XamlRoot(RootGrid().XamlRoot());
        dlg.Title(box_value(hstring(L"New Folder in " + folderPath)));
        dlg.Content(nameBox);
        dlg.PrimaryButtonText(L"Create");
        dlg.CloseButtonText(L"Cancel");
        dlg.DefaultButton(ContentDialogButton::Primary);
        auto weakSelf = get_weak();
        dlg.ShowAsync().Completed([weakSelf, folderPath, nameBox](auto const& op, auto const&) {
            if (op.GetResults() != ContentDialogResult::Primary) return;
            if (auto strong = weakSelf.get()) {
                const auto res = blitter::core::FileOperations::createFolder(folderPath, nameBox.Text().c_str());
                if (res.ok()) {
                    strong->undoJournal_.record({blitter::model::UndoKind::NewFolder, L"New Folder", res.affectedPairs});
                    strong->populateTreeRoots(strong->LeftTreeView());
                    strong->populateTreeRoots(strong->RightTreeView());
                    strong->reloadBothSides();
                } else if (!res.errors.empty()) {
                    strong->showInfoDialog(L"New Folder Failed", res.errors.front().message);
                }
            }
        });
    }));

    if (!isRoot) {
        flyout.Items().Append(makeFlyoutItem(L"Copy to Other Side", L"\uE8C8", [this, folderPath, otherSideFolder]() {
            enqueueTransfer({folderPath}, otherSideFolder, true);
        }));
        flyout.Items().Append(makeFlyoutItem(L"Move to Other Side", L"\uE8DE", [this, folderPath, otherSideFolder]() {
            enqueueTransfer({folderPath}, otherSideFolder, false);
        }));
        flyout.Items().Append(makeFlyoutItem(L"Rename\u2026", L"\uE70F", [this, folderPath, folderName]() {
            TextBox nameBox; nameBox.Text(hstring(folderName)); nameBox.SelectAll();
            ContentDialog dlg;
            dlg.XamlRoot(RootGrid().XamlRoot());
            dlg.Title(box_value(L"Rename Folder"));
            dlg.Content(nameBox);
            dlg.PrimaryButtonText(L"Rename");
            dlg.CloseButtonText(L"Cancel");
            dlg.DefaultButton(ContentDialogButton::Primary);
            auto weakSelf = get_weak();
            dlg.ShowAsync().Completed([weakSelf, folderPath, folderName, nameBox](auto const& op, auto const&) {
                if (op.GetResults() != ContentDialogResult::Primary) return;
                const std::wstring newName = nameBox.Text().c_str();
                if (newName.empty() || newName == folderName) return;
                if (auto strong = weakSelf.get()) {
                    const auto res = blitter::core::FileOperations::renameItem(folderPath, newName);
                    if (res.ok()) {
                        strong->undoJournal_.record({blitter::model::UndoKind::Rename, L"Rename", res.affectedPairs});
                        strong->populateTreeRoots(strong->LeftTreeView());
                        strong->populateTreeRoots(strong->RightTreeView());
                        strong->reloadBothSides();
                    } else if (!res.errors.empty()) {
                        strong->showInfoDialog(L"Rename Failed", res.errors.front().message);
                    }
                }
            });
        }));
        flyout.Items().Append(makeFlyoutItem(L"Batch Rename\u2026", L"\uE8AC", [this, side, parentFolder, folderName]() {
            const auto dest = workspace_.navigate(side, parentFolder);
            workspace_.setSelection(side, {folderName});
            loadSideAsync(side, dest);
            OnBatchRenameClick(nullptr, nullptr);
        }));
    }

    flyout.Items().Append(MenuFlyoutSeparator{});
    flyout.Items().Append(makeFlyoutItem(L"Copy Path", L"\uE71B", [folderPath]() { copyTextToClipboard(folderPath); }));
    flyout.Items().Append(makeFlyoutItem(L"Copy Name", L"\uE8C8", [folderPath, folderName]() {
        copyTextToClipboard(folderName.empty() ? folderPath : folderName);
    }));
    flyout.Items().Append(makeFlyoutItem(L"Compare Folders", L"\uE8A9", [this, folderPath, otherSideFolder]() {
        if (!blitter::core::DiffTools::launchCompare(folderPath, otherSideFolder)) {
            showInfoDialog(L"Compare Folders", L"No diff tool found (install Beyond Compare, WinMerge, or Visual Studio Code).");
        }
    }));
    flyout.Items().Append(makeFlyoutItem(L"Calculate Folder Size", L"\uE9D9", [this, side, folderPath]() {
        auto dispatcher = DispatcherQueue();
        auto weakSelf = get_weak();
        jobQueue_.enqueue(
            L"Calculate Folder Size: " + blitter::core::Paths::fileName(folderPath),
            [folderPath, side, weakSelf, dispatcher](const blitter::core::ProgressCallback& prog, const blitter::core::CancellationFlag& cancel) {
                blitter::core::FileOpResult res;
                blitter::core::FileOpProgress p{0, 1, blitter::core::Paths::fileName(folderPath)};
                prog(p);
                const auto bytes = blitter::core::FileOperations::calculateFolderSize(folderPath, &cancel);
                if (!cancel.isCancelled()) {
                    dispatcher.TryEnqueue([weakSelf, side, folderPath, bytes]() {
                        if (auto strong = weakSelf.get()) {
                            strong->leftFolderSizes_[folderPath] = bytes;
                            strong->rightFolderSizes_[folderPath] = bytes;
                            strong->leftForceRefresh_ = true;
                            strong->rightForceRefresh_ = true;
                            strong->render();
                            strong->showInfoDialog(L"Folder Size", folderPath + L"\n\nTotal size: " + formatBytes(bytes));
                        }
                    });
                }
                p.completedItems = 1;
                prog(p);
                return res;
            });
    }));

    if (!isRoot) {
        flyout.Items().Append(MenuFlyoutSeparator{});
        flyout.Items().Append(makeFlyoutItem(L"Move to Recycle Bin", L"\uE74D", [this, folderPath, parentFolder]() {
            auto dispatcher = DispatcherQueue();
            auto weakSelf = get_weak();
            jobQueue_.enqueue(
                L"Move folder to Recycle Bin",
                [folderPath](const blitter::core::ProgressCallback&, const blitter::core::CancellationFlag&) {
                    return blitter::core::FileOperations::moveToRecycleBin({folderPath});
                },
                [weakSelf, dispatcher, folderPath, parentFolder](const blitter::core::JobSnapshot&) {
                    dispatcher.TryEnqueue([weakSelf, folderPath, parentFolder]() {
                        if (auto strong = weakSelf.get()) {
                            if (strong->workspace_.state(blitter::model::Side::Left).location == folderPath) {
                                strong->workspace_.navigate(blitter::model::Side::Left, parentFolder, false);
                            }
                            if (strong->workspace_.state(blitter::model::Side::Right).location == folderPath) {
                                strong->workspace_.navigate(blitter::model::Side::Right, parentFolder, false);
                            }
                            strong->populateTreeRoots(strong->LeftTreeView());
                            strong->populateTreeRoots(strong->RightTreeView());
                            strong->reloadBothSides();
                        }
                    });
                });
        }));
        flyout.Items().Append(makeFlyoutItem(L"Delete Immediately\u2026", L"\uE711", [this, folderPath, parentFolder]() {
            auto runDelete = [this, folderPath, parentFolder]() {
                auto dispatcher = DispatcherQueue();
                auto weakSelf = get_weak();
                jobQueue_.enqueue(
                    L"Delete folder",
                    [folderPath](const blitter::core::ProgressCallback& prog, const blitter::core::CancellationFlag& cancel) {
                        return blitter::core::FileOperations::deleteImmediately({folderPath}, prog, &cancel);
                    },
                    [weakSelf, dispatcher, folderPath, parentFolder](const blitter::core::JobSnapshot&) {
                        dispatcher.TryEnqueue([weakSelf, folderPath, parentFolder]() {
                            if (auto strong = weakSelf.get()) {
                                if (strong->workspace_.state(blitter::model::Side::Left).location == folderPath) {
                                    strong->workspace_.navigate(blitter::model::Side::Left, parentFolder, false);
                                }
                                if (strong->workspace_.state(blitter::model::Side::Right).location == folderPath) {
                                    strong->workspace_.navigate(blitter::model::Side::Right, parentFolder, false);
                                }
                                strong->populateTreeRoots(strong->LeftTreeView());
                                strong->populateTreeRoots(strong->RightTreeView());
                                strong->reloadBothSides();
                            }
                        });
                    });
            };
            if (!workspace_.settings().files.confirmDelete) { runDelete(); return; }
            ContentDialog dlg;
            dlg.XamlRoot(RootGrid().XamlRoot());
            dlg.Title(box_value(L"Delete Immediately"));
            dlg.Content(box_value(hstring(L"Permanently delete folder:\n" + folderPath + L"\n\nThis cannot be undone.")));
            dlg.PrimaryButtonText(L"Delete");
            dlg.CloseButtonText(L"Cancel");
            dlg.ShowAsync().Completed([runDelete](auto const& op, auto const&) {
                if (op.GetResults() == ContentDialogResult::Primary) runDelete();
            });
        }));
    }

    flyout.Items().Append(MenuFlyoutSeparator{});

    if (isGitRepo) {
        flyout.Items().Append(makeFlyoutItem(L"Git Log\u2026", L"\uE823", [this, folderPath]() { openGitLogForPath(folderPath); }));
        flyout.Items().Append(makeFlyoutItem(L"Git Commit\u2026", L"\uE73E", [this, folderPath]() { openGitCommitForPath(folderPath); }));
        flyout.Items().Append(makeFlyoutItem(L"Git Sync\u2026", L"\uE895", [this, folderPath]() { openGitSyncForPath(folderPath); }));
        flyout.Items().Append(makeFlyoutItem(L"Git Clean\u2026", L"\uEA99", [this, folderPath]() { openGitCleanForPath(folderPath); }));
    }
    flyout.Items().Append(makeFlyoutItem(L"Git Clone\u2026", L"\uE896", [this, folderPath]() { openGitCloneInPath(folderPath); }));

    flyout.Items().Append(MenuFlyoutSeparator{});
    flyout.Items().Append(makeFlyoutItem(L"Open in Windows Terminal", L"\uE756", [folderPath]() {
        const auto a = L"-d \"" + folderPath + L"\"";
        ShellExecuteW(nullptr, L"open", L"wt.exe", a.c_str(), folderPath.c_str(), SW_SHOWNORMAL);
    }));
    flyout.Items().Append(makeFlyoutItem(L"Open in VS Code", L"\uE943", [folderPath]() {
        const auto a = L"\"" + folderPath + L"\"";
        ShellExecuteW(nullptr, L"open", L"code.cmd", a.c_str(), folderPath.c_str(), SW_HIDE);
    }));

    for (const auto& tool : workspace_.settings().tools) {
        if (tool.on == L"files") continue;
        flyout.Items().Append(makeFlyoutItem(tool.title.c_str(), L"\uE756", [this, tool, side, folderPath]() {
            const auto dest = workspace_.navigate(side, folderPath);
            loadSideAsync(side, dest);
            runExternalTool(tool);
        }));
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
    dlg.ShowAsync().Completed([weakSelf, confirmDelCheck](auto const& op, auto const&) {
        if (op.GetResults() != ContentDialogResult::Primary) return;
        if (auto strong = weakSelf.get()) {
            auto s = strong->workspace_.settings();
            s.files.confirmDelete = confirmDelCheck.IsChecked().Value();
            strong->workspace_.setSettings(std::move(s));
            strong->saveWindowState();
            strong->reloadBothSides();
        }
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
// File Operations, Jobs, Undo, Find, Compare
// ---------------------------------------------------------------------------

void MainWindow::OnNewFolderClick(Windows::Foundation::IInspectable const&, RoutedEventArgs const&) {
    const auto side = workspace_.activeSide();
    const auto folder = workspace_.state(side).entriesLocation;
    TextBox nameBox; nameBox.Text(L"New Folder"); nameBox.SelectAll();

    ContentDialog dlg;
    dlg.XamlRoot(RootGrid().XamlRoot());
    dlg.Title(box_value(L"New Folder"));
    dlg.Content(nameBox);
    dlg.PrimaryButtonText(L"Create");
    dlg.CloseButtonText(L"Cancel");
    dlg.DefaultButton(ContentDialogButton::Primary);

    auto weakSelf = get_weak();
    dlg.ShowAsync().Completed([weakSelf, folder, nameBox](auto const& op, auto const&) {
        if (op.GetResults() != ContentDialogResult::Primary) return;
        if (auto strong = weakSelf.get()) {
            const auto res = blitter::core::FileOperations::createFolder(folder, nameBox.Text().c_str());
            if (res.ok()) {
                strong->undoJournal_.record({blitter::model::UndoKind::NewFolder, L"New Folder", res.affectedPairs});
                strong->reloadBothSides();
            }
        }
    });
}

void MainWindow::OnBatchRenameClick(Windows::Foundation::IInspectable const&, RoutedEventArgs const&) {
    const auto side = workspace_.activeSide();
    const auto& st = workspace_.state(side);
    if (st.selection.empty()) { showInfoDialog(L"Batch Rename", L"Select one or more items first."); return; }

    std::vector<std::wstring> names(st.selection.begin(), st.selection.end());
    const auto folder = st.entriesLocation;

    StackPanel panel; panel.Spacing(8);
    TextBox findBox; findBox.Header(box_value(L"Find"));
    TextBox replBox; replBox.Header(box_value(L"Replace with"));
    TextBox prefixBox; prefixBox.Header(box_value(L"Prefix"));
    TextBox suffixBox; suffixBox.Header(box_value(L"Suffix"));
    CheckBox regexCheck; regexCheck.Content(box_value(L"Use regular expression"));
    TextBlock previewText; previewText.FontFamily(FontFamily(L"Consolas")); previewText.TextWrapping(TextWrapping::Wrap);

    auto updatePreview = [names, findBox, replBox, prefixBox, suffixBox, regexCheck, previewText]() {
        blitter::model::BatchRenameRule rule;
        rule.findText = findBox.Text().c_str();
        rule.replaceText = replBox.Text().c_str();
        rule.prefix = prefixBox.Text().c_str();
        rule.suffix = suffixBox.Text().c_str();
        rule.useRegex = regexCheck.IsChecked().Value();
        const auto rows = blitter::model::BatchRename::preview(names, rule);
        std::wostringstream ss;
        for (std::size_t i = 0; i < std::min<std::size_t>(rows.size(), 8); ++i) {
            ss << rows[i].originalName << L" \u2192 " << rows[i].proposedName;
            if (rows[i].hasConflict) ss << L"  [CONFLICT]";
            ss << L"\n";
        }
        previewText.Text(hstring(ss.str()));
    };

    findBox.TextChanged([updatePreview](auto&&, auto&&) { updatePreview(); });
    replBox.TextChanged([updatePreview](auto&&, auto&&) { updatePreview(); });
    prefixBox.TextChanged([updatePreview](auto&&, auto&&) { updatePreview(); });
    suffixBox.TextChanged([updatePreview](auto&&, auto&&) { updatePreview(); });
    regexCheck.Click([updatePreview](auto&&, auto&&) { updatePreview(); });
    updatePreview();

    panel.Children().Append(findBox); panel.Children().Append(replBox); panel.Children().Append(prefixBox);
    panel.Children().Append(suffixBox); panel.Children().Append(regexCheck); panel.Children().Append(previewText);

    ContentDialog dlg;
    dlg.XamlRoot(RootGrid().XamlRoot());
    dlg.Title(box_value(L"Batch Rename"));
    dlg.Content(panel);
    dlg.PrimaryButtonText(L"Rename All");
    dlg.CloseButtonText(L"Cancel");

    auto weakSelf = get_weak();
    dlg.ShowAsync().Completed([weakSelf, folder, names, findBox, replBox, prefixBox, suffixBox, regexCheck](auto const& op, auto const&) {
        if (op.GetResults() != ContentDialogResult::Primary) return;
        if (auto strong = weakSelf.get()) {
            blitter::model::BatchRenameRule rule;
            rule.findText = findBox.Text().c_str(); rule.replaceText = replBox.Text().c_str();
            rule.prefix = prefixBox.Text().c_str(); rule.suffix = suffixBox.Text().c_str();
            rule.useRegex = regexCheck.IsChecked().Value();
            const auto rows = blitter::model::BatchRename::preview(names, rule);
            std::vector<std::pair<std::wstring, std::wstring>> done;
            for (const auto& r : rows) {
                if (r.changed && !r.hasConflict) {
                    const auto res = blitter::core::FileOperations::renameItem(blitter::core::Paths::join(folder, r.originalName), r.proposedName);
                    if (res.ok() && !res.affectedPairs.empty()) done.push_back(res.affectedPairs.front());
                }
            }
            if (!done.empty()) {
                strong->undoJournal_.record({blitter::model::UndoKind::BatchRename, L"Batch Rename", std::move(done)});
                strong->reloadBothSides();
            }
        }
    });
}

void MainWindow::enqueueTransfer(const std::vector<std::wstring>& sources, const std::wstring& dest, bool copyMode) {
    if (sources.empty() || dest.empty()) return;
    auto dispatcher = DispatcherQueue();
    auto weakSelf = get_weak();
    const std::wstring title = (copyMode ? L"Copy " : L"Move ") + std::to_wstring(sources.size()) + L" item(s)";
    jobQueue_.enqueue(
        title,
        [sources, dest, copyMode, weakSelf, dispatcher](const blitter::core::ProgressCallback& prog, const blitter::core::CancellationFlag& cancel) {
            auto res = copyMode
                ? blitter::core::FileOperations::copyItems(sources, dest, prog, &cancel)
                : blitter::core::FileOperations::moveItems(sources, dest, prog, &cancel);
            if (!res.affectedPairs.empty()) {
                auto pairs = res.affectedPairs;
                dispatcher.TryEnqueue([weakSelf, copyMode, pairs = std::move(pairs)]() mutable {
                    if (auto strong = weakSelf.get()) {
                        strong->undoJournal_.record({
                            copyMode ? blitter::model::UndoKind::Copy : blitter::model::UndoKind::Move,
                            copyMode ? L"Copy" : L"Move",
                            std::move(pairs)
                        });
                    }
                });
            }
            return res;
        },
        [weakSelf, dispatcher](const blitter::core::JobSnapshot&) {
            dispatcher.TryEnqueue([weakSelf]() { if (auto strong = weakSelf.get()) strong->reloadBothSides(); });
        });
}

void MainWindow::OnCopyToOtherSideClick(Windows::Foundation::IInspectable const&, RoutedEventArgs const&) {
    const auto side = workspace_.activeSide();
    enqueueTransfer(selectedFullPaths(side), workspace_.state(blitter::model::opposite(side)).entriesLocation, true);
}

void MainWindow::OnMoveToOtherSideClick(Windows::Foundation::IInspectable const&, RoutedEventArgs const&) {
    const auto side = workspace_.activeSide();
    enqueueTransfer(selectedFullPaths(side), workspace_.state(blitter::model::opposite(side)).entriesLocation, false);
}

void MainWindow::OnLeftDragItemsStarting(Windows::Foundation::IInspectable const&, DragItemsStartingEventArgs const& args) {
    handleDragStart(blitter::model::Side::Left, args);
}

void MainWindow::OnRightDragItemsStarting(Windows::Foundation::IInspectable const&, DragItemsStartingEventArgs const& args) {
    handleDragStart(blitter::model::Side::Right, args);
}

void MainWindow::handleDragStart(blitter::model::Side side, DragItemsStartingEventArgs const& args) {
    dragSourceSide_ = side;
    draggedPaths_.clear();
    const auto folder = workspace_.state(side).entriesLocation;
    std::wstring joined;
    for (auto const& item : args.Items()) {
        if (auto vm = item.try_as<BlitterApp::FileEntryViewModel>()) {
            const auto full = blitter::core::Paths::join(folder, vm.Name().c_str());
            draggedPaths_.push_back(full);
            if (!joined.empty()) joined += L"\r\n";
            joined += full;
        }
    }
    if (draggedPaths_.empty()) {
        args.Cancel(true);
        return;
    }
    args.Data().RequestedOperation(
        Windows::ApplicationModel::DataTransfer::DataPackageOperation::Copy |
        Windows::ApplicationModel::DataTransfer::DataPackageOperation::Move);
    args.Data().SetText(hstring(joined));
}

void MainWindow::OnListDragOver(Windows::Foundation::IInspectable const&, DragEventArgs const& args) {
    const bool hasInternal = !draggedPaths_.empty();
    const bool hasExternal = args.DataView().Contains(Windows::ApplicationModel::DataTransfer::StandardDataFormats::StorageItems());
    if (!hasInternal && !hasExternal) {
        args.AcceptedOperation(Windows::ApplicationModel::DataTransfer::DataPackageOperation::None);
        return;
    }
    bool wantCopy = dragCopies_;
    if (isKeyDown(Windows::System::VirtualKey::Control)) wantCopy = true;
    else if (isKeyDown(Windows::System::VirtualKey::Shift)) wantCopy = false;

    args.AcceptedOperation(wantCopy
        ? Windows::ApplicationModel::DataTransfer::DataPackageOperation::Copy
        : Windows::ApplicationModel::DataTransfer::DataPackageOperation::Move);
    args.DragUIOverride().Caption(wantCopy ? L"Copy here" : L"Move here");
    args.DragUIOverride().IsCaptionVisible(true);
    args.Handled(true);
}

void MainWindow::OnLeftListDrop(Windows::Foundation::IInspectable const&, DragEventArgs const& args) {
    handleDropOnSide(blitter::model::Side::Left, args);
}

void MainWindow::OnRightListDrop(Windows::Foundation::IInspectable const&, DragEventArgs const& args) {
    handleDropOnSide(blitter::model::Side::Right, args);
}

void MainWindow::handleDropOnSide(blitter::model::Side destSide, DragEventArgs const& args) {
    const auto destFolder = workspace_.state(destSide).entriesLocation;
    if (destFolder.empty()) return;

    bool wantCopy = dragCopies_;
    if (isKeyDown(Windows::System::VirtualKey::Control)) wantCopy = true;
    else if (isKeyDown(Windows::System::VirtualKey::Shift)) wantCopy = false;

    if (!draggedPaths_.empty()) {
        auto sources = std::move(draggedPaths_);
        draggedPaths_.clear();
        if (destSide == dragSourceSide_) return;
        enqueueTransfer(sources, destFolder, wantCopy);
        args.Handled(true);
        return;
    }

    if (args.DataView().Contains(Windows::ApplicationModel::DataTransfer::StandardDataFormats::StorageItems())) {
        auto deferral = args.GetDeferral();
        auto weakSelf = get_weak();
        auto dispatcher = DispatcherQueue();
        args.DataView().GetStorageItemsAsync().Completed([weakSelf, dispatcher, destFolder, wantCopy, deferral](auto const& op, auto const& status) {
            if (status == Windows::Foundation::AsyncStatus::Completed) {
                std::vector<std::wstring> paths;
                for (auto const& si : op.GetResults()) {
                    const std::wstring p = si.Path().c_str();
                    if (!p.empty()) paths.push_back(p);
                }
                if (!paths.empty()) {
                    dispatcher.TryEnqueue([weakSelf, paths = std::move(paths), destFolder, wantCopy]() {
                        if (auto strong = weakSelf.get()) strong->enqueueTransfer(paths, destFolder, wantCopy);
                    });
                }
            }
            deferral.Complete();
        });
        args.Handled(true);
    }
}

void MainWindow::OnFolderSizesClick(Windows::Foundation::IInspectable const&, RoutedEventArgs const&) {
    const auto side = workspace_.activeSide();
    const auto& st = workspace_.state(side);
    std::vector<std::wstring> folders;
    for (const auto& item : st.visibleEntries) {
        if (item.isFolder() && (st.selection.empty() || st.selection.contains(item.entry.name))) {
            folders.push_back(blitter::core::Paths::join(st.entriesLocation, item.entry.name));
        }
    }
    if (folders.empty()) return;

    auto dispatcher = DispatcherQueue();
    auto weakSelf = get_weak();
    jobQueue_.enqueue(
        L"Calculate Folder Sizes",
        [folders, side, weakSelf, dispatcher](const blitter::core::ProgressCallback& prog, const blitter::core::CancellationFlag& cancel) {
            blitter::core::FileOpResult res;
            blitter::core::FileOpProgress p{0, folders.size(), {}};
            for (const auto& f : folders) {
                if (cancel.isCancelled()) { res.cancelled = true; break; }
                p.currentItem = blitter::core::Paths::fileName(f);
                prog(p);
                const auto bytes = blitter::core::FileOperations::calculateFolderSize(f, &cancel);
                dispatcher.TryEnqueue([weakSelf, side, f, bytes]() {
                    if (auto strong = weakSelf.get()) {
                        auto& map = (side == blitter::model::Side::Left) ? strong->leftFolderSizes_ : strong->rightFolderSizes_;
                        map[f] = bytes;
                        if (side == blitter::model::Side::Left) strong->leftForceRefresh_ = true;
                        else strong->rightForceRefresh_ = true;
                        strong->render();
                    }
                });
                ++p.completedItems;
                prog(p);
            }
            return res;
        });
}

void MainWindow::OnCompareFilesClick(Windows::Foundation::IInspectable const&, RoutedEventArgs const&) {
    const auto side = workspace_.activeSide();
    const auto leftSel = selectedFullPaths(side);
    const auto rightSel = selectedFullPaths(blitter::model::opposite(side));
    bool launched = false;
    if (leftSel.size() == 2) launched = blitter::core::DiffTools::launchCompare(leftSel[0], leftSel[1]);
    else if (leftSel.size() == 1 && rightSel.size() == 1) launched = blitter::core::DiffTools::launchCompare(leftSel[0], rightSel[0]);
    else { showInfoDialog(L"Compare Files", L"Select two files on one side, or one file on each side."); return; }
    if (!launched) showInfoDialog(L"Compare Files", L"No diff tool found (install Beyond Compare, WinMerge, or Visual Studio Code).");
}

void MainWindow::OnCompareFoldersClick(Windows::Foundation::IInspectable const&, RoutedEventArgs const&) {
    if (!blitter::core::DiffTools::launchCompare(
            workspace_.state(blitter::model::Side::Left).entriesLocation,
            workspace_.state(blitter::model::Side::Right).entriesLocation)) {
        showInfoDialog(L"Compare Folders", L"No diff tool found (install Beyond Compare, WinMerge, or Visual Studio Code).");
    }
}

void MainWindow::OnTrashClick(Windows::Foundation::IInspectable const&, RoutedEventArgs const&) {
    const auto side = workspace_.activeSide();
    const auto targets = selectedFullPaths(side);
    if (targets.empty()) return;

    auto dispatcher = DispatcherQueue();
    auto weakSelf = get_weak();
    jobQueue_.enqueue(
        L"Move " + std::to_wstring(targets.size()) + L" item(s) to Recycle Bin",
        [targets](const blitter::core::ProgressCallback&, const blitter::core::CancellationFlag&) {
            return blitter::core::FileOperations::moveToRecycleBin(targets);
        },
        [weakSelf, dispatcher](const blitter::core::JobSnapshot&) {
            dispatcher.TryEnqueue([weakSelf]() { if (auto strong = weakSelf.get()) strong->reloadBothSides(); });
        });
}

void MainWindow::OnDeleteImmediatelyClick(Windows::Foundation::IInspectable const&, RoutedEventArgs const&) {
    const auto side = workspace_.activeSide();
    const auto targets = selectedFullPaths(side);
    if (targets.empty()) return;

    auto runDelete = [this, targets]() {
        auto dispatcher = DispatcherQueue();
        auto weakSelf = get_weak();
        jobQueue_.enqueue(
            L"Delete " + std::to_wstring(targets.size()) + L" item(s)",
            [targets](const blitter::core::ProgressCallback& prog, const blitter::core::CancellationFlag& cancel) {
                return blitter::core::FileOperations::deleteImmediately(targets, prog, &cancel);
            },
            [weakSelf, dispatcher](const blitter::core::JobSnapshot&) {
                dispatcher.TryEnqueue([weakSelf]() { if (auto strong = weakSelf.get()) strong->reloadBothSides(); });
            });
    };

    if (!workspace_.settings().files.confirmDelete) { runDelete(); return; }

    ContentDialog dlg;
    dlg.XamlRoot(RootGrid().XamlRoot());
    dlg.Title(box_value(L"Delete Immediately"));
    dlg.Content(box_value(hstring(L"Permanently delete " + std::to_wstring(targets.size()) + L" item(s)? This cannot be undone.")));
    dlg.PrimaryButtonText(L"Delete");
    dlg.CloseButtonText(L"Cancel");
    dlg.ShowAsync().Completed([runDelete](auto const& op, auto const&) {
        if (op.GetResults() == ContentDialogResult::Primary) runDelete();
    });
}

void MainWindow::OnUndoClick(Windows::Foundation::IInspectable const&, RoutedEventArgs const&) {
    if (!undoJournal_.canUndo()) return;
    undoJournal_.undoLast();
    reloadBothSides();
}

void MainWindow::OnSelectAllClick(Windows::Foundation::IInspectable const&, RoutedEventArgs const&) {
    const auto side = workspace_.activeSide();
    auto listView = (side == blitter::model::Side::Left) ? LeftListView() : RightListView();
    listView.SelectAll();
}

void MainWindow::OnCopyPathClick(Windows::Foundation::IInspectable const&, RoutedEventArgs const&) {
    const auto side = workspace_.activeSide();
    const auto paths = selectedFullPaths(side);
    if (paths.empty()) { copyTextToClipboard(workspace_.state(side).entriesLocation); return; }
    std::wstring joined;
    for (std::size_t i = 0; i < paths.size(); ++i) { if (i > 0) joined += L"\r\n"; joined += paths[i]; }
    copyTextToClipboard(joined);
}

void MainWindow::OnCopyNameClick(Windows::Foundation::IInspectable const&, RoutedEventArgs const&) {
    const auto& sel = workspace_.state(workspace_.activeSide()).selection;
    if (sel.empty()) return;
    std::wstring joined; bool first = true;
    for (const auto& name : sel) { if (!first) joined += L"\r\n"; first = false; joined += name; }
    copyTextToClipboard(joined);
}

void MainWindow::OnSelectPatternClick(Windows::Foundation::IInspectable const&, RoutedEventArgs const&) {
    TextBox patBox; patBox.PlaceholderText(L"e.g. *.cpp or IMG_*");
    ContentDialog dlg;
    dlg.XamlRoot(RootGrid().XamlRoot());
    dlg.Title(box_value(L"Select by Pattern"));
    dlg.Content(patBox);
    dlg.PrimaryButtonText(L"Select");
    dlg.CloseButtonText(L"Cancel");
    dlg.DefaultButton(ContentDialogButton::Primary);

    auto weakSelf = get_weak();
    dlg.ShowAsync().Completed([weakSelf, patBox](auto const& op, auto const&) {
        if (op.GetResults() != ContentDialogResult::Primary) return;
        if (auto strong = weakSelf.get()) {
            const auto side = strong->workspace_.activeSide();
            auto matched = blitter::model::CompareAndSelect::matchByPattern(strong->workspace_.state(side).visibleEntries, patBox.Text().c_str());
            strong->workspace_.setSelection(side, std::move(matched));
        }
    });
}

void MainWindow::OnSelectDifferencesClick(Windows::Foundation::IInspectable const&, RoutedEventArgs const&) {
    auto [leftDiff, rightDiff] = blitter::model::CompareAndSelect::selectDifferences(
        workspace_.state(blitter::model::Side::Left), workspace_.state(blitter::model::Side::Right));
    workspace_.setSelection(blitter::model::Side::Left, std::move(leftDiff));
    workspace_.setSelection(blitter::model::Side::Right, std::move(rightDiff));
}

void MainWindow::OnToggleFindClick(Windows::Foundation::IInspectable const&, RoutedEventArgs const&) {
    const bool show = (FindPanel().Visibility() == Visibility::Collapsed);
    FindPanel().Visibility(show ? Visibility::Visible : Visibility::Collapsed);
    if (show) FindNameBox().Focus(FocusState::Programmatic);
    else if (searchCancel_) searchCancel_->cancel();
}

void MainWindow::OnRunSearchClick(Windows::Foundation::IInspectable const&, RoutedEventArgs const&) {
    if (searchCancel_) searchCancel_->cancel();
    searchCancel_ = std::make_shared<blitter::core::CancellationFlag>();

    const auto side = workspace_.activeSide();
    searchRootFolder_ = workspace_.state(side).entriesLocation;

    blitter::core::SearchQuery q;
    q.rootFolder = searchRootFolder_;
    q.namePattern = FindNameBox().Text().c_str();
    q.contentText = FindContentBox().Text().c_str();
    q.includeHidden = workspace_.showsHiddenFiles();

    FindResultsList().Items().Clear();
    FindStatusText().Text(L"Searching\u2026");

    auto dispatcher = DispatcherQueue();
    auto weakSelf = get_weak();
    auto cancel = searchCancel_;

    std::thread([weakSelf, dispatcher, q, cancel]() {
        auto result = blitter::core::runSearch(q, cancel.get());
        if (cancel->isCancelled()) return;
        dispatcher.TryEnqueue([weakSelf, result = std::move(result)]() {
            if (auto strong = weakSelf.get()) {
                strong->FindResultsList().Items().Clear();
                for (const auto& hit : result.hits) strong->FindResultsList().Items().Append(box_value(hstring(hit.relativePath)));
                strong->FindStatusText().Text(hstring(std::to_wstring(result.hits.size()) + L" match(es)"));
            }
        });
    }).detach();
}

void MainWindow::OnFindResultDoubleTapped(Windows::Foundation::IInspectable const&, DoubleTappedRoutedEventArgs const&) {
    if (auto selected = FindResultsList().SelectedItem()) {
        const std::wstring rel = unbox_value_or<hstring>(selected, L"").c_str();
        if (rel.empty()) return;
        const auto folder = blitter::core::Paths::parent(blitter::core::Paths::join(searchRootFolder_, rel));
        const auto side = workspace_.activeSide();
        const auto dest = workspace_.navigate(side, folder);
        loadSideAsync(side, dest);
    }
}

void MainWindow::OnShowJobsClick(Windows::Foundation::IInspectable const&, RoutedEventArgs const&) {
    std::wostringstream ss;
    const auto snaps = jobQueue_.snapshots();
    if (snaps.empty()) ss << L"No jobs recorded.";
    else {
        for (const auto& j : snaps) {
            const wchar_t* stStr =
                j.state == blitter::core::JobState::Running ? L"Running" :
                j.state == blitter::core::JobState::Waiting ? L"Waiting" :
                j.state == blitter::core::JobState::Finished ? L"Finished" :
                j.state == blitter::core::JobState::Cancelled ? L"Cancelled" : L"Failed";
            ss << L"#" << j.id << L" [" << stStr << L"] " << j.title << L" (" << j.completedItems << L"/" << j.totalItems << L")\n";
        }
    }
    ContentDialog dlg;
    dlg.XamlRoot(RootGrid().XamlRoot());
    dlg.Title(box_value(L"Jobs"));
    dlg.Content(box_value(hstring(ss.str())));
    dlg.PrimaryButtonText(L"Clear Finished");
    dlg.CloseButtonText(L"Close");
    auto weakSelf = get_weak();
    dlg.ShowAsync().Completed([weakSelf](auto const& op, auto const&) {
        if (op.GetResults() == ContentDialogResult::Primary) {
            if (auto strong = weakSelf.get()) strong->jobQueue_.clearCompleted();
        }
    });
}

void MainWindow::OnCancelJobsClick(Windows::Foundation::IInspectable const&, RoutedEventArgs const&) { jobQueue_.cancelAll(); }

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
    const auto rootOpt = blitter::git::GitRepository::findRepoRoot(folder);
    if (!rootOpt.has_value()) { showInfoDialog(L"Git Commit", folder + L"\n\nis not inside a Git working copy."); return; }
    const auto repoRoot = *rootOpt;
    const auto changes = blitter::git::GitRepository::loadWorkingChanges(repoRoot);
    if (changes.empty()) { showInfoDialog(L"Git Commit", L"Working tree is clean \u2014 no modified or untracked files in:\n" + repoRoot); return; }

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
            const auto headFile = blitter::git::GitRepository::exportRevisionToTemp(repoRoot, L"HEAD", rel);
            if (headFile.has_value()) blitter::core::DiffTools::launchCompare(*headFile, blitter::core::Paths::join(repoRoot, rel));
        });
        checkboxes->emplace_back(ch.relativePath, cb);
        row.Children().Append(cb); row.Children().Append(diffItemBtn);
        filesPanel.Children().Append(row);
    }
    ScrollViewer scroll; scroll.MaxHeight(240); scroll.Content(filesPanel);
    panel.Children().Append(scroll);

    ContentDialog dlg;
    dlg.XamlRoot(RootGrid().XamlRoot());
    dlg.Title(box_value(hstring(L"Git Commit \u2014 " + repoRoot)));
    dlg.Content(panel);
    dlg.PrimaryButtonText(L"Commit");
    dlg.SecondaryButtonText(L"Commit & Push");
    dlg.CloseButtonText(L"Cancel");

    auto weakSelf = get_weak();
    dlg.ShowAsync().Completed([weakSelf, repoRoot, msgBox, amendCheck, checkboxes](auto const& op, auto const&) {
        const auto res = op.GetResults();
        if (res != ContentDialogResult::Primary && res != ContentDialogResult::Secondary) return;
        const bool pushAfter = (res == ContentDialogResult::Secondary);
        const bool amend = amendCheck.IsChecked().Value();
        std::vector<std::wstring> selected;
        for (const auto& [path, cb] : *checkboxes) { if (cb.IsChecked().Value()) selected.push_back(path); }
        const std::wstring message = msgBox.Text().c_str();
        if (message.empty() || (selected.empty() && !amend)) return;

        const auto gitRes = blitter::git::GitRepository::commitSelected(repoRoot, selected, message, pushAfter, amend);
        if (auto strong = weakSelf.get()) {
            strong->reloadBothSides();
            if (!gitRes.ok()) strong->showInfoDialog(L"Git Commit Failed", utf8ToWide(gitRes.stderrUtf8 + "\n" + gitRes.stdoutUtf8));
        }
    });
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

// ---------------------------------------------------------------------------
// Multiple Windows, Eject, External Tools, Settings Reload & Automation Server
// ---------------------------------------------------------------------------

void MainWindow::OnNewWindowClick(Windows::Foundation::IInspectable const&, RoutedEventArgs const&) {
    saveWindowState();
    App::OpenNewWindow();
}

void MainWindow::OnEjectClick(Windows::Foundation::IInspectable const&, RoutedEventArgs const&) {
    const auto folder = workspace_.state(workspace_.activeSide()).entriesLocation;
    std::wstring err;
    if (blitter::core::ejectVolume(folder, err)) {
        const auto home = blitter::core::Paths::userHomeDir();
        const auto side = workspace_.activeSide();
        const auto dest = workspace_.navigate(side, home);
        loadSideAsync(side, dest);
        populateTreeRoots(LeftTreeView());
        populateTreeRoots(RightTreeView());
        showInfoDialog(L"Eject Volume", L"Volume safely ejected.");
    } else {
        showInfoDialog(L"Eject Volume", err);
    }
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

namespace {

struct SharedEvent {
    HANDLE handle = nullptr;
    SharedEvent() : handle(CreateEventW(nullptr, TRUE, FALSE, nullptr)) {}
    ~SharedEvent() {
        if (handle != nullptr) {
            CloseHandle(handle);
        }
    }
    void signal() const noexcept {
        if (handle != nullptr) {
            SetEvent(handle);
        }
    }
};

bool waitForSharedEvent(const std::shared_ptr<SharedEvent>& evt, HANDLE stopEvent, DWORD timeoutMs) {
    if (!evt || evt->handle == nullptr) {
        return false;
    }
    if (stopEvent != nullptr) {
        HANDLE handles[2] = {stopEvent, evt->handle};
        return WaitForMultipleObjects(2, handles, FALSE, timeoutMs) == WAIT_OBJECT_0 + 1;
    }
    return WaitForSingleObject(evt->handle, timeoutMs) == WAIT_OBJECT_0;
}

/// Extracts the raw JSON-RPC `id` literal (number, quoted string, or `null`) so responses echo the caller's id.
std::string extractJsonIdLiteral(const std::string& json) {
    const auto keyPos = json.find("\"id\"");
    if (keyPos == std::string::npos) {
        return "null";
    }
    const auto colon = json.find(':', keyPos + 4);
    if (colon == std::string::npos) {
        return "null";
    }
    std::size_t i = colon + 1;
    while (i < json.size() && (json[i] == ' ' || json[i] == '\t')) {
        ++i;
    }
    if (i >= json.size()) {
        return "null";
    }
    if (json[i] == '"') {
        std::size_t end = i + 1;
        while (end < json.size()) {
            if (json[end] == '\\' && end + 1 < json.size()) {
                end += 2;
                continue;
            }
            if (json[end] == '"') {
                return json.substr(i, end - i + 1);
            }
            ++end;
        }
        return "null";
    }
    std::size_t end = i;
    while (end < json.size() && json[end] != ',' && json[end] != '}' && json[end] != ' ' && json[end] != '\t' && json[end] != '\r' && json[end] != '\n') {
        ++end;
    }
    const std::string token = json.substr(i, end - i);
    return token.empty() ? "null" : token;
}

bool isKnownAutomationAction(const std::string& actionId) {
    return actionId == "toggle-hidden-files" ||
           actionId == "refresh" ||
           actionId == "switch-side" ||
           actionId == "select-differences" ||
           actionId == "copy-to-other-side" ||
           actionId == "move-to-other-side" ||
           actionId == "move-to-trash" ||
           actionId == "undo";
}

} // namespace

bool MainWindow::askAutomationAllow(const std::wstring& title, const std::wstring& details, HANDLE stopEvent) {
    struct State {
        std::atomic<bool> allowed{false};
        std::shared_ptr<SharedEvent> done = std::make_shared<SharedEvent>();
    };
    auto state = std::make_shared<State>();
    auto dispatcher = DispatcherQueue();
    auto weakSelf = get_weak();
    const bool enqueued = dispatcher.TryEnqueue([weakSelf, title, details, state]() {
        if (auto strong = weakSelf.get()) {
            ContentDialog dlg;
            dlg.XamlRoot(strong->RootGrid().XamlRoot());
            dlg.Title(box_value(hstring(L"Automation Request: " + title)));
            dlg.Content(box_value(hstring(details + L"\n\nAllow this external automation command to modify files?")));
            dlg.PrimaryButtonText(L"Allow");
            dlg.CloseButtonText(L"Deny");
            dlg.DefaultButton(ContentDialogButton::Close);
            dlg.ShowAsync().Completed([state](auto const& op, auto const& status) {
                state->allowed.store(
                    status == Windows::Foundation::AsyncStatus::Completed && op.GetResults() == ContentDialogResult::Primary,
                    std::memory_order_release);
                state->done->signal();
            });
        } else {
            state->done->signal();
        }
    });
    if (!enqueued) {
        return false;
    }
    if (!waitForSharedEvent(state->done, stopEvent, 60000)) {
        return false;
    }
    return state->allowed.load(std::memory_order_acquire);
}

std::string MainWindow::handleAutomationRequest(const std::string& requestLine, HANDLE stopEvent) {
    const std::string idLit = extractJsonIdLiteral(requestLine);
    const std::string rpcPrefix = R"({"jsonrpc":"2.0","id":)" + idLit + ",";
    const auto method = extractJsonStringField(requestLine, "method");
    if (method == "hello") {
        return rpcPrefix + R"("result":{"app":"Blitter","protocol":1,"platform":"windows","version":")" BLITTER_VERSION_STR R"("}})";
    }

    auto dispatcher = DispatcherQueue();
    auto weakSelf = get_weak();
    if (method == "state") {
        struct State {
            std::string resultJson;
            std::shared_ptr<SharedEvent> done = std::make_shared<SharedEvent>();
        };
        auto st = std::make_shared<State>();
        const bool enqueued = dispatcher.TryEnqueue([weakSelf, rpcPrefix, st]() {
            if (auto strong = weakSelf.get()) {
                const std::string active = (strong->workspace_.activeSide() == blitter::model::Side::Left) ? "left" : "right";
                const auto& l = strong->workspace_.state(blitter::model::Side::Left);
                const auto& r = strong->workspace_.state(blitter::model::Side::Right);
                const char* layoutStr = "dual";
                if (strong->workspace_.splitLayout() == blitter::model::SplitLayoutMode::SingleLeft) layoutStr = "single_left";
                else if (strong->workspace_.splitLayout() == blitter::model::SplitLayoutMode::SingleRight) layoutStr = "single_right";
                const char* lMode = (strong->workspace_.paneMode(blitter::model::Side::Left) == blitter::model::PaneMode::Editor) ? "editor" : "files";
                const char* rMode = (strong->workspace_.paneMode(blitter::model::Side::Right) == blitter::model::PaneMode::Editor) ? "editor" : "files";
                std::ostringstream ss;
                ss << rpcPrefix << R"("result":{"activeSide":")" << active
                   << R"(","showsHiddenFiles":)" << (strong->workspace_.showsHiddenFiles() ? "true" : "false")
                   << R"(,"splitLayout":")" << layoutStr
                   << R"(","splitRatio":)" << strong->workspace_.splitRatio()
                   << R"(,"sides":{"left":{"location":")" << jsonEscape(wideToUtf8(l.location))
                   << R"(","paneMode":")" << lMode
                   << R"(","tabs":)" << strong->workspace_.tabCount(blitter::model::Side::Left)
                   << R"(,"activeTab":)" << strong->workspace_.activeTabIndex(blitter::model::Side::Left)
                   << R"(,"items":)" << l.visibleEntries.size()
                   << R"(,"selected":)" << l.selection.size()
                   << R"(},"right":{"location":")" << jsonEscape(wideToUtf8(r.location))
                   << R"(","paneMode":")" << rMode
                   << R"(","tabs":)" << strong->workspace_.tabCount(blitter::model::Side::Right)
                   << R"(,"activeTab":)" << strong->workspace_.activeTabIndex(blitter::model::Side::Right)
                   << R"(,"items":)" << r.visibleEntries.size()
                   << R"(,"selected":)" << r.selection.size() << R"(}}}})";
                st->resultJson = ss.str();
            }
            st->done->signal();
        });
        if (!enqueued || !waitForSharedEvent(st->done, stopEvent, 3000) || st->resultJson.empty()) {
            return rpcPrefix + R"("error":{"code":-32000,"message":"Window unavailable or timed out"}})";
        }
        return st->resultJson;
    }

    if (method == "listing") {
        const auto sideStr = extractJsonStringField(requestLine, "side");
        struct State {
            std::string resultJson;
            std::shared_ptr<SharedEvent> done = std::make_shared<SharedEvent>();
        };
        auto st = std::make_shared<State>();
        const bool enqueued = dispatcher.TryEnqueue([weakSelf, rpcPrefix, sideStr, st]() {
            if (auto strong = weakSelf.get()) {
                auto side = strong->workspace_.activeSide();
                if (sideStr == "left") side = blitter::model::Side::Left;
                else if (sideStr == "right") side = blitter::model::Side::Right;
                const auto& sideSt = strong->workspace_.state(side);
                std::ostringstream ss;
                ss << rpcPrefix << R"("result":{"location":")" << jsonEscape(wideToUtf8(sideSt.entriesLocation)) << R"(","entries":[)";
                for (std::size_t i = 0; i < sideSt.visibleEntries.size(); ++i) {
                    const auto& e = sideSt.visibleEntries[i].entry;
                    if (i > 0) ss << ",";
                    ss << R"({"name":")" << jsonEscape(wideToUtf8(e.name))
                       << R"(","isFolder":)" << (e.kind == blitter::core::EntryKind::Directory ? "true" : "false")
                       << R"(,"size":)" << e.size
                       << R"(,"selected":)" << (sideSt.selection.contains(e.name) ? "true" : "false") << "}";
                }
                ss << "]}}";
                st->resultJson = ss.str();
            }
            st->done->signal();
        });
        if (!enqueued || !waitForSharedEvent(st->done, stopEvent, 3000) || st->resultJson.empty()) {
            return rpcPrefix + R"("error":{"code":-32000,"message":"Window unavailable or timed out"}})";
        }
        return st->resultJson;
    }

    if (method == "actions") {
        return rpcPrefix + R"("result":{"actions":["toggle-hidden-files","refresh","switch-side","select-differences","copy-to-other-side","move-to-other-side","move-to-trash","undo"]}})";
    }

    if (method == "navigate") {
        const auto sideStr = extractJsonStringField(requestLine, "side");
        const auto pathStr = extractJsonStringField(requestLine, "path");
        dispatcher.TryEnqueue([weakSelf, sideStr, pathStr]() {
            if (auto strong = weakSelf.get()) {
                auto side = strong->workspace_.activeSide();
                if (sideStr == "left") side = blitter::model::Side::Left;
                else if (sideStr == "right") side = blitter::model::Side::Right;
                const auto dest = strong->workspace_.navigate(side, utf8ToWide(pathStr));
                strong->loadSideAsync(side, dest);
            }
        });
        return rpcPrefix + R"("result":{"ok":true}})";
    }

    if (method == "activate") {
        const auto sideStr = extractJsonStringField(requestLine, "side");
        dispatcher.TryEnqueue([weakSelf, sideStr]() {
            if (auto strong = weakSelf.get()) {
                if (sideStr == "left") strong->workspace_.activate(blitter::model::Side::Left);
                else if (sideStr == "right") strong->workspace_.activate(blitter::model::Side::Right);
            }
        });
        return rpcPrefix + R"("result":{"activeSide":")" + jsonEscape(sideStr) + R"("}})";
    }

    if (method == "focus-window") {
        const auto keyStr = extractJsonStringField(requestLine, "key");
        dispatcher.TryEnqueue([weakSelf, keyStr]() {
            if (auto strong = weakSelf.get()) {
                const auto keyW = utf8ToWide(keyStr);
                if (keyW.empty() || keyW == L"main") {
                    strong->Activate();
                    if (strong->hwnd_) {
                        if (IsIconic(strong->hwnd_)) ShowWindow(strong->hwnd_, SW_RESTORE);
                        SetForegroundWindow(strong->hwnd_);
                    }
                } else {
                    strong->focusChildWindowIfOpen(keyW);
                }
            }
        });
        return rpcPrefix + R"("result":{"ok":true}})";
    }

    if (method == "select") {
        const auto sideStr = extractJsonStringField(requestLine, "side");
        const auto nameStr = extractJsonStringField(requestLine, "name");
        dispatcher.TryEnqueue([weakSelf, sideStr, nameStr]() {
            if (auto strong = weakSelf.get()) {
                auto side = strong->workspace_.activeSide();
                if (sideStr == "left") side = blitter::model::Side::Left;
                else if (sideStr == "right") side = blitter::model::Side::Right;
                if (nameStr.empty()) strong->workspace_.setSelection(side, {});
                else strong->workspace_.setSelection(side, {utf8ToWide(nameStr)});
            }
        });
        return rpcPrefix + R"("result":{"ok":true}})";
    }

    if (method == "preview" || method == "run") {
        const auto actionId = extractJsonStringField(requestLine, "action");
        if (!isKnownAutomationAction(actionId)) {
            return rpcPrefix + R"("error":{"code":-32602,"message":"Unknown action: )" + jsonEscape(actionId) + R"("}})";
        }
        const bool isMutating = (actionId == "copy-to-other-side" || actionId == "move-to-other-side" ||
                                 actionId == "move-to-trash" || actionId == "undo");
        if (method == "preview") {
            return rpcPrefix + R"("result":{"action":")" + jsonEscape(actionId) +
                   R"(","mutating":)" + (isMutating ? "true" : "false") + R"(,"requiresConfirmation":)" + (isMutating ? "true" : "false") + "}}";
        }
        if (isMutating) {
            if (!askAutomationAllow(utf8ToWide(actionId), L"Action: " + utf8ToWide(actionId), stopEvent)) {
                return rpcPrefix + R"("error":{"code":3,"message":"User denied automation request"}})";
            }
        }
        dispatcher.TryEnqueue([weakSelf, actionId]() {
            if (auto strong = weakSelf.get()) {
                if (actionId == "toggle-hidden-files") strong->workspace_.toggleHiddenFiles();
                else if (actionId == "refresh") strong->reloadBothSides();
                else if (actionId == "switch-side") strong->workspace_.toggleActiveSide();
                else if (actionId == "select-differences") strong->OnSelectDifferencesClick(nullptr, nullptr);
                else if (actionId == "copy-to-other-side") strong->OnCopyToOtherSideClick(nullptr, nullptr);
                else if (actionId == "move-to-other-side") strong->OnMoveToOtherSideClick(nullptr, nullptr);
                else if (actionId == "move-to-trash") strong->OnTrashClick(nullptr, nullptr);
                else if (actionId == "undo") strong->OnUndoClick(nullptr, nullptr);
            }
        });
        return rpcPrefix + R"("result":{"ok":true,"action":")" + jsonEscape(actionId) + R"("}})";
    }

    return rpcPrefix + R"("error":{"code":-32601,"message":"Method not found"}})";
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
    auto box = (workspace_.activeSide() == blitter::model::Side::Left) ? LeftPathBox() : RightPathBox();
    box.Focus(FocusState::Programmatic);
    box.IsDropDownOpen(true);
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
        if (alt && !ctrl && !shift && e.Key() == Windows::System::VirtualKey::Z) {
            if (ed) ed->toggleWordWrap();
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
    args.Handled(true);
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
    args.Handled(true);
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
