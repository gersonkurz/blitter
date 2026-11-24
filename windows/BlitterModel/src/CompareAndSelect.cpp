#include "blitter/model/CompareAndSelect.hpp"
#include "blitter/model/QuickFilter.hpp"

#include <algorithm>
#include <cwctype>
#include <unordered_map>

namespace blitter::model {

namespace {

std::wstring lowerName(std::wstring_view s) {
    std::wstring out(s);
    std::transform(out.begin(), out.end(), out.begin(), [](wchar_t c) { return static_cast<wchar_t>(std::towlower(c)); });
    return out;
}

} // namespace

std::pair<std::set<std::wstring>, std::set<std::wstring>> CompareAndSelect::selectDifferences(
    const SideState& left,
    const SideState& right) {
    std::unordered_map<std::wstring, const ListedEntry*> rightMap;
    for (const auto& item : right.visibleEntries) {
        rightMap[lowerName(item.entry.name)] = &item;
    }

    std::unordered_map<std::wstring, const ListedEntry*> leftMap;
    for (const auto& item : left.visibleEntries) {
        leftMap[lowerName(item.entry.name)] = &item;
    }

    std::set<std::wstring> leftDiff;
    for (const auto& item : left.visibleEntries) {
        const auto it = rightMap.find(lowerName(item.entry.name));
        if (it == rightMap.end()) {
            leftDiff.insert(item.entry.name);
        } else if (item.entry.kind == core::EntryKind::File &&
                   it->second->entry.kind == core::EntryKind::File &&
                   (item.entry.modifiedEpochSeconds > it->second->entry.modifiedEpochSeconds ||
                    item.entry.size != it->second->entry.size)) {
            leftDiff.insert(item.entry.name);
        }
    }

    std::set<std::wstring> rightDiff;
    for (const auto& item : right.visibleEntries) {
        const auto it = leftMap.find(lowerName(item.entry.name));
        if (it == leftMap.end()) {
            rightDiff.insert(item.entry.name);
        } else if (item.entry.kind == core::EntryKind::File &&
                   it->second->entry.kind == core::EntryKind::File &&
                   (item.entry.modifiedEpochSeconds > it->second->entry.modifiedEpochSeconds ||
                    item.entry.size != it->second->entry.size)) {
            rightDiff.insert(item.entry.name);
        }
    }

    return {std::move(leftDiff), std::move(rightDiff)};
}

std::set<std::wstring> CompareAndSelect::matchByPattern(
    const std::vector<ListedEntry>& visibleEntries,
    std::wstring_view pattern) {
    std::set<std::wstring> matched;
    if (pattern.empty()) {
        return matched;
    }
    QuickFilterMatcher matcher(pattern);
    for (const auto& item : visibleEntries) {
        if (matcher.matches(item.entry.name)) {
            matched.insert(item.entry.name);
        }
    }
    return matched;
}

} // namespace blitter::model
