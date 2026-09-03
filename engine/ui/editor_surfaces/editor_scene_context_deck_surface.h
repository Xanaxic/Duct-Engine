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

enum class EditorSceneContextDeckSection : std::uint8_t {
    ToolOptions,
    PreciseInput,
    Snapping,
    Help,
};

enum class EditorSceneContextDeckChoice : std::uint8_t {
    SelectionScope,
    Constraint,
    InputMode,
    AngleStep,
    CreatePlacement,
    CreateOrigin,
    CreateParent,
    VolumeShape,
};

enum class EditorSceneContextDeckOption : std::uint8_t {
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

enum class EditorSceneSelectionFilter : std::uint8_t {
    Geometry,
    Prefab,
    Light,
    Camera,
    Volume,
    Empty,
};

enum class EditorSceneCreateCategory : std::uint8_t {
    Primitive,
    Scene,
    Light,
    Utility,
    Asset,
};

enum class EditorScenePivotAction : std::uint8_t {
    CenterToBounds,
    CenterToSelection,
    AlignToObject,
    ResetPivot,
};

inline constexpr std::size_t kEditorSceneContextDeckSectionCount = 4;

struct EditorSceneSelectDeckModel {
    std::size_t selectionScope = 0;
    bool marqueeContain = false;
    bool selectThrough = false;
    bool ignoreLocked = true;
    std::array<bool, 6> selectionFilters{true, true, true, true, true, true};
};

struct EditorSceneTransformDeckModel {
    EditorSceneTool tool = EditorSceneTool::Move;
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
};

struct EditorSceneCreateCapabilities {
    std::array<EditorSurfaceAvailability, 5> categories{};
    std::array<EditorSurfaceAvailability, 4> types{};
    EditorSurfaceAvailability placement{};
    EditorSurfaceAvailability origin{};
    EditorSurfaceAvailability parent{};
    EditorSurfaceAvailability surfaceAlign{};
    EditorSurfaceAvailability autoSelectCreated{};
    EditorSurfaceAvailability gridSnap{};
    EditorSurfaceAvailability vertexSnap{};
    EditorSurfaceAvailability surfaceSnap{};
};

[[nodiscard]] inline auto MakeProductEditorSceneCreateCapabilities()
    -> EditorSceneCreateCapabilities {
    constexpr EditorSurfaceAvailability kUnavailableCategory{
        .state = EditorSurfaceAvailabilityState::Unavailable,
        .reason = "Create category is not available",
    };
    constexpr EditorSurfaceAvailability kUnavailableType{
        .state = EditorSurfaceAvailabilityState::Unavailable,
        .reason = "Create type is not available",
    };
    constexpr EditorSurfaceAvailability kUnavailablePlacement{
        .state = EditorSurfaceAvailabilityState::Unavailable,
        .reason = "Create placement mode is locked to click",
    };
    constexpr EditorSurfaceAvailability kUnavailableOrigin{
        .state = EditorSurfaceAvailabilityState::Unavailable,
        .reason = "Create origin is locked to center",
    };
    constexpr EditorSurfaceAvailability kUnavailableParent{
        .state = EditorSurfaceAvailabilityState::Unavailable,
        .reason = "Create parent is locked to the scene root",
    };
    constexpr EditorSurfaceAvailability kUnavailableSnap{
        .state = EditorSurfaceAvailabilityState::Unavailable,
        .reason = "Create snap is not available",
    };
    constexpr EditorSurfaceAvailability kUnavailableAlign{
        .state = EditorSurfaceAvailabilityState::Unavailable,
        .reason = "Create surface align is not available",
    };
    constexpr EditorSurfaceAvailability kLockedAutoSelect{
        .state = EditorSurfaceAvailabilityState::Unavailable,
        .reason = "Created entities are always selected",
    };
    EditorSceneCreateCapabilities capabilities{};
    capabilities.categories = {EditorSurfaceAvailability{}, kUnavailableCategory,
                               kUnavailableCategory, kUnavailableCategory, kUnavailableCategory};
    capabilities.types = {EditorSurfaceAvailability{}, kUnavailableType, kUnavailableType,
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

struct EditorSceneCreateDeckModel {
    EditorSceneCreateCategory category = EditorSceneCreateCategory::Primitive;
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
    EditorSceneCreateCapabilities capabilities{};
};

using EditorSceneContextDeckContent =
    std::variant<EditorSceneSelectDeckModel, EditorSceneTransformDeckModel,
                 EditorSceneCreateDeckModel>;

struct EditorSceneContextDeckModel {
    EditorSceneContextDeckContent content = EditorSceneSelectDeckModel{};
    std::array<bool, kEditorSceneContextDeckSectionCount> sections{true, true, true, true};
    float scrollOffset = 0.0F;
};

struct EditorSceneContextDeckFonts {
    ui_theme::UiFontBinding panelTitle{};
    ui_theme::UiFontBinding sectionTitle{};
    ui_theme::UiFontBinding body{};
    ui_theme::UiFontBinding annotation{};
};

struct EditorSceneContextDeckStyle {
    dgui::DguiColor panel = 0;
    dgui::DguiColor header = 0;
    dgui::DguiColor headerShadow = 0;
    dgui::DguiColor raised = 0;
    dgui::DguiColor raisedHover = 0;
    dgui::DguiColor surfaceSelected = 0;
    dgui::DguiColor control = 0;
    dgui::DguiColor controlHover = 0;
    dgui::DguiColor inset = 0;
    dgui::DguiColor border = 0;
    dgui::DguiColor borderStrong = 0;
    dgui::DguiColor accent = 0;
    dgui::DguiColor accentHigh = 0;
    dgui::DguiColor accentBorder = 0;
    std::array<dgui::DguiColor, 3> axisText{};
    dgui::DguiColor text = 0;
    dgui::DguiColor textSecondary = 0;
    dgui::DguiColor textMuted = 0;
    dgui::DguiColor textOnAccent = 0;
};

struct EditorSceneContextDeckDesc {
    dgui::DguiRect rect{};
    float headerHeight = 0.0F;
    std::string_view title{};
    std::string_view shortcut{};
    EditorSceneContextDeckModel model{};
    EditorSceneContextDeckFonts fonts{};
    EditorSceneContextDeckStyle style{};
    dgui::DguiInputState input{};
    ui_runtime::UiLayoutScale uiScale;
    // Deck chrome covers the collapse control, section expansion, and deck scrolling. These are
    // view state owned by the product session and stay operable even when the projected tool
    // backend does not yet own the deck's content controls. interactionEnabled only gates
    // content controls (choices, options, filters, Create type/category, pivot actions).
    // Product-wide interaction freezes must disable both flags.
    bool chromeInteractionEnabled = true;
    bool interactionEnabled = true;
};

struct EditorCollapseSceneContextDeckIntent {};

struct EditorToggleSceneContextDeckSectionIntent {
    EditorSceneContextDeckSection section = EditorSceneContextDeckSection::ToolOptions;
};

struct EditorSetSceneContextDeckScrollIntent {
    float offset = 0.0F;
};

struct EditorSelectSceneContextDeckChoiceIntent {
    EditorSceneContextDeckChoice choice = EditorSceneContextDeckChoice::SelectionScope;
    std::string stableOptionId;
};

struct EditorSetSceneContextDeckOptionIntent {
    EditorSceneContextDeckOption option = EditorSceneContextDeckOption::GridSnap;
    bool enabled = false;
};

struct EditorSetSceneSelectionFilterIntent {
    EditorSceneSelectionFilter filter = EditorSceneSelectionFilter::Geometry;
    bool enabled = false;
};

struct EditorSelectSceneCreateCategoryIntent {
    EditorSceneCreateCategory category = EditorSceneCreateCategory::Primitive;
};

struct EditorSelectSceneCreateTypeIntent {
    std::size_t type = 0;
};

struct EditorExecuteScenePivotActionIntent {
    EditorScenePivotAction action = EditorScenePivotAction::CenterToBounds;
};

using EditorSceneContextDeckIntent =
    std::variant<EditorCollapseSceneContextDeckIntent, EditorToggleSceneContextDeckSectionIntent,
                 EditorSetSceneContextDeckScrollIntent, EditorSelectSceneContextDeckChoiceIntent,
                 EditorSetSceneContextDeckOptionIntent, EditorSetSceneSelectionFilterIntent,
                 EditorSelectSceneCreateCategoryIntent, EditorSelectSceneCreateTypeIntent,
                 EditorExecuteScenePivotActionIntent>;

struct EditorSceneContextDeckResult {
    std::vector<EditorSceneContextDeckIntent> intents;
};

[[nodiscard]] auto MakeDefaultEditorSceneContextDeckModels(
    EditorSceneCreateCapabilities createCapabilities = {})
    -> std::array<EditorSceneContextDeckModel, kEditorSceneToolCount>;

[[nodiscard]] auto EditorSceneContextDeckTool(const EditorSceneContextDeckModel& model)
    -> Result<EditorSceneTool>;
[[nodiscard]] auto ValidateEditorSceneContextDeckModel(const EditorSceneContextDeckModel& model)
    -> Result<void>;
[[nodiscard]] auto DrawEditorSceneContextDeck(dgui::DguiCanvas& canvas,
                                              const dgui::DguiContext& dguiContext,
                                              const EditorSceneContextDeckDesc& desc)
    -> Result<EditorSceneContextDeckResult>;

} // namespace duct::editor
