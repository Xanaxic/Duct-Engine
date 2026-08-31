#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_context.h"
#include "engine/ui/dgui/dgui_id.h"
#include "engine/ui/ui_theme/ui_theme_tokens.h"

#include <cstdint>

namespace duct::dgui {

enum class DguiButtonVariant : std::uint8_t {
    Primary,
    Secondary,
    Danger,
    DangerSolid,
    Ghost,
};

enum class DguiButtonInteractionState : std::uint8_t {
    Idle,
    Hovered,
    Pressed,
    Disabled,
    Selected,
};

// Unique visual interpretation of per-frame button facts.
// Priority: Disabled > forcedState > Pressed > Hovered > Selected > Idle.
[[nodiscard]] auto ResolveDguiButtonInteractionState(
    const DguiInteractionResult& interaction, bool disabled = false, bool selected = false,
    DguiButtonInteractionState forcedState = DguiButtonInteractionState::Idle) noexcept
    -> DguiButtonInteractionState;

struct DguiButtonDesc {
    DguiId id{};
    const char* label = nullptr;
    DguiButtonVariant variant = DguiButtonVariant::Secondary;
    DguiButtonInteractionState forcedState = DguiButtonInteractionState::Idle;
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

struct DguiButtonResult {
    DguiInteractionResult interaction{};
    DguiButtonInteractionState interactionState = DguiButtonInteractionState::Idle;
};

[[nodiscard]] auto Button(const DguiContext& ctx, const DguiButtonDesc& desc)
    -> Result<DguiButtonResult>;
[[nodiscard]] auto IconButton(const DguiContext& ctx, const DguiButtonDesc& desc)
    -> Result<DguiButtonResult>;
} // namespace duct::dgui
