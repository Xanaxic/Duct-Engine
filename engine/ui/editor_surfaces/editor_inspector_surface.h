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

enum class EditorInspectorThumbnailKind : std::uint8_t {
    Mesh,
    Material,
};

enum class EditorInspectorPropertyAccess : std::uint8_t {
    PresentationOnly,
    Editable,
    ReadOnly,
};

enum class EditorPropertyEditPhase : std::uint8_t {
    Begin,
    Update,
    Commit,
    Cancel,
};

using EditorInspectorPropertyValue =
    std::variant<std::monostate, bool, std::int32_t, float, math::float3, std::uint64_t>;

struct EditorInspectorAxisRowModel {
    std::string_view label{};
    std::array<std::string_view, 3> values{};
    float advance = 27.0F;
};

struct EditorInspectorAssetRowModel {
    std::string_view label{};
    std::string_view value{};
    EditorInspectorThumbnailKind thumbnail = EditorInspectorThumbnailKind::Mesh;
    std::span<const std::string_view> utilityGlyphs{};
};

struct EditorInspectorSegmentedRowModel {
    std::string_view label{};
    std::span<const std::string_view> options{};
    std::size_t selectedIndex = 0;
};

struct EditorInspectorBoolRowModel {
    EditorUiKey key{};
    std::string_view label{};
    bool checked = false;
    bool indeterminate = false;
    EditorInspectorPropertyAccess access = EditorInspectorPropertyAccess::PresentationOnly;
};

struct EditorInspectorTextRowModel {
    EditorUiKey key{};
    std::string_view label{};
    std::string_view value{};
    float advance = 27.0F;
    EditorInspectorPropertyAccess access = EditorInspectorPropertyAccess::PresentationOnly;
};

struct EditorInspectorIntegerRowModel {
    EditorUiKey key{};
    std::string_view label{};
    std::int32_t value = 0;
    std::int32_t step = 1;
    bool editing = false;
    EditorInspectorPropertyAccess access = EditorInspectorPropertyAccess::Editable;
};

struct EditorInspectorFloatRowModel {
    EditorUiKey key{};
    std::string_view label{};
    float value = 0.0F;
    float step = 0.1F;
    bool editing = false;
    EditorInspectorPropertyAccess access = EditorInspectorPropertyAccess::Editable;
};

struct EditorInspectorFloat3RowModel {
    EditorUiKey key{};
    std::string_view label{};
    math::float3 value{};
    float step = 0.1F;
    bool editing = false;
    EditorInspectorPropertyAccess access = EditorInspectorPropertyAccess::Editable;
};

struct EditorInspectorEnumOptionModel {
    std::string_view label{};
    std::uint64_t rawValue = 0;
};

struct EditorInspectorEnumRowModel {
    EditorUiKey key{};
    std::string_view label{};
    std::span<const EditorInspectorEnumOptionModel> options{};
    std::uint64_t rawValue = 0;
    EditorInspectorPropertyAccess access = EditorInspectorPropertyAccess::Editable;
};

struct EditorInspectorUnsupportedRowModel {
    EditorUiKey key{};
    std::string_view label{};
    std::string_view typeLabel{};
};

struct EditorInspectorTagModel {
    std::string_view label{};
    float width = 0.0F;
};

struct EditorInspectorTagsRowModel {
    std::string_view label{};
    std::span<const EditorInspectorTagModel> tags{};
};

using EditorInspectorRowModel = std::variant<
    EditorInspectorAxisRowModel, EditorInspectorAssetRowModel, EditorInspectorSegmentedRowModel,
    EditorInspectorBoolRowModel, EditorInspectorTextRowModel, EditorInspectorIntegerRowModel,
    EditorInspectorFloatRowModel, EditorInspectorFloat3RowModel, EditorInspectorEnumRowModel,
    EditorInspectorUnsupportedRowModel, EditorInspectorTagsRowModel>;

struct EditorInspectorSectionModel {
    EditorUiKey key{};
    std::string_view title{};
    bool expanded = true;

    // The approved Preview has section relief/divider extents that intentionally differ from
    // row advance in Transform and Lighting. Preserve that visual contract independently from
    // content layout instead of silently normalizing it during graduation.
    float bodySurfaceHeight = 0.0F;
    std::span<const EditorInspectorRowModel> rows{};
};

struct EditorInspectorIdentityModel {
    std::string_view name{};
    std::string_view typeLabel{};
    std::string_view status{};
    ui_theme::EditorIconRole icon = ui_theme::EditorIconRole::EditorObject;
    bool locked = false;
};

struct EditorInspectorModel {
    EditorInspectorIdentityModel identity{};
    std::span<const EditorInspectorSectionModel> sections{};
    std::string_view emptyMessage{};
    float scrollOffset = 0.0F;
};

struct EditorInspectorFonts {
    ui_theme::UiFontBinding body{};
    ui_theme::UiFontBinding panelTitle{};
};

struct EditorInspectorStyle {
    dgui::DguiColor panel = 0;
    dgui::DguiColor toolbar = 0;
    dgui::DguiColor border = 0;
    dgui::DguiColor borderStrong = 0;
    dgui::DguiColor surfaceActive = 0;
    dgui::DguiColor raised = 0;
    dgui::DguiColor headerShadow = 0;
    dgui::DguiColor sectionShadow = 0;
    dgui::DguiColor accent = 0;
    dgui::DguiColor accentHigh = 0;
    dgui::DguiColor text = 0;
    dgui::DguiColor textSecondary = 0;
    dgui::DguiColor textMuted = 0;
    std::array<dgui::DguiColor, 3> axisColors{};
    std::array<dgui::DguiColor, 4> meshGradient{};
    dgui::DguiColor materialBase = 0;
    dgui::DguiColor materialMid = 0;
    dgui::DguiColor materialHighlight = 0;
    dgui::DguiColor materialOutline = 0;
};

struct EditorInspectorDesc {
    dgui::DguiRect rect{};
    EditorInspectorModel model{};
    EditorInspectorFonts fonts{};
    EditorInspectorStyle style{};
    dgui::DguiInputState input{};
    bool interactionEnabled = true;
};

struct EditorSetInspectorSectionExpandedIntent {
    EditorUiKey key{};
    bool expanded = false;
};

struct EditorEditInspectorPropertyIntent {
    EditorUiKey key{};
    EditorPropertyEditPhase phase = EditorPropertyEditPhase::Begin;
    EditorInspectorPropertyValue value{};
};

struct EditorSetInspectorScrollIntent {
    float offset = 0.0F;
};

using EditorInspectorIntent =
    std::variant<EditorSetInspectorSectionExpandedIntent, EditorEditInspectorPropertyIntent,
                 EditorSetInspectorScrollIntent>;

struct EditorInspectorOwnerObservation {
    bool paneDrawn = false;
    EditorUiKey observedKey{};
    bool pointerInsideControl = false;
};

struct EditorInspectorResult {
    std::vector<EditorInspectorIntent> intents{};
    EditorInspectorOwnerObservation owner{};
};

[[nodiscard]] auto ValidateEditorInspectorModel(const EditorInspectorModel& model) -> Result<void>;
[[nodiscard]] auto DrawEditorInspector(dgui::DguiCanvas& canvas,
                                       const dgui::DguiContext& dguiContext,
                                       const EditorInspectorDesc& desc)
    -> Result<EditorInspectorResult>;

} // namespace duct::editor
