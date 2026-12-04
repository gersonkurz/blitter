#pragma once

#include "App.xaml.g.h"

#include <vector>

namespace winrt::BlitterApp::implementation {

struct App : AppT<App> {
    App();
    void OnLaunched(Microsoft::UI::Xaml::LaunchActivatedEventArgs const&);
    static void OpenNewWindow();

private:
    static std::vector<Microsoft::UI::Xaml::Window>& openWindows();
};

} // namespace winrt::BlitterApp::implementation
