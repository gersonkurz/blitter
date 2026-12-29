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
    const auto fullSrc = blitter::core::Paths::join(folder, oldName);
    auto dispatcher = DispatcherQueue();
    auto weakSelf = get_weak();
    jobQueue_.enqueue(
        L"Rename " + oldName,
        [fullSrc, newName, weakSelf, dispatcher](const blitter::core::ProgressCallback&, const blitter::core::CancellationFlag&) {
            auto res = blitter::core::FileOperations::renameItem(fullSrc, newName);
            if (res.ok() && !res.affectedPairs.empty()) {
                auto pairs = res.affectedPairs;
                dispatcher.TryEnqueue([weakSelf, pairs = std::move(pairs)]() mutable {
                    if (auto strong = weakSelf.get()) {
                        strong->undoJournal_.record({blitter::model::UndoKind::Rename, L"Rename", std::move(pairs)});
                    }
                });
            }
            return res;
        },
        [weakSelf, dispatcher](const blitter::core::JobSnapshot& snap) {
            dispatcher.TryEnqueue([weakSelf, snap]() {
                if (auto strong = weakSelf.get()) {
                    strong->reloadBothSides();
                    if (!snap.errors.empty()) {
                        strong->showInfoDialog(L"Rename Failed", snap.errors.front().message);
                    }
                }
            });
        });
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
    if (auto prot = sender.try_as<Microsoft::UI::Xaml::IUIElementProtected>()) {
        if (!prot.ProtectedCursor()) {
            prot.ProtectedCursor(Microsoft::UI::Input::InputSystemCursor::Create(
                Microsoft::UI::Input::InputSystemCursorShape::SizeWestEast));
        }
    }
    if (auto border = sender.try_as<Border>()) {
        if (auto inner = border.Child().try_as<Border>()) {
            inner.Width(3.0);
            inner.Background(Application::Current().Resources().Lookup(box_value(L"AccentFillColorDefaultBrush")).try_as<Brush>());
        }
    }
}

void MainWindow::OnResizeSplitterExited(Windows::Foundation::IInspectable const& sender, PointerRoutedEventArgs const&) {
    if (auto border = sender.try_as<Border>()) {
        if (auto inner = border.Child().try_as<Border>()) {
            inner.Width(1.0);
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
    const std::size_t selCount = st.selection.size();
    const bool hasSelection = (selCount > 0);
    const bool singleSel = (selCount == 1);
    const auto gitTarget = activeGitTargetPath();
    const bool cachedGit = (side == blitter::model::Side::Left) ? leftGit_.isWorkingCopy : rightGit_.isWorkingCopy;
    const bool isGitTarget = cachedGit || isLikelyGitRepoFast(gitTarget);

    MenuFlyout flyout;
    if (singleSel) {
        flyout.Items().Append(makeFlyoutItem(L"Open", L"\uE8E5", [this, side]() { openSelectedOnSide(side); }));
        const auto selName = *st.selection.begin();
        const auto selIt = st.visibleIndex.find(selName);
        if (selIt != st.visibleIndex.end() && selIt->second < st.visibleEntries.size() && !st.visibleEntries[selIt->second].isFolder()) {
            const auto full = blitter::core::Paths::join(st.entriesLocation, selName);
            auto weakSelf = get_weak();
            auto dispatcher = DispatcherQueue();
            flyout.Items().Append(makeFlyoutItem(L"Edit in Other Pane (F4)", L"\uE70F", [weakSelf, dispatcher, side, full]() {
                dispatcher.TryEnqueue([weakSelf, side, full]() {
                    if (auto strong = weakSelf.get()) strong->openFileInEditor(blitter::model::opposite(side), full);
                });
            }));
            flyout.Items().Append(makeFlyoutItem(L"Edit in This Pane", L"\uE943", [weakSelf, dispatcher, side, full]() {
                dispatcher.TryEnqueue([weakSelf, side, full]() {
                    if (auto strong = weakSelf.get()) strong->openFileInEditor(side, full);
                });
            }));
            flyout.Items().Append(makeFlyoutItem(L"Open With\u2026", L"\uE7AC", [full]() {
                const auto argsStr = L"shell32.dll,OpenAs_RunDLL \"" + full + L"\"";
                ShellExecuteW(nullptr, L"open", L"rundll32.exe", argsStr.c_str(), nullptr, SW_SHOWNORMAL);
            }));
        }
    }
    flyout.Items().Append(makeFlyoutItem(L"Reveal in Explorer", L"\uE838", [this]() { OnRevealInExplorerClick(nullptr, nullptr); }));
    flyout.Items().Append(MenuFlyoutSeparator{});

    const bool bothFilesDual = (workspace_.splitLayout() == blitter::model::SplitLayoutMode::Dual &&
                                workspace_.paneMode(blitter::model::Side::Left) == blitter::model::PaneMode::Files &&
                                workspace_.paneMode(blitter::model::Side::Right) == blitter::model::PaneMode::Files);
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
    const auto [activeFiles, activeFolders] = countSelected(side);
    const auto [otherFiles, otherFolders] = bothFilesDual ? countSelected(blitter::model::opposite(side)) : std::pair<std::size_t, std::size_t>{0, 0};
    const bool canCompareFiles = (activeFiles == 2 && selCount == 2) ||
                                 (bothFilesDual && activeFiles == 1 && selCount == 1 && otherFiles == 1 && workspace_.state(blitter::model::opposite(side)).selection.size() == 1);
    const bool canCompareFolders = bothFilesDual || (activeFolders == 2 && selCount == 2);

    if (hasSelection) {
        if (bothFilesDual) {
            flyout.Items().Append(makeFlyoutItem(L"Copy to Other Side (F5)", L"\uE8C8", [this]() { OnCopyToOtherSideClick(nullptr, nullptr); }));
            flyout.Items().Append(makeFlyoutItem(L"Move to Other Side (F6)", L"\uE8DE", [this]() { OnMoveToOtherSideClick(nullptr, nullptr); }));
        }
        if (singleSel) flyout.Items().Append(makeFlyoutItem(L"Rename (F2)", L"\uE70F", [this]() { OnRenameClick(nullptr, nullptr); }));
        flyout.Items().Append(makeFlyoutItem(L"Batch Rename\u2026 (Shift+F2)", L"\uE8AC", [this]() { OnBatchRenameClick(nullptr, nullptr); }));
        flyout.Items().Append(MenuFlyoutSeparator{});
        flyout.Items().Append(makeFlyoutItem(L"Copy Path", L"\uE71B", [this]() { OnCopyPathClick(nullptr, nullptr); }));
        flyout.Items().Append(makeFlyoutItem(L"Copy Name", L"\uE8C8", [this]() { OnCopyNameClick(nullptr, nullptr); }));
        if (canCompareFiles) {
            flyout.Items().Append(makeFlyoutItem(L"Compare Files", L"\uE745", [this]() { OnCompareFilesClick(nullptr, nullptr); }));
        }
        if (activeFolders == 2 && selCount == 2) {
            flyout.Items().Append(makeFlyoutItem(L"Compare Folders", L"\uE8A9", [this]() { OnCompareFoldersClick(nullptr, nullptr); }));
        }
        flyout.Items().Append(MenuFlyoutSeparator{});
        flyout.Items().Append(makeFlyoutItem(L"Move to Recycle Bin (Del)", L"\uE74D", [this]() { OnTrashClick(nullptr, nullptr); }));
        flyout.Items().Append(makeFlyoutItem(L"Delete Immediately\u2026 (Shift+Del)", L"\uE711", [this]() { OnDeleteImmediatelyClick(nullptr, nullptr); }));
    } else {
        flyout.Items().Append(makeFlyoutItem(L"New Folder\u2026", L"\uE8F4", [this]() { OnNewFolderClick(nullptr, nullptr); }));
        flyout.Items().Append(makeFlyoutItem(L"Copy Folder Path", L"\uE71B", [this]() { OnCopyPathClick(nullptr, nullptr); }));
        if (canCompareFolders) {
            flyout.Items().Append(makeFlyoutItem(L"Compare Folders", L"\uE8A9", [this]() { OnCompareFoldersClick(nullptr, nullptr); }));
        }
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
    const bool isGitRepo = isLikelyGitRepoFast(folderPath);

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
                auto dispatcher = DispatcherQueue();
                auto weakSelf = get_weak();
                std::thread([dispatcher, weakSelf, root]() {
                    std::wstring err;
                    const bool ok = blitter::core::ejectVolume(root, err);
                    dispatcher.TryEnqueue([weakSelf, root, ok, err]() {
                        if (auto strong = weakSelf.get()) {
                            if (ok) {
                                strong->populateTreeRoots(strong->LeftTreeView());
                                strong->populateTreeRoots(strong->RightTreeView());
                                strong->showInfoDialog(L"Eject Volume", L"Safely ejected " + root);
                            } else {
                                strong->showInfoDialog(L"Eject Volume Failed", err);
                            }
                        }
                    });
                }).detach();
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
    auto dispatcher = DispatcherQueue();
    dlg.ShowAsync().Completed([weakSelf, dispatcher, folder, nameBox](auto const& op, auto const&) {
        if (op.GetResults() != ContentDialogResult::Primary) return;
        const std::wstring newName = nameBox.Text().c_str();
        if (auto strong = weakSelf.get()) {
            strong->jobQueue_.enqueue(
                L"New Folder " + newName,
                [folder, newName, weakSelf, dispatcher](const blitter::core::ProgressCallback&, const blitter::core::CancellationFlag&) {
                    auto res = blitter::core::FileOperations::createFolder(folder, newName);
                    if (res.ok() && !res.affectedPairs.empty()) {
                        auto pairs = res.affectedPairs;
                        dispatcher.TryEnqueue([weakSelf, pairs = std::move(pairs)]() mutable {
                            if (auto s = weakSelf.get()) {
                                s->undoJournal_.record({blitter::model::UndoKind::NewFolder, L"New Folder", std::move(pairs)});
                            }
                        });
                    }
                    return res;
                },
                [weakSelf, dispatcher](const blitter::core::JobSnapshot& snap) {
                    dispatcher.TryEnqueue([weakSelf, snap]() {
                        if (auto s = weakSelf.get()) {
                            s->reloadBothSides();
                            if (!snap.errors.empty()) {
                                s->showInfoDialog(L"New Folder Failed", snap.errors.front().message);
                            }
                        }
                    });
                });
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
    auto dispatcher = DispatcherQueue();
    dlg.ShowAsync().Completed([weakSelf, dispatcher, folder, names, findBox, replBox, prefixBox, suffixBox, regexCheck](auto const& op, auto const&) {
        if (op.GetResults() != ContentDialogResult::Primary) return;
        if (auto strong = weakSelf.get()) {
            blitter::model::BatchRenameRule rule;
            rule.findText = findBox.Text().c_str(); rule.replaceText = replBox.Text().c_str();
            rule.prefix = prefixBox.Text().c_str(); rule.suffix = suffixBox.Text().c_str();
            rule.useRegex = regexCheck.IsChecked().Value();
            auto rows = blitter::model::BatchRename::preview(names, rule);
            strong->jobQueue_.enqueue(
                L"Batch Rename " + std::to_wstring(rows.size()) + L" item(s)",
                [folder, rows = std::move(rows), weakSelf, dispatcher](const blitter::core::ProgressCallback& prog, const blitter::core::CancellationFlag& cancel) {
                    blitter::core::FileOpResult aggregate;
                    blitter::core::FileOpProgress p{0, rows.size(), {}};
                    std::vector<std::pair<std::wstring, std::wstring>> done;
                    for (const auto& r : rows) {
                        if (cancel.isCancelled()) {
                            aggregate.cancelled = true;
                            break;
                        }
                        if (r.changed && !r.hasConflict) {
                            p.currentItem = r.originalName;
                            if (prog) prog(p);
                            const auto res = blitter::core::FileOperations::renameItem(blitter::core::Paths::join(folder, r.originalName), r.proposedName);
                            if (res.ok() && !res.affectedPairs.empty()) {
                                done.push_back(res.affectedPairs.front());
                            } else {
                                aggregate.errors.insert(aggregate.errors.end(), res.errors.begin(), res.errors.end());
                            }
                        }
                        ++p.completedItems;
                        if (prog) prog(p);
                    }
                    if (!done.empty()) {
                        dispatcher.TryEnqueue([weakSelf, done = std::move(done)]() mutable {
                            if (auto s = weakSelf.get()) {
                                s->undoJournal_.record({blitter::model::UndoKind::BatchRename, L"Batch Rename", std::move(done)});
                            }
                        });
                    }
                    return aggregate;
                },
                [weakSelf, dispatcher](const blitter::core::JobSnapshot& snap) {
                    dispatcher.TryEnqueue([weakSelf, snap]() {
                        if (auto s = weakSelf.get()) {
                            s->reloadBothSides();
                            if (!snap.errors.empty()) {
                                s->showInfoDialog(L"Batch Rename", snap.errors.front().message);
                            }
                        }
                    });
                });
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
    const auto side = workspace_.activeSide();
    const auto& st = workspace_.state(side);
    std::vector<std::wstring> selectedFolders;
    for (const auto& name : st.selection) {
        if (auto it = st.visibleIndex.find(name); it != st.visibleIndex.end() && it->second < st.visibleEntries.size() && st.visibleEntries[it->second].isFolder()) {
            selectedFolders.push_back(blitter::core::Paths::join(st.entriesLocation, name));
        }
    }

    bool launched = false;
    if (selectedFolders.size() == 2 && st.selection.size() == 2) {
        launched = blitter::core::DiffTools::launchCompare(selectedFolders[0], selectedFolders[1]);
    } else if (workspace_.splitLayout() == blitter::model::SplitLayoutMode::Dual &&
               workspace_.paneMode(blitter::model::Side::Left) == blitter::model::PaneMode::Files &&
               workspace_.paneMode(blitter::model::Side::Right) == blitter::model::PaneMode::Files) {
        launched = blitter::core::DiffTools::launchCompare(
            workspace_.state(blitter::model::Side::Left).entriesLocation,
            workspace_.state(blitter::model::Side::Right).entriesLocation);
    } else {
        showInfoDialog(L"Compare Folders", L"Open two Files panes side by side, or select two folders.");
        return;
    }
    if (!launched) {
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
    auto entry = undoJournal_.popLast();
    if (!entry.has_value()) return;
    auto dispatcher = DispatcherQueue();
    auto weakSelf = get_weak();
    const std::wstring title = entry->title.empty() ? L"Undo" : (L"Undo " + entry->title);
    jobQueue_.enqueue(
        title,
        [entry = std::move(*entry)](const blitter::core::ProgressCallback&, const blitter::core::CancellationFlag&) {
            return blitter::model::UndoJournal::execute(entry);
        },
        [weakSelf, dispatcher](const blitter::core::JobSnapshot& snap) {
            dispatcher.TryEnqueue([weakSelf, snap]() {
                if (auto strong = weakSelf.get()) {
                    strong->reloadBothSides();
                    if (!snap.errors.empty()) {
                        strong->showInfoDialog(L"Undo Failed", snap.errors.front().message);
                    }
                }
            });
        });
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


} // namespace winrt::BlitterApp::implementation
