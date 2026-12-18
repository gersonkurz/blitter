#include "pch.h"
#include "App.xaml.h"
#include "MainWindow.xaml.h"
#include "blitter/core/AutomationPipe.hpp"

#include <algorithm>
#include <mutex>

using namespace winrt;
using namespace Microsoft::UI::Xaml;

namespace winrt::BlitterApp::implementation {

namespace {

struct AutomationHost {
    std::mutex mutex;
    std::vector<winrt::weak_ref<MainWindow>> windows;
    winrt::weak_ref<MainWindow> activeWindow;
    HANDLE stopEvent = nullptr;
    blitter::core::AutomationServer server;
    bool started = false;

    void registerWindow(winrt::com_ptr<MainWindow> const& win) {
        winrt::weak_ref<MainWindow> weak = win->get_weak();
        bool shouldStart = false;
        HANDLE evt = nullptr;
        {
            std::lock_guard lock(mutex);
            windows.push_back(weak);
            activeWindow = weak;
            if (!started) {
                stopEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
                evt = stopEvent;
                started = true;
                shouldStart = true;
            }
        }
        win->Activated([this, weak](auto&&, WindowActivatedEventArgs const& args) {
            if (args.WindowActivationState() != WindowActivationState::Deactivated) {
                std::lock_guard lock(mutex);
                activeWindow = weak;
            }
        });
        if (shouldStart) {
            server.start([this, evt](const std::string& line) {
                winrt::com_ptr<MainWindow> target;
                {
                    std::lock_guard lock(mutex);
                    target = activeWindow.get();
                    if (!target) {
                        for (auto it = windows.rbegin(); it != windows.rend(); ++it) {
                            if (auto strong = it->get()) {
                                target = strong;
                                break;
                            }
                        }
                    }
                }
                if (!target) {
                    return std::string(R"({"jsonrpc":"2.0","id":null,"error":{"code":-32000,"message":"No active Blitter window"}})");
                }
                return target->handleAutomationRequest(line, evt);
            });
        }
    }

    void unregisterWindow(MainWindow* raw) {
        bool shouldStop = false;
        HANDLE evtToClose = nullptr;
        {
            std::lock_guard lock(mutex);
            windows.erase(
                std::remove_if(windows.begin(), windows.end(), [raw](const auto& w) {
                    auto strong = w.get();
                    return !strong || strong.get() == raw;
                }),
                windows.end());
            if (auto act = activeWindow.get(); !act || act.get() == raw) {
                activeWindow = windows.empty() ? winrt::weak_ref<MainWindow>{} : windows.back();
            }
            if (windows.empty() && started) {
                started = false;
                shouldStop = true;
                evtToClose = stopEvent;
                stopEvent = nullptr;
                if (evtToClose != nullptr) {
                    SetEvent(evtToClose);
                }
            }
        }
        if (shouldStop) {
            server.stop();
            if (evtToClose != nullptr) {
                CloseHandle(evtToClose);
            }
        }
    }
};

AutomationHost& automationHost() {
    static AutomationHost host;
    return host;
}

} // namespace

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
    auto win = make_self<MainWindow>();
    Window projected = *win;
    openWindows().push_back(projected);
    automationHost().registerWindow(win);
    MainWindow* rawPtr = win.get();
    projected.Closed([raw = projected, rawPtr](auto&&, auto&&) {
        automationHost().unregisterWindow(rawPtr);
        auto& list = openWindows();
        list.erase(std::remove(list.begin(), list.end(), raw), list.end());
    });
    projected.Activate();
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
