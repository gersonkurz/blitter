#include "blitter/git/GitStatus.hpp"

namespace blitter::git {

std::wstring GitSummary::columnText() const {
    switch (state) {
    case WorkingCopyState::None:
        return {};
    case WorkingCopyState::Clean:
        return L"Unchanged";
    case WorkingCopyState::Modified:
        return L"Modified";
    case WorkingCopyState::Untracked:
        return L"Untracked";
    case WorkingCopyState::Ignored:
        return L"Ignored";
    case WorkingCopyState::AheadBehind: {
        std::wstring text;
        if (ahead > 0) {
            text += L"\u2191" + std::to_wstring(ahead);
        }
        if (behind > 0) {
            if (!text.empty()) {
                text += L" ";
            }
            text += L"\u2193" + std::to_wstring(behind);
        }
        return text.empty() ? L"Unchanged" : text;
    }
    }
    return {};
}

} // namespace blitter::git
