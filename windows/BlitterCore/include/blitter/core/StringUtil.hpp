#pragma once

#include <Windows.h>

#include <algorithm>
#include <cwctype>
#include <string>
#include <string_view>

namespace blitter::core {

inline std::wstring toLower(std::wstring_view s) {
    std::wstring out(s);
    std::transform(out.begin(), out.end(), out.begin(), [](wchar_t c) {
        return static_cast<wchar_t>(std::towlower(c));
    });
    return out;
}

inline std::wstring utf8ToWide(std::string_view utf8) {
    if (utf8.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
    if (n <= 0) return {};
    std::wstring out(static_cast<std::size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), out.data(), n);
    return out;
}

inline std::string wideToUtf8(std::wstring_view w) {
    if (w.empty()) return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    if (n <= 0) return {};
    std::string out(static_cast<std::size_t>(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), out.data(), n, nullptr, nullptr);
    return out;
}

inline std::string jsonEscape(std::string_view s) {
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

inline std::string extractJsonStringField(const std::string& json, const std::string& field) {
    const std::string needle = "\"" + field + "\"";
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

/// Extracts the raw JSON-RPC `id` literal (number, quoted string, or empty if absent).
inline std::string extractJsonIdLiteral(const std::string& json, const char* fallbackIfAbsent = "null") {
    const auto keyPos = json.find("\"id\"");
    if (keyPos == std::string::npos) return fallbackIfAbsent;
    const auto colon = json.find(':', keyPos + 4);
    if (colon == std::string::npos) return fallbackIfAbsent;
    std::size_t i = colon + 1;
    while (i < json.size() && (json[i] == ' ' || json[i] == '\t')) ++i;
    if (i >= json.size()) return fallbackIfAbsent;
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
        return fallbackIfAbsent;
    }
    std::size_t end = i;
    while (end < json.size() && json[end] != ',' && json[end] != '}' &&
           json[end] != ' ' && json[end] != '\t' && json[end] != '\r' && json[end] != '\n') {
        ++end;
    }
    const std::string token = json.substr(i, end - i);
    return token.empty() ? std::string(fallbackIfAbsent) : token;
}

} // namespace blitter::core
