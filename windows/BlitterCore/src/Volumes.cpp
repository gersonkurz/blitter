#include "blitter/core/Volumes.hpp"
#include "blitter/core/Paths.hpp"

#include <Windows.h>
#include <winioctl.h>

#include <algorithm>
#include <cwctype>
#include <set>

namespace blitter::core {

namespace {

std::wstring lowerCopy(std::wstring_view s) {
    std::wstring out(s);
    std::transform(out.begin(), out.end(), out.begin(), [](wchar_t c) { return static_cast<wchar_t>(std::towlower(c)); });
    return out;
}

bool dirExists(const std::wstring& path) {
    const DWORD attrs = GetFileAttributesW(path.c_str());
    return attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_DIRECTORY) != 0;
}

std::wstring readRegString(HKEY key, const wchar_t* valueName) {
    DWORD type = 0;
    DWORD bytes = 0;
    if (RegQueryValueExW(key, valueName, nullptr, &type, nullptr, &bytes) != ERROR_SUCCESS ||
        (type != REG_SZ && type != REG_EXPAND_SZ) || bytes < sizeof(wchar_t)) {
        return {};
    }
    std::wstring buf(bytes / sizeof(wchar_t), L'\0');
    if (RegQueryValueExW(key, valueName, nullptr, &type, reinterpret_cast<LPBYTE>(buf.data()), &bytes) != ERROR_SUCCESS) {
        return {};
    }
    while (!buf.empty() && buf.back() == L'\0') buf.pop_back();
    return buf;
}

} // namespace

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
            info.label = root.substr(0, 2);
        } else {
            info.label += L" (" + root.substr(0, 2) + L")";
        }

        volumes.push_back(std::move(info));
        cursor += root.size() + 1;
    }

    return volumes;
}

std::vector<CloudRootInfo> listCloudRoots() {
    std::vector<CloudRootInfo> roots;
    std::set<std::wstring> seenPaths;

    auto addRoot = [&](const std::wstring& label, const std::wstring& rawPath, bool isSharePoint) {
        if (rawPath.empty()) return;
        const auto norm = Paths::normalize(rawPath);
        if (!dirExists(norm)) return;
        const auto key = lowerCopy(norm);
        if (seenPaths.insert(key).second) {
            roots.push_back(CloudRootInfo{label.empty() ? Paths::fileName(norm) : label, norm, isSharePoint});
        }
    };

    HKEY accountsKey = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\OneDrive\\Accounts", 0, KEY_READ, &accountsKey) == ERROR_SUCCESS) {
        DWORD idx = 0;
        wchar_t subName[256]{};
        DWORD subLen = static_cast<DWORD>(std::size(subName));
        while (RegEnumKeyExW(accountsKey, idx++, subName, &subLen, nullptr, nullptr, nullptr, nullptr) == ERROR_SUCCESS) {
            HKEY acctKey = nullptr;
            if (RegOpenKeyExW(accountsKey, subName, 0, KEY_READ, &acctKey) == ERROR_SUCCESS) {
                const auto userFolder = readRegString(acctKey, L"UserFolder");
                const auto displayName = readRegString(acctKey, L"DisplayName");
                if (!userFolder.empty()) {
                    const std::wstring label = displayName.empty() ? Paths::fileName(userFolder) : (L"OneDrive - " + displayName);
                    addRoot(label, userFolder, false);
                }

                // SharePoint synced libraries live in ScopeIdToMountPointPathCache.
                HKEY scopeKey = nullptr;
                if (RegOpenKeyExW(acctKey, L"ScopeIdToMountPointPathCache", 0, KEY_READ, &scopeKey) == ERROR_SUCCESS) {
                    DWORD vIdx = 0;
                    wchar_t valName[256]{};
                    DWORD valNameLen = static_cast<DWORD>(std::size(valName));
                    DWORD type = 0;
                    BYTE data[2048]{};
                    DWORD dataBytes = sizeof(data);
                    std::set<std::wstring> sharePointParents;
                    while (RegEnumValueW(scopeKey, vIdx++, valName, &valNameLen, nullptr, &type, data, &dataBytes) == ERROR_SUCCESS) {
                        if (type == REG_SZ && dataBytes >= sizeof(wchar_t)) {
                            std::wstring p(reinterpret_cast<const wchar_t*>(data), dataBytes / sizeof(wchar_t));
                            while (!p.empty() && p.back() == L'\0') p.pop_back();
                            const auto normP = Paths::normalize(p);
                            if (lowerCopy(normP) != lowerCopy(Paths::normalize(userFolder))) {
                                const auto parent = Paths::parent(normP);
                                if (!parent.empty() && lowerCopy(parent) != lowerCopy(Paths::userHomeDir())) {
                                    sharePointParents.insert(parent);
                                } else {
                                    addRoot(Paths::fileName(normP), normP, true);
                                }
                            }
                        }
                        valNameLen = static_cast<DWORD>(std::size(valName));
                        dataBytes = sizeof(data);
                    }
                    for (const auto& spRoot : sharePointParents) {
                        addRoot(Paths::fileName(spRoot), spRoot, true);
                    }
                    RegCloseKey(scopeKey);
                }
                RegCloseKey(acctKey);
            }
            subLen = static_cast<DWORD>(std::size(subName));
        }
        RegCloseKey(accountsKey);
    }

    return roots;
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

bool ejectVolume(const std::wstring& folderOrRootPath, std::wstring& errorOut) {
    const auto norm = Paths::normalize(folderOrRootPath);
    if (norm.size() < 2 || norm[1] != L':') {
        errorOut = L"Only drive-letter volumes can be ejected.";
        return false;
    }
    const wchar_t driveLetter = static_cast<wchar_t>(std::towupper(norm[0]));
    const std::wstring root = std::wstring(1, driveLetter) + L":\\";
    const UINT driveType = GetDriveTypeW(root.c_str());
    if (driveType != DRIVE_REMOVABLE && driveType != DRIVE_CDROM) {
        errorOut = L"Drive " + root + L" is not removable media.";
        return false;
    }

    const std::wstring devPath = L"\\\\.\\" + std::wstring(1, driveLetter) + L":";
    HANDLE hVol = CreateFileW(devPath.c_str(), GENERIC_READ | GENERIC_WRITE,
                              FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (hVol == INVALID_HANDLE_VALUE) {
        errorOut = L"Could not open volume " + root + L" (error " + std::to_wstring(GetLastError()) + L").";
        return false;
    }

    DWORD bytes = 0;
    bool ok = DeviceIoControl(hVol, FSCTL_LOCK_VOLUME, nullptr, 0, nullptr, 0, &bytes, nullptr) != FALSE;
    if (ok) {
        ok = DeviceIoControl(hVol, FSCTL_DISMOUNT_VOLUME, nullptr, 0, nullptr, 0, &bytes, nullptr) != FALSE;
    }
    if (ok) {
        PREVENT_MEDIA_REMOVAL pmr{FALSE};
        DeviceIoControl(hVol, IOCTL_STORAGE_MEDIA_REMOVAL, &pmr, sizeof(pmr), nullptr, 0, &bytes, nullptr);
        ok = DeviceIoControl(hVol, IOCTL_STORAGE_EJECT_MEDIA, nullptr, 0, nullptr, 0, &bytes, nullptr) != FALSE;
    }
    if (!ok) {
        errorOut = L"Eject failed for " + root + L" (volume may be in use; error " + std::to_wstring(GetLastError()) + L").";
    }
    CloseHandle(hVol);
    return ok;
}

} // namespace blitter::core
