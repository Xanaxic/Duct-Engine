#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_context.h"
#include "engine/ui/imgui_theme/imgui_theme_tokens.h"

#include <cstddef>
#include <cstdint>

namespace duct::dgui {

enum class DguiButtonVariant : std::uint8_t {
    Primary,
    Secondary,
    Danger,
    Ghost,
};

enum class DguiButtonInteractionState : std::uint8_t {
    Idle,
    Hovered,
    Pressed,
    Disabled,
    Selected,
};

struct DguiButtonDesc {
    const char* label = nullptr;
    DguiButtonVariant variant = DguiButtonVariant::Secondary;
    DguiButtonInteractionState forcedState = DguiButtonInteractionState::Idle;
    bool selected = false;
    bool disabled = false;
    bool hasIcon = false;
    imgui_theme::EditorIconRole iconRole = imgui_theme::EditorIconRole::DuctLogo;
    float width = 0.0F;
    float height = 0.0F;
};

struct DguiButtonResult {
    bool clicked = false;
    DguiButtonInteractionState interactionState = DguiButtonInteractionState::Idle;
};

enum class DguiStatusKind : std::uint8_t {
    Neutral,
    Success,
    Warning,
    Error,
};

struct DguiStatusBadgeDesc {
    const char* label = nullptr;
    DguiStatusKind kind = DguiStatusKind::Neutral;
};

struct DguiDenseRowDesc {
    const char* label = nullptr;
    const char* detail = nullptr;
    const char* status = nullptr;
    bool selected = false;
    bool disabled = false;
    float width = 0.0F;
    float height = 0.0F;
};

struct DguiCardDesc {
    const char* label = nullptr;
    const char* detail = nullptr;
    bool selected = false;
    float width = 0.0F;
    float height = 0.0F;
};

struct DguiSidebarItemDesc {
    const char* label = nullptr;
    bool selected = false;
    bool disabled = false;
    float width = 0.0F;
    float height = 0.0F;
};

struct DguiShellResult {
    bool clicked = false;
    bool hovered = false;
    bool active = false;
};

struct DguiSearchBoxDesc {
    const char* label = nullptr;
    char* buffer = nullptr;
    std::size_t bufferSize = 0;
    const char* placeholder = nullptr;
    float width = 0.0F;
};

struct DguiSearchBoxResult {
    bool changed = false;
    bool active = false;
};

[[nodiscard]] auto Button(const DguiContext& ctx, const DguiButtonDesc& desc)
    -> Result<DguiButtonResult>;
[[nodiscard]] auto IconButton(const DguiContext& ctx, const DguiButtonDesc& desc)
    -> Result<DguiButtonResult>;
[[nodiscard]] auto StatusBadge(const DguiContext& ctx, const DguiStatusBadgeDesc& desc)
    -> Result<void>;
[[nodiscard]] auto DenseRow(const DguiContext& ctx, const DguiDenseRowDesc& desc)
    -> Result<DguiShellResult>;
[[nodiscard]] auto Card(const DguiContext& ctx, const DguiCardDesc& desc)
    -> Result<DguiShellResult>;
[[nodiscard]] auto SidebarItem(const DguiContext& ctx, const DguiSidebarItemDesc& desc)
    -> Result<DguiShellResult>;
[[nodiscard]] auto SearchBox(const DguiContext& ctx, const DguiSearchBoxDesc& desc)
    -> Result<DguiSearchBoxResult>;

} // namespace duct::dgui
