#include "engine/ui/editor_surfaces/editor_scene_viewport_pane_surface.h"

#include "engine/core/error/error.h"
#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/ui/dgui/dgui_layout.h"
#include "engine/ui/editor_surfaces/editor_scene_viewport_surface.h"
#include "engine/ui/editor_surfaces/editor_scene_viewport_surface_internal.h"

#include <algorithm>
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

[[nodiscard]] auto ComputeActivationAllowed(const PaneDesc& desc, const dgui::Rect& imageRect,
                                            const ChromeRects& chromeRects) noexcept -> bool {
    if (!desc.interactionEnabled || !dgui::ContainsPoint(imageRect, desc.input.pointerPosition)) {
        return false;
    }
    return !ChromeContainsPointer(chromeRects, desc.input.pointerPosition);
}

[[nodiscard]] auto BuildLayout(const PaneDesc& desc) -> Layout {
    const float gap = desc.metrics.cellGap * desc.uiScale.Value();
    const float width = desc.contentRect.Width();
    const float height = desc.contentRect.Height();
    const float horizontalGap = std::min(gap, width);
    const float verticalGap = std::min(gap, height);
    const float cellWidth = std::max(0.0F, width - horizontalGap) * 0.5F;
    const float cellHeight = std::max(0.0F, height - verticalGap) * 0.5F;
    const float rightColumnX = desc.contentRect.min.x + cellWidth + horizontalGap;
    const float bottomRowY = desc.contentRect.min.y + cellHeight + verticalGap;
    Layout result{
        .viewport = desc.contentRect,
        .cells = {{{.min = desc.contentRect.min,
                    .max = {.x = desc.contentRect.min.x + cellWidth,
                            .y = desc.contentRect.min.y + cellHeight}},
                   {.min = {.x = rightColumnX, .y = desc.contentRect.min.y},
                    .max = {.x = desc.contentRect.max.x, .y = desc.contentRect.min.y + cellHeight}},
                   {.min = {.x = desc.contentRect.min.x, .y = bottomRowY},
                    .max = {.x = desc.contentRect.min.x + cellWidth, .y = desc.contentRect.max.y}},
                   {.min = {.x = rightColumnX, .y = bottomRowY}, .max = desc.contentRect.max}}}};
    const auto mode = desc.model.layoutMode;
    if (mode == LayoutMode::Single) {
        result.cells[0] = desc.contentRect;
    } else if (mode == LayoutMode::TwoColumns || mode == LayoutMode::Three) {
        result.cells[0].max.y = desc.contentRect.max.y;
        if (mode == LayoutMode::TwoColumns) {
            result.cells[1].max.y = desc.contentRect.max.y;
        } else {
            result.cells[2] = result.cells[3];
        }
    } else if (mode == LayoutMode::TwoRows) {
        result.cells[0].max.x = desc.contentRect.max.x;
        result.cells[1] = result.cells[2];
        result.cells[1].max.x = desc.contentRect.max.x;
    }
    for (std::size_t slot = VisibleCellCount(mode); slot < result.cells.size(); ++slot) {
        result.cells[slot] = {.min = desc.contentRect.min, .max = desc.contentRect.min};
    }
    return result;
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

[[nodiscard]] auto ValidatePaneInputs(const PaneDesc& desc) -> Result<void> {
    const bool product = desc.mode == PaneMode::Product;
    const bool harness = desc.mode == PaneMode::VisualHarness;
    if (!IsFiniteNonInverted(desc.contentRect) || !std::isfinite(desc.uiScale.Value()) ||
        desc.uiScale.Value() <= 0.0F || !std::isfinite(desc.metrics.cellGap) ||
        desc.metrics.cellGap < 0.0F || (!product && !harness)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Scene Viewport pane requires valid geometry and explicit texture "
                                 "state",
                                 ErrorSubsystem::Editor);
    }
    for (std::size_t slot = 0; slot < VisibleCellCount(desc.model.layoutMode); ++slot) {
        const auto& texture = desc.textures[slot];
        const bool valid = texture.state == TextureState::Valid;
        const bool unavailable = texture.state == TextureState::Unavailable;
        if ((!valid && !unavailable) ||
            (valid && (!texture.texture.IsValid() || !texture.unavailableReason.empty())) ||
            (unavailable && texture.texture.IsValid()) ||
            (product && unavailable && texture.unavailableReason.empty())) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Scene Viewport cell requires an explicit texture state",
                                     ErrorSubsystem::Editor);
        }
    }
    if (desc.overlay != nullptr && desc.context == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Scene Viewport overlay requires a DGUI context",
                                 ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto CalculatePaneGeometry(const PaneDesc& desc, const Layout& layout,
                                         const ChromeRects& chromeRects) -> PaneResult {
    PaneGeometry geometry{
        .paneRect = desc.contentRect,
        .imageRect = desc.contentRect,
        .dpiScale = 1.0F,
        .visible = true,
        // Read-only Workbench focus projection; pointer activation uses its own hit geometry.
        .paneFocused = desc.focused,
        .paneHovered = dgui::ContainsPoint(desc.contentRect, desc.input.pointerPosition),
        .imageFocused = desc.focused,
        .imageHovered = dgui::ContainsPoint(desc.contentRect, desc.input.pointerPosition),
    };
    PaneResult result{.geometry = geometry, .viewCount = VisibleCellCount(desc.model.layoutMode)};
    for (std::size_t slot = 0; slot < result.viewCount; ++slot) {
        auto& cell = result.cells[slot];
        cell = geometry;
        cell.chromeRects = chromeRects;
        cell.paneRect = layout.cells[slot];
        cell.imageRect = layout.cells[slot];
        cell.imageHovered = dgui::ContainsPoint(cell.imageRect, desc.input.pointerPosition);
        cell.paneHovered = cell.imageHovered;
        cell.imageFocused =
            desc.focused && desc.model.cells[slot].stableId == desc.model.activeCellId;
        result.scenePreviewAvailable[slot] = desc.textures[slot].state == TextureState::Valid;
    }
    return result;
}

} // namespace

auto ValidatePane(const PaneDesc& desc) -> Result<void> {
    DUCT_TRY(ValidatePaneInputs(desc));
    DUCT_TRY(ValidateModel(desc.model));
    return ValidateLayout(BuildLayout(desc));
}

auto BuildPaneGeometry(const PaneDesc& desc) -> Result<PaneResult> {
    DUCT_TRY(ValidatePaneInputs(desc));
    const auto layout = BuildLayout(desc);
    DUCT_TRY_ASSIGN(auto geometry,
                    detail::PrepareSurface(layout, desc.model, desc.fonts, desc.uiScale));
    return Result<PaneResult>::Ok(CalculatePaneGeometry(desc, layout, geometry.chromeRects));
}

auto DrawPane(dgui::Canvas& canvas, const PaneDesc& desc) -> Result<PaneResult> {
    if (desc.context == nullptr) {
        return Result<PaneResult>::Err(ErrorCode::InvalidData,
                                       "Scene Viewport drawing requires a DGUI context",
                                       ErrorSubsystem::Editor);
    }
    DUCT_TRY(ValidatePaneInputs(desc));
    const auto layout = BuildLayout(desc);
    DUCT_TRY_ASSIGN(auto surfaceGeometry,
                    detail::PrepareSurface(layout, desc.model, desc.fonts, desc.uiScale));
    auto result = CalculatePaneGeometry(desc, layout, surfaceGeometry.chromeRects);
    if (desc.contentRect.Width() <= 0.0F || desc.contentRect.Height() <= 0.0F)
        return Result<PaneResult>::Ok(result);
    DUCT_TRY(canvas.AddRectFilled(desc.contentRect.min, desc.contentRect.max, desc.style.canvas));
    for (std::size_t slot = 0; slot < result.viewCount; ++slot) {
        const auto& texture = desc.textures[slot];
        const auto& geometry = result.cells[slot];
        if (!dgui::IsFiniteNonEmptyRect(geometry.imageRect))
            continue;
        if (texture.state == TextureState::Valid) {
            DUCT_TRY(canvas.AddImage(texture.texture, geometry.imageRect.min,
                                     geometry.imageRect.max, texture.uv, texture.tint));
        } else if (desc.mode == PaneMode::Product) {
            DUCT_TRY(canvas.AddText(desc.fonts.body,
                                    {.x = geometry.imageRect.min.x + 12.0F * desc.uiScale.Value(),
                                     .y = geometry.imageRect.min.y + 40.0F * desc.uiScale.Value()},
                                    desc.style.textMuted, texture.unavailableReason));
        }
        const bool valid = texture.state == TextureState::Valid;
        const OverlayFrame frame{
            .imageRect = geometry.imageRect,
            .dpiScale = geometry.dpiScale,
            .input = desc.input,
            .imageHovered = geometry.imageHovered,
            .imageFocused = geometry.imageFocused,
            .interactionEnabled = desc.interactionEnabled,
            .activationAllowed =
                valid && ComputeActivationAllowed(desc, geometry.imageRect, geometry.chromeRects),
            .slot = slot};
        DUCT_TRY_ASSIGN(result.overlayClaims[slot], DrawPaneOverlay(canvas, desc, frame));
    }
    if (desc.mode == PaneMode::Product &&
        std::none_of(result.scenePreviewAvailable.begin(), result.scenePreviewAvailable.end(),
                     [](bool available) { return available; })) {
        return Result<PaneResult>::Ok(std::move(result));
    }
    auto style = desc.style;
    style.canvas &= 0x00FFFFFFU;
    DUCT_TRY_ASSIGN(auto drawn,
                    detail::DrawPreparedSurface(canvas,
                                                {.layout = layout,
                                                 .model = desc.model,
                                                 .fonts = desc.fonts,
                                                 .style = style,
                                                 .uiScale = desc.uiScale,
                                                 .interactionEnabled = desc.interactionEnabled,
                                                 .context = *desc.context},
                                                surfaceGeometry));
    result.intents = std::move(drawn.intents);
    result.chromePointerClaimed =
        ChromeContainsPointer(result.cells[0].chromeRects, desc.input.pointerPosition);
    for (std::size_t slot = 0; slot < result.viewCount; ++slot) {
        const auto& geometry = result.cells[slot];
        const auto& overlayClaim = result.overlayClaims[slot];
        if (desc.mode == PaneMode::Product && desc.interactionEnabled &&
            desc.textures[slot].state == TextureState::Valid && !result.chromePointerClaimed &&
            !overlayClaim.pointerHovered && !overlayClaim.pointerActive &&
            dgui::ContainsPoint(geometry.imageRect, desc.input.pointerPosition)) {
            const std::string id =
                "editor.scene_viewport.asset_drop." + std::string(desc.model.cells[slot].stableId);
            DUCT_TRY_ASSIGN(auto dropped, canvas.AcceptDragDrop({.value = id}, geometry.imageRect,
                                                                kAssetDragPayloadType));
            if (dropped) {
                if (dropped->bytes.size() != sizeof(AssetDragPayload))
                    return Result<PaneResult>::Err(ErrorCode::InvalidData,
                                                   "Asset drag payload size is invalid",
                                                   ErrorSubsystem::Editor);
                AssetDragPayload payload;
                std::memcpy(&payload, dropped->bytes.data(), sizeof(payload));
                result.intents.emplace_back(
                    DropAssetIntoSceneIntent{payload, dropped->pointerPosition, geometry.imageRect,
                                             geometry.dpiScale, slot});
            }
        }
    }
    return Result<PaneResult>::Ok(std::move(result));
}

} // namespace duct::editor::scene_viewport
