#pragma once

#include <atomic>
#include <functional>
#include <optional>
#include <string>
#include <thread>

namespace blitter::core {

/// Line-delimited JSON-RPC 2.0 transport over a private per-user Windows Named Pipe.
class AutomationServer {
public:
    using Handler = std::function<std::string(const std::string& requestLine)>;

    AutomationServer() = default;
    ~AutomationServer();

    AutomationServer(const AutomationServer&) = delete;
    AutomationServer& operator=(const AutomationServer&) = delete;

    static std::wstring defaultPipeName();

    bool start(Handler handler, const std::wstring& pipeName = defaultPipeName());
    void stop();

private:
    std::atomic<bool> running_{false};
    void* stopEvent_ = nullptr;
    std::wstring pipeName_;
    Handler handler_;
    std::thread thread_;
};

struct AutomationClient {
    static std::optional<std::string> sendRequest(
        const std::string& requestLine,
        const std::wstring& pipeName = AutomationServer::defaultPipeName());
};

} // namespace blitter::core
