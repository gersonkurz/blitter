#pragma once

#include <string>

namespace blitter::git {

enum class WorkingCopyState {
    None,
    Clean,
    Modified,
    AheadBehind,
    Untracked,
    Ignored,
};

struct GitSummary {
    WorkingCopyState state = WorkingCopyState::None;
    int ahead = 0;
    int behind = 0;

    std::wstring columnText() const;
};

} // namespace blitter::git
