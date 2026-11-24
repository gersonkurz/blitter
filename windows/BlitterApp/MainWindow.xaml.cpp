#include "pch.h"
#include "MainWindow.xaml.h"
#include "MainWindow.g.cpp"

#include "blitter/core/Paths.hpp"
#include "blitter/core/Volumes.hpp"
#include "blitter/model/Settings.hpp"
#include "blitter/model/Sorting.hpp"

#include <algorithm>
#include <ctime>
#include <iomanip>
#include <sstream>

using namespace winrt;
using namespace Microsoft::UI::Xaml;
using namespace Microsoft::UI::Xaml::Controls;
using namespace Microsoft::UI::Xaml::Input;
using namespace Microsoft::UI::Xaml::Media;

namespace winrt::BlitterApp::implementation {

namespace {

std::wstring formatBytes(std::int64_t bytes) {
    static constexpr const wchar_t* kUnits[] = {L"B", L"KB", L"MB", L"GB", L"TB"};
    double value = static_cast<double>(bytes);
    std::size_t unit = 0;
    while (value >= 1024.0 && unit + 1 < std::size(kUnits)) {
        value /= 1024.0;
        ++unit;
    }
    std::wostringstream ss;
    if (unit == 0) {
        ss << bytes << L" B";
    } else {
        ss << std::fixed << std::setprecision(1) << value << L" " << kUnits[unit];
    }
    return ss.str();
}

std::wstring formatTimestamp(std::int64_t epochSeconds) {
    if (epochSeconds <= 0) {
        return {};
    }
    const std::time_t tt = static_cast<std::time_t>(epochSeconds);
    std::tm localTm{};
    if (localtime_s(&localTm, &tt) != 0) {
        return {};
    }
    wchar_t buf[32]{};
    wcsftime(buf, std::size(buf), L"%d.%m.%Y %H:%M", &localTm);
    return buf;
}

bool isKeyDown(Windows::System::VirtualKey key) {
    const auto state = Microsoft::UI::Input::InputKeyboardSource::GetKeyStateForCurrentThread(key);
    return (state & Windows::UI::Core::CoreVirtualKeyStates::Down) == Windows::UI::Core::CoreVirtualKeyStates::Down;
}

TreeViewNode makeFolderNode(const std::wstring& label, const std::wstring& fullPath) {
    TreeViewNode node;
    node.Content(box_value(hstring(label + L"|" + fullPath)));
    // Store clean label as Content and full path in a simple wrapper? Keep Content as TextBlock with Tag for path!
    TextBlock tb;
    tb.Text(hstring(label));
    tb.Tag(box_value(hstring(fullPath)));
    node.Content(tb);
    node.HasUnrealizedChildren(true);
    return node;
}

std::wstring extractNodePath(TreeViewNode const& node) {
    if (!node) {
        return {};
    }
    if (auto tb = node.Content().try_as<TextBlock>()) {
        if (auto tag = tb.Tag()) {
            return unbox_value_or<hstring>(tag, L"").c_str();
        }
    }
    return {};
}

} // namespace

MainWindow::MainWindow()
    : workspace_(blitter::core::Paths::userHomeDir(), blitter::core::Paths::userHomeDir()) {
    InitializeComponent();

    Title(L"Blitter " BLITTER_VERSION_WSTR);
    if (auto appWindow = AppWindow()) {
        appWindow.Resize({1400, 800});
    }

    auto settings = blitter::model::Settings::loadFromFile(blitter::core::Paths::defaultSettingsPath());
    workspace_.setSettings(std::move(settings));
    workspace_.onChange = [this]() { render(); };

    populateTreeRoots(LeftTreeView());
    populateTreeRoots(RightTreeView());

    loadSideAsync(blitter::model::Side::Left, workspace_.state(blitter::model::Side::Left).location);
    loadSideAsync(blitter::model::Side::Right, workspace_.state(blitter::model::Side::Right).location);
    render();
}

void MainWindow::populateTreeRoots(TreeView const& tree) {
    tree.RootNodes().Clear();

    for (const auto& fav : workspace_.settings().favoriteFolders) {
        const auto expanded = blitter::core::Paths::expandTilde(fav);
        const auto label = blitter::core::Paths::fileName(expanded);
        tree.RootNodes().Append(makeFolderNode(label.empty() ? expanded : label, expanded));
    }

    for (const auto& vol : blitter::core::listVolumes()) {
        tree.RootNodes().Append(makeFolderNode(vol.label, vol.rootPath));
    }
}

void MainWindow::loadSideAsync(blitter::model::Side side, const std::wstring& folderPath) {
    auto& cancelSlot = (side == blitter::model::Side::Left) ? leftCancel_ : rightCancel_;
    if (cancelSlot) {
        cancelSlot->cancel();
    }
    auto cancelFlag = std::make_shared<blitter::core::CancellationFlag>();
    cancelSlot = cancelFlag;

    auto dispatcher = DispatcherQueue();
    auto weakSelf = get_weak();

    std::thread([weakSelf, dispatcher, side, folderPath, cancelFlag]() {
        auto outcome = blitter::core::listDirectory(folderPath, cancelFlag.get());
        auto freeSpace = blitter::core::queryFreeSpace(folderPath);
        if (cancelFlag->isCancelled()) {
            return;
        }
        dispatcher.TryEnqueue([weakSelf, side, folderPath, outcome = std::move(outcome), freeSpace = std::move(freeSpace)]() mutable {
            if (auto strong = weakSelf.get()) {
                strong->workspace_.applyListing(side, folderPath, outcome, std::move(freeSpace));
            }
        });
    }).detach();
}

void MainWindow::render() {
    HiddenToggleButton().IsChecked(workspace_.showsHiddenFiles());

    const bool leftActive = (workspace_.activeSide() == blitter::model::Side::Left);
    ActiveSideLabel().Text(leftActive ? L"Active: Left (Source) \u2192 Right (Destination)"
                                      : L"Active: Right (Source) \u2192 Left (Destination)");

    auto accent = Application::Current().Resources().Lookup(box_value(L"AccentFillColorDefaultBrush")).try_as<Brush>();
    auto transparent = SolidColorBrush(Windows::UI::Colors::Transparent());
    LeftActiveBar().Background(leftActive && accent ? accent : transparent);
    RightActiveBar().Background(!leftActive && accent ? accent : transparent);

    renderSide(blitter::model::Side::Left);
    renderSide(blitter::model::Side::Right);
}

void MainWindow::renderSide(blitter::model::Side side) {
    const auto& st = workspace_.state(side);
    const bool isLeft = (side == blitter::model::Side::Left);

    auto pathBox = isLeft ? LeftPathBox() : RightPathBox();
    auto backBtn = isLeft ? LeftBackButton() : RightBackButton();
    auto fwdBtn = isLeft ? LeftForwardButton() : RightForwardButton();
    auto upBtn = isLeft ? LeftUpButton() : RightUpButton();
    auto listView = isLeft ? LeftListView() : RightListView();
    auto statusText = isLeft ? LeftStatusText() : RightStatusText();
    auto& renderedVersion = isLeft ? leftRenderedVersion_ : rightRenderedVersion_;

    if (pathBox.Text().c_str() != st.location) {
        pathBox.Text(hstring(st.location));
    }
    backBtn.IsEnabled(st.canGoBack());
    fwdBtn.IsEnabled(st.canGoForward());
    upBtn.IsEnabled(st.canGoToParent());

    if (renderedVersion != st.entriesVersion) {
        renderedVersion = st.entriesVersion;
        auto items = single_threaded_observable_vector<Windows::Foundation::IInspectable>();
        for (const auto& listed : st.visibleEntries) {
            const bool isFolder = listed.isFolder();
            const std::wstring glyph = isFolder ? L"\uE8B7" : (listed.entry.kind == blitter::core::EntryKind::Symlink ? L"\uE71B" : L"\uE8A5");
            const std::wstring sizeStr = isFolder ? L"" : formatBytes(listed.entry.size);
            const std::wstring modStr = formatTimestamp(listed.entry.modifiedEpochSeconds);
            const bool isHi = st.highlighted.contains(listed.entry.name);

            items.Append(make<FileEntryViewModel>(
                hstring(listed.entry.name),
                hstring(glyph),
                hstring(sizeStr),
                hstring(modStr),
                hstring(listed.kindDescription),
                isFolder,
                isHi,
                listed.entry.isHidden));
        }
        updatingSelection_ = true;
        listView.ItemsSource(items);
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
        if (st.freeSpace.has_value()) {
            ss << L"  |  Free: " << formatBytes(static_cast<std::int64_t>(st.freeSpace->availableBytes));
        }
        statusText.Text(hstring(ss.str()));
    }
}

void MainWindow::openSelectedOnSide(blitter::model::Side side) {
    const auto& st = workspace_.state(side);
    if (st.selection.size() != 1) {
        return;
    }
    const auto& name = *st.selection.begin();
    const auto it = st.visibleIndex.find(name);
    if (it == st.visibleIndex.end() || it->second >= st.visibleEntries.size()) {
        return;
    }
    const auto& item = st.visibleEntries[it->second];
    const auto fullPath = blitter::core::Paths::join(st.entriesLocation, item.entry.name);
    if (item.isFolder()) {
        const auto dest = workspace_.navigate(side, fullPath);
        loadSideAsync(side, dest);
    } else {
        ShellExecuteW(nullptr, L"open", fullPath.c_str(), nullptr, st.entriesLocation.c_str(), SW_SHOWNORMAL);
    }
}

void MainWindow::OnToggleHiddenClick(Windows::Foundation::IInspectable const&, RoutedEventArgs const&) {
    workspace_.toggleHiddenFiles();
}

void MainWindow::OnRefreshClick(Windows::Foundation::IInspectable const&, RoutedEventArgs const&) {
    const auto side = workspace_.activeSide();
    loadSideAsync(side, workspace_.state(side).location);
}

void MainWindow::OnSwitchSideClick(Windows::Foundation::IInspectable const&, RoutedEventArgs const&) {
    workspace_.toggleActiveSide();
}

void MainWindow::OnRevealInExplorerClick(Windows::Foundation::IInspectable const&, RoutedEventArgs const&) {
    const auto side = workspace_.activeSide();
    const auto& st = workspace_.state(side);
    std::wstring args = L"/select,\"" + st.entriesLocation + L"\"";
    if (!st.selection.empty()) {
        const auto firstPath = blitter::core::Paths::join(st.entriesLocation, *st.selection.begin());
        args = L"/select,\"" + firstPath + L"\"";
    }
    ShellExecuteW(nullptr, L"open", L"explorer.exe", args.c_str(), nullptr, SW_SHOWNORMAL);
}

void MainWindow::OnRootPreviewKeyDown(Windows::Foundation::IInspectable const&, KeyRoutedEventArgs const& e) {
    const bool ctrl = isKeyDown(Windows::System::VirtualKey::Control);
    const bool alt = isKeyDown(Windows::System::VirtualKey::Menu);
    const auto side = workspace_.activeSide();

    if (e.Key() == Windows::System::VirtualKey::Tab && !ctrl && !alt) {
        workspace_.toggleActiveSide();
        e.Handled(true);
    } else if (ctrl && e.Key() == Windows::System::VirtualKey::H) {
        workspace_.toggleHiddenFiles();
        e.Handled(true);
    } else if ((ctrl && e.Key() == Windows::System::VirtualKey::R) || e.Key() == Windows::System::VirtualKey::F5) {
        loadSideAsync(side, workspace_.state(side).location);
        e.Handled(true);
    } else if (alt && e.Key() == Windows::System::VirtualKey::Left) {
        if (auto dest = workspace_.goBack(side)) {
            loadSideAsync(side, *dest);
        }
        e.Handled(true);
    } else if (alt && e.Key() == Windows::System::VirtualKey::Right) {
        if (auto dest = workspace_.goForward(side)) {
            loadSideAsync(side, *dest);
        }
        e.Handled(true);
    } else if (alt && e.Key() == Windows::System::VirtualKey::Up) {
        if (auto dest = workspace_.goUp(side)) {
            loadSideAsync(side, *dest);
        }
        e.Handled(true);
    } else if (e.Key() == Windows::System::VirtualKey::Escape) {
        auto filterBox = (side == blitter::model::Side::Left) ? LeftFilterBox() : RightFilterBox();
        if (!filterBox.Text().empty()) {
            filterBox.Text(L"");
            workspace_.clearQuickFilter(side);
            e.Handled(true);
        }
    }
}

void MainWindow::OnLeftPanePointerPressed(Windows::Foundation::IInspectable const&, PointerRoutedEventArgs const&) {
    workspace_.activate(blitter::model::Side::Left);
}

void MainWindow::OnRightPanePointerPressed(Windows::Foundation::IInspectable const&, PointerRoutedEventArgs const&) {
    workspace_.activate(blitter::model::Side::Right);
}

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

void MainWindow::OnLeftPathKeyDown(Windows::Foundation::IInspectable const&, KeyRoutedEventArgs const& e) {
    if (e.Key() == Windows::System::VirtualKey::Enter) {
        workspace_.activate(blitter::model::Side::Left);
        const auto dest = workspace_.navigate(blitter::model::Side::Left, LeftPathBox().Text().c_str());
        loadSideAsync(blitter::model::Side::Left, dest);
        e.Handled(true);
    }
}

void MainWindow::OnLeftFilterChanged(Windows::Foundation::IInspectable const&, TextChangedEventArgs const&) {
    workspace_.setQuickFilter(blitter::model::Side::Left, LeftFilterBox().Text().c_str(), true);
}

void MainWindow::OnLeftTreeItemInvoked(TreeView const&, TreeViewItemInvokedEventArgs const& args) {
    workspace_.activate(blitter::model::Side::Left);
    if (auto node = args.InvokedItem().try_as<TreeViewNode>()) {
        const auto path = extractNodePath(node);
        if (!path.empty()) {
            const auto dest = workspace_.navigate(blitter::model::Side::Left, path);
            loadSideAsync(blitter::model::Side::Left, dest);
        }
    }
}

void MainWindow::OnLeftListDoubleTapped(Windows::Foundation::IInspectable const&, DoubleTappedRoutedEventArgs const&) {
    workspace_.activate(blitter::model::Side::Left);
    openSelectedOnSide(blitter::model::Side::Left);
}

void MainWindow::OnLeftSelectionChanged(Windows::Foundation::IInspectable const&, SelectionChangedEventArgs const&) {
    if (updatingSelection_) return;
    workspace_.activate(blitter::model::Side::Left);
    std::set<std::wstring> names;
    for (auto const& item : LeftListView().SelectedItems()) {
        if (auto vm = item.try_as<BlitterApp::FileEntryViewModel>()) {
            names.insert(vm.Name().c_str());
        }
    }
    workspace_.setSelection(blitter::model::Side::Left, std::move(names));
}

void MainWindow::OnLeftSortName(Windows::Foundation::IInspectable const&, RoutedEventArgs const&) {
    workspace_.setSort(blitter::model::Side::Left, blitter::model::SortColumn::Name);
}
void MainWindow::OnLeftSortSize(Windows::Foundation::IInspectable const&, RoutedEventArgs const&) {
    workspace_.setSort(blitter::model::Side::Left, blitter::model::SortColumn::Size);
}
void MainWindow::OnLeftSortModified(Windows::Foundation::IInspectable const&, RoutedEventArgs const&) {
    workspace_.setSort(blitter::model::Side::Left, blitter::model::SortColumn::Modified);
}
void MainWindow::OnLeftSortKind(Windows::Foundation::IInspectable const&, RoutedEventArgs const&) {
    workspace_.setSort(blitter::model::Side::Left, blitter::model::SortColumn::Kind);
}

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

void MainWindow::OnRightPathKeyDown(Windows::Foundation::IInspectable const&, KeyRoutedEventArgs const& e) {
    if (e.Key() == Windows::System::VirtualKey::Enter) {
        workspace_.activate(blitter::model::Side::Right);
        const auto dest = workspace_.navigate(blitter::model::Side::Right, RightPathBox().Text().c_str());
        loadSideAsync(blitter::model::Side::Right, dest);
        e.Handled(true);
    }
}

void MainWindow::OnRightFilterChanged(Windows::Foundation::IInspectable const&, TextChangedEventArgs const&) {
    workspace_.setQuickFilter(blitter::model::Side::Right, RightFilterBox().Text().c_str(), true);
}

void MainWindow::OnRightTreeItemInvoked(TreeView const&, TreeViewItemInvokedEventArgs const& args) {
    workspace_.activate(blitter::model::Side::Right);
    if (auto node = args.InvokedItem().try_as<TreeViewNode>()) {
        const auto path = extractNodePath(node);
        if (!path.empty()) {
            const auto dest = workspace_.navigate(blitter::model::Side::Right, path);
            loadSideAsync(blitter::model::Side::Right, dest);
        }
    }
}

void MainWindow::OnRightListDoubleTapped(Windows::Foundation::IInspectable const&, DoubleTappedRoutedEventArgs const&) {
    workspace_.activate(blitter::model::Side::Right);
    openSelectedOnSide(blitter::model::Side::Right);
}

void MainWindow::OnRightSelectionChanged(Windows::Foundation::IInspectable const&, SelectionChangedEventArgs const&) {
    if (updatingSelection_) return;
    workspace_.activate(blitter::model::Side::Right);
    std::set<std::wstring> names;
    for (auto const& item : RightListView().SelectedItems()) {
        if (auto vm = item.try_as<BlitterApp::FileEntryViewModel>()) {
            names.insert(vm.Name().c_str());
        }
    }
    workspace_.setSelection(blitter::model::Side::Right, std::move(names));
}

void MainWindow::OnRightSortName(Windows::Foundation::IInspectable const&, RoutedEventArgs const&) {
    workspace_.setSort(blitter::model::Side::Right, blitter::model::SortColumn::Name);
}
void MainWindow::OnRightSortSize(Windows::Foundation::IInspectable const&, RoutedEventArgs const&) {
    workspace_.setSort(blitter::model::Side::Right, blitter::model::SortColumn::Size);
}
void MainWindow::OnRightSortModified(Windows::Foundation::IInspectable const&, RoutedEventArgs const&) {
    workspace_.setSort(blitter::model::Side::Right, blitter::model::SortColumn::Modified);
}
void MainWindow::OnRightSortKind(Windows::Foundation::IInspectable const&, RoutedEventArgs const&) {
    workspace_.setSort(blitter::model::Side::Right, blitter::model::SortColumn::Kind);
}

void MainWindow::OnTreeExpanding(TreeView const&, TreeViewExpandingEventArgs const& args) {
    auto node = args.Node();
    if (!node || !node.HasUnrealizedChildren()) {
        return;
    }
    node.HasUnrealizedChildren(false);
    const auto folderPath = extractNodePath(node);
    if (folderPath.empty()) {
        return;
    }
    auto dispatcher = DispatcherQueue();
    std::thread([dispatcher, node, folderPath, showHidden = workspace_.showsHiddenFiles()]() {
        auto outcome = blitter::core::listDirectory(folderPath);
        std::vector<std::wstring> subfolders;
        for (const auto& entry : outcome.entries) {
            if (entry.kind == blitter::core::EntryKind::Directory && (showHidden || !entry.isHidden)) {
                subfolders.push_back(entry.name);
            }
        }
        std::sort(subfolders.begin(), subfolders.end(), [](const auto& a, const auto& b) {
            return blitter::model::Listing::naturalCompare(a, b) < 0;
        });
        dispatcher.TryEnqueue([node, folderPath, subfolders = std::move(subfolders)]() {
            node.Children().Clear();
            for (const auto& name : subfolders) {
                node.Children().Append(makeFolderNode(name, blitter::core::Paths::join(folderPath, name)));
            }
        });
    }).detach();
}

} // namespace winrt::BlitterApp::implementation
