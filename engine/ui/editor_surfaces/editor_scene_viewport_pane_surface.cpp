#include "engine/ui/editor_surfaces/editor_scene_viewport_pane_surface.h"

#include "engine/core/error/error.h"
#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/ui/dgui/dgui_layout.h"
#include "engine/ui/editor_surfaces/editor_scene_viewport_surface.h"

#include <cmath>
#include <cstddef>
#include <cstring>
#include <string_view>
#include <utility>

namespace duct::editor {

namespace {

[[nodiscard]] auto IsFiniteNonInverted(const dgui::DguiRect& rect) noexcept -> bool {
    return dgui::IsFiniteRect(rect) && rect.Width() >= 0.0F && rect.Height() >= 0.0F;
}

[[nodiscard]] auto ContainsPoint(const dgui::DguiRect& rect, dgui::DguiVec2 point) noexcept
    -> bool {
    return std::isfinite(point.x) && std::isfinite(point.y) && point.x >= rect.min.x &&
           point.x < rect.max.x && point.y >= rect.min.y && point.y < rect.max.y;
}

[[nodiscard]] auto ComputeActivationAllowed(const EditorSceneViewportPaneDesc& desc,
                                            const dgui::DguiRect& imageRect,
                                            const EditorSceneViewportLayout& layout) noexcept
    -> bool {
    if (!desc.interactionEnabled || !desc.viewportKeyboardOwned ||
        desc.texture.state != EditorSceneViewportTextureState::Valid ||
        !ContainsPoint(imageRect, desc.input.pointerPosition)) {
        return false;
    }
    return !EditorSceneViewportChromeContainsPointer(layout, desc.model, desc.uiScale,
                                                     desc.input.pointerPosition);
}

[[nodiscard]] auto BuildLayout(const EditorSceneViewportPaneDesc& desc)
    -> Result<EditorSceneViewportLayout> {
    const float gap = desc.metrics.quadCellGap * desc.uiScale.Value();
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

[[nodiscard]] auto DrawPaneOverlay(dgui::DguiCanvas& canvas,
                                   const EditorSceneViewportPaneDesc& desc,
                                   const EditorSceneViewportOverlayFrame& frame)
    -> Result<EditorSceneViewportOverlayResult> {
    if (desc.overlay == nullptr) {
        return Result<EditorSceneViewportOverlayResult>::Ok({});
    }
    if (!dgui::IsFiniteNonEmptyRect(frame.imageRect)) {
        return Result<EditorSceneViewportOverlayResult>::Ok({});
    }
    DUCT_TRY_ASSIGN(
        auto clip, canvas.BeginClipScope({.min = frame.imageRect.min, .max = frame.imageRect.max}));
    auto overlayResult = desc.overlay->Draw(canvas, *desc.context, frame);
    auto clipEnd = clip.End();
    if (overlayResult.IsErr()) {
        Error error = std::move(overlayResult).TakeError();
        if (clipEnd.IsErr()) {
            error = std::move(error).WithRelated(std::move(clipEnd).TakeError());
        }
        return Result<EditorSceneViewportOverlayResult>::Err(std::move(error));
    }
    if (clipEnd.IsErr()) {
        return Result<EditorSceneViewportOverlayResult>::Err(std::move(clipEnd).TakeError());
    }
    return overlayResult;
}

[[nodiscard]] auto ScenePreviewAvailable(const EditorSceneViewportPaneDesc& desc) noexcept -> bool {
    return desc.texture.state == EditorSceneViewportTextureState::Valid;
}

[[nodiscard]] auto ChromePointerClaimed(const EditorSceneViewportLayout& layout,
                                        const EditorSceneViewportPaneDesc& desc) noexcept -> bool {
    return EditorSceneViewportChromeContainsPointer(layout, desc.model, desc.uiScale,
                                                    desc.input.pointerPosition);
}

} // namespace

auto ValidateEditorSceneViewportPane(const EditorSceneViewportPaneDesc& desc) -> Result<void> {
    const bool product = desc.mode == EditorSceneViewportPaneMode::Product;
    const bool harness = desc.mode == EditorSceneViewportPaneMode::VisualHarness;
    const bool textureValid = desc.texture.state == EditorSceneViewportTextureState::Valid;
    const bool textureUnavailable =
        desc.texture.state == EditorSceneViewportTextureState::Unavailable;
    if (!IsFiniteNonInverted(desc.contentRect) || !std::isfinite(desc.uiScale.Value()) ||
        desc.uiScale.Value() <= 0.0F || !std::isfinite(desc.metrics.quadCellGap) ||
        desc.metrics.quadCellGap < 0.0F || (!product && !harness) ||
        (!textureValid && !textureUnavailable) ||
        (textureValid &&
         (!desc.texture.texture.IsValid() || !desc.texture.unavailableReason.empty())) ||
        (textureUnavailable && desc.texture.texture.IsValid()) ||
        (product && textureUnavailable && desc.texture.unavailableReason.empty())) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Scene Viewport pane requires valid geometry and explicit texture "
                                 "state",
                                 ErrorSubsystem::Editor);
    }
    if (desc.overlay != nullptr && desc.context == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Scene Viewport overlay requires a DGUI context",
                                 ErrorSubsystem::Editor);
    }
    DUCT_TRY(ValidateEditorSceneViewportModel(desc.model));
    DUCT_TRY_ASSIGN(auto layout, BuildLayout(desc));
    return ValidateEditorSceneViewportLayout(layout);
}

auto BuildEditorSceneViewportPaneGeometry(const EditorSceneViewportPaneDesc& desc)
    -> Result<EditorSceneViewportPaneGeometry> {
    DUCT_TRY(ValidateEditorSceneViewportPane(desc));
    EditorSceneViewportPaneGeometry geometry{
        .paneRect = desc.contentRect,
        .imageRect = desc.contentRect,
        .dpiScale = 1.0F,
        .visible = true,
        // Keyboard ownership is decided by the product event path; no draw-time ImGui focus exists.
        .paneFocused = desc.viewportKeyboardOwned,
        .paneHovered = ContainsPoint(desc.contentRect, desc.input.pointerPosition),
        .imageFocused = desc.viewportKeyboardOwned,
        .imageHovered = ContainsPoint(desc.contentRect, desc.input.pointerPosition),
    };
    return Result<EditorSceneViewportPaneGeometry>::Ok(geometry);
}

auto DrawEditorSceneViewportPane(dgui::DguiCanvas& canvas, const EditorSceneViewportPaneDesc& desc)
    -> Result<EditorSceneViewportPaneResult> {
    DUCT_TRY(ValidateEditorSceneViewportPane(desc));
    DUCT_TRY_ASSIGN(auto layout, BuildLayout(desc));
    if (desc.contentRect.Width() <= 0.0F || desc.contentRect.Height() <= 0.0F) {
        DUCT_TRY_ASSIGN(auto geometry, BuildEditorSceneViewportPaneGeometry(desc));
        return Result<EditorSceneViewportPaneResult>::Ok(
            {.geometry = geometry,
             .intents = {},
             .chromePointerClaimed = false,
             .scenePreviewAvailable = ScenePreviewAvailable(desc)});
    }
    if (desc.texture.state == EditorSceneViewportTextureState::Valid) {
        DUCT_TRY(canvas.AddImage(desc.texture.texture, desc.contentRect.min, desc.contentRect.max,
                                 desc.texture.uv, desc.texture.tint));
    } else if (desc.mode == EditorSceneViewportPaneMode::Product) {
        DUCT_TRY(
            canvas.AddRectFilled(desc.contentRect.min, desc.contentRect.max, desc.style.canvas));
        DUCT_TRY(canvas.AddText(desc.fonts.body,
                                {.x = desc.contentRect.min.x + 12.0F * desc.uiScale.Value(),
                                 .y = desc.contentRect.min.y + 12.0F * desc.uiScale.Value()},
                                desc.style.textMuted, desc.texture.unavailableReason));
        DUCT_TRY_ASSIGN(auto geometry, BuildEditorSceneViewportPaneGeometry(desc));
        const EditorSceneViewportOverlayFrame overlayFrame{
            .imageRect = geometry.imageRect,
            .dpiScale = geometry.dpiScale,
            .input = desc.input,
            .imageHovered = geometry.imageHovered,
            .imageFocused = geometry.imageFocused,
            .interactionEnabled = desc.interactionEnabled,
            .activationAllowed = false,
        };
        DUCT_TRY_ASSIGN(auto overlayClaim, DrawPaneOverlay(canvas, desc, overlayFrame));
        return Result<EditorSceneViewportPaneResult>::Ok({.geometry = geometry,
                                                          .intents = {},
                                                          .chromePointerClaimed = false,
                                                          .scenePreviewAvailable = false,
                                                          .overlayClaim = overlayClaim});
    }
    auto style = desc.style;
    if (desc.texture.state == EditorSceneViewportTextureState::Valid) {
        style.canvas &= 0x00FFFFFFU;
    }
    DUCT_TRY_ASSIGN(auto geometry, BuildEditorSceneViewportPaneGeometry(desc));
    const EditorSceneViewportOverlayFrame overlayFrame{
        .imageRect = geometry.imageRect,
        .dpiScale = geometry.dpiScale,
        .input = desc.input,
        .imageHovered = geometry.imageHovered,
        .imageFocused = geometry.imageFocused,
        .interactionEnabled = desc.interactionEnabled,
        .activationAllowed = ComputeActivationAllowed(desc, geometry.imageRect, layout),
    };
    DUCT_TRY_ASSIGN(auto overlayClaim, DrawPaneOverlay(canvas, desc, overlayFrame));
    DUCT_TRY_ASSIGN(auto drawn, DrawEditorSceneViewport(
                                    canvas, {.layout = layout,
                                             .model = desc.model,
                                             .fonts = desc.fonts,
                                             .style = style,
                                             .uiScale = desc.uiScale,
                                             .interactionEnabled = desc.interactionEnabled}));
    if (desc.mode == EditorSceneViewportPaneMode::Product && desc.interactionEnabled &&
        ScenePreviewAvailable(desc) && !ChromePointerClaimed(layout, desc) &&
        !overlayClaim.pointerHovered && !overlayClaim.pointerActive) {
        DUCT_TRY_ASSIGN(auto dropped,
                        canvas.AcceptDragDrop({.value = "editor.scene_viewport.asset_drop"},
                                              geometry.imageRect, kEditorAssetDragPayloadType));
        if (dropped) {
            if (dropped->bytes.size() != sizeof(EditorAssetDragPayload))
                return Result<EditorSceneViewportPaneResult>::Err(
                    ErrorCode::InvalidData, "Asset drag payload size is invalid",
                    ErrorSubsystem::Editor);
            EditorAssetDragPayload payload;
            std::memcpy(&payload, dropped->bytes.data(), sizeof(payload));
            drawn.intents.emplace_back(EditorDropAssetIntoSceneIntent{
                payload, dropped->pointerPosition, geometry.imageRect, geometry.dpiScale});
        }
    }
    return Result<EditorSceneViewportPaneResult>::Ok(
        {.geometry = geometry,
         .intents = std::move(drawn.intents),
         .chromePointerClaimed = ChromePointerClaimed(layout, desc),
         .scenePreviewAvailable = ScenePreviewAvailable(desc),
         .overlayClaim = overlayClaim});
}

} // namespace duct::editor
