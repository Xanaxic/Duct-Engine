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

enum class CoordinateSpace : std::uint8_t {
    World,
    Local,
};

enum class PivotMode : std::uint8_t {
    Pivot,
    Center,
};

enum class SceneContextOption : std::uint8_t {
    GridSnap,
    AngleSnap,
    VertexSnap,
    SurfaceSnap,
    LockSelection,
};

struct ContextToolbarFonts {
    ui_theme::UiFontBinding body{};
    ui_theme::UiFontBinding annotation{};
};

struct ContextToolbarStyle {
    dgui::Color background = 0;
    dgui::Color dividerBase = 0;
    dgui::Color raised = 0;
    dgui::Color raisedHover = 0;
    dgui::Color inset = 0;
    dgui::Color border = 0;
    dgui::Color text = 0;
    dgui::Color textSecondary = 0;
    dgui::Color textMuted = 0;
    dgui::Color accent = 0;
    dgui::Color surfaceSelected = 0;
};

struct SceneContextToolbarModel {
    SceneTool selectedTool = SceneTool::Select;
    CoordinateSpace coordinateSpace = CoordinateSpace::World;
    PivotMode pivotMode = PivotMode::Pivot;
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

struct SceneContextToolbarDesc {
    dgui::Rect rect{};
    SceneContextToolbarModel model{};
    ContextToolbarFonts fonts{};
    ContextToolbarStyle style{};
    ui_runtime::UiLayoutScale uiScale;
    bool interactionEnabled = true;
};

struct PageContextToolbarDesc {
    dgui::Rect rect{};
    WorkspacePage page = WorkspacePage::Materials;
    std::size_t activeMode = 0;
    std::string_view status{};
    ContextToolbarFonts fonts{};
    ContextToolbarStyle style{};
    ui_runtime::UiLayoutScale uiScale;
    bool interactionEnabled = true;
};

struct ActivateObjectModeIntent {};

struct SelectCoordinateSpaceIntent {
    CoordinateSpace space = CoordinateSpace::World;
};

struct SelectPivotModeIntent {
    PivotMode mode = PivotMode::Pivot;
};

struct SetGridSizeIntent {
    std::size_t index = 0;
};

struct SetAngleStepIntent {
    std::size_t index = 0;
};

struct ToggleSceneContextOptionIntent {
    SceneContextOption option = SceneContextOption::GridSnap;
};

struct SelectPageModeIntent {
    WorkspacePage page = WorkspacePage::Materials;
    std::size_t index = 0;
};

using ContextToolbarIntent =
    std::variant<ActivateObjectModeIntent, SelectCoordinateSpaceIntent,
                 SelectPivotModeIntent, SetGridSizeIntent, SetAngleStepIntent,
                 ToggleSceneContextOptionIntent, SelectPageModeIntent>;

struct ContextToolbarResult {
    std::vector<ContextToolbarIntent> intents;
};

[[nodiscard]] auto DrawSceneContextToolbar(dgui::Canvas& canvas,
                                                 const dgui::Context& dguiContext,
                                                 const SceneContextToolbarDesc& desc)
    -> Result<ContextToolbarResult>;

[[nodiscard]] auto DrawPageContextToolbar(dgui::Canvas& canvas,
                                                const dgui::Context& dguiContext,
                                                const PageContextToolbarDesc& desc)
    -> Result<ContextToolbarResult>;

} // namespace duct::editor
