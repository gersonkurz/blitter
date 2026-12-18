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
    HANDLE stopEvt = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (stopEvt == nullptr) {
        return false;
    }
    stopEvent_ = stopEvt;
    handler_ = std::move(handler);
    pipeName_ = pipeName;
    running_.store(true, std::memory_order_relaxed);

    thread_ = std::thread([this, stopEvt]() {
        HANDLE ioEvt = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        if (ioEvt == nullptr) {
            return;
        }

        while (running_.load(std::memory_order_relaxed)) {
            HANDLE pipe = CreateNamedPipeW(
                pipeName_.c_str(),
                PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED,
                PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS,
                PIPE_UNLIMITED_INSTANCES,
                65536,
                65536,
                0,
                nullptr);

            if (pipe == INVALID_HANDLE_VALUE) {
                break;
            }

            ResetEvent(ioEvt);
            OVERLAPPED ov{};
            ov.hEvent = ioEvt;
            BOOL connected = ConnectNamedPipe(pipe, &ov);
            if (!connected) {
                const DWORD err = GetLastError();
                if (err == ERROR_PIPE_CONNECTED) {
                    connected = TRUE;
                } else if (err == ERROR_IO_PENDING) {
                    HANDLE handles[2] = {stopEvt, ioEvt};
                    const DWORD wait = WaitForMultipleObjects(2, handles, FALSE, INFINITE);
                    if (wait == WAIT_OBJECT_0 + 1) {
                        DWORD transferred = 0;
                        connected = GetOverlappedResult(pipe, &ov, &transferred, FALSE);
                    } else {
                        CancelIoEx(pipe, &ov);
                        DWORD transferred = 0;
                        GetOverlappedResult(pipe, &ov, &transferred, TRUE);
                        CloseHandle(pipe);
                        break;
                    }
                }
            }

            if (!connected || !running_.load(std::memory_order_relaxed)) {
                CloseHandle(pipe);
                continue;
            }

            std::string buffer;
            char chunk[4096];
            while (running_.load(std::memory_order_relaxed)) {
                ResetEvent(ioEvt);
                OVERLAPPED readOv{};
                readOv.hEvent = ioEvt;
                DWORD bytesRead = 0;
                BOOL readOk = ReadFile(pipe, chunk, sizeof(chunk), &bytesRead, &readOv);
                if (!readOk) {
                    const DWORD err = GetLastError();
                    if (err == ERROR_IO_PENDING) {
                        HANDLE handles[2] = {stopEvt, ioEvt};
                        const DWORD wait = WaitForMultipleObjects(2, handles, FALSE, INFINITE);
                        if (wait == WAIT_OBJECT_0 + 1) {
                            readOk = GetOverlappedResult(pipe, &readOv, &bytesRead, FALSE);
                        } else {
                            CancelIoEx(pipe, &readOv);
                            DWORD transferred = 0;
                            GetOverlappedResult(pipe, &readOv, &transferred, TRUE);
                            break;
                        }
                    } else {
                        break;
                    }
                }
                if (!readOk || bytesRead == 0) {
                    break;
                }

                buffer.append(chunk, bytesRead);
                std::size_t nl = 0;
                while ((nl = buffer.find('\n')) != std::string::npos) {
                    std::string line = buffer.substr(0, nl);
                    buffer.erase(0, nl + 1);
                    if (!line.empty() && line.back() == '\r') {
                        line.pop_back();
                    }
                    if (!line.empty() && handler_ && running_.load(std::memory_order_relaxed)) {
                        std::string resp = handler_(line);
                        if (!resp.empty()) {
                            resp.push_back('\n');
                            ResetEvent(ioEvt);
                            OVERLAPPED writeOv{};
                            writeOv.hEvent = ioEvt;
                            DWORD written = 0;
                            BOOL writeOk = WriteFile(pipe, resp.data(), static_cast<DWORD>(resp.size()), &written, &writeOv);
                            if (!writeOk && GetLastError() == ERROR_IO_PENDING) {
                                HANDLE handles[2] = {stopEvt, ioEvt};
                                const DWORD wait = WaitForMultipleObjects(2, handles, FALSE, INFINITE);
                                if (wait == WAIT_OBJECT_0 + 1) {
                                    GetOverlappedResult(pipe, &writeOv, &written, FALSE);
                                } else {
                                    CancelIoEx(pipe, &writeOv);
                                    DWORD transferred = 0;
                                    GetOverlappedResult(pipe, &writeOv, &transferred, TRUE);
                                }
                            }
                        }
                    }
                }
            }

            FlushFileBuffers(pipe);
            DisconnectNamedPipe(pipe);
            CloseHandle(pipe);
        }

        CloseHandle(ioEvt);
    });
    return true;
}

void AutomationServer::stop() {
    running_.store(false, std::memory_order_relaxed);
    if (stopEvent_ != nullptr) {
        SetEvent(static_cast<HANDLE>(stopEvent_));
    }
    if (thread_.joinable()) {
        thread_.join();
    }
    if (stopEvent_ != nullptr) {
        CloseHandle(static_cast<HANDLE>(stopEvent_));
        stopEvent_ = nullptr;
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
