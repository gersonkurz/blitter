#include "blitter/core/Volumes.hpp"

#include <Windows.h>

namespace blitter::core {

std::vector<VolumeInfo> listVolumes() {
    std::vector<VolumeInfo> volumes;
    wchar_t buffer[1024]{};
    const DWORD len = GetLogicalDriveStringsW(static_cast<DWORD>(std::size(buffer) - 1), buffer);
    if (len == 0) {
        return volumes;
    }

    const wchar_t* cursor = buffer;
    while (*cursor != L'\0') {
        const std::wstring root(cursor);
        const UINT driveType = GetDriveTypeW(root.c_str());

        VolumeInfo info;
        info.rootPath = root;
        info.isRemovable = (driveType == DRIVE_REMOVABLE || driveType == DRIVE_CDROM);
        info.isNetwork = (driveType == DRIVE_REMOTE);

        wchar_t labelBuf[MAX_PATH]{};
        if (GetVolumeInformationW(root.c_str(), labelBuf, MAX_PATH, nullptr, nullptr, nullptr, nullptr, 0) != FALSE) {
            info.label = labelBuf;
        }
        if (info.label.empty()) {
            info.label = root.substr(0, 2); // e.g. "C:"
        } else {
            info.label += L" (" + root.substr(0, 2) + L")";
        }

        volumes.push_back(std::move(info));
        cursor += root.size() + 1;
    }

    return volumes;
}

std::optional<FreeSpaceInfo> queryFreeSpace(const std::wstring& folderPath) {
    ULARGE_INTEGER avail{};
    ULARGE_INTEGER total{};
    if (GetDiskFreeSpaceExW(folderPath.c_str(), &avail, &total, nullptr) == FALSE) {
        return std::nullopt;
    }
    FreeSpaceInfo info;
    info.folder = folderPath;
    info.availableBytes = avail.QuadPart;
    info.totalBytes = total.QuadPart;
    return info;
}

} // namespace blitter::core
