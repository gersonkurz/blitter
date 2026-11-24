#pragma once

#include "FolderNodeViewModel.g.h"

namespace winrt::BlitterApp::implementation {

struct FolderNodeViewModel : FolderNodeViewModelT<FolderNodeViewModel> {
    FolderNodeViewModel(
        hstring const& name,
        hstring const& fullPath,
        hstring const& glyph,
        bool hasUnrealizedChildren)
        : name_(name),
          fullPath_(fullPath),
          glyph_(glyph),
          hasUnrealizedChildren_(hasUnrealizedChildren),
          children_(single_threaded_observable_vector<BlitterApp::FolderNodeViewModel>()) {}

    hstring Name() const noexcept { return name_; }
    hstring FullPath() const noexcept { return fullPath_; }
    hstring Glyph() const noexcept { return glyph_; }
    bool HasUnrealizedChildren() const noexcept { return hasUnrealizedChildren_; }
    void HasUnrealizedChildren(bool value) noexcept { hasUnrealizedChildren_ = value; }
    Windows::Foundation::Collections::IObservableVector<BlitterApp::FolderNodeViewModel> Children() const noexcept { return children_; }

private:
    hstring name_;
    hstring fullPath_;
    hstring glyph_;
    bool hasUnrealizedChildren_ = true;
    Windows::Foundation::Collections::IObservableVector<BlitterApp::FolderNodeViewModel> children_;
};

} // namespace winrt::BlitterApp::implementation

namespace winrt::BlitterApp::factory_implementation {

struct FolderNodeViewModel : FolderNodeViewModelT<FolderNodeViewModel, implementation::FolderNodeViewModel> {};

} // namespace winrt::BlitterApp::factory_implementation
