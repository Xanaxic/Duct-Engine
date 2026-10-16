#include "editor_scene_product_units.h"
#include "editor-app/app/workbench/command/editor_command_router.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/platform/window.h"
#include "engine/ui/dgui/dgui_canvas.h"
#include "engine/ui/dgui/dgui_color.h"
#include "engine/ui/dgui/dgui_controls.h"
#include "engine/ui/dgui/dgui_layout.h"
#include "engine/ui/editor_tools/editor_tool_manager.h"
#include "engine/ui/editor_widgets/editor_viewport_rect.h"
#include "engine/ui/ui_theme/ui_theme.h"

#include <cmath>
#include <cstdint>
#include <string>
#include <utility>

namespace duct::editor {

namespace {

[[nodiscard]] auto Srgb(std::uint8_t red, std::uint8_t green, std::uint8_t blue,
                        std::uint8_t alpha = 255) noexcept -> dgui::Color {
    return dgui::PackColor(
        ui_theme::MakeLinearColorFromSrgb8(red, green, blue, static_cast<float>(alpha) / 255.0F));
}

[[nodiscard]] auto BuildToolboxStyle(const ProductPalette& palette) noexcept -> ToolboxStyle {
    return {.toolRail = {.surface = palette.toolbar,
                         .selectedSurface = palette.surfaceSelected,
                         .accent = palette.accent,
                         .primaryText = palette.text,
                         .secondaryText = palette.textSecondary,
                         .mutedText = palette.textMuted,
                         .tooltipSurface = dgui::WithAlpha(palette.popup, 248),
                         .tooltipBorder = dgui::WithAlpha(palette.borderStrong, 210),
                         .tooltipShortcut = palette.accentHigh},
            .contextDeck = {.panel = palette.panel,
                            .header = palette.toolbar,
                            .headerShadow = palette.shadow,
                            .raised = palette.raised,
                            .raisedHover = palette.raisedHover,
                            .surfaceSelected = palette.surfaceSelected,
                            .control = palette.control,
                            .controlHover = palette.controlHover,
                            .inset = palette.inset,
                            .border = palette.border,
                            .borderStrong = palette.borderStrong,
                            .accent = palette.accent,
                            .accentHigh = palette.accentHigh,
                            .accentBorder = palette.accentBorder,
                            .axisText = {palette.gizmoX, palette.gizmoY, palette.gizmoZ},
                            .text = palette.text,
                            .textSecondary = palette.textSecondary,
                            .textMuted = palette.textMuted,
                            .textOnAccent = palette.textOnAccent}};
}

[[nodiscard]] auto BuildViewportStyle(const ProductPalette& palette) noexcept
    -> scene_viewport::Style {
    return {.canvas = palette.canvas,
            .borderStrong = palette.borderStrong,
            .text = palette.text,
            .textSecondary = palette.textSecondary,
            .textMuted = palette.textMuted,
            .accent = palette.accent,
            .accentHigh = palette.accentHigh,
            .shadow = palette.shadow};
}

[[nodiscard]] auto BuildHierarchyStyle(const ProductPalette& palette) noexcept -> hierarchy::Style {
    return {.panel = palette.browser,
            .header = palette.toolbar,
            .headerShadow = palette.shadow,
            .border = palette.border,
            .raisedHover = palette.raisedHover,
            .tabSelected = palette.surfaceActive,
            .surfaceSelected = palette.surfaceSelected,
            .accent = palette.accent,
            .text = palette.text,
            .textSecondary = palette.textSecondary,
            .textMuted = palette.textMuted};
}

[[nodiscard]] auto BuildInspectorStyle(const ProductPalette& palette) noexcept -> inspector::Style {
    return {
        .panel = palette.panel,
        .toolbar = palette.toolbar,
        .border = palette.border,
        .borderStrong = palette.borderStrong,
        .surfaceActive = palette.surfaceActive,
        .raised = palette.raised,
        .headerShadow = palette.shadow,
        .sectionShadow = Srgb(0, 0, 0),
        .accent = palette.accent,
        .accentHigh = palette.accentHigh,
        .text = palette.text,
        .textSecondary = palette.textSecondary,
        .textMuted = palette.textMuted,
        .axisColors = {palette.gizmoX, palette.gizmoY, palette.gizmoZ},
        .meshGradient = {Srgb(101, 112, 113), Srgb(48, 55, 56), Srgb(25, 29, 30), Srgb(62, 70, 71)},
        .materialBase = Srgb(53, 51, 47),
        .materialMid = Srgb(91, 87, 78),
        .materialHighlight = Srgb(145, 140, 125),
        .materialOutline = Srgb(118, 115, 105)};
}

[[nodiscard]] auto BuildAssetBrowserStyle(const ProductPalette& palette) noexcept
    -> asset_browser::Style {
    return {.canvas = palette.canvas,
            .browser = palette.browser,
            .toolbar = palette.toolbar,
            .raised = palette.raised,
            .raisedHover = palette.raisedHover,
            .control = palette.control,
            .thumbnail = palette.thumbnail,
            .popup = palette.popup,
            .border = palette.border,
            .borderStrong = palette.borderStrong,
            .divider = palette.divider,
            .text = palette.text,
            .textSecondary = palette.textSecondary,
            .textMuted = palette.textMuted,
            .accent = palette.accent,
            .accentHigh = palette.accentHigh,
            .surfaceSelected = palette.surfaceSelected,
            .folder = Srgb(201, 164, 73),
            .meshStrip = Srgb(91, 132, 172, 200),
            .prefabStrip = Srgb(79, 163, 160, 200),
            .materialBase = Srgb(25, 25, 23),
            .materialMid = Srgb(58, 58, 54),
            .materialHighlight = Srgb(112, 112, 105),
            .textureNeutral = Srgb(66, 61, 53)};
}

[[nodiscard]] auto BuildWorkTrayStyle(const ProductPalette& palette) noexcept -> WorkTrayStyle {
    return {.canvas = palette.canvas,
            .browser = palette.browser,
            .panel = palette.panel,
            .toolbar = palette.toolbar,
            .raised = palette.raised,
            .raisedHover = palette.raisedHover,
            .inset = palette.inset,
            .border = palette.border,
            .borderStrong = palette.borderStrong,
            .divider = palette.divider,
            .shadow = palette.shadow,
            .text = palette.text,
            .textSecondary = palette.textSecondary,
            .textMuted = palette.textMuted,
            .accent = palette.accent,
            .accentHigh = palette.accentHigh,
            .surfaceSelected = palette.surfaceSelected,
            .warning = palette.warning,
            .error = palette.error,
            .success = palette.success};
}

[[nodiscard]] auto ToDguiRect(const workspace::LogicalRect& rect) noexcept -> dgui::Rect {
    return {
        .min = {.x = rect.x, .y = rect.y},
        .max = {.x = rect.x + rect.width, .y = rect.y + rect.height},
    };
}

[[nodiscard]] auto IsFiniteNonEmptyRect(const workspace::LogicalRect& rect) noexcept -> bool {
    return std::isfinite(rect.x) && std::isfinite(rect.y) && std::isfinite(rect.width) &&
           std::isfinite(rect.height) && rect.width > 0.0F && rect.height > 0.0F;
}

class SceneViewportOverlay final : public scene_viewport::IOverlay {
  public:
    SceneViewportOverlay(DomainSession& domain, float deltaSeconds, const profiler::Overlay* stats,
                         ui_runtime::LayoutScale scale) noexcept
        : domain_(&domain), deltaSeconds_(deltaSeconds), stats_(stats), scale_(scale) {}

    auto Draw(dgui::Canvas& viewportCanvas, const dgui::Context& context,
              const scene_viewport::OverlayFrame& frame)
        -> Result<scene_viewport::OverlayResult> override {
        auto& viewport = domain_->Viewport();
        if (stats_ && frame.slot == viewport.DisplayActiveSlot())
            DUCT_TRY(profiler::DrawStatsOverlay(viewportCanvas, context, frame.imageRect, *stats_,
                                                scale_));
        DUCT_TRY_ASSIGN(const bool pointerOwned, dgui::QueryPointerHover(context, frame.imageRect));
        const bool sceneEditing = domain_->CommandRouter().CanExecute().executable;
        const bool activationAllowed = frame.activationAllowed && pointerOwned && sceneEditing;
        if (frame.slot != viewport.DisplayActiveSlot()) {
            if (activationAllowed && frame.input.primaryPointerPressed &&
                !domain_->SceneEdit().HasActiveInteraction()) {
                DUCT_TRY(viewport.Activate(frame.slot));
            } else {
                return Result<scene_viewport::OverlayResult>::Ok({});
            }
        }
        if (!sceneEditing) {
            return Result<scene_viewport::OverlayResult>::Ok({});
        }
        const editor_widgets::ViewportRect viewportRect{
            .x = frame.imageRect.min.x,
            .y = frame.imageRect.min.y,
            .width = frame.imageRect.Width(),
            .height = frame.imageRect.Height(),
        };
        DUCT_TRY(domain_->DrawViewportOverlay(
            viewportCanvas, context, viewportRect, frame.dpiScale, deltaSeconds_,
            GizmoOwnerFacts{.imageFocused = frame.imageFocused,
                            .activationAllowed = activationAllowed}));
        const auto gizmoClaim = domain_->Tools().ViewportGizmoClaim();
        return Result<scene_viewport::OverlayResult>::Ok(scene_viewport::OverlayResult{
            .pointerHovered = gizmoClaim.hovered,
            .pointerActive = gizmoClaim.active,
        });
    }

  private:
    DomainSession* domain_ = nullptr;
    float deltaSeconds_ = 0.0F;
    const profiler::Overlay* stats_ = nullptr;
    ui_runtime::LayoutScale scale_;
};

} // namespace

auto BuildSceneProductUnitsStyle(const ProductPalette& palette) -> SceneProductUnitsStyle {
    return {.toolbox = BuildToolboxStyle(palette),
            .viewport = BuildViewportStyle(palette),
            .hierarchy = BuildHierarchyStyle(palette),
            .inspector = BuildInspectorStyle(palette),
            .assetBrowser = BuildAssetBrowserStyle(palette),
            .workTray = BuildWorkTrayStyle(palette)};
}

auto ComposeSceneProductUnits(const SceneProductUnitsDesc& desc)
    -> Result<SceneProductUnitsResult> {
    if (desc.engine == nullptr || desc.engine->window == nullptr || desc.domain == nullptr ||
        desc.frame == nullptr || desc.typography == nullptr || desc.geometry == nullptr ||
        desc.scene == nullptr || !std::isfinite(desc.uiScale.Value()) ||
        desc.uiScale.Value() <= 0.0F || !IsFiniteNonEmptyRect(desc.geometry->scopes.viewport) ||
        !std::isfinite(desc.frameDeltaSeconds) || desc.frameDeltaSeconds < 0.0F) {
        return Result<SceneProductUnitsResult>::Err(
            ErrorCode::InvalidData,
            "Scene product units require a window, solved geometry, and live projections",
            ErrorSubsystem::Editor);
    }

    SceneProductUnitsResult result{
        .nextToolRailScrollOffset = desc.toolRailScrollOffset,
        .contextDeckTool = std::nullopt,
    };
    DUCT_TRY_ASSIGN(auto canvas, dgui::Canvas::Create(*desc.frame));
    if (desc.geometry->scopes.toolStation.has_value()) {
        if (!IsFiniteNonEmptyRect(*desc.geometry->scopes.toolStation)) {
            return Result<SceneProductUnitsResult>::Err(
                ErrorCode::InvalidData, "Tool Station requires finite solved geometry",
                ErrorSubsystem::Editor);
        }
        DUCT_TRY_ASSIGN(auto foreground,
                        dgui::Canvas::Create(*desc.frame, dgui::CanvasLayer::Foreground));
        DUCT_TRY_ASSIGN(
            auto toolbox,
            DrawToolbox(canvas, foreground, desc.frame->Context(),
                        {.contentRect = ToDguiRect(*desc.geometry->scopes.toolStation),
                         .model = desc.controls.toolbox,
                         .fonts = {.panelTitle = desc.typography->panelTitle,
                                   .deckSectionTitle = desc.typography->deckSectionTitle,
                                   .body = desc.typography->body,
                                   .annotation = desc.typography->annotation},
                         .style = desc.style.toolbox,
                         .input = desc.input,
                         .uiScale = desc.uiScale,
                         .toolRailScrollOffset = desc.toolRailScrollOffset,
                         .interactionEnabled = desc.interactionEnabled}));
        result.toolboxIntents = std::move(toolbox.intents);
        result.nextToolRailScrollOffset = toolbox.nextToolRailScrollOffset;
        result.contextDeckTool = toolbox.contextDeckTool;
    }

    DUCT_TRY(ComposeSceneViewport(desc, ToDguiRect(desc.geometry->scopes.viewport), result));
    return Result<SceneProductUnitsResult>::Ok(std::move(result));
}

auto ComposeSceneViewport(const SceneProductUnitsDesc& desc, dgui::Rect rect,
                          SceneProductUnitsResult& result) -> Result<void> {
    DUCT_TRY_ASSIGN(auto canvas, dgui::Canvas::Create(*desc.frame));
    const auto scene = desc.scene->View();
    std::array<scene_viewport::TextureSlot, kViewportSlotCount> textures{};
    std::copy(scene.textures.begin(), scene.textures.end(), textures.begin());
    SceneViewportOverlay overlay{*desc.domain, desc.frameDeltaSeconds, desc.statsOverlay,
                                 desc.uiScale};
    DUCT_TRY_ASSIGN(
        auto viewport,
        scene_viewport::DrawPane(
            canvas, {.contentRect = rect,
                     .mode = scene_viewport::PaneMode::Product,
                     .metrics = {.cellGap = scene_viewport::PaneMetrics::kCellGap,
                                 .minimumCellSize = scene_viewport::PaneMetrics::kMinimumCellSize},
                     .splitRatios = desc.domain->Viewport().SplitRatios(),
                     .splitterGesture = desc.domain->Viewport().SplitterGesture(),
                     .model = scene.viewport,
                     .fonts = {.body = desc.typography->body},
                     .style = desc.style.viewport,
                     .textures = textures,
                     .uiScale = desc.uiScale,
                     .input = desc.input,
                     .interactionEnabled = desc.interactionEnabled,
                     .focused = desc.viewportFocused,
                     .context = &desc.frame->Context(),
                     .overlay = &overlay}));
    result.viewportIntents = std::move(viewport.intents);
    for (const auto& intent : result.viewportIntents) {
        if (const auto* drop = std::get_if<scene_viewport::DropAssetIntoSceneIntent>(&intent)) {
            DUCT_TRY(desc.domain->Viewport().Activate(drop->slot));
        }
    }
    if (viewport.geometry.visible && viewport.geometry.imageRect.Width() > 0.0F &&
        viewport.geometry.imageRect.Height() > 0.0F) {
        DUCT_TRY(
            dgui::ObserveInputScope(desc.frame->Context(), {.id = {"editor.viewport"},
                                                            .rect = viewport.geometry.imageRect,
                                                            .enabled = desc.interactionEnabled}));
        for (std::size_t slot = 0; slot < viewport.viewCount; ++slot) {
            const auto& cell = viewport.cells[slot];
            DUCT_TRY_ASSIGN(const auto pointerOwned,
                            dgui::QueryPointerHover(desc.frame->Context(), cell.imageRect));
            DUCT_TRY(
                desc.domain->Viewport().ObserveViewportPane(slot, desc.engine->window->Id(), cell));
            DUCT_TRY(desc.domain->ApplyViewportPointerSelection(
                {.imageRect = cell.imageRect,
                 .dpiScale = cell.dpiScale,
                 .input = desc.input,
                 .interactionEnabled = desc.interactionEnabled,
                 .pointerOwned = pointerOwned,
                 .chromeClaimed = viewport.chromePointerClaimed,
                 .scenePreviewAvailable =
                     textures[slot].state == scene_viewport::TextureState::Valid,
                 .gizmoClaim = viewport.overlayClaims[slot],
                 .slot = slot}));
            if (!viewport.chromePointerClaimed && desc.viewportContextMenuAt &&
                !cell.ContainsSplitter(*desc.viewportContextMenuAt) &&
                dgui::ContainsPoint(cell.imageRect, *desc.viewportContextMenuAt)) {
                auto contextInput = desc.input;
                contextInput.pointerPosition = *desc.viewportContextMenuAt;
                DUCT_TRY_ASSIGN(
                    result.viewportPastePosition,
                    desc.domain->ApplyViewportContextSelection({.imageRect = cell.imageRect,
                                                                .dpiScale = cell.dpiScale,
                                                                .input = contextInput,
                                                                .slot = slot}));
                result.viewportContextMenuAt = desc.viewportContextMenuAt;
            }
        }
    }
    return Result<void>::Ok();
}

} // namespace duct::editor
