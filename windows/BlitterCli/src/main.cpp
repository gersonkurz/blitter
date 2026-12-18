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

std::string extractJsonStringField(const std::string& json, const std::string& key) {
    const std::string needle = "\"" + key + "\"";
    std::size_t pos = json.find(needle);
    while (pos != std::string::npos) {
        const auto colon = json.find(':', pos + needle.size());
        if (colon == std::string::npos) return {};
        std::size_t i = colon + 1;
        while (i < json.size() && (json[i] == ' ' || json[i] == '\t')) ++i;
        if (i < json.size() && json[i] == '"') {
            std::string out;
            ++i;
            while (i < json.size()) {
                if (json[i] == '\\' && i + 1 < json.size()) {
                    const char esc = json[++i];
                    if (esc == 'n') out.push_back('\n');
                    else if (esc == 'r') out.push_back('\r');
                    else if (esc == 't') out.push_back('\t');
                    else out.push_back(esc);
                } else if (json[i] == '"') {
                    return out;
                } else {
                    out.push_back(json[i]);
                }
                ++i;
            }
            return out;
        }
        pos = json.find(needle, pos + needle.size());
    }
    return {};
}

std::string extractJsonIdLiteral(const std::string& json) {
    const auto keyPos = json.find("\"id\"");
    if (keyPos == std::string::npos) return {};
    const auto colon = json.find(':', keyPos + 4);
    if (colon == std::string::npos) return {};
    std::size_t i = colon + 1;
    while (i < json.size() && (json[i] == ' ' || json[i] == '\t')) ++i;
    if (i >= json.size()) return {};
    if (json[i] == '"') {
        std::size_t end = i + 1;
        while (end < json.size()) {
            if (json[end] == '\\' && end + 1 < json.size()) {
                end += 2;
                continue;
            }
            if (json[end] == '"') return json.substr(i, end - i + 1);
            ++end;
        }
        return {};
    }
    std::size_t end = i;
    while (end < json.size() && json[end] != ',' && json[end] != '}' && json[end] != ' ' && json[end] != '\t' && json[end] != '\r' && json[end] != '\n') {
        ++end;
    }
    return json.substr(i, end - i);
}

int runMcpServer() {
    std::string line;
    while (std::getline(std::cin, line)) {
        if (line.empty()) continue;
        const std::string method = extractJsonStringField(line, "method");
        const std::string idLit = extractJsonIdLiteral(line);
        // JSON-RPC notifications (no "id") must not receive a response.
        if (idLit.empty()) {
            continue;
        }
        const std::string rpcPrefix = R"({"jsonrpc":"2.0","id":)" + idLit + ",";

        if (method == "initialize") {
            std::cout << rpcPrefix
                      << R"("result":{"protocolVersion":"2024-11-05","capabilities":{"tools":{}},"serverInfo":{"name":"blitter","version":")"
                      << BLITTER_VERSION_STR << R"("}}})" << "\n" << std::flush;
        } else if (method == "ping") {
            std::cout << rpcPrefix << R"("result":{}})" << "\n" << std::flush;
        } else if (method == "tools/list") {
            std::cout << rpcPrefix
                      << R"json("result":{"tools":[)json"
                      << R"json({"name":"blitter_state","description":"Read both sides of the active Blitter window","inputSchema":{"type":"object","properties":{}}},)json"
                      << R"json({"name":"blitter_listing","description":"List visible entries on a side","inputSchema":{"type":"object","properties":{"side":{"type":"string","enum":["left","right"]}}}},)json"
                      << R"json({"name":"blitter_navigate","description":"Navigate a side to a folder path","inputSchema":{"type":"object","properties":{"side":{"type":"string","enum":["left","right"]},"path":{"type":"string"}},"required":["path"]}},)json"
                      << R"json({"name":"blitter_activate","description":"Switch the active side","inputSchema":{"type":"object","properties":{"side":{"type":"string","enum":["left","right"]}},"required":["side"]}},)json"
                      << R"json({"name":"blitter_select","description":"Select an item by name (or clear selection when empty)","inputSchema":{"type":"object","properties":{"side":{"type":"string","enum":["left","right"]},"name":{"type":"string"}}}},)json"
                      << R"json({"name":"blitter_actions","description":"List supported automation actions","inputSchema":{"type":"object","properties":{}}},)json"
                      << R"json({"name":"blitter_run","description":"Run a Blitter action (mutating actions prompt for user Allow)","inputSchema":{"type":"object","properties":{"action":{"type":"string"}},"required":["action"]}})json"
                      << R"json(]}} )json" << "\n" << std::flush;
        } else if (method == "tools/call") {
            const std::string toolName = extractJsonStringField(line, "name");
            std::string rpcReq;
            if (toolName == "blitter_state") {
                rpcReq = R"({"jsonrpc":"2.0","id":1,"method":"state","params":{}})";
            } else if (toolName == "blitter_listing") {
                const std::string side = extractJsonStringField(line, "side");
                rpcReq = R"({"jsonrpc":"2.0","id":1,"method":"listing","params":{"side":")" + jsonEscape(side) + R"("}})";
            } else if (toolName == "blitter_navigate") {
                const std::string side = extractJsonStringField(line, "side");
                const std::string path = extractJsonStringField(line, "path");
                rpcReq = R"({"jsonrpc":"2.0","id":1,"method":"navigate","params":{"side":")" + jsonEscape(side) + R"(","path":")" + jsonEscape(path) + R"("}})";
            } else if (toolName == "blitter_activate") {
                const std::string side = extractJsonStringField(line, "side");
                rpcReq = R"({"jsonrpc":"2.0","id":1,"method":"activate","params":{"side":")" + jsonEscape(side) + R"("}})";
            } else if (toolName == "blitter_select") {
                const std::string side = extractJsonStringField(line, "side");
                const std::string name = extractJsonStringField(line, "name");
                rpcReq = R"({"jsonrpc":"2.0","id":1,"method":"select","params":{"side":")" + jsonEscape(side) + R"(","name":")" + jsonEscape(name) + R"("}})";
            } else if (toolName == "blitter_actions") {
                rpcReq = R"({"jsonrpc":"2.0","id":1,"method":"actions","params":{}})";
            } else if (toolName == "blitter_run") {
                const std::string action = extractJsonStringField(line, "action");
                rpcReq = R"({"jsonrpc":"2.0","id":1,"method":"run","params":{"action":")" + jsonEscape(action) + R"("}})";
            } else {
                std::cout << rpcPrefix
                          << R"("result":{"isError":true,"content":[{"type":"text","text":"Unknown tool: )"
                          << jsonEscape(toolName) << R"("}]}})" << "\n" << std::flush;
                continue;
            }

            const auto resp = blitter::core::AutomationClient::sendRequest(rpcReq);
            const bool ok = resp.has_value();
            const std::string payload = resp.value_or(R"json({"error":"Blitter is not running (could not connect to automation pipe)"})json");
            std::cout << rpcPrefix
                      << R"("result":{"isError":)" << (ok ? "false" : "true")
                      << R"(,"content":[{"type":"text","text":")"
                      << jsonEscape(payload) << R"("}]}})" << "\n" << std::flush;
        } else {
            std::cout << rpcPrefix << R"("error":{"code":-32601,"message":"Method not found"}})" << "\n" << std::flush;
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
