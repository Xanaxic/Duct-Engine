#include "engine/ui/editor_surfaces/editor_scene_viewport_pane_surface.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"

#include <cmath>
#include <cstddef>
#include <utility>

namespace duct::editor {

namespace {

[[nodiscard]] auto IsValidRect(const dgui::DguiRect& rect) noexcept -> bool {
    return std::isfinite(rect.min.x) && std::isfinite(rect.min.y) && std::isfinite(rect.max.x) &&
           std::isfinite(rect.max.y) && rect.max.x > rect.min.x && rect.max.y > rect.min.y;
}

[[nodiscard]] auto BuildLayout(const EditorSceneViewportPaneDesc& desc)
    -> Result<EditorSceneViewportLayout> {
    const float gap = desc.metrics.quadCellGap * desc.uiScale;
    const float width = desc.contentRect.Width();
    const float height = desc.contentRect.Height();
    if (width <= gap || height <= gap) {
        return Result<EditorSceneViewportLayout>::Err(
            ErrorCode::InvalidData, "Scene Viewport pane is too small for its quad layout",
            ErrorSubsystem::Editor);
    }
    const float cellWidth = (width - gap) * 0.5F;
    const float cellHeight = (height - gap) * 0.5F;
    const float right = desc.contentRect.min.x + cellWidth + gap;
    const float bottom = desc.contentRect.min.y + cellHeight + gap;
    return Result<EditorSceneViewportLayout>::Ok(
        {.viewport = desc.contentRect,
         .cells = {{{.min = desc.contentRect.min,
                     .max = {.x = desc.contentRect.min.x + cellWidth,
                             .y = desc.contentRect.min.y + cellHeight}},
                    {.min = {.x = right, .y = desc.contentRect.min.y},
                     .max = {.x = desc.contentRect.max.x,
                             .y = desc.contentRect.min.y + cellHeight}},
                    {.min = {.x = desc.contentRect.min.x, .y = bottom},
                     .max = {.x = desc.contentRect.min.x + cellWidth, .y = desc.contentRect.max.y}},
                    {.min = {.x = right, .y = bottom}, .max = desc.contentRect.max}}},
         .occludedBottom = desc.contentRect.max.y});
}

} // namespace

auto ValidateEditorSceneViewportPane(const EditorSceneViewportPaneDesc& desc) -> Result<void> {
    if (!IsValidRect(desc.contentRect) || !std::isfinite(desc.uiScale) || desc.uiScale <= 0.0F ||
        !std::isfinite(desc.metrics.quadCellGap) || desc.metrics.quadCellGap < 0.0F ||
        (desc.texture.has_value() && !desc.texture->texture.IsValid())) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Scene Viewport pane requires valid geometry, scale, and texture",
                                 ErrorSubsystem::Editor);
    }
    DUCT_TRY(ValidateEditorSceneViewportModel(desc.model));
    DUCT_TRY_ASSIGN(auto layout, BuildLayout(desc));
    return ValidateEditorSceneViewportLayout(layout);
}

auto DrawEditorSceneViewportPane(dgui::DguiCanvas& canvas, const EditorSceneViewportPaneDesc& desc)
    -> Result<EditorSceneViewportPaneResult> {
    DUCT_TRY(ValidateEditorSceneViewportPane(desc));
    DUCT_TRY_ASSIGN(auto layout, BuildLayout(desc));
    if (desc.texture.has_value()) {
        DUCT_TRY(canvas.AddImage(desc.texture->texture, desc.contentRect.min, desc.contentRect.max,
                                 desc.texture->uv, desc.texture->tint));
    }
    auto style = desc.style;
    if (desc.texture.has_value()) {
        style.canvas &= 0x00FFFFFFU;
    }
    DUCT_TRY_ASSIGN(auto drawn, DrawEditorSceneViewport(
                                    canvas, {.layout = layout,
                                             .model = desc.model,
                                             .fonts = desc.fonts,
                                             .style = style,
                                             .uiScale = desc.uiScale,
                                             .interactionEnabled = desc.interactionEnabled}));
    return Result<EditorSceneViewportPaneResult>::Ok(
        {.geometry = {.paneRect = desc.contentRect, .imageRect = desc.contentRect},
         .intents = std::move(drawn.intents)});
}

} // namespace duct::editor
