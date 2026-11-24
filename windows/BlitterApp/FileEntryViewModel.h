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
        double fontSize)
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
          fontSize_(fontSize) {}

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
};

} // namespace winrt::BlitterApp::implementation

namespace winrt::BlitterApp::factory_implementation {

struct FileEntryViewModel : FileEntryViewModelT<FileEntryViewModel, implementation::FileEntryViewModel> {};

} // namespace winrt::BlitterApp::factory_implementation
