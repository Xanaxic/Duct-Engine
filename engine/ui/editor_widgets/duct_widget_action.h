#pragma once

#include "engine/ui/editor_widgets/duct_action.h"
#include "engine/ui/ui_theme/ui_theme_tokens.h"

#include <cstdint>

namespace duct::editor_widgets {

struct WidgetActionId {
    std::uint32_t value = 0;
};

[[nodiscard]] constexpr auto IsValid(WidgetActionId id) noexcept -> bool {
    return id.value != 0U;
}

struct WidgetActionDesc {
    WidgetActionId actionId{};
    const char* label = nullptr;
    ActionSemantics semantics{};
    bool disabled = false;
    bool iconOnly = false;
    bool hasIcon = false;
    ui_theme::EditorIconRole iconRole = ui_theme::EditorIconRole::DuctLogo;
    float width = 0.0F;
    float height = 0.0F;
};

} // namespace duct::editor_widgets
