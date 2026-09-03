#include "editor_scene_product_units.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/platform/window.h"
#include "engine/ui/dgui/dgui_canvas.h"
#include "engine/ui/dgui/dgui_layout.h"
#include "engine/ui/editor_widgets/editor_viewport_rect.h"
#include "engine/ui/editor_tools/editor_tool_manager.h"

#include <cmath>
#include <string>
#include <utility>

namespace duct::editor {

namespace {

template <typename T> [[nodiscard]] auto CompositionError(std::string message) -> Result<T> {
    return Result<T>::Err(ErrorCode::InvalidData, std::move(message), ErrorSubsystem::Editor);
}

[[nodiscard]] auto ToDguiRect(const EditorWorkspaceLogicalRect& rect) noexcept -> dgui::DguiRect {
    return {
        .min = {.x = rect.x, .y = rect.y},
        .max = {.x = rect.x + rect.width, .y = rect.y + rect.height},
    };
}

[[nodiscard]] auto IsFiniteNonEmptyRect(const EditorWorkspaceLogicalRect& rect) noexcept -> bool {
    return std::isfinite(rect.x) && std::isfinite(rect.y) && std::isfinite(rect.width) &&
           std::isfinite(rect.height) && rect.width > 0.0F && rect.height > 0.0F;
}

class EditorSceneProductViewportOverlay final : public IEditorSceneViewportOverlay {
  public:
    EditorSceneProductViewportOverlay(EditorDomainSession& domain, float deltaSeconds) noexcept
        : domain_(&domain), deltaSeconds_(deltaSeconds) {}

    auto Draw(dgui::DguiCanvas& viewportCanvas, const dgui::DguiContext& context,
              const EditorSceneViewportOverlayFrame& frame)
        -> Result<EditorSceneViewportOverlayResult> override {
        const editor_widgets::EditorViewportRect viewportRect{
            .x = frame.imageRect.min.x,
            .y = frame.imageRect.min.y,
            .width = frame.imageRect.Width(),
            .height = frame.imageRect.Height(),
        };
        DUCT_TRY(domain_->DrawViewportOverlay(
            viewportCanvas, context, viewportRect, frame.dpiScale, deltaSeconds_,
            EditorGizmoOwnerFacts{.imageFocused = frame.imageFocused,
                                  .activationAllowed = frame.activationAllowed}));
        return Result<EditorSceneViewportOverlayResult>::Ok(
            EditorSceneViewportOverlayResult{
                .pointerHovered = domain_->Tools().ViewportGizmoClaim().hovered,
                .pointerActive = domain_->Tools().ViewportGizmoClaim().active,
            });
    }

  private:
    EditorDomainSession* domain_ = nullptr;
    float deltaSeconds_ = 0.0F;
};

} // namespace

auto ComposeEditorSceneProductUnits(const EditorSceneProductUnitsDesc& desc)
    -> Result<EditorSceneProductUnitsResult> {
    if (desc.engine == nullptr || desc.engine->window == nullptr || desc.domain == nullptr ||
        desc.frame == nullptr || desc.typography == nullptr || desc.geometry == nullptr ||
        desc.scene == nullptr || !std::isfinite(desc.uiScale.Value()) ||
        desc.uiScale.Value() <= 0.0F || !IsFiniteNonEmptyRect(desc.geometry->scopes.viewport) ||
        !std::isfinite(desc.frameDeltaSeconds) || desc.frameDeltaSeconds < 0.0F) {
        return CompositionError<EditorSceneProductUnitsResult>(
            "Scene product units require a window, solved geometry, and live projections");
    }

    EditorSceneProductUnitsResult result{
        .nextToolRailScrollOffset = desc.toolRailScrollOffset,
        .contextDeckTool = std::nullopt,
    };
    DUCT_TRY_ASSIGN(auto canvas, dgui::DguiCanvas::Create(*desc.frame));
    if (desc.geometry->scopes.toolStation.has_value()) {
        if (!IsFiniteNonEmptyRect(*desc.geometry->scopes.toolStation)) {
            return CompositionError<EditorSceneProductUnitsResult>(
                "Tool Station requires finite solved geometry");
        }
        DUCT_TRY_ASSIGN(auto foreground,
                        dgui::DguiCanvas::Create(*desc.frame, dgui::DguiCanvasLayer::Foreground));
        DUCT_TRY_ASSIGN(
            auto toolbox,
            DrawEditorToolbox(canvas, foreground, desc.frame->Context(),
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

    const auto scene = desc.scene->View();
    EditorSceneProductViewportOverlay overlay{*desc.domain, desc.frameDeltaSeconds};
    DUCT_TRY_ASSIGN(auto viewport,
                    DrawEditorSceneViewportPane(
                        canvas, {.contentRect = ToDguiRect(desc.geometry->scopes.viewport),
                                 .mode = EditorSceneViewportPaneMode::Product,
                                 .metrics = {.quadCellGap = 2.0F},
                                 .model = scene.viewport,
                                 .fonts = {.body = desc.typography->body},
                                 .style = desc.style.viewport,
                                 .texture = scene.texture,
                                 .uiScale = desc.uiScale,
                                 .input = desc.input,
                                 .interactionEnabled = desc.interactionEnabled,
                                 .viewportKeyboardOwned =
                                     desc.domain->Viewport().LastImageFocused(),
                                 .context = &desc.frame->Context(),
                                 .overlay = &overlay}));
    result.viewportIntents = std::move(viewport.intents);
    if (viewport.geometry.visible && viewport.geometry.imageRect.Width() > 0.0F &&
        viewport.geometry.imageRect.Height() > 0.0F) {
        DUCT_TRY(desc.domain->Viewport().ObserveViewportPane(desc.engine->window->Id(),
                                                             viewport.geometry));
        DUCT_TRY(desc.domain->ApplyViewportPointerSelection(
            {.imageRect = viewport.geometry.imageRect,
             .dpiScale = viewport.geometry.dpiScale,
             .input = desc.input,
             .interactionEnabled = desc.interactionEnabled,
             .chromeClaimed = viewport.chromePointerClaimed,
             .scenePreviewAvailable = viewport.scenePreviewAvailable,
             .gizmoClaim = viewport.overlayClaim}));
    }
    return Result<EditorSceneProductUnitsResult>::Ok(std::move(result));
}

} // namespace duct::editor
