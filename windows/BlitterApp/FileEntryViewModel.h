#pragma once

#include "FileEntryViewModel.g.h"

namespace winrt::BlitterApp::implementation {

struct FileEntryViewModel : FileEntryViewModelT<FileEntryViewModel> {
    FileEntryViewModel(
        hstring const& name,
        hstring const& glyph,
        hstring const& sizeText,
        hstring const& modifiedText,
        hstring const& kindText,
        hstring const& attrText,
        hstring const& gitText,
        Microsoft::UI::Xaml::Media::Brush const& nameBrush,
        bool isFolder,
        bool isHighlighted,
        bool isHidden,
        double fontSize,
        Microsoft::UI::Xaml::Media::FontFamily const& fontFamily,
        Microsoft::UI::Xaml::Media::FontFamily const& monoFontFamily,
        double rowMinHeight,
        Microsoft::UI::Xaml::Thickness rowPadding,
        Microsoft::UI::Xaml::GridLength sizeColWidth,
        Microsoft::UI::Xaml::GridLength modColWidth,
        Microsoft::UI::Xaml::GridLength kindColWidth,
        Microsoft::UI::Xaml::GridLength attrColWidth,
        Microsoft::UI::Xaml::GridLength gitColWidth)
        : name_(name),
          editText_(name),
          glyph_(glyph),
          sizeText_(sizeText),
          modifiedText_(modifiedText),
          kindText_(kindText),
          attrText_(attrText),
          gitText_(gitText),
          nameBrush_(nameBrush),
          isFolder_(isFolder),
          isHighlighted_(isHighlighted),
          isHidden_(isHidden),
          fontSize_(fontSize),
          fontFamily_(fontFamily),
          monoFontFamily_(monoFontFamily),
          rowMinHeight_(rowMinHeight),
          rowPadding_(rowPadding),
          sizeColWidth_(sizeColWidth),
          modColWidth_(modColWidth),
          kindColWidth_(kindColWidth),
          attrColWidth_(attrColWidth),
          gitColWidth_(gitColWidth) {}

    hstring Name() const noexcept { return name_; }
    hstring Glyph() const noexcept { return glyph_; }
    hstring SizeText() const noexcept { return sizeText_; }
    hstring ModifiedText() const noexcept { return modifiedText_; }
    hstring KindText() const noexcept { return kindText_; }
    hstring AttrText() const noexcept { return attrText_; }
    hstring GitText() const noexcept { return gitText_; }
    Microsoft::UI::Xaml::Media::Brush NameBrush() const noexcept { return nameBrush_; }
    bool IsFolder() const noexcept { return isFolder_; }
    bool IsHighlighted() const noexcept { return isHighlighted_; }
    bool IsHidden() const noexcept { return isHidden_; }
    double ItemOpacity() const noexcept { return isHidden_ ? 0.55 : 1.0; }
    double FontSize() const noexcept { return fontSize_; }
    void FontSize(double value) {
        if (fontSize_ != value) {
            fontSize_ = value;
            raiseChanged(L"FontSize");
        }
    }
    Microsoft::UI::Xaml::Media::FontFamily FontFamily() const noexcept { return fontFamily_; }
    void FontFamily(Microsoft::UI::Xaml::Media::FontFamily const& value) {
        fontFamily_ = value;
        raiseChanged(L"FontFamily");
    }
    Microsoft::UI::Xaml::Media::FontFamily MonoFontFamily() const noexcept { return monoFontFamily_; }
    void MonoFontFamily(Microsoft::UI::Xaml::Media::FontFamily const& value) {
        monoFontFamily_ = value;
        raiseChanged(L"MonoFontFamily");
    }
    double RowMinHeight() const noexcept { return rowMinHeight_; }
    void RowMinHeight(double value) {
        if (rowMinHeight_ != value) {
            rowMinHeight_ = value;
            raiseChanged(L"RowMinHeight");
        }
    }
    Microsoft::UI::Xaml::Thickness RowPadding() const noexcept { return rowPadding_; }
    void RowPadding(Microsoft::UI::Xaml::Thickness value) {
        if (rowPadding_.Left != value.Left || rowPadding_.Top != value.Top ||
            rowPadding_.Right != value.Right || rowPadding_.Bottom != value.Bottom) {
            rowPadding_ = value;
            raiseChanged(L"RowPadding");
        }
    }
    Windows::UI::Text::FontWeight NameFontWeight() const noexcept {
        return isHighlighted_ ? Windows::UI::Text::FontWeights::Bold() : Windows::UI::Text::FontWeights::Normal();
    }

    bool IsEditing() const noexcept { return isEditing_; }
    void IsEditing(bool value) {
        if (isEditing_ != value) {
            isEditing_ = value;
            raiseChanged(L"IsEditing");
            raiseChanged(L"DisplayVisibility");
            raiseChanged(L"EditVisibility");
        }
    }

    hstring EditText() const noexcept { return editText_; }
    void EditText(hstring const& value) {
        if (editText_ != value) {
            editText_ = value;
            raiseChanged(L"EditText");
        }
    }

    Microsoft::UI::Xaml::Visibility DisplayVisibility() const noexcept {
        return isEditing_ ? Microsoft::UI::Xaml::Visibility::Collapsed : Microsoft::UI::Xaml::Visibility::Visible;
    }
    Microsoft::UI::Xaml::Visibility EditVisibility() const noexcept {
        return isEditing_ ? Microsoft::UI::Xaml::Visibility::Visible : Microsoft::UI::Xaml::Visibility::Collapsed;
    }

    Microsoft::UI::Xaml::GridLength SizeColWidth() const noexcept { return sizeColWidth_; }
    void SizeColWidth(Microsoft::UI::Xaml::GridLength value) {
        sizeColWidth_ = value;
        raiseChanged(L"SizeColWidth");
    }
    Microsoft::UI::Xaml::GridLength ModColWidth() const noexcept { return modColWidth_; }
    void ModColWidth(Microsoft::UI::Xaml::GridLength value) {
        modColWidth_ = value;
        raiseChanged(L"ModColWidth");
    }
    Microsoft::UI::Xaml::GridLength KindColWidth() const noexcept { return kindColWidth_; }
    void KindColWidth(Microsoft::UI::Xaml::GridLength value) {
        kindColWidth_ = value;
        raiseChanged(L"KindColWidth");
    }
    Microsoft::UI::Xaml::GridLength AttrColWidth() const noexcept { return attrColWidth_; }
    void AttrColWidth(Microsoft::UI::Xaml::GridLength value) {
        attrColWidth_ = value;
        raiseChanged(L"AttrColWidth");
    }
    Microsoft::UI::Xaml::GridLength GitColWidth() const noexcept { return gitColWidth_; }
    void GitColWidth(Microsoft::UI::Xaml::GridLength value) {
        gitColWidth_ = value;
        raiseChanged(L"GitColWidth");
    }

    event_token PropertyChanged(Microsoft::UI::Xaml::Data::PropertyChangedEventHandler const& handler) {
        return propertyChanged_.add(handler);
    }
    void PropertyChanged(event_token const& token) noexcept {
        propertyChanged_.remove(token);
    }

private:
    void raiseChanged(wchar_t const* prop) {
        propertyChanged_(*this, Microsoft::UI::Xaml::Data::PropertyChangedEventArgs(prop));
    }

    hstring name_;
    hstring editText_;
    hstring glyph_;
    hstring sizeText_;
    hstring modifiedText_;
    hstring kindText_;
    hstring attrText_;
    hstring gitText_;
    Microsoft::UI::Xaml::Media::Brush nameBrush_{nullptr};
    bool isFolder_ = false;
    bool isHighlighted_ = false;
    bool isHidden_ = false;
    bool isEditing_ = false;
    double fontSize_ = 13.0;
    Microsoft::UI::Xaml::Media::FontFamily fontFamily_{nullptr};
    Microsoft::UI::Xaml::Media::FontFamily monoFontFamily_{nullptr};
    double rowMinHeight_ = 24.0;
    Microsoft::UI::Xaml::Thickness rowPadding_{8.0, 2.0, 8.0, 2.0};
    Microsoft::UI::Xaml::GridLength sizeColWidth_{82.0, Microsoft::UI::Xaml::GridUnitType::Pixel};
    Microsoft::UI::Xaml::GridLength modColWidth_{128.0, Microsoft::UI::Xaml::GridUnitType::Pixel};
    Microsoft::UI::Xaml::GridLength kindColWidth_{96.0, Microsoft::UI::Xaml::GridUnitType::Pixel};
    Microsoft::UI::Xaml::GridLength attrColWidth_{0.0, Microsoft::UI::Xaml::GridUnitType::Pixel};
    Microsoft::UI::Xaml::GridLength gitColWidth_{84.0, Microsoft::UI::Xaml::GridUnitType::Pixel};
    event<Microsoft::UI::Xaml::Data::PropertyChangedEventHandler> propertyChanged_;
};

} // namespace winrt::BlitterApp::implementation

namespace winrt::BlitterApp::factory_implementation {

struct FileEntryViewModel : FileEntryViewModelT<FileEntryViewModel, implementation::FileEntryViewModel> {};

} // namespace winrt::BlitterApp::factory_implementation
