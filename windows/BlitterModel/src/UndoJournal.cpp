#include "blitter/model/UndoJournal.hpp"
#include "blitter/core/Paths.hpp"

#include <algorithm>

namespace blitter::model {

void UndoJournal::record(UndoEntry entry) {
    if (entry.pairs.empty()) {
        return;
    }
    stack_.push_back(std::move(entry));
    if (stack_.size() > 32) {
        stack_.erase(stack_.begin());
    }
}

std::wstring UndoJournal::undoTitle() const {
    if (stack_.empty()) {
        return L"Undo";
    }
    return L"Undo " + stack_.back().title;
}

std::optional<core::FileOpResult> UndoJournal::undoLast() {
    if (stack_.empty()) {
        return std::nullopt;
    }
    const UndoEntry entry = std::move(stack_.back());
    stack_.pop_back();

    core::FileOpResult result;
    switch (entry.kind) {
    case UndoKind::Copy:
    case UndoKind::NewFolder: {
        std::vector<std::wstring> created;
        created.reserve(entry.pairs.size());
        for (const auto& [src, dst] : entry.pairs) {
            created.push_back(dst);
        }
        result = core::FileOperations::moveToRecycleBin(created);
        break;
    }
    case UndoKind::Move: {
        for (auto it = entry.pairs.rbegin(); it != entry.pairs.rend(); ++it) {
            const auto& [origSrc, movedDst] = *it;
            const auto sub = core::FileOperations::moveItems({movedDst}, core::Paths::parent(origSrc));
            result.errors.insert(result.errors.end(), sub.errors.begin(), sub.errors.end());
            result.affectedPairs.insert(result.affectedPairs.end(), sub.affectedPairs.begin(), sub.affectedPairs.end());
        }
        break;
    }
    case UndoKind::Rename:
    case UndoKind::BatchRename: {
        for (auto it = entry.pairs.rbegin(); it != entry.pairs.rend(); ++it) {
            const auto& [origSrc, renamedDst] = *it;
            const auto origName = core::Paths::fileName(origSrc);
            const auto sub = core::FileOperations::renameItem(renamedDst, origName);
            result.errors.insert(result.errors.end(), sub.errors.begin(), sub.errors.end());
            result.affectedPairs.insert(result.affectedPairs.end(), sub.affectedPairs.begin(), sub.affectedPairs.end());
        }
        break;
    }
    }
    return result;
}

} // namespace blitter::model
