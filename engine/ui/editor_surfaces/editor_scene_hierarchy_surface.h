#pragma once
#include "engine/ui/ui_runtime/ui_scale_environment.h"

#include "engine/core/error/result.h"
#include "engine/core/identity/scene_entity_id.h"
#include "engine/ui/dgui/dgui_canvas.h"
#include "engine/ui/dgui/dgui_controls.h"
#include "engine/ui/editor_surfaces/editor_ui_key.h"
#include "engine/ui/ui_theme/generated/editor_icon_roles.generated.h"
#include "engine/ui/ui_theme/ui_theme_tokens.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace duct::editor::hierarchy {

enum class Tab : std::uint8_t {
    Scene,
    Layers,
    Sets,
};

enum class RowKind : std::uint8_t {
    SceneRoot,
    Collection,
    Object,
    Geometry,
    Prefab,
    Light,
    PointLight,
    SpotLight,
    RectangleLight,
    ReflectionProbe,
    IrradianceVolume,
    Camera,
    Environment,
    Ocean,
    Layer,
    SelectionSet,
};

enum class Sort : std::uint8_t { Manual, Name, Type };
enum class FilterMode : std::uint8_t { All, Hidden, Locked };

struct GroupRow {
    std::size_t memberCount = 0;
    dgui::Color color = 0;
    std::optional<std::size_t> paletteIndex{};
    bool editable = false;
    bool canAdd = false;
    bool canRemove = false;
};

struct RowModel {
    UiKey key{};
    std::string_view label{};
    std::size_t depth = 0;
    RowKind kind = RowKind::Object;
    bool expandable = false;
    bool expanded = false;
    bool selected = false;
    bool primary = false;
    bool visible = true;
    bool locked = false;
    bool selectable = true;
    bool visibilityActionEnabled = true;
    bool lockActionEnabled = true;
    bool editing = false;
    std::string_view editingName{};
    bool editingFocus = false;
    std::optional<ui_theme::EditorIconRole> identityIcon{};
    core::SceneEntityId entity{};
    bool locallyHidden = false;
    bool inheritedHidden = false;
    bool inheritedLocked = false;
    std::optional<core::SceneEntityId> lockSource{};
    float lockPulseAlpha = 0.0F;
    std::optional<GroupRow> group{};
    UiKey groupKey{};
    bool focused = false;
    bool removable = false;
    bool filterCollapsed = false;
};

struct SelectionSummary {
    std::string_view name{};
    ui_theme::EditorIconRole icon = ui_theme::EditorIconRole::EditorObject;
    std::size_t count = 0;
};

struct Model {
    Tab activeTab = Tab::Scene;
    std::array<bool, 3> tabEnabled{true, true, true};
    std::span<const RowModel> rows{};
    std::string_view filter{};
    float scrollOffset = 0.0F;
    Sort sort = Sort::Manual;
    FilterMode filterMode = FilterMode::All;
    SelectionSummary selection{};
    std::span<const dgui::Color> layerPalette{};
};

struct Fonts {
    ui_theme::FontBinding body{};
    ui_theme::FontBinding annotation{};
};

struct Style {
    dgui::Color panel = 0;
    dgui::Color header = 0;
    dgui::Color headerShadow = 0;
    dgui::Color border = 0;
    dgui::Color raisedHover = 0;
    dgui::Color tabSelected = 0;
    dgui::Color surfaceSelected = 0;
    dgui::Color accent = 0;
    dgui::Color text = 0;
    dgui::Color textSecondary = 0;
    dgui::Color textMuted = 0;
};

struct RowRef {
    UiKey key{};
    core::SceneEntityId entity{};
    bool operator==(const RowRef&) const = default;
};

struct GestureState {
    enum class Phase { Idle, Press, Drag, VisibilityBrush, LockBrush };
    Phase phase = Phase::Idle;
    RowRef lead{};
    dgui::Vec2 origin{};
    std::vector<RowRef> sources;
    std::vector<RowRef> autoExpanded;
    std::vector<RowRef> brushed;
    RowRef brushLast{};
    UiKey hover{};
    float hoverSeconds = 0.0F;
    bool value = false;
    bool cascade = false;
    bool selectedOnPress = false;
    bool doublePress = false;
    RowRef contextRow{};
    RowRef paletteRow{};
    RowRef pendingGroupClick{};
    float groupClickSeconds = 0.0F;
};

struct Desc {
    dgui::Rect rect{};
    Model model{};
    Fonts fonts{};
    Style style{};
    dgui::InputState input{};
    bool interactionEnabled = true;
    bool focused = false;
    dgui::Canvas* foregroundCanvas = nullptr;
    GestureState* gesture = nullptr;
};

struct SelectTabIntent {
    Tab tab = Tab::Scene;
};

struct SetFilterIntent {
    std::string filter;
};

struct SelectRowIntent {
    UiKey key{};
    bool ctrl = false;
    bool shift = false;
};

struct OpenRowContextMenuIntent {
    UiKey key{};
    dgui::Vec2 position{};
};

struct OpenEmptyContextMenuIntent {
    dgui::Vec2 position{};
};

struct SetRowExpandedIntent {
    UiKey key{};
    bool expanded = false;
    bool recursive = false;
};

struct SetRowVisibleIntent {
    UiKey key{};
    bool visible = true;
    bool recursive = false;
};

struct SetRowLockedIntent {
    UiKey key{};
    bool locked = false;
};

struct SetScrollIntent {
    float offset = 0.0F;
};

struct BeginRenameIntent {
    UiKey key{};
};
struct SetRenameDraftIntent {
    std::string name;
};
struct CommitRenameIntent {};
struct CancelRenameIntent {};

struct MoveRowsIntent {
    std::vector<UiKey> sources;
    UiKey parent{};
    std::size_t index = 0;
};
struct PulseLockSourceIntent {
    UiKey key{};
};
struct SetSortIntent {
    Sort sort = Sort::Manual;
};
struct SetFilterModeIntent {
    FilterMode mode = FilterMode::All;
};
struct ClearFlagsIntent {
    bool visibility = false;
};
struct ExpandAllIntent {
    bool expanded = true;
};
struct DeselectAllIntent {};
struct NewGroupIntent {};
struct FocusRowIntent {
    UiKey key{};
};
enum class GroupAction { AddSelected, RemoveSelected, SelectMembers, Delete, RemoveMember, Reveal };
struct GroupActionIntent {
    UiKey key{};
    GroupAction action = GroupAction::SelectMembers;
};
struct SetLayerColorIntent {
    UiKey key{};
    std::size_t paletteIndex = 0;
};
struct DropGroupMembersIntent {
    UiKey group{};
    std::vector<UiKey> sources;
};
struct FrameRowIntent {
    UiKey key{};
};

using Intent =
    std::variant<SelectTabIntent, SetFilterIntent, SelectRowIntent, SetRowExpandedIntent,
                 SetRowVisibleIntent, SetRowLockedIntent, SetScrollIntent, OpenRowContextMenuIntent,
                 OpenEmptyContextMenuIntent, BeginRenameIntent, SetRenameDraftIntent,
                 CommitRenameIntent, CancelRenameIntent, MoveRowsIntent, PulseLockSourceIntent,
                 SetSortIntent, SetFilterModeIntent, ClearFlagsIntent, ExpandAllIntent,
                 DeselectAllIntent, FrameRowIntent, NewGroupIntent, FocusRowIntent,
                 GroupActionIntent, SetLayerColorIntent, DropGroupMembersIntent>;

struct DrawResult {
    std::vector<Intent> intents;
};

[[nodiscard]] auto IconForKind(RowKind kind) noexcept -> ui_theme::EditorIconRole;
[[nodiscard]] auto IconForRow(const RowModel& row) noexcept -> ui_theme::EditorIconRole;
[[nodiscard]] auto ValidateModel(const Model& model) -> Result<void>;
[[nodiscard]] auto ProjectRows(const Model& model) -> Result<std::vector<std::size_t>>;
[[nodiscard]] auto Draw(dgui::Canvas& canvas, const dgui::Context& dguiContext, const Desc& desc)
    -> Result<DrawResult>;

} // namespace duct::editor::hierarchy
