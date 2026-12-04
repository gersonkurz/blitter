#pragma once

#include "blitter/model/Side.hpp"

#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace blitter::model {

struct Listing {
    static std::vector<ListedEntry> visibleEntries(
        const std::vector<core::DirectoryEntry>& entries,
        bool showHidden,
        ListSort sort,
        const std::optional<std::wstring>& filterPattern = std::nullopt,
        const std::unordered_map<std::wstring, std::int64_t>& folderSizes = {});

    static EntryTotals computeTotals(const std::vector<ListedEntry>& entries) noexcept;
    static std::wstring classifyKind(const core::DirectoryEntry& entry);
    static int naturalCompare(std::wstring_view lhs, std::wstring_view rhs) noexcept;
};

} // namespace blitter::model
