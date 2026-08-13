#pragma once

#include "engine/ui/dgui/dgui_context.h"
#include "engine/ui/dgui/dgui_id.h"
#include "engine/ui/dgui/dgui_widgets.h"
#include "engine/ui/editor_widgets/duct_action.h"

#include "engine/core/error/result.h"
#include "engine/ui/ui_theme/ui_theme_tokens.h"

#include <cstdint>

namespace duct::editor_widgets {

enum class DuctButtonStateFlags : std::uint32_t {
    None = 0,
    Selected = 1U << 0U,
    Disabled = 1U << 1U,
};

[[nodiscard]] constexpr auto operator|(DuctButtonStateFlags lhs, DuctButtonStateFlags rhs) noexcept
    -> DuctButtonStateFlags {
    return static_cast<DuctButtonStateFlags>(static_cast<std::uint32_t>(lhs) |
                                             static_cast<std::uint32_t>(rhs));
}

[[nodiscard]] constexpr auto operator&(DuctButtonStateFlags lhs, DuctButtonStateFlags rhs) noexcept
    -> DuctButtonStateFlags {
    return static_cast<DuctButtonStateFlags>(static_cast<std::uint32_t>(lhs) &
                                             static_cast<std::uint32_t>(rhs));
}

[[nodiscard]] constexpr auto HasFlag(DuctButtonStateFlags flags, DuctButtonStateFlags flag) noexcept
    -> bool {
    return (static_cast<std::uint32_t>(flags & flag) != 0U);
}

struct DuctButtonDesc {
    dgui::DguiId id{};
    const char* label = nullptr;
    DuctActionSemantics semantics{};
    DuctButtonStateFlags state = DuctButtonStateFlags::None;
    ui_theme::EditorIconRole iconRole = ui_theme::EditorIconRole::DuctLogo;
    ui_theme::UiFontRole fontRole = ui_theme::UiFontRole::Ui;
    float width = 0.0F;
    float height = 0.0F;
    float iconSize = 0.0F;
    float iconOffsetX = -1.0F;
    float labelOffsetX = -1.0F;
};

struct DuctButtonResult {
    dgui::DguiInteractionResult interaction{};
    dgui::DguiButtonInteractionState interactionState = dgui::DguiButtonInteractionState::Idle;
    bool clicked = false;
};

[[nodiscard]] auto DuctTextButton(const dgui::DguiContext& context, const DuctButtonDesc& desc)
    -> Result<DuctButtonResult>;
[[nodiscard]] auto DuctIconButton(const dgui::DguiContext& context, const DuctButtonDesc& desc)
    -> Result<DuctButtonResult>;
[[nodiscard]] auto DuctToolButton(const dgui::DguiContext& context, const DuctButtonDesc& desc)
    -> Result<DuctButtonResult>;

} // namespace duct::editor_widgets
