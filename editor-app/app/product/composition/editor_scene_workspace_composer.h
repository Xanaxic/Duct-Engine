#pragma once

#include "editor-app/app/product/development/editor_asset_browser_visual_review.h"
#include "editor-app/app/product/development/editor_console_visual_review.h"
#include "editor-app/app/product/development/editor_scene_visual_review.h"
#include "editor-app/app/product/editor_domain_session.h"
#include "editor-app/app/product/editor_product_frame_snapshot.h"
#include "editor-app/app/product/editor_product_style_sheet.h"
#include "editor-app/app/product/projection/editor_asset_browser_projector.h"
#include "editor-app/app/product/projection/editor_hierarchy_projector.h"
#include "editor-app/app/product/projection/editor_inspector_projector.h"
#include "editor-app/app/product/projection/editor_output_log_projector.h"
#include "editor-app/app/product/projection/editor_scene_controls_projector.h"
#include "editor-app/app/product/projection/editor_scene_projector.h"
#include "editor-app/app/workspace/editor_scene_workspace_docking.h"
#include "editor-app/app/workspace/editor_workspace_shell_layout.h"
#include "engine/application/engine_context.h"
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

struct EditorSceneWorkspaceComposerStyle {
    EditorToolboxStyle toolbox{};
    EditorSceneViewportStyle viewport{};
    EditorSceneHierarchyStyle hierarchy{};
    EditorInspectorStyle inspector{};
    EditorAssetBrowserStyle assetBrowser{};
    EditorWorkTrayStyle workTray{};
    dgui::DguiColor unavailableBackground = 0;
    dgui::DguiColor unavailableTitle = 0;
    dgui::DguiColor unavailableReason = 0;
    dgui::DguiColor accessoryHover = 0;
    dgui::DguiColor accessoryText = 0;
    dgui::DguiColor accessoryTextMuted = 0;
    dgui::DguiColor splitterHover = 0;
    dgui::DguiColor splitterActive = 0;
};

struct EditorSceneWorkspaceCompositionDesc {
    app::EngineContext* engine = nullptr;
    EditorDomainSession* domain = nullptr;
    dgui::DguiFrame* frame = nullptr;
    EditorProductFrameView productFrame{};
    const EditorProductResolvedStyle* resolvedStyle = nullptr;
    const EditorProductTypography* typography = nullptr;
    const FrozenEditorPaneRegistry* paneRegistry = nullptr;
    EditorSceneWorkspaceDocking* docking = nullptr;
    EditorSceneProjection* scene = nullptr;
    EditorHierarchyProjection* hierarchy = nullptr;
    EditorInspectorProjection* inspector = nullptr;
    EditorAssetBrowserProjection* assetBrowser = nullptr;
    EditorOutputLogProjection* outputLog = nullptr;
    EditorConsoleVisualReview* console = nullptr;
    EditorSceneVisualReview* sceneVisualReview = nullptr;
    EditorAssetBrowserVisualReview* assetBrowserVisualReview = nullptr;
    EditorAssetBrowserProductState* assetBrowserState = nullptr;
    EditorSceneControlsProjection controls{};
    EditorSceneWorkspaceComposerStyle style{};
    dgui::DguiRect workspaceRect{};
    dgui::DguiInputState input{};
    EditorWorkspaceShellInteractionState shellInteraction{};
    float toolRailScrollOffset = 0.0F;
    float uiScale = 1.0F;
    bool interactionEnabled = true;
};

struct EditorObservedRegionTopology {
    EditorDockRegion region = EditorDockRegion::Documents;
    dgui::DguiDockTopologySnapshot topology{};
};

struct EditorSceneWorkspaceCompositionResult {
    std::vector<EditorToolboxIntent> toolboxIntents{};
    std::vector<EditorSceneViewportIntent> viewportIntents{};
    std::vector<EditorSceneHierarchyIntent> hierarchyIntents{};
    std::vector<EditorInspectorIntent> inspectorIntents{};
    std::vector<EditorAssetBrowserIntent> assetBrowserIntents{};
    std::vector<EditorOutputLogIntent> outputLogIntents{};
    std::vector<EditorConsoleIntent> consoleIntents{};
    std::vector<EditorObservedRegionTopology> observedTopologies{};
    std::vector<EditorDockRegionMaterialization> materializedRegions{};
    std::optional<EditorPaneInstanceId> closeRequested{};
    std::optional<EditorPaneFocusObservation> focusObservation{};
    EditorWorkspaceShellState shellState{};
    EditorWorkspaceShellInteractionState shellInteraction{};
    float nextToolRailScrollOffset = 0.0F;
};

[[nodiscard]] auto ComposeEditorSceneWorkspace(const EditorSceneWorkspaceCompositionDesc& desc)
    -> Result<EditorSceneWorkspaceCompositionResult>;

} // namespace duct::editor
