#include "blitter/model/BatchRename.hpp"

#include <algorithm>
#include <cwctype>
#include <iomanip>
#include <regex>
#include <sstream>
#include <unordered_map>

namespace blitter::model {

namespace {

std::wstring toLower(std::wstring_view s) {
    std::wstring out(s);
    std::transform(out.begin(), out.end(), out.begin(), [](wchar_t c) { return static_cast<wchar_t>(std::towlower(c)); });
    return out;
}

std::wstring toUpper(std::wstring_view s) {
    std::wstring out(s);
    std::transform(out.begin(), out.end(), out.begin(), [](wchar_t c) { return static_cast<wchar_t>(std::towupper(c)); });
    return out;
}

std::wstring toTitle(std::wstring_view s) {
    std::wstring out(s);
    bool newWord = true;
    for (wchar_t& c : out) {
        if (std::iswalpha(c)) {
            c = static_cast<wchar_t>(newWord ? std::towupper(c) : std::towlower(c));
            newWord = false;
        } else {
            newWord = true;
        }
    }
    return out;
}

std::wstring replacePlain(std::wstring text, const std::wstring& find, const std::wstring& repl, bool caseSensitive) {
    if (find.empty()) return text;
    if (caseSensitive) {
        std::size_t pos = 0;
        while ((pos = text.find(find, pos)) != std::wstring::npos) {
            text.replace(pos, find.size(), repl);
            pos += repl.size();
        }
        return text;
    }
    const auto lowerFind = toLower(find);
    std::size_t pos = 0;
    while (pos < text.size()) {
        const auto lowerText = toLower(text);
        const auto hit = lowerText.find(lowerFind, pos);
        if (hit == std::wstring::npos) break;
        text.replace(hit, find.size(), repl);
        pos = hit + repl.size();
    }
    return text;
}

std::wstring formatNumber(int value, int padding) {
    std::wostringstream ss;
    if (padding > 0) {
        ss << std::setw(padding) << std::setfill(L'0');
    }
    ss << value;
    return ss.str();
}

} // namespace

std::vector<BatchRenamePreviewRow> BatchRename::preview(
    const std::vector<std::wstring>& originalNames,
    const BatchRenameRule& rule) {
    std::vector<BatchRenamePreviewRow> rows;
    rows.reserve(originalNames.size());

    std::unordered_map<std::wstring, int> seenLower;

    for (std::size_t idx = 0; idx < originalNames.size(); ++idx) {
        const auto& orig = originalNames[idx];
        const auto dot = orig.find_last_of(L'.');
        const bool hasExt = (dot != std::wstring::npos && dot > 0);
        std::wstring stem = hasExt ? orig.substr(0, dot) : orig;
        const std::wstring ext = hasExt ? orig.substr(dot) : L"";

        if (!rule.findText.empty()) {
            if (rule.useRegex) {
                try {
                    auto flags = std::regex_constants::ECMAScript;
                    if (!rule.caseSensitive) {
                        flags |= std::regex_constants::icase;
                    }
                    std::wregex re(rule.findText, flags);
                    stem = std::regex_replace(stem, re, rule.replaceText);
                } catch (...) {
                    // Invalid regex: keep stem unchanged until user finishes typing.
                }
            } else {
                stem = replacePlain(stem, rule.findText, rule.replaceText, rule.caseSensitive);
            }
        }

        if (!rule.prefix.empty()) {
            stem = rule.prefix + stem;
        }
        if (!rule.suffix.empty()) {
            stem += rule.suffix;
        }
        if (rule.numberPadding > 0) {
            stem += formatNumber(rule.startNumber + static_cast<int>(idx), rule.numberPadding);
        }

        switch (rule.caseTransform) {
        case CaseTransform::Keep: break;
        case CaseTransform::Lower: stem = toLower(stem); break;
        case CaseTransform::Upper: stem = toUpper(stem); break;
        case CaseTransform::Title: stem = toTitle(stem); break;
        }

        const std::wstring proposed = stem + ext;
        const bool invalid = proposed.empty() || proposed.find_first_of(L"\\/:*?\"<>|") != std::wstring::npos;
        const auto key = toLower(proposed);
        ++seenLower[key];

        rows.push_back(BatchRenamePreviewRow{
            orig,
            proposed,
            proposed != orig,
            invalid,
        });
    }

    for (auto& row : rows) {
        if (seenLower[toLower(row.proposedName)] > 1) {
            row.hasConflict = true;
        }
    }
    return rows;
}

} // namespace blitter::model
