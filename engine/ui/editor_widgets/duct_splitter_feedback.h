#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_canvas.h"
#include "engine/ui/dgui/dgui_context.h"
#include "engine/ui/ui_runtime/ui_scale_environment.h"

namespace duct::editor_widgets {

struct SplitterFeedbackDesc {
    dgui::Rect rect{};
    bool vertical = true;
    bool active = false;
    ui_runtime::LayoutScale scale;
};

// Draws the catalog hover/drag line in a nonempty rect. The caller skips absent/disabled splitters
// and owns hit testing, capture and cursor selection.
[[nodiscard]] auto DrawSplitterFeedback(const dgui::Context& context, dgui::Canvas& canvas,
                                        const SplitterFeedbackDesc& desc) -> Result<void>;

} // namespace duct::editor_widgets
