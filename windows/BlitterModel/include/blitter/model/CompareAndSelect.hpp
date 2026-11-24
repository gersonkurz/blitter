#pragma once

#include "blitter/model/Side.hpp"

#include <set>
#include <string>
#include <utility>

namespace blitter::model {

struct CompareAndSelect {
    /// Returns (leftSelection, rightSelection) of items missing or newer on the opposite side.
    static std::pair<std::set<std::wstring>, std::set<std::wstring>> selectDifferences(
        const SideState& left,
        const SideState& right);

    /// Returns names matching `pattern` (glob or case-insensitive substring).
    static std::set<std::wstring> matchByPattern(
        const std::vector<ListedEntry>& visibleEntries,
        std::wstring_view pattern);
};

} // namespace blitter::model
