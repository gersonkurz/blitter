#include "blitter/core/AutomationPipe.hpp"

#include <Windows.h>

namespace blitter::core {

AutomationServer::~AutomationServer() {
    stop();
}

std::wstring AutomationServer::defaultPipeName() {
    wchar_t overrideBuf[MAX_PATH]{};
    const DWORD overrideLen = GetEnvironmentVariableW(L"BLITTER_PIPE", overrideBuf, MAX_PATH);
    if (overrideLen > 0 && overrideLen < MAX_PATH) {
        return std::wstring(overrideBuf, overrideLen);
    }
    wchar_t userBuf[256]{};
    DWORD userLen = static_cast<DWORD>(std::size(userBuf));
    std::wstring user = L"default";
    if (GetUserNameW(userBuf, &userLen) && userLen > 1) {
        user.assign(userBuf, userLen - 1);
    }
    return L"\\\\.\\pipe\\blitter-automation-" + user;
}

bool AutomationServer::start(Handler handler, const std::wstring& pipeName) {
    stop();
    if (!handler || pipeName.empty()) {
        return false;
    }
    handler_ = std::move(handler);
    pipeName_ = pipeName;
    running_.store(true, std::memory_order_relaxed);

    thread_ = std::thread([this]() {
        while (running_.load(std::memory_order_relaxed)) {
            HANDLE pipe = CreateNamedPipeW(
                pipeName_.c_str(),
                PIPE_ACCESS_DUPLEX,
                PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS,
                4,
                65536,
                65536,
                0,
                nullptr);

            if (pipe == INVALID_HANDLE_VALUE) {
                break;
            }

            const BOOL connected = ConnectNamedPipe(pipe, nullptr) ? TRUE : (GetLastError() == ERROR_PIPE_CONNECTED);
            if (!connected || !running_.load(std::memory_order_relaxed)) {
                CloseHandle(pipe);
                continue;
            }

            std::string buffer;
            char chunk[4096];
            DWORD bytesRead = 0;
            while (ReadFile(pipe, chunk, sizeof(chunk), &bytesRead, nullptr) && bytesRead > 0) {
                buffer.append(chunk, bytesRead);
                std::size_t nl = 0;
                while ((nl = buffer.find('\n')) != std::string::npos) {
                    std::string line = buffer.substr(0, nl);
                    buffer.erase(0, nl + 1);
                    if (!line.empty() && line.back() == '\r') {
                        line.pop_back();
                    }
                    if (!line.empty() && handler_) {
                        std::string resp = handler_(line);
                        if (!resp.empty()) {
                            resp.push_back('\n');
                            DWORD written = 0;
                            WriteFile(pipe, resp.data(), static_cast<DWORD>(resp.size()), &written, nullptr);
                        }
                    }
                }
            }

            FlushFileBuffers(pipe);
            DisconnectNamedPipe(pipe);
            CloseHandle(pipe);
        }
    });
    return true;
}

void AutomationServer::stop() {
    if (!running_.exchange(false, std::memory_order_relaxed)) {
        return;
    }
    // Wake the blocking ConnectNamedPipe call by briefly connecting as a client.
    HANDLE wake = CreateFileW(pipeName_.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
    if (wake != INVALID_HANDLE_VALUE) {
        CloseHandle(wake);
    }
    if (thread_.joinable()) {
        thread_.join();
    }
}

std::optional<std::string> AutomationClient::sendRequest(const std::string& requestLine, const std::wstring& pipeName) {
    HANDLE pipe = CreateFileW(pipeName.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
    if (pipe == INVALID_HANDLE_VALUE) {
        return std::nullopt;
    }

    std::string payload = requestLine;
    if (payload.empty() || payload.back() != '\n') {
        payload.push_back('\n');
    }

    DWORD written = 0;
    if (!WriteFile(pipe, payload.data(), static_cast<DWORD>(payload.size()), &written, nullptr)) {
        CloseHandle(pipe);
        return std::nullopt;
    }

    std::string response;
    char chunk[4096];
    DWORD read = 0;
    while (ReadFile(pipe, chunk, sizeof(chunk), &read, nullptr) && read > 0) {
        response.append(chunk, read);
        const auto nl = response.find('\n');
        if (nl != std::string::npos) {
            response.resize(nl);
            if (!response.empty() && response.back() == '\r') {
                response.pop_back();
            }
            break;
        }
    }

    CloseHandle(pipe);
    return response;
}

} // namespace blitter::core
