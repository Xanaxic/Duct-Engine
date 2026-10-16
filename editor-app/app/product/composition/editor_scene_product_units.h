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
#include "engine/ui/editor_surfaces/editor_profiler_surface.h"
#include "engine/ui/editor_surfaces/editor_scene_hierarchy_surface.h"
#include "engine/ui/editor_surfaces/editor_scene_viewport_pane_surface.h"
#include "engine/ui/editor_surfaces/editor_toolbox_surface.h"

#include <optional>
#include <vector>

namespace duct::editor {

struct SceneProductUnitsStyle {
    ToolboxStyle toolbox{};
    scene_viewport::Style viewport{};
    hierarchy::Style hierarchy{};
    inspector::Style inspector{};
    asset_browser::Style assetBrowser{};
    WorkTrayStyle workTray{};
};

struct SceneProductUnitsDesc {
    app::EngineContext* engine = nullptr;
    DomainSession* domain = nullptr;
    dgui::Frame* frame = nullptr;
    const ProductTypography* typography = nullptr;
    const workspace::Geometry* geometry = nullptr;
    SceneProjection* scene = nullptr;
    SceneControlsProjection controls{};
    SceneProductUnitsStyle style{};
    dgui::InputState input{};
    float toolRailScrollOffset = 0.0F;
    float frameDeltaSeconds = 0.0F;
    ui_runtime::LayoutScale uiScale;
    const profiler::Overlay* statsOverlay = nullptr;
    bool interactionEnabled = true;
    bool viewportFocused = false;
    std::optional<dgui::Vec2> viewportContextMenuAt{};
};

struct SceneProductUnitsResult {
    std::vector<ToolboxIntent> toolboxIntents{};
    std::vector<scene_viewport::Intent> viewportIntents{};
    float nextToolRailScrollOffset = 0.0F;
    // Deck owner drawn this frame; nullopt when the deck was closed or not materialized.
    std::optional<SceneTool> contextDeckTool{std::nullopt};
    std::optional<dgui::Vec2> viewportContextMenuAt{};
    std::optional<math::float3> viewportPastePosition{};
};

[[nodiscard]] auto ComposeSceneViewport(const SceneProductUnitsDesc& desc, dgui::Rect rect,
                                        SceneProductUnitsResult& result) -> Result<void>;

[[nodiscard]] auto ComposeSceneProductUnits(const SceneProductUnitsDesc& desc)
    -> Result<SceneProductUnitsResult>;

[[nodiscard]] auto BuildSceneProductUnitsStyle(const ProductPalette& palette)
    -> SceneProductUnitsStyle;

} // namespace duct::editor
