#include "blitter/model/Settings.hpp"
#include "blitter/core/Paths.hpp"

#include <Windows.h>

#include <algorithm>
#include <fstream>
#include <sstream>

namespace blitter::model {

namespace {

std::wstring utf8ToWide(std::string_view utf8) {
    if (utf8.empty()) {
        return {};
    }
    const int needed = MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
    if (needed <= 0) {
        return {};
    }
    std::wstring out(static_cast<std::size_t>(needed), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), out.data(), needed);
    return out;
}

std::string_view trim(std::string_view s) {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t' || s.front() == '\r' || s.front() == '\n')) {
        s.remove_prefix(1);
    }
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r' || s.back() == '\n')) {
        s.remove_suffix(1);
    }
    return s;
}

std::string_view stripComment(std::string_view line) {
    bool inQuotes = false;
    bool escaped = false;
    for (std::size_t i = 0; i < line.size(); ++i) {
        const char c = line[i];
        if (escaped) {
            escaped = false;
            continue;
        }
        if (c == '\\' && inQuotes) {
            escaped = true;
            continue;
        }
        if (c == '"') {
            inQuotes = !inQuotes;
        } else if (c == '#' && !inQuotes) {
            return line.substr(0, i);
        }
    }
    return line;
}

bool parseStringValue(std::string_view raw, std::wstring& out) {
    raw = trim(raw);
    if (raw.size() < 2 || raw.front() != '"' || raw.back() != '"') {
        return false;
    }
    std::string unescaped;
    unescaped.reserve(raw.size() - 2);
    for (std::size_t i = 1; i + 1 < raw.size(); ++i) {
        if (raw[i] == '\\' && i + 2 < raw.size()) {
            const char next = raw[++i];
            if (next == 'n') unescaped.push_back('\n');
            else if (next == 't') unescaped.push_back('\t');
            else unescaped.push_back(next);
        } else {
            unescaped.push_back(raw[i]);
        }
    }
    out = utf8ToWide(unescaped);
    return true;
}

bool parseBoolValue(std::string_view raw, bool& out) {
    raw = trim(raw);
    if (raw == "true") {
        out = true;
        return true;
    }
    if (raw == "false") {
        out = false;
        return true;
    }
    return false;
}

bool parseIntValue(std::string_view raw, int& out) {
    raw = trim(raw);
    if (raw.empty()) {
        return false;
    }
    try {
        std::size_t pos = 0;
        const std::string copy(raw);
        const int val = std::stoi(copy, &pos);
        if (pos == copy.size()) {
            out = val;
            return true;
        }
    } catch (...) {
    }
    return false;
}

bool parseStringArray(std::string_view raw, std::vector<std::wstring>& out) {
    raw = trim(raw);
    if (raw.size() < 2 || raw.front() != '[' || raw.back() != ']') {
        return false;
    }
    std::vector<std::wstring> items;
    std::size_t i = 1;
    const std::size_t end = raw.size() - 1;
    while (i < end) {
        while (i < end && (raw[i] == ' ' || raw[i] == '\t' || raw[i] == ',' || raw[i] == '\r' || raw[i] == '\n')) {
            ++i;
        }
        if (i >= end) {
            break;
        }
        if (raw[i] != '"') {
            return false;
        }
        const std::size_t start = i++;
        bool escaped = false;
        while (i < end) {
            if (escaped) {
                escaped = false;
            } else if (raw[i] == '\\') {
                escaped = true;
            } else if (raw[i] == '"') {
                break;
            }
            ++i;
        }
        if (i >= end || raw[i] != '"') {
            return false;
        }
        std::wstring value;
        if (!parseStringValue(raw.substr(start, i - start + 1), value)) {
            return false;
        }
        items.push_back(std::move(value));
        ++i;
    }
    out = std::move(items);
    return true;
}

} // namespace

Settings Settings::defaults() {
    Settings s;
    s.favoriteFolders = {
        L"~",
        L"~/Desktop",
        L"~/Documents",
        L"~/Downloads",
    };
    s.theme.roles = {
        {L"background", L"base00"},
        {L"stripe", L"base01"},
        {L"selection", L"base02"},
        {L"text", L"base05"},
        {L"dim_text", L"base04"},
        {L"folder", L"base0D"},
        {L"hidden", L"base03"},
        {L"symlink", L"base0C"},
        {L"cloud", L"base04"},
        {L"package", L"base0E"},
        {L"executable", L"base0B"},
        {L"error", L"base08"},
        {L"git_clean", L"base0B"},
        {L"git_modified", L"base08"},
        {L"git_ahead_behind", L"base0A"},
    };
    return s;
}

Settings Settings::parseToml(std::string_view utf8Content) {
    Settings settings = defaults();
    std::string currentSection;

    std::size_t lineStart = 0;
    while (lineStart <= utf8Content.size()) {
        std::size_t lineEnd = utf8Content.find('\n', lineStart);
        if (lineEnd == std::string_view::npos) {
            lineEnd = utf8Content.size();
        }
        std::string_view line = trim(stripComment(utf8Content.substr(lineStart, lineEnd - lineStart)));
        lineStart = lineEnd + 1;

        if (line.empty()) {
            continue;
        }
        if (line.front() == '[' && line.back() == ']') {
            currentSection = std::string(trim(line.substr(1, line.size() - 2)));
            continue;
        }

        const auto eq = line.find('=');
        if (eq == std::string_view::npos) {
            continue;
        }
        const auto key = trim(line.substr(0, eq));
        const auto val = trim(line.substr(eq + 1));

        if (currentSection == "files") {
            if (key == "date_format") {
                parseStringValue(val, settings.files.dateFormat);
            } else if (key == "confirm_delete") {
                parseBoolValue(val, settings.files.confirmDelete);
            } else if (key == "columns") {
                parseStringArray(val, settings.files.columns);
            } else if (key == "git_colors") {
                parseBoolValue(val, settings.files.gitColors);
            } else if (key == "drag_drop") {
                std::wstring mode;
                if (parseStringValue(val, mode) && (mode == L"move" || mode == L"copy")) {
                    settings.files.dragDrop = std::move(mode);
                }
            } else if (key == "row_spacing") {
                std::wstring spacing;
                if (parseStringValue(val, spacing) && (spacing == L"low" || spacing == L"medium" || spacing == L"high")) {
                    settings.files.rowSpacing = std::move(spacing);
                }
            }
        } else if (currentSection == "favorites") {
            if (key == "folders") {
                parseStringArray(val, settings.favoriteFolders);
            }
        } else if (currentSection == "font") {
            if (key == "face") {
                parseStringValue(val, settings.font.face);
            } else if (key == "mono") {
                parseStringValue(val, settings.font.mono);
            } else if (key == "size") {
                int sz = settings.font.size;
                if (parseIntValue(val, sz)) {
                    settings.font.size = std::clamp(sz, 8, 32);
                }
            } else if (key == "folder_style") {
                parseStringValue(val, settings.font.folderStyle);
            } else if (key == "file_style") {
                parseStringValue(val, settings.font.fileStyle);
            }
        } else if (currentSection == "theme") {
            if (key == "light") {
                parseStringValue(val, settings.theme.light);
            } else if (key == "dark") {
                parseStringValue(val, settings.theme.dark);
            } else if (key == "rows") {
                std::wstring rows;
                if (parseStringValue(val, rows) && (rows == L"lines" || rows == L"stripes")) {
                    settings.theme.rows = std::move(rows);
                }
            }
        } else if (currentSection == "theme.roles") {
            std::wstring slot;
            if (parseStringValue(val, slot)) {
                settings.theme.roles[utf8ToWide(key)] = std::move(slot);
            }
        } else if (currentSection == "editor") {
            if (key == "follow_selection") {
                parseBoolValue(val, settings.editor.followSelection);
            }
        } else if (currentSection.starts_with("tools.")) {
            const std::wstring toolId = utf8ToWide(currentSection.substr(6));
            if (!toolId.empty()) {
                ExternalToolConfig* tool = nullptr;
                for (auto& existing : settings.tools) {
                    if (existing.id == toolId) { tool = &existing; break; }
                }
                if (!tool) {
                    settings.tools.push_back(ExternalToolConfig{toolId, toolId, {}, {}, L"selection-or-folder", {}});
                    tool = &settings.tools.back();
                }
                if (key == "title") parseStringValue(val, tool->title);
                else if (key == "app") parseStringValue(val, tool->app);
                else if (key == "command") parseStringArray(val, tool->command);
                else if (key == "on") parseStringValue(val, tool->on);
                else if (key == "extensions") parseStringArray(val, tool->extensions);
            }
        }
    }

    return settings;
}

Settings Settings::loadFromFile(const std::wstring& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in.is_open()) {
        return defaults();
    }
    std::ostringstream ss;
    ss << in.rdbuf();
    return parseToml(ss.str());
}

} // namespace blitter::model
