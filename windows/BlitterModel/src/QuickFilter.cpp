#include "blitter/model/QuickFilter.hpp"

#include <algorithm>
#include <cwctype>

namespace blitter::model {

namespace {

std::wstring toLowerCopy(std::wstring_view text) {
    std::wstring out(text);
    std::transform(out.begin(), out.end(), out.begin(), [](wchar_t ch) {
        return static_cast<wchar_t>(std::towlower(ch));
    });
    return out;
}

} // namespace

QuickFilterMatcher::QuickFilterMatcher(std::wstring_view pattern)
    : patternLower_(toLowerCopy(pattern)),
      hasWildcards_(pattern.find_first_of(L"*?") != std::wstring_view::npos) {}

bool QuickFilterMatcher::matches(std::wstring_view name) const noexcept {
    if (patternLower_.empty()) {
        return true;
    }
    const auto nameLower = toLowerCopy(name);
    if (!hasWildcards_) {
        return nameLower.find(patternLower_) != std::wstring::npos;
    }
    return wildcardMatch(patternLower_, nameLower);
}

bool QuickFilterMatcher::wildcardMatch(std::wstring_view pattern, std::wstring_view text) noexcept {
    std::size_t p = 0;
    std::size_t t = 0;
    std::size_t starIdx = std::wstring_view::npos;
    std::size_t matchIdx = 0;

    while (t < text.size()) {
        if (p < pattern.size() && (pattern[p] == L'?' || pattern[p] == text[t])) {
            ++p;
            ++t;
        } else if (p < pattern.size() && pattern[p] == L'*') {
            starIdx = p++;
            matchIdx = t;
        } else if (starIdx != std::wstring_view::npos) {
            p = starIdx + 1;
            t = ++matchIdx;
        } else {
            return false;
        }
    }

    while (p < pattern.size() && pattern[p] == L'*') {
        ++p;
    }
    return p == pattern.size();
}

} // namespace blitter::model
