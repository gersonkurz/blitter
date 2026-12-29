#pragma once

#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace blitter::model {

struct FilesSettings {
    std::wstring dateFormat = L"dd.MM.yyyy HH:mm";
    bool confirmDelete = true;
    std::vector<std::wstring> columns = {L"name", L"size", L"modified"};
    bool gitColors = true;
    std::wstring dragDrop = L"move";
    std::wstring rowSpacing = L"medium"; // "low", "medium", "high"
};

struct FontSettings {
    std::wstring face = L"system";
    std::wstring mono = L"system";
    int size = 11;
    std::wstring folderStyle = L"regular";
    std::wstring fileStyle = L"regular";
};

struct ExternalToolConfig {
    std::wstring id;
    std::wstring title;
    std::wstring app;
    std::vector<std::wstring> command;
    std::wstring on = L"selection-or-folder"; // "folder", "selection", "files", "selection-or-folder"
    std::vector<std::wstring> extensions;
};

struct ThemeSettings {
    std::wstring light = L"system";
    std::wstring dark = L"system";
    std::wstring rows = L"lines";
    std::unordered_map<std::wstring, std::wstring> roles;
};

struct EditorSettings {
    bool followSelection = true;
};

struct Settings {
    FilesSettings files;
    std::vector<std::wstring> favoriteFolders;
    FontSettings font;
    ThemeSettings theme;
    EditorSettings editor;
    std::vector<ExternalToolConfig> tools;
    std::vector<std::wstring> warnings;

    static Settings defaults();
    static Settings parseToml(std::string_view utf8Content);
    static Settings loadFromFile(const std::wstring& path);
};

} // namespace blitter::model
