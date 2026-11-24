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
    ui_runtime::LayoutScale scale;
};

[[nodiscard]] auto DrawRaisedSurface(dgui::Canvas& canvas, const RaisedSurfaceDesc& desc)
    -> Result<void>;
[[nodiscard]] auto DrawInsetSurface(const dgui::Context& context, dgui::Canvas& canvas,
                                    const InsetSurfaceDesc& desc) -> Result<void>;

// Flat field surface shared by form text, numbers and direct choices.
[[nodiscard]] auto DrawFormFieldSurface(const dgui::Context& context, dgui::Canvas& canvas,
                                        dgui::Rect rect, float rounding, bool hovered,
                                        ui_theme::ColorRole fillRole) -> Result<void>;
[[nodiscard]] auto DrawFormFieldFocus(const dgui::Context& context, dgui::Canvas& canvas,
                                      dgui::Rect rect, float rounding) -> Result<void>;

} // namespace duct::editor_widgets
