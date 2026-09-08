#pragma once
#include "engine/ui/ui_runtime/ui_scale_environment.h"

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_canvas.h"
#include "engine/ui/dgui/dgui_context.h"

#include <cstdint>

namespace duct::editor_widgets {

enum class RaisedSurfaceState : std::uint8_t {
    Rest,
    Hovered,
    Pressed,
};

struct RaisedSurfaceDesc {
    dgui::Rect rect{};
    dgui::Color baseColor = 0;
    dgui::Color tintColor = 0;
    float rounding = 0.0F;
    RaisedSurfaceState state = RaisedSurfaceState::Rest;
};

struct InsetSurfaceDesc {
    dgui::Rect rect{};
    float rounding = 0.0F;
    ui_runtime::UiLayoutScale scale;
};

[[nodiscard]] auto DrawRaisedSurface(dgui::Canvas& canvas,
                                         const RaisedSurfaceDesc& desc) -> Result<void>;
[[nodiscard]] auto DrawInsetSurface(const dgui::Context& context, dgui::Canvas& canvas,
                                        const InsetSurfaceDesc& desc) -> Result<void>;

} // namespace duct::editor_widgets
