#pragma once
#include "engine/ui/ui_runtime/ui_scale_environment.h"

#include "engine/core/error/result.h"
#include "engine/core/math/quat.h"
#include "engine/core/math/vec3.h"
#include "engine/ui/dgui/dgui_canvas.h"
#include "engine/ui/dgui/dgui_controls.h"
#include "engine/ui/editor_surfaces/editor_asset_drag_payload.h"
#include "engine/ui/editor_surfaces/editor_ui_key.h"
#include "engine/ui/editor_widgets/duct_color_picker.h"
#include "engine/ui/editor_widgets/duct_number_field.h"
#include "engine/ui/ui_theme/generated/editor_icon_roles.generated.h"
#include "engine/ui/ui_theme/ui_theme_tokens.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace duct::editor::inspector {

enum class ThumbnailKind : std::uint8_t {
    Mesh,
    Material,
};

enum class PropertyAccess : std::uint8_t {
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

using PropertyValue = std::variant<std::monostate, bool, std::int32_t, float, math::float3,
                                   math::Quat, std::uint64_t>;

struct AxisRowModel {
    std::string_view label{};
    std::array<std::string_view, 3> values{};
    float advance = 24.0F;
};

struct AssetRowModel {
    std::string_view label{};
    std::string_view value{};
    ThumbnailKind thumbnail = ThumbnailKind::Mesh;
    std::span<const std::string_view> utilityGlyphs{};
};

struct BoolRowModel {
    UiKey key{};
    std::string_view label{};
    bool checked = false;
    bool indeterminate = false;
    PropertyAccess access = PropertyAccess::PresentationOnly;
    std::optional<PropertyValue> defaultValue{};
};

struct TextRowModel {
    UiKey key{};
    std::string_view label{};
    std::string_view value{};
    float advance = 24.0F;
    PropertyAccess access = PropertyAccess::PresentationOnly;
    bool warning = false;
    bool error = false;
    bool fullWidth = false;
    std::string_view diagnostic{};
    std::string_view secondaryText{};
    bool muted = false;
};

struct ActionRowModel {
    UiKey key{};
    std::string_view label{};
    std::string_view buttonLabel{};
    bool enabled = true;
};

struct IntegerRowModel {
    UiKey key{};
    std::string_view label{};
    std::int32_t value = 0;
    std::optional<std::int32_t> minimum{};
    std::optional<std::int32_t> maximum{};
    bool editing = false;
    PropertyAccess access = PropertyAccess::Editable;
    std::optional<PropertyValue> defaultValue{};
};

struct FloatRowModel {
    UiKey key{};
    std::string_view label{};
    float value = 0.0F;
    float step = 0.01F;
    std::optional<float> minimum{};
    std::optional<float> maximum{};
    int precision = 3;
    std::string_view hint{};
    editor_widgets::NumberUnit unit = editor_widgets::NumberUnit::None;
    bool editing = false;
    PropertyAccess access = PropertyAccess::Editable;
    bool rejectOutOfRangeText = false;
    std::optional<PropertyValue> defaultValue{};
    bool showMeter = false;
};

struct Float3RowModel {
    UiKey key{};
    std::string_view label{};
    math::float3 value{};
    float step = 0.01F;
    editor_widgets::NumberUnit unit = editor_widgets::NumberUnit::None;
    bool editing = false;
    PropertyAccess access = PropertyAccess::Editable;
    std::optional<PropertyValue> defaultValue{};
};

struct ColorRowModel {
    UiKey key{};
    std::string_view label{};
    math::float3 value{};
    bool editing = false;
    PropertyAccess access = PropertyAccess::Editable;
    std::optional<PropertyValue> defaultValue{};
};

struct RotationRowModel {
    UiKey key{};
    std::string_view label{};
    math::Quat value{};
    bool editing = false;
    PropertyAccess access = PropertyAccess::Editable;
    std::optional<PropertyValue> defaultValue{};
};

struct EnumOptionModel {
    std::string_view label{};
    std::uint64_t rawValue = 0;
    std::string_view hint{};
};

enum class EnumPresentation : std::uint8_t { Select, Segments };

struct EnumRowModel {
    UiKey key{};
    std::string_view label{};
    std::span<const EnumOptionModel> options{};
    std::uint64_t rawValue = 0;
    PropertyAccess access = PropertyAccess::Editable;
    EnumPresentation presentation = EnumPresentation::Select;
    std::optional<PropertyValue> defaultValue{};
};

struct AssetChoice {
    core::AssetId asset{};
    std::string_view label{};
    bool disabled = false;
};

struct AssetChoiceRowModel {
    UiKey key{};
    std::string_view label{};
    std::span<const AssetChoice> choices{};
    core::AssetId selected{};
    PropertyAccess access = PropertyAccess::ReadOnly;
    std::optional<core::AssetId> defaultAsset{};
};

struct UnsupportedRowModel {
    UiKey key{};
    std::string_view label{};
    std::string_view typeLabel{};
};

struct TagModel {
    std::string_view label{};
    float width = 0.0F;
};

struct TagsRowModel {
    std::string_view label{};
    std::span<const TagModel> tags{};
};

using RowModel =
    std::variant<AxisRowModel, AssetRowModel, BoolRowModel, TextRowModel, ActionRowModel,
                 IntegerRowModel, FloatRowModel, Float3RowModel, ColorRowModel, RotationRowModel,
                 EnumRowModel, AssetChoiceRowModel, UnsupportedRowModel, TagsRowModel>;

struct SectionModel {
    UiKey key{};
    std::string_view title{};
    bool expanded = true;

    float bodySurfaceHeight = 0.0F;
    std::span<const RowModel> rows{};
};

struct LayerOption {
    std::string_view id{};
    std::string_view name{};
    std::array<std::uint8_t, 3> colorSrgb{0x80, 0x80, 0x80};
};

struct IdentityModel {
    std::string_view name{};
    std::string_view typeLabel{};
    std::string_view status{};
    ui_theme::EditorIconRole icon = ui_theme::EditorIconRole::EditorObject;
    bool locked = false;
    std::span<const LayerOption> layers{};
    std::optional<std::size_t> selectedLayer{};
    bool layerEditable = false;
};

struct Model {
    IdentityModel identity{};
    std::span<const SectionModel> sections{};
    std::string_view emptyMessage{};
    float scrollOffset = 0.0F;
};

struct Fonts {
    ui_theme::FontBinding body{};
    ui_theme::FontBinding panelTitle{};
};

struct Style {
    dgui::Color panel = 0;
    dgui::Color toolbar = 0;
    dgui::Color border = 0;
    dgui::Color borderStrong = 0;
    dgui::Color surfaceActive = 0;
    dgui::Color raised = 0;
    dgui::Color headerShadow = 0;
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

struct RotationEditState {
    UiKey key{};
    math::float3 degrees{};
    math::Quat initial{};
    std::uint64_t inputGeneration = 0;
};

struct AssetPreview {
    ui_runtime::UiTextureHandle texture{};
    dgui::UvRect uv{};
};

struct Desc {
    dgui::Rect rect{};
    Model model{};
    Fonts fonts{};
    Style style{};
    dgui::InputState input{};
    bool interactionEnabled = true;
    dgui::Canvas* tooltipCanvas = nullptr;
    editor_widgets::ColorPickerState* colorPicker = nullptr;
    RotationEditState* rotationEdit = nullptr;
    std::uint64_t inputGeneration = 0;
    std::function<std::optional<AssetPreview>(core::AssetId)> assetPreview{};
};

struct SetSectionExpandedIntent {
    UiKey key{};
    bool expanded = false;
};

struct EditPropertyIntent {
    UiKey key{};
    PropertyEditPhase phase = PropertyEditPhase::Begin;
    PropertyValue value{};
};

struct InvokeActionIntent {
    UiKey key{};
};

struct SetScrollIntent {
    float offset = 0.0F;
};

struct AssignAssetIntent {
    UiKey key{};
    core::AssetId asset{};
    std::optional<AssetDragPayload> drop;
};

struct LocateAssetIntent {
    UiKey key{};
    core::AssetId asset{};
};

struct SetEntityLayerIntent {
    std::size_t index = 0;
};

using Intent =
    std::variant<SetSectionExpandedIntent, EditPropertyIntent, InvokeActionIntent, SetScrollIntent,
                 AssignAssetIntent, LocateAssetIntent, SetEntityLayerIntent>;

struct OwnerObservation {
    bool paneDrawn = false;
    UiKey observedKey{};
    bool pointerInsideControl = false;
    // Native text input or a popup can retain a preview while the pointer leaves its row.
    bool ownsEditFocus = false;
};

struct DrawResult {
    std::vector<Intent> intents{};
    OwnerObservation owner{};
};

struct QuickProperty {
    std::string_view name{};
    std::string_view shortLabel{};
    std::string_view displaySuffix{};
    std::variant<BoolRowModel, IntegerRowModel, FloatRowModel, ColorRowModel, TextRowModel> row;
};

struct QuickPropertiesDesc {
    dgui::Rect rect{};
    std::string_view entityName{};
    std::optional<ui_theme::EditorIconRole> entityIcon{};
    std::span<const QuickProperty> properties{};
    ui_theme::FontBinding font{};
    Style style{};
    dgui::Canvas* tooltipCanvas = nullptr;
    editor_widgets::ColorPickerState* colorPicker = nullptr;
    std::uint64_t inputGeneration = 0;
    bool interactionEnabled = true;
};

[[nodiscard]] auto DrawQuickProperties(dgui::Canvas& canvas, const dgui::Context& dguiContext,
                                       const QuickPropertiesDesc& desc) -> Result<DrawResult>;

[[nodiscard]] auto ValidateModel(const Model& model) -> Result<void>;
[[nodiscard]] auto Draw(dgui::Canvas& canvas, const dgui::Context& dguiContext, const Desc& desc)
    -> Result<DrawResult>;

} // namespace duct::editor::inspector
