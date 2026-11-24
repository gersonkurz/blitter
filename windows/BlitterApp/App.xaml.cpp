#include "pch.h"
#include "App.xaml.h"
#include "MainWindow.xaml.h"

#include <algorithm>

using namespace winrt;
using namespace Microsoft::UI::Xaml;

namespace winrt::BlitterApp::implementation {

std::vector<Window>& App::openWindows() {
    static std::vector<Window> windows;
    return windows;
}

App::App() {
    InitializeComponent();
}

void App::OpenNewWindow() {
    auto win = make<MainWindow>();
    openWindows().push_back(win);
    win.Closed([raw = win](auto&&, auto&&) {
        auto& list = openWindows();
        list.erase(std::remove(list.begin(), list.end(), raw), list.end());
    });
    win.Activate();
}

void App::OnLaunched(LaunchActivatedEventArgs const&) {
    OpenNewWindow();
}

} // namespace winrt::BlitterApp::implementation

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
    winrt::init_apartment(winrt::apartment_type::single_threaded);
    ::winrt::Microsoft::UI::Xaml::Application::Start(
        [](auto&&) {
            ::winrt::make<::winrt::BlitterApp::implementation::App>();
        });
    return 0;
}
