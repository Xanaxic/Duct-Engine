#include "duct_segmented_control.h"

#include "engine/core/error/result_macros.h"
#include "engine/ui/editor_widgets/duct_raised_surface.h"

namespace duct::editor_widgets {

auto SegmentedControl(const dgui::Context& context, dgui::Canvas& canvas, dgui::Id id,
                      dgui::Rect rect, ui_theme::FontBinding font,
                      std::span<const SegmentOption> options, bool disabled,
                      ui_theme::ColorRole surface) -> Result<SegmentedControlResult> {
    using Color = ui_theme::ColorRole;
    DUCT_TRY_ASSIGN(const auto scale, context.LayoutScale());
    const float inset = 2.0F * scale.Value();
    const float width = rect.max.x - rect.min.x - 2.0F * inset;
    if (!id.IsValid() || options.empty() || width <= 0.0F ||
        rect.max.y - rect.min.y <= 2.0F * inset)
        return Result<SegmentedControlResult>::Ok({});
    const float segmentWidth = width / static_cast<float>(options.size());
    DUCT_TRY(DrawFormFieldSurface(context, canvas, rect, 4 * scale.Value(), false, surface));
    const float segmentRadius = 3 * scale.Value();
    DUCT_TRY_ASSIGN(const auto selected,
                    context.ResolveColor(surface == Color::SurfaceInset ? Color::SurfaceInset
                                                                        : Color::SurfaceSelected));
    DUCT_TRY_ASSIGN(const auto hover, context.ResolveColor(surface == Color::SurfaceInset
                                                               ? Color::SurfaceChrome
                                                               : Color::SurfaceRaisedHover));
    DUCT_TRY_ASSIGN(const auto active, context.ResolveColor(Color::SurfaceActive));
    DUCT_TRY_ASSIGN(const auto accent, context.ResolveColor(Color::Accent));
    DUCT_TRY_ASSIGN(const auto text, context.ResolveColor(Color::TextPrimary));
    DUCT_TRY_ASSIGN(const auto secondary, context.ResolveColor(Color::TextSecondary));
    SegmentedControlResult result;
    for (std::size_t i = 0; i < options.size(); ++i) {
        const auto& option = options[i];
        const float x = rect.min.x + inset + static_cast<float>(i) * segmentWidth;
        const dgui::Rect segment{{x, rect.min.y + inset}, {x + segmentWidth, rect.max.y - inset}};
        DUCT_TRY_ASSIGN(const auto hit,
                        canvas.HitTarget({.id = option.id, .rect = segment, .disabled = disabled}));
        if (option.selected || hit.hovered || hit.active)
            DUCT_TRY(canvas.AddRectFilled(segment.min, segment.max,
                                          hit.active    ? active
                                          : hit.hovered ? hover
                                                        : selected,
                                          segmentRadius));
        if (option.selected)
            DUCT_TRY(canvas.AddRect(segment.min, segment.max, accent, segmentRadius, 1.0F));
        DUCT_TRY_ASSIGN(
            auto clip,
            canvas.BeginClipScope({.min = segment.min, .max = segment.max, .intersect = true}));
        DUCT_TRY_ASSIGN(const auto size, canvas.MeasureText(font, option.label));
        DUCT_TRY(canvas.AddText(font,
                                {(segment.min.x + segment.max.x - size.x) * 0.5F,
                                 (segment.min.y + segment.max.y - size.y) * 0.5F},
                                option.selected || hit.hovered ? text : secondary, option.label));
        DUCT_TRY(clip.End());
        if (!disabled && hit.pressed && !option.selected)
            result.pressed = i;
        if (hit.hovered || (hit.focused && !result.hovered)) {
            result.hovered = i;
            result.hoveredRect = segment;
            result.focused = hit.focused;
        }
    }
    return Result<SegmentedControlResult>::Ok(result);
}

} // namespace duct::editor_widgets
