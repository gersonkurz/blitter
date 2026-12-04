#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace blitter::core {

struct VolumeInfo {
    std::wstring rootPath;
    std::wstring label;
    bool isRemovable = false;
    bool isNetwork = false;
};

struct CloudRootInfo {
    std::wstring label;
    std::wstring path;
    bool isSharePoint = false;
};

struct FreeSpaceInfo {
    std::wstring folder;
    std::uint64_t availableBytes = 0;
    std::uint64_t totalBytes = 0;
};

std::vector<VolumeInfo> listVolumes();
std::vector<CloudRootInfo> listCloudRoots();
std::optional<FreeSpaceInfo> queryFreeSpace(const std::wstring& folderPath);
bool ejectVolume(const std::wstring& folderOrRootPath, std::wstring& errorOut);

} // namespace blitter::core
