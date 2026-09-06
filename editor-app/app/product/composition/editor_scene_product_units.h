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

struct EditorSceneProductUnitsStyle {
    EditorToolboxStyle toolbox{};
    EditorSceneViewportStyle viewport{};
    EditorSceneHierarchyStyle hierarchy{};
    EditorInspectorStyle inspector{};
    EditorAssetBrowserStyle assetBrowser{};
    EditorWorkTrayStyle workTray{};
};

struct EditorSceneProductUnitsDesc {
    app::EngineContext* engine = nullptr;
    EditorDomainSession* domain = nullptr;
    dgui::DguiFrame* frame = nullptr;
    const EditorProductTypography* typography = nullptr;
    const EditorWorkspaceGeometry* geometry = nullptr;
    EditorSceneProjection* scene = nullptr;
    EditorSceneControlsProjection controls{};
    EditorSceneProductUnitsStyle style{};
    dgui::DguiInputState input{};
    float toolRailScrollOffset = 0.0F;
    float frameDeltaSeconds = 0.0F;
    ui_runtime::UiLayoutScale uiScale;
    bool interactionEnabled = true;
};

struct EditorSceneProductUnitsResult {
    std::vector<EditorToolboxIntent> toolboxIntents{};
    std::vector<EditorSceneViewportIntent> viewportIntents{};
    float nextToolRailScrollOffset = 0.0F;
    // Deck owner drawn this frame; nullopt when the deck was closed or not materialized.
    std::optional<EditorSceneTool> contextDeckTool{std::nullopt};
};

[[nodiscard]] auto ComposeEditorSceneProductUnits(const EditorSceneProductUnitsDesc& desc)
    -> Result<EditorSceneProductUnitsResult>;

} // namespace duct::editor
