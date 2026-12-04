#pragma once

#include <string>
#include <string_view>

namespace blitter::model {

class QuickFilterMatcher {
public:
    explicit QuickFilterMatcher(std::wstring_view pattern);

    bool matches(std::wstring_view name) const noexcept;
    bool isEmpty() const noexcept { return patternLower_.empty(); }

private:
    static bool wildcardMatch(std::wstring_view pattern, std::wstring_view text) noexcept;

    std::wstring patternLower_;
    bool hasWildcards_ = false;
};

} // namespace blitter::model
