#include "engine/ui/editor_widgets/duct_splitter_feedback.h"

#include "engine/core/error/result_macros.h"
#include "engine/ui/ui_theme/ui_theme.h"

namespace duct::editor_widgets {

auto DrawSplitterFeedback(const dgui::Context& context, dgui::Canvas& canvas,
                          const SplitterFeedbackDesc& desc) -> Result<void> {
    DUCT_TRY_ASSIGN(auto color,
                    context.ResolveColor(desc.active ? ui_theme::ColorRole::Accent
                                                     : ui_theme::ColorRole::BorderStrong));
    const float halfThickness = (desc.active ? 1.0F : 0.5F) * desc.scale.Value();
    auto line = desc.rect;
    if (desc.vertical) {
        const float center = (line.min.x + line.max.x) * 0.5F;
        line.min.x = center - halfThickness;
        line.max.x = center + halfThickness;
    } else {
        const float center = (line.min.y + line.max.y) * 0.5F;
        line.min.y = center - halfThickness;
        line.max.y = center + halfThickness;
    }
    return canvas.AddRectFilled(line.min, line.max, color);
}

} // namespace duct::editor_widgets
