#include "engine/ui/editor_surfaces/editor_scene_viewport_pane_surface.h"

#include "engine/core/error/error.h"
#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/ui/dgui/dgui_layout.h"
#include "engine/ui/editor_surfaces/editor_scene_viewport_surface.h"
#include "engine/ui/editor_surfaces/editor_scene_viewport_surface_internal.h"
#include "engine/ui/editor_widgets/duct_splitter_feedback.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <string>
#include <string_view>
#include <utility>

namespace duct::editor::scene_viewport {

namespace {

[[nodiscard]] auto SplitterId(LayoutMode mode, std::size_t axis) -> std::string {
    constexpr std::array<std::string_view, 5> kLayouts{"Single", "TwoColumns", "TwoRows", "Three",
                                                       "Four"};
    constexpr std::array<std::string_view, 3> kAxes{"x", "y", "center"};
    return std::string{"editor.viewport.splitter."} +
           std::string{kLayouts[static_cast<std::size_t>(mode)]} + "." + std::string{kAxes[axis]};
}

[[nodiscard]] auto IsFiniteNonInverted(const dgui::Rect& rect) noexcept -> bool {
    return dgui::IsFiniteRect(rect) && rect.Width() >= 0.0F && rect.Height() >= 0.0F;
}

[[nodiscard]] auto ComputeActivationAllowed(const PaneDesc& desc, const dgui::Rect& imageRect,
                                            const ChromeRects& chromeRects) noexcept -> bool {
    if (!desc.interactionEnabled || !desc.input.pointerHoverAllowed ||
        !dgui::ContainsPoint(imageRect, desc.input.pointerPosition)) {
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
    const float cellWidth = std::max(0.0F, width - horizontalGap) * desc.splitRatios.x;
    const float cellHeight = std::max(0.0F, height - verticalGap) * desc.splitRatios.y;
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

[[nodiscard]] auto BuildSplitterRects(const PaneDesc& desc, const Layout& layout)
    -> std::array<dgui::Rect, 3> {
    std::array<dgui::Rect, 3> result{};
    const auto mode = desc.model.layoutMode;
    const float halfHit = PaneMetrics::kSplitterHitWidth * desc.uiScale.Value() * 0.5F;
    const auto& rect = desc.contentRect;
    if (mode == LayoutMode::TwoColumns || mode == LayoutMode::Three || mode == LayoutMode::Four) {
        const float center = (layout.cells[0].max.x + layout.cells[1].min.x) * 0.5F;
        result[0] = {.min = {std::max(rect.min.x, center - halfHit), rect.min.y},
                     .max = {std::min(rect.max.x, center + halfHit), rect.max.y}};
    }
    if (mode == LayoutMode::TwoRows || mode == LayoutMode::Three || mode == LayoutMode::Four) {
        const auto top = mode == LayoutMode::Three ? 1U : 0U;
        const auto bottom = mode == LayoutMode::Four ? 2U : mode == LayoutMode::Three ? 2U : 1U;
        const float center = (layout.cells[top].max.y + layout.cells[bottom].min.y) * 0.5F;
        result[1] = {.min = {mode == LayoutMode::Three ? layout.cells[1].min.x : rect.min.x,
                             std::max(rect.min.y, center - halfHit)},
                     .max = {rect.max.x, std::min(rect.max.y, center + halfHit)}};
    }
    if (mode == LayoutMode::Four)
        result[2] = {.min = {result[0].min.x, result[1].min.y},
                     .max = {result[0].max.x, result[1].max.y}};
    return result;
}

[[nodiscard]] auto DragRatio(float anchorRatio, float delta, float length,
                             const PaneDesc& desc) noexcept -> float {
    // Passive resizing and returning to the press position preserve the saved value exactly.
    if (delta == 0.0F)
        return anchorRatio;
    const float gap = std::min(desc.metrics.cellGap * desc.uiScale.Value(), length);
    const float available = length - gap;
    if (available <= 0)
        return 0.5F;
    const float minimum =
        std::min(0.5F, desc.metrics.minimumCellSize * desc.uiScale.Value() / available);
    return std::clamp(anchorRatio + delta / available, minimum, 1.0F - minimum);
}

// Geometry is updated before overlays in the release/drag frame; only the intent owns commit.
[[nodiscard]] auto UpdateSplitter(dgui::Canvas& canvas, PaneDesc& desc,
                                  const std::array<dgui::Rect, 3>& rects,
                                  std::vector<Intent>& intents) -> Result<SplitterAxes> {
    const bool enabled = desc.interactionEnabled && desc.model.layoutControlEnabled &&
                         desc.input.applicationFocused &&
                         dgui::IsFiniteNonEmptyRect(desc.contentRect);
    if (!enabled) {
        if (desc.splitterGesture) {
            intents.emplace_back(ResizeSplitterIntent{.phase = SplitterPhase::Cancel});
            desc.splitterGesture.reset();
        }
        return Result<SplitterAxes>::Ok(SplitterAxes::None);
    }
    if (desc.splitterGesture) {
        auto& gesture = *desc.splitterGesture;
        if (gesture.layoutMode != desc.model.layoutMode ||
            (!desc.input.primaryPointerDown && !desc.input.primaryPointerReleased)) {
            intents.emplace_back(ResizeSplitterIntent{.phase = SplitterPhase::Cancel});
            desc.splitterGesture.reset();
            return Result<SplitterAxes>::Ok(SplitterAxes::None);
        }
        if (desc.input.pointerPositionValid) {
            if (gesture.axes == SplitterAxes::X || gesture.axes == SplitterAxes::Both)
                gesture.ratios.x = DragRatio(gesture.anchorRatios.x,
                                             desc.input.pointerPosition.x - gesture.anchorPointer.x,
                                             desc.contentRect.Width(), desc);
            if (gesture.axes == SplitterAxes::Y || gesture.axes == SplitterAxes::Both)
                gesture.ratios.y = DragRatio(gesture.anchorRatios.y,
                                             desc.input.pointerPosition.y - gesture.anchorPointer.y,
                                             desc.contentRect.Height(), desc);
        }
        desc.splitRatios = gesture.ratios;
        const std::size_t index = gesture.axes == SplitterAxes::X   ? 0U
                                  : gesture.axes == SplitterAxes::Y ? 1U
                                                                    : 2U;
        const auto& capturedRect = rects[index];
        auto feedbackAxes = SplitterAxes::None;
        if (dgui::IsFiniteNonEmptyRect(capturedRect)) {
            // Keep the native item alive while the controller owns capture outside its hit strip.
            const auto id = SplitterId(desc.model.layoutMode, index);
            DUCT_TRY_ASSIGN(auto capturedHit, canvas.HitTarget({.id = {id}, .rect = capturedRect}));
            static_cast<void>(capturedHit);
            feedbackAxes = gesture.axes;
        }
        intents.emplace_back(ResizeSplitterIntent{.phase = desc.input.primaryPointerReleased
                                                               ? SplitterPhase::Commit
                                                               : SplitterPhase::Preview,
                                                  .gesture = gesture});
        return Result<SplitterAxes>::Ok(feedbackAxes);
    }
    // Intersection must be registered first; the two lines must not win the same native press.
    for (const std::size_t index : {2U, 0U, 1U}) {
        if (!dgui::IsFiniteNonEmptyRect(rects[index]))
            continue;
        const auto id = SplitterId(desc.model.layoutMode, index);
        DUCT_TRY_ASSIGN(auto hit, canvas.HitTarget({.id = {id}, .rect = rects[index]}));
        if (!hit.hovered)
            continue;
        SplitterGesture gesture{.layoutMode = desc.model.layoutMode,
                                .axes = index == 0   ? SplitterAxes::X
                                        : index == 1 ? SplitterAxes::Y
                                                     : SplitterAxes::Both,
                                .ratios = desc.splitRatios,
                                .anchorPointer = desc.input.pointerPosition};
        if (hit.doublePressed) {
            if (gesture.axes != SplitterAxes::Y)
                gesture.ratios.x = 0.5F;
            if (gesture.axes != SplitterAxes::X)
                gesture.ratios.y = 0.5F;
            desc.splitRatios = gesture.ratios;
            desc.splitterGesture = gesture;
            intents.emplace_back(
                ResizeSplitterIntent{.phase = SplitterPhase::Commit, .gesture = gesture});
        } else if (hit.active && desc.input.primaryPointerPressed) {
            desc.splitterGesture = gesture;
            intents.emplace_back(
                ResizeSplitterIntent{.phase = SplitterPhase::Begin, .gesture = gesture});
        }
        return Result<SplitterAxes>::Ok(gesture.axes);
    }
    return Result<SplitterAxes>::Ok(SplitterAxes::None);
}

[[nodiscard]] auto DrawSplitterFeedback(dgui::Canvas& canvas, const PaneDesc& desc,
                                        const std::array<dgui::Rect, 3>& rects, SplitterAxes axes)
    -> Result<void> {
    if (axes == SplitterAxes::None)
        return Result<void>::Ok();
    const bool active = desc.splitterGesture.has_value();
    DUCT_TRY(dgui::SetPointerCursorShape(
        *desc.context, axes == SplitterAxes::Both ? dgui::PointerCursorShape::ResizeAll
                       : axes == SplitterAxes::X  ? dgui::PointerCursorShape::ResizeEastWest
                                                  : dgui::PointerCursorShape::ResizeNorthSouth));
    for (std::size_t index = 0; index < 2; ++index) {
        if ((index == 0 && axes == SplitterAxes::Y) || (index == 1 && axes == SplitterAxes::X) ||
            !dgui::IsFiniteNonEmptyRect(rects[index]))
            continue;
        DUCT_TRY(editor_widgets::DrawSplitterFeedback(*desc.context, canvas,
                                                      {.rect = rects[index],
                                                       .vertical = index == 0,
                                                       .active = active,
                                                       .scale = desc.uiScale}));
    }
    return Result<void>::Ok();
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
    if (!IsValidLayoutMode(desc.model.layoutMode) || !IsFiniteNonInverted(desc.contentRect) ||
        !std::isfinite(desc.uiScale.Value()) || desc.uiScale.Value() <= 0.0F ||
        !std::isfinite(desc.metrics.cellGap) || desc.metrics.cellGap < 0.0F ||
        !std::isfinite(desc.metrics.minimumCellSize) || desc.metrics.minimumCellSize <= 0 ||
        !std::isfinite(desc.splitRatios.x) || !std::isfinite(desc.splitRatios.y) ||
        desc.splitRatios.x <= 0 || desc.splitRatios.x >= 1 || desc.splitRatios.y <= 0 ||
        desc.splitRatios.y >= 1 || (!product && !harness)) {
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
                                         const ChromeRects& chromeRects,
                                         const std::array<dgui::Rect, 3>& splitterRects)
    -> PaneResult {
    PaneGeometry geometry{
        .splitterRects = splitterRects,
        .paneRect = desc.contentRect,
        .imageRect = desc.contentRect,
        .dpiScale = 1.0F,
        .visible = true,
        // Read-only Workbench focus projection; pointer activation uses its own hit geometry.
        .paneFocused = desc.focused,
        .paneHovered = desc.input.pointerHoverAllowed &&
                       dgui::ContainsPoint(desc.contentRect, desc.input.pointerPosition),
        .imageFocused = desc.focused,
        .imageHovered = desc.input.pointerHoverAllowed &&
                        dgui::ContainsPoint(desc.contentRect, desc.input.pointerPosition),
    };
    PaneResult result{.geometry = geometry, .viewCount = VisibleCellCount(desc.model.layoutMode)};
    for (std::size_t slot = 0; slot < result.viewCount; ++slot) {
        auto& cell = result.cells[slot];
        cell = geometry;
        cell.chromeRects = chromeRects;
        cell.paneRect = layout.cells[slot];
        cell.imageRect = layout.cells[slot];
        cell.imageHovered = desc.input.pointerHoverAllowed &&
                            dgui::ContainsPoint(cell.imageRect, desc.input.pointerPosition);
        cell.paneHovered = cell.imageHovered;
        cell.imageFocused =
            desc.focused && desc.model.cells[slot].stableId == desc.model.activeCellId;
        result.scenePreviewAvailable[slot] = desc.textures[slot].state == TextureState::Valid;
    }
    return result;
}

} // namespace

auto PaneGeometry::ContainsSplitter(dgui::Vec2 pointer) const noexcept -> bool {
    return std::any_of(splitterRects.begin(), splitterRects.end(),
                       [&](const auto& rect) { return dgui::ContainsPoint(rect, pointer); });
}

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
    return Result<PaneResult>::Ok(CalculatePaneGeometry(desc, layout, geometry.chromeRects,
                                                        BuildSplitterRects(desc, layout)));
}

auto DrawPane(dgui::Canvas& canvas, const PaneDesc& inputDesc) -> Result<PaneResult> {
    auto desc = inputDesc;
    if (desc.context == nullptr) {
        return Result<PaneResult>::Err(ErrorCode::InvalidData,
                                       "Scene Viewport drawing requires a DGUI context",
                                       ErrorSubsystem::Editor);
    }
    DUCT_TRY(ValidatePaneInputs(desc));
    std::vector<Intent> splitterIntents;
    auto layout = BuildLayout(desc);
    auto splitterRects = BuildSplitterRects(desc, layout);
    const auto initialRatios = desc.splitRatios;
    DUCT_TRY_ASSIGN(auto splitterAxes,
                    UpdateSplitter(canvas, desc, splitterRects, splitterIntents));
    if (desc.splitRatios != initialRatios) {
        layout = BuildLayout(desc);
        splitterRects = BuildSplitterRects(desc, layout);
    }
    DUCT_TRY_ASSIGN(auto surfaceGeometry,
                    detail::PrepareSurface(layout, desc.model, desc.fonts, desc.uiScale));
    auto result = CalculatePaneGeometry(desc, layout, surfaceGeometry.chromeRects, splitterRects);
    result.intents = std::move(splitterIntents);
    const bool splitterExcluded =
        desc.splitterGesture || (desc.input.pointerHoverAllowed &&
                                 result.geometry.ContainsSplitter(desc.input.pointerPosition));
    result.chromePointerClaimed = splitterExcluded;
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
                valid && !splitterExcluded &&
                ComputeActivationAllowed(desc, geometry.imageRect, geometry.chromeRects),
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
    result.intents.insert(result.intents.end(), drawn.intents.begin(), drawn.intents.end());
    result.chromePointerClaimed =
        splitterExcluded ||
        (desc.input.pointerHoverAllowed &&
         ChromeContainsPointer(result.cells[0].chromeRects, desc.input.pointerPosition));
    DUCT_TRY(DrawSplitterFeedback(canvas, desc, splitterRects, splitterAxes));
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
