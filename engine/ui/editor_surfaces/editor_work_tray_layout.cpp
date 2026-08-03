#include "engine/ui/editor_surfaces/editor_work_tray_layout.h"

#include "engine/core/error/error_code.h"

#include <algorithm>
#include <cmath>

namespace duct::editor {

namespace {

[[nodiscard]] auto IsFiniteNonEmpty(const dgui::DguiRect& rect) noexcept -> bool {
    return std::isfinite(rect.min.x) && std::isfinite(rect.min.y) && std::isfinite(rect.max.x) &&
           std::isfinite(rect.max.y) && rect.Width() > 0.0F && rect.Height() > 0.0F;
}

} // namespace

auto ComputeEditorWorkTrayLayout(const EditorWorkTrayLayoutDesc& desc)
    -> Result<EditorWorkTrayLayout> {
    if (!IsFiniteNonEmpty(desc.viewport) || !IsFiniteNonEmpty(desc.strip) ||
        !std::isfinite(desc.preferredDrawerHeight) || desc.preferredDrawerHeight < 0.0F ||
        !std::isfinite(desc.uiScale) || desc.uiScale <= 0.0F) {
        return Result<EditorWorkTrayLayout>::Err(
            ErrorCode::InvalidData, "Work Tray layout requires finite non-empty geometry",
            ErrorSubsystem::Editor);
    }
    if (desc.strip.min.x != desc.viewport.min.x || desc.strip.max.x != desc.viewport.max.x ||
        desc.strip.min.y < desc.viewport.max.y || desc.strip.max.y <= desc.strip.min.y) {
        return Result<EditorWorkTrayLayout>::Err(
            ErrorCode::InvalidData,
            "Work Tray strip must share the viewport width and follow its content region",
            ErrorSubsystem::Editor);
    }

    EditorWorkTrayLayout layout{.strip = desc.strip, .open = desc.open};
    if (!desc.open) {
        return Result<EditorWorkTrayLayout>::Ok(layout);
    }

    const float minimumHeight = 220.0F * desc.uiScale;
    const float maximumHeight =
        std::max(minimumHeight, desc.viewport.Height() - 96.0F * desc.uiScale);
    layout.minimumDrawerHeight = minimumHeight;
    layout.maximumDrawerHeight = maximumHeight;
    layout.drawerHeight =
        std::clamp(desc.preferredDrawerHeight * desc.uiScale, minimumHeight, maximumHeight);
    const float drawerTop = desc.strip.max.y - layout.drawerHeight;
    layout.drawer = {
        .min = {.x = desc.viewport.min.x, .y = drawerTop},
        .max = {.x = desc.viewport.max.x, .y = desc.strip.max.y},
    };
    layout.resizeHandle = {
        .min = {.x = layout.drawer.min.x, .y = drawerTop - 3.0F * desc.uiScale},
        .max = {.x = layout.drawer.max.x, .y = drawerTop + 4.0F * desc.uiScale},
    };
    layout.header = {
        .min = layout.drawer.min,
        .max = {.x = layout.drawer.max.x, .y = drawerTop + 29.0F * desc.uiScale},
    };
    layout.content = {
        .min = {.x = layout.drawer.min.x, .y = layout.header.max.y},
        .max = layout.drawer.max,
    };
    return Result<EditorWorkTrayLayout>::Ok(layout);
}

auto ComputeEditorWorkTrayScrollMetrics(float viewportHeight, float contentHeight, float uiScale)
    -> Result<EditorWorkTrayScrollMetrics> {
    if (!std::isfinite(viewportHeight) || viewportHeight <= 0.0F || !std::isfinite(contentHeight) ||
        contentHeight < 0.0F || !std::isfinite(uiScale) || uiScale <= 0.0F) {
        return Result<EditorWorkTrayScrollMetrics>::Err(
            ErrorCode::InvalidData, "Work Tray scroll metrics require a finite positive domain",
            ErrorSubsystem::Editor);
    }
    const float maximumOffset = std::max(0.0F, contentHeight - viewportHeight);
    return Result<EditorWorkTrayScrollMetrics>::Ok({
        .gutterWidth = maximumOffset > 0.0F ? 11.0F * uiScale : 0.0F,
        .maximumOffset = maximumOffset,
        .visible = maximumOffset > 0.0F,
    });
}

} // namespace duct::editor
