#include "editor_scene_visual_review.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"

#include <algorithm>
#include <cmath>
#include <type_traits>
#include <utility>
#include <variant>

namespace duct::editor {

namespace {

constexpr std::size_t kMaximumFilterLength = 1024;

[[nodiscard]] auto FindRow(std::vector<SceneHierarchyRowModel>& rows, UiKey key)
    -> SceneHierarchyRowModel* {
    const auto found =
        std::find_if(rows.begin(), rows.end(), [key](const auto& row) { return row.key == key; });
    return found == rows.end() ? nullptr : &*found;
}

[[nodiscard]] auto UnknownRow() -> Result<void> {
    return Result<void>::Err(ErrorCode::InvalidData,
                             "Scene visual review received an unknown hierarchy row",
                             ErrorSubsystem::Editor);
}

[[nodiscard]] auto BuildInspectorSections() -> std::vector<InspectorSectionModel> {
    static constexpr std::array kEnumOptions{
        InspectorEnumOptionModel{.label = "Opaque", .rawValue = 0},
        InspectorEnumOptionModel{.label = "Masked", .rawValue = 1},
        InspectorEnumOptionModel{.label = "Translucent", .rawValue = 2},
    };
    static constexpr std::array<std::string_view, 3> kMobilityOptions{"Static", "Stationary",
                                                                      "Movable"};
    static constexpr std::array kTags{
        InspectorTagModel{.label = "Architecture", .width = 82.0F},
        InspectorTagModel{.label = "Review", .width = 52.0F},
    };
    static constexpr std::array<InspectorRowModel, 3> kTransformRows{
        InspectorFloat3RowModel{.key = UiKey{1000},
                                      .label = "Position",
                                      .value = {4.5F, 0.0F, -2.25F},
                                      .access = InspectorPropertyAccess::ReadOnly},
        InspectorFloat3RowModel{.key = UiKey{1001},
                                      .label = "Rotation",
                                      .value = {0.0F, 45.0F, 0.0F},
                                      .access = InspectorPropertyAccess::ReadOnly},
        InspectorFloat3RowModel{.key = UiKey{1002},
                                      .label = "Scale",
                                      .value = {1.0F, 1.0F, 1.0F},
                                      .access = InspectorPropertyAccess::ReadOnly},
    };
    static constexpr std::array<InspectorRowModel, 5> kRenderingRows{
        InspectorBoolRowModel{.key = UiKey{1010},
                                    .label = "Visible",
                                    .checked = true,
                                    .access = InspectorPropertyAccess::ReadOnly},
        InspectorIntegerRowModel{.key = UiKey{1011},
                                       .label = "Render Layer",
                                       .value = 2,
                                       .access = InspectorPropertyAccess::ReadOnly},
        InspectorFloatRowModel{.key = UiKey{1012},
                                     .label = "Roughness",
                                     .value = 0.42F,
                                     .access = InspectorPropertyAccess::ReadOnly},
        InspectorEnumRowModel{.key = UiKey{1013},
                                    .label = "Blend Mode",
                                    .options = kEnumOptions,
                                    .rawValue = 0,
                                    .access = InspectorPropertyAccess::ReadOnly},
        InspectorAssetRowModel{.label = "Material",
                                     .value = "M_PaintedSteel_Worn",
                                     .thumbnail = InspectorThumbnailKind::Material},
    };
    static constexpr std::array<InspectorRowModel, 2> kMetadataRows{
        InspectorSegmentedRowModel{
            .label = "Mobility", .options = kMobilityOptions, .selectedIndex = 0},
        InspectorTagsRowModel{.label = "Tags", .tags = kTags},
    };
    return {
        InspectorSectionModel{.key = UiKey{1100},
                                    .title = "TRANSFORM",
                                    .bodySurfaceHeight = 81.0F,
                                    .rows = kTransformRows},
        InspectorSectionModel{.key = UiKey{1101},
                                    .title = "RENDERING",
                                    .bodySurfaceHeight = 151.0F,
                                    .rows = kRenderingRows},
        InspectorSectionModel{.key = UiKey{1102},
                                    .title = "METADATA",
                                    .bodySurfaceHeight = 58.0F,
                                    .rows = kMetadataRows},
    };
}

} // namespace

auto SceneVisualReview::Create() -> Result<SceneVisualReview> {
    SceneVisualReview review;
    review.rows_ = {
        {.key = UiKey{100},
         .label = "Forge Workspace",
         .depth = 0,
         .kind = SceneHierarchyRowKind::SceneRoot,
         .expandable = true,
         .expanded = true,
         .visibilityActionEnabled = false,
         .lockActionEnabled = false},
        {.key = UiKey{101},
         .label = "World",
         .depth = 1,
         .kind = SceneHierarchyRowKind::Collection,
         .expandable = true,
         .expanded = true},
        {.key = UiKey{102},
         .label = "Environment",
         .depth = 2,
         .kind = SceneHierarchyRowKind::Collection,
         .expandable = true,
         .expanded = true},
        {.key = UiKey{103},
         .label = "Sunlight",
         .depth = 3,
         .kind = SceneHierarchyRowKind::Light},
        {.key = UiKey{104},
         .label = "Sky and Fog",
         .depth = 3,
         .kind = SceneHierarchyRowKind::Object,
         .locked = true},
        {.key = UiKey{105},
         .label = "Architecture",
         .depth = 2,
         .kind = SceneHierarchyRowKind::Collection,
         .expandable = true,
         .expanded = true},
        {.key = UiKey{106},
         .label = "Main Hall",
         .depth = 3,
         .kind = SceneHierarchyRowKind::Geometry,
         .selected = true},
        {.key = UiKey{107},
         .label = "Entrance Props",
         .depth = 3,
         .kind = SceneHierarchyRowKind::Prefab},
        {.key = UiKey{108},
         .label = "Diagnostic Lights",
         .depth = 3,
         .kind = SceneHierarchyRowKind::Light,
         .visible = false},
        {.key = UiKey{109},
         .label = "Gameplay",
         .depth = 1,
         .kind = SceneHierarchyRowKind::Collection,
         .expandable = true,
         .expanded = true},
        {.key = UiKey{110},
         .label = "Cameras",
         .depth = 2,
         .kind = SceneHierarchyRowKind::Collection,
         .expandable = true,
         .expanded = true},
        {.key = UiKey{111},
         .label = "Cinematic Camera",
         .depth = 3,
         .kind = SceneHierarchyRowKind::Object},
        {.key = UiKey{112},
         .label = "Player Start",
         .depth = 2,
         .kind = SceneHierarchyRowKind::Object},
        {.key = UiKey{113},
         .label = "UI",
         .depth = 1,
         .kind = SceneHierarchyRowKind::Collection,
         .expandable = true,
         .expanded = true},
        {.key = UiKey{114},
         .label = "HUD Anchor",
         .depth = 2,
         .kind = SceneHierarchyRowKind::Object},
        {.key = UiKey{115},
         .label = "Audio",
         .depth = 1,
         .kind = SceneHierarchyRowKind::Collection,
         .expandable = true,
         .expanded = true},
        {.key = UiKey{116},
         .label = "Ambience",
         .depth = 2,
         .kind = SceneHierarchyRowKind::Object},
    };
    review.inspectorSections_ = BuildInspectorSections();
    DUCT_TRY(ValidateSceneHierarchyModel(review.Model()));
    DUCT_TRY(ValidateInspectorModel(review.InspectorModel()));
    return Result<SceneVisualReview>::Ok(std::move(review));
}

auto SceneVisualReview::Model() const noexcept -> SceneHierarchyModel {
    return {.activeTab = SceneHierarchyTab::Scene,
            .tabEnabled = {true, false, false},
            .rows = rows_,
            .filter = filter_,
            .scrollOffset = scrollOffset_};
}

auto SceneVisualReview::InspectorModel() const noexcept -> ::duct::editor::InspectorModel {
    const auto selected =
        std::find_if(rows_.begin(), rows_.end(), [](const auto& row) { return row.selected; });
    const std::string_view selectedName =
        selected != rows_.end() ? selected->label : std::string_view{"Review Object"};
    return {.identity = {.name = selectedName,
                         .typeLabel = "Static Mesh Actor",
                         .status = "Review",
                         .icon = ui_theme::EditorIconRole::EditorGeometry},
            .sections = inspectorSections_,
            .scrollOffset = inspectorScrollOffset_};
}

auto SceneVisualReview::ApplyInspector(std::span<const InspectorIntent> intents)
    -> Result<void> {
    auto next = *this;
    for (const auto& intent : intents) {
        DUCT_TRY(next.ApplyInspectorOne(intent));
    }
    DUCT_TRY(ValidateInspectorModel(next.InspectorModel()));
    *this = std::move(next);
    return Result<void>::Ok();
}

auto SceneVisualReview::ApplyInspectorOne(const InspectorIntent& intent)
    -> Result<void> {
    if (const auto* expanded = std::get_if<SetInspectorSectionExpandedIntent>(&intent)) {
        const auto found =
            std::find_if(inspectorSections_.begin(), inspectorSections_.end(),
                         [key = expanded->key](const auto& section) { return section.key == key; });
        if (found == inspectorSections_.end()) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Scene visual review received an unknown Inspector section",
                                     ErrorSubsystem::Editor);
        }
        found->expanded = expanded->expanded;
        return Result<void>::Ok();
    }
    if (const auto* scroll = std::get_if<SetInspectorScrollIntent>(&intent)) {
        if (!std::isfinite(scroll->offset) || scroll->offset < 0.0F) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Scene visual-review Inspector scroll is invalid",
                                     ErrorSubsystem::Editor);
        }
        inspectorScrollOffset_ = scroll->offset;
        return Result<void>::Ok();
    }
    return Result<void>::Err(ErrorCode::InvalidData,
                             "Scene visual review does not support Inspector property edits",
                             ErrorSubsystem::Editor);
}

auto SceneVisualReview::Apply(std::span<const SceneHierarchyIntent> intents)
    -> Result<void> {
    auto next = *this;
    for (const auto& intent : intents) {
        DUCT_TRY(next.ApplyOne(intent));
    }
    DUCT_TRY(ValidateSceneHierarchyModel(next.Model()));
    *this = std::move(next);
    return Result<void>::Ok();
}

auto SceneVisualReview::ApplyOne(const SceneHierarchyIntent& intent) -> Result<void> {
    return std::visit(
        [this](const auto& value) -> Result<void> {
            using Intent = std::decay_t<decltype(value)>;
            if constexpr (std::is_same_v<Intent, SelectSceneHierarchyTabIntent>) {
                if (value.tab != SceneHierarchyTab::Scene) {
                    return Result<void>::Err(
                        ErrorCode::InvalidData,
                        "Scene visual review supports only the Scene hierarchy tab",
                        ErrorSubsystem::Editor);
                }
            } else if constexpr (std::is_same_v<Intent, SetSceneHierarchyFilterIntent>) {
                if (value.filter.size() > kMaximumFilterLength) {
                    return Result<void>::Err(ErrorCode::InvalidData,
                                             "Scene visual-review filter is too long",
                                             ErrorSubsystem::Editor);
                }
                filter_ = value.filter;
                scrollOffset_ = 0.0F;
            } else if constexpr (std::is_same_v<Intent, SelectSceneHierarchyRowIntent>) {
                auto* row = FindRow(rows_, value.key);
                if (row == nullptr) {
                    return UnknownRow();
                }
                if (!row->selectable) {
                    return Result<void>::Err(ErrorCode::InvalidData,
                                             "Scene visual review cannot select this hierarchy row",
                                             ErrorSubsystem::Editor);
                }
                for (auto& candidate : rows_) {
                    candidate.selected = false;
                }
                row->selected = true;
            } else if constexpr (std::is_same_v<Intent, SetSceneHierarchyRowExpandedIntent>) {
                auto* row = FindRow(rows_, value.key);
                if (row == nullptr) {
                    return UnknownRow();
                }
                if (!row->expandable) {
                    return Result<void>::Err(
                        ErrorCode::InvalidData,
                        "Scene visual review cannot expand a hierarchy leaf row",
                        ErrorSubsystem::Editor);
                }
                row->expanded = value.expanded;
            } else if constexpr (std::is_same_v<Intent, SetSceneHierarchyRowVisibleIntent>) {
                auto* row = FindRow(rows_, value.key);
                if (row == nullptr) {
                    return UnknownRow();
                }
                if (!row->visibilityActionEnabled) {
                    return Result<void>::Err(
                        ErrorCode::InvalidData,
                        "Scene visual review visibility action is unavailable for this row",
                        ErrorSubsystem::Editor);
                }
                row->visible = value.visible;
            } else if constexpr (std::is_same_v<Intent, SetSceneHierarchyRowLockedIntent>) {
                auto* row = FindRow(rows_, value.key);
                if (row == nullptr) {
                    return UnknownRow();
                }
                if (!row->lockActionEnabled) {
                    return Result<void>::Err(
                        ErrorCode::InvalidData,
                        "Scene visual review lock action is unavailable for this row",
                        ErrorSubsystem::Editor);
                }
                row->locked = value.locked;
            } else if constexpr (std::is_same_v<Intent, SetSceneHierarchyScrollIntent>) {
                if (!std::isfinite(value.offset) || value.offset < 0.0F) {
                    return Result<void>::Err(ErrorCode::InvalidData,
                                             "Scene visual-review scroll is invalid",
                                             ErrorSubsystem::Editor);
                }
                scrollOffset_ = value.offset;
            }
            return Result<void>::Ok();
        },
        intent);
}

} // namespace duct::editor
