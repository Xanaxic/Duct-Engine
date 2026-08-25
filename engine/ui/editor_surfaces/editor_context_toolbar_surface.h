#pragma once
#include "engine/ui/ui_runtime/ui_scale_environment.h"

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_canvas.h"
#include "engine/ui/editor_surfaces/editor_scene_tool.h"
#include "engine/ui/editor_surfaces/editor_workspace_page.h"
#include "engine/ui/ui_theme/ui_theme_tokens.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>
#include <variant>
#include <vector>

namespace duct::editor {

enum class EditorCoordinateSpace : std::uint8_t {
    World,
    Local,
};

enum class EditorPivotMode : std::uint8_t {
    Pivot,
    Center,
};

enum class EditorSceneContextOption : std::uint8_t {
    GridSnap,
    AngleSnap,
    VertexSnap,
    SurfaceSnap,
    LockSelection,
};

struct EditorContextToolbarFonts {
    ui_theme::UiFontBinding body{};
    ui_theme::UiFontBinding annotation{};
};

struct EditorContextToolbarStyle {
    dgui::DguiColor background = 0;
    dgui::DguiColor dividerBase = 0;
    dgui::DguiColor raised = 0;
    dgui::DguiColor raisedHover = 0;
    dgui::DguiColor inset = 0;
    dgui::DguiColor border = 0;
    dgui::DguiColor text = 0;
    dgui::DguiColor textSecondary = 0;
    dgui::DguiColor textMuted = 0;
    dgui::DguiColor accent = 0;
    dgui::DguiColor surfaceSelected = 0;
};

struct EditorSceneContextToolbarModel {
    EditorSceneTool selectedTool = EditorSceneTool::Select;
    EditorCoordinateSpace coordinateSpace = EditorCoordinateSpace::World;
    EditorPivotMode pivotMode = EditorPivotMode::Pivot;
    std::size_t gridSizeIndex = 1;
    std::size_t angleStepIndex = 3;
    bool objectModeActive = true;
    bool gridSnap = true;
    bool angleSnap = true;
    bool vertexSnap = false;
    bool surfaceSnap = false;
    bool lockSelection = false;
    bool objectModeEnabled = true;
    bool coordinateSpaceEnabled = true;
    bool pivotModeEnabled = true;
    bool gridSizeEnabled = true;
    bool angleStepEnabled = true;
    std::array<bool, 5> optionEnabled{true, true, true, true, true};
};

struct EditorSceneContextToolbarDesc {
    dgui::DguiRect rect{};
    EditorSceneContextToolbarModel model{};
    EditorContextToolbarFonts fonts{};
    EditorContextToolbarStyle style{};
    ui_runtime::UiLayoutScale uiScale;
    bool interactionEnabled = true;
};

struct EditorPageContextToolbarDesc {
    dgui::DguiRect rect{};
    EditorWorkspacePage page = EditorWorkspacePage::Materials;
    std::size_t activeMode = 0;
    std::string_view status{};
    EditorContextToolbarFonts fonts{};
    EditorContextToolbarStyle style{};
    ui_runtime::UiLayoutScale uiScale;
    bool interactionEnabled = true;
};

struct EditorActivateObjectModeIntent {};

struct EditorSelectCoordinateSpaceIntent {
    EditorCoordinateSpace space = EditorCoordinateSpace::World;
};

struct EditorSelectPivotModeIntent {
    EditorPivotMode mode = EditorPivotMode::Pivot;
};

struct EditorSetGridSizeIntent {
    std::size_t index = 0;
};

struct EditorSetAngleStepIntent {
    std::size_t index = 0;
};

struct EditorToggleSceneContextOptionIntent {
    EditorSceneContextOption option = EditorSceneContextOption::GridSnap;
};

struct EditorSelectPageModeIntent {
    EditorWorkspacePage page = EditorWorkspacePage::Materials;
    std::size_t index = 0;
};

using EditorContextToolbarIntent =
    std::variant<EditorActivateObjectModeIntent, EditorSelectCoordinateSpaceIntent,
                 EditorSelectPivotModeIntent, EditorSetGridSizeIntent, EditorSetAngleStepIntent,
                 EditorToggleSceneContextOptionIntent, EditorSelectPageModeIntent>;

struct EditorContextToolbarResult {
    std::vector<EditorContextToolbarIntent> intents;
};

[[nodiscard]] auto DrawEditorSceneContextToolbar(dgui::DguiCanvas& canvas,
                                                 const dgui::DguiContext& dguiContext,
                                                 const EditorSceneContextToolbarDesc& desc)
    -> Result<EditorContextToolbarResult>;

[[nodiscard]] auto DrawEditorPageContextToolbar(dgui::DguiCanvas& canvas,
                                                const dgui::DguiContext& dguiContext,
                                                const EditorPageContextToolbarDesc& desc)
    -> Result<EditorContextToolbarResult>;

} // namespace duct::editor
