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
        ed->openFile(filePath, /*asPreview=*/false, /*focusEditor=*/true);
        if (oneBasedLine > 0) {
            ed->gotoLine(oneBasedLine);
        } else {
            ed->focusActiveEditor();
        }
    }
    saveWindowState();
}

void MainWindow::setEditorFollowSelection(bool enabled, bool persist) {
    editorFollowSelection_ = enabled;
    EditorFollowSelectionMenuItem().IsChecked(enabled);
    if (edFollowSelItem_) edFollowSelItem_.IsChecked(enabled);
    if (leftEditor_) leftEditor_->setFollowSelectionChecked(enabled);
    if (rightEditor_) rightEditor_->setFollowSelectionChecked(enabled);

    auto s = workspace_.settings();
    if (s.editor.followSelection != enabled) {
        s.editor.followSelection = enabled;
        workspace_.setSettings(std::move(s));
    }

    if (!enabled) {
        if (followPreviewTimer_) followPreviewTimer_.Stop();
        if (followPreviewGen_) followPreviewGen_->fetch_add(1, std::memory_order_relaxed);
    } else if (workspace_.splitLayout() == blitter::model::SplitLayoutMode::Dual) {
        if (workspace_.paneMode(blitter::model::Side::Left) == blitter::model::PaneMode::Files &&
            workspace_.paneMode(blitter::model::Side::Right) == blitter::model::PaneMode::Editor) {
            scheduleEditorFollowPreview(blitter::model::Side::Left);
        } else if (workspace_.paneMode(blitter::model::Side::Right) == blitter::model::PaneMode::Files &&
                   workspace_.paneMode(blitter::model::Side::Left) == blitter::model::PaneMode::Editor) {
            scheduleEditorFollowPreview(blitter::model::Side::Right);
        }
    }

    if (persist) saveWindowState();
}

void MainWindow::OnToggleEditorFollowSelectionClick(Windows::Foundation::IInspectable const&, RoutedEventArgs const&) {
    setEditorFollowSelection(EditorFollowSelectionMenuItem().IsChecked());
}

void MainWindow::scheduleEditorFollowPreview(blitter::model::Side sourceSide) {
    if (!editorFollowSelection_) return;
    if (workspace_.splitLayout() != blitter::model::SplitLayoutMode::Dual) return;
    const auto targetSide = blitter::model::opposite(sourceSide);
    if (workspace_.paneMode(sourceSide) != blitter::model::PaneMode::Files) return;
    if (workspace_.paneMode(targetSide) != blitter::model::PaneMode::Editor) return;

    const auto& st = workspace_.state(sourceSide);
    if (st.selection.size() != 1) return;

    const std::wstring& selectedName = *st.selection.begin();
    const blitter::core::DirectoryEntry* entry = nullptr;
    if (auto it = st.visibleIndex.find(selectedName); it != st.visibleIndex.end() && it->second < st.visibleEntries.size()) {
        entry = &st.visibleEntries[it->second].entry;
    } else {
        for (const auto& e : st.allEntries) {
            if (e.name == selectedName) {
                entry = &e;
                break;
            }
        }
    }
    if (!entry) return;
    if (entry->kind != blitter::core::EntryKind::File) return;
    if (entry->isDataless) return; // Never trigger cloud hydration on selection change

    pendingPreviewPath_ = blitter::core::Paths::join(st.location, entry->name);
    pendingPreviewTargetSide_ = targetSide;
    if (followPreviewTimer_) {
        followPreviewTimer_.Stop();
        followPreviewTimer_.Start();
    }
}

void MainWindow::executeEditorFollowPreview() {
    if (!editorFollowSelection_) return;
    if (workspace_.splitLayout() != blitter::model::SplitLayoutMode::Dual) return;
    const auto targetSide = pendingPreviewTargetSide_;
    const auto sourceSide = blitter::model::opposite(targetSide);
    if (workspace_.paneMode(sourceSide) != blitter::model::PaneMode::Files) return;
    if (workspace_.paneMode(targetSide) != blitter::model::PaneMode::Editor) return;

    const std::wstring path = pendingPreviewPath_;
    if (path.empty()) return;

    const std::uint64_t gen = followPreviewGen_->fetch_add(1, std::memory_order_relaxed) + 1;
    auto genPtr = followPreviewGen_;
    auto dispatcher = DispatcherQueue();
    auto weakSelf = get_weak();

    // Sniff first 4 KB off the UI thread to skip binary files without blocking
    std::thread([path, targetSide, gen, genPtr, dispatcher, weakSelf]() {
        bool isBinary = false;
        bool readable = true;
        {
            std::ifstream f(path, std::ios::binary);
            if (!f.is_open()) {
                readable = false;
            } else {
                unsigned char buf[4096];
                f.read(reinterpret_cast<char*>(buf), sizeof(buf));
                const auto n = static_cast<std::size_t>(f.gcount());
                const bool hasUtf16Bom = (n >= 2 && ((buf[0] == 0xFF && buf[1] == 0xFE) || (buf[0] == 0xFE && buf[1] == 0xFF)));
                if (!hasUtf16Bom) {
                    for (std::size_t i = 0; i < n; ++i) {
                        if (buf[i] == 0x00) {
                            isBinary = true;
                            break;
                        }
                    }
                }
            }
        }
        if (genPtr->load(std::memory_order_relaxed) != gen) return;

        dispatcher.TryEnqueue([weakSelf, path, targetSide, gen, genPtr, isBinary, readable]() {
            if (genPtr->load(std::memory_order_relaxed) != gen) return;
            auto strong = weakSelf.get();
            if (!strong || !strong->editorFollowSelection_) return;
            if (strong->workspace_.splitLayout() != blitter::model::SplitLayoutMode::Dual) return;
            if (strong->workspace_.paneMode(targetSide) != blitter::model::PaneMode::Editor) return;
            auto* ed = strong->editorForSide(targetSide);
            if (!ed) return;
            if (!readable) return;
            if (isBinary) {
                ed->setStatusHint(L"Skipped binary file: " + blitter::core::Paths::fileName(path) + L" (press F4 to open)");
                return;
            }
            ed->openFile(path, /*asPreview=*/true, /*focusEditor=*/false);
        });
    }).detach();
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

        // 8. Editor tabs, preview tab reuse/promote & single-pane toggle
        const std::size_t beforeTabs = rightEditor_->tabCount();
        rightEditor_->newDocument();
        check(rightEditor_->tabCount() == beforeTabs + 1, "editor_new_tab");
        const auto prevFile1 = std::filesystem::temp_directory_path() / L"blitter-selftest-prev1.txt";
        const auto prevFile2 = std::filesystem::temp_directory_path() / L"blitter-selftest-prev2.txt";
        {
            std::ofstream f1(prevFile1, std::ios::binary | std::ios::trunc);
            f1 << "preview one\n";
            std::ofstream f2(prevFile2, std::ios::binary | std::ios::trunc);
            f2 << "preview two\n";
        }
        const std::size_t tabsBeforePreview = rightEditor_->tabCount();
        rightEditor_->openFile(prevFile1.wstring(), /*asPreview=*/true, /*focusEditor=*/false);
        const std::size_t tabsAfterPrev1 = rightEditor_->tabCount();
        check(rightEditor_->isTabPreview(rightEditor_->activeTabIndex()), "editor_preview_tab_flag");
        rightEditor_->openFile(prevFile2.wstring(), /*asPreview=*/true, /*focusEditor=*/false);
        check(rightEditor_->tabCount() == tabsAfterPrev1 && tabsAfterPrev1 <= tabsBeforePreview + 1, "editor_preview_tab_reused");
        rightEditor_->promoteTab(rightEditor_->activeTabIndex());
        check(!rightEditor_->isTabPreview(rightEditor_->activeTabIndex()), "editor_preview_tab_promoted");
        {
            std::error_code ec;
            std::filesystem::remove(prevFile1, ec);
            std::filesystem::remove(prevFile2, ec);
        }
        workspace_.toggleSinglePane();
        check(workspace_.splitLayout() == blitter::model::SplitLayoutMode::SingleRight, "single_pane_toggle");
        workspace_.toggleSinglePane();
        check(workspace_.splitLayout() == blitter::model::SplitLayoutMode::Dual, "dual_pane_restore");

        // Closing the last editor tab switches the pane back to Files mode
        while (rightEditor_->tabCount() > 1) {
            if (auto t = rightEditor_->activeTab(); t && t->editor) {
                t->editor->Call().SetSavePoint();
                t->isDirty = false;
            }
            rightEditor_->closeActiveTab();
        }
        if (auto t = rightEditor_->activeTab(); t && t->editor) {
            t->editor->Call().SetSavePoint();
            t->isDirty = false;
        }
        rightEditor_->closeActiveTab();
        check(workspace_.paneMode(blitter::model::Side::Right) == blitter::model::PaneMode::Files, "close_last_tab_returns_to_files_mode");
    }

    // 9. Async openFileInEditor on Left side (simulates "Edit in This Pane")
    const auto tempFile = std::filesystem::temp_directory_path() / L"blitter-selftest-sample.cpp";
    {
        std::ofstream tf(tempFile, std::ios::binary | std::ios::trunc);
        tf << "// selftest sample\nint main() { return 0; }\n";
    }
    openFileInEditor(blitter::model::Side::Left, tempFile.wstring());

    auto logPtr = std::make_shared<std::ostringstream>(std::move(log));
    auto failuresPtr = std::make_shared<int>(failures);
    auto ticks = std::make_shared<int>(0);
    auto timer = DispatcherQueue().CreateTimer();
    timer.Interval(std::chrono::milliseconds(50));
    auto weakSelf = get_weak();
    timer.Tick([weakSelf, timer, logPtr, failuresPtr, ticks, tempFile](auto&&, auto&&) {
        auto strong = weakSelf.get();
        if (!strong) { timer.Stop(); return; }
        ++(*ticks);
        auto tab = strong->leftEditor_ ? strong->leftEditor_->activeTab() : nullptr;
        const bool done = (!tab || !tab->isLoading || *ticks >= 60);
        if (!done) return;
        timer.Stop();

        auto checkLate = [&](bool cond, const char* name) {
            if (cond) {
                (*logPtr) << "PASS: " << name << "\n";
            } else {
                ++(*failuresPtr);
                (*logPtr) << "FAIL: " << name << "\n";
            }
        };
        checkLate(tab && !tab->isLoading && tab->editor && tab->editor->Call().Length() > 0, "async_open_file_in_this_pane");
        std::error_code ec;
        std::filesystem::remove(tempFile, ec);

        const auto logPath = std::filesystem::temp_directory_path() / L"blitter-selftest.log";
        std::ofstream out(logPath, std::ios::trunc);
        out << logPtr->str() << (*failuresPtr == 0 ? "BLITTER SELFTEST PASS\n" : "BLITTER SELFTEST FAIL\n");
        out.close();

        App::selfTestExitCode() = (*failuresPtr == 0 ? 0 : 1);
        strong->DispatcherQueue().TryEnqueue([weakSelf]() {
            if (auto s = weakSelf.get()) s->Close();
        });
    });
    timer.Start();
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
    const auto side = workspace_.activeSide();
    workspace_.togglePaneMode(side);
    if (workspace_.paneMode(side) == blitter::model::PaneMode::Editor) {
        scheduleEditorFollowPreview(blitter::model::opposite(side));
    }
    saveWindowState();
}
void MainWindow::OnLeftTogglePaneModeClick(Windows::Foundation::IInspectable const&, RoutedEventArgs const&) {
    workspace_.activate(blitter::model::Side::Left);
    workspace_.togglePaneMode(blitter::model::Side::Left);
    if (workspace_.paneMode(blitter::model::Side::Left) == blitter::model::PaneMode::Editor) {
        scheduleEditorFollowPreview(blitter::model::Side::Right);
    }
    saveWindowState();
}
void MainWindow::OnRightTogglePaneModeClick(Windows::Foundation::IInspectable const&, RoutedEventArgs const&) {
    workspace_.activate(blitter::model::Side::Right);
    workspace_.togglePaneMode(blitter::model::Side::Right);
    if (workspace_.paneMode(blitter::model::Side::Right) == blitter::model::PaneMode::Editor) {
        scheduleEditorFollowPreview(blitter::model::Side::Left);
    }
    saveWindowState();
}
void MainWindow::OnCenterSplitterDoubleTapped(Windows::Foundation::IInspectable const&, DoubleTappedRoutedEventArgs const&) {
    workspace_.resetSplitRatio();
    saveWindowState();
}

void MainWindow::showGoToLineDialog() {
    auto* ed = activeOrPreferredEditor();
    if (!ed) return;
    int currentLine = 1;
    int totalLines = 1;
    if (auto tab = ed->activeTab(); tab && tab->editor) {
        auto& sci = tab->editor->Call();
        currentLine = static_cast<int>(sci.LineFromPosition(sci.CurrentPos()) + 1);
        totalLines = std::max(1, static_cast<int>(sci.LineCount()));
    }

    TextBox lineBox;
    lineBox.Header(box_value(hstring(std::format(L"Line number (1 – {}):", totalLines))));
    lineBox.Text(hstring(std::to_wstring(currentLine)));
    lineBox.SelectAll();

    ContentDialog dlg;
    dlg.XamlRoot(RootGrid().XamlRoot());
    dlg.Title(box_value(L"Go to Line"));
    dlg.Content(lineBox);
    dlg.PrimaryButtonText(L"Go");
    dlg.CloseButtonText(L"Cancel");
    dlg.DefaultButton(ContentDialogButton::Primary);

    auto weakSelf = get_weak();
    dlg.ShowAsync().Completed([weakSelf, lineBox](auto const& op, auto const& status) {
        if (status != Windows::Foundation::AsyncStatus::Completed) return;
        if (op.GetResults() != ContentDialogResult::Primary) return;
        auto strong = weakSelf.get();
        if (!strong) return;
        try {
            const int target = std::stoi(std::wstring(lineBox.Text().c_str()));
            if (auto* targetEd = strong->activeOrPreferredEditor()) {
                targetEd->gotoLine(target);
            }
        } catch (...) {
        }
    });
}

void MainWindow::buildEditorMenus() {
    auto makeItem = [](const wchar_t* text, const wchar_t* glyph, const wchar_t* accel, std::function<void()> onClick) {
        MenuFlyoutItem item;
        item.Text(text);
        if (glyph && *glyph) {
            FontIcon icon;
            icon.Glyph(glyph);
            item.Icon(icon);
        }
        if (accel && *accel) {
            item.KeyboardAcceleratorTextOverride(accel);
        }
        item.Click([cb = std::move(onClick)](auto&&, auto&&) { if (cb) cb(); });
        return item;
    };

    auto makeToggle = [](const wchar_t* text, const wchar_t* accel, std::function<void(bool)> onClick) {
        ToggleMenuFlyoutItem item;
        item.Text(text);
        if (accel && *accel) {
            item.KeyboardAcceleratorTextOverride(accel);
        }
        item.Click([cb = std::move(onClick)](Windows::Foundation::IInspectable const& sender, auto&&) {
            if (auto t = sender.try_as<ToggleMenuFlyoutItem>(); t && cb) {
                cb(t.IsChecked());
            }
        });
        return item;
    };

    auto withEd = [this](auto fn) {
        if (auto* ed = activeOrPreferredEditor()) fn(*ed);
    };

    // ---- Editor: File ----
    editorFileMenu_ = MenuBarItem();
    editorFileMenu_.Title(L"File");
    editorFileMenu_.AccessKey(L"F");
    {
        auto items = editorFileMenu_.Items();
        items.Append(makeItem(L"New File", L"\uE7C3", L"Ctrl+T", [this, withEd]() { withEd([](auto& e) { e.newDocument(); e.focusActiveEditor(); }); }));
        items.Append(makeItem(L"Open File\u2026", L"\uE8E5", L"Ctrl+O", [this, withEd]() { withEd([](auto& e) { e.openFileDialog(); }); }));
        items.Append(makeItem(L"Revert", L"\uE72C", nullptr, [this, withEd]() { withEd([](auto& e) { e.revertActive(); }); }));
        items.Append(MenuFlyoutSeparator{});
        items.Append(makeItem(L"Save", L"\uE74E", L"Ctrl+S", [this, withEd]() { withEd([](auto& e) { e.saveActive(); }); }));
        items.Append(makeItem(L"Save As\u2026", L"\uE792", L"Ctrl+Shift+S", [this, withEd]() { withEd([](auto& e) { e.saveAsActive(); }); }));
        items.Append(makeItem(L"Save a Copy\u2026", nullptr, nullptr, [this, withEd]() { withEd([](auto& e) { e.saveCopyActive(); }); }));
        items.Append(makeItem(L"Copy File Path", L"\uE71B", nullptr, [this]() {
            if (auto* ed = activeOrPreferredEditor()) {
                const auto path = ed->tabPath(ed->activeTabIndex());
                if (!path.empty()) {
                    Windows::ApplicationModel::DataTransfer::DataPackage dp;
                    dp.SetText(hstring(path));
                    Windows::ApplicationModel::DataTransfer::Clipboard::SetContent(dp);
                }
            }
        }));
        items.Append(MenuFlyoutSeparator{});
        items.Append(makeItem(L"Close Tab", L"\uE711", L"Ctrl+W", [this, withEd]() { withEd([](auto& e) { e.closeActiveTab(); }); }));
        items.Append(makeItem(L"Close Other Tabs", nullptr, nullptr, [this, withEd]() { withEd([](auto& e) { e.closeOtherTabs(e.activeTabIndex()); }); }));
        items.Append(makeItem(L"Close All Tabs", nullptr, nullptr, [this, withEd]() { withEd([](auto& e) { e.closeAllTabs(); }); }));
        items.Append(MenuFlyoutSeparator{});
        items.Append(makeItem(L"New Window", L"\uE78B", nullptr, [this]() { OnNewWindowClick(nullptr, nullptr); }));
        items.Append(makeItem(L"Settings\u2026", L"\uE713", L"Ctrl+,", [this]() { OnSettingsClick(nullptr, nullptr); }));
    }

    // ---- Editor: Edit ----
    editorEditMenu_ = MenuBarItem();
    editorEditMenu_.Title(L"Edit");
    editorEditMenu_.AccessKey(L"E");
    {
        auto items = editorEditMenu_.Items();
        items.Append(makeItem(L"Undo", L"\uE7A7", L"Ctrl+Z", [this, withEd]() { withEd([](auto& e) { e.undo(); }); }));
        items.Append(makeItem(L"Redo", L"\uE7A6", L"Ctrl+Y", [this, withEd]() { withEd([](auto& e) { e.redo(); }); }));
        items.Append(MenuFlyoutSeparator{});
        items.Append(makeItem(L"Cut", L"\uE8C6", L"Ctrl+X", [this, withEd]() { withEd([](auto& e) { e.cut(); }); }));
        items.Append(makeItem(L"Copy", L"\uE8C8", L"Ctrl+C", [this, withEd]() { withEd([](auto& e) { e.copy(); }); }));
        items.Append(makeItem(L"Paste", L"\uE77F", L"Ctrl+V", [this, withEd]() { withEd([](auto& e) { e.paste(); }); }));
        items.Append(makeItem(L"Select All", nullptr, L"Ctrl+A", [this, withEd]() { withEd([](auto& e) { e.selectAll(); }); }));
        items.Append(MenuFlyoutSeparator{});
        items.Append(makeItem(L"Duplicate Line / Selection", nullptr, L"Ctrl+D", [this, withEd]() { withEd([](auto& e) { e.duplicateSelectionOrLine(); }); }));
        items.Append(makeItem(L"Delete Line", nullptr, L"Ctrl+Shift+L", [this, withEd]() { withEd([](auto& e) { e.deleteCurrentLine(); }); }));
        items.Append(makeItem(L"Move Line Up", nullptr, L"Alt+Up", [this, withEd]() { withEd([](auto& e) { e.moveSelectedLines(true); }); }));
        items.Append(makeItem(L"Move Line Down", nullptr, L"Alt+Down", [this, withEd]() { withEd([](auto& e) { e.moveSelectedLines(false); }); }));
        items.Append(makeItem(L"Transpose Line", nullptr, L"Ctrl+Shift+T", [this, withEd]() { withEd([](auto& e) { e.transposeLine(); }); }));
        items.Append(MenuFlyoutSeparator{});
        items.Append(makeItem(L"Block Comment", nullptr, L"Ctrl+Q", [this, withEd]() { withEd([](auto& e) { e.toggleBlockComment(); }); }));
        items.Append(makeItem(L"Stream Comment", nullptr, L"Ctrl+Shift+Q", [this, withEd]() { withEd([](auto& e) { e.toggleStreamComment(); }); }));

        MenuFlyoutSubItem caseSub;
        caseSub.Text(L"Change Case");
        caseSub.Items().Append(makeItem(L"UPPERCASE", nullptr, nullptr, [this, withEd]() { withEd([](auto& e) { e.changeCase(true); }); }));
        caseSub.Items().Append(makeItem(L"lowercase", nullptr, nullptr, [this, withEd]() { withEd([](auto& e) { e.changeCase(false); }); }));
        items.Append(caseSub);

        MenuFlyoutSubItem linesSub;
        linesSub.Text(L"Lines");
        linesSub.Items().Append(makeItem(L"Join Lines", nullptr, nullptr, [this, withEd]() { withEd([](auto& e) { e.joinLines(); }); }));
        linesSub.Items().Append(makeItem(L"Split Lines", nullptr, nullptr, [this, withEd]() { withEd([](auto& e) { e.splitLines(); }); }));
        linesSub.Items().Append(makeItem(L"Reverse Selected Lines", nullptr, nullptr, [this, withEd]() { withEd([](auto& e) { e.reverseSelectedLines(); }); }));
        linesSub.Items().Append(MenuFlyoutSeparator{});
        linesSub.Items().Append(makeItem(L"Strip Trailing Whitespace", nullptr, nullptr, [this, withEd]() { withEd([](auto& e) { e.stripTrailingWhitespace(); }); }));
        items.Append(linesSub);

        MenuFlyoutSubItem foldSub;
        foldSub.Text(L"Folding");
        foldSub.Items().Append(makeItem(L"Toggle Current Fold", nullptr, nullptr, [this, withEd]() { withEd([](auto& e) { e.toggleCurrentFold(); }); }));
        foldSub.Items().Append(makeItem(L"Toggle All Folds", nullptr, nullptr, [this, withEd]() { withEd([](auto& e) { e.toggleAllFolds(); }); }));
        items.Append(foldSub);
    }

    // ---- Editor: Search ----
    editorSearchMenu_ = MenuBarItem();
    editorSearchMenu_.Title(L"Search");
    editorSearchMenu_.AccessKey(L"S");
    {
        auto items = editorSearchMenu_.Items();
        items.Append(makeItem(L"Find\u2026", L"\uE721", L"Ctrl+F", [this]() { showEditorFindWindow(false); }));
        items.Append(makeItem(L"Replace\u2026", L"\uE8AC", L"Ctrl+H", [this]() { showEditorFindWindow(true); }));
        items.Append(makeItem(L"Find Next", nullptr, L"F3", [this, withEd]() { withEd([this](auto& e) { e.findMatch(editorFindState_, true); }); }));
        items.Append(makeItem(L"Find Previous", nullptr, L"Shift+F3", [this, withEd]() { withEd([this](auto& e) { e.findMatch(editorFindState_, false); }); }));
        items.Append(MenuFlyoutSeparator{});
        items.Append(makeItem(L"Find in Files\u2026", L"\uE756", L"F8", [this]() {
            if (OutputPanel().Visibility() != Visibility::Visible) toggleOutputPane();
            OutputSearchBox().Focus(FocusState::Programmatic);
        }));
        items.Append(makeItem(L"Clear Line Filter (Show All)", nullptr, nullptr, [this, withEd]() { withEd([](auto& e) { e.clearLineFilter(); }); }));
        items.Append(MenuFlyoutSeparator{});
        items.Append(makeItem(L"Go to Line\u2026", nullptr, L"Ctrl+G", [this]() { showGoToLineDialog(); }));
        items.Append(makeItem(L"Match Brace", nullptr, L"Ctrl+E", [this, withEd]() { withEd([](auto& e) { e.matchBrace(false); }); }));
        items.Append(makeItem(L"Select to Brace", nullptr, nullptr, [this, withEd]() { withEd([](auto& e) { e.matchBrace(true); }); }));
        items.Append(makeItem(L"Selection Add Next", nullptr, L"Ctrl+Shift+D", [this, withEd]() { withEd([](auto& e) { e.selectionAddNext(); }); }));
        items.Append(MenuFlyoutSeparator{});

        MenuFlyoutSubItem bmSub;
        bmSub.Text(L"Bookmarks");
        bmSub.Items().Append(makeItem(L"Toggle Bookmark", nullptr, L"Ctrl+F2", [this, withEd]() { withEd([](auto& e) { e.toggleBookmark(); }); }));
        bmSub.Items().Append(makeItem(L"Next Bookmark", nullptr, L"F2", [this, withEd]() { withEd([](auto& e) { e.nextBookmark(); }); }));
        bmSub.Items().Append(makeItem(L"Previous Bookmark", nullptr, L"Shift+F2", [this, withEd]() { withEd([](auto& e) { e.prevBookmark(); }); }));
        bmSub.Items().Append(MenuFlyoutSeparator{});
        bmSub.Items().Append(makeItem(L"Clear All Bookmarks", nullptr, nullptr, [this, withEd]() { withEd([](auto& e) { e.clearBookmarks(); }); }));
        items.Append(bmSub);
    }

    // ---- Editor: View ----
    editorViewMenu_ = MenuBarItem();
    editorViewMenu_.Title(L"View");
    editorViewMenu_.AccessKey(L"V");
    {
        auto items = editorViewMenu_.Items();
        edWrapItem_ = makeToggle(L"Word Wrap", L"Alt+Z", [this, withEd](bool) { withEd([](auto& e) { e.toggleWordWrap(); }); });
        edWhitespaceItem_ = makeToggle(L"Show Whitespace", nullptr, [this, withEd](bool) { withEd([](auto& e) { e.toggleShowWhitespace(); }); });
        edEolItem_ = makeToggle(L"Show End of Line", nullptr, [this, withEd](bool) { withEd([](auto& e) { e.toggleShowEol(); }); });
        edLineNumItem_ = makeToggle(L"Line Numbers", nullptr, [this, withEd](bool) { withEd([](auto& e) { e.toggleShowLineNumbers(); }); });
        edIndentGuidesItem_ = makeToggle(L"Indentation Guides", nullptr, [this, withEd](bool) { withEd([](auto& e) { e.toggleShowIndentGuides(); }); });
        edFoldMarginItem_ = makeToggle(L"Fold Margin", nullptr, [this, withEd](bool) { withEd([](auto& e) { e.toggleShowFoldMargin(); }); });
        edLongLineItem_ = makeToggle(L"Long Line Guide (120)", nullptr, [this, withEd](bool) { withEd([](auto& e) { e.toggleShowLongLineGuide(); }); });
        items.Append(edWrapItem_);
        items.Append(edWhitespaceItem_);
        items.Append(edEolItem_);
        items.Append(edLineNumItem_);
        items.Append(edIndentGuidesItem_);
        items.Append(edFoldMarginItem_);
        items.Append(edLongLineItem_);
        items.Append(makeItem(L"Output Pane", L"\uE756", L"F8", [this]() { toggleOutputPane(); }));
        items.Append(MenuFlyoutSeparator{});

        edFollowSelItem_ = makeToggle(L"Follow Selection in Editor", nullptr, [this](bool checked) { setEditorFollowSelection(checked); });
        items.Append(edFollowSelItem_);

        MenuFlyoutSubItem layoutSub;
        layoutSub.Text(L"Layout");
        FontIcon layIcon; layIcon.Glyph(L"\uE8A9"); layoutSub.Icon(layIcon);
        layoutSub.Items().Append(makeItem(L"Dual Pane", nullptr, L"Ctrl+\\", [this]() { OnLayoutDualClick(nullptr, nullptr); }));
        layoutSub.Items().Append(makeItem(L"Single Pane (Active Side)", nullptr, nullptr, [this]() { OnToggleSinglePaneClick(nullptr, nullptr); }));
        layoutSub.Items().Append(MenuFlyoutSeparator{});
        layoutSub.Items().Append(makeItem(L"Reset Split Ratio", nullptr, L"Ctrl+Shift+0", [this]() { OnSplitResetClick(nullptr, nullptr); }));
        layoutSub.Items().Append(makeItem(L"Split 30 / 70", nullptr, nullptr, [this]() { OnSplit3070Click(nullptr, nullptr); }));
        layoutSub.Items().Append(makeItem(L"Split 50 / 50", nullptr, nullptr, [this]() { OnSplit5050Click(nullptr, nullptr); }));
        layoutSub.Items().Append(makeItem(L"Split 70 / 30", nullptr, nullptr, [this]() { OnSplit7030Click(nullptr, nullptr); }));
        layoutSub.Items().Append(MenuFlyoutSeparator{});
        layoutSub.Items().Append(makeItem(L"Switch to Files Mode", nullptr, L"Ctrl+Shift+E", [this]() { OnTogglePaneModeClick(nullptr, nullptr); }));
        items.Append(layoutSub);
        items.Append(MenuFlyoutSeparator{});

        items.Append(makeItem(L"Select Theme\u2026", L"\uE790", nullptr, [this]() { OnSelectThemeClick(nullptr, nullptr); }));
        items.Append(makeItem(L"Zoom In", L"\uE8A3", L"Ctrl++", [this, withEd]() { withEd([](auto& e) { e.adjustZoom(1); }); }));
        items.Append(makeItem(L"Zoom Out", L"\uE71F", L"Ctrl+-", [this, withEd]() { withEd([](auto& e) { e.adjustZoom(-1); }); }));
        items.Append(makeItem(L"Reset Zoom", nullptr, L"Ctrl+0", [this, withEd]() { withEd([](auto& e) { e.resetZoom(); }); }));
    }

    // ---- Editor: Options ----
    editorOptionsMenu_ = MenuBarItem();
    editorOptionsMenu_.Title(L"Options");
    editorOptionsMenu_.AccessKey(L"O");
    {
        auto items = editorOptionsMenu_.Items();
        edReadOnlyItem_ = makeToggle(L"Read-Only", nullptr, [this, withEd](bool checked) { withEd([checked](auto& e) { e.setReadOnly(checked); }); });
        items.Append(edReadOnlyItem_);
        items.Append(MenuFlyoutSeparator{});

        MenuFlyoutSubItem encSub;
        encSub.Text(L"Encoding");
        edEncodingItems_.clear();
        const std::pair<T27::TextEncoding, const wchar_t*> encs[] = {
            {T27::TextEncoding::Utf8, L"UTF-8"},
            {T27::TextEncoding::Utf8Bom, L"UTF-8 with BOM"},
            {T27::TextEncoding::Utf16Le, L"UTF-16 LE"},
            {T27::TextEncoding::Utf16Be, L"UTF-16 BE"},
            {T27::TextEncoding::Ansi, L"ISO-8859-1 / ANSI"},
        };
        for (const auto& [enc, label] : encs) {
            auto item = makeToggle(label, nullptr, [this, withEd, enc](bool) {
                withEd([enc](auto& e) { e.setEncoding(enc); });
                syncEditorMenuStates();
            });
            edEncodingItems_.emplace_back(enc, item);
            encSub.Items().Append(item);
        }
        items.Append(encSub);

        MenuFlyoutSubItem eolSub;
        eolSub.Text(L"Line Endings");
        edEolModeItems_.clear();
        const std::pair<Scintilla::EndOfLine, const wchar_t*> eols[] = {
            {Scintilla::EndOfLine::CrLf, L"CR + LF (Windows)"},
            {Scintilla::EndOfLine::Lf, L"LF (Unix / macOS)"},
            {Scintilla::EndOfLine::Cr, L"CR (Classic Mac)"},
        };
        for (const auto& [eol, label] : eols) {
            auto item = makeToggle(label, nullptr, [this, withEd, eol](bool) {
                withEd([eol](auto& e) { e.setEolMode(eol); });
                syncEditorMenuStates();
            });
            edEolModeItems_.emplace_back(eol, item);
            eolSub.Items().Append(item);
        }
        eolSub.Items().Append(MenuFlyoutSeparator{});
        eolSub.Items().Append(makeItem(L"Convert Line Endings to Active Mode", nullptr, nullptr, [this, withEd]() {
            withEd([](auto& e) { e.convertEols(e.activeEol()); });
        }));
        items.Append(eolSub);

        MenuFlyoutSubItem indentSub;
        indentSub.Text(L"Indentation");
        edUseTabsItem_ = makeToggle(L"Use Tabs (instead of Spaces)", nullptr, [this, withEd](bool checked) {
            withEd([checked](auto& e) { e.setUseTabs(checked); });
            syncEditorMenuStates();
        });
        indentSub.Items().Append(edUseTabsItem_);
        indentSub.Items().Append(MenuFlyoutSeparator{});
        edTabWidthItems_.clear();
        for (int w : {2, 4, 8}) {
            const std::wstring lbl = L"Tab Width: " + std::to_wstring(w);
            auto item = makeToggle(lbl.c_str(), nullptr, [this, withEd, w](bool) {
                withEd([w](auto& e) { e.setTabWidth(w); });
                syncEditorMenuStates();
            });
            edTabWidthItems_.emplace_back(w, item);
            indentSub.Items().Append(item);
        }
        items.Append(indentSub);

        items.Append(MenuFlyoutSeparator{});
        MenuFlyoutSubItem langSub;
        langSub.Text(L"Language");
        edLanguageItems_.clear();
        const std::pair<const char*, const wchar_t*> langs[] = {
            {"null", L"Plain Text"},
            {"cpp", L"C / C++ / C# / JS / TS"},
            {"python", L"Python"},
            {"rust", L"Rust"},
            {"json", L"JSON"},
            {"xml", L"XML / XAML"},
            {"hypertext", L"HTML"},
            {"css", L"CSS"},
            {"markdown", L"Markdown"},
            {"yaml", L"YAML"},
            {"toml", L"TOML"},
            {"powershell", L"PowerShell"},
            {"batch", L"Batch"},
            {"bash", L"Bash / Shell"},
            {"sql", L"SQL"},
            {"cmake", L"CMake"},
            {"makefile", L"Makefile / Justfile"},
            {"lua", L"Lua"},
            {"diff", L"Diff / Patch"},
            {"props", L"INI / Properties"},
        };
        for (const auto& [lexer, label] : langs) {
            std::string lexStr(lexer);
            auto item = makeToggle(label, nullptr, [this, withEd, lexStr](bool) {
                withEd([&lexStr](auto& e) { e.setLanguage(lexStr); });
                syncEditorMenuStates();
            });
            edLanguageItems_.emplace_back(lexStr, item);
            langSub.Items().Append(item);
        }
        items.Append(langSub);
    }
}

void MainWindow::syncEditorMenuStates() {
    auto* ed = activeOrPreferredEditor();
    if (!ed) return;
    if (edWrapItem_) edWrapItem_.IsChecked(ed->isWordWrap());
    if (edWhitespaceItem_) edWhitespaceItem_.IsChecked(ed->isShowWhitespace());
    if (edEolItem_) edEolItem_.IsChecked(ed->isShowEol());
    if (edLineNumItem_) edLineNumItem_.IsChecked(ed->isShowLineNumbers());
    if (edIndentGuidesItem_) edIndentGuidesItem_.IsChecked(ed->isShowIndentGuides());
    if (edFoldMarginItem_) edFoldMarginItem_.IsChecked(ed->isShowFoldMargin());
    if (edLongLineItem_) edLongLineItem_.IsChecked(ed->isShowLongLineGuide());
    if (edFollowSelItem_) edFollowSelItem_.IsChecked(editorFollowSelection_);
    if (edReadOnlyItem_) edReadOnlyItem_.IsChecked(ed->isReadOnly());
    if (edUseTabsItem_) edUseTabsItem_.IsChecked(ed->useTabs());

    const auto enc = ed->activeEncoding();
    for (auto& [k, item] : edEncodingItems_) item.IsChecked(k == enc);
    const auto eol = ed->activeEol();
    for (auto& [k, item] : edEolModeItems_) item.IsChecked(k == eol);
    const int tw = ed->tabWidth();
    for (auto& [k, item] : edTabWidthItems_) item.IsChecked(k == tw);
    const auto lex = ed->activeLexer();
    for (auto& [k, item] : edLanguageItems_) item.IsChecked(k == lex);
}

void MainWindow::syncEditorMenuBar() {
    if (!editorFileMenu_) return;
    const bool wantEditor = (workspace_.paneMode(workspace_.activeSide()) == blitter::model::PaneMode::Editor);
    if (wantEditor) {
        syncEditorMenuStates();
    }
    if (wantEditor == editorMenuActive_) return;
    editorMenuActive_ = wantEditor;

    auto items = MainMenuBar().Items();
    // Remove leading mode-specific menus (4 in Files mode, 5 in Editor mode), keeping Git/Tools/Window/Help intact
    const uint32_t removeCount = wantEditor ? 4u : 5u;
    for (uint32_t i = 0; i < removeCount && items.Size() > 0; ++i) {
        items.RemoveAt(0);
    }

    if (wantEditor) {
        items.InsertAt(0, editorOptionsMenu_);
        items.InsertAt(0, editorViewMenu_);
        items.InsertAt(0, editorSearchMenu_);
        items.InsertAt(0, editorEditMenu_);
        items.InsertAt(0, editorFileMenu_);
    } else {
        items.InsertAt(0, FilesGoMenu());
        items.InsertAt(0, FilesViewMenu());
        items.InsertAt(0, FilesEditMenu());
        items.InsertAt(0, FilesFileMenu());
    }
    updateTitleBarRegions();
}


} // namespace winrt::BlitterApp::implementation
