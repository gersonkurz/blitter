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
        hstring const& gitText,
        Microsoft::UI::Xaml::Media::Brush const& nameBrush,
        bool isFolder,
        bool isHighlighted,
        bool isHidden,
        double fontSize,
        Microsoft::UI::Xaml::Media::FontFamily const& fontFamily,
        Microsoft::UI::Xaml::GridLength sizeColWidth,
        Microsoft::UI::Xaml::GridLength modColWidth,
        Microsoft::UI::Xaml::GridLength kindColWidth,
        Microsoft::UI::Xaml::GridLength gitColWidth)
        : name_(name),
          glyph_(glyph),
          sizeText_(sizeText),
          modifiedText_(modifiedText),
          kindText_(kindText),
          gitText_(gitText),
          nameBrush_(nameBrush),
          isFolder_(isFolder),
          isHighlighted_(isHighlighted),
          isHidden_(isHidden),
          fontSize_(fontSize),
          fontFamily_(fontFamily),
          sizeColWidth_(sizeColWidth),
          modColWidth_(modColWidth),
          kindColWidth_(kindColWidth),
          gitColWidth_(gitColWidth) {}

    hstring Name() const noexcept { return name_; }
    hstring Glyph() const noexcept { return glyph_; }
    hstring SizeText() const noexcept { return sizeText_; }
    hstring ModifiedText() const noexcept { return modifiedText_; }
    hstring KindText() const noexcept { return kindText_; }
    hstring GitText() const noexcept { return gitText_; }
    Microsoft::UI::Xaml::Media::Brush NameBrush() const noexcept { return nameBrush_; }
    bool IsFolder() const noexcept { return isFolder_; }
    bool IsHighlighted() const noexcept { return isHighlighted_; }
    bool IsHidden() const noexcept { return isHidden_; }
    double ItemOpacity() const noexcept { return isHidden_ ? 0.55 : 1.0; }
    double FontSize() const noexcept { return fontSize_; }
    Microsoft::UI::Xaml::Media::FontFamily FontFamily() const noexcept { return fontFamily_; }
    Microsoft::UI::Xaml::GridLength SizeColWidth() const noexcept { return sizeColWidth_; }
    Microsoft::UI::Xaml::GridLength ModColWidth() const noexcept { return modColWidth_; }
    Microsoft::UI::Xaml::GridLength KindColWidth() const noexcept { return kindColWidth_; }
    Microsoft::UI::Xaml::GridLength GitColWidth() const noexcept { return gitColWidth_; }

private:
    hstring name_;
    hstring glyph_;
    hstring sizeText_;
    hstring modifiedText_;
    hstring kindText_;
    hstring gitText_;
    Microsoft::UI::Xaml::Media::Brush nameBrush_{nullptr};
    bool isFolder_ = false;
    bool isHighlighted_ = false;
    bool isHidden_ = false;
    double fontSize_ = 13.0;
    Microsoft::UI::Xaml::Media::FontFamily fontFamily_{nullptr};
    Microsoft::UI::Xaml::GridLength sizeColWidth_{82.0, Microsoft::UI::Xaml::GridUnitType::Pixel};
    Microsoft::UI::Xaml::GridLength modColWidth_{128.0, Microsoft::UI::Xaml::GridUnitType::Pixel};
    Microsoft::UI::Xaml::GridLength kindColWidth_{96.0, Microsoft::UI::Xaml::GridUnitType::Pixel};
    Microsoft::UI::Xaml::GridLength gitColWidth_{84.0, Microsoft::UI::Xaml::GridUnitType::Pixel};
};

} // namespace winrt::BlitterApp::implementation

namespace winrt::BlitterApp::factory_implementation {

struct FileEntryViewModel : FileEntryViewModelT<FileEntryViewModel, implementation::FileEntryViewModel> {};

} // namespace winrt::BlitterApp::factory_implementation
