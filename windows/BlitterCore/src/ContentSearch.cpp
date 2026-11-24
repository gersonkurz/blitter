#include "blitter/core/ContentSearch.hpp"
#include "blitter/core/Paths.hpp"

#include <Windows.h>

#include <algorithm>
#include <cwctype>
#include <fstream>

namespace blitter::core {

namespace {

std::wstring toLower(std::wstring_view s) {
    std::wstring out(s);
    std::transform(out.begin(), out.end(), out.begin(), [](wchar_t c) {
        return static_cast<wchar_t>(std::towlower(c));
    });
    return out;
}

std::string wideToUtf8Lower(std::wstring_view w) {
    if (w.empty()) return {};
    const auto lowerW = toLower(w);
    const int n = WideCharToMultiByte(CP_UTF8, 0, lowerW.data(), static_cast<int>(lowerW.size()), nullptr, 0, nullptr, nullptr);
    if (n <= 0) return {};
    std::string out(static_cast<std::size_t>(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, lowerW.data(), static_cast<int>(lowerW.size()), out.data(), n, nullptr, nullptr);
    return out;
}

bool wildcardMatch(std::wstring_view pat, std::wstring_view txt) {
    std::size_t p = 0, t = 0, star = std::wstring_view::npos, match = 0;
    while (t < txt.size()) {
        if (p < pat.size() && (pat[p] == L'?' || pat[p] == txt[t])) {
            ++p; ++t;
        } else if (p < pat.size() && pat[p] == L'*') {
            star = p++; match = t;
        } else if (star != std::wstring_view::npos) {
            p = star + 1; t = ++match;
        } else {
            return false;
        }
    }
    while (p < pat.size() && pat[p] == L'*') ++p;
    return p == pat.size();
}

bool nameMatches(const std::wstring& lowerPattern, bool hasWildcards, const std::wstring& name) {
    if (lowerPattern.empty()) return true;
    const auto lowerName = toLower(name);
    if (!hasWildcards) {
        return lowerName.find(lowerPattern) != std::wstring::npos;
    }
    return wildcardMatch(lowerPattern, lowerName);
}

bool fileContainsText(const std::wstring& fullPath, const std::string& needleLower, const CancellationFlag* cancel) {
    if (needleLower.empty()) return true;
    std::ifstream in(fullPath, std::ios::binary);
    if (!in.is_open()) return false;

    constexpr std::size_t kChunkSize = 64 * 1024;
    std::string buffer(kChunkSize, '\0');
    std::string carry;

    while (in) {
        if (cancel && cancel->isCancelled()) return false;
        in.read(buffer.data(), static_cast<std::streamsize>(kChunkSize));
        const auto got = static_cast<std::size_t>(in.gcount());
        if (got == 0) break;

        // Skip obvious binary files (NUL byte in first chunk).
        if (carry.empty() && std::memchr(buffer.data(), '\0', std::min<std::size_t>(got, 4096)) != nullptr) {
            return false;
        }

        std::string window = carry;
        window.append(buffer.data(), got);
        for (char& c : window) {
            if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
        }
        if (window.find(needleLower) != std::string::npos) {
            return true;
        }
        if (needleLower.size() > 1 && window.size() >= needleLower.size() - 1) {
            carry = window.substr(window.size() - (needleLower.size() - 1));
        } else {
            carry = window;
        }
    }
    return false;
}

} // namespace

SearchResult runSearch(
    const SearchQuery& query,
    const CancellationFlag* cancel,
    const std::function<void(const SearchHit&)>& onHit) {
    SearchResult result;
    const auto rootNorm = Paths::normalize(query.rootFolder);
    const auto lowerPat = toLower(query.namePattern);
    const bool hasWild = lowerPat.find_first_of(L"*?") != std::wstring::npos;
    const auto needleLower = wideToUtf8Lower(query.contentText);

    std::vector<std::pair<std::wstring, std::wstring>> stack;
    stack.emplace_back(rootNorm, L"");

    while (!stack.empty()) {
        if (cancel && cancel->isCancelled()) {
            result.cancelled = true;
            return result;
        }
        auto [currentDir, relPrefix] = std::move(stack.back());
        stack.pop_back();

        const auto listing = listDirectory(currentDir, cancel);
        if (listing.cancelled) {
            result.cancelled = true;
            return result;
        }
        if (listing.win32Error != 0) {
            continue;
        }

        for (const auto& entry : listing.entries) {
            if (cancel && cancel->isCancelled()) {
                result.cancelled = true;
                return result;
            }
            if (!query.includeHidden && entry.isHidden) {
                continue;
            }
            const auto relPath = relPrefix.empty() ? entry.name : (relPrefix + L"\\" + entry.name);
            const auto fullPath = Paths::join(currentDir, entry.name);

            if (entry.kind == EntryKind::Directory) {
                if (entry.name != L".git") {
                    stack.emplace_back(fullPath, relPath);
                }
                if (needleLower.empty() && nameMatches(lowerPat, hasWild, entry.name)) {
                    SearchHit hit{relPath, entry};
                    if (onHit) onHit(hit);
                    result.hits.push_back(std::move(hit));
                }
            } else if (entry.kind == EntryKind::File) {
                if (nameMatches(lowerPat, hasWild, entry.name) &&
                    (needleLower.empty() || fileContainsText(fullPath, needleLower, cancel))) {
                    SearchHit hit{relPath, entry};
                    if (onHit) onHit(hit);
                    result.hits.push_back(std::move(hit));
                }
            }

            if (result.hits.size() >= query.maxResults) {
                result.truncated = true;
                return result;
            }
        }
    }

    return result;
}

} // namespace blitter::core
