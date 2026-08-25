#pragma once
#include "engine/ui/ui_runtime/ui_scale_environment.h"

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_canvas.h"
#include "engine/ui/dgui/dgui_id.h"
#include "engine/ui/dgui/dgui_widgets.h"

#include <cstdint>

namespace duct::editor_widgets {

enum class DuctCardKind : std::uint8_t {
    ProjectManagerTemplate,
};

struct DuctCardDesc {
    dgui::DguiId id{};
    dgui::DguiRect rect{};
    DuctCardKind kind = DuctCardKind::ProjectManagerTemplate;
    bool selected = false;
    bool disabled = false;
    ui_runtime::UiLayoutScale scale;
};

struct DuctCardResult {
    dgui::DguiInteractionResult interaction{};
    dgui::DguiButtonInteractionState interactionState = dgui::DguiButtonInteractionState::Idle;
};

/// Draws catalog card chrome while the caller retains domain content and selection state.
/// ProjectManagerTemplate preserves the approved Project Manager template pixels.
[[nodiscard]] auto DuctCard(const dgui::DguiContext& context, dgui::DguiCanvas& canvas,
                            const DuctCardDesc& desc) -> Result<DuctCardResult>;

} // namespace duct::editor_widgets
