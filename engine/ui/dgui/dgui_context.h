#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_style.h"
#include "engine/ui/ui_runtime/ui_draw_context.h"

namespace duct::dgui {

struct DguiVec2 {
    float x = 0.0F;
    float y = 0.0F;
};

struct DguiRect {
    DguiVec2 min{};
    DguiVec2 max{};

    [[nodiscard]] constexpr auto Width() const noexcept -> float { return max.x - min.x; }
    [[nodiscard]] constexpr auto Height() const noexcept -> float { return max.y - min.y; }
};

struct DguiContext {
    const ui_runtime::UiDrawContext* ui = nullptr;
    DguiStyle style{};
};

[[nodiscard]] auto BeginDguiFrame(const ui_runtime::UiDrawContext& ui) -> Result<DguiContext>;

} // namespace duct::dgui
