#pragma once

#include "engine/ui/dgui/dgui_context.h"

#include "engine/core/error/result.h"
#include "engine/ui/editor_widgets/duct_button.h"
#include "engine/ui/ui_runtime/ui_draw_context.h"

#include <cstddef>
#include <cstdint>
#include <span>

namespace duct::editor_widgets {

struct DuctTabBarItemId {
    std::uint32_t value = 0;
};

[[nodiscard]] constexpr auto operator==(DuctTabBarItemId lhs, DuctTabBarItemId rhs) noexcept
    -> bool {
    return lhs.value == rhs.value;
}

[[nodiscard]] constexpr auto operator!=(DuctTabBarItemId lhs, DuctTabBarItemId rhs) noexcept
    -> bool {
    return !(lhs == rhs);
}

[[nodiscard]] constexpr auto IsValid(DuctTabBarItemId id) noexcept -> bool {
    return id.value != 0U;
}

struct DuctTabBarState {
    DuctTabBarItemId activeItemId{};
};

struct DuctTabBarItemDesc {
    DuctTabBarItemId itemId{};
    const char* label = nullptr;
    bool disabled = false;
    float width = 0.0F;
};

struct DuctTabBarActivationResult {
    bool activated = false;
    DuctTabBarItemId activeItemId{};
};

struct DuctTabBarItemResult {
    bool clicked = false;
    bool activated = false;
    DuctTabBarItemId activeItemId{};
    DuctButtonInteractionState interactionState = DuctButtonInteractionState::Idle;
};

struct DuctTabBarDesc {
    std::span<const DuctTabBarItemDesc> items{};
};

struct DuctTabBarResult {
    bool activated = false;
    DuctTabBarItemId activeItemId{};
    std::size_t activatedIndex = static_cast<std::size_t>(-1);
};

[[nodiscard]] auto ActivateTabBarItem(DuctTabBarState& state, const DuctTabBarItemDesc& item)
    -> Result<DuctTabBarActivationResult>;

[[nodiscard]] auto DuctTabBarItem(const dgui::DguiContext& context, DuctTabBarState& state,
                                  const DuctTabBarItemDesc& item) -> Result<DuctTabBarItemResult>;

[[nodiscard]] auto DuctTabBar(const dgui::DguiContext& context, DuctTabBarState& state,
                              const DuctTabBarDesc& desc) -> Result<DuctTabBarResult>;

} // namespace duct::editor_widgets
