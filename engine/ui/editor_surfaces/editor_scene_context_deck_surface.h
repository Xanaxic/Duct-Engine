#pragma once
#include "engine/ui/ui_runtime/ui_scale_environment.h"

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_canvas.h"
#include "engine/ui/dgui/dgui_controls.h"
#include "engine/ui/editor_surfaces/editor_scene_tool.h"
#include "engine/ui/editor_surfaces/editor_surface_availability.h"
#include "engine/ui/ui_theme/ui_theme_tokens.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>
#include <variant>
#include <vector>

namespace duct::editor {

enum class SceneContextDeckSection : std::uint8_t {
    ToolOptions,
    PreciseInput,
    Snapping,
    Help,
};

enum class SceneContextDeckChoice : std::uint8_t {
    SelectionScope,
    Constraint,
    InputMode,
    AngleStep,
    CreatePlacement,
    CreateOrigin,
    CreateParent,
    VolumeShape,
};

enum class SceneContextDeckOption : std::uint8_t {
    MarqueeContain,
    SelectThrough,
    IgnoreLocked,
    SurfaceAlign,
    DuplicateOnDrag,
    UniformScale,
    PreserveTransform,
    LinkAxes,
    GridSnap,
    AngleSnap,
    ScaleSnap,
    VertexSnap,
    SurfaceSnap,
    PreserveOffset,
    AutoSelectCreated,
};

enum class SceneSelectionFilter : std::uint8_t {
    Geometry,
    Prefab,
    Light,
    Camera,
    Volume,
    Empty,
};

enum class SceneCreateCategory : std::uint8_t {
    Primitive,
    Scene,
    Light,
    Utility,
    Asset,
};

enum class ScenePivotAction : std::uint8_t {
    CenterToBounds,
    CenterToSelection,
    AlignToObject,
    ResetPivot,
};

inline constexpr std::size_t kSceneContextDeckSectionCount = 4;

struct SceneSelectDeckModel {
    std::size_t selectionScope = 0;
    bool marqueeContain = false;
    bool selectThrough = false;
    bool ignoreLocked = true;
    std::array<bool, 6> selectionFilters{true, true, true, true, true, true};
};

struct SceneTransformDeckModel {
    SceneTool tool = SceneTool::Move;
    std::size_t constraint = 3;
    std::size_t inputMode = 0;
    std::size_t angleStep = 3;
    bool surfaceAlign = false;
    bool duplicateOnDrag = true;
    bool uniformScale = false;
    bool preserveTransform = true;
    bool linkAxes = true;
    bool gridSnap = true;
    bool angleSnap = true;
    bool scaleSnap = true;
    bool vertexSnap = false;
    bool surfaceSnap = false;
    bool preserveOffset = true;
    bool resetEnabled = false;
};

struct SceneCreateCapabilities {
    std::array<SurfaceAvailability, 5> categories{};
    std::array<SurfaceAvailability, 4> types{};
    SurfaceAvailability placement{};
    SurfaceAvailability origin{};
    SurfaceAvailability parent{};
    SurfaceAvailability surfaceAlign{};
    SurfaceAvailability autoSelectCreated{};
    SurfaceAvailability gridSnap{};
    SurfaceAvailability vertexSnap{};
    SurfaceAvailability surfaceSnap{};
};

[[nodiscard]] inline auto MakeProductSceneCreateCapabilities() -> SceneCreateCapabilities {
    constexpr SurfaceAvailability kUnavailableCategory{
        .state = SurfaceAvailabilityState::Unavailable,
        .reason = "Create category is not available",
    };
    constexpr SurfaceAvailability kUnavailableType{
        .state = SurfaceAvailabilityState::Unavailable,
        .reason = "Create type is not available",
    };
    constexpr SurfaceAvailability kUnavailablePlacement{
        .state = SurfaceAvailabilityState::Unavailable,
        .reason = "Create placement mode is locked to click",
    };
    constexpr SurfaceAvailability kUnavailableOrigin{
        .state = SurfaceAvailabilityState::Unavailable,
        .reason = "Create origin is locked to center",
    };
    constexpr SurfaceAvailability kUnavailableParent{
        .state = SurfaceAvailabilityState::Unavailable,
        .reason = "Create parent is locked to the scene root",
    };
    constexpr SurfaceAvailability kUnavailableSnap{
        .state = SurfaceAvailabilityState::Unavailable,
        .reason = "Create snap is not available",
    };
    constexpr SurfaceAvailability kUnavailableAlign{
        .state = SurfaceAvailabilityState::Unavailable,
        .reason = "Create surface align is not available",
    };
    constexpr SurfaceAvailability kLockedAutoSelect{
        .state = SurfaceAvailabilityState::Unavailable,
        .reason = "Created entities are always selected",
    };
    SceneCreateCapabilities capabilities{};
    capabilities.categories = {SurfaceAvailability{}, kUnavailableCategory, kUnavailableCategory,
                               kUnavailableCategory, kUnavailableCategory};
    capabilities.types = {SurfaceAvailability{}, kUnavailableType, kUnavailableType,
                          kUnavailableType};
    capabilities.placement = kUnavailablePlacement;
    capabilities.origin = kUnavailableOrigin;
    capabilities.parent = kUnavailableParent;
    capabilities.surfaceAlign = kUnavailableAlign;
    capabilities.autoSelectCreated = kLockedAutoSelect;
    capabilities.gridSnap = kUnavailableSnap;
    capabilities.vertexSnap = kUnavailableSnap;
    capabilities.surfaceSnap = kUnavailableSnap;
    return capabilities;
}

struct SceneCreateDeckModel {
    SceneCreateCategory category = SceneCreateCategory::Primitive;
    std::size_t type = 0;
    std::size_t placement = 0;
    std::size_t origin = 0;
    std::size_t parent = 0;
    std::size_t volumeShape = 0;
    bool surfaceAlign = false;
    bool autoSelectCreated = true;
    bool gridSnap = true;
    bool vertexSnap = false;
    bool surfaceSnap = false;
    SceneCreateCapabilities capabilities{};
};

using SceneContextDeckContent =
    std::variant<SceneSelectDeckModel, SceneTransformDeckModel, SceneCreateDeckModel>;

struct SceneContextDeckModel {
    SceneContextDeckContent content = SceneSelectDeckModel{};
    std::array<bool, kSceneContextDeckSectionCount> sections{true, true, true, true};
    float scrollOffset = 0.0F;
};

struct SceneContextDeckFonts {
    ui_theme::FontBinding panelTitle{};
    ui_theme::FontBinding sectionTitle{};
    ui_theme::FontBinding body{};
    ui_theme::FontBinding annotation{};
};

struct SceneContextDeckStyle {
    dgui::Color panel = 0;
    dgui::Color header = 0;
    dgui::Color headerShadow = 0;
    dgui::Color raised = 0;
    dgui::Color raisedHover = 0;
    dgui::Color surfaceSelected = 0;
    dgui::Color control = 0;
    dgui::Color controlHover = 0;
    dgui::Color inset = 0;
    dgui::Color border = 0;
    dgui::Color borderStrong = 0;
    dgui::Color accent = 0;
    dgui::Color accentHigh = 0;
    dgui::Color accentBorder = 0;
    std::array<dgui::Color, 3> axisText{};
    dgui::Color text = 0;
    dgui::Color textSecondary = 0;
    dgui::Color textMuted = 0;
    dgui::Color textOnAccent = 0;
};

struct SceneContextDeckDesc {
    dgui::Rect rect{};
    float headerHeight = 0.0F;
    std::string_view title{};
    std::string_view shortcut{};
    SceneContextDeckModel model{};
    SceneContextDeckFonts fonts{};
    SceneContextDeckStyle style{};
    dgui::InputState input{};
    ui_runtime::LayoutScale uiScale;
    // Deck chrome covers the collapse control, section expansion, and deck scrolling. These are
    // view state owned by the product session and stay operable even when the projected tool
    // backend does not yet own the deck's content controls. interactionEnabled only gates
    // content controls (choices, options, filters, Create type/category, pivot actions).
    // Reset commands have a product backend while other transform options remain reserved.
    // Product-wide interaction freezes must disable all three flags.
    bool chromeInteractionEnabled = true;
    bool interactionEnabled = true;
    bool resetInteractionEnabled = true;
};

struct CollapseSceneContextDeckIntent {};

struct ToggleSceneContextDeckSectionIntent {
    SceneContextDeckSection section = SceneContextDeckSection::ToolOptions;
};

struct SetSceneContextDeckScrollIntent {
    float offset = 0.0F;
};

struct SelectSceneContextDeckChoiceIntent {
    SceneContextDeckChoice choice = SceneContextDeckChoice::SelectionScope;
    std::string stableOptionId;
};

struct SetSceneContextDeckOptionIntent {
    SceneContextDeckOption option = SceneContextDeckOption::GridSnap;
    bool enabled = false;
};

struct SetSceneSelectionFilterIntent {
    SceneSelectionFilter filter = SceneSelectionFilter::Geometry;
    bool enabled = false;
};

struct SelectSceneCreateCategoryIntent {
    SceneCreateCategory category = SceneCreateCategory::Primitive;
};

struct SelectSceneCreateTypeIntent {
    std::size_t type = 0;
};

struct ExecuteSceneResetIntent {
    std::size_t component = 0;
};

struct ExecuteScenePivotActionIntent {
    ScenePivotAction action = ScenePivotAction::CenterToBounds;
};

using SceneContextDeckIntent =
    std::variant<CollapseSceneContextDeckIntent, ToggleSceneContextDeckSectionIntent,
                 SetSceneContextDeckScrollIntent, SelectSceneContextDeckChoiceIntent,
                 SetSceneContextDeckOptionIntent, SetSceneSelectionFilterIntent,
                 SelectSceneCreateCategoryIntent, SelectSceneCreateTypeIntent,
                 ExecuteScenePivotActionIntent, ExecuteSceneResetIntent>;

struct SceneContextDeckResult {
    std::vector<SceneContextDeckIntent> intents;
};

[[nodiscard]] auto
MakeDefaultSceneContextDeckModels(SceneCreateCapabilities createCapabilities = {})
    -> std::array<SceneContextDeckModel, kSceneToolCount>;

[[nodiscard]] auto SceneContextDeckTool(const SceneContextDeckModel& model) -> Result<SceneTool>;
[[nodiscard]] auto ValidateSceneContextDeckModel(const SceneContextDeckModel& model)
    -> Result<void>;
[[nodiscard]] auto DrawSceneContextDeck(dgui::Canvas& canvas, const dgui::Context& dguiContext,
                                        const SceneContextDeckDesc& desc)
    -> Result<SceneContextDeckResult>;

} // namespace duct::editor
