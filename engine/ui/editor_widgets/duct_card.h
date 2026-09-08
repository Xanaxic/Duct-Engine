#pragma once
#include "engine/ui/ui_runtime/ui_scale_environment.h"

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_canvas.h"
#include "engine/ui/dgui/dgui_id.h"
#include "engine/ui/dgui/dgui_widgets.h"

#include <cstdint>

namespace duct::editor_widgets {

enum class CardKind : std::uint8_t {
    ProjectManagerTemplate,
};

struct CardDesc {
    dgui::Id id{};
    dgui::Rect rect{};
    CardKind kind = CardKind::ProjectManagerTemplate;
    bool selected = false;
    bool disabled = false;
    ui_runtime::UiLayoutScale scale;
};

struct CardResult {
    dgui::InteractionResult interaction{};
    dgui::ButtonInteractionState interactionState = dgui::ButtonInteractionState::Idle;
};

/// Draws catalog card chrome while the caller retains domain content and selection state.
/// ProjectManagerTemplate preserves the approved Project Manager template pixels.
[[nodiscard]] auto Card(const dgui::Context& context, dgui::Canvas& canvas,
                            const CardDesc& desc) -> Result<CardResult>;

} // namespace duct::editor_widgets
