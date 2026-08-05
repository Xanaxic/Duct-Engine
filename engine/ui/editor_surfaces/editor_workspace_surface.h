#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_canvas.h"
#include "engine/ui/dgui/dgui_context.h"
#include "engine/ui/editor_surfaces/editor_animation_workspace_surface.h"
#include "engine/ui/editor_surfaces/editor_material_workspace_surface.h"
#include "engine/ui/editor_surfaces/editor_profiler_workspace_surface.h"
#include "engine/ui/editor_surfaces/editor_scene_workspace_surface.h"
#include "engine/ui/editor_surfaces/editor_status_bar_surface.h"
#include "engine/ui/editor_surfaces/editor_work_tray_region_surface.h"
#include "engine/ui/editor_surfaces/editor_workspace_layout.h"
#include "engine/ui/editor_surfaces/editor_workspace_shell_surface.h"

#include <variant>
#include <vector>

namespace duct::editor {

struct EditorWorkspaceScenePage {
    EditorSceneWorkspaceModel model{};
    EditorSceneWorkspaceFonts fonts{};
    EditorSceneWorkspaceStyle style{};
};

struct EditorWorkspaceMaterialPage {
    EditorMaterialWorkspaceModel model{};
    EditorMaterialWorkspaceFonts fonts{};
    EditorMaterialWorkspaceStyle style{};
};

struct EditorWorkspaceAnimationPage {
    EditorAnimationWorkspaceModel model{};
    EditorAnimationWorkspaceFonts fonts{};
    EditorAnimationWorkspaceStyle style{};
};

struct EditorWorkspaceProfilerPage {
    EditorProfilerWorkspaceModel model{};
    EditorProfilerWorkspaceFonts fonts{};
    EditorProfilerWorkspaceStyle style{};
};

// The active product route is represented by the content itself. A separate page enum plus four
// optional payloads would permit mismatched or missing page state.
using EditorWorkspacePageContent =
    std::variant<EditorWorkspaceScenePage, EditorWorkspaceMaterialPage,
                 EditorWorkspaceAnimationPage, EditorWorkspaceProfilerPage>;

struct EditorWorkspaceWorkTrayContent {
    EditorWorkTrayRegionModel model{};
    EditorWorkTrayFonts fonts{};
    EditorWorkTrayRegionStyle style{};
};

struct EditorWorkspaceStatusBarContent {
    EditorStatusBarModel model{};
    EditorStatusBarFonts fonts{};
    EditorStatusBarStyle style{};
};

struct EditorWorkspaceSurfaceMetrics {
    float viewportCellGap = 0.0F;
    float sceneRightStackRounding = 0.0F;
};

struct EditorWorkspaceSurfaceDesc {
    // Authored once in logical UI units. The root resolves state-dependent geometry and projects
    // every child surface to output coordinates from this one source.
    EditorWorkspaceLayout layout{};
    EditorWorkspacePageContent page{};
    EditorWorkspaceWorkTrayContent workTray{};
    EditorWorkspaceStatusBarContent statusBar{};
    EditorWorkspaceShellStyle shellStyle{};
    EditorWorkspaceSurfaceMetrics metrics{};
    dgui::DguiInputState input{};
    float uiScale = 1.0F;
    bool interactionEnabled = true;
};

using EditorWorkspaceSurfaceIntent =
    std::variant<EditorSceneWorkspaceIntent, EditorMaterialWorkspaceIntent,
                 EditorAnimationWorkspaceIntent, EditorProfilerWorkspaceIntent,
                 EditorWorkTrayRegionIntent>;

struct EditorWorkspaceSurfaceResult {
    std::vector<EditorWorkspaceSurfaceIntent> intents;
};

[[nodiscard]] auto EditorWorkspacePageOf(const EditorWorkspacePageContent& content) noexcept
    -> EditorWorkspacePage;
[[nodiscard]] auto ValidateEditorWorkspaceSurface(const EditorWorkspaceSurfaceDesc& desc)
    -> Result<void>;
[[nodiscard]] auto DrawEditorWorkspaceSurface(dgui::DguiCanvas& canvas,
                                              dgui::DguiCanvas& foregroundCanvas,
                                              const dgui::DguiContext& dguiContext,
                                              const EditorWorkspaceSurfaceDesc& desc)
    -> Result<EditorWorkspaceSurfaceResult>;

} // namespace duct::editor
