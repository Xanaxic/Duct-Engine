#pragma once

#include "engine/ui/dgui/dgui_context.h"

#include "engine/core/error/result.h"
#include "engine/ui/editor_widgets/duct_button.h"
#include "engine/ui/ui_theme/ui_theme_tokens.h"
#include "engine/ui/ui_runtime/ui_draw_context.h"

#include <cstddef>
#include <cstdint>
#include <span>

namespace duct::editor_widgets {

struct DuctToolbarItemId {
    std::uint32_t value = 0;
};

[[nodiscard]] constexpr auto operator==(DuctToolbarItemId lhs, DuctToolbarItemId rhs) noexcept
    -> bool {
    return lhs.value == rhs.value;
}

[[nodiscard]] constexpr auto operator!=(DuctToolbarItemId lhs, DuctToolbarItemId rhs) noexcept
    -> bool {
    return !(lhs == rhs);
}

[[nodiscard]] constexpr auto IsValid(DuctToolbarItemId id) noexcept -> bool {
    return id.value != 0U;
}

enum class DuctToolbarItemFlags : std::uint32_t {
    None = 0,
    Disabled = 1U << 0U,
};

[[nodiscard]] constexpr auto operator|(DuctToolbarItemFlags lhs, DuctToolbarItemFlags rhs) noexcept
    -> DuctToolbarItemFlags {
    return static_cast<DuctToolbarItemFlags>(static_cast<std::uint32_t>(lhs) |
                                             static_cast<std::uint32_t>(rhs));
}

[[nodiscard]] constexpr auto operator&(DuctToolbarItemFlags lhs, DuctToolbarItemFlags rhs) noexcept
    -> DuctToolbarItemFlags {
    return static_cast<DuctToolbarItemFlags>(static_cast<std::uint32_t>(lhs) &
                                             static_cast<std::uint32_t>(rhs));
}

[[nodiscard]] constexpr auto HasFlag(DuctToolbarItemFlags flags, DuctToolbarItemFlags flag) noexcept
    -> bool {
    return (static_cast<std::uint32_t>(flags & flag) != 0U);
}

enum class DuctToolbarItemVisual : std::uint8_t {
    Text,
    Icon,
    IconAndText,
};

struct DuctToolbarState {
    DuctToolbarItemId activeItemId{};
};

struct DuctToolbarItemDesc {
    DuctToolbarItemId itemId{};
    const char* label = nullptr;
    DuctToolbarItemFlags flags = DuctToolbarItemFlags::None;
    DuctToolbarItemVisual visual = DuctToolbarItemVisual::Text;
    ui_theme::EditorIconRole iconRole = ui_theme::EditorIconRole::DuctLogo;
    float width = 0.0F;
    float height = 0.0F;
};

struct DuctToolbarActivationResult {
    bool activated = false;
    DuctToolbarItemId activeItemId{};
};

struct DuctToolbarItemResult {
    bool clicked = false;
    bool activated = false;
    DuctToolbarItemId activeItemId{};
    DuctButtonInteractionState interactionState = DuctButtonInteractionState::Idle;
};

struct DuctToolbarDesc {
    std::span<const DuctToolbarItemDesc> items{};
    bool horizontal = true;
};

struct DuctToolbarResult {
    bool activated = false;
    DuctToolbarItemId activeItemId{};
    std::size_t activatedIndex = static_cast<std::size_t>(-1);
};

[[nodiscard]] auto ActivateToolbarItem(DuctToolbarState& state, const DuctToolbarItemDesc& item)
    -> Result<DuctToolbarActivationResult>;

[[nodiscard]] auto DuctToolbarItem(const dgui::DguiContext& context, DuctToolbarState& state,
                                   const DuctToolbarItemDesc& item)
    -> Result<DuctToolbarItemResult>;

[[nodiscard]] auto DuctToolbar(const dgui::DguiContext& context, DuctToolbarState& state,
                               const DuctToolbarDesc& desc) -> Result<DuctToolbarResult>;

} // namespace duct::editor_widgets
