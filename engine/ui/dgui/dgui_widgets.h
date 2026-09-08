#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_context.h"
#include "engine/ui/dgui/dgui_id.h"
#include "engine/ui/ui_theme/ui_theme_tokens.h"

#include <cstdint>

namespace duct::dgui {

enum class ButtonVariant : std::uint8_t {
    Primary,
    Secondary,
    Danger,
    DangerSolid,
    Ghost,
};

enum class ButtonInteractionState : std::uint8_t {
    Idle,
    Hovered,
    Pressed,
    Disabled,
    Selected,
};

// Unique visual interpretation of per-frame button facts.
// Priority: Disabled > forcedState > Pressed > Hovered > Selected > Idle.
[[nodiscard]] auto ResolveButtonInteractionState(
    const InteractionResult& interaction, bool disabled = false, bool selected = false,
    ButtonInteractionState forcedState = ButtonInteractionState::Idle) noexcept
    -> ButtonInteractionState;

struct ButtonDesc {
    Id id{};
    const char* label = nullptr;
    ButtonVariant variant = ButtonVariant::Secondary;
    ButtonInteractionState forcedState = ButtonInteractionState::Idle;
    bool selected = false;
    bool disabled = false;
    bool hasIcon = false;
    ui_theme::EditorIconRole iconRole = ui_theme::EditorIconRole::DuctLogo;
    ui_theme::UiFontRole fontRole = ui_theme::UiFontRole::Ui;
    float width = 0.0F;
    float height = 0.0F;
    float iconSize = 0.0F;
    float iconOffsetX = -1.0F;
    float labelOffsetX = -1.0F;
};

struct ButtonResult {
    InteractionResult interaction{};
    ButtonInteractionState interactionState = ButtonInteractionState::Idle;
};

[[nodiscard]] auto Button(const Context& ctx, const ButtonDesc& desc)
    -> Result<ButtonResult>;
[[nodiscard]] auto IconButton(const Context& ctx, const ButtonDesc& desc)
    -> Result<ButtonResult>;
} // namespace duct::dgui
