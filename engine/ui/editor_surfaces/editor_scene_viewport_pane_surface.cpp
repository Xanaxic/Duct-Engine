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

namespace duct::editor::scene_viewport {

namespace {

[[nodiscard]] auto IsFiniteNonInverted(const dgui::Rect& rect) noexcept -> bool {
    return dgui::IsFiniteRect(rect) && rect.Width() >= 0.0F && rect.Height() >= 0.0F;
}

[[nodiscard]] auto ContainsPoint(const dgui::Rect& rect, dgui::Vec2 point) noexcept
    -> bool {
    return std::isfinite(point.x) && std::isfinite(point.y) && point.x >= rect.min.x &&
           point.x < rect.max.x && point.y >= rect.min.y && point.y < rect.max.y;
}

[[nodiscard]] auto ComputeActivationAllowed(const PaneDesc& desc, const dgui::Rect& imageRect,
                                            const Layout& layout) noexcept -> bool {
    if (!desc.interactionEnabled || !desc.viewportKeyboardOwned ||
        desc.texture.state != TextureState::Valid ||
        !ContainsPoint(imageRect, desc.input.pointerPosition)) {
        return false;
    }
    return !ChromeContainsPointer(layout, desc.model, desc.uiScale, desc.input.pointerPosition);
}

[[nodiscard]] auto BuildLayout(const PaneDesc& desc) -> Result<Layout> {
    const float gap = desc.metrics.quadCellGap * desc.uiScale.Value();
    const float width = desc.contentRect.Width();
    const float height = desc.contentRect.Height();
    const float horizontalGap = std::min(gap, width);
    const float verticalGap = std::min(gap, height);
    const float cellWidth = std::max(0.0F, width - horizontalGap) * 0.5F;
    const float cellHeight = std::max(0.0F, height - verticalGap) * 0.5F;
    const float rightColumnX = desc.contentRect.min.x + cellWidth + horizontalGap;
    const float bottomRowY = desc.contentRect.min.y + cellHeight + verticalGap;
    return Result<Layout>::Ok(
        {.viewport = desc.contentRect,
         .cells = {{{.min = desc.contentRect.min,
                     .max = {.x = desc.contentRect.min.x + cellWidth,
                             .y = desc.contentRect.min.y + cellHeight}},
                    {.min = {.x = rightColumnX, .y = desc.contentRect.min.y},
                     .max = {.x = desc.contentRect.max.x,
                             .y = desc.contentRect.min.y + cellHeight}},
                    {.min = {.x = desc.contentRect.min.x, .y = bottomRowY},
                     .max = {.x = desc.contentRect.min.x + cellWidth, .y = desc.contentRect.max.y}},
                    {.min = {.x = rightColumnX, .y = bottomRowY}, .max = desc.contentRect.max}}},
         .occludedBottom = desc.contentRect.max.y});
}

[[nodiscard]] auto DrawPaneOverlay(dgui::Canvas& canvas, const PaneDesc& desc,
                                   const OverlayFrame& frame) -> Result<OverlayResult> {
    if (desc.overlay == nullptr) {
        return Result<OverlayResult>::Ok({});
    }
    if (!dgui::IsFiniteNonEmptyRect(frame.imageRect)) {
        return Result<OverlayResult>::Ok({});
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
        return Result<OverlayResult>::Err(std::move(error));
    }
    if (clipEnd.IsErr()) {
        return Result<OverlayResult>::Err(std::move(clipEnd).TakeError());
    }
    return overlayResult;
}

[[nodiscard]] auto ScenePreviewAvailable(const PaneDesc& desc) noexcept -> bool {
    return desc.texture.state == TextureState::Valid;
}

[[nodiscard]] auto ChromePointerClaimed(const Layout& layout, const PaneDesc& desc) noexcept
    -> bool {
    return ChromeContainsPointer(layout, desc.model, desc.uiScale, desc.input.pointerPosition);
}

} // namespace

auto ValidatePane(const PaneDesc& desc) -> Result<void> {
    const bool product = desc.mode == PaneMode::Product;
    const bool harness = desc.mode == PaneMode::VisualHarness;
    const bool textureValid = desc.texture.state == TextureState::Valid;
    const bool textureUnavailable = desc.texture.state == TextureState::Unavailable;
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
    DUCT_TRY(ValidateModel(desc.model));
    DUCT_TRY_ASSIGN(auto layout, BuildLayout(desc));
    return ValidateLayout(layout);
}

auto BuildPaneGeometry(const PaneDesc& desc) -> Result<PaneGeometry> {
    DUCT_TRY(ValidatePane(desc));
    PaneGeometry geometry{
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
    return Result<PaneGeometry>::Ok(geometry);
}

auto DrawPane(dgui::Canvas& canvas, const PaneDesc& desc) -> Result<PaneResult> {
    DUCT_TRY(ValidatePane(desc));
    DUCT_TRY_ASSIGN(auto layout, BuildLayout(desc));
    if (desc.contentRect.Width() <= 0.0F || desc.contentRect.Height() <= 0.0F) {
        DUCT_TRY_ASSIGN(auto geometry, BuildPaneGeometry(desc));
        return Result<PaneResult>::Ok({.geometry = geometry,
                                       .intents = {},
                                       .chromePointerClaimed = false,
                                       .scenePreviewAvailable = ScenePreviewAvailable(desc)});
    }
    if (desc.texture.state == TextureState::Valid) {
        DUCT_TRY(canvas.AddImage(desc.texture.texture, desc.contentRect.min, desc.contentRect.max,
                                 desc.texture.uv, desc.texture.tint));
    } else if (desc.mode == PaneMode::Product) {
        DUCT_TRY(
            canvas.AddRectFilled(desc.contentRect.min, desc.contentRect.max, desc.style.canvas));
        DUCT_TRY(canvas.AddText(desc.fonts.body,
                                {.x = desc.contentRect.min.x + 12.0F * desc.uiScale.Value(),
                                 .y = desc.contentRect.min.y + 12.0F * desc.uiScale.Value()},
                                desc.style.textMuted, desc.texture.unavailableReason));
        DUCT_TRY_ASSIGN(auto geometry, BuildPaneGeometry(desc));
        const OverlayFrame overlayFrame{
            .imageRect = geometry.imageRect,
            .dpiScale = geometry.dpiScale,
            .input = desc.input,
            .imageHovered = geometry.imageHovered,
            .imageFocused = geometry.imageFocused,
            .interactionEnabled = desc.interactionEnabled,
            .activationAllowed = false,
        };
        DUCT_TRY_ASSIGN(auto overlayClaim, DrawPaneOverlay(canvas, desc, overlayFrame));
        return Result<PaneResult>::Ok({.geometry = geometry,
                                       .intents = {},
                                       .chromePointerClaimed = false,
                                       .scenePreviewAvailable = false,
                                       .overlayClaim = overlayClaim});
    }
    auto style = desc.style;
    if (desc.texture.state == TextureState::Valid) {
        style.canvas &= 0x00FFFFFFU;
    }
    DUCT_TRY_ASSIGN(auto geometry, BuildPaneGeometry(desc));
    const OverlayFrame overlayFrame{
        .imageRect = geometry.imageRect,
        .dpiScale = geometry.dpiScale,
        .input = desc.input,
        .imageHovered = geometry.imageHovered,
        .imageFocused = geometry.imageFocused,
        .interactionEnabled = desc.interactionEnabled,
        .activationAllowed = ComputeActivationAllowed(desc, geometry.imageRect, layout),
    };
    DUCT_TRY_ASSIGN(auto overlayClaim, DrawPaneOverlay(canvas, desc, overlayFrame));
    DUCT_TRY_ASSIGN(auto drawn, Draw(canvas, {.layout = layout,
                                              .model = desc.model,
                                              .fonts = desc.fonts,
                                              .style = style,
                                              .uiScale = desc.uiScale,
                                              .interactionEnabled = desc.interactionEnabled}));
    if (desc.mode == PaneMode::Product && desc.interactionEnabled && ScenePreviewAvailable(desc) &&
        !ChromePointerClaimed(layout, desc) && !overlayClaim.pointerHovered &&
        !overlayClaim.pointerActive) {
        DUCT_TRY_ASSIGN(auto dropped,
                        canvas.AcceptDragDrop({.value = "editor.scene_viewport.asset_drop"},
                                              geometry.imageRect, kAssetDragPayloadType));
        if (dropped) {
            if (dropped->bytes.size() != sizeof(AssetDragPayload))
                return Result<PaneResult>::Err(ErrorCode::InvalidData,
                                               "Asset drag payload size is invalid",
                                               ErrorSubsystem::Editor);
            AssetDragPayload payload;
            std::memcpy(&payload, dropped->bytes.data(), sizeof(payload));
            drawn.intents.emplace_back(DropAssetIntoSceneIntent{
                payload, dropped->pointerPosition, geometry.imageRect, geometry.dpiScale});
        }
    }
    return Result<PaneResult>::Ok({.geometry = geometry,
                                   .intents = std::move(drawn.intents),
                                   .chromePointerClaimed = ChromePointerClaimed(layout, desc),
                                   .scenePreviewAvailable = ScenePreviewAvailable(desc),
                                   .overlayClaim = overlayClaim});
}

} // namespace duct::editor::scene_viewport
