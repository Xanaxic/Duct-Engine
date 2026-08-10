#pragma once

#include "engine/ui/editor_widgets/duct_button.h"
#include "engine/ui/ui_theme/ui_theme_tokens.h"

#include <cstdint>

namespace duct::editor_widgets {

struct DuctWidgetActionId {
    std::uint32_t value = 0;
};

[[nodiscard]] constexpr auto IsValid(DuctWidgetActionId id) noexcept -> bool {
    return id.value != 0U;
}

struct DuctWidgetActionDesc {
    DuctWidgetActionId actionId{};
    const char* label = nullptr;
    DuctButtonVariant variant = DuctButtonVariant::Secondary;
    DuctButtonDangerEmphasis dangerEmphasis = DuctButtonDangerEmphasis::Outline;
    bool disabled = false;
    bool iconOnly = false;
    bool hasIcon = false;
    ui_theme::EditorIconRole iconRole = ui_theme::EditorIconRole::DuctLogo;
    float width = 0.0F;
    float height = 0.0F;
};

} // namespace duct::editor_widgets
