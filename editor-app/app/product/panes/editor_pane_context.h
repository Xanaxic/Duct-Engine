#pragma once

#include "engine/ui/editor_surfaces/editor_asset_browser_surface.h"
#include "engine/ui/editor_surfaces/editor_console_surface.h"
#include "engine/ui/editor_surfaces/editor_inspector_surface.h"
#include "engine/ui/editor_surfaces/editor_output_log_surface.h"
#include "engine/ui/editor_surfaces/editor_scene_hierarchy_surface.h"
#include "engine/ui/editor_surfaces/editor_surface_availability.h"

#include <string_view>
#include <vector>

namespace duct::dgui {
class DguiCanvas;
class DguiFrame;
struct DguiInputState;
struct DguiRect;
} // namespace duct::dgui

namespace duct::editor {

class EditorAssetBrowserProjection;
class EditorAssetBrowserVisualReview;
class EditorConsoleVisualReview;
class EditorHierarchyProjection;
class EditorInspectorProjection;
class EditorOutputLogProjection;
class EditorSceneVisualReview;
struct EditorAssetBrowserProductState;
struct EditorProductTypography;
struct EditorSceneWorkspaceComposerStyle;

struct EditorPaneAvailabilityContext {
    bool assetBrowserReady = false;
    std::string_view assetBrowserUnavailableReason{};
    bool outputLogReady = false;
    std::string_view outputLogUnavailableReason{};
    bool consoleVisualReviewActive = false;
    bool assetBrowserVisualReviewActive = false;
};

struct EditorPaneDrawContext {
    dgui::DguiCanvas* canvas = nullptr;
    const dgui::DguiRect* contentRect = nullptr;
    dgui::DguiFrame* frame = nullptr;
    const EditorProductTypography* typography = nullptr;
    const EditorSceneWorkspaceComposerStyle* style = nullptr;
    const dgui::DguiInputState* input = nullptr;
    EditorSurfaceAvailability availability{};
    float uiScale = 1.0F;
    bool interactionEnabled = true;

    EditorHierarchyProjection* hierarchy = nullptr;
    EditorInspectorProjection* inspector = nullptr;
    EditorAssetBrowserProjection* assetBrowser = nullptr;
    EditorOutputLogProjection* outputLog = nullptr;
    EditorConsoleVisualReview* console = nullptr;
    EditorSceneVisualReview* sceneVisualReview = nullptr;
    EditorAssetBrowserVisualReview* assetBrowserVisualReview = nullptr;
    EditorAssetBrowserProductState* assetBrowserState = nullptr;

    std::vector<EditorSceneHierarchyIntent>* hierarchyIntents = nullptr;
    std::vector<EditorInspectorIntent>* inspectorIntents = nullptr;
    std::vector<EditorAssetBrowserIntent>* assetBrowserIntents = nullptr;
    std::vector<EditorOutputLogIntent>* outputLogIntents = nullptr;
    std::vector<EditorConsoleIntent>* consoleIntents = nullptr;
};

} // namespace duct::editor
