#pragma once

#include "MainWindow.g.h"
#include "FileEntryViewModel.h"
#include "FolderNodeViewModel.h"

#include "blitter/core/AutomationPipe.hpp"
#include "blitter/core/DirectoryListing.hpp"
#include "blitter/core/FolderWatcher.hpp"
#include "blitter/core/JobQueue.hpp"
#include "blitter/core/StateStore.hpp"
#include "blitter/git/GitRepository.hpp"
#include "blitter/model/Theme.hpp"
#include "blitter/model/UndoJournal.hpp"
#include "blitter/model/Workspace.hpp"
#include "Editor/EditorPaneController.h"
#include "Editor/WorkspaceTools.h"

#include <memory>
#include <unordered_map>

namespace winrt::BlitterApp::implementation {

struct MainWindow : MainWindowT<MainWindow> {
    MainWindow();
    ~MainWindow();
    std::string handleAutomationRequest(const std::string& requestLine, HANDLE stopEvent = nullptr);

    // Menu & Toolbar actions
    void OnNewWindowClick(Windows::Foundation::IInspectable const&, Microsoft::UI::Xaml::RoutedEventArgs const&);
    void OnEjectClick(Windows::Foundation::IInspectable const&, Microsoft::UI::Xaml::RoutedEventArgs const&);
    void OnToggleDragCopiesClick(Windows::Foundation::IInspectable const&, Microsoft::UI::Xaml::RoutedEventArgs const&);
    void OnToggleEditorFollowSelectionClick(Windows::Foundation::IInspectable const&, Microsoft::UI::Xaml::RoutedEventArgs const&);
    void OnToggleHiddenClick(Windows::Foundation::IInspectable const&, Microsoft::UI::Xaml::RoutedEventArgs const&);
    void OnRefreshClick(Windows::Foundation::IInspectable const&, Microsoft::UI::Xaml::RoutedEventArgs const&);
    void OnSwitchSideClick(Windows::Foundation::IInspectable const&, Microsoft::UI::Xaml::RoutedEventArgs const&);
    void OnRevealInExplorerClick(Windows::Foundation::IInspectable const&, Microsoft::UI::Xaml::RoutedEventArgs const&);
    void OnNewFolderClick(Windows::Foundation::IInspectable const&, Microsoft::UI::Xaml::RoutedEventArgs const&);
    void OnRenameClick(Windows::Foundation::IInspectable const&, Microsoft::UI::Xaml::RoutedEventArgs const&);
    void OnBatchRenameClick(Windows::Foundation::IInspectable const&, Microsoft::UI::Xaml::RoutedEventArgs const&);
    void OnCopyToOtherSideClick(Windows::Foundation::IInspectable const&, Microsoft::UI::Xaml::RoutedEventArgs const&);
    void OnMoveToOtherSideClick(Windows::Foundation::IInspectable const&, Microsoft::UI::Xaml::RoutedEventArgs const&);
    void OnFolderSizesClick(Windows::Foundation::IInspectable const&, Microsoft::UI::Xaml::RoutedEventArgs const&);
    void OnCompareFilesClick(Windows::Foundation::IInspectable const&, Microsoft::UI::Xaml::RoutedEventArgs const&);
    void OnCompareFoldersClick(Windows::Foundation::IInspectable const&, Microsoft::UI::Xaml::RoutedEventArgs const&);
    void OnTrashClick(Windows::Foundation::IInspectable const&, Microsoft::UI::Xaml::RoutedEventArgs const&);
    void OnDeleteImmediatelyClick(Windows::Foundation::IInspectable const&, Microsoft::UI::Xaml::RoutedEventArgs const&);
    void OnUndoClick(Windows::Foundation::IInspectable const&, Microsoft::UI::Xaml::RoutedEventArgs const&);
    void OnSelectAllClick(Windows::Foundation::IInspectable const&, Microsoft::UI::Xaml::RoutedEventArgs const&);
    void OnCopyPathClick(Windows::Foundation::IInspectable const&, Microsoft::UI::Xaml::RoutedEventArgs const&);
    void OnCopyNameClick(Windows::Foundation::IInspectable const&, Microsoft::UI::Xaml::RoutedEventArgs const&);
    void OnSelectPatternClick(Windows::Foundation::IInspectable const&, Microsoft::UI::Xaml::RoutedEventArgs const&);
    void OnSelectDifferencesClick(Windows::Foundation::IInspectable const&, Microsoft::UI::Xaml::RoutedEventArgs const&);
    void OnToggleFindClick(Windows::Foundation::IInspectable const&, Microsoft::UI::Xaml::RoutedEventArgs const&);
    void OnRunSearchClick(Windows::Foundation::IInspectable const&, Microsoft::UI::Xaml::RoutedEventArgs const&);
    void OnFindResultDoubleTapped(Windows::Foundation::IInspectable const&, Microsoft::UI::Xaml::Input::DoubleTappedRoutedEventArgs const&);
    void OnShowJobsClick(Windows::Foundation::IInspectable const&, Microsoft::UI::Xaml::RoutedEventArgs const&);
    void OnCancelJobsClick(Windows::Foundation::IInspectable const&, Microsoft::UI::Xaml::RoutedEventArgs const&);
    void OnActiveBackClick(Windows::Foundation::IInspectable const&, Microsoft::UI::Xaml::RoutedEventArgs const&);
    void OnActiveForwardClick(Windows::Foundation::IInspectable const&, Microsoft::UI::Xaml::RoutedEventArgs const&);
    void OnActiveUpClick(Windows::Foundation::IInspectable const&, Microsoft::UI::Xaml::RoutedEventArgs const&);
    void OnOpenRecentClick(Windows::Foundation::IInspectable const&, Microsoft::UI::Xaml::RoutedEventArgs const&);
    void OnGitLogClick(Windows::Foundation::IInspectable const&, Microsoft::UI::Xaml::RoutedEventArgs const&);
    void OnGitCommitClick(Windows::Foundation::IInspectable const&, Microsoft::UI::Xaml::RoutedEventArgs const&);
    void OnGitSyncClick(Windows::Foundation::IInspectable const&, Microsoft::UI::Xaml::RoutedEventArgs const&);
    void OnGitCloneClick(Windows::Foundation::IInspectable const&, Microsoft::UI::Xaml::RoutedEventArgs const&);
    void OnGitCleanClick(Windows::Foundation::IInspectable const&, Microsoft::UI::Xaml::RoutedEventArgs const&);
    void OnOpenTerminalClick(Windows::Foundation::IInspectable const&, Microsoft::UI::Xaml::RoutedEventArgs const&);
    void OnOpenCodeClick(Windows::Foundation::IInspectable const&, Microsoft::UI::Xaml::RoutedEventArgs const&);
    void OnOpenSettingsFileClick(Windows::Foundation::IInspectable const&, Microsoft::UI::Xaml::RoutedEventArgs const&);
    void OnAboutClick(Windows::Foundation::IInspectable const&, Microsoft::UI::Xaml::RoutedEventArgs const&);
    void OnSettingsClick(Windows::Foundation::IInspectable const&, Microsoft::UI::Xaml::RoutedEventArgs const&);
    void OnSelectThemeClick(Windows::Foundation::IInspectable const&, Microsoft::UI::Xaml::RoutedEventArgs const&);
    void OnElevateClick(Windows::Foundation::IInspectable const&, Microsoft::UI::Xaml::RoutedEventArgs const&);
    void OnZoomInClick(Windows::Foundation::IInspectable const&, Microsoft::UI::Xaml::RoutedEventArgs const&);
    void OnZoomOutClick(Windows::Foundation::IInspectable const&, Microsoft::UI::Xaml::RoutedEventArgs const&);
    void OnZoomResetClick(Windows::Foundation::IInspectable const&, Microsoft::UI::Xaml::RoutedEventArgs const&);

    // Tabs, pane modes & split layout
    void OnNewTabClick(Windows::Foundation::IInspectable const&, Microsoft::UI::Xaml::RoutedEventArgs const&);
    void OnCloseTabClick(Windows::Foundation::IInspectable const&, Microsoft::UI::Xaml::RoutedEventArgs const&);
    void OnNextTabClick(Windows::Foundation::IInspectable const&, Microsoft::UI::Xaml::RoutedEventArgs const&);
    void OnPrevTabClick(Windows::Foundation::IInspectable const&, Microsoft::UI::Xaml::RoutedEventArgs const&);
    void OnLeftNewTabClick(Windows::Foundation::IInspectable const&, Microsoft::UI::Xaml::RoutedEventArgs const&);
    void OnRightNewTabClick(Windows::Foundation::IInspectable const&, Microsoft::UI::Xaml::RoutedEventArgs const&);
    void OnLayoutDualClick(Windows::Foundation::IInspectable const&, Microsoft::UI::Xaml::RoutedEventArgs const&);
    void OnToggleSinglePaneClick(Windows::Foundation::IInspectable const&, Microsoft::UI::Xaml::RoutedEventArgs const&);
    void OnLeftToggleSinglePaneClick(Windows::Foundation::IInspectable const&, Microsoft::UI::Xaml::RoutedEventArgs const&);
    void OnRightToggleSinglePaneClick(Windows::Foundation::IInspectable const&, Microsoft::UI::Xaml::RoutedEventArgs const&);
    void OnSplitResetClick(Windows::Foundation::IInspectable const&, Microsoft::UI::Xaml::RoutedEventArgs const&);
    void OnSplit3070Click(Windows::Foundation::IInspectable const&, Microsoft::UI::Xaml::RoutedEventArgs const&);
    void OnSplit5050Click(Windows::Foundation::IInspectable const&, Microsoft::UI::Xaml::RoutedEventArgs const&);
    void OnSplit7030Click(Windows::Foundation::IInspectable const&, Microsoft::UI::Xaml::RoutedEventArgs const&);
    void OnTogglePaneModeClick(Windows::Foundation::IInspectable const&, Microsoft::UI::Xaml::RoutedEventArgs const&);
    void OnLeftTogglePaneModeClick(Windows::Foundation::IInspectable const&, Microsoft::UI::Xaml::RoutedEventArgs const&);
    void OnRightTogglePaneModeClick(Windows::Foundation::IInspectable const&, Microsoft::UI::Xaml::RoutedEventArgs const&);
    void OnCenterSplitterDoubleTapped(Windows::Foundation::IInspectable const&, Microsoft::UI::Xaml::Input::DoubleTappedRoutedEventArgs const&);

    // Dockable Output / Find-in-Files pane handlers
    void OnToggleOutputClick(Windows::Foundation::IInspectable const&, Microsoft::UI::Xaml::RoutedEventArgs const&);
    void OnOutputFindInFilesClick(Windows::Foundation::IInspectable const&, Microsoft::UI::Xaml::RoutedEventArgs const&);
    void OnOutputRunCmdClick(Windows::Foundation::IInspectable const&, Microsoft::UI::Xaml::RoutedEventArgs const&);
    void OnOutputStopClick(Windows::Foundation::IInspectable const&, Microsoft::UI::Xaml::RoutedEventArgs const&);
    void OnOutputClearClick(Windows::Foundation::IInspectable const&, Microsoft::UI::Xaml::RoutedEventArgs const&);
    void OnOutputToggleDockClick(Windows::Foundation::IInspectable const&, Microsoft::UI::Xaml::RoutedEventArgs const&);
    void OnOutputResultDoubleTapped(Windows::Foundation::IInspectable const&, Microsoft::UI::Xaml::Input::DoubleTappedRoutedEventArgs const&);

    // Keyboard, character fast-filter, mouse wheel, splitters & inline rename
    void OnRootPreviewKeyDown(Windows::Foundation::IInspectable const&, Microsoft::UI::Xaml::Input::KeyRoutedEventArgs const&);
    void OnRootCharacterReceived(Microsoft::UI::Xaml::UIElement const&, Microsoft::UI::Xaml::Input::CharacterReceivedRoutedEventArgs const&);
    void OnRootPointerWheelChanged(Windows::Foundation::IInspectable const&, Microsoft::UI::Xaml::Input::PointerRoutedEventArgs const&);
    void OnLeftPanePointerPressed(Windows::Foundation::IInspectable const&, Microsoft::UI::Xaml::Input::PointerRoutedEventArgs const&);
    void OnRightPanePointerPressed(Windows::Foundation::IInspectable const&, Microsoft::UI::Xaml::Input::PointerRoutedEventArgs const&);

    void OnInlineRenameKeyDown(Windows::Foundation::IInspectable const&, Microsoft::UI::Xaml::Input::KeyRoutedEventArgs const&);
    void OnInlineRenameLostFocus(Windows::Foundation::IInspectable const&, Microsoft::UI::Xaml::RoutedEventArgs const&);

    void OnResizeSplitterEntered(Windows::Foundation::IInspectable const&, Microsoft::UI::Xaml::Input::PointerRoutedEventArgs const&);
    void OnResizeSplitterExited(Windows::Foundation::IInspectable const&, Microsoft::UI::Xaml::Input::PointerRoutedEventArgs const&);

    void OnCenterSplitterPressed(Windows::Foundation::IInspectable const&, Microsoft::UI::Xaml::Input::PointerRoutedEventArgs const&);
    void OnCenterSplitterMoved(Windows::Foundation::IInspectable const&, Microsoft::UI::Xaml::Input::PointerRoutedEventArgs const&);
    void OnCenterSplitterReleased(Windows::Foundation::IInspectable const&, Microsoft::UI::Xaml::Input::PointerRoutedEventArgs const&);

    void OnTreeSplitterPressed(Windows::Foundation::IInspectable const&, Microsoft::UI::Xaml::Input::PointerRoutedEventArgs const&);
    void OnTreeSplitterMoved(Windows::Foundation::IInspectable const&, Microsoft::UI::Xaml::Input::PointerRoutedEventArgs const&);
    void OnTreeSplitterReleased(Windows::Foundation::IInspectable const&, Microsoft::UI::Xaml::Input::PointerRoutedEventArgs const&);

    void OnColSplitterPressed(Windows::Foundation::IInspectable const&, Microsoft::UI::Xaml::Input::PointerRoutedEventArgs const&);
    void OnColSplitterMoved(Windows::Foundation::IInspectable const&, Microsoft::UI::Xaml::Input::PointerRoutedEventArgs const&);
    void OnColSplitterReleased(Windows::Foundation::IInspectable const&, Microsoft::UI::Xaml::Input::PointerRoutedEventArgs const&);

    // Context menus
    void OnHeaderContextRequested(Microsoft::UI::Xaml::UIElement const&, Microsoft::UI::Xaml::Input::ContextRequestedEventArgs const&);
    void OnToolbarContextRequested(Microsoft::UI::Xaml::UIElement const&, Microsoft::UI::Xaml::Input::ContextRequestedEventArgs const&);
    void OnLeftListContextRequested(Microsoft::UI::Xaml::UIElement const&, Microsoft::UI::Xaml::Input::ContextRequestedEventArgs const&);
    void OnRightListContextRequested(Microsoft::UI::Xaml::UIElement const&, Microsoft::UI::Xaml::Input::ContextRequestedEventArgs const&);
    void OnLeftTreeContextRequested(Microsoft::UI::Xaml::UIElement const&, Microsoft::UI::Xaml::Input::ContextRequestedEventArgs const&);
    void OnRightTreeContextRequested(Microsoft::UI::Xaml::UIElement const&, Microsoft::UI::Xaml::Input::ContextRequestedEventArgs const&);

    // QuickFilter bar buttons
    void OnLeftToggleFilterModeClick(Windows::Foundation::IInspectable const&, Microsoft::UI::Xaml::RoutedEventArgs const&);
    void OnLeftClearFilterClick(Windows::Foundation::IInspectable const&, Microsoft::UI::Xaml::RoutedEventArgs const&);
    void OnRightToggleFilterModeClick(Windows::Foundation::IInspectable const&, Microsoft::UI::Xaml::RoutedEventArgs const&);
    void OnRightClearFilterClick(Windows::Foundation::IInspectable const&, Microsoft::UI::Xaml::RoutedEventArgs const&);

    // Left side handlers
    void OnLeftBackClick(Windows::Foundation::IInspectable const&, Microsoft::UI::Xaml::RoutedEventArgs const&);
    void OnLeftForwardClick(Windows::Foundation::IInspectable const&, Microsoft::UI::Xaml::RoutedEventArgs const&);
    void OnLeftUpClick(Windows::Foundation::IInspectable const&, Microsoft::UI::Xaml::RoutedEventArgs const&);
    void OnLeftPathSubmitted(Microsoft::UI::Xaml::Controls::ComboBox const&, Microsoft::UI::Xaml::Controls::ComboBoxTextSubmittedEventArgs const&);
    void OnLeftPathSelectionChanged(Windows::Foundation::IInspectable const&, Microsoft::UI::Xaml::Controls::SelectionChangedEventArgs const&);
    void OnLeftBreadcrumbEmptyPressed(Windows::Foundation::IInspectable const&, Microsoft::UI::Xaml::Input::PointerRoutedEventArgs const&);
    void OnLeftPathLostFocus(Windows::Foundation::IInspectable const&, Microsoft::UI::Xaml::RoutedEventArgs const&);
    void OnLeftPathKeyDown(Windows::Foundation::IInspectable const&, Microsoft::UI::Xaml::Input::KeyRoutedEventArgs const&);
    void OnLeftFavoriteToggleClick(Windows::Foundation::IInspectable const&, Microsoft::UI::Xaml::RoutedEventArgs const&);
    void OnLeftPathDropdownClick(Windows::Foundation::IInspectable const&, Microsoft::UI::Xaml::RoutedEventArgs const&);
    void OnLeftTreeItemInvoked(Microsoft::UI::Xaml::Controls::TreeView const&, Microsoft::UI::Xaml::Controls::TreeViewItemInvokedEventArgs const&);
    void OnLeftListDoubleTapped(Windows::Foundation::IInspectable const&, Microsoft::UI::Xaml::Input::DoubleTappedRoutedEventArgs const&);
    void OnLeftSelectionChanged(Windows::Foundation::IInspectable const&, Microsoft::UI::Xaml::Controls::SelectionChangedEventArgs const&);
    void OnLeftSortName(Windows::Foundation::IInspectable const&, Microsoft::UI::Xaml::RoutedEventArgs const&);
    void OnLeftSortSize(Windows::Foundation::IInspectable const&, Microsoft::UI::Xaml::RoutedEventArgs const&);
    void OnLeftSortModified(Windows::Foundation::IInspectable const&, Microsoft::UI::Xaml::RoutedEventArgs const&);
    void OnLeftSortKind(Windows::Foundation::IInspectable const&, Microsoft::UI::Xaml::RoutedEventArgs const&);

    // Right side handlers
    void OnRightBackClick(Windows::Foundation::IInspectable const&, Microsoft::UI::Xaml::RoutedEventArgs const&);
    void OnRightForwardClick(Windows::Foundation::IInspectable const&, Microsoft::UI::Xaml::RoutedEventArgs const&);
    void OnRightUpClick(Windows::Foundation::IInspectable const&, Microsoft::UI::Xaml::RoutedEventArgs const&);
    void OnRightPathSubmitted(Microsoft::UI::Xaml::Controls::ComboBox const&, Microsoft::UI::Xaml::Controls::ComboBoxTextSubmittedEventArgs const&);
    void OnRightPathSelectionChanged(Windows::Foundation::IInspectable const&, Microsoft::UI::Xaml::Controls::SelectionChangedEventArgs const&);
    void OnRightBreadcrumbEmptyPressed(Windows::Foundation::IInspectable const&, Microsoft::UI::Xaml::Input::PointerRoutedEventArgs const&);
    void OnRightPathLostFocus(Windows::Foundation::IInspectable const&, Microsoft::UI::Xaml::RoutedEventArgs const&);
    void OnRightPathKeyDown(Windows::Foundation::IInspectable const&, Microsoft::UI::Xaml::Input::KeyRoutedEventArgs const&);
    void OnRightFavoriteToggleClick(Windows::Foundation::IInspectable const&, Microsoft::UI::Xaml::RoutedEventArgs const&);
    void OnRightPathDropdownClick(Windows::Foundation::IInspectable const&, Microsoft::UI::Xaml::RoutedEventArgs const&);
    void OnRightTreeItemInvoked(Microsoft::UI::Xaml::Controls::TreeView const&, Microsoft::UI::Xaml::Controls::TreeViewItemInvokedEventArgs const&);
    void OnRightListDoubleTapped(Windows::Foundation::IInspectable const&, Microsoft::UI::Xaml::Input::DoubleTappedRoutedEventArgs const&);
    void OnRightSelectionChanged(Windows::Foundation::IInspectable const&, Microsoft::UI::Xaml::Controls::SelectionChangedEventArgs const&);
    void OnRightSortName(Windows::Foundation::IInspectable const&, Microsoft::UI::Xaml::RoutedEventArgs const&);
    void OnRightSortSize(Windows::Foundation::IInspectable const&, Microsoft::UI::Xaml::RoutedEventArgs const&);
    void OnRightSortModified(Windows::Foundation::IInspectable const&, Microsoft::UI::Xaml::RoutedEventArgs const&);
    void OnRightSortKind(Windows::Foundation::IInspectable const&, Microsoft::UI::Xaml::RoutedEventArgs const&);

    void OnTreeExpanding(Microsoft::UI::Xaml::Controls::TreeView const&, Microsoft::UI::Xaml::Controls::TreeViewExpandingEventArgs const&);

    // Drag & Drop handlers
    void OnLeftDragItemsStarting(Windows::Foundation::IInspectable const&, Microsoft::UI::Xaml::Controls::DragItemsStartingEventArgs const&);
    void OnRightDragItemsStarting(Windows::Foundation::IInspectable const&, Microsoft::UI::Xaml::Controls::DragItemsStartingEventArgs const&);
    void OnListDragOver(Windows::Foundation::IInspectable const&, Microsoft::UI::Xaml::DragEventArgs const&);
    void OnLeftListDrop(Windows::Foundation::IInspectable const&, Microsoft::UI::Xaml::DragEventArgs const&);
    void OnRightListDrop(Windows::Foundation::IInspectable const&, Microsoft::UI::Xaml::DragEventArgs const&);

private:
    void setupTitleBar();
    void updateTitleBarRegions();
    void rebuildToolsMenu();
    void startSettingsWatcher();
    void runExternalTool(const blitter::model::ExternalToolConfig& tool);
    void handleDragStart(blitter::model::Side side, Microsoft::UI::Xaml::Controls::DragItemsStartingEventArgs const& args);
    void handleDropOnSide(blitter::model::Side destSide, Microsoft::UI::Xaml::DragEventArgs const& args);
    void enqueueTransfer(const std::vector<std::wstring>& sources, const std::wstring& destFolder, bool copyMode);
    bool askAutomationAllow(const std::wstring& title, const std::wstring& details, HANDLE stopEvent = nullptr);
    void selectThemeScheme(const std::wstring& schemeId);
    void loadSideAsync(blitter::model::Side side, const std::wstring& folderPath);
    void reloadBothSides();
    void populateTreeRoots(Microsoft::UI::Xaml::Controls::TreeView const& tree);
    void syncTreeToPath(blitter::model::Side side, const std::wstring& targetPath);
    bool focusChildWindowIfOpen(const std::wstring& key);
    void registerChildWindow(const std::wstring& key, const std::wstring& label, Microsoft::UI::Xaml::Window const& win);
    void rebuildWindowMenu();
    void updateTaskbarJumpList();
    void updateWindowTitle();
    void applyTheme();
    void applyThemeToChrome();
    void applyPathBoxStyling();
    void renderBreadcrumbs(blitter::model::Side side);
    void enterPathEditMode(blitter::model::Side side);
    void exitPathEditMode(blitter::model::Side side);
    void showPathDropdown(blitter::model::Side side);
    bool isFavoriteFolder(const std::wstring& path) const;
    void toggleFavoriteFolder(const std::wstring& path);
    void setFavoriteFolders(std::vector<std::wstring> folders, bool persist = true);
    void openSettingsWindow(int initialTab = 0);
    void applyColumnWidths();
    void updateSortHeaders(blitter::model::Side side);
    void updateTreeFontRecursive(Windows::Foundation::Collections::IObservableVector<BlitterApp::FolderNodeViewModel> const& nodes);
    void adjustFontSize(double delta);
    void setFontSize(double newSize);
    void setFontFamily(const std::wstring& family);
    void setMonoFontFamily(const std::wstring& family);
    void setRowSpacing(const std::wstring& spacing);
    void applyRowSpacing();
    void chooseFontDialog(bool fixedPitchOnly);
    void saveWindowState();
    void showInfoDialog(const std::wstring& title, const std::wstring& message);
    std::wstring activeGitTargetPath() const;
    void commitInlineRename(BlitterApp::FileEntryViewModel const& vm, bool commit);
    void jumpQuickFilterMatch(blitter::model::Side side, bool forward);
    void showListContextMenu(blitter::model::Side side, Microsoft::UI::Xaml::UIElement const& sender, Microsoft::UI::Xaml::Input::ContextRequestedEventArgs const& args);
    void showTreeContextMenu(blitter::model::Side side, Microsoft::UI::Xaml::UIElement const& sender, Microsoft::UI::Xaml::Input::ContextRequestedEventArgs const& args);
    void openGitLogForPath(const std::wstring& folder);
    void openGitCommitForPath(const std::wstring& folder);
    void openGitSyncForPath(const std::wstring& folder);
    void openGitCleanForPath(const std::wstring& folder);
    void openGitCloneInPath(const std::wstring& folder);
    void render();
    void renderSide(blitter::model::Side side);
    void renderTabBar(blitter::model::Side side);
    void applySplitLayout();
    void activateTabOnSide(blitter::model::Side side, std::size_t index);
    void openNewTabOnSide(blitter::model::Side side, std::optional<std::wstring> path = std::nullopt);
    void closeTabOnSide(blitter::model::Side side, std::size_t index);
    blitter::editor::EditorPaneController* editorForSide(blitter::model::Side side) const noexcept;
    blitter::editor::EditorPaneController* activeOrPreferredEditor() const noexcept;
    void openFileInEditor(blitter::model::Side targetSide, const std::wstring& filePath, int oneBasedLine = 0);
    void setEditorFollowSelection(bool enabled, bool persist = true);
    void scheduleEditorFollowPreview(blitter::model::Side sourceSide);
    void executeEditorFollowPreview();
    void syncEditorsThemeAndFont();
    void buildEditorMenus();
    void syncEditorMenuBar();
    void syncEditorMenuStates();
    void syncFilesActionStates();
    void showGoToLineDialog();
    void showEditorFindWindow(bool isReplace);
    void closeEditorToolWindows() noexcept;
    void toggleOutputPane();
    void runSelfTest();
    void renderJobsStrip();
    void openSelectedOnSide(blitter::model::Side side);
    std::vector<std::wstring> selectedFullPaths(blitter::model::Side side) const;

    HWND hwnd_ = nullptr;
    blitter::model::Workspace workspace_;
    blitter::model::ResolvedTheme resolvedTheme_;
    blitter::core::JobQueue jobQueue_;
    blitter::model::UndoJournal undoJournal_;
    blitter::core::FolderWatcher leftWatcher_;
    blitter::core::FolderWatcher rightWatcher_;
    blitter::core::FolderWatcher settingsWatcher_;

    blitter::git::FolderGitStatus leftGit_;
    blitter::git::FolderGitStatus rightGit_;
    std::unordered_map<std::wstring, std::int64_t> leftFolderSizes_;
    std::unordered_map<std::wstring, std::int64_t> rightFolderSizes_;

    std::shared_ptr<blitter::core::CancellationFlag> leftCancel_;
    std::shared_ptr<blitter::core::CancellationFlag> rightCancel_;
    std::shared_ptr<blitter::core::CancellationFlag> searchCancel_;
    std::wstring searchRootFolder_;

    // Embedded Scintilla editor panes & modeless Find/Replace + Output pane
    std::unique_ptr<blitter::editor::EditorPaneController> leftEditor_;
    std::unique_ptr<blitter::editor::EditorPaneController> rightEditor_;
    blitter::editor::EditorFindState editorFindState_;
    Microsoft::UI::Xaml::Window editorFindWindow_{nullptr};
    bool editorFindWindowIsReplace_ = false;
    std::shared_ptr<std::atomic<bool>> outputCancel_;
    std::wstring outputBaseDir_;
    bool outputDockedRight_ = false;
    bool editorFollowSelection_ = true;
    Microsoft::UI::Dispatching::DispatcherQueueTimer followPreviewTimer_{nullptr};
    std::wstring pendingPreviewPath_;
    blitter::model::Side pendingPreviewTargetSide_ = blitter::model::Side::Right;
    std::shared_ptr<std::atomic<std::uint64_t>> followPreviewGen_ = std::make_shared<std::atomic<std::uint64_t>>(0);

    // Contextual Editor mode MenuBar items
    bool editorMenuActive_ = false;
    Microsoft::UI::Xaml::Controls::MenuBarItem editorFileMenu_{nullptr};
    Microsoft::UI::Xaml::Controls::MenuBarItem editorEditMenu_{nullptr};
    Microsoft::UI::Xaml::Controls::MenuBarItem editorSearchMenu_{nullptr};
    Microsoft::UI::Xaml::Controls::MenuBarItem editorViewMenu_{nullptr};
    Microsoft::UI::Xaml::Controls::MenuBarItem editorOptionsMenu_{nullptr};
    Microsoft::UI::Xaml::Controls::ToggleMenuFlyoutItem edWrapItem_{nullptr};
    Microsoft::UI::Xaml::Controls::ToggleMenuFlyoutItem edWhitespaceItem_{nullptr};
    Microsoft::UI::Xaml::Controls::ToggleMenuFlyoutItem edEolItem_{nullptr};
    Microsoft::UI::Xaml::Controls::ToggleMenuFlyoutItem edLineNumItem_{nullptr};
    Microsoft::UI::Xaml::Controls::ToggleMenuFlyoutItem edIndentGuidesItem_{nullptr};
    Microsoft::UI::Xaml::Controls::ToggleMenuFlyoutItem edFoldMarginItem_{nullptr};
    Microsoft::UI::Xaml::Controls::ToggleMenuFlyoutItem edLongLineItem_{nullptr};
    Microsoft::UI::Xaml::Controls::ToggleMenuFlyoutItem edFollowSelItem_{nullptr};
    Microsoft::UI::Xaml::Controls::ToggleMenuFlyoutItem edReadOnlyItem_{nullptr};
    Microsoft::UI::Xaml::Controls::ToggleMenuFlyoutItem edUseTabsItem_{nullptr};
    std::vector<std::pair<T27::TextEncoding, Microsoft::UI::Xaml::Controls::ToggleMenuFlyoutItem>> edEncodingItems_;
    std::vector<std::pair<Scintilla::EndOfLine, Microsoft::UI::Xaml::Controls::ToggleMenuFlyoutItem>> edEolModeItems_;
    std::vector<std::pair<int, Microsoft::UI::Xaml::Controls::ToggleMenuFlyoutItem>> edTabWidthItems_;
    std::vector<std::pair<std::string, Microsoft::UI::Xaml::Controls::ToggleMenuFlyoutItem>> edLanguageItems_;

    double fontSize_ = 13.0;
    std::wstring fontFamilyName_ = L"Segoe UI";
    std::wstring monoFontFamilyName_ = L"Consolas";
    std::wstring rowSpacing_ = L"medium";
    double colSizeWidth_ = 82.0;
    double colModWidth_ = 128.0;
    double colKindWidth_ = 96.0;
    double colAttrWidth_ = 64.0;
    double colGitWidth_ = 84.0;
    bool showSizeCol_ = true;
    bool showModCol_ = true;
    bool showKindCol_ = true;
    bool showAttrCol_ = false;
    bool showGitCol_ = true;
    bool dragCopies_ = false;
    bool isClosing_ = false;
    blitter::model::Side dragSourceSide_ = blitter::model::Side::Left;
    std::vector<std::wstring> draggedPaths_;

    struct TrackedChildWindow {
        std::wstring key;
        std::wstring label;
        Microsoft::UI::Xaml::Window window{nullptr};
    };
    std::vector<TrackedChildWindow> childWindows_;

    // Inline rename tracking
    BlitterApp::FileEntryViewModel editingVm_{nullptr};
    blitter::model::Side editingSide_ = blitter::model::Side::Left;

    // Splitter drag state
    bool draggingCenter_ = false;
    bool draggingTree_ = false;
    bool draggingLeftTree_ = true;
    double dragStartX_ = 0.0;
    double dragStartWidth_ = 0.0;

    bool draggingCol_ = false;
    std::wstring dragColTag_;

    Windows::Foundation::Collections::IObservableVector<Windows::Foundation::IInspectable> leftItems_{nullptr};
    Windows::Foundation::Collections::IObservableVector<Windows::Foundation::IInspectable> rightItems_{nullptr};
    std::wstring leftRenderedLocation_;
    std::wstring rightRenderedLocation_;
    std::uint64_t leftRenderedVersion_ = 0;
    std::uint64_t rightRenderedVersion_ = 0;
    std::size_t leftRenderedTabIndex_ = 0;
    std::size_t rightRenderedTabIndex_ = 0;
    std::wstring leftTabStripSignature_;
    std::wstring rightTabStripSignature_;
    bool leftForceRefresh_ = false;
    bool rightForceRefresh_ = false;
    bool updatingSelection_ = false;
    bool updatingPathBox_ = false;
    bool hasCustomFavorites_ = false;
    std::wstring leftBreadcrumbSignature_;
    std::wstring rightBreadcrumbSignature_;
};

} // namespace winrt::BlitterApp::implementation

namespace winrt::BlitterApp::factory_implementation {

struct MainWindow : MainWindowT<MainWindow, implementation::MainWindow> {};

} // namespace winrt::BlitterApp::factory_implementation
