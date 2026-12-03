#pragma once

#include "editor-app/app/product/composition/editor_product_chrome.h"
#include "editor-app/app/product/dispatch/editor_inspector_intent_dispatcher.h"
#include "editor-app/app/product/editor_product_surface.h"

#include "editor-app/app/product/composition/editor_product_layout.h"
#include "editor-app/app/product/composition/editor_product_main_menu.h"
#include "editor-app/app/product/composition/editor_scene_product_units.h"
#include "editor-app/app/product/development/editor_asset_browser_visual_review.h"
#include "editor-app/app/product/development/editor_scene_visual_review.h"
#include "editor-app/app/product/diagnostics/editor_console_session.h"
#include "editor-app/app/product/diagnostics/editor_output_log_store.h"
#include "editor-app/app/product/dispatch/editor_asset_browser_session.h"
#include "editor-app/app/product/dispatch/editor_hierarchy_intent_dispatcher.h"
#include "editor-app/app/product/dispatch/editor_input_ownership.h"
#include "editor-app/app/product/dispatch/editor_inspector_intent_route.h"
#include "editor-app/app/product/dispatch/editor_scene_controls_intent_dispatcher.h"
#include "editor-app/app/product/editor_product_floating_tool_windows.h"
#include "editor-app/app/product/editor_product_settings.h"
#include "editor-app/app/product/editor_profiler_model.h"
#include "editor-app/app/product/projection/editor_asset_browser_projector.h"
#include "editor-app/app/product/projection/editor_hierarchy_projector.h"
#include "editor-app/app/product/projection/editor_inspector_projector.h"
#include "editor-app/app/product/projection/editor_output_log_projector.h"
#include "editor-app/app/product/projection/editor_scene_controls_projector.h"
#include "editor-app/app/product/projection/editor_scene_projector.h"
#include "editor-app/app/workspace/editor_scene_pane_frame_context.h"
#include "editor-app/app/workspace/editor_workspace_composition.h"
#include "editor-app/app/workspace/editor_workspace_session.h"
#include "engine/core/profiler/profiler.h"
#include "engine/ui/editor_surfaces/editor_context_toolbar_surface.h"
#include "engine/ui/editor_surfaces/editor_global_toolbar_surface.h"
#include "engine/ui/editor_widgets/duct_compact_divider.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <limits>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace duct::editor {

namespace product_surface_detail {

inline constexpr HierarchyCapabilities kHierarchyCapabilities{
    .layers = true, .selectionSets = true, .visibility = true, .locking = true};

// Cross-frame UI preference. Commit writes it back only after intents apply; Abort
// leaves it unchanged.
struct ProductUiState {
    WorkspacePage activePage = WorkspacePage::Scene;
    bool statsOverlay = false;
    SceneControlsUiState sceneControls{};
    std::optional<math::float3> viewportPastePosition{};
    std::optional<ViewportLightPlacement> viewportLightPlacement{};
    HierarchyUiState hierarchy{};
    InspectorUiState inspector{};
    editor_widgets::ColorPickerState quickPropertyColor{};
    AssetBrowserProductState assetBrowser{};
    OutputLogUiState outputLog{};
    ConsoleUiState console{};
    std::optional<SceneVisualReview> sceneVisualReview{};
    std::optional<AssetBrowserVisualReview> assetBrowserVisualReview{};
};

// This Draw's solved geometry plus the generation stamped into Workspace intents.
struct PendingWorkspaceGeometry {
    std::optional<workspace::Geometry> geometry{};
    std::uint64_t generation = 0;
};

// This-frame freeze: projections and intents from Draw. Created on Draw success, taken
// by Commit on entry, discarded by Abort. outputLog borrows Impl::outputLogStore only
// while this object is alive.
struct PendingProductFrame {
    std::optional<profiler::DrawResult> profiler;
    std::uint64_t sceneDocumentGeneration = 0;
    std::uint64_t sceneSelectionGeneration = 0;
    std::uint64_t propertyInputGeneration = 0;
    std::optional<SceneProjection> scene{};
    std::optional<HierarchyProjection> hierarchy{};
    std::optional<InspectorProjection> inspector{};
    std::optional<AssetBrowserProjection> assetBrowser{};
    const OutputLogProjection* outputLog = nullptr;
    std::vector<ProductMenuIntent> menuIntents{};
    WorkspacePage mainMenuPage = WorkspacePage::Scene;
    std::vector<GlobalToolbarIntent> globalIntents{};
    std::vector<ContextToolbarIntent> contextIntents{};
    inspector::DrawResult quickProperties{};
    std::optional<SceneProductUnitsResult> sceneUnits{};
    ScenePaneIntentCollector paneIntents{};
    std::vector<workspace::Intent> workspaceIntents{};
    std::vector<workspace::FloatingWindowPlacement> floatingWindowPlacements{};
    std::vector<dgui::PlatformViewportId> floatingWindowMaximizeRequests{};
    PendingWorkspaceGeometry workspaceGeometry{};
    ProductLayout productLayout{};
    ProductWindowAction windowAction = ProductWindowAction::None;
    bool resetConfirmed = false;
    bool resetCancelled = false;
    bool assetPathSubmitted = false;
    bool assetPathCancelled = false;
    bool dismissPlayError = false;
    bool openPreferences = false;
    bool openConsole = false;
    float consoleDeltaSeconds = 0;
    std::optional<settings::DrawResult> settings;
};

[[nodiscard]] auto SceneViewportDeviceCapabilities(const app::EngineContext& engine)
    -> SceneViewportCapabilities;

} // namespace product_surface_detail

struct ProductSurface::Impl {
    product_surface_detail::ProductUiState state{};
    const FrozenPaneRegistry* paneRegistry = nullptr;
    workspace::Session* workspaceSession = nullptr;
    ScenePaneFrameContext* paneFrameContext = nullptr;
    SceneWorkspacePaneKeys paneKeys{};
    // Cross-frame waits (catalog, path form, folder edit). Draw may poll these
    // before pending exists; Abort does not roll them back.
    std::optional<AssetBrowserCatalog> assetCatalog{};
    std::shared_ptr<const ProjectAssetSnapshot> assetSnapshot{};
    std::string assetUnavailableReason{};
    AssetBrowserSession assetBrowserSession{};
    InspectorIntentDispatcher inspectorDispatcher{};
    OutputLogStore outputLogStore{};
    ConsoleService consoleService{};
    ProfilerModel profilerModel;
    profiler::State profilerState;
    profiler::Overlay overlay;
    float overlaySeconds = .25F;
    FloatingToolWindows floatingToolWindows{};
    std::optional<product_surface_detail::PendingProductFrame> pending{};
    std::uint64_t geometryGeneration = 0;
    bool resetConfirmationOpen = false;
    ProductSettings settings{};

    Impl(const FrozenPaneRegistry& paneRegistryValue, workspace::Session& workspaceSessionValue,
         ScenePaneFrameContext& paneFrameContextValue, SceneWorkspacePaneKeys paneKeysValue);

    auto SyncAssetCatalog(const ProjectAssets& assets) -> Result<void>;

    [[nodiscard]] auto CanImportAssets(const ProjectAssets& assets) const -> bool;

    [[nodiscard]] auto ProjectAssetBrowser(const DomainSession& domain)
        -> Result<AssetBrowserProjection>;

    [[nodiscard]] auto BuildPendingFrame(const ProductSurfaceDrawDesc& desc)
        -> Result<std::pair<product_surface_detail::PendingProductFrame, SceneControlsProjection>>;
};

} // namespace duct::editor
