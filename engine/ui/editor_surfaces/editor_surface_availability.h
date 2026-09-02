#pragma once
#include "engine/ui/ui_runtime/ui_scale_environment.h"

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_canvas.h"
#include "engine/ui/ui_theme/ui_theme_tokens.h"

#include <cstdint>
#include <string_view>

namespace duct::editor {

enum class EditorSurfaceAvailabilityState : std::uint8_t {
    Ready,
    Unavailable,
};

struct EditorSurfaceAvailability {
    EditorSurfaceAvailabilityState state = EditorSurfaceAvailabilityState::Ready;
    std::string_view reason{};
};

[[nodiscard]] constexpr auto EditorSurfaceIsReady(EditorSurfaceAvailability availability) noexcept
    -> bool {
    return availability.state == EditorSurfaceAvailabilityState::Ready;
}

struct EditorUnavailableSurfaceDesc {
    dgui::DguiRect rect{};
    EditorSurfaceAvailability availability{};
    ui_theme::UiFontBinding titleFont{};
    ui_theme::UiFontBinding bodyFont{};
    dgui::DguiColor background = 0;
    dgui::DguiColor titleColor = 0;
    dgui::DguiColor reasonColor = 0;
    ui_runtime::UiLayoutScale uiScale;
};

[[nodiscard]] auto ValidateEditorSurfaceAvailability(EditorSurfaceAvailability availability)
    -> Result<void>;
[[nodiscard]] auto DrawEditorUnavailableSurface(dgui::DguiCanvas& canvas,
                                                const EditorUnavailableSurfaceDesc& desc)
    -> Result<void>;

} // namespace duct::editor
