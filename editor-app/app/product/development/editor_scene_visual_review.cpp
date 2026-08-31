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

[[nodiscard]] auto FindRow(std::vector<EditorSceneHierarchyRowModel>& rows, EditorUiKey key)
    -> EditorSceneHierarchyRowModel* {
    const auto found =
        std::find_if(rows.begin(), rows.end(), [key](const auto& row) { return row.key == key; });
    return found == rows.end() ? nullptr : &*found;
}

[[nodiscard]] auto UnknownRow() -> Result<void> {
    return Result<void>::Err(ErrorCode::InvalidData,
                             "Scene visual review received an unknown hierarchy row",
                             ErrorSubsystem::Editor);
}

[[nodiscard]] auto BuildInspectorSections() -> std::vector<EditorInspectorSectionModel> {
    static constexpr std::array kEnumOptions{
        EditorInspectorEnumOptionModel{.label = "Opaque", .rawValue = 0},
        EditorInspectorEnumOptionModel{.label = "Masked", .rawValue = 1},
        EditorInspectorEnumOptionModel{.label = "Translucent", .rawValue = 2},
    };
    static constexpr std::array<std::string_view, 3> kMobilityOptions{"Static", "Stationary",
                                                                      "Movable"};
    static constexpr std::array kTags{
        EditorInspectorTagModel{.label = "Architecture", .width = 82.0F},
        EditorInspectorTagModel{.label = "Review", .width = 52.0F},
    };
    static constexpr std::array<EditorInspectorRowModel, 3> kTransformRows{
        EditorInspectorFloat3RowModel{.key = EditorUiKey{1000},
                                      .label = "Position",
                                      .value = {4.5F, 0.0F, -2.25F},
                                      .access = EditorInspectorPropertyAccess::ReadOnly},
        EditorInspectorFloat3RowModel{.key = EditorUiKey{1001},
                                      .label = "Rotation",
                                      .value = {0.0F, 45.0F, 0.0F},
                                      .access = EditorInspectorPropertyAccess::ReadOnly},
        EditorInspectorFloat3RowModel{.key = EditorUiKey{1002},
                                      .label = "Scale",
                                      .value = {1.0F, 1.0F, 1.0F},
                                      .access = EditorInspectorPropertyAccess::ReadOnly},
    };
    static constexpr std::array<EditorInspectorRowModel, 5> kRenderingRows{
        EditorInspectorBoolRowModel{.key = EditorUiKey{1010},
                                    .label = "Visible",
                                    .checked = true,
                                    .access = EditorInspectorPropertyAccess::ReadOnly},
        EditorInspectorIntegerRowModel{.key = EditorUiKey{1011},
                                       .label = "Render Layer",
                                       .value = 2,
                                       .access = EditorInspectorPropertyAccess::ReadOnly},
        EditorInspectorFloatRowModel{.key = EditorUiKey{1012},
                                     .label = "Roughness",
                                     .value = 0.42F,
                                     .access = EditorInspectorPropertyAccess::ReadOnly},
        EditorInspectorEnumRowModel{.key = EditorUiKey{1013},
                                    .label = "Blend Mode",
                                    .options = kEnumOptions,
                                    .rawValue = 0,
                                    .access = EditorInspectorPropertyAccess::ReadOnly},
        EditorInspectorAssetRowModel{.label = "Material",
                                     .value = "M_PaintedSteel_Worn",
                                     .thumbnail = EditorInspectorThumbnailKind::Material},
    };
    static constexpr std::array<EditorInspectorRowModel, 2> kMetadataRows{
        EditorInspectorSegmentedRowModel{
            .label = "Mobility", .options = kMobilityOptions, .selectedIndex = 0},
        EditorInspectorTagsRowModel{.label = "Tags", .tags = kTags},
    };
    return {
        EditorInspectorSectionModel{.key = EditorUiKey{1100},
                                    .title = "TRANSFORM",
                                    .bodySurfaceHeight = 81.0F,
                                    .rows = kTransformRows},
        EditorInspectorSectionModel{.key = EditorUiKey{1101},
                                    .title = "RENDERING",
                                    .bodySurfaceHeight = 151.0F,
                                    .rows = kRenderingRows},
        EditorInspectorSectionModel{.key = EditorUiKey{1102},
                                    .title = "METADATA",
                                    .bodySurfaceHeight = 58.0F,
                                    .rows = kMetadataRows},
    };
}

} // namespace

auto EditorSceneVisualReview::Create() -> Result<EditorSceneVisualReview> {
    EditorSceneVisualReview review;
    review.rows_ = {
        {.key = EditorUiKey{100},
         .label = "Forge Workspace",
         .depth = 0,
         .kind = EditorSceneHierarchyRowKind::SceneRoot,
         .expandable = true,
         .expanded = true,
         .visibilityActionEnabled = false,
         .lockActionEnabled = false},
        {.key = EditorUiKey{101},
         .label = "World",
         .depth = 1,
         .kind = EditorSceneHierarchyRowKind::Collection,
         .expandable = true,
         .expanded = true},
        {.key = EditorUiKey{102},
         .label = "Environment",
         .depth = 2,
         .kind = EditorSceneHierarchyRowKind::Collection,
         .expandable = true,
         .expanded = true},
        {.key = EditorUiKey{103},
         .label = "Sunlight",
         .depth = 3,
         .kind = EditorSceneHierarchyRowKind::Light},
        {.key = EditorUiKey{104},
         .label = "Sky and Fog",
         .depth = 3,
         .kind = EditorSceneHierarchyRowKind::Object,
         .locked = true},
        {.key = EditorUiKey{105},
         .label = "Architecture",
         .depth = 2,
         .kind = EditorSceneHierarchyRowKind::Collection,
         .expandable = true,
         .expanded = true},
        {.key = EditorUiKey{106},
         .label = "Main Hall",
         .depth = 3,
         .kind = EditorSceneHierarchyRowKind::Geometry,
         .selected = true},
        {.key = EditorUiKey{107},
         .label = "Entrance Props",
         .depth = 3,
         .kind = EditorSceneHierarchyRowKind::Prefab},
        {.key = EditorUiKey{108},
         .label = "Diagnostic Lights",
         .depth = 3,
         .kind = EditorSceneHierarchyRowKind::Light,
         .visible = false},
        {.key = EditorUiKey{109},
         .label = "Gameplay",
         .depth = 1,
         .kind = EditorSceneHierarchyRowKind::Collection,
         .expandable = true,
         .expanded = true},
        {.key = EditorUiKey{110},
         .label = "Cameras",
         .depth = 2,
         .kind = EditorSceneHierarchyRowKind::Collection,
         .expandable = true,
         .expanded = true},
        {.key = EditorUiKey{111},
         .label = "Cinematic Camera",
         .depth = 3,
         .kind = EditorSceneHierarchyRowKind::Object},
        {.key = EditorUiKey{112},
         .label = "Player Start",
         .depth = 2,
         .kind = EditorSceneHierarchyRowKind::Object},
        {.key = EditorUiKey{113},
         .label = "UI",
         .depth = 1,
         .kind = EditorSceneHierarchyRowKind::Collection,
         .expandable = true,
         .expanded = true},
        {.key = EditorUiKey{114},
         .label = "HUD Anchor",
         .depth = 2,
         .kind = EditorSceneHierarchyRowKind::Object},
        {.key = EditorUiKey{115},
         .label = "Audio",
         .depth = 1,
         .kind = EditorSceneHierarchyRowKind::Collection,
         .expandable = true,
         .expanded = true},
        {.key = EditorUiKey{116},
         .label = "Ambience",
         .depth = 2,
         .kind = EditorSceneHierarchyRowKind::Object},
    };
    review.inspectorSections_ = BuildInspectorSections();
    DUCT_TRY(ValidateEditorSceneHierarchyModel(review.Model()));
    DUCT_TRY(ValidateEditorInspectorModel(review.InspectorModel()));
    return Result<EditorSceneVisualReview>::Ok(std::move(review));
}

auto EditorSceneVisualReview::Model() const noexcept -> EditorSceneHierarchyModel {
    return {.activeTab = EditorSceneHierarchyTab::Scene,
            .tabEnabled = {true, false, false},
            .rows = rows_,
            .filter = filter_,
            .scrollOffset = scrollOffset_};
}

auto EditorSceneVisualReview::InspectorModel() const noexcept -> EditorInspectorModel {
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

auto EditorSceneVisualReview::ApplyInspector(std::span<const EditorInspectorIntent> intents)
    -> Result<void> {
    auto next = *this;
    for (const auto& intent : intents) {
        DUCT_TRY(next.ApplyInspectorOne(intent));
    }
    DUCT_TRY(ValidateEditorInspectorModel(next.InspectorModel()));
    *this = std::move(next);
    return Result<void>::Ok();
}

auto EditorSceneVisualReview::ApplyInspectorOne(const EditorInspectorIntent& intent)
    -> Result<void> {
    if (const auto* expanded = std::get_if<EditorSetInspectorSectionExpandedIntent>(&intent)) {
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
    if (const auto* scroll = std::get_if<EditorSetInspectorScrollIntent>(&intent)) {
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

auto EditorSceneVisualReview::Apply(std::span<const EditorSceneHierarchyIntent> intents)
    -> Result<void> {
    auto next = *this;
    for (const auto& intent : intents) {
        DUCT_TRY(next.ApplyOne(intent));
    }
    DUCT_TRY(ValidateEditorSceneHierarchyModel(next.Model()));
    *this = std::move(next);
    return Result<void>::Ok();
}

auto EditorSceneVisualReview::ApplyOne(const EditorSceneHierarchyIntent& intent) -> Result<void> {
    return std::visit(
        [this](const auto& value) -> Result<void> {
            using Intent = std::decay_t<decltype(value)>;
            if constexpr (std::is_same_v<Intent, EditorSelectSceneHierarchyTabIntent>) {
                if (value.tab != EditorSceneHierarchyTab::Scene) {
                    return Result<void>::Err(
                        ErrorCode::InvalidData,
                        "Scene visual review supports only the Scene hierarchy tab",
                        ErrorSubsystem::Editor);
                }
            } else if constexpr (std::is_same_v<Intent, EditorSetSceneHierarchyFilterIntent>) {
                if (value.filter.size() > kMaximumFilterLength) {
                    return Result<void>::Err(ErrorCode::InvalidData,
                                             "Scene visual-review filter is too long",
                                             ErrorSubsystem::Editor);
                }
                filter_ = value.filter;
                scrollOffset_ = 0.0F;
            } else if constexpr (std::is_same_v<Intent, EditorSelectSceneHierarchyRowIntent>) {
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
            } else if constexpr (std::is_same_v<Intent, EditorSetSceneHierarchyRowExpandedIntent>) {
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
            } else if constexpr (std::is_same_v<Intent, EditorSetSceneHierarchyRowVisibleIntent>) {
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
            } else if constexpr (std::is_same_v<Intent, EditorSetSceneHierarchyRowLockedIntent>) {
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
            } else if constexpr (std::is_same_v<Intent, EditorSetSceneHierarchyScrollIntent>) {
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
