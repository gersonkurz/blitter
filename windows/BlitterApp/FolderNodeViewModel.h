#pragma once

#include "FolderNodeViewModel.g.h"

namespace winrt::BlitterApp::implementation {

struct FolderNodeViewModel : FolderNodeViewModelT<FolderNodeViewModel> {
    FolderNodeViewModel(
        hstring const& name,
        hstring const& fullPath,
        hstring const& glyph,
        bool hasUnrealizedChildren,
        double fontSize,
        Microsoft::UI::Xaml::Media::FontFamily const& fontFamily)
        : name_(name),
          fullPath_(fullPath),
          glyph_(glyph),
          hasUnrealizedChildren_(hasUnrealizedChildren),
          fontSize_(fontSize),
          fontFamily_(fontFamily),
          children_(single_threaded_observable_vector<BlitterApp::FolderNodeViewModel>()) {}

    hstring Name() const noexcept { return name_; }
    hstring FullPath() const noexcept { return fullPath_; }
    hstring Glyph() const noexcept { return glyph_; }

    bool HasUnrealizedChildren() const noexcept { return hasUnrealizedChildren_; }
    void HasUnrealizedChildren(bool value) {
        if (hasUnrealizedChildren_ != value) {
            hasUnrealizedChildren_ = value;
            raiseChanged(L"HasUnrealizedChildren");
        }
    }

    bool IsExpanded() const noexcept { return isExpanded_; }
    void IsExpanded(bool value) {
        if (isExpanded_ != value) {
            isExpanded_ = value;
            raiseChanged(L"IsExpanded");
        }
    }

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

    Windows::Foundation::Collections::IObservableVector<BlitterApp::FolderNodeViewModel> Children() const noexcept { return children_; }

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
    hstring fullPath_;
    hstring glyph_;
    bool hasUnrealizedChildren_ = true;
    bool isExpanded_ = false;
    double fontSize_ = 13.0;
    Microsoft::UI::Xaml::Media::FontFamily fontFamily_{nullptr};
    Windows::Foundation::Collections::IObservableVector<BlitterApp::FolderNodeViewModel> children_;
    event<Microsoft::UI::Xaml::Data::PropertyChangedEventHandler> propertyChanged_;
};

} // namespace winrt::BlitterApp::implementation

namespace winrt::BlitterApp::factory_implementation {

struct FolderNodeViewModel : FolderNodeViewModelT<FolderNodeViewModel, implementation::FolderNodeViewModel> {};

} // namespace winrt::BlitterApp::factory_implementation
