#include "blitter/core/GitProcess.hpp"

#include <Windows.h>

#include <cwchar>
#include <string_view>
#include <thread>
#include <vector>

namespace blitter::core {

namespace {

std::wstring quoteArg(const std::wstring& arg) {
    if (arg.empty()) {
        return L"\"\"";
    }
    if (arg.find_first_of(L" \t\"") == std::wstring::npos) {
        return arg;
    }
    std::wstring out = L"\"";
    int backslashes = 0;
    for (wchar_t c : arg) {
        if (c == L'\\') {
            ++backslashes;
        } else if (c == L'"') {
            out.append(static_cast<std::size_t>(backslashes * 2 + 1), L'\\');
            out.push_back(L'"');
            backslashes = 0;
        } else {
            out.append(static_cast<std::size_t>(backslashes), L'\\');
            out.push_back(c);
            backslashes = 0;
        }
    }
    out.append(static_cast<std::size_t>(backslashes * 2), L'\\');
    out.push_back(L'"');
    return out;
}

void drainPipe(HANDLE pipe, std::string& target) {
    char buf[4096];
    DWORD read = 0;
    while (ReadFile(pipe, buf, sizeof(buf), &read, nullptr) && read > 0) {
        target.append(buf, read);
    }
}

/// Builds a child Unicode environment block with GIT_TERMINAL_PROMPT=0 without
/// mutating the process-wide environment from background threads.
std::vector<wchar_t> buildGitEnvironmentBlock() {
    std::vector<wchar_t> block;
    LPWCH env = GetEnvironmentStringsW();
    if (env != nullptr) {
        const wchar_t* p = env;
        while (*p != L'\0') {
            const std::wstring_view entry(p);
            const std::size_t eq = entry.find(L'=');
            bool isGitTerminalPrompt = false;
            if (eq != std::wstring_view::npos && eq == 19) {
                isGitTerminalPrompt = (_wcsnicmp(entry.data(), L"GIT_TERMINAL_PROMPT", 19) == 0);
            }
            if (!isGitTerminalPrompt) {
                block.insert(block.end(), entry.begin(), entry.end());
                block.push_back(L'\0');
            }
            p += entry.size() + 1;
        }
        FreeEnvironmentStringsW(env);
    }
    constexpr std::wstring_view kPrompt = L"GIT_TERMINAL_PROMPT=0";
    block.insert(block.end(), kPrompt.begin(), kPrompt.end());
    block.push_back(L'\0');
    block.push_back(L'\0');
    return block;
}

} // namespace

std::optional<std::wstring> GitProcess::findGitExecutable() {
    wchar_t buf[MAX_PATH]{};
    const DWORD n = SearchPathW(nullptr, L"git.exe", nullptr, MAX_PATH, buf, nullptr);
    if (n > 0 && n < MAX_PATH) {
        return std::wstring(buf, n);
    }
    static constexpr const wchar_t* kFallbacks[] = {
        L"C:\\Program Files\\Git\\cmd\\git.exe",
        L"C:\\Program Files (x86)\\Git\\cmd\\git.exe",
    };
    for (const wchar_t* path : kFallbacks) {
        const DWORD attrs = GetFileAttributesW(path);
        if (attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_DIRECTORY) == 0) {
            return std::wstring(path);
        }
    }
    return std::nullopt;
}

GitCommandResult GitProcess::run(
    const std::wstring& workingDirectory,
    const std::vector<std::wstring>& arguments,
    const CancellationFlag* cancel) {
    GitCommandResult result;
    if (cancel && cancel->isCancelled()) {
        result.cancelled = true;
        return result;
    }

    const auto gitExe = findGitExecutable();
    if (!gitExe.has_value()) {
        result.stderrUtf8 = "git.exe not found";
        return result;
    }

    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;

    HANDLE outRead = nullptr, outWrite = nullptr;
    HANDLE errRead = nullptr, errWrite = nullptr;
    if (!CreatePipe(&outRead, &outWrite, &sa, 0)) {
        return result;
    }
    if (!CreatePipe(&errRead, &errWrite, &sa, 0)) {
        CloseHandle(outRead);
        CloseHandle(outWrite);
        return result;
    }
    SetHandleInformation(outRead, HANDLE_FLAG_INHERIT, 0);
    SetHandleInformation(errRead, HANDLE_FLAG_INHERIT, 0);

    std::wstring cmdLine = quoteArg(*gitExe);
    for (const auto& arg : arguments) {
        cmdLine.push_back(L' ');
        cmdLine.append(quoteArg(arg));
    }

    // Ensure git never hangs waiting for terminal credentials, without mutating process env.
    auto envBlock = buildGitEnvironmentBlock();

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    si.hStdOutput = outWrite;
    si.hStdError = errWrite;
    si.hStdInput = GetStdHandle(STD_INPUT_HANDLE);

    PROCESS_INFORMATION pi{};
    const BOOL ok = CreateProcessW(
        nullptr,
        cmdLine.data(),
        nullptr,
        nullptr,
        TRUE,
        CREATE_NO_WINDOW | CREATE_UNICODE_ENVIRONMENT,
        envBlock.data(),
        workingDirectory.empty() ? nullptr : workingDirectory.c_str(),
        &si,
        &pi);

    CloseHandle(outWrite);
    CloseHandle(errWrite);

    if (!ok) {
        CloseHandle(outRead);
        CloseHandle(errRead);
        result.stderrUtf8 = "Failed to launch git.exe";
        return result;
    }

    result.launched = true;

    std::thread outThread(drainPipe, outRead, std::ref(result.stdoutUtf8));
    std::thread errThread(drainPipe, errRead, std::ref(result.stderrUtf8));

    while (WaitForSingleObject(pi.hProcess, 50) == WAIT_TIMEOUT) {
        if (cancel && cancel->isCancelled()) {
            TerminateProcess(pi.hProcess, 1);
            WaitForSingleObject(pi.hProcess, 5000);
            result.cancelled = true;
            break;
        }
    }

    DWORD exitCode = 0;
    GetExitCodeProcess(pi.hProcess, &exitCode);
    result.exitCode = static_cast<int>(exitCode);

    if (result.cancelled) {
        CancelSynchronousIo(static_cast<HANDLE>(outThread.native_handle()));
        CancelSynchronousIo(static_cast<HANDLE>(errThread.native_handle()));
    }

    outThread.join();
    errThread.join();

    CloseHandle(outRead);
    CloseHandle(errRead);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return result;
}

} // namespace blitter::core
