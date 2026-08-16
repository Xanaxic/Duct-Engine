#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_canvas.h"
#include "engine/ui/dgui/dgui_context.h"

#include <cstdint>

namespace duct::editor_widgets {

enum class DuctRaisedSurfaceState : std::uint8_t {
    Rest,
    Hovered,
    Pressed,
};

struct DuctRaisedSurfaceDesc {
    dgui::DguiRect rect{};
    dgui::DguiColor baseColor = 0;
    dgui::DguiColor tintColor = 0;
    float rounding = 0.0F;
    DuctRaisedSurfaceState state = DuctRaisedSurfaceState::Rest;
};

struct DuctInsetSurfaceDesc {
    dgui::DguiRect rect{};
    float rounding = 0.0F;
    float scale = 1.0F;
};

[[nodiscard]] auto DrawDuctRaisedSurface(dgui::DguiCanvas& canvas,
                                         const DuctRaisedSurfaceDesc& desc) -> Result<void>;
[[nodiscard]] auto DrawDuctInsetSurface(const dgui::DguiContext& context, dgui::DguiCanvas& canvas,
                                        const DuctInsetSurfaceDesc& desc) -> Result<void>;

} // namespace duct::editor_widgets
