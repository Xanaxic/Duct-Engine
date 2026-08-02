#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/dgui/dgui_canvas.h"
#include "engine/ui/dgui/dgui_controls.h"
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
    std::string_view label{};
    bool checked = false;
    bool indeterminate = false;
};

struct EditorInspectorTextRowModel {
    std::string_view label{};
    std::string_view value{};
    float advance = 27.0F;
};

struct EditorInspectorTagModel {
    std::string_view label{};
    float width = 0.0F;
};

struct EditorInspectorTagsRowModel {
    std::string_view label{};
    std::span<const EditorInspectorTagModel> tags{};
};

using EditorInspectorRowModel =
    std::variant<EditorInspectorAxisRowModel, EditorInspectorAssetRowModel,
                 EditorInspectorSegmentedRowModel, EditorInspectorBoolRowModel,
                 EditorInspectorTextRowModel, EditorInspectorTagsRowModel>;

struct EditorInspectorSectionModel {
    std::string_view stableId{};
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
    float scrollOffset = 0.0F;
};

struct EditorInspectorFonts {
    ui_theme::UiFontBinding body{};
    ui_theme::UiFontBinding panelTitle{};
};

struct EditorInspectorStyle {
    dgui::DguiColor panel = 0;
    dgui::DguiColor toolbar = 0;
    dgui::DguiColor inset = 0;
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
    dgui::DguiColor scrollTrack = 0;
    dgui::DguiColor scrollThumb = 0;
    dgui::DguiColor scrollThumbHovered = 0;
};

struct EditorInspectorDesc {
    dgui::DguiRect rect{};
    EditorInspectorModel model{};
    EditorInspectorFonts fonts{};
    EditorInspectorStyle style{};
    dgui::DguiInputState input{};
    float uiScale = 1.0F;
    bool interactionEnabled = true;
};

struct EditorSetInspectorSectionExpandedIntent {
    std::string stableId;
    bool expanded = false;
};

struct EditorSetInspectorScrollIntent {
    float offset = 0.0F;
};

using EditorInspectorIntent =
    std::variant<EditorSetInspectorSectionExpandedIntent, EditorSetInspectorScrollIntent>;

struct EditorInspectorResult {
    std::vector<EditorInspectorIntent> intents;
};

[[nodiscard]] auto ValidateEditorInspectorModel(const EditorInspectorModel& model) -> Result<void>;
[[nodiscard]] auto DrawEditorInspector(dgui::DguiCanvas& canvas, const EditorInspectorDesc& desc)
    -> Result<EditorInspectorResult>;

} // namespace duct::editor
