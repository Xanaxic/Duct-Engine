#include "engine/ui/editor_surfaces/editor_scene_viewport_pane_surface.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"

#include <cmath>
#include <cstddef>
#include <string_view>
#include <utility>

namespace duct::editor {

namespace {

[[nodiscard]] auto IsValidRect(const dgui::DguiRect& rect) noexcept -> bool {
    return std::isfinite(rect.min.x) && std::isfinite(rect.min.y) && std::isfinite(rect.max.x) &&
           std::isfinite(rect.max.y) && rect.max.x >= rect.min.x && rect.max.y >= rect.min.y;
}

[[nodiscard]] auto BuildLayout(const EditorSceneViewportPaneDesc& desc)
    -> Result<EditorSceneViewportLayout> {
    const float gap = desc.metrics.quadCellGap * desc.uiScale;
    const float width = desc.contentRect.Width();
    const float height = desc.contentRect.Height();
    const float horizontalGap = std::min(gap, width);
    const float verticalGap = std::min(gap, height);
    const float cellWidth = std::max(0.0F, width - horizontalGap) * 0.5F;
    const float cellHeight = std::max(0.0F, height - verticalGap) * 0.5F;
    const float right = desc.contentRect.min.x + cellWidth + horizontalGap;
    const float bottom = desc.contentRect.min.y + cellHeight + verticalGap;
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
    const bool product = desc.mode == EditorSceneViewportPaneMode::Product;
    const bool harness = desc.mode == EditorSceneViewportPaneMode::VisualHarness;
    const bool textureValid = desc.texture.state == EditorSceneViewportTextureState::Valid;
    const bool textureUnavailable =
        desc.texture.state == EditorSceneViewportTextureState::Unavailable;
    if (!IsValidRect(desc.contentRect) || !std::isfinite(desc.uiScale) || desc.uiScale <= 0.0F ||
        !std::isfinite(desc.metrics.quadCellGap) || desc.metrics.quadCellGap < 0.0F ||
        (!product && !harness) || (!textureValid && !textureUnavailable) ||
        (textureValid && (!desc.texture.texture.IsValid() || !desc.imageId.IsValid() ||
                          !desc.texture.unavailableReason.empty())) ||
        (textureUnavailable && desc.texture.texture.IsValid()) ||
        (product && textureUnavailable && desc.texture.unavailableReason.empty()) ||
        (product && (!desc.host.has_value() || !desc.host->dockHost.IsValid() ||
                     !desc.host->dockPane.IsValid() || !desc.host->platformViewport.IsValid() ||
                     !std::isfinite(desc.host->dpiScale) || desc.host->dpiScale <= 0.0F))) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Scene Viewport pane requires valid mode, geometry, host, and "
                                 "explicit texture state",
                                 ErrorSubsystem::Editor);
    }
    DUCT_TRY(ValidateEditorSceneViewportModel(desc.model));
    DUCT_TRY_ASSIGN(auto layout, BuildLayout(desc));
    return ValidateEditorSceneViewportLayout(layout);
}

auto BuildEditorSceneViewportPaneGeometry(const EditorSceneViewportPaneDesc& desc,
                                          const dgui::DguiViewportImageResult& imageInteraction)
    -> Result<EditorSceneViewportPaneGeometry> {
    DUCT_TRY(ValidateEditorSceneViewportPane(desc));
    EditorSceneViewportPaneGeometry geometry{
        .paneRect = desc.contentRect,
        .imageRect = IsValidRect(imageInteraction.rect) ? imageInteraction.rect : desc.contentRect,
        .dockHost = {},
        .dockPane = {},
        .platformViewport = {},
        .dpiScale = 1.0F,
        .visible = true,
        .paneFocused = false,
        .paneHovered = false,
        .imageFocused = imageInteraction.focused,
        .imageHovered = imageInteraction.hovered,
        .imageActive = imageInteraction.active,
    };
    if (desc.host.has_value()) {
        geometry.dockHost = desc.host->dockHost;
        geometry.dockPane = desc.host->dockPane;
        geometry.platformViewport = desc.host->platformViewport;
        geometry.dpiScale = desc.host->dpiScale;
        geometry.visible = desc.host->visible;
        geometry.paneFocused = desc.host->focused;
        geometry.paneHovered = desc.host->hovered;
    }
    return Result<EditorSceneViewportPaneGeometry>::Ok(geometry);
}

auto DrawEditorSceneViewportPane(dgui::DguiCanvas& canvas, const EditorSceneViewportPaneDesc& desc)
    -> Result<EditorSceneViewportPaneResult> {
    DUCT_TRY(ValidateEditorSceneViewportPane(desc));
    DUCT_TRY_ASSIGN(auto layout, BuildLayout(desc));
    dgui::DguiViewportImageResult imageInteraction{};
    if (desc.contentRect.Width() <= 0.0F || desc.contentRect.Height() <= 0.0F) {
        DUCT_TRY_ASSIGN(auto geometry,
                        BuildEditorSceneViewportPaneGeometry(desc, imageInteraction));
        return Result<EditorSceneViewportPaneResult>::Ok({.geometry = geometry, .intents = {}});
    }
    if (desc.texture.state == EditorSceneViewportTextureState::Valid) {
        DUCT_TRY_ASSIGN(imageInteraction, canvas.ViewportImage({.id = desc.imageId,
                                                                .texture = desc.texture.texture,
                                                                .rect = desc.contentRect,
                                                                .uv = desc.texture.uv,
                                                                .tint = desc.texture.tint}));
    } else if (desc.mode == EditorSceneViewportPaneMode::Product) {
        DUCT_TRY(
            canvas.AddRectFilled(desc.contentRect.min, desc.contentRect.max, desc.style.canvas));
        DUCT_TRY(canvas.AddText(desc.fonts.body,
                                {.x = desc.contentRect.min.x + 12.0F * desc.uiScale,
                                 .y = desc.contentRect.min.y + 12.0F * desc.uiScale},
                                desc.style.textMuted, desc.texture.unavailableReason));
        DUCT_TRY_ASSIGN(auto geometry,
                        BuildEditorSceneViewportPaneGeometry(desc, imageInteraction));
        return Result<EditorSceneViewportPaneResult>::Ok({.geometry = geometry, .intents = {}});
    }
    auto style = desc.style;
    if (desc.texture.state == EditorSceneViewportTextureState::Valid) {
        style.canvas &= 0x00FFFFFFU;
    }
    DUCT_TRY_ASSIGN(auto drawn, DrawEditorSceneViewport(
                                    canvas, {.layout = layout,
                                             .model = desc.model,
                                             .fonts = desc.fonts,
                                             .style = style,
                                             .uiScale = desc.uiScale,
                                             .interactionEnabled = desc.interactionEnabled}));
    DUCT_TRY_ASSIGN(auto geometry, BuildEditorSceneViewportPaneGeometry(desc, imageInteraction));
    return Result<EditorSceneViewportPaneResult>::Ok(
        {.geometry = geometry, .intents = std::move(drawn.intents)});
}

} // namespace duct::editor
