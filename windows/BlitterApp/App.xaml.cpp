#include "pch.h"
#include "App.xaml.h"
#include "MainWindow.xaml.h"
#include "blitter/core/AutomationPipe.hpp"

#include <algorithm>

using namespace winrt;
using namespace Microsoft::UI::Xaml;

namespace winrt::BlitterApp::implementation {

std::vector<Window>& App::openWindows() {
    static std::vector<Window> windows;
    return windows;
}

bool& App::selfTestMode() noexcept {
    static bool flag = false;
    return flag;
}

int& App::selfTestExitCode() noexcept {
    static int code = 1;
    return code;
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

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR lpCmdLine, int) {
    // Handle Windows Taskbar Jump List clicks: "--focus-window <key>" forwards over the Named Pipe
    if (lpCmdLine && lpCmdLine[0] != L'\0') {
        std::wstring cmd(lpCmdLine);
        if (cmd.find(L"--selftest") != std::wstring::npos) {
            ::winrt::BlitterApp::implementation::App::selfTestMode() = true;
        }
        const std::wstring flag = L"--focus-window ";
        if (const auto pos = cmd.find(flag); pos != std::wstring::npos) {
            std::wstring key = cmd.substr(pos + flag.size());
            while (!key.empty() && (key.front() == L' ' || key.front() == L'"')) key.erase(key.begin());
            while (!key.empty() && (key.back() == L' ' || key.back() == L'"')) key.pop_back();
            std::string keyUtf8;
            if (!key.empty()) {
                const int n = WideCharToMultiByte(CP_UTF8, 0, key.data(), static_cast<int>(key.size()), nullptr, 0, nullptr, nullptr);
                if (n > 0) {
                    keyUtf8.resize(static_cast<std::size_t>(n));
                    WideCharToMultiByte(CP_UTF8, 0, key.data(), static_cast<int>(key.size()), keyUtf8.data(), n, nullptr, nullptr);
                }
            }
            std::string escaped;
            for (char c : keyUtf8) {
                if (c == '\\') escaped += "\\\\";
                else if (c == '"') escaped += "\\\"";
                else escaped.push_back(c);
            }
            const std::string req = "{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"focus-window\",\"params\":{\"key\":\"" + escaped + "\"}}";
            if (blitter::core::AutomationClient::sendRequest(req).has_value()) {
                return 0;
            }
        }
    }

    SetCurrentProcessExplicitAppUserModelID(L"com.p-nand-q.Blitter");
    winrt::init_apartment(winrt::apartment_type::single_threaded);
    ::winrt::Microsoft::UI::Xaml::Application::Start(
        [](auto&&) {
            ::winrt::make<::winrt::BlitterApp::implementation::App>();
        });
    return ::winrt::BlitterApp::implementation::App::selfTestMode()
        ? ::winrt::BlitterApp::implementation::App::selfTestExitCode()
        : 0;
}
