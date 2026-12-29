#include "pch.h"
#include "Editor/EditorPaneController.h"
#include "ILoader.h"

#include "blitter/core/Paths.hpp"

#include <commdlg.h>
#include <algorithm>
#include <cmath>
#include <format>
#include <sstream>

#include <winrt/Windows.ApplicationModel.DataTransfer.h>
#include <winrt/Windows.Storage.h>

using namespace winrt;
using namespace Microsoft::UI::Xaml;
using namespace Microsoft::UI::Xaml::Controls;
using namespace Microsoft::UI::Xaml::Controls::Primitives;
using namespace Microsoft::UI::Xaml::Media;

namespace blitter::editor {

namespace {

std::wstring utf8ToWide(std::string_view utf8) {
    if (utf8.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
    if (n <= 0) return {};
    std::wstring out(static_cast<std::size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), out.data(), n);
    return out;
}

} // namespace

std::string UnSlash(std::string_view input) {
    std::string out;
    out.reserve(input.size());
    auto hexVal = [](char c) -> int {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
        if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
        return -1;
    };
    for (std::size_t i = 0; i < input.size(); ++i) {
        if (input[i] == '\\' && i + 1 < input.size()) {
            const char next = input[++i];
            switch (next) {
                case 'n': out.push_back('\n'); break;
                case 'r': out.push_back('\r'); break;
                case 't': out.push_back('\t'); break;
                case 'a': out.push_back('\a'); break;
                case 'b': out.push_back('\b'); break;
                case 'f': out.push_back('\f'); break;
                case 'v': out.push_back('\v'); break;
                case '\\': out.push_back('\\'); break;
                case 'x':
                    if (i + 2 < input.size()) {
                        const int hi = hexVal(input[i + 1]);
                        const int lo = hexVal(input[i + 2]);
                        if (hi >= 0 && lo >= 0) {
                            out.push_back(static_cast<char>((hi << 4) | lo));
                            i += 2;
                            break;
                        }
                    }
                    out.push_back('\\');
                    out.push_back('x');
                    break;
                default:
                    out.push_back('\\');
                    out.push_back(next);
                    break;
            }
        } else {
            out.push_back(input[i]);
        }
    }
    return out;
}

EditorPaneController::EditorPaneController(
    Grid hostGrid,
    Microsoft::UI::Dispatching::DispatcherQueue dispatcher,
    HWND ownerHwnd)
    : hostGrid_(std::move(hostGrid))
    , dispatcher_(std::move(dispatcher))
    , ownerHwnd_(ownerHwnd) {
    buildChrome();
    newDocument();
}

EditorPaneController::~EditorPaneController() {
    shutdown();
}

void EditorPaneController::shutdown() noexcept {
    if (isShutdown_) return;
    isShutdown_ = true;
    if (alive_) alive_->store(false, std::memory_order_release);
    for (auto& tab : tabs_) {
        if (!tab) continue;
        if (tab->cancelLoad) tab->cancelLoad->store(true, std::memory_order_relaxed);
        if (tab->editor) {
            tab->editor->SetNotifyCallback(nullptr);
            tab->editor->Shutdown();
        }
    }
    tabs_.clear();
}

void EditorPaneController::buildChrome() {
    hostGrid_.Children().Clear();
    hostGrid_.RowDefinitions().Clear();

    RowDefinition r0, r1, r2;
    r0.Height(GridLength{0, GridUnitType::Auto});
    r1.Height(GridLength{1, GridUnitType::Star});
    r2.Height(GridLength{0, GridUnitType::Auto});
    hostGrid_.RowDefinitions().Append(r0);
    hostGrid_.RowDefinitions().Append(r1);
    hostGrid_.RowDefinitions().Append(r2);

    auto dividerBrush = Application::Current().Resources().Lookup(box_value(L"DividerStrokeColorDefaultBrush")).try_as<Brush>();

    // Row 0: Compact Editor Action Bar
    Border toolBorder;
    toolBorder.Padding({6, 3, 6, 3});
    toolBorder.BorderThickness({0, 0, 0, 1});
    if (dividerBrush) toolBorder.BorderBrush(dividerBrush);

    StackPanel toolbar;
    toolbar.Orientation(Orientation::Horizontal);
    toolbar.Spacing(4);

    auto makeBtn = [](const wchar_t* glyph, const wchar_t* tip) {
        Button b;
        b.Padding({6, 3, 6, 3});
        b.Background(SolidColorBrush(Windows::UI::Colors::Transparent()));
        b.BorderThickness({0, 0, 0, 0});
        FontIcon icon;
        icon.Glyph(glyph);
        icon.FontSize(12);
        b.Content(icon);
        ToolTipService::SetToolTip(b, box_value(tip));
        return b;
    };

    auto btnNew = makeBtn(L"\uE7C3", L"New File (Ctrl+T)");
    btnNew.Click([this](auto&&, auto&&) { newDocument(); focusActiveEditor(); });
    toolbar.Children().Append(btnNew);

    auto btnOpen = makeBtn(L"\uE8E5", L"Open File… (Ctrl+O)");
    btnOpen.Click([this](auto&&, auto&&) { openFileDialog(); });
    toolbar.Children().Append(btnOpen);

    auto btnSave = makeBtn(L"\uE74E", L"Save (Ctrl+S)");
    btnSave.Click([this](auto&&, auto&&) { saveActive(); });
    toolbar.Children().Append(btnSave);

    auto btnFind = makeBtn(L"\uE721", L"Find (Ctrl+F)");
    btnFind.Click([this](auto&&, auto&&) { if (onRequestFind) onRequestFind(); });
    toolbar.Children().Append(btnFind);

    auto btnReplace = makeBtn(L"\uE8AC", L"Replace (Ctrl+H)");
    btnReplace.Click([this](auto&&, auto&&) { if (onRequestReplace) onRequestReplace(); });
    toolbar.Children().Append(btnReplace);

    wrapButton_ = ToggleButton();
    wrapButton_.Padding({6, 3, 6, 3});
    wrapButton_.Background(SolidColorBrush(Windows::UI::Colors::Transparent()));
    wrapButton_.BorderThickness({0, 0, 0, 0});
    FontIcon wrapIcon;
    wrapIcon.Glyph(L"\uE751");
    wrapIcon.FontSize(12);
    wrapButton_.Content(wrapIcon);
    ToolTipService::SetToolTip(wrapButton_, box_value(L"Toggle Word Wrap (Alt+Z)"));
    wrapButton_.Click([this](auto&&, auto&&) { toggleWordWrap(); });
    toolbar.Children().Append(wrapButton_);

    followSelectionButton_ = ToggleButton();
    followSelectionButton_.Padding({6, 3, 6, 3});
    followSelectionButton_.Background(SolidColorBrush(Windows::UI::Colors::Transparent()));
    followSelectionButton_.BorderThickness({0, 0, 0, 0});
    followSelectionButton_.IsChecked(true);
    FontIcon followIcon;
    followIcon.Glyph(L"\uE71B");
    followIcon.FontSize(12);
    followSelectionButton_.Content(followIcon);
    ToolTipService::SetToolTip(followSelectionButton_, box_value(L"Follow File Selection in Other Pane"));
    followSelectionButton_.Click([this](auto&&, auto&&) {
        const bool enabled = followSelectionButton_.IsChecked().Value();
        if (onFollowSelectionToggled) onFollowSelectionToggled(enabled);
    });
    toolbar.Children().Append(followSelectionButton_);

    auto btnOutput = makeBtn(L"\uE756", L"Toggle Output / Find-in-Files Pane");
    btnOutput.Click([this](auto&&, auto&&) { if (onRequestOutput) onRequestOutput(); });
    toolbar.Children().Append(btnOutput);

    clearFilterButton_ = Button();
    clearFilterButton_.Content(box_value(L"Show All Lines"));
    clearFilterButton_.Padding({8, 2, 8, 2});
    clearFilterButton_.FontSize(11);
    clearFilterButton_.Visibility(Visibility::Collapsed);
    clearFilterButton_.Click([this](auto&&, auto&&) { clearLineFilter(); });
    toolbar.Children().Append(clearFilterButton_);

    toolBorder.Child(toolbar);
    Grid::SetRow(toolBorder, 0);
    hostGrid_.Children().Append(toolBorder);

    // Row 1: Scintilla Viewport Host (supports file Drag & Drop)
    viewportGrid_ = Grid();
    viewportGrid_.AllowDrop(true);
    viewportGrid_.DragOver([](auto&&, DragEventArgs const& e) {
        if (e.DataView().Contains(Windows::ApplicationModel::DataTransfer::StandardDataFormats::StorageItems())) {
            e.AcceptedOperation(Windows::ApplicationModel::DataTransfer::DataPackageOperation::Copy);
        }
    });
    auto alive = alive_;
    viewportGrid_.Drop([this, alive](auto&&, DragEventArgs const& e) -> winrt::fire_and_forget {
        if (!e.DataView().Contains(Windows::ApplicationModel::DataTransfer::StandardDataFormats::StorageItems())) {
            co_return;
        }
        auto items = co_await e.DataView().GetStorageItemsAsync();
        if (!alive->load(std::memory_order_acquire) || isShutdown_) {
            co_return;
        }
        for (auto const& item : items) {
            if (auto file = item.try_as<Windows::Storage::StorageFile>()) {
                openFile(file.Path().c_str());
            }
        }
    });
    Grid::SetRow(viewportGrid_, 1);
    hostGrid_.Children().Append(viewportGrid_);

    // Row 2: Editor Status Bar
    Border statusBorder;
    statusBorder.Padding({8, 4, 8, 4});
    statusBorder.BorderThickness({0, 1, 0, 0});
    if (dividerBrush) statusBorder.BorderBrush(dividerBrush);

    Grid statusGrid;
    ColumnDefinition sc0, sc1, sc2, sc3;
    sc0.Width(GridLength{1, GridUnitType::Star});
    sc1.Width(GridLength{0, GridUnitType::Auto});
    sc2.Width(GridLength{0, GridUnitType::Auto});
    sc3.Width(GridLength{0, GridUnitType::Auto});
    statusGrid.ColumnDefinitions().Append(sc0);
    statusGrid.ColumnDefinitions().Append(sc1);
    statusGrid.ColumnDefinitions().Append(sc2);
    statusGrid.ColumnDefinitions().Append(sc3);
    statusGrid.ColumnSpacing(8);

    statusLeftText_ = TextBlock();
    statusLeftText_.FontSize(12);
    statusLeftText_.Opacity(0.85);
    statusLeftText_.VerticalAlignment(VerticalAlignment::Center);
    Grid::SetColumn(statusLeftText_, 0);
    statusGrid.Children().Append(statusLeftText_);

    filteredBadge_ = Border();
    filteredBadge_.CornerRadius({3, 3, 3, 3});
    filteredBadge_.Padding({6, 1, 6, 1});
    filteredBadge_.Background(SolidColorBrush(Windows::UI::ColorHelper::FromArgb(255, 180, 120, 20)));
    filteredBadge_.Visibility(Visibility::Collapsed);
    filteredBadgeText_ = TextBlock();
    filteredBadgeText_.FontSize(11);
    filteredBadgeText_.FontWeight(Windows::UI::Text::FontWeights::SemiBold());
    filteredBadgeText_.Foreground(SolidColorBrush(Windows::UI::Colors::White()));
    filteredBadge_.Child(filteredBadgeText_);
    Grid::SetColumn(filteredBadge_, 1);
    statusGrid.Children().Append(filteredBadge_);

    largeFileBadge_ = Border();
    largeFileBadge_.CornerRadius({3, 3, 3, 3});
    largeFileBadge_.Padding({6, 1, 6, 1});
    largeFileBadge_.Background(SolidColorBrush(Windows::UI::ColorHelper::FromArgb(255, 140, 70, 180)));
    largeFileBadge_.Visibility(Visibility::Collapsed);
    TextBlock lfText;
    lfText.Text(L"LARGE FILE");
    lfText.FontSize(11);
    lfText.FontWeight(Windows::UI::Text::FontWeights::SemiBold());
    lfText.Foreground(SolidColorBrush(Windows::UI::Colors::White()));
    largeFileBadge_.Child(lfText);
    Grid::SetColumn(largeFileBadge_, 2);
    statusGrid.Children().Append(largeFileBadge_);

    statusRightText_ = TextBlock();
    statusRightText_.FontSize(12);
    statusRightText_.Opacity(0.85);
    statusRightText_.VerticalAlignment(VerticalAlignment::Center);
    Grid::SetColumn(statusRightText_, 3);
    statusGrid.Children().Append(statusRightText_);

    statusBorder.Child(statusGrid);
    Grid::SetRow(statusBorder, 2);
    hostGrid_.Children().Append(statusBorder);

    hostGrid_.GotFocus([this](auto&&, auto&&) {
        if (!isShutdown_ && onFocused) onFocused();
    });
    hostGrid_.AddHandler(
        UIElement::PointerPressedEvent(),
        box_value(Microsoft::UI::Xaml::Input::PointerEventHandler([this](auto&&, auto&&) {
            if (!isShutdown_ && onFocused) onFocused();
        })),
        true);
}

std::shared_ptr<T27::DocumentTab> EditorPaneController::createTabInstance() {
    auto tab = std::make_shared<T27::DocumentTab>();
    tab->editor = ScintillaWinUI::ScintillaControl::Create();
    tab->title = L"Untitled";
    tab->lexerName = "null";

    configureEditor(*tab);

    std::weak_ptr<T27::DocumentTab> weakTab = tab;
    tab->editor->SetNotifyCallback([this, weakTab](const Scintilla::NotificationData& scn) {
        if (isShutdown_) return;
        auto locked = weakTab.lock();
        if (!locked) return;
        switch (scn.nmhdr.code) {
            case Scintilla::Notification::SavePointLeft:
                if (!locked->isDirty || locked->isPreview) {
                    locked->isDirty = true;
                    locked->isPreview = false;
                    if (onTabsChanged) onTabsChanged();
                }
                break;
            case Scintilla::Notification::SavePointReached:
                if (locked->isDirty) {
                    locked->isDirty = false;
                    if (onTabsChanged) onTabsChanged();
                }
                break;
            case Scintilla::Notification::FocusIn:
                if (onFocused) onFocused();
                break;
            case Scintilla::Notification::UpdateUI:
                if (activeTab() == locked) {
                    updateStatusBar();
                }
                break;
            case Scintilla::Notification::Zoom:
                if (locked->editor) {
                    zoomLevel_ = locked->editor->Call().Zoom();
                    updateLineNumberMargin(locked->editor->Call());
                }
                break;
            case Scintilla::Notification::Modified:
                if (activeTab() == locked && locked->editor) {
                    updateLineNumberMargin(locked->editor->Call());
                }
                break;
            default:
                break;
        }
    });

    return tab;
}

void EditorPaneController::configureEditor(T27::DocumentTab& tab) {
    if (!tab.editor) return;
    auto& sci = tab.editor->Call();
    sci.SetCodePage(65001);
    sci.SetTabWidth(tabWidth_);
    sci.SetUseTabs(useTabs_);
    sci.SetIndent(tabWidth_);
    sci.SetCaretLineVisible(true);
    sci.SetScrollWidthTracking(true);
    sci.SetScrollWidth(200);
    sci.SetWrapMode(wordWrap_ && !tab.largeFileMode ? Scintilla::Wrap::Word : Scintilla::Wrap::None);
    sci.SetViewWS(showWhitespace_ ? Scintilla::WhiteSpace::VisibleAlways : Scintilla::WhiteSpace::Invisible);
    sci.SetViewEOL(showEol_);
    sci.SetIndentationGuides(showIndentGuides_ ? Scintilla::IndentView::LookBoth : Scintilla::IndentView::None);
    sci.SetEdgeMode(showLongLineGuide_ ? Scintilla::EdgeVisualStyle::Line : Scintilla::EdgeVisualStyle::None);
    sci.SetEdgeColumn(120);
    sci.SetZoom(zoomLevel_);
    sci.SetMarginTypeN(0, Scintilla::MarginType::Number);
    sci.SetMarginTypeN(1, Scintilla::MarginType::Symbol);
    sci.SetMarginMaskN(1, 1 << 1);
    sci.SetMarginWidthN(1, 12);
    sci.MarkerDefine(1, Scintilla::MarkerSymbol::Circle);
    sci.MarkerSetFore(1, 0xFFFFFF);
    sci.MarkerSetBack(1, 0xD87A2E);
    sci.SetMarginTypeN(2, Scintilla::MarginType::Symbol);
    sci.SetMarginMaskN(2, static_cast<int>(Scintilla::MaskFolders));
    sci.SetMarginSensitiveN(2, true);
    sci.SetMarginWidthN(2, showFoldMargin_ ? 14 : 0);
    sci.SetProperty("fold", "1");
    sci.SetProperty("fold.compact", "0");
    sci.SetAutomaticFold(static_cast<Scintilla::AutomaticFold>(
        static_cast<int>(Scintilla::AutomaticFold::Show) |
        static_cast<int>(Scintilla::AutomaticFold::Click) |
        static_cast<int>(Scintilla::AutomaticFold::Change)));

    if (!tab.largeFileMode) {
        T27::AttachLexer(sci, tab.lexerName);
    } else {
        T27::AttachLexer(sci, "null");
    }
    T27::ApplyThemeToScintilla(sci, activeTheme_, fontFamily_, fontSizePt_, tab.largeFileMode ? "null" : tab.lexerName);
    updateLineNumberMargin(sci);
}

void EditorPaneController::updateLineNumberMargin(Scintilla::ScintillaCall& sci) {
    if (!showLineNumbers_) {
        sci.SetMarginWidthN(0, 0);
        return;
    }
    const Scintilla::Line lines = std::max<Scintilla::Line>(1, sci.LineCount());
    int digits = 1;
    for (Scintilla::Line n = lines; n >= 10; n /= 10) ++digits;
    digits = std::max(digits, 4);
    const std::string sample(static_cast<std::size_t>(digits), '9');
    const int width = sci.TextWidth(static_cast<int>(Scintilla::StylesCommon::LineNumber), sample.c_str()) + 14;
    sci.SetMarginWidthN(0, width);
}

std::shared_ptr<T27::DocumentTab> EditorPaneController::activeTab() const noexcept {
    if (tabs_.empty() || activeIndex_ >= tabs_.size()) return nullptr;
    return tabs_[activeIndex_];
}

std::shared_ptr<T27::DocumentTab> EditorPaneController::tabAt(std::size_t index) const noexcept {
    if (index >= tabs_.size()) return nullptr;
    return tabs_[index];
}

std::wstring EditorPaneController::tabTitle(std::size_t index) const {
    auto tab = tabAt(index);
    if (!tab) return L"Untitled";
    return tab->isDirty ? (L"\u2022 " + tab->title) : tab->title;
}

std::wstring EditorPaneController::tabPath(std::size_t index) const {
    auto tab = tabAt(index);
    return tab ? tab->filePath : L"";
}

bool EditorPaneController::isTabDirty(std::size_t index) const {
    auto tab = tabAt(index);
    return tab ? tab->isDirty : false;
}

bool EditorPaneController::isTabPreview(std::size_t index) const {
    auto tab = tabAt(index);
    return tab ? tab->isPreview : false;
}

void EditorPaneController::promoteTab(std::size_t index) {
    auto tab = tabAt(index);
    if (!tab || !tab->isPreview) return;
    tab->isPreview = false;
    if (onTabsChanged) onTabsChanged();
}

void EditorPaneController::setFollowSelectionChecked(bool enabled) {
    if (followSelectionButton_) {
        followSelectionButton_.IsChecked(enabled);
    }
}

void EditorPaneController::setStatusHint(const std::wstring& text) {
    if (statusLeftText_) {
        statusLeftText_.Text(hstring(text));
    }
}

void EditorPaneController::mountActiveTab() {
    viewportGrid_.Children().Clear();
    auto tab = activeTab();
    if (tab && tab->editor) {
        viewportGrid_.Children().Append(tab->editor->RootElement());
    }
    updateStatusBar();
}

std::size_t EditorPaneController::newDocument() {
    auto tab = createTabInstance();
    tabs_.push_back(tab);
    activeIndex_ = tabs_.size() - 1;
    mountActiveTab();
    if (onTabsChanged) onTabsChanged();
    return activeIndex_;
}

void EditorPaneController::openFile(const std::wstring& filePath, bool asPreview, bool focusEditor) {
    if (filePath.empty()) return;
    const std::wstring normalized = blitter::core::Paths::normalize(filePath);

    // If already open in a tab, switch to it (and promote if explicitly opened)
    for (std::size_t i = 0; i < tabs_.size(); ++i) {
        if (_wcsicmp(tabs_[i]->filePath.c_str(), normalized.c_str()) == 0) {
            if (!asPreview && tabs_[i]->isPreview) {
                tabs_[i]->isPreview = false;
                if (onTabsChanged) onTabsChanged();
            }
            selectTab(i);
            if (focusEditor) focusActiveEditor();
            return;
        }
    }

    std::shared_ptr<T27::DocumentTab> tab;
    if (asPreview) {
        // Reuse an existing clean preview tab if one exists
        for (std::size_t i = 0; i < tabs_.size(); ++i) {
            if (tabs_[i] && tabs_[i]->isPreview && !tabs_[i]->isDirty) {
                tab = tabs_[i];
                activeIndex_ = i;
                break;
            }
        }
    }

    if (!tab) {
        // Reuse an untouched empty Untitled tab if active
        auto cur = activeTab();
        const bool reuseCurrent = cur && cur->filePath.empty() && !cur->isDirty && !cur->isLoading &&
                                  cur->editor && cur->editor->Call().Length() == 0;
        if (reuseCurrent) {
            tab = cur;
        } else {
            tab = createTabInstance();
            tabs_.push_back(tab);
            activeIndex_ = tabs_.size() - 1;
        }
    }

    tab->filePath = normalized;
    tab->title = blitter::core::Paths::fileName(normalized);
    if (tab->title.empty()) tab->title = normalized;
    tab->lexerName = T27::DetectLexerForPath(normalized);
    tab->isLoading = true;
    tab->isDirty = false;
    tab->isPreview = asPreview;
    tab->isFiltered = false;
    tab->filteredVisibleLines = 0;
    if (tab->cancelLoad) tab->cancelLoad->store(true, std::memory_order_relaxed);
    auto loadCancel = std::make_shared<std::atomic<bool>>(false);
    tab->cancelLoad = loadCancel;

    mountActiveTab();
    if (onTabsChanged) onTabsChanged();

    std::weak_ptr<T27::DocumentTab> weakTab = tab;
    auto dispatcher = dispatcher_;
    auto alive = alive_;

    T27::LoadFileAsync(
        tab->editor->Call(),
        normalized,
        kLargeFileThresholdBytes,
        loadCancel,
        [this, alive, weakTab, loadCancel, dispatcher](std::uint64_t readBytes, std::uint64_t totalBytes) {
            if (!alive->load(std::memory_order_acquire) || loadCancel->load(std::memory_order_relaxed)) return;
            dispatcher.TryEnqueue([this, alive, weakTab, loadCancel, readBytes, totalBytes]() {
                if (!alive->load(std::memory_order_acquire) || isShutdown_ || loadCancel->load(std::memory_order_relaxed)) return;
                auto locked = weakTab.lock();
                if (!locked || locked->cancelLoad != loadCancel || activeTab() != locked) return;
                const int pct = totalBytes > 0 ? static_cast<int>((readBytes * 100) / totalBytes) : 0;
                statusLeftText_.Text(hstring(std::format(L"Loading {}... {}%", locked->title, pct)));
            });
        },
        [this, alive, weakTab, loadCancel, focusEditor, dispatcher](T27::FileLoadResult result) {
            struct DocGuard {
                T27::FileLoadResult result;
                explicit DocGuard(T27::FileLoadResult r) : result(std::move(r)) {}
                DocGuard(const DocGuard&) = delete;
                DocGuard& operator=(const DocGuard&) = delete;
                ~DocGuard() {
                    if (result.docPointer) {
                        static_cast<Scintilla::IDocumentEditable*>(result.docPointer)->Release();
                        result.docPointer = nullptr;
                    }
                }
            };
            auto guard = std::make_shared<DocGuard>(std::move(result));
            if (!alive->load(std::memory_order_acquire) || loadCancel->load(std::memory_order_relaxed)) {
                return;
            }
            dispatcher.TryEnqueue([this, alive, weakTab, loadCancel, focusEditor, guard]() mutable {
                if (!alive->load(std::memory_order_acquire) || isShutdown_ || loadCancel->load(std::memory_order_relaxed)) {
                    return;
                }
                auto locked = weakTab.lock();
                if (!locked || !locked->editor || locked->cancelLoad != loadCancel) {
                    return;
                }
                auto& res = guard->result;
                locked->isLoading = false;
                if (!res.success) {
                    statusLeftText_.Text(hstring(L"Open failed: " + res.errorMessage));
                    return;
                }

                auto& sci = locked->editor->Call();
                if (res.docPointer) {
                    auto* doc = static_cast<Scintilla::IDocumentEditable*>(res.docPointer);
                    sci.SetDocPointer(doc);
                    sci.ReleaseDocument(doc);
                    res.docPointer = nullptr;
                }
                locked->encoding = res.encoding;
                locked->eol = res.eol;
                locked->fileSizeBytes = res.fileSizeBytes;
                locked->largeFileMode = res.largeFileMode;
                locked->isDirty = false;

                sci.SetEOLMode(res.eol);
                sci.SetSavePoint();
                sci.EmptyUndoBuffer();
                configureEditor(*locked);
                sci.GotoPos(0);
                sci.ScrollCaret();

                if (onTabsChanged) onTabsChanged();
                if (activeTab() == locked) {
                    updateStatusBar();
                    if (focusEditor) focusActiveEditor();
                }
            });
        });
}

void EditorPaneController::openFileDialog() {
    wchar_t fileBuf[MAX_PATH * 4]{};
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = ownerHwnd_;
    ofn.lpstrFilter = L"All Files (*.*)\0*.*\0Text & Code\0*.txt;*.cpp;*.h;*.hpp;*.c;*.cs;*.py;*.js;*.ts;*.json;*.xml;*.yaml;*.yml;*.toml;*.md;*.ps1;*.bat;*.swift\0\0";
    ofn.lpstrFile = fileBuf;
    ofn.nMaxFile = static_cast<DWORD>(std::size(fileBuf));
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_EXPLORER | OFN_NOCHANGEDIR;
    if (GetOpenFileNameW(&ofn)) {
        openFile(fileBuf);
    }
}

bool EditorPaneController::saveActive() {
    auto tab = activeTab();
    if (!tab || !tab->editor) return false;
    if (tab->filePath.empty()) {
        return saveAsActive();
    }
    std::wstring err;
    if (!T27::SaveFileFromScintilla(tab->editor->Call(), tab->filePath, tab->encoding, err)) {
        statusLeftText_.Text(hstring(L"Save failed: " + err));
        return false;
    }
    tab->editor->Call().SetSavePoint();
    tab->isDirty = false;
    if (onTabsChanged) onTabsChanged();
    updateStatusBar();
    return true;
}

bool EditorPaneController::saveAsActive() {
    auto tab = activeTab();
    if (!tab || !tab->editor) return false;

    wchar_t fileBuf[MAX_PATH * 4]{};
    if (!tab->filePath.empty() && tab->filePath.size() < std::size(fileBuf)) {
        wcscpy_s(fileBuf, tab->filePath.c_str());
    }
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = ownerHwnd_;
    ofn.lpstrFilter = L"All Files (*.*)\0*.*\0\0";
    ofn.lpstrFile = fileBuf;
    ofn.nMaxFile = static_cast<DWORD>(std::size(fileBuf));
    ofn.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_EXPLORER | OFN_NOCHANGEDIR;
    if (!GetSaveFileNameW(&ofn)) {
        return false;
    }

    tab->filePath = blitter::core::Paths::normalize(fileBuf);
    tab->title = blitter::core::Paths::fileName(tab->filePath);
    if (tab->title.empty()) tab->title = tab->filePath;
    tab->lexerName = T27::DetectLexerForPath(tab->filePath);

    std::wstring err;
    if (!T27::SaveFileFromScintilla(tab->editor->Call(), tab->filePath, tab->encoding, err)) {
        statusLeftText_.Text(hstring(L"Save failed: " + err));
        return false;
    }
    tab->editor->Call().SetSavePoint();
    tab->isDirty = false;
    configureEditor(*tab);
    if (onTabsChanged) onTabsChanged();
    updateStatusBar();
    return true;
}

void EditorPaneController::removeTabImmediately(std::size_t index) {
    if (index >= tabs_.size()) return;
    auto& tab = tabs_[index];
    if (tab) {
        if (tab->cancelLoad) tab->cancelLoad->store(true, std::memory_order_relaxed);
        if (tab->editor) {
            tab->editor->SetNotifyCallback(nullptr);
            tab->editor->Shutdown();
        }
    }
    tabs_.erase(tabs_.begin() + static_cast<std::ptrdiff_t>(index));
    if (tabs_.empty()) {
        newDocument();
        if (onLastTabClosed) onLastTabClosed();
        return;
    }
    if (activeIndex_ >= tabs_.size()) {
        activeIndex_ = tabs_.size() - 1;
    } else if (index < activeIndex_) {
        --activeIndex_;
    }
    mountActiveTab();
    if (onTabsChanged) onTabsChanged();
}

void EditorPaneController::closeTab(std::size_t index) {
    auto tab = tabAt(index);
    if (!tab) return;
    if (!tab->isDirty || !hostGrid_.XamlRoot()) {
        removeTabImmediately(index);
        return;
    }

    selectTab(index);
    ContentDialog dlg;
    dlg.XamlRoot(hostGrid_.XamlRoot());
    dlg.Title(box_value(L"Unsaved Changes"));
    dlg.Content(box_value(hstring(L"Save changes to \"" + tab->title + L"\" before closing?")));
    dlg.PrimaryButtonText(L"Save");
    dlg.SecondaryButtonText(L"Don't Save");
    dlg.CloseButtonText(L"Cancel");
    dlg.DefaultButton(ContentDialogButton::Primary);

    auto alive = alive_;
    std::weak_ptr<T27::DocumentTab> weakTab = tab;
    auto op = dlg.ShowAsync();
    op.Completed([this, alive, weakTab](auto const& asyncOp, auto const& status) {
        if (!alive->load(std::memory_order_acquire) || isShutdown_) return;
        if (status != Windows::Foundation::AsyncStatus::Completed) return;
        auto locked = weakTab.lock();
        if (!locked) return;
        auto it = std::find(tabs_.begin(), tabs_.end(), locked);
        if (it == tabs_.end()) return;
        const std::size_t currentIndex = static_cast<std::size_t>(std::distance(tabs_.begin(), it));
        const auto res = asyncOp.GetResults();
        if (res == ContentDialogResult::Primary) {
            selectTab(currentIndex);
            if (saveActive()) {
                // Re-lookup index in case saveAsActive triggered tab changes
                auto it2 = std::find(tabs_.begin(), tabs_.end(), locked);
                if (it2 != tabs_.end()) {
                    removeTabImmediately(static_cast<std::size_t>(std::distance(tabs_.begin(), it2)));
                }
            }
        } else if (res == ContentDialogResult::Secondary) {
            removeTabImmediately(currentIndex);
        }
    });
}

void EditorPaneController::closeActiveTab() {
    closeTab(activeIndex_);
}

void EditorPaneController::closeOtherTabs(std::size_t keepIndex) {
    if (keepIndex >= tabs_.size() || tabs_.size() <= 1) return;
    for (std::size_t i = tabs_.size(); i-- > 0;) {
        if (i == keepIndex) continue;
        if (tabs_[i] && !tabs_[i]->isDirty) {
            removeTabImmediately(i);
            if (i < keepIndex) --keepIndex;
        }
    }
}

void EditorPaneController::selectTab(std::size_t index) {
    if (index >= tabs_.size() || index == activeIndex_) return;
    activeIndex_ = index;
    mountActiveTab();
    if (onTabsChanged) onTabsChanged();
}

void EditorPaneController::nextTab() {
    if (tabs_.size() <= 1) return;
    selectTab((activeIndex_ + 1) % tabs_.size());
}

void EditorPaneController::prevTab() {
    if (tabs_.size() <= 1) return;
    selectTab((activeIndex_ + tabs_.size() - 1) % tabs_.size());
}

void EditorPaneController::focusActiveEditor() {
    if (auto tab = activeTab(); tab && tab->editor) {
        tab->editor->Focus();
    }
}

void EditorPaneController::applyTheme(const T27::Base16Palette& theme, const std::string& monoFontFamily, int fontSizePt) {
    activeTheme_ = theme;
    if (!monoFontFamily.empty()) fontFamily_ = monoFontFamily;
    fontSizePt_ = std::clamp(fontSizePt, 8, 28);
    for (auto& tab : tabs_) {
        if (tab && tab->editor) {
            T27::ApplyThemeToScintilla(
                tab->editor->Call(),
                activeTheme_,
                fontFamily_,
                fontSizePt_,
                tab->largeFileMode ? "null" : tab->lexerName);
            updateLineNumberMargin(tab->editor->Call());
        }
    }
}

void EditorPaneController::toggleWordWrap() {
    wordWrap_ = !wordWrap_;
    if (wrapButton_) wrapButton_.IsChecked(wordWrap_);
    for (auto& tab : tabs_) {
        if (tab && tab->editor) {
            tab->editor->Call().SetWrapMode(wordWrap_ && !tab->largeFileMode ? Scintilla::Wrap::Word : Scintilla::Wrap::None);
        }
    }
}

void EditorPaneController::adjustZoom(int delta) {
    zoomLevel_ = std::clamp(zoomLevel_ + delta, -8, 20);
    for (auto& tab : tabs_) {
        if (tab && tab->editor) {
            tab->editor->Call().SetZoom(zoomLevel_);
            updateLineNumberMargin(tab->editor->Call());
        }
    }
}

void EditorPaneController::resetZoom() {
    zoomLevel_ = 0;
    for (auto& tab : tabs_) {
        if (tab && tab->editor) {
            tab->editor->Call().SetZoom(0);
            updateLineNumberMargin(tab->editor->Call());
        }
    }
}

void EditorPaneController::updateStatusBar() {
    auto tab = activeTab();
    if (!tab || !tab->editor) {
        statusLeftText_.Text(L"");
        statusRightText_.Text(L"");
        return;
    }

    auto& sci = tab->editor->Call();
    const Scintilla::Position pos = sci.CurrentPos();
    const Scintilla::Line line = sci.LineFromPosition(pos) + 1;
    const Scintilla::Position col = sci.Column(pos) + 1;
    const Scintilla::Position selLen = sci.SelectionEnd() - sci.SelectionStart();

    std::wostringstream left;
    left << L"Ln " << line << L", Col " << col;
    if (selLen > 0) {
        left << L"  (" << selLen << L" selected)";
    }
    statusLeftText_.Text(hstring(left.str()));

    if (tab->isFiltered) {
        const Scintilla::Line totalLines = sci.LineCount();
        filteredBadgeText_.Text(hstring(std::format(L"FILTERED ({} / {} lines)", tab->filteredVisibleLines, totalLines)));
        filteredBadge_.Visibility(Visibility::Visible);
        clearFilterButton_.Visibility(Visibility::Visible);
    } else {
        filteredBadge_.Visibility(Visibility::Collapsed);
        clearFilterButton_.Visibility(Visibility::Collapsed);
    }

    largeFileBadge_.Visibility(tab->largeFileMode ? Visibility::Visible : Visibility::Collapsed);

    const std::wstring lang = utf8ToWide(T27::DisplayNameForLexer(tab->largeFileMode ? "null" : tab->lexerName));
    const std::wstring enc = utf8ToWide(T27::EncodingDisplayName(tab->encoding));
    const std::wstring eol = utf8ToWide(T27::EolDisplayName(tab->eol));
    statusRightText_.Text(hstring(lang + L"  |  " + enc + L"  |  " + eol));
}

std::string EditorPaneController::selectedTextUtf8() const {
    auto tab = activeTab();
    if (!tab || !tab->editor) return {};
    auto& sci = tab->editor->Call();
    const Scintilla::Position start = sci.SelectionStart();
    const Scintilla::Position end = sci.SelectionEnd();
    if (end <= start || (end - start) > 4096) return {};
    return sci.StringOfRange(Scintilla::Span(start, end));
}

Scintilla::FindOption EditorPaneController::buildFindFlags(const EditorFindState& state) noexcept {
    Scintilla::FindOption flags = Scintilla::FindOption::None;
    if (state.matchCase) flags = flags | Scintilla::FindOption::MatchCase;
    if (state.wholeWord) flags = flags | Scintilla::FindOption::WholeWord;
    if (state.useRegex) flags = flags | Scintilla::FindOption::RegExp | Scintilla::FindOption::Cxx11RegEx;
    return flags;
}

std::string EditorPaneController::effectivePattern(const EditorFindState& state, const std::string& raw) {
    return state.transformBackslash ? UnSlash(raw) : raw;
}

bool EditorPaneController::findMatch(const EditorFindState& state, bool forward, std::wstring* statusOut) {
    auto tab = activeTab();
    if (!tab || !tab->editor) return false;
    const std::string needle = effectivePattern(state, state.findText);
    if (needle.empty()) {
        if (statusOut) *statusOut = L"Enter text to find";
        return false;
    }

    auto& sci = tab->editor->Call();
    const Scintilla::Position docLen = sci.Length();
    const Scintilla::Position rangeStart = state.inSelection ? sci.SelectionStart() : 0;
    const Scintilla::Position rangeEnd = state.inSelection ? sci.SelectionEnd() : docLen;

    sci.SetSearchFlags(buildFindFlags(state));

    Scintilla::Position startPos = rangeStart;
    Scintilla::Position endPos = rangeEnd;
    if (!state.inSelection) {
        if (forward) {
            startPos = sci.SelectionEnd();
            endPos = docLen;
        } else {
            startPos = sci.SelectionStart();
            endPos = 0;
        }
    } else if (!forward) {
        startPos = rangeEnd;
        endPos = rangeStart;
    }

    sci.SetTargetRange(startPos, endPos);
    Scintilla::Position found = sci.SearchInTarget(needle);

    if (found < 0 && state.wrapAround && !state.inSelection) {
        sci.SetTargetRange(forward ? 0 : docLen, forward ? docLen : 0);
        found = sci.SearchInTarget(needle);
    }

    if (found >= 0) {
        const Scintilla::Position matchEnd = sci.TargetEnd();
        sci.SetSel(found, matchEnd);
        sci.ScrollCaret();
        if (statusOut) {
            *statusOut = std::format(L"Found at Ln {}, Col {}", sci.LineFromPosition(found) + 1, sci.Column(found) + 1);
        }
        return true;
    }
    if (statusOut) *statusOut = L"No matches found";
    return false;
}

bool EditorPaneController::replaceCurrent(const EditorFindState& state, std::wstring* statusOut) {
    auto tab = activeTab();
    if (!tab || !tab->editor) return false;
    const std::string needle = effectivePattern(state, state.findText);
    if (needle.empty()) {
        if (statusOut) *statusOut = L"Enter text to find";
        return false;
    }
    const std::string replacement = effectivePattern(state, state.replaceText);
    auto& sci = tab->editor->Call();

    const Scintilla::Position selStart = sci.SelectionStart();
    const Scintilla::Position selEnd = sci.SelectionEnd();
    bool replaced = false;
    if (selEnd > selStart) {
        sci.SetSearchFlags(buildFindFlags(state));
        sci.SetTargetRange(selStart, selEnd);
        if (sci.SearchInTarget(needle) == selStart && sci.TargetEnd() == selEnd) {
            const Scintilla::Position newLen = state.useRegex
                ? sci.ReplaceTargetRE(replacement)
                : sci.ReplaceTarget(replacement);
            sci.SetSel(selStart + newLen, selStart + newLen);
            replaced = true;
        }
    }

    const bool nextFound = findMatch(state, !state.reverseDirection, statusOut);
    if (replaced && !nextFound && statusOut) {
        *statusOut = L"Replaced (no more matches)";
    }
    return replaced;
}

int EditorPaneController::replaceAll(const EditorFindState& state, std::wstring* statusOut) {
    auto tab = activeTab();
    if (!tab || !tab->editor) return 0;
    const std::string needle = effectivePattern(state, state.findText);
    if (needle.empty()) {
        if (statusOut) *statusOut = L"Enter text to find";
        return 0;
    }
    const std::string replacement = effectivePattern(state, state.replaceText);
    auto& sci = tab->editor->Call();

    Scintilla::Position startBound = 0;
    Scintilla::Position endBound = sci.Length();
    if (state.inSelection && sci.SelectionEnd() > sci.SelectionStart()) {
        startBound = sci.SelectionStart();
        endBound = sci.SelectionEnd();
    }

    sci.SetSearchFlags(buildFindFlags(state));
    sci.BeginUndoAction();

    Scintilla::Position pos = startBound;
    int count = 0;
    while (pos <= endBound) {
        sci.SetTargetRange(pos, endBound);
        const Scintilla::Position found = sci.SearchInTarget(needle);
        if (found < 0) break;
        const Scintilla::Position matchEnd = sci.TargetEnd();
        const Scintilla::Position origMatchLen = matchEnd - found;
        const Scintilla::Position replacedLen = state.useRegex
            ? sci.ReplaceTargetRE(replacement)
            : sci.ReplaceTarget(replacement);
        endBound += (replacedLen - origMatchLen);
        pos = found + std::max<Scintilla::Position>(replacedLen, (origMatchLen == 0) ? 1 : 0);
        ++count;
    }

    sci.EndUndoAction();
    if (statusOut) {
        *statusOut = std::format(L"Replaced {} occurrence(s)", count);
    }
    return count;
}

int EditorPaneController::markAllMatches(const EditorFindState& state, std::wstring* statusOut) {
    auto tab = activeTab();
    if (!tab || !tab->editor) return 0;
    const std::string needle = effectivePattern(state, state.findText);
    auto& sci = tab->editor->Call();

    constexpr int kMarkIndicator = 8;
    sci.IndicSetStyle(kMarkIndicator, Scintilla::IndicatorStyle::RoundBox);
    sci.IndicSetFore(kMarkIndicator, T27::RgbToSci(activeTheme_.base[0x0A]));
    sci.IndicSetAlpha(kMarkIndicator, static_cast<Scintilla::Alpha>(90));
    sci.IndicSetOutlineAlpha(kMarkIndicator, static_cast<Scintilla::Alpha>(180));
    sci.SetIndicatorCurrent(kMarkIndicator);
    sci.IndicatorClearRange(0, sci.Length());

    if (needle.empty()) {
        if (statusOut) *statusOut = L"Cleared marks";
        return 0;
    }

    sci.SetSearchFlags(buildFindFlags(state));
    Scintilla::Position pos = 0;
    const Scintilla::Position docLen = sci.Length();
    int count = 0;
    while (pos < docLen) {
        sci.SetTargetRange(pos, docLen);
        const Scintilla::Position found = sci.SearchInTarget(needle);
        if (found < 0) break;
        const Scintilla::Position matchEnd = sci.TargetEnd();
        const Scintilla::Position len = matchEnd - found;
        if (len > 0) {
            sci.IndicatorFillRange(found, len);
            ++count;
            pos = matchEnd;
        } else {
            pos = found + 1;
        }
    }

    if (statusOut) {
        *statusOut = std::format(L"Marked {} occurrence(s)", count);
    }
    return count;
}

int EditorPaneController::filterMatchingLines(const EditorFindState& state, std::wstring* statusOut) {
    auto tab = activeTab();
    if (!tab || !tab->editor) return 0;
    const std::string needle = effectivePattern(state, state.findText);
    if (needle.empty()) {
        clearLineFilter(statusOut);
        return 0;
    }

    auto& sci = tab->editor->Call();
    const Scintilla::Line lineCount = sci.LineCount();
    if (lineCount <= 0) return 0;

    sci.ShowLines(0, lineCount - 1);

    std::vector<std::uint8_t> lineMatches(static_cast<std::size_t>(lineCount), 0);
    sci.SetSearchFlags(buildFindFlags(state));
    const Scintilla::Position docLen = sci.Length();
    Scintilla::Position pos = 0;
    int matchLineCount = 0;
    Scintilla::Line firstMatchLine = -1;

    while (pos < docLen) {
        sci.SetTargetRange(pos, docLen);
        const Scintilla::Position found = sci.SearchInTarget(needle);
        if (found < 0) break;
        const Scintilla::Position matchEnd = sci.TargetEnd();
        const Scintilla::Line startLine = sci.LineFromPosition(found);
        const Scintilla::Line endLine = sci.LineFromPosition(matchEnd > found ? matchEnd - 1 : found);
        for (Scintilla::Line ln = startLine; ln <= endLine && ln < lineCount; ++ln) {
            if (!lineMatches[static_cast<std::size_t>(ln)]) {
                lineMatches[static_cast<std::size_t>(ln)] = 1;
                ++matchLineCount;
                if (firstMatchLine < 0) firstMatchLine = ln;
            }
        }
        const Scintilla::Position nextPos = (endLine + 1 < lineCount)
            ? sci.PositionFromLine(endLine + 1)
            : docLen;
        pos = std::max<Scintilla::Position>(nextPos, matchEnd > found ? matchEnd : found + 1);
    }

    // Scintilla contract: line 0 must remain visible, so hide ranges start at line >= 1.
    Scintilla::Line hideStart = -1;
    for (Scintilla::Line ln = 1; ln < lineCount; ++ln) {
        if (!lineMatches[static_cast<std::size_t>(ln)]) {
            if (hideStart < 0) hideStart = ln;
        } else if (hideStart >= 0) {
            sci.HideLines(hideStart, ln - 1);
            hideStart = -1;
        }
    }
    if (hideStart >= 0) {
        sci.HideLines(hideStart, lineCount - 1);
    }

    if (firstMatchLine >= 0) {
        sci.GotoLine(firstMatchLine);
        sci.ScrollCaret();
    }

    tab->isFiltered = true;
    tab->filteredVisibleLines = matchLineCount;
    updateStatusBar();

    if (statusOut) {
        *statusOut = std::format(L"Filtered: {} matching line(s) of {}", matchLineCount, lineCount);
    }
    return matchLineCount;
}

void EditorPaneController::clearLineFilter(std::wstring* statusOut) {
    auto tab = activeTab();
    if (!tab || !tab->editor) return;
    auto& sci = tab->editor->Call();
    const Scintilla::Line lineCount = sci.LineCount();
    if (lineCount > 0) {
        sci.ShowLines(0, lineCount - 1);
    }
    tab->isFiltered = false;
    tab->filteredVisibleLines = 0;
    updateStatusBar();
    if (statusOut) {
        *statusOut = std::format(L"Showing all {} lines", lineCount);
    }
}

void EditorPaneController::gotoLine(int oneBasedLine) {
    auto tab = activeTab();
    if (!tab || !tab->editor) return;
    auto& sci = tab->editor->Call();
    const Scintilla::Line target = std::max<Scintilla::Line>(0, static_cast<Scintilla::Line>(oneBasedLine - 1));
    sci.GotoLine(target);
    sci.ScrollCaret();
    focusActiveEditor();
}

bool EditorPaneController::saveCopyActive() {
    auto tab = activeTab();
    if (!tab || !tab->editor) return false;
    wchar_t fileBuf[MAX_PATH * 4]{};
    if (!tab->filePath.empty() && tab->filePath.size() < std::size(fileBuf)) {
        wcscpy_s(fileBuf, tab->filePath.c_str());
    }
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = ownerHwnd_;
    ofn.lpstrFilter = L"All Files (*.*)\0*.*\0\0";
    ofn.lpstrFile = fileBuf;
    ofn.nMaxFile = static_cast<DWORD>(std::size(fileBuf));
    ofn.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_EXPLORER | OFN_NOCHANGEDIR;
    if (!GetSaveFileNameW(&ofn)) return false;

    std::wstring err;
    if (!T27::SaveFileFromScintilla(tab->editor->Call(), blitter::core::Paths::normalize(fileBuf), tab->encoding, err)) {
        statusLeftText_.Text(hstring(L"Save copy failed: " + err));
        return false;
    }
    statusLeftText_.Text(hstring(L"Saved copy: " + blitter::core::Paths::fileName(fileBuf)));
    return true;
}

void EditorPaneController::revertActive() {
    auto tab = activeTab();
    if (!tab || tab->filePath.empty()) return;
    const std::wstring path = tab->filePath;
    const bool wasPreview = tab->isPreview;
    tab->filePath.clear(); // force reload into this tab
    tab->isDirty = false;
    tab->isPreview = true;
    openFile(path, wasPreview, true);
}

void EditorPaneController::closeAllTabs() {
    for (std::size_t i = tabs_.size(); i-- > 0;) {
        if (tabs_[i] && !tabs_[i]->isDirty) {
            removeTabImmediately(i);
            if (tabs_.size() == 1 && tabs_[0]->filePath.empty() && !tabs_[0]->isDirty) {
                break;
            }
        }
    }
}

void EditorPaneController::toggleShowWhitespace() {
    showWhitespace_ = !showWhitespace_;
    for (auto& tab : tabs_) {
        if (tab && tab->editor) {
            tab->editor->Call().SetViewWS(showWhitespace_ ? Scintilla::WhiteSpace::VisibleAlways : Scintilla::WhiteSpace::Invisible);
        }
    }
}

void EditorPaneController::toggleShowEol() {
    showEol_ = !showEol_;
    for (auto& tab : tabs_) {
        if (tab && tab->editor) {
            tab->editor->Call().SetViewEOL(showEol_);
        }
    }
}

void EditorPaneController::toggleShowLineNumbers() {
    showLineNumbers_ = !showLineNumbers_;
    for (auto& tab : tabs_) {
        if (tab && tab->editor) {
            updateLineNumberMargin(tab->editor->Call());
        }
    }
}

void EditorPaneController::toggleShowIndentGuides() {
    showIndentGuides_ = !showIndentGuides_;
    for (auto& tab : tabs_) {
        if (tab && tab->editor) {
            tab->editor->Call().SetIndentationGuides(showIndentGuides_ ? Scintilla::IndentView::LookBoth : Scintilla::IndentView::None);
        }
    }
}

void EditorPaneController::toggleShowFoldMargin() {
    showFoldMargin_ = !showFoldMargin_;
    for (auto& tab : tabs_) {
        if (tab && tab->editor) {
            tab->editor->Call().SetMarginWidthN(2, showFoldMargin_ ? 14 : 0);
        }
    }
}

void EditorPaneController::toggleShowLongLineGuide() {
    showLongLineGuide_ = !showLongLineGuide_;
    for (auto& tab : tabs_) {
        if (tab && tab->editor) {
            auto& sci = tab->editor->Call();
            sci.SetEdgeMode(showLongLineGuide_ ? Scintilla::EdgeVisualStyle::Line : Scintilla::EdgeVisualStyle::None);
            sci.SetEdgeColumn(120);
        }
    }
}

bool EditorPaneController::isReadOnly() const {
    auto tab = activeTab();
    return tab && tab->editor && tab->editor->Call().ReadOnly();
}

void EditorPaneController::setReadOnly(bool ro) {
    auto tab = activeTab();
    if (!tab || !tab->editor) return;
    tab->editor->Call().SetReadOnly(ro);
    updateStatusBar();
}

T27::TextEncoding EditorPaneController::activeEncoding() const {
    auto tab = activeTab();
    return tab ? tab->encoding : T27::TextEncoding::Utf8;
}

void EditorPaneController::setEncoding(T27::TextEncoding enc) {
    auto tab = activeTab();
    if (!tab) return;
    if (tab->encoding != enc) {
        tab->encoding = enc;
        tab->isDirty = true;
        tab->isPreview = false;
        if (onTabsChanged) onTabsChanged();
        updateStatusBar();
    }
}

Scintilla::EndOfLine EditorPaneController::activeEol() const {
    auto tab = activeTab();
    return tab ? tab->eol : Scintilla::EndOfLine::CrLf;
}

void EditorPaneController::setEolMode(Scintilla::EndOfLine eol) {
    auto tab = activeTab();
    if (!tab || !tab->editor) return;
    tab->eol = eol;
    tab->editor->Call().SetEOLMode(eol);
    updateStatusBar();
}

void EditorPaneController::convertEols(Scintilla::EndOfLine eol) {
    auto tab = activeTab();
    if (!tab || !tab->editor) return;
    auto& sci = tab->editor->Call();
    if (sci.ReadOnly()) return;
    tab->eol = eol;
    sci.SetEOLMode(eol);
    sci.ConvertEOLs(eol);
    updateStatusBar();
}

void EditorPaneController::setUseTabs(bool useTabs) {
    useTabs_ = useTabs;
    for (auto& tab : tabs_) {
        if (tab && tab->editor) tab->editor->Call().SetUseTabs(useTabs_);
    }
}

void EditorPaneController::setTabWidth(int width) {
    tabWidth_ = std::clamp(width, 2, 16);
    for (auto& tab : tabs_) {
        if (tab && tab->editor) {
            tab->editor->Call().SetTabWidth(tabWidth_);
            tab->editor->Call().SetIndent(tabWidth_);
        }
    }
}

std::string EditorPaneController::activeLexer() const {
    auto tab = activeTab();
    return tab ? tab->lexerName : "null";
}

void EditorPaneController::setLanguage(const std::string& lexerName) {
    auto tab = activeTab();
    if (!tab || !tab->editor) return;
    tab->lexerName = lexerName.empty() ? "null" : lexerName;
    configureEditor(*tab);
    updateStatusBar();
}

void EditorPaneController::undo() {
    if (auto tab = activeTab(); tab && tab->editor) tab->editor->Call().Undo();
}

void EditorPaneController::redo() {
    if (auto tab = activeTab(); tab && tab->editor) tab->editor->Call().Redo();
}

void EditorPaneController::cut() {
    if (auto tab = activeTab(); tab && tab->editor) tab->editor->Call().Cut();
}

void EditorPaneController::copy() {
    if (auto tab = activeTab(); tab && tab->editor) tab->editor->Call().Copy();
}

void EditorPaneController::paste() {
    if (auto tab = activeTab(); tab && tab->editor) tab->editor->Call().Paste();
}

void EditorPaneController::selectAll() {
    if (auto tab = activeTab(); tab && tab->editor) tab->editor->Call().SelectAll();
}

void EditorPaneController::duplicateSelectionOrLine() {
    if (auto tab = activeTab(); tab && tab->editor) tab->editor->Call().SelectionDuplicate();
}

void EditorPaneController::deleteCurrentLine() {
    if (auto tab = activeTab(); tab && tab->editor) tab->editor->Call().LineDelete();
}

void EditorPaneController::moveSelectedLines(bool up) {
    auto tab = activeTab();
    if (!tab || !tab->editor) return;
    if (up) tab->editor->Call().MoveSelectedLinesUp();
    else tab->editor->Call().MoveSelectedLinesDown();
}

void EditorPaneController::transposeLine() {
    if (auto tab = activeTab(); tab && tab->editor) tab->editor->Call().LineTranspose();
}

void EditorPaneController::toggleBlockComment() {
    auto tab = activeTab();
    if (!tab || !tab->editor) return;
    auto& sci = tab->editor->Call();
    if (sci.ReadOnly()) return;

    std::string prefix = "// ";
    if (tab->lexerName == "python" || tab->lexerName == "yaml" || tab->lexerName == "toml" ||
        tab->lexerName == "powershell" || tab->lexerName == "bash" || tab->lexerName == "cmake" ||
        tab->lexerName == "makefile" || tab->lexerName == "props") {
        prefix = "# ";
    } else if (tab->lexerName == "sql" || tab->lexerName == "lua") {
        prefix = "-- ";
    } else if (tab->lexerName == "batch") {
        prefix = "REM ";
    }

    const Scintilla::Position selStart = sci.SelectionStart();
    const Scintilla::Position selEnd = sci.SelectionEnd();
    const Scintilla::Line firstLine = sci.LineFromPosition(selStart);
    Scintilla::Line lastLine = sci.LineFromPosition(selEnd);
    if (lastLine > firstLine && selEnd == sci.PositionFromLine(lastLine)) {
        --lastLine;
    }

    bool allCommented = true;
    for (Scintilla::Line ln = firstLine; ln <= lastLine; ++ln) {
        const Scintilla::Position indentPos = sci.LineIndentPosition(ln);
        const Scintilla::Position lineEnd = sci.LineEndPosition(ln);
        if (indentPos == lineEnd) continue;
        std::string head(std::min<std::size_t>(prefix.size(), static_cast<std::size_t>(lineEnd - indentPos)), '\0');
        Scintilla::TextRangeFull tr{};
        tr.chrg.cpMin = indentPos;
        tr.chrg.cpMax = indentPos + static_cast<Scintilla::Position>(head.size());
        tr.lpstrText = head.data();
        sci.GetTextRangeFull(&tr);
        const std::string trimmedPrefix = prefix.substr(0, prefix.size() - 1);
        if (head.rfind(trimmedPrefix, 0) != 0) {
            allCommented = false;
            break;
        }
    }

    sci.BeginUndoAction();
    const std::string trimmedPrefix = prefix.substr(0, prefix.size() - 1);
    for (Scintilla::Line ln = firstLine; ln <= lastLine; ++ln) {
        const Scintilla::Position indentPos = sci.LineIndentPosition(ln);
        const Scintilla::Position lineEnd = sci.LineEndPosition(ln);
        if (indentPos == lineEnd) continue;
        if (allCommented) {
            std::string head(std::min<std::size_t>(prefix.size(), static_cast<std::size_t>(lineEnd - indentPos)), '\0');
            Scintilla::TextRangeFull tr{};
            tr.chrg.cpMin = indentPos;
            tr.chrg.cpMax = indentPos + static_cast<Scintilla::Position>(head.size());
            tr.lpstrText = head.data();
            sci.GetTextRangeFull(&tr);
            if (head == prefix) {
                sci.DeleteRange(indentPos, static_cast<Scintilla::Position>(prefix.size()));
            } else if (head.rfind(trimmedPrefix, 0) == 0) {
                sci.DeleteRange(indentPos, static_cast<Scintilla::Position>(trimmedPrefix.size()));
            }
        } else {
            sci.InsertText(indentPos, prefix.c_str());
        }
    }
    sci.EndUndoAction();
}

void EditorPaneController::toggleStreamComment() {
    auto tab = activeTab();
    if (!tab || !tab->editor) return;
    auto& sci = tab->editor->Call();
    if (sci.ReadOnly()) return;

    std::string openTok = "/* ";
    std::string closeTok = " */";
    if (tab->lexerName == "xml" || tab->lexerName == "hypertext" || tab->lexerName == "markdown") {
        openTok = "<!-- ";
        closeTok = " -->";
    } else if (tab->lexerName == "powershell") {
        openTok = "<# ";
        closeTok = " #>";
    }

    const Scintilla::Position s = sci.SelectionStart();
    const Scintilla::Position e = sci.SelectionEnd();
    sci.BeginUndoAction();
    if (e > s) {
        std::string sel = selectedTextUtf8();
        if (sel.size() >= openTok.size() + closeTok.size() &&
            sel.rfind(openTok, 0) == 0 &&
            sel.compare(sel.size() - closeTok.size(), closeTok.size(), closeTok) == 0) {
            std::string inner = sel.substr(openTok.size(), sel.size() - openTok.size() - closeTok.size());
            sci.ReplaceSel(inner.c_str());
        } else {
            std::string wrapped = openTok + sel + closeTok;
            sci.ReplaceSel(wrapped.c_str());
        }
    } else {
        sci.InsertText(s, (openTok + closeTok).c_str());
        sci.GotoPos(s + static_cast<Scintilla::Position>(openTok.size()));
    }
    sci.EndUndoAction();
}

void EditorPaneController::changeCase(bool upper) {
    auto tab = activeTab();
    if (!tab || !tab->editor) return;
    if (upper) tab->editor->Call().UpperCase();
    else tab->editor->Call().LowerCase();
}

void EditorPaneController::joinLines() {
    auto tab = activeTab();
    if (!tab || !tab->editor) return;
    auto& sci = tab->editor->Call();
    sci.TargetFromSelection();
    sci.LinesJoin();
}

void EditorPaneController::splitLines() {
    auto tab = activeTab();
    if (!tab || !tab->editor) return;
    auto& sci = tab->editor->Call();
    sci.TargetFromSelection();
    sci.LinesSplit(0);
}

void EditorPaneController::reverseSelectedLines() {
    auto tab = activeTab();
    if (!tab || !tab->editor) return;
    auto& sci = tab->editor->Call();
    if (sci.ReadOnly()) return;
    const Scintilla::Line firstLine = sci.LineFromPosition(sci.SelectionStart());
    const Scintilla::Line lastLine = sci.LineFromPosition(sci.SelectionEnd());
    if (lastLine <= firstLine) return;

    std::vector<std::string> lines;
    lines.reserve(static_cast<std::size_t>(lastLine - firstLine + 1));
    for (Scintilla::Line ln = firstLine; ln <= lastLine; ++ln) {
        const Scintilla::Position start = sci.PositionFromLine(ln);
        const Scintilla::Position end = sci.LineEndPosition(ln);
        std::string s(static_cast<std::size_t>(std::max<Scintilla::Position>(0, end - start)), '\0');
        if (!s.empty()) {
            Scintilla::TextRangeFull tr{};
            tr.chrg.cpMin = start;
            tr.chrg.cpMax = end;
            tr.lpstrText = s.data();
            sci.GetTextRangeFull(&tr);
        }
        lines.push_back(std::move(s));
    }
    std::reverse(lines.begin(), lines.end());

    const char* eolStr = (tab->eol == Scintilla::EndOfLine::CrLf) ? "\r\n" : (tab->eol == Scintilla::EndOfLine::Cr ? "\r" : "\n");
    std::string joined;
    for (std::size_t i = 0; i < lines.size(); ++i) {
        if (i > 0) joined += eolStr;
        joined += lines[i];
    }
    const Scintilla::Position replaceStart = sci.PositionFromLine(firstLine);
    const Scintilla::Position replaceEnd = sci.LineEndPosition(lastLine);
    sci.BeginUndoAction();
    sci.SetTargetRange(replaceStart, replaceEnd);
    sci.ReplaceTarget(static_cast<Scintilla::Position>(joined.size()), joined.c_str());
    sci.EndUndoAction();
}

void EditorPaneController::stripTrailingWhitespace() {
    auto tab = activeTab();
    if (!tab || !tab->editor) return;
    auto& sci = tab->editor->Call();
    if (sci.ReadOnly()) return;
    const Scintilla::Line count = sci.LineCount();
    sci.BeginUndoAction();
    for (Scintilla::Line ln = 0; ln < count; ++ln) {
        const Scintilla::Position start = sci.PositionFromLine(ln);
        const Scintilla::Position end = sci.LineEndPosition(ln);
        Scintilla::Position trimPos = end;
        while (trimPos > start) {
            const int ch = sci.CharAt(trimPos - 1);
            if (ch == ' ' || ch == '\t') --trimPos;
            else break;
        }
        if (trimPos < end) {
            sci.DeleteRange(trimPos, end - trimPos);
        }
    }
    sci.EndUndoAction();
}

void EditorPaneController::toggleCurrentFold() {
    auto tab = activeTab();
    if (!tab || !tab->editor) return;
    auto& sci = tab->editor->Call();
    const Scintilla::Line ln = sci.LineFromPosition(sci.CurrentPos());
    sci.ToggleFold(ln);
}

void EditorPaneController::toggleAllFolds() {
    auto tab = activeTab();
    if (!tab || !tab->editor) return;
    tab->editor->Call().FoldAll(Scintilla::FoldAction::Toggle);
}

void EditorPaneController::matchBrace(bool selectToBrace) {
    auto tab = activeTab();
    if (!tab || !tab->editor) return;
    auto& sci = tab->editor->Call();
    const Scintilla::Position pos = sci.CurrentPos();
    Scintilla::Position match = sci.BraceMatch(pos, 0);
    if (match < 0 && pos > 0) {
        match = sci.BraceMatch(pos - 1, 0);
    }
    if (match >= 0) {
        if (selectToBrace) {
            sci.SetSel(pos, match + 1);
        } else {
            sci.GotoPos(match);
        }
        sci.ScrollCaret();
    }
}

void EditorPaneController::selectionAddNext() {
    auto tab = activeTab();
    if (!tab || !tab->editor) return;
    auto& sci = tab->editor->Call();
    sci.SetMultipleSelection(true);
    sci.SetAdditionalSelectionTyping(true);
    sci.TargetWholeDocument();
    sci.SetSearchFlags(Scintilla::FindOption::None);
    sci.MultipleSelectAddNext();
}

void EditorPaneController::toggleBookmark() {
    auto tab = activeTab();
    if (!tab || !tab->editor) return;
    auto& sci = tab->editor->Call();
    const Scintilla::Line ln = sci.LineFromPosition(sci.CurrentPos());
    if ((sci.MarkerGet(ln) & (1 << 1)) != 0) {
        sci.MarkerDelete(ln, 1);
    } else {
        sci.MarkerAdd(ln, 1);
    }
}

void EditorPaneController::nextBookmark() {
    auto tab = activeTab();
    if (!tab || !tab->editor) return;
    auto& sci = tab->editor->Call();
    const Scintilla::Line cur = sci.LineFromPosition(sci.CurrentPos());
    Scintilla::Line next = sci.MarkerNext(cur + 1, 1 << 1);
    if (next < 0) next = sci.MarkerNext(0, 1 << 1);
    if (next >= 0) {
        sci.GotoLine(next);
        sci.ScrollCaret();
    }
}

void EditorPaneController::prevBookmark() {
    auto tab = activeTab();
    if (!tab || !tab->editor) return;
    auto& sci = tab->editor->Call();
    const Scintilla::Line cur = sci.LineFromPosition(sci.CurrentPos());
    Scintilla::Line prev = cur > 0 ? sci.MarkerPrevious(cur - 1, 1 << 1) : -1;
    if (prev < 0) prev = sci.MarkerPrevious(sci.LineCount() - 1, 1 << 1);
    if (prev >= 0) {
        sci.GotoLine(prev);
        sci.ScrollCaret();
    }
}

void EditorPaneController::clearBookmarks() {
    if (auto tab = activeTab(); tab && tab->editor) {
        tab->editor->Call().MarkerDeleteAll(1);
    }
}

} // namespace blitter::editor
