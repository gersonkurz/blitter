#pragma once

#include <string>
#include <vector>

namespace blitter::model {

enum class CaseTransform {
    Keep,
    Lower,
    Upper,
    Title,
};

struct BatchRenameRule {
    std::wstring findText;
    std::wstring replaceText;
    bool useRegex = false;
    bool caseSensitive = false;
    std::wstring prefix;
    std::wstring suffix;
    CaseTransform caseTransform = CaseTransform::Keep;
    int startNumber = 1;
    int numberPadding = 0; // 0 = disabled, e.g. 3 -> 001, 002
};

struct BatchRenamePreviewRow {
    std::wstring originalName;
    std::wstring proposedName;
    bool changed = false;
    bool hasConflict = false;
};

struct BatchRename {
    static std::vector<BatchRenamePreviewRow> preview(
        const std::vector<std::wstring>& originalNames,
        const BatchRenameRule& rule);
};

} // namespace blitter::model
