#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/imgui_theme/imgui_theme_tokens.h"
#include "engine/ui/ui_runtime/ui_draw_context.h"

#include <cstdint>

namespace duct::editor_widgets {

enum class DuctButtonVariant : std::uint8_t {
    Primary,
    Secondary,
    Danger,
};

enum class DuctButtonStateFlags : std::uint32_t {
    None = 0,
    Selected = 1U << 0U,
    Disabled = 1U << 1U,
};

[[nodiscard]] constexpr auto operator|(DuctButtonStateFlags lhs,
                                       DuctButtonStateFlags rhs) noexcept
    -> DuctButtonStateFlags {
    return static_cast<DuctButtonStateFlags>(static_cast<std::uint32_t>(lhs) |
                                             static_cast<std::uint32_t>(rhs));
}

[[nodiscard]] constexpr auto operator&(DuctButtonStateFlags lhs,
                                       DuctButtonStateFlags rhs) noexcept
    -> DuctButtonStateFlags {
    return static_cast<DuctButtonStateFlags>(static_cast<std::uint32_t>(lhs) &
                                             static_cast<std::uint32_t>(rhs));
}

[[nodiscard]] constexpr auto HasFlag(DuctButtonStateFlags flags,
                                     DuctButtonStateFlags flag) noexcept -> bool {
    return (static_cast<std::uint32_t>(flags & flag) != 0U);
}

enum class DuctButtonInteractionState : std::uint8_t {
    Idle,
    Hovered,
    Pressed,
};

struct DuctButtonDesc {
    const char* label = nullptr;
    DuctButtonVariant variant = DuctButtonVariant::Secondary;
    DuctButtonStateFlags state = DuctButtonStateFlags::None;
    imgui_theme::EditorIconRole iconRole = imgui_theme::EditorIconRole::Warning;
    float width = 0.0F;
    float height = 0.0F;
};

struct DuctButtonResult {
    bool clicked = false;
    DuctButtonInteractionState interactionState = DuctButtonInteractionState::Idle;
};

[[nodiscard]] auto DuctTextButton(const ui_runtime::UiDrawContext& ui,
                                  const DuctButtonDesc& desc) -> Result<DuctButtonResult>;
[[nodiscard]] auto DuctIconButton(const ui_runtime::UiDrawContext& ui,
                                  const DuctButtonDesc& desc) -> Result<DuctButtonResult>;
[[nodiscard]] auto DuctToolButton(const ui_runtime::UiDrawContext& ui,
                                  const DuctButtonDesc& desc) -> Result<DuctButtonResult>;

} // namespace duct::editor_widgets
