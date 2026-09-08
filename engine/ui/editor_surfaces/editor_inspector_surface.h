#pragma once
#include "engine/ui/ui_runtime/ui_scale_environment.h"

#include "engine/core/error/result.h"
#include "engine/core/math/vec3.h"
#include "engine/ui/dgui/dgui_canvas.h"
#include "engine/ui/dgui/dgui_controls.h"
#include "engine/ui/editor_surfaces/editor_ui_key.h"
#include "engine/ui/ui_theme/generated/editor_icon_roles.generated.h"
#include "engine/ui/ui_theme/ui_theme_tokens.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace duct::editor {

enum class InspectorThumbnailKind : std::uint8_t {
    Mesh,
    Material,
};

enum class InspectorPropertyAccess : std::uint8_t {
    PresentationOnly,
    Editable,
    ReadOnly,
};

enum class PropertyEditPhase : std::uint8_t {
    Begin,
    Update,
    Commit,
    Cancel,
};

using InspectorPropertyValue =
    std::variant<std::monostate, bool, std::int32_t, float, math::float3, std::uint64_t>;

struct InspectorAxisRowModel {
    std::string_view label{};
    std::array<std::string_view, 3> values{};
    float advance = 27.0F;
};

struct InspectorAssetRowModel {
    std::string_view label{};
    std::string_view value{};
    InspectorThumbnailKind thumbnail = InspectorThumbnailKind::Mesh;
    std::span<const std::string_view> utilityGlyphs{};
};

struct InspectorSegmentedRowModel {
    std::string_view label{};
    std::span<const std::string_view> options{};
    std::size_t selectedIndex = 0;
};

struct InspectorBoolRowModel {
    UiKey key{};
    std::string_view label{};
    bool checked = false;
    bool indeterminate = false;
    InspectorPropertyAccess access = InspectorPropertyAccess::PresentationOnly;
};

struct InspectorTextRowModel {
    UiKey key{};
    std::string_view label{};
    std::string_view value{};
    float advance = 27.0F;
    InspectorPropertyAccess access = InspectorPropertyAccess::PresentationOnly;
};

struct InspectorIntegerRowModel {
    UiKey key{};
    std::string_view label{};
    std::int32_t value = 0;
    std::int32_t step = 1;
    bool editing = false;
    InspectorPropertyAccess access = InspectorPropertyAccess::Editable;
};

struct InspectorFloatRowModel {
    UiKey key{};
    std::string_view label{};
    float value = 0.0F;
    float step = 0.1F;
    bool editing = false;
    InspectorPropertyAccess access = InspectorPropertyAccess::Editable;
};

struct InspectorFloat3RowModel {
    UiKey key{};
    std::string_view label{};
    math::float3 value{};
    float step = 0.1F;
    bool editing = false;
    InspectorPropertyAccess access = InspectorPropertyAccess::Editable;
};

struct InspectorEnumOptionModel {
    std::string_view label{};
    std::uint64_t rawValue = 0;
};

struct InspectorEnumRowModel {
    UiKey key{};
    std::string_view label{};
    std::span<const InspectorEnumOptionModel> options{};
    std::uint64_t rawValue = 0;
    InspectorPropertyAccess access = InspectorPropertyAccess::Editable;
};

struct InspectorUnsupportedRowModel {
    UiKey key{};
    std::string_view label{};
    std::string_view typeLabel{};
};

struct InspectorTagModel {
    std::string_view label{};
    float width = 0.0F;
};

struct InspectorTagsRowModel {
    std::string_view label{};
    std::span<const InspectorTagModel> tags{};
};

using InspectorRowModel = std::variant<
    InspectorAxisRowModel, InspectorAssetRowModel, InspectorSegmentedRowModel,
    InspectorBoolRowModel, InspectorTextRowModel, InspectorIntegerRowModel,
    InspectorFloatRowModel, InspectorFloat3RowModel, InspectorEnumRowModel,
    InspectorUnsupportedRowModel, InspectorTagsRowModel>;

struct InspectorSectionModel {
    UiKey key{};
    std::string_view title{};
    bool expanded = true;

    // The approved Preview has section relief/divider extents that intentionally differ from
    // row advance in Transform and Lighting. Preserve that visual contract independently from
    // content layout instead of silently normalizing it during graduation.
    float bodySurfaceHeight = 0.0F;
    std::span<const InspectorRowModel> rows{};
};

struct InspectorIdentityModel {
    std::string_view name{};
    std::string_view typeLabel{};
    std::string_view status{};
    ui_theme::EditorIconRole icon = ui_theme::EditorIconRole::EditorObject;
    bool locked = false;
};

struct InspectorModel {
    InspectorIdentityModel identity{};
    std::span<const InspectorSectionModel> sections{};
    std::string_view emptyMessage{};
    float scrollOffset = 0.0F;
};

struct InspectorFonts {
    ui_theme::UiFontBinding body{};
    ui_theme::UiFontBinding panelTitle{};
};

struct InspectorStyle {
    dgui::Color panel = 0;
    dgui::Color toolbar = 0;
    dgui::Color border = 0;
    dgui::Color borderStrong = 0;
    dgui::Color surfaceActive = 0;
    dgui::Color raised = 0;
    dgui::Color headerShadow = 0;
    dgui::Color sectionShadow = 0;
    dgui::Color accent = 0;
    dgui::Color accentHigh = 0;
    dgui::Color text = 0;
    dgui::Color textSecondary = 0;
    dgui::Color textMuted = 0;
    std::array<dgui::Color, 3> axisColors{};
    std::array<dgui::Color, 4> meshGradient{};
    dgui::Color materialBase = 0;
    dgui::Color materialMid = 0;
    dgui::Color materialHighlight = 0;
    dgui::Color materialOutline = 0;
};

struct InspectorDesc {
    dgui::Rect rect{};
    InspectorModel model{};
    InspectorFonts fonts{};
    InspectorStyle style{};
    dgui::InputState input{};
    bool interactionEnabled = true;
};

struct SetInspectorSectionExpandedIntent {
    UiKey key{};
    bool expanded = false;
};

struct EditInspectorPropertyIntent {
    UiKey key{};
    PropertyEditPhase phase = PropertyEditPhase::Begin;
    InspectorPropertyValue value{};
};

struct SetInspectorScrollIntent {
    float offset = 0.0F;
};

using InspectorIntent =
    std::variant<SetInspectorSectionExpandedIntent, EditInspectorPropertyIntent,
                 SetInspectorScrollIntent>;

struct InspectorOwnerObservation {
    bool paneDrawn = false;
    UiKey observedKey{};
    bool pointerInsideControl = false;
};

struct InspectorResult {
    std::vector<InspectorIntent> intents{};
    InspectorOwnerObservation owner{};
};

[[nodiscard]] auto ValidateInspectorModel(const InspectorModel& model) -> Result<void>;
[[nodiscard]] auto DrawInspector(dgui::Canvas& canvas,
                                       const dgui::Context& dguiContext,
                                       const InspectorDesc& desc)
    -> Result<InspectorResult>;

} // namespace duct::editor
