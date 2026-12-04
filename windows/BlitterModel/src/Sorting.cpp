#include "blitter/model/Sorting.hpp"
#include "blitter/core/Paths.hpp"
#include "blitter/model/QuickFilter.hpp"

#include <Windows.h>
#include <Shlwapi.h>

#include <algorithm>
#include <cwctype>

namespace blitter::model {

int Listing::naturalCompare(std::wstring_view lhs, std::wstring_view rhs) noexcept {
    const std::wstring a(lhs);
    const std::wstring b(rhs);
    return StrCmpLogicalW(a.c_str(), b.c_str());
}

std::wstring Listing::classifyKind(const core::DirectoryEntry& entry) {
    switch (entry.kind) {
    case core::EntryKind::Directory:
        return L"Folder";
    case core::EntryKind::Symlink:
        return L"Shortcut / Link";
    case core::EntryKind::Other:
        return L"Special file";
    case core::EntryKind::File: {
        const auto ext = core::Paths::extensionLower(entry.name);
        if (ext.empty()) {
            return L"File";
        }
        std::wstring upper(ext);
        std::transform(upper.begin(), upper.end(), upper.begin(), [](wchar_t ch) {
            return static_cast<wchar_t>(std::towupper(ch));
        });
        return upper + L" file";
    }
    }
    return L"File";
}

std::vector<ListedEntry> Listing::visibleEntries(
    const std::vector<core::DirectoryEntry>& entries,
    bool showHidden,
    ListSort sort,
    const std::optional<std::wstring>& filterPattern,
    const std::unordered_map<std::wstring, std::int64_t>& folderSizes) {
    std::optional<QuickFilterMatcher> matcher;
    if (filterPattern.has_value() && !filterPattern->empty()) {
        matcher.emplace(*filterPattern);
    }

    std::vector<ListedEntry> listed;
    listed.reserve(entries.size());

    for (const auto& entry : entries) {
        if (!showHidden && entry.isHidden) {
            continue;
        }
        if (matcher.has_value() && !matcher->matches(entry.name)) {
            continue;
        }
        ListedEntry item;
        item.entry = entry;
        item.kindDescription = classifyKind(entry);
        listed.push_back(std::move(item));
    }

    std::sort(listed.begin(), listed.end(), [&](const ListedEntry& lhs, const ListedEntry& rhs) {
        const bool lhsIsFolder = lhs.entry.kind == core::EntryKind::Directory;
        const bool rhsIsFolder = rhs.entry.kind == core::EntryKind::Directory;
        if (lhsIsFolder != rhsIsFolder) {
            return lhsIsFolder; // Folders always first, in both sort directions.
        }

        int order = 0;
        switch (sort.column) {
        case SortColumn::Name:
            order = 0;
            break;
        case SortColumn::Size: {
            std::int64_t ls = lhs.entry.size;
            std::int64_t rs = rhs.entry.size;
            if (lhsIsFolder) {
                const auto itL = folderSizes.find(lhs.entry.name);
                const auto itR = folderSizes.find(rhs.entry.name);
                ls = (itL != folderSizes.end()) ? itL->second : 0;
                rs = (itR != folderSizes.end()) ? itR->second : 0;
            }
            order = (ls < rs) ? -1 : (ls > rs ? 1 : 0);
            break;
        }
        case SortColumn::Modified:
            order = (lhs.entry.modifiedEpochSeconds < rhs.entry.modifiedEpochSeconds) ? -1
                  : (lhs.entry.modifiedEpochSeconds > rhs.entry.modifiedEpochSeconds ? 1 : 0);
            break;
        case SortColumn::Kind:
            order = naturalCompare(lhs.kindDescription, rhs.kindDescription);
            break;
        case SortColumn::Permissions:
            order = (lhs.entry.attributes < rhs.entry.attributes) ? -1
                  : (lhs.entry.attributes > rhs.entry.attributes ? 1 : 0);
            break;
        }

        if (order == 0) {
            order = naturalCompare(lhs.entry.name, rhs.entry.name);
        }
        return sort.ascending ? (order < 0) : (order > 0);
    });

    return listed;
}

EntryTotals Listing::computeTotals(const std::vector<ListedEntry>& entries) noexcept {
    EntryTotals totals;
    for (const auto& item : entries) {
        if (item.entry.kind == core::EntryKind::Directory) {
            ++totals.folders;
        } else {
            ++totals.files;
            totals.bytes += item.entry.size;
        }
    }
    return totals;
}

} // namespace blitter::model
