#pragma once
#include "engine/ui/ui_runtime/ui_scale_environment.h"

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_canvas.h"
#include "engine/ui/editor_surfaces/editor_scene_tool.h"
#include "engine/ui/editor_surfaces/editor_workspace_page.h"
#include "engine/ui/editor_widgets/duct_compact_divider.h"
#include "engine/ui/editor_widgets/duct_select.h"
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

enum class PivotPoint : std::uint8_t {
    Median,
    Active,
    Individual,
};

enum class SceneContextOption : std::uint8_t {
    GridSnap,
    AngleSnap,
    VertexSnap,
    SurfaceSnap,
    LockSelection,
};

struct SceneSnapStepOption {
    editor_widgets::SelectOptionDesc choice;
    float step;
};

// Scene distances are in meters; rotation snap steps are in degrees.
inline constexpr std::array<SceneSnapStepOption, 4> kSceneGridSizeOptions{{
    {{{.value = "8-centimeters"}, "8 cm"}, 0.08F},
    {{{.value = "16-centimeters"}, "16 cm"}, 0.16F},
    {{{.value = "32-centimeters"}, "32 cm"}, 0.32F},
    {{{.value = "64-centimeters"}, "64 cm"}, 0.64F},
}};
inline constexpr std::array<SceneSnapStepOption, 7> kSceneAngleStepOptions{{
    {{{.value = "1-degree"}, "1°"}, 1.0F},
    {{{.value = "5-degrees"}, "5°"}, 5.0F},
    {{{.value = "10-degrees"}, "10°"}, 10.0F},
    {{{.value = "15-degrees"}, "15°"}, 15.0F},
    {{{.value = "30-degrees"}, "30°"}, 30.0F},
    {{{.value = "45-degrees"}, "45°"}, 45.0F},
    {{{.value = "90-degrees"}, "90°"}, 90.0F},
}};

struct ContextToolbarFonts {
    ui_theme::FontBinding body{};
    ui_theme::FontBinding annotation{};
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
    PivotPoint pivotPoint = PivotPoint::Median;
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
    bool pivotPointEnabled = true;
    bool gridSizeEnabled = true;
    bool angleStepEnabled = true;
    std::array<bool, 5> optionEnabled{true, true, true, true, true};
};

struct SceneContextToolbarDesc {
    dgui::Rect rect{};
    SceneContextToolbarModel model{};
    ContextToolbarFonts fonts{};
    ContextToolbarStyle style{};
    // Borrowed foreground canvas from the same frame; the host owns tooltip layering.
    dgui::Canvas* tooltipCanvas = nullptr;
    ui_runtime::LayoutScale uiScale;
    bool interactionEnabled = true;
};

struct PageContextToolbarDesc {
    dgui::Rect rect{};
    WorkspacePage page = WorkspacePage::Materials;
    std::size_t activeMode = 0;
    std::string_view status{};
    ContextToolbarFonts fonts{};
    ContextToolbarStyle style{};
    ui_runtime::LayoutScale uiScale;
    bool interactionEnabled = true;
};

struct ActivateObjectModeIntent {};

struct SelectCoordinateSpaceIntent {
    CoordinateSpace space = CoordinateSpace::World;
};

struct SelectPivotPointIntent {
    PivotPoint point = PivotPoint::Median;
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
    std::variant<ActivateObjectModeIntent, SelectCoordinateSpaceIntent, SelectPivotPointIntent,
                 SetGridSizeIntent, SetAngleStepIntent, ToggleSceneContextOptionIntent,
                 SelectPageModeIntent>;

struct ContextToolbarResult {
    std::vector<ContextToolbarIntent> intents;
    dgui::Rect quickPropertiesRect{};
    editor_widgets::CompactDividerDesc quickPropertiesDivider{};
};

[[nodiscard]] auto DrawSceneContextToolbar(dgui::Canvas& canvas, const dgui::Context& dguiContext,
                                           const SceneContextToolbarDesc& desc)
    -> Result<ContextToolbarResult>;

[[nodiscard]] auto DrawPageContextToolbar(dgui::Canvas& canvas, const dgui::Context& dguiContext,
                                          const PageContextToolbarDesc& desc)
    -> Result<ContextToolbarResult>;

} // namespace duct::editor
