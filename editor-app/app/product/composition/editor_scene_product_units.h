#pragma once
#include "engine/ui/ui_runtime/ui_scale_environment.h"

#include "editor-app/app/product/editor_domain_session.h"
#include "editor-app/app/product/editor_product_style_sheet.h"
#include "editor-app/app/product/projection/editor_scene_controls_projector.h"
#include "editor-app/app/product/projection/editor_scene_projector.h"
#include "editor-app/app/workspace/editor_workspace_geometry.h"
#include "engine/application/engine_context.h"
#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_frame.h"
#include "engine/ui/editor_surfaces/editor_asset_browser_surface.h"
#include "engine/ui/editor_surfaces/editor_console_surface.h"
#include "engine/ui/editor_surfaces/editor_inspector_surface.h"
#include "engine/ui/editor_surfaces/editor_output_log_surface.h"
#include "engine/ui/editor_surfaces/editor_scene_hierarchy_surface.h"
#include "engine/ui/editor_surfaces/editor_scene_viewport_pane_surface.h"
#include "engine/ui/editor_surfaces/editor_toolbox_surface.h"

#include <optional>
#include <vector>

namespace duct::editor {

struct SceneProductUnitsStyle {
    ToolboxStyle toolbox{};
    SceneViewportStyle viewport{};
    SceneHierarchyStyle hierarchy{};
    InspectorStyle inspector{};
    AssetBrowserStyle assetBrowser{};
    WorkTrayStyle workTray{};
};

struct SceneProductUnitsDesc {
    app::EngineContext* engine = nullptr;
    DomainSession* domain = nullptr;
    dgui::Frame* frame = nullptr;
    const ProductTypography* typography = nullptr;
    const WorkspaceGeometry* geometry = nullptr;
    SceneProjection* scene = nullptr;
    SceneControlsProjection controls{};
    SceneProductUnitsStyle style{};
    dgui::InputState input{};
    float toolRailScrollOffset = 0.0F;
    float frameDeltaSeconds = 0.0F;
    ui_runtime::UiLayoutScale uiScale;
    bool interactionEnabled = true;
};

struct SceneProductUnitsResult {
    std::vector<ToolboxIntent> toolboxIntents{};
    std::vector<SceneViewportIntent> viewportIntents{};
    float nextToolRailScrollOffset = 0.0F;
    // Deck owner drawn this frame; nullopt when the deck was closed or not materialized.
    std::optional<SceneTool> contextDeckTool{std::nullopt};
};

[[nodiscard]] auto ComposeSceneProductUnits(const SceneProductUnitsDesc& desc)
    -> Result<SceneProductUnitsResult>;

} // namespace duct::editor
