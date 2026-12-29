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


} // namespace winrt::BlitterApp::implementation
