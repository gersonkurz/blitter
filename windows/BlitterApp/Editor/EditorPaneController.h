#pragma once

#include "Editor/DocumentTab.h"
#include "Editor/FileLoader.h"
#include "Editor/LexerRegistry.h"
#include "Editor/Theme.h"

#include <atomic>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include <Windows.h>
#include <winrt/Microsoft.UI.Dispatching.h>
#include <winrt/Microsoft.UI.Xaml.h>
#include <winrt/Microsoft.UI.Xaml.Controls.h>
#include <winrt/Microsoft.UI.Xaml.Controls.Primitives.h>

namespace blitter::editor {

struct EditorFindState {
    std::string findText;
    std::string replaceText;
    bool matchCase = false;
    bool wholeWord = false;
    bool useRegex = false;
    bool transformBackslash = false;
    bool wrapAround = true;
    bool inSelection = false;
    bool reverseDirection = false;
};

std::string UnSlash(std::string_view input);

/// Manages one side's embedded Scintilla editor pane (multi-document tabs, async loading,
/// syntax highlighting, Base16 theme sync, status bar, Find/Replace, and Filter Lines).
class EditorPaneController {
public:
    EditorPaneController(
        winrt::Microsoft::UI::Xaml::Controls::Grid hostGrid,
        winrt::Microsoft::UI::Dispatching::DispatcherQueue dispatcher,
        HWND ownerHwnd);
    ~EditorPaneController();

    void shutdown() noexcept;

    // Document tabs
    std::size_t tabCount() const noexcept { return tabs_.size(); }
    std::size_t activeTabIndex() const noexcept { return activeIndex_; }
    std::shared_ptr<T27::DocumentTab> activeTab() const noexcept;
    std::shared_ptr<T27::DocumentTab> tabAt(std::size_t index) const noexcept;
    std::wstring tabTitle(std::size_t index) const;
    std::wstring tabPath(std::size_t index) const;
    bool isTabDirty(std::size_t index) const;
    bool isTabPreview(std::size_t index) const;
    void promoteTab(std::size_t index);

    std::size_t newDocument();
    void openFile(const std::wstring& filePath, bool asPreview = false, bool focusEditor = true);
    void setStatusHint(const std::wstring& text);
    void openFileDialog();
    bool saveActive();
    bool saveAsActive();
    bool saveCopyActive();
    void revertActive();
    void closeTab(std::size_t index);
    void closeActiveTab();
    void closeOtherTabs(std::size_t keepIndex);
    void closeAllTabs();
    void selectTab(std::size_t index);
    void nextTab();
    void prevTab();
    void focusActiveEditor();

    // Theme, font, zoom, view toggles, follow-selection
    void applyTheme(const T27::Base16Palette& theme, const std::string& monoFontFamily, int fontSizePt);
    bool isWordWrap() const noexcept { return wordWrap_; }
    void toggleWordWrap();
    bool isShowWhitespace() const noexcept { return showWhitespace_; }
    void toggleShowWhitespace();
    bool isShowEol() const noexcept { return showEol_; }
    void toggleShowEol();
    bool isShowLineNumbers() const noexcept { return showLineNumbers_; }
    void toggleShowLineNumbers();
    bool isShowIndentGuides() const noexcept { return showIndentGuides_; }
    void toggleShowIndentGuides();
    bool isShowFoldMargin() const noexcept { return showFoldMargin_; }
    void toggleShowFoldMargin();
    bool isShowLongLineGuide() const noexcept { return showLongLineGuide_; }
    void toggleShowLongLineGuide();
    void setFollowSelectionChecked(bool enabled);
    void adjustZoom(int delta);
    void resetZoom();

    // Buffer options (read-only, encoding, EOL, indentation, language)
    bool isReadOnly() const;
    void setReadOnly(bool ro);
    T27::TextEncoding activeEncoding() const;
    void setEncoding(T27::TextEncoding enc);
    Scintilla::EndOfLine activeEol() const;
    void setEolMode(Scintilla::EndOfLine eol);
    void convertEols(Scintilla::EndOfLine eol);
    bool useTabs() const noexcept { return useTabs_; }
    void setUseTabs(bool useTabs);
    int tabWidth() const noexcept { return tabWidth_; }
    void setTabWidth(int width);
    std::string activeLexer() const;
    void setLanguage(const std::string& lexerName);

    // SciTE editing & code operations
    void undo();
    void redo();
    void cut();
    void copy();
    void paste();
    void selectAll();
    void duplicateSelectionOrLine();
    void deleteCurrentLine();
    void moveSelectedLines(bool up);
    void transposeLine();
    void toggleBlockComment();
    void toggleStreamComment();
    void changeCase(bool upper);
    void joinLines();
    void splitLines();
    void reverseSelectedLines();
    void stripTrailingWhitespace();
    void toggleCurrentFold();
    void toggleAllFolds();

    // Navigation & bookmarks
    void matchBrace(bool selectToBrace);
    void selectionAddNext();
    void toggleBookmark();
    void nextBookmark();
    void prevBookmark();
    void clearBookmarks();

    // SciTE-grade Search, Replace, Mark All, and Filter Lines
    std::string selectedTextUtf8() const;
    bool findMatch(const EditorFindState& state, bool forward, std::wstring* statusOut = nullptr);
    bool replaceCurrent(const EditorFindState& state, std::wstring* statusOut = nullptr);
    int replaceAll(const EditorFindState& state, std::wstring* statusOut = nullptr);
    int markAllMatches(const EditorFindState& state, std::wstring* statusOut = nullptr);
    int filterMatchingLines(const EditorFindState& state, std::wstring* statusOut = nullptr);
    void clearLineFilter(std::wstring* statusOut = nullptr);
    void gotoLine(int oneBasedLine);

    // Callbacks to MainWindow
    std::function<void()> onTabsChanged;
    std::function<void()> onLastTabClosed;
    std::function<void()> onFocused;
    std::function<void()> onRequestFind;
    std::function<void()> onRequestReplace;
    std::function<void()> onRequestOutput;
    std::function<void(bool)> onFollowSelectionToggled;

private:
    static constexpr std::uint64_t kLargeFileThresholdBytes = 20ull * 1024ull * 1024ull;

    void buildChrome();
    std::shared_ptr<T27::DocumentTab> createTabInstance();
    void configureEditor(T27::DocumentTab& tab);
    void mountActiveTab();
    void updateStatusBar();
    void updateLineNumberMargin(Scintilla::ScintillaCall& sci);
    void removeTabImmediately(std::size_t index);
    static Scintilla::FindOption buildFindFlags(const EditorFindState& state) noexcept;
    static std::string effectivePattern(const EditorFindState& state, const std::string& raw);

    winrt::Microsoft::UI::Xaml::Controls::Grid hostGrid_{nullptr};
    winrt::Microsoft::UI::Dispatching::DispatcherQueue dispatcher_{nullptr};
    HWND ownerHwnd_ = nullptr;

    winrt::Microsoft::UI::Xaml::Controls::Grid viewportGrid_{nullptr};
    winrt::Microsoft::UI::Xaml::Controls::Primitives::ToggleButton wrapButton_{nullptr};
    winrt::Microsoft::UI::Xaml::Controls::Primitives::ToggleButton followSelectionButton_{nullptr};
    winrt::Microsoft::UI::Xaml::Controls::Button clearFilterButton_{nullptr};
    winrt::Microsoft::UI::Xaml::Controls::TextBlock statusLeftText_{nullptr};
    winrt::Microsoft::UI::Xaml::Controls::TextBlock statusRightText_{nullptr};
    winrt::Microsoft::UI::Xaml::Controls::Border filteredBadge_{nullptr};
    winrt::Microsoft::UI::Xaml::Controls::TextBlock filteredBadgeText_{nullptr};
    winrt::Microsoft::UI::Xaml::Controls::Border largeFileBadge_{nullptr};

    std::vector<std::shared_ptr<T27::DocumentTab>> tabs_;
    std::size_t activeIndex_ = 0;

    T27::Base16Palette activeTheme_ = T27::FindThemeById("tomorrow-night");
    std::string fontFamily_ = "Consolas";
    int fontSizePt_ = 11;
    int zoomLevel_ = 0;
    bool wordWrap_ = false;
    bool showWhitespace_ = false;
    bool showEol_ = false;
    bool showLineNumbers_ = true;
    bool showIndentGuides_ = false;
    bool showFoldMargin_ = false;
    bool showLongLineGuide_ = false;
    bool useTabs_ = false;
    int tabWidth_ = 4;
    bool isShutdown_ = false;
    std::shared_ptr<std::atomic<bool>> alive_ = std::make_shared<std::atomic<bool>>(true);
};

} // namespace blitter::editor
