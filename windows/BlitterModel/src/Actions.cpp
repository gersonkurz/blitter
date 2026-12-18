#include "blitter/model/Actions.hpp"

namespace blitter::model {

const std::vector<ActionDescriptor>& ActionRegistry::builtIn() {
    static const std::vector<ActionDescriptor> actions = {
        {"open", L"Open", L"Enter", ActionEffect::Opens},
        {"edit-in-other-pane", L"Edit in Other Pane", L"F4", ActionEffect::Opens},
        {"edit-in-this-pane", L"Edit in This Pane", L"", ActionEffect::Opens},
        {"switch-side", L"Switch Active Side", L"Tab", ActionEffect::View},
        {"copy", L"Copy", L"Ctrl+C", ActionEffect::NotAutomated},
        {"copy-path", L"Copy Path", L"Ctrl+Alt+C", ActionEffect::NotAutomated},
        {"copy-name", L"Copy Name", L"Ctrl+Shift+Alt+C", ActionEffect::NotAutomated},
        {"rename", L"Rename", L"F2", ActionEffect::NotAutomated},
        {"batch-rename", L"Batch Rename\u2026", L"Shift+F2", ActionEffect::NotAutomated},
        {"copy-to-other-side", L"Copy to Other Side", L"F5", ActionEffect::Changes},
        {"move-to-other-side", L"Move to Other Side", L"F6", ActionEffect::Changes},
        {"reveal-in-explorer", L"Reveal in Explorer", L"Ctrl+Alt+R", ActionEffect::Opens},
        {"move-to-trash", L"Move to Recycle Bin", L"Delete", ActionEffect::Changes},
        {"delete-immediately", L"Delete Immediately", L"Shift+Delete", ActionEffect::NotAutomated},
        {"folder-sizes", L"Calculate Folder Sizes", L"Ctrl+Alt+S", ActionEffect::View},
        {"new-folder", L"New Folder", L"Ctrl+Shift+N", ActionEffect::Changes},
        {"compare-files", L"Compare Files", L"Ctrl+Alt+D", ActionEffect::Opens},
        {"compare-folders", L"Compare Folders", L"Ctrl+Shift+Alt+D", ActionEffect::Opens},
        {"select-differences", L"Select Differences", L"", ActionEffect::View},
        {"git-clone", L"Git Clone\u2026", L"", ActionEffect::View},
        {"git-log", L"Git Log\u2026", L"", ActionEffect::View},
        {"git-sync", L"Git Sync\u2026", L"", ActionEffect::View},
        {"git-clean", L"Git Clean\u2026", L"", ActionEffect::View},
        {"git-commit", L"Git Commit\u2026", L"", ActionEffect::View},
        {"undo", L"Undo", L"Ctrl+Z", ActionEffect::Changes},
        {"toggle-hidden-files", L"Show Hidden Files", L"Ctrl+H", ActionEffect::View},
        {"toggle-drag-copies", L"Drag and Drop Copies", L"Ctrl+Shift+M", ActionEffect::View},
        {"refresh", L"Refresh", L"Ctrl+R", ActionEffect::View},
        {"new-tab", L"New Tab", L"Ctrl+T", ActionEffect::View},
        {"close-tab", L"Close Tab", L"Ctrl+W", ActionEffect::View},
        {"next-tab", L"Next Tab", L"Ctrl+Tab", ActionEffect::View},
        {"prev-tab", L"Previous Tab", L"Ctrl+Shift+Tab", ActionEffect::View},
        {"toggle-single-pane", L"Toggle Single Pane", L"Ctrl+\\", ActionEffect::View},
        {"reset-split-ratio", L"Reset Split Ratio", L"Ctrl+Shift+0", ActionEffect::View},
        {"toggle-pane-mode", L"Toggle Pane Mode", L"Ctrl+Shift+E", ActionEffect::View},
    };
    return actions;
}

const ActionDescriptor* ActionRegistry::find(std::string_view id) {
    for (const auto& action : builtIn()) {
        if (action.id == id) {
            return &action;
        }
    }
    return nullptr;
}

} // namespace blitter::model
