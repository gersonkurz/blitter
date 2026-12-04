#pragma once

#include "blitter/core/DirectoryListing.hpp"

#include <functional>
#include <string>
#include <vector>

namespace blitter::core {

struct SearchQuery {
    std::wstring rootFolder;
    std::wstring namePattern;    // Case-insensitive substring or glob (*, ?)
    std::wstring contentText;    // Optional case-insensitive text search inside files
    bool includeHidden = false;
    std::size_t maxResults = 5000;
};

struct SearchHit {
    std::wstring relativePath;
    DirectoryEntry entry;
};

struct SearchResult {
    std::vector<SearchHit> hits;
    bool cancelled = false;
    bool truncated = false;
};

SearchResult runSearch(
    const SearchQuery& query,
    const CancellationFlag* cancel = nullptr,
    const std::function<void(const SearchHit&)>& onHit = {});

} // namespace blitter::core
