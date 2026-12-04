#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace blitter::model {

enum class ActionEffect {
    View,
    Opens,
    Changes,
    NotAutomated,
};

struct ActionDescriptor {
    std::string id;
    std::wstring title;
    std::wstring defaultShortcut;
    ActionEffect effect = ActionEffect::View;
};

class ActionRegistry {
public:
    static const std::vector<ActionDescriptor>& builtIn();
    static const ActionDescriptor* find(std::string_view id);
};

} // namespace blitter::model
