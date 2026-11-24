#include "pch.h"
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
#include <ctime>
#include <cwctype>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <sstream>

using namespace winrt;
using namespace Microsoft::UI::Xaml;
using namespace Microsoft::UI::Xaml::Controls;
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
    if (unit == 0) {
        ss << bytes << L" B";
    } else {
        ss << std::fixed << std::setprecision(1) << value << L" " << kUnits[unit];
    }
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

bool isKeyDown(Windows::System::VirtualKey key) {
    const auto state = Microsoft::UI::Input::InputKeyboardSource::GetKeyStateForCurrentThread(key);
    return (state & Windows::UI::Core::CoreVirtualKeyStates::Down) == Windows::UI::Core::CoreVirtualKeyStates::Down;
}

SolidColorBrush makeBrush(blitter::model::RgbColor c) {
    return SolidColorBrush(Windows::UI::ColorHelper::FromArgb(255, c.r, c.g, c.b));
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

TreeViewNode makeFolderNode(const std::wstring& label, const std::wstring& fullPath) {
    TreeViewNode node;
    TextBlock tb;
    tb.Text(hstring(label));
    tb.Tag(box_value(hstring(fullPath)));
    node.Content(tb);
    node.HasUnrealizedChildren(true);
    return node;
}

std::wstring extractNodePath(TreeViewNode const& node) {
    if (!node) return {};
    if (auto tb = node.Content().try_as<TextBlock>()) {
        if (auto tag = tb.Tag()) {
            return unbox_value_or<hstring>(tag, L"").c_str();
        }
    }
    return {};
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
        if (esc) {
            out.push_back(c);
            esc = false;
        } else if (c == '\\') {
            esc = true;
        } else if (c == '"') {
            break;
        } else {
            out.push_back(c);
        }
    }
    return out;
}

} // namespace

MainWindow::MainWindow()
    : workspace_(blitter::core::Paths::userHomeDir(), blitter::core::Paths::userHomeDir()) {
    InitializeComponent();

    Title(L"Blitter " BLITTER_VERSION_WSTR);
    if (auto appWindow = AppWindow()) {
        appWindow.Resize({1440, 860});
    }

    auto settings = blitter::model::Settings::loadFromFile(blitter::core::Paths::defaultSettingsPath());
    workspace_.setSettings(std::move(settings));
    workspace_.onChange = [this]() { render(); };

    auto dispatcher = DispatcherQueue();
    auto weakSelf = get_weak();
    jobQueue_.onChange = [weakSelf, dispatcher]() {
        dispatcher.TryEnqueue([weakSelf]() {
            if (auto strong = weakSelf.get()) {
                strong->renderJobsStrip();
            }
        });
    };

    applyTheme();
    populateTreeRoots(LeftTreeView());
    populateTreeRoots(RightTreeView());

    loadSideAsync(blitter::model::Side::Left, workspace_.state(blitter::model::Side::Left).location);
    loadSideAsync(blitter::model::Side::Right, workspace_.state(blitter::model::Side::Right).location);
    startAutomationServer();
    render();
}

MainWindow::~MainWindow() {
    automationServer_.stop();
    leftWatcher_.stop();
    rightWatcher_.stop();
    if (leftCancel_) leftCancel_->cancel();
    if (rightCancel_) rightCancel_->cancel();
    if (searchCancel_) searchCancel_->cancel();
}

void MainWindow::applyTheme() {
    const bool sysDark = (RootGrid().ActualTheme() == ElementTheme::Dark);
    resolvedTheme_ = blitter::model::ThemeCatalog::resolve(workspace_.settings().theme, sysDark);
    if (!resolvedTheme_.isSystem) {
        RootGrid().RequestedTheme(resolvedTheme_.isDark ? ElementTheme::Dark : ElementTheme::Light);
        RootGrid().Background(makeBrush(resolvedTheme_.background));
    } else {
        RootGrid().RequestedTheme(ElementTheme::Default);
        RootGrid().Background(nullptr);
    }
    leftRenderedVersion_ = 0;
    rightRenderedVersion_ = 0;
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
            gitStatus = blitter::git::GitRepository::queryFolderStatus(folderPath, cancelFlag.get());
        }
        if (cancelFlag->isCancelled()) return;

        dispatcher.TryEnqueue([weakSelf, side, folderPath, outcome = std::move(outcome), freeSpace = std::move(freeSpace), gitStatus = std::move(gitStatus)]() mutable {
            if (auto strong = weakSelf.get()) {
                if (side == blitter::model::Side::Left) {
                    strong->leftGit_ = std::move(gitStatus);
                    strong->leftRenderedVersion_ = 0;
                } else {
                    strong->rightGit_ = std::move(gitStatus);
                    strong->rightRenderedVersion_ = 0;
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
    UndoMenuItem().Text(hstring(undoJournal_.undoTitle() + L" (Ctrl+Z)"));
    UndoToolbarButton().IsEnabled(canUndo);

    const bool leftActive = (workspace_.activeSide() == blitter::model::Side::Left);
    ActiveSideLabel().Text(leftActive ? L"Source: Left \u2192 Dest: Right" : L"Source: Right \u2192 Dest: Left");

    auto accent = Application::Current().Resources().Lookup(box_value(L"AccentFillColorDefaultBrush")).try_as<Brush>();
    auto transparent = SolidColorBrush(Windows::UI::Colors::Transparent());
    LeftActiveBar().Background(leftActive && accent ? accent : transparent);
    RightActiveBar().Background(!leftActive && accent ? accent : transparent);

    renderSide(blitter::model::Side::Left);
    renderSide(blitter::model::Side::Right);
    renderJobsStrip();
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

        auto textBrush = makeBrush(resolvedTheme_.text);
        auto folderBrush = makeBrush(resolvedTheme_.folder);
        auto execBrush = makeBrush(resolvedTheme_.executable);
        auto symlinkBrush = makeBrush(resolvedTheme_.symlink);
        auto gitCleanBrush = makeBrush(resolvedTheme_.gitClean);
        auto gitModBrush = makeBrush(resolvedTheme_.gitModified);
        auto gitAbBrush = makeBrush(resolvedTheme_.gitAheadBehind);

        for (const auto& listed : st.visibleEntries) {
            const bool isFolder = listed.isFolder();
            const std::wstring glyph = isFolder ? L"\uE8B7" : (listed.entry.kind == blitter::core::EntryKind::Symlink ? L"\uE71B" : L"\uE8A5");

            std::wstring sizeStr;
            if (isFolder) {
                const auto szIt = folderSizes.find(blitter::core::Paths::join(st.entriesLocation, listed.entry.name));
                if (szIt != folderSizes.end()) {
                    sizeStr = formatBytes(szIt->second);
                }
            } else {
                sizeStr = formatBytes(listed.entry.size);
            }

            std::wstring gitCol;
            Brush nameBrush = isFolder ? folderBrush : (listed.entry.kind == blitter::core::EntryKind::Symlink ? symlinkBrush : (listed.entry.isExecutable() ? execBrush : textBrush));

            if (gitInfo.isWorkingCopy) {
                const auto gitIt = gitInfo.entryStates.find(lowerStr(listed.entry.name));
                if (gitIt != gitInfo.entryStates.end()) {
                    gitCol = gitIt->second.columnText();
                    if (gitIt->second.state == blitter::git::WorkingCopyState::Modified) {
                        nameBrush = gitModBrush;
                    } else if (gitIt->second.state == blitter::git::WorkingCopyState::AheadBehind) {
                        nameBrush = gitAbBrush;
                    }
                } else {
                    gitCol = L"Unchanged";
                    nameBrush = gitCleanBrush;
                }
            }

            items.Append(make<FileEntryViewModel>(
                hstring(listed.entry.name),
                hstring(glyph),
                hstring(sizeStr),
                hstring(formatTimestamp(listed.entry.modifiedEpochSeconds)),
                hstring(listed.kindDescription),
                hstring(gitCol),
                nameBrush,
                isFolder,
                st.highlighted.contains(listed.entry.name),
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
        if (gitInfo.isWorkingCopy && !gitInfo.branch.empty()) {
            ss << L"  |  git: " << gitInfo.branch;
            if (gitInfo.ahead > 0 || gitInfo.behind > 0) {
                ss << L" (\u2191" << gitInfo.ahead << L" \u2193" << gitInfo.behind << L")";
            }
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
            if (!j.currentItem.empty()) summary += L" — " + j.currentItem;
        } else if (j.state == blitter::core::JobState::Waiting) {
            ++waiting;
        }
    }
    if (waiting > 0) {
        summary += L"  (+" + std::to_wstring(waiting) + L" waiting)";
    }
    JobsStripText().Text(hstring(summary));
}

std::vector<std::wstring> MainWindow::selectedFullPaths(blitter::model::Side side) const {
    const auto& st = workspace_.state(side);
    std::vector<std::wstring> paths;
    for (const auto& name : st.selection) {
        paths.push_back(blitter::core::Paths::join(st.entriesLocation, name));
    }
    return paths;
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
// File Operations, Jobs, Undo, Find, Compare
// ---------------------------------------------------------------------------

void MainWindow::OnNewFolderClick(Windows::Foundation::IInspectable const&, RoutedEventArgs const&) {
    const auto side = workspace_.activeSide();
    const auto folder = workspace_.state(side).entriesLocation;

    TextBox nameBox;
    nameBox.Text(L"New Folder");
    nameBox.SelectAll();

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
            const auto name = std::wstring(nameBox.Text().c_str());
            const auto res = blitter::core::FileOperations::createFolder(folder, name);
            if (res.ok()) {
                strong->undoJournal_.record({blitter::model::UndoKind::NewFolder, L"New Folder", res.affectedPairs});
                strong->reloadBothSides();
            }
        }
    });
}

void MainWindow::OnRenameClick(Windows::Foundation::IInspectable const&, RoutedEventArgs const&) {
    const auto side = workspace_.activeSide();
    const auto& st = workspace_.state(side);
    if (st.selection.size() != 1) return;
    const auto oldName = *st.selection.begin();
    const auto fullPath = blitter::core::Paths::join(st.entriesLocation, oldName);

    TextBox nameBox;
    nameBox.Text(hstring(oldName));
    const auto dot = oldName.find_last_of(L'.');
    nameBox.Select(0, static_cast<int32_t>((dot != std::wstring::npos && dot > 0) ? dot : oldName.size()));

    ContentDialog dlg;
    dlg.XamlRoot(RootGrid().XamlRoot());
    dlg.Title(box_value(L"Rename"));
    dlg.Content(nameBox);
    dlg.PrimaryButtonText(L"Rename");
    dlg.CloseButtonText(L"Cancel");
    dlg.DefaultButton(ContentDialogButton::Primary);

    auto weakSelf = get_weak();
    dlg.ShowAsync().Completed([weakSelf, fullPath, nameBox](auto const& op, auto const&) {
        if (op.GetResults() != ContentDialogResult::Primary) return;
        if (auto strong = weakSelf.get()) {
            const auto res = blitter::core::FileOperations::renameItem(fullPath, nameBox.Text().c_str());
            if (res.ok()) {
                strong->undoJournal_.record({blitter::model::UndoKind::Rename, L"Rename", res.affectedPairs});
                strong->reloadBothSides();
            }
        }
    });
}

void MainWindow::OnBatchRenameClick(Windows::Foundation::IInspectable const&, RoutedEventArgs const&) {
    const auto side = workspace_.activeSide();
    const auto& st = workspace_.state(side);
    if (st.selection.empty()) return;

    std::vector<std::wstring> names(st.selection.begin(), st.selection.end());
    const auto folder = st.entriesLocation;

    StackPanel panel;
    panel.Spacing(8);
    TextBox findBox; findBox.Header(box_value(L"Find"));
    TextBox replBox; replBox.Header(box_value(L"Replace with"));
    TextBox prefixBox; prefixBox.Header(box_value(L"Prefix"));
    TextBox suffixBox; suffixBox.Header(box_value(L"Suffix"));
    CheckBox regexCheck; regexCheck.Content(box_value(L"Use regular expression"));
    TextBlock previewText;
    previewText.FontFamily(FontFamily(L"Consolas"));
    previewText.TextWrapping(TextWrapping::Wrap);

    auto updatePreview = [names, findBox, replBox, prefixBox, suffixBox, regexCheck, previewText]() {
        blitter::model::BatchRenameRule rule;
        rule.findText = findBox.Text().c_str();
        rule.replaceText = replBox.Text().c_str();
        rule.prefix = prefixBox.Text().c_str();
        rule.suffix = suffixBox.Text().c_str();
        rule.useRegex = regexCheck.IsChecked().Value();
        const auto rows = blitter::model::BatchRename::preview(names, rule);
        std::wostringstream ss;
        const std::size_t limit = std::min<std::size_t>(rows.size(), 8);
        for (std::size_t i = 0; i < limit; ++i) {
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

    panel.Children().Append(findBox);
    panel.Children().Append(replBox);
    panel.Children().Append(prefixBox);
    panel.Children().Append(suffixBox);
    panel.Children().Append(regexCheck);
    panel.Children().Append(previewText);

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
            rule.findText = findBox.Text().c_str();
            rule.replaceText = replBox.Text().c_str();
            rule.prefix = prefixBox.Text().c_str();
            rule.suffix = suffixBox.Text().c_str();
            rule.useRegex = regexCheck.IsChecked().Value();
            const auto rows = blitter::model::BatchRename::preview(names, rule);
            std::vector<std::pair<std::wstring, std::wstring>> done;
            for (const auto& r : rows) {
                if (r.changed && !r.hasConflict) {
                    const auto res = blitter::core::FileOperations::renameItem(
                        blitter::core::Paths::join(folder, r.originalName), r.proposedName);
                    if (res.ok() && !res.affectedPairs.empty()) {
                        done.push_back(res.affectedPairs.front());
                    }
                }
            }
            if (!done.empty()) {
                strong->undoJournal_.record({blitter::model::UndoKind::BatchRename, L"Batch Rename", std::move(done)});
                strong->reloadBothSides();
            }
        }
    });
}

void MainWindow::OnCopyToOtherSideClick(Windows::Foundation::IInspectable const&, RoutedEventArgs const&) {
    const auto side = workspace_.activeSide();
    const auto sources = selectedFullPaths(side);
    if (sources.empty()) return;
    const auto dest = workspace_.state(blitter::model::opposite(side)).entriesLocation;

    auto dispatcher = DispatcherQueue();
    auto weakSelf = get_weak();
    jobQueue_.enqueue(
        L"Copy " + std::to_wstring(sources.size()) + L" item(s)",
        [sources, dest, weakSelf, dispatcher](const blitter::core::ProgressCallback& prog, const blitter::core::CancellationFlag& cancel) {
            auto res = blitter::core::FileOperations::copyItems(sources, dest, prog, &cancel);
            if (!res.affectedPairs.empty()) {
                auto pairs = res.affectedPairs;
                dispatcher.TryEnqueue([weakSelf, pairs = std::move(pairs)]() mutable {
                    if (auto strong = weakSelf.get()) {
                        strong->undoJournal_.record({blitter::model::UndoKind::Copy, L"Copy", std::move(pairs)});
                    }
                });
            }
            return res;
        },
        [weakSelf, dispatcher](const blitter::core::JobSnapshot&) {
            dispatcher.TryEnqueue([weakSelf]() {
                if (auto strong = weakSelf.get()) strong->reloadBothSides();
            });
        });
}

void MainWindow::OnMoveToOtherSideClick(Windows::Foundation::IInspectable const&, RoutedEventArgs const&) {
    const auto side = workspace_.activeSide();
    const auto sources = selectedFullPaths(side);
    if (sources.empty()) return;
    const auto dest = workspace_.state(blitter::model::opposite(side)).entriesLocation;

    auto dispatcher = DispatcherQueue();
    auto weakSelf = get_weak();
    jobQueue_.enqueue(
        L"Move " + std::to_wstring(sources.size()) + L" item(s)",
        [sources, dest, weakSelf, dispatcher](const blitter::core::ProgressCallback& prog, const blitter::core::CancellationFlag& cancel) {
            auto res = blitter::core::FileOperations::moveItems(sources, dest, prog, &cancel);
            if (!res.affectedPairs.empty()) {
                auto pairs = res.affectedPairs;
                dispatcher.TryEnqueue([weakSelf, pairs = std::move(pairs)]() mutable {
                    if (auto strong = weakSelf.get()) {
                        strong->undoJournal_.record({blitter::model::UndoKind::Move, L"Move", std::move(pairs)});
                    }
                });
            }
            return res;
        },
        [weakSelf, dispatcher](const blitter::core::JobSnapshot&) {
            dispatcher.TryEnqueue([weakSelf]() {
                if (auto strong = weakSelf.get()) strong->reloadBothSides();
            });
        });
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
                if (cancel.isCancelled()) {
                    res.cancelled = true;
                    break;
                }
                p.currentItem = blitter::core::Paths::fileName(f);
                prog(p);
                const auto bytes = blitter::core::FileOperations::calculateFolderSize(f, &cancel);
                dispatcher.TryEnqueue([weakSelf, side, f, bytes]() {
                    if (auto strong = weakSelf.get()) {
                        auto& map = (side == blitter::model::Side::Left) ? strong->leftFolderSizes_ : strong->rightFolderSizes_;
                        map[f] = bytes;
                        if (side == blitter::model::Side::Left) strong->leftRenderedVersion_ = 0;
                        else strong->rightRenderedVersion_ = 0;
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
    if (leftSel.size() == 2) {
        blitter::core::DiffTools::launchCompare(leftSel[0], leftSel[1]);
    } else if (leftSel.size() == 1 && rightSel.size() == 1) {
        blitter::core::DiffTools::launchCompare(leftSel[0], rightSel[0]);
    }
}

void MainWindow::OnCompareFoldersClick(Windows::Foundation::IInspectable const&, RoutedEventArgs const&) {
    blitter::core::DiffTools::launchCompare(
        workspace_.state(blitter::model::Side::Left).entriesLocation,
        workspace_.state(blitter::model::Side::Right).entriesLocation);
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
            dispatcher.TryEnqueue([weakSelf]() {
                if (auto strong = weakSelf.get()) strong->reloadBothSides();
            });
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
                dispatcher.TryEnqueue([weakSelf]() {
                    if (auto strong = weakSelf.get()) strong->reloadBothSides();
                });
            });
    };

    if (!workspace_.settings().files.confirmDelete) {
        runDelete();
        return;
    }

    ContentDialog dlg;
    dlg.XamlRoot(RootGrid().XamlRoot());
    dlg.Title(box_value(L"Delete Immediately"));
    dlg.Content(box_value(hstring(L"Permanently delete " + std::to_wstring(targets.size()) + L" item(s)? This cannot be undone.")));
    dlg.PrimaryButtonText(L"Delete");
    dlg.CloseButtonText(L"Cancel");

    dlg.ShowAsync().Completed([runDelete](auto const& op, auto const&) {
        if (op.GetResults() == ContentDialogResult::Primary) {
            runDelete();
        }
    });
}

void MainWindow::OnUndoClick(Windows::Foundation::IInspectable const&, RoutedEventArgs const&) {
    if (!undoJournal_.canUndo()) return;
    undoJournal_.undoLast();
    reloadBothSides();
}

void MainWindow::OnCopyPathClick(Windows::Foundation::IInspectable const&, RoutedEventArgs const&) {
    const auto side = workspace_.activeSide();
    const auto paths = selectedFullPaths(side);
    if (paths.empty()) {
        copyTextToClipboard(workspace_.state(side).entriesLocation);
        return;
    }
    std::wstring joined;
    for (std::size_t i = 0; i < paths.size(); ++i) {
        if (i > 0) joined += L"\r\n";
        joined += paths[i];
    }
    copyTextToClipboard(joined);
}

void MainWindow::OnCopyNameClick(Windows::Foundation::IInspectable const&, RoutedEventArgs const&) {
    const auto& sel = workspace_.state(workspace_.activeSide()).selection;
    if (sel.empty()) return;
    std::wstring joined;
    bool first = true;
    for (const auto& name : sel) {
        if (!first) joined += L"\r\n";
        first = false;
        joined += name;
    }
    copyTextToClipboard(joined);
}

void MainWindow::OnSelectPatternClick(Windows::Foundation::IInspectable const&, RoutedEventArgs const&) {
    TextBox patBox;
    patBox.PlaceholderText(L"e.g. *.cpp or IMG_*");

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
            auto matched = blitter::model::CompareAndSelect::matchByPattern(
                strong->workspace_.state(side).visibleEntries, patBox.Text().c_str());
            strong->workspace_.setSelection(side, std::move(matched));
        }
    });
}

void MainWindow::OnSelectDifferencesClick(Windows::Foundation::IInspectable const&, RoutedEventArgs const&) {
    auto [leftDiff, rightDiff] = blitter::model::CompareAndSelect::selectDifferences(
        workspace_.state(blitter::model::Side::Left),
        workspace_.state(blitter::model::Side::Right));
    workspace_.setSelection(blitter::model::Side::Left, std::move(leftDiff));
    workspace_.setSelection(blitter::model::Side::Right, std::move(rightDiff));
}

void MainWindow::OnToggleFindClick(Windows::Foundation::IInspectable const&, RoutedEventArgs const&) {
    const bool show = (FindPanel().Visibility() == Visibility::Collapsed);
    FindPanel().Visibility(show ? Visibility::Visible : Visibility::Collapsed);
    if (show) {
        FindNameBox().Focus(FocusState::Programmatic);
    } else if (searchCancel_) {
        searchCancel_->cancel();
    }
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
                for (const auto& hit : result.hits) {
                    strong->FindResultsList().Items().Append(box_value(hstring(hit.relativePath)));
                }
                strong->FindStatusText().Text(hstring(std::to_wstring(result.hits.size()) + L" match(es)"));
            }
        });
    }).detach();
}

void MainWindow::OnFindResultDoubleTapped(Windows::Foundation::IInspectable const&, DoubleTappedRoutedEventArgs const&) {
    if (auto selected = FindResultsList().SelectedItem()) {
        const std::wstring rel = unbox_value_or<hstring>(selected, L"").c_str();
        if (rel.empty()) return;
        const auto full = blitter::core::Paths::join(searchRootFolder_, rel);
        const auto folder = blitter::core::Paths::parent(full);
        const auto side = workspace_.activeSide();
        const auto dest = workspace_.navigate(side, folder);
        loadSideAsync(side, dest);
    }
}

void MainWindow::OnThemeSelectedClick(Windows::Foundation::IInspectable const& sender, RoutedEventArgs const&) {
    if (auto item = sender.try_as<MenuFlyoutItem>()) {
        const std::wstring scheme = unbox_value_or<hstring>(item.Tag(), L"system").c_str();
        auto s = workspace_.settings();
        s.theme.light = scheme;
        s.theme.dark = scheme;
        workspace_.setSettings(std::move(s));
        applyTheme();
    }
}

void MainWindow::OnShowJobsClick(Windows::Foundation::IInspectable const&, RoutedEventArgs const&) {
    std::wostringstream ss;
    const auto snaps = jobQueue_.snapshots();
    if (snaps.empty()) {
        ss << L"No jobs recorded.";
    } else {
        for (const auto& j : snaps) {
            const wchar_t* stStr =
                j.state == blitter::core::JobState::Running ? L"Running" :
                j.state == blitter::core::JobState::Waiting ? L"Waiting" :
                j.state == blitter::core::JobState::Finished ? L"Finished" :
                j.state == blitter::core::JobState::Cancelled ? L"Cancelled" : L"Failed";
            ss << L"#" << j.id << L" [" << stStr << L"] " << j.title
               << L" (" << j.completedItems << L"/" << j.totalItems << L")\n";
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

void MainWindow::OnCancelJobsClick(Windows::Foundation::IInspectable const&, RoutedEventArgs const&) {
    jobQueue_.cancelAll();
}

// ---------------------------------------------------------------------------
// Git Suite Dialogs (Log, Commit, Sync, Clone, Clean)
// ---------------------------------------------------------------------------

void MainWindow::OnGitLogClick(Windows::Foundation::IInspectable const&, RoutedEventArgs const&) {
    const auto folder = workspace_.state(workspace_.activeSide()).entriesLocation;
    const auto rootOpt = blitter::git::GitRepository::findRepoRoot(folder);
    if (!rootOpt.has_value()) return;
    const auto repoRoot = *rootOpt;
    const auto commits = blitter::git::GitRepository::loadLog(repoRoot, {}, 100);

    StackPanel panel;
    panel.Spacing(8);
    panel.MinWidth(600);

    TextBox filterBox;
    filterBox.PlaceholderText(L"Filter commits by message, author, or hash...");
    ListView list;
    list.Height(240);
    TextBlock detail;
    detail.FontFamily(FontFamily(L"Consolas"));
    detail.TextWrapping(TextWrapping::Wrap);

    auto populate = [commits, list](const std::wstring& query) {
        list.Items().Clear();
        const auto q = lowerStr(query);
        for (const auto& c : commits) {
            const auto line = c.shortHash + L"  " + c.date + L"  " + c.author + L"  " + c.subject;
            if (q.empty() || lowerStr(line).find(q) != std::wstring::npos) {
                list.Items().Append(box_value(hstring(line)));
            }
        }
    };
    filterBox.TextChanged([populate, filterBox](auto&&, auto&&) { populate(filterBox.Text().c_str()); });
    list.SelectionChanged([commits, list, detail, repoRoot](auto&&, auto&&) {
        const auto idx = list.SelectedIndex();
        if (idx >= 0 && static_cast<std::size_t>(idx) < commits.size()) {
            const auto& c = commits[static_cast<std::size_t>(idx)];
            const auto files = blitter::git::GitRepository::loadCommitFiles(repoRoot, c.hash);
            std::wostringstream ss;
            ss << c.hash << L"\n" << c.subject << L"\n\nChanged files (" << files.size() << L"):\n";
            for (std::size_t i = 0; i < std::min<std::size_t>(files.size(), 12); ++i) {
                ss << L"  " << files[i].statusCode << L"  " << files[i].relativePath << L"\n";
            }
            detail.Text(hstring(ss.str()));
        }
    });
    populate(L"");

    panel.Children().Append(filterBox);
    panel.Children().Append(list);
    panel.Children().Append(detail);

    ContentDialog dlg;
    dlg.XamlRoot(RootGrid().XamlRoot());
    dlg.Title(box_value(hstring(L"Git Log — " + repoRoot)));
    dlg.Content(panel);
    dlg.CloseButtonText(L"Close");
    dlg.ShowAsync();
}

void MainWindow::OnGitCommitClick(Windows::Foundation::IInspectable const&, RoutedEventArgs const&) {
    const auto folder = workspace_.state(workspace_.activeSide()).entriesLocation;
    const auto rootOpt = blitter::git::GitRepository::findRepoRoot(folder);
    if (!rootOpt.has_value()) return;
    const auto repoRoot = *rootOpt;
    const auto changes = blitter::git::GitRepository::loadWorkingChanges(repoRoot);

    StackPanel panel;
    panel.Spacing(8);
    panel.MinWidth(520);

    TextBox msgBox;
    msgBox.Header(box_value(L"Commit message"));
    msgBox.AcceptsReturn(true);
    msgBox.Height(80);
    panel.Children().Append(msgBox);

    auto checkboxes = std::make_shared<std::vector<std::pair<std::wstring, CheckBox>>>();
    StackPanel filesPanel;
    for (const auto& ch : changes) {
        CheckBox cb;
        cb.Content(box_value(hstring(ch.statusCode + L"  " + ch.relativePath)));
        cb.IsChecked(ch.checked);
        checkboxes->emplace_back(ch.relativePath, cb);
        filesPanel.Children().Append(cb);
    }
    ScrollViewer scroll;
    scroll.MaxHeight(220);
    scroll.Content(filesPanel);
    panel.Children().Append(scroll);

    ContentDialog dlg;
    dlg.XamlRoot(RootGrid().XamlRoot());
    dlg.Title(box_value(L"Git Commit"));
    dlg.Content(panel);
    dlg.PrimaryButtonText(L"Commit");
    dlg.SecondaryButtonText(L"Commit & Push");
    dlg.CloseButtonText(L"Cancel");

    auto weakSelf = get_weak();
    dlg.ShowAsync().Completed([weakSelf, repoRoot, msgBox, checkboxes](auto const& op, auto const&) {
        const auto res = op.GetResults();
        if (res != ContentDialogResult::Primary && res != ContentDialogResult::Secondary) return;
        const bool pushAfter = (res == ContentDialogResult::Secondary);
        std::vector<std::wstring> selected;
        for (const auto& [path, cb] : *checkboxes) {
            if (cb.IsChecked().Value()) selected.push_back(path);
        }
        const std::wstring message = msgBox.Text().c_str();
        if (message.empty() || selected.empty()) return;

        blitter::git::GitRepository::commitSelected(repoRoot, selected, message, pushAfter);
        if (auto strong = weakSelf.get()) strong->reloadBothSides();
    });
}

void MainWindow::OnGitSyncClick(Windows::Foundation::IInspectable const&, RoutedEventArgs const&) {
    const auto folder = workspace_.state(workspace_.activeSide()).entriesLocation;
    const auto status = blitter::git::GitRepository::queryFolderStatus(folder);
    if (!status.isWorkingCopy) return;

    StackPanel panel;
    panel.Spacing(8);
    panel.MinWidth(480);

    TextBlock info;
    info.Text(hstring(L"Branch: " + status.branch + L"\nUpstream: " +
                      (status.upstream.empty() ? L"(none)" : status.upstream) +
                      L"\nAhead: " + std::to_wstring(status.ahead) + L"  Behind: " + std::to_wstring(status.behind)));
    TextBlock output;
    output.FontFamily(FontFamily(L"Consolas"));
    output.TextWrapping(TextWrapping::Wrap);

    StackPanel buttons;
    buttons.Orientation(Orientation::Horizontal);
    buttons.Spacing(6);

    auto runAction = [repoRoot = status.repoRoot, output](blitter::git::GitSyncAction act) {
        const auto res = blitter::git::GitRepository::runSync(repoRoot, act);
        output.Text(hstring(utf8ToWide(res.stdoutUtf8 + "\n" + res.stderrUtf8)));
    };

    Button fetchBtn; fetchBtn.Content(box_value(L"Fetch"));
    fetchBtn.Click([runAction](auto&&, auto&&) { runAction(blitter::git::GitSyncAction::Fetch); });
    Button pullBtn; pullBtn.Content(box_value(L"Pull (rebase)"));
    pullBtn.Click([runAction](auto&&, auto&&) { runAction(blitter::git::GitSyncAction::PullRebase); });
    Button pushBtn; pushBtn.Content(box_value(L"Push"));
    pushBtn.Click([runAction](auto&&, auto&&) { runAction(blitter::git::GitSyncAction::Push); });

    buttons.Children().Append(fetchBtn);
    buttons.Children().Append(pullBtn);
    buttons.Children().Append(pushBtn);
    if (status.rebaseInProgress) {
        Button abortBtn; abortBtn.Content(box_value(L"Abort Rebase"));
        abortBtn.Click([runAction](auto&&, auto&&) { runAction(blitter::git::GitSyncAction::AbortRebase); });
        buttons.Children().Append(abortBtn);
    }

    panel.Children().Append(info);
    panel.Children().Append(buttons);
    panel.Children().Append(output);

    ContentDialog dlg;
    dlg.XamlRoot(RootGrid().XamlRoot());
    dlg.Title(box_value(L"Git Sync"));
    dlg.Content(panel);
    dlg.CloseButtonText(L"Close");
    dlg.ShowAsync();
}

void MainWindow::OnGitCloneClick(Windows::Foundation::IInspectable const&, RoutedEventArgs const&) {
    const auto side = workspace_.activeSide();
    const auto parentDir = workspace_.state(side).entriesLocation;

    StackPanel panel;
    panel.Spacing(8);
    TextBox urlBox; urlBox.Header(box_value(L"Repository URL"));
    TextBox nameBox; nameBox.Header(box_value(L"Folder name"));
    urlBox.TextChanged([urlBox, nameBox](auto&&, auto&&) {
        nameBox.Text(hstring(blitter::git::GitRepository::deriveFolderName(urlBox.Text().c_str())));
    });
    panel.Children().Append(urlBox);
    panel.Children().Append(nameBox);

    ContentDialog dlg;
    dlg.XamlRoot(RootGrid().XamlRoot());
    dlg.Title(box_value(L"Git Clone"));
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
                    blitter::core::FileOpResult out;
                    out.cancelled = res.cancelled;
                    if (!res.ok() && !res.cancelled) {
                        out.errors.push_back({url, utf8ToWide(res.stderrUtf8)});
                    }
                    return out;
                },
                [weakSelf, dispatcher](const blitter::core::JobSnapshot&) {
                    dispatcher.TryEnqueue([weakSelf]() {
                        if (auto strong = weakSelf.get()) strong->reloadBothSides();
                    });
                });
        }
    });
}

void MainWindow::OnGitCleanClick(Windows::Foundation::IInspectable const&, RoutedEventArgs const&) {
    const auto folder = workspace_.state(workspace_.activeSide()).entriesLocation;
    const auto rootOpt = blitter::git::GitRepository::findRepoRoot(folder);
    if (!rootOpt.has_value()) return;
    const auto repoRoot = *rootOpt;

    StackPanel panel;
    panel.Spacing(8);
    panel.MinWidth(500);
    CheckBox dirsCheck; dirsCheck.Content(box_value(L"Untracked folders too (-d)")); dirsCheck.IsChecked(true);
    CheckBox ignoredCheck; ignoredCheck.Content(box_value(L"Ignored files too (-x)")); ignoredCheck.IsChecked(false);
    TextBlock listText; listText.FontFamily(FontFamily(L"Consolas")); listText.TextWrapping(TextWrapping::Wrap);

    auto itemsPtr = std::make_shared<std::vector<std::wstring>>();
    auto refreshPreview = [repoRoot, folder, dirsCheck, ignoredCheck, listText, itemsPtr]() {
        *itemsPtr = blitter::git::GitRepository::previewClean(
            repoRoot, folder, dirsCheck.IsChecked().Value(), ignoredCheck.IsChecked().Value());
        std::wostringstream ss;
        ss << itemsPtr->size() << L" item(s) would be removed:\n";
        for (std::size_t i = 0; i < std::min<std::size_t>(itemsPtr->size(), 15); ++i) {
            ss << L"  " << (*itemsPtr)[i] << L"\n";
        }
        listText.Text(hstring(ss.str()));
    };
    dirsCheck.Click([refreshPreview](auto&&, auto&&) { refreshPreview(); });
    ignoredCheck.Click([refreshPreview](auto&&, auto&&) { refreshPreview(); });
    refreshPreview();

    panel.Children().Append(dirsCheck);
    panel.Children().Append(ignoredCheck);
    panel.Children().Append(listText);

    ContentDialog dlg;
    dlg.XamlRoot(RootGrid().XamlRoot());
    dlg.Title(box_value(L"Git Clean"));
    dlg.Content(panel);
    dlg.PrimaryButtonText(L"Move to Recycle Bin");
    dlg.SecondaryButtonText(L"Delete for Good");
    dlg.CloseButtonText(L"Cancel");

    auto weakSelf = get_weak();
    dlg.ShowAsync().Completed([weakSelf, itemsPtr](auto const& op, auto const&) {
        const auto res = op.GetResults();
        if (res != ContentDialogResult::Primary && res != ContentDialogResult::Secondary) return;
        blitter::git::GitRepository::executeClean(*itemsPtr, res == ContentDialogResult::Primary);
        if (auto strong = weakSelf.get()) strong->reloadBothSides();
    });
}

// ---------------------------------------------------------------------------
// External Tools & Automation Server
// ---------------------------------------------------------------------------

void MainWindow::OnOpenTerminalClick(Windows::Foundation::IInspectable const&, RoutedEventArgs const&) {
    const auto folder = workspace_.state(workspace_.activeSide()).entriesLocation;
    const auto args = L"-d \"" + folder + L"\"";
    const auto rc = reinterpret_cast<std::intptr_t>(ShellExecuteW(nullptr, L"open", L"wt.exe", args.c_str(), folder.c_str(), SW_SHOWNORMAL));
    if (rc <= 32) {
        ShellExecuteW(nullptr, L"open", L"pwsh.exe", nullptr, folder.c_str(), SW_SHOWNORMAL);
    }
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
        out << "# Blitter settings\n[files]\ngit_colors = true\n\n[theme]\nlight = \"system\"\ndark = \"system\"\n";
    }
    ShellExecuteW(nullptr, L"open", path.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

void MainWindow::startAutomationServer() {
    automationServer_.start([this](const std::string& line) {
        return handleAutomationRequest(line);
    });
}

std::string MainWindow::handleAutomationRequest(const std::string& requestLine) {
    const auto method = extractJsonStringField(requestLine, "method");
    if (method == "hello") {
        return R"({"jsonrpc":"2.0","id":1,"result":{"app":"Blitter","protocol":1,"platform":"windows","version":")" BLITTER_VERSION_STR R"("}})";
    }

    auto dispatcher = DispatcherQueue();
    if (method == "state") {
        std::string resultJson;
        HANDLE done = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        dispatcher.TryEnqueue([this, &resultJson, done]() {
            const std::string active = (workspace_.activeSide() == blitter::model::Side::Left) ? "left" : "right";
            const auto& l = workspace_.state(blitter::model::Side::Left);
            const auto& r = workspace_.state(blitter::model::Side::Right);
            std::ostringstream ss;
            ss << R"({"jsonrpc":"2.0","id":1,"result":{"activeSide":")" << active
               << R"(","showsHiddenFiles":)" << (workspace_.showsHiddenFiles() ? "true" : "false")
               << R"(,"sides":{"left":{"location":")" << jsonEscape(wideToUtf8(l.location))
               << R"(","items":)" << l.visibleEntries.size()
               << R"(},"right":{"location":")" << jsonEscape(wideToUtf8(r.location))
               << R"(","items":)" << r.visibleEntries.size() << R"(}}}})";
            resultJson = ss.str();
            SetEvent(done);
        });
        WaitForSingleObject(done, 3000);
        CloseHandle(done);
        return resultJson;
    }

    if (method == "navigate") {
        const auto sideStr = extractJsonStringField(requestLine, "side");
        const auto pathStr = extractJsonStringField(requestLine, "path");
        dispatcher.TryEnqueue([this, sideStr, pathStr]() {
            auto side = workspace_.activeSide();
            if (sideStr == "left") side = blitter::model::Side::Left;
            else if (sideStr == "right") side = blitter::model::Side::Right;
            const auto dest = workspace_.navigate(side, utf8ToWide(pathStr));
            loadSideAsync(side, dest);
        });
        return R"({"jsonrpc":"2.0","id":1,"result":{"ok":true}})";
    }

    if (method == "activate") {
        const auto sideStr = extractJsonStringField(requestLine, "side");
        dispatcher.TryEnqueue([this, sideStr]() {
            if (sideStr == "left") workspace_.activate(blitter::model::Side::Left);
            else if (sideStr == "right") workspace_.activate(blitter::model::Side::Right);
        });
        return R"({"jsonrpc":"2.0","id":1,"result":{"activeSide":")" + jsonEscape(sideStr) + R"("}})";
    }

    return R"({"jsonrpc":"2.0","id":1,"error":{"code":-32601,"message":"Method not found"}})";
}

// ---------------------------------------------------------------------------
// Standard Navigation, Keyboard, & Side Handlers
// ---------------------------------------------------------------------------

void MainWindow::OnToggleHiddenClick(Windows::Foundation::IInspectable const&, RoutedEventArgs const&) {
    workspace_.toggleHiddenFiles();
}

void MainWindow::OnRefreshClick(Windows::Foundation::IInspectable const&, RoutedEventArgs const&) {
    reloadBothSides();
}

void MainWindow::OnSwitchSideClick(Windows::Foundation::IInspectable const&, RoutedEventArgs const&) {
    workspace_.toggleActiveSide();
}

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

void MainWindow::OnRootPreviewKeyDown(Windows::Foundation::IInspectable const&, KeyRoutedEventArgs const& e) {
    const bool ctrl = isKeyDown(Windows::System::VirtualKey::Control);
    const bool alt = isKeyDown(Windows::System::VirtualKey::Menu);
    const bool shift = isKeyDown(Windows::System::VirtualKey::Shift);
    const auto side = workspace_.activeSide();

    if (e.Key() == Windows::System::VirtualKey::Tab && !ctrl && !alt) {
        workspace_.toggleActiveSide();
        e.Handled(true);
    } else if (e.Key() == Windows::System::VirtualKey::F2 && !ctrl && !alt) {
        if (shift) OnBatchRenameClick(nullptr, nullptr);
        else OnRenameClick(nullptr, nullptr);
        e.Handled(true);
    } else if (e.Key() == Windows::System::VirtualKey::F5 && !ctrl && !alt) {
        OnCopyToOtherSideClick(nullptr, nullptr);
        e.Handled(true);
    } else if (e.Key() == Windows::System::VirtualKey::F6 && !ctrl && !alt) {
        OnMoveToOtherSideClick(nullptr, nullptr);
        e.Handled(true);
    } else if (e.Key() == Windows::System::VirtualKey::Delete && !ctrl && !alt) {
        if (shift) OnDeleteImmediatelyClick(nullptr, nullptr);
        else OnTrashClick(nullptr, nullptr);
        e.Handled(true);
    } else if (ctrl && shift && e.Key() == Windows::System::VirtualKey::N) {
        OnNewFolderClick(nullptr, nullptr);
        e.Handled(true);
    } else if (ctrl && e.Key() == Windows::System::VirtualKey::Z) {
        OnUndoClick(nullptr, nullptr);
        e.Handled(true);
    } else if (ctrl && e.Key() == Windows::System::VirtualKey::F) {
        OnToggleFindClick(nullptr, nullptr);
        e.Handled(true);
    } else if (ctrl && e.Key() == Windows::System::VirtualKey::H) {
        workspace_.toggleHiddenFiles();
        e.Handled(true);
    } else if (ctrl && e.Key() == Windows::System::VirtualKey::R) {
        reloadBothSides();
        e.Handled(true);
    } else if (alt && e.Key() == Windows::System::VirtualKey::Left) {
        if (auto dest = workspace_.goBack(side)) loadSideAsync(side, *dest);
        e.Handled(true);
    } else if (alt && e.Key() == Windows::System::VirtualKey::Right) {
        if (auto dest = workspace_.goForward(side)) loadSideAsync(side, *dest);
        e.Handled(true);
    } else if (alt && e.Key() == Windows::System::VirtualKey::Up) {
        if (auto dest = workspace_.goUp(side)) loadSideAsync(side, *dest);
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
        if (auto vm = item.try_as<BlitterApp::FileEntryViewModel>()) names.insert(vm.Name().c_str());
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
        if (auto vm = item.try_as<BlitterApp::FileEntryViewModel>()) names.insert(vm.Name().c_str());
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
    if (!node || !node.HasUnrealizedChildren()) return;
    node.HasUnrealizedChildren(false);
    const auto folderPath = extractNodePath(node);
    if (folderPath.empty()) return;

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
