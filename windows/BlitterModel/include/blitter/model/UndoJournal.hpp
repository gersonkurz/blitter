#pragma once

#include "blitter/core/FileOperations.hpp"

#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace blitter::model {

enum class UndoKind {
    Copy,
    Move,
    Rename,
    BatchRename,
    NewFolder,
};

struct UndoEntry {
    UndoKind kind = UndoKind::Move;
    std::wstring title;
    std::vector<std::pair<std::wstring, std::wstring>> pairs; // (originalSource, newDestination)
};

class UndoJournal {
public:
    void record(UndoEntry entry);
    bool canUndo() const noexcept { return !stack_.empty(); }
    std::wstring undoTitle() const;
    std::optional<UndoEntry> popLast();
    static core::FileOpResult execute(const UndoEntry& entry);
    std::optional<core::FileOpResult> undoLast();
    void clear() noexcept { stack_.clear(); }

private:
    std::vector<UndoEntry> stack_;
};

} // namespace blitter::model
