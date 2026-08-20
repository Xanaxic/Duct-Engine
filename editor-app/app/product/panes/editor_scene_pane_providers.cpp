#include "editor_scene_pane_providers.h"

#include "editor-app/app/product/composition/editor_scene_workspace_composer.h"
#include "editor-app/app/product/development/editor_asset_browser_visual_review.h"
#include "editor-app/app/product/development/editor_console_visual_review.h"
#include "editor-app/app/product/development/editor_scene_visual_review.h"
#include "editor-app/app/product/panes/editor_pane_context.h"
#include "editor-app/app/product/projection/editor_asset_browser_projector.h"
#include "editor-app/app/product/projection/editor_hierarchy_projector.h"
#include "editor-app/app/product/projection/editor_inspector_projector.h"
#include "editor-app/app/product/projection/editor_output_log_projector.h"
#include "editor-app/app/workspace/editor_pane_identity.h"
#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/ui/dgui/dgui_frame.h"
#include "engine/ui/editor_surfaces/editor_asset_browser_surface.h"
#include "engine/ui/editor_surfaces/editor_console_surface.h"
#include "engine/ui/editor_surfaces/editor_inspector_surface.h"
#include "engine/ui/editor_surfaces/editor_output_log_surface.h"
#include "engine/ui/editor_surfaces/editor_scene_hierarchy_surface.h"

#include <memory>
#include <string>
#include <utility>

namespace duct::editor {

namespace {

constexpr std::string_view kConsoleReason =
    "Command console service is not implemented on the product path.";

template <typename T> [[nodiscard]] auto InvalidState(std::string message) -> Result<T> {
    return Result<T>::Err(ErrorCode::InvalidState, std::move(message), ErrorSubsystem::Editor);
}

[[nodiscard]] auto Ready() noexcept -> EditorSurfaceAvailability {
    return {.state = EditorSurfaceAvailabilityState::Ready};
}

[[nodiscard]] auto Unavailable(std::string_view reason) noexcept -> EditorSurfaceAvailability {
    return {.state = EditorSurfaceAvailabilityState::Unavailable, .reason = reason};
}

[[nodiscard]] auto RequireDrawContext(const EditorPaneDrawContext& context) -> Result<void> {
    if (context.canvas == nullptr || context.contentRect == nullptr || context.frame == nullptr ||
        context.typography == nullptr || context.style == nullptr || context.input == nullptr) {
        return InvalidState<void>("Pane provider draw requires a typed frame context");
    }
    return Result<void>::Ok();
}

class HierarchyPaneProvider final : public IEditorPaneProvider {
  public:
    [[nodiscard]] auto Availability(const EditorPaneAvailabilityContext&) const
        -> Result<EditorSurfaceAvailability> override {
        return Result<EditorSurfaceAvailability>::Ok(Ready());
    }

    [[nodiscard]] auto Draw(const EditorPaneDrawContext& context) const -> Result<void> override {
        DUCT_TRY(RequireDrawContext(context));
        if (context.sceneVisualReview == nullptr && context.hierarchy == nullptr) {
            return InvalidState<void>(
                "Hierarchy surface requires a product projection or review fixture");
        }
        if (context.hierarchyIntents == nullptr) {
            return InvalidState<void>("Hierarchy provider requires an intent sink");
        }
        const auto model = context.sceneVisualReview != nullptr ? context.sceneVisualReview->Model()
                                                                : context.hierarchy->Model();
        DUCT_TRY_ASSIGN(auto surface, DrawEditorSceneHierarchy(
                                          *context.canvas, context.frame->Context(),
                                          {.rect = *context.contentRect,
                                           .model = model,
                                           .fonts = {.body = context.typography->body,
                                                     .annotation = context.typography->annotation},
                                           .style = context.style->hierarchy,
                                           .input = *context.input,
                                           .uiScale = context.uiScale,
                                           .interactionEnabled = context.interactionEnabled}));
        *context.hierarchyIntents = std::move(surface.intents);
        return Result<void>::Ok();
    }
};

class InspectorPaneProvider final : public IEditorPaneProvider {
  public:
    [[nodiscard]] auto Availability(const EditorPaneAvailabilityContext&) const
        -> Result<EditorSurfaceAvailability> override {
        return Result<EditorSurfaceAvailability>::Ok(Ready());
    }

    [[nodiscard]] auto Draw(const EditorPaneDrawContext& context) const -> Result<void> override {
        DUCT_TRY(RequireDrawContext(context));
        if (context.sceneVisualReview == nullptr && context.inspector == nullptr) {
            return InvalidState<void>(
                "Inspector surface requires a product projection or review fixture");
        }
        if (context.inspectorIntents == nullptr) {
            return InvalidState<void>("Inspector provider requires an intent sink");
        }
        const auto model = context.sceneVisualReview != nullptr
                               ? context.sceneVisualReview->InspectorModel()
                               : context.inspector->Model();
        DUCT_TRY_ASSIGN(auto surface, DrawEditorInspector(
                                          *context.canvas, context.frame->Context(),
                                          {.rect = *context.contentRect,
                                           .model = model,
                                           .fonts = {.body = context.typography->body,
                                                     .panelTitle = context.typography->panelTitle},
                                           .style = context.style->inspector,
                                           .input = *context.input,
                                           .uiScale = context.uiScale,
                                           .interactionEnabled = context.interactionEnabled}));
        *context.inspectorIntents = std::move(surface.intents);
        return Result<void>::Ok();
    }
};

class AssetBrowserPaneProvider final : public IEditorPaneProvider {
  public:
    [[nodiscard]] auto Availability(const EditorPaneAvailabilityContext& context) const
        -> Result<EditorSurfaceAvailability> override {
        if (context.assetBrowserVisualReviewActive) {
            return Result<EditorSurfaceAvailability>::Ok(Ready());
        }
        return Result<EditorSurfaceAvailability>::Ok(
            context.assetBrowserReady ? Ready()
                                      : Unavailable(context.assetBrowserUnavailableReason));
    }

    [[nodiscard]] auto Draw(const EditorPaneDrawContext& context) const -> Result<void> override {
        DUCT_TRY(RequireDrawContext(context));
        if (context.assetBrowser == nullptr && context.assetBrowserVisualReview == nullptr) {
            return InvalidState<void>("Ready Asset Browser has no product projection");
        }
        if (context.assetBrowserIntents == nullptr) {
            return InvalidState<void>("Asset Browser provider requires an intent sink");
        }
        const auto model = context.assetBrowserVisualReview != nullptr
                               ? context.assetBrowserVisualReview->Model()
                               : context.assetBrowser->Model();
        const auto uiState = context.assetBrowserVisualReview != nullptr
                                 ? context.assetBrowserVisualReview->UiState()
                                 : context.assetBrowserState->surface;
        const auto capabilities = context.assetBrowserVisualReview != nullptr
                                      ? context.assetBrowserVisualReview->Capabilities()
                                      : context.assetBrowser->Capabilities();
        DUCT_TRY_ASSIGN(auto surface, DrawEditorAssetBrowser(
                                          *context.canvas, context.frame->Context(),
                                          {.rect = *context.contentRect,
                                           .model = model,
                                           .uiState = uiState,
                                           .fonts = {.body = context.typography->body,
                                                     .annotation = context.typography->annotation},
                                           .style = context.style->assetBrowser,
                                           .availability = context.availability,
                                           .capabilities = capabilities,
                                           .input = *context.input,
                                           .uiScale = context.uiScale,
                                           .interactionEnabled = context.interactionEnabled}));
        *context.assetBrowserIntents = std::move(surface.intents);
        return Result<void>::Ok();
    }
};

class ConsolePaneProvider final : public IEditorPaneProvider {
  public:
    [[nodiscard]] auto Availability(const EditorPaneAvailabilityContext& context) const
        -> Result<EditorSurfaceAvailability> override {
        if (context.consoleVisualReviewActive) {
            return Result<EditorSurfaceAvailability>::Ok(Ready());
        }
        return Result<EditorSurfaceAvailability>::Ok(Unavailable(kConsoleReason));
    }

    [[nodiscard]] auto Draw(const EditorPaneDrawContext& context) const -> Result<void> override {
        DUCT_TRY(RequireDrawContext(context));
        if (context.console == nullptr) {
            return InvalidState<void>("Ready Console has no visual-review state");
        }
        if (context.consoleIntents == nullptr) {
            return InvalidState<void>("Console provider requires an intent sink");
        }
        auto transcript = context.console->BuildTranscriptModel();
        DUCT_TRY_ASSIGN(auto surface,
                        DrawEditorConsole(*context.canvas, context.frame->Context(),
                                          {.rect = *context.contentRect,
                                           .model = context.console->Model(transcript),
                                           .fonts = {.body = context.typography->body,
                                                     .annotation = context.typography->annotation},
                                           .style = context.style->workTray,
                                           .availability = context.availability,
                                           .input = *context.input,
                                           .uiScale = context.uiScale,
                                           .interactionEnabled = context.interactionEnabled}));
        *context.consoleIntents = std::move(surface.intents);
        return Result<void>::Ok();
    }
};

class OutputLogPaneProvider final : public IEditorPaneProvider {
  public:
    [[nodiscard]] auto Availability(const EditorPaneAvailabilityContext& context) const
        -> Result<EditorSurfaceAvailability> override {
        return Result<EditorSurfaceAvailability>::Ok(
            context.outputLogReady ? Ready() : Unavailable(context.outputLogUnavailableReason));
    }

    [[nodiscard]] auto Draw(const EditorPaneDrawContext& context) const -> Result<void> override {
        DUCT_TRY(RequireDrawContext(context));
        if (context.outputLog == nullptr || context.outputLogIntents == nullptr) {
            return InvalidState<void>("Output Log provider requires a projection and intent sink");
        }
        DUCT_TRY_ASSIGN(auto surface, DrawEditorOutputLog(
                                          *context.canvas, context.frame->Context(),
                                          {.rect = *context.contentRect,
                                           .model = context.outputLog->Model(),
                                           .fonts = {.body = context.typography->body,
                                                     .annotation = context.typography->annotation},
                                           .style = context.style->workTray,
                                           .availability = context.availability,
                                           .input = *context.input,
                                           .uiScale = context.uiScale,
                                           .interactionEnabled = context.interactionEnabled}));
        *context.outputLogIntents = std::move(surface.intents);
        return Result<void>::Ok();
    }
};

[[nodiscard]] auto PanelSize() noexcept -> EditorPaneSizeContract {
    return {.ideal = 334.0F, .usableMinimum = 120.0F, .emergencyMinimum = 120.0F};
}

[[nodiscard]] auto UtilitySize() noexcept -> EditorPaneSizeContract {
    return {.ideal = 420.0F, .usableMinimum = 420.0F, .emergencyMinimum = 420.0F};
}

[[nodiscard]] auto CloseableCapabilities() noexcept -> EditorPaneDockCapabilities {
    return {.canClose = true, .canTab = true, .canSplit = true, .canFloat = false};
}

[[nodiscard]] auto MakeDescriptor(std::string_view key, std::string title,
                                  ui_theme::EditorIconRole icon, EditorPaneCategory category,
                                  EditorDockRegion region, dgui::DguiDockSemanticNodeId node,
                                  std::size_t tabIndex, EditorPaneSizeContract size)
    -> EditorPaneDescriptor {
    return {
        .stableKey = MakeEditorPaneStableKey(key),
        .title = std::move(title),
        .icon = icon,
        .category = category,
        .multiplicity = EditorPaneMultiplicity::SinglePerWorkspace,
        .capabilities = CloseableCapabilities(),
        .sizeContract = size,
        .defaultPlacement = {.workspace = EditorWorkspaceKind::Scene,
                             .region = region,
                             .semanticNode = node,
                             .tabIndex = tabIndex},
        .returnAnchorPolicy = EditorPaneReturnAnchorPolicy::PreviousDockOrPreset,
        .ownsContentScrolling = true,
    };
}

} // namespace

auto RegisterFormalScenePanes(EditorPaneRegistry& registry) -> Result<void> {
    using ui_theme::EditorIconRole;
    DUCT_TRY(registry.RegisterPane(
        {.descriptor = MakeDescriptor(kEditorAssetBrowserStableKey, "Asset Browser",
                                      EditorIconRole::EditorAssetBrowser,
                                      EditorPaneCategory::Utility, EditorDockRegion::Utilities,
                                      scene_preset_nodes::Utilities, 0, UtilitySize()),
         .provider = std::make_unique<AssetBrowserPaneProvider>()}));
    DUCT_TRY(registry.RegisterPane(
        {.descriptor =
             MakeDescriptor(kEditorConsoleStableKey, "Console", EditorIconRole::EditorConsole,
                            EditorPaneCategory::Utility, EditorDockRegion::Utilities,
                            scene_preset_nodes::Utilities, 1, UtilitySize()),
         .provider = std::make_unique<ConsolePaneProvider>()}));
    DUCT_TRY(registry.RegisterPane(
        {.descriptor =
             MakeDescriptor(kEditorOutputLogStableKey, "Output Log", EditorIconRole::EditorOutput,
                            EditorPaneCategory::Utility, EditorDockRegion::Utilities,
                            scene_preset_nodes::Utilities, 2, UtilitySize()),
         .provider = std::make_unique<OutputLogPaneProvider>()}));
    DUCT_TRY(registry.RegisterPane(
        {.descriptor = MakeDescriptor(kEditorHierarchyStableKey, "Hierarchy",
                                      EditorIconRole::EditorCollection, EditorPaneCategory::Panel,
                                      EditorDockRegion::Panels, scene_preset_nodes::Hierarchy, 0,
                                      PanelSize()),
         .provider = std::make_unique<HierarchyPaneProvider>()}));
    DUCT_TRY(registry.RegisterPane(
        {.descriptor =
             MakeDescriptor(kEditorInspectorStableKey, "Inspector", EditorIconRole::EditorPanel,
                            EditorPaneCategory::Panel, EditorDockRegion::Panels,
                            scene_preset_nodes::Inspector, 0, PanelSize()),
         .provider = std::make_unique<InspectorPaneProvider>()}));
    return Result<void>::Ok();
}

} // namespace duct::editor
