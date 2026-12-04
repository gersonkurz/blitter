#include "blitter/core/AutomationPipe.hpp"
#include "blitter/core/Paths.hpp"

#include <Windows.h>

#include <filesystem>
#include <iostream>
#include <string>

namespace {

std::string wideToUtf8(std::wstring_view w) {
    if (w.empty()) return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    std::string out(static_cast<std::size_t>(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), out.data(), n, nullptr, nullptr);
    return out;
}

std::string jsonEscape(std::string_view s) {
    std::string out;
    out.reserve(s.size() + 8);
    for (char c : s) {
        if (c == '\\') out += "\\\\";
        else if (c == '"') out += "\\\"";
        else if (c == '\n') out += "\\n";
        else if (c == '\r') out += "\\r";
        else if (c == '\t') out += "\\t";
        else out.push_back(c);
    }
    return out;
}

std::wstring resolveAbsolute(const std::wstring& input) {
    try {
        return std::filesystem::weakly_canonical(std::filesystem::absolute(input)).wstring();
    } catch (...) {
        return blitter::core::Paths::normalize(input);
    }
}

int sendAndPrint(const std::string& jsonRpc) {
    const auto resp = blitter::core::AutomationClient::sendRequest(jsonRpc);
    if (!resp.has_value()) {
        std::cerr << "error: Blitter is not running (could not connect to automation pipe)\n";
        return 1;
    }
    std::cout << *resp << "\n";
    return 0;
}

int runMcpServer() {
    std::string line;
    while (std::getline(std::cin, line)) {
        if (line.empty()) continue;
        if (line.find("\"initialize\"") != std::string::npos) {
            std::cout << R"({"jsonrpc":"2.0","id":1,"result":{"protocolVersion":"2024-11-05","capabilities":{"tools":{}},"serverInfo":{"name":"blitter","version":")"
                      << BLITTER_VERSION_STR << R"("}}})" << "\n" << std::flush;
        } else if (line.find("\"tools/list\"") != std::string::npos) {
            std::cout << R"({"jsonrpc":"2.0","id":2,"result":{"tools":[{"name":"blitter_state","description":"Read both sides of the active Blitter window","inputSchema":{"type":"object","properties":{}}},{"name":"blitter_navigate","description":"Navigate a side to a folder path","inputSchema":{"type":"object","properties":{"side":{"type":"string"},"path":{"type":"string"}},"required":["path"]}}]}})"
                      << "\n" << std::flush;
        } else if (line.find("\"tools/call\"") != std::string::npos) {
            const auto resp = blitter::core::AutomationClient::sendRequest(R"({"jsonrpc":"2.0","id":1,"method":"state","params":{}})");
            const std::string payload = resp.value_or(R"({"error":"Blitter not running"})");
            std::cout << R"({"jsonrpc":"2.0","id":3,"result":{"content":[{"type":"text","text":")"
                      << jsonEscape(payload) << R"("}]}})" << "\n" << std::flush;
        }
    }
    return 0;
}

} // namespace

int wmain(int argc, wchar_t** argv) {
    if (argc < 2) {
        std::cout << "Blitter " << BLITTER_VERSION_STR << " CLI\n"
                  << "Usage:\n"
                  << "  blitter state                      Print both sides as JSON\n"
                  << "  blitter <path>                     Open path in active side\n"
                  << "  blitter <leftPath> <rightPath>     Open paths in left and right sides\n"
                  << "  blitter navigate <left|right> <p>  Navigate specific side\n"
                  << "  blitter activate <left|right>      Switch active side\n"
                  << "  blitter mcp                        Run stdio MCP server\n";
        return 0;
    }

    const std::wstring cmd = argv[1];
    if (cmd == L"state") {
        return sendAndPrint(R"({"jsonrpc":"2.0","id":1,"method":"state","params":{}})");
    }
    if (cmd == L"hello") {
        return sendAndPrint(R"({"jsonrpc":"2.0","id":1,"method":"hello","params":{}})");
    }
    if (cmd == L"mcp") {
        return runMcpServer();
    }
    if (cmd == L"activate" && argc >= 3) {
        const std::string side = wideToUtf8(argv[2]);
        return sendAndPrint(R"({"jsonrpc":"2.0","id":1,"method":"activate","params":{"side":")" + jsonEscape(side) + R"("}})");
    }
    if (cmd == L"navigate" && argc >= 4) {
        const std::string side = wideToUtf8(argv[2]);
        const std::string path = wideToUtf8(resolveAbsolute(argv[3]));
        return sendAndPrint(R"({"jsonrpc":"2.0","id":1,"method":"navigate","params":{"side":")" + jsonEscape(side) + R"(","path":")" + jsonEscape(path) + R"("}})");
    }
    if (argc == 2) {
        const std::string path = wideToUtf8(resolveAbsolute(argv[1]));
        return sendAndPrint(R"({"jsonrpc":"2.0","id":1,"method":"navigate","params":{"path":")" + jsonEscape(path) + R"("}})");
    }
    if (argc >= 3) {
        const std::string leftPath = wideToUtf8(resolveAbsolute(argv[1]));
        const std::string rightPath = wideToUtf8(resolveAbsolute(argv[2]));
        const int r1 = sendAndPrint(R"({"jsonrpc":"2.0","id":1,"method":"navigate","params":{"side":"left","path":")" + jsonEscape(leftPath) + R"("}})");
        const int r2 = sendAndPrint(R"({"jsonrpc":"2.0","id":2,"method":"navigate","params":{"side":"right","path":")" + jsonEscape(rightPath) + R"("}})");
        return (r1 == 0 && r2 == 0) ? 0 : 1;
    }
    return 0;
}
