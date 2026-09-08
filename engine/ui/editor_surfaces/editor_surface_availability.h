#pragma once
#include "engine/ui/ui_runtime/ui_scale_environment.h"

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_canvas.h"
#include "engine/ui/ui_theme/ui_theme_tokens.h"

#include <cstdint>
#include <string_view>

namespace duct::editor {

enum class SurfaceAvailabilityState : std::uint8_t {
    Ready,
    Unavailable,
};

struct SurfaceAvailability {
    SurfaceAvailabilityState state = SurfaceAvailabilityState::Ready;
    std::string_view reason{};
};

[[nodiscard]] constexpr auto SurfaceIsReady(SurfaceAvailability availability) noexcept
    -> bool {
    return availability.state == SurfaceAvailabilityState::Ready;
}

struct UnavailableSurfaceDesc {
    dgui::Rect rect{};
    SurfaceAvailability availability{};
    ui_theme::UiFontBinding titleFont{};
    ui_theme::UiFontBinding bodyFont{};
    dgui::Color background = 0;
    dgui::Color titleColor = 0;
    dgui::Color reasonColor = 0;
    ui_runtime::UiLayoutScale uiScale;
};

[[nodiscard]] auto ValidateSurfaceAvailability(SurfaceAvailability availability)
    -> Result<void>;
[[nodiscard]] auto DrawUnavailableSurface(dgui::Canvas& canvas,
                                                const UnavailableSurfaceDesc& desc)
    -> Result<void>;

} // namespace duct::editor
