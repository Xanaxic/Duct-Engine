#include "editor_scene_visual_review.h"
#include "editor-app/app/product/interaction/editor_selection_controller.h"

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

[[nodiscard]] auto FindRow(std::vector<hierarchy::RowModel>& rows, UiKey key)
    -> hierarchy::RowModel* {
    const auto found =
        std::find_if(rows.begin(), rows.end(), [key](const auto& row) { return row.key == key; });
    return found == rows.end() ? nullptr : &*found;
}

[[nodiscard]] auto BuildInspectorSections() -> std::vector<inspector::SectionModel> {
    static constexpr std::array kEnumOptions{
        inspector::EnumOptionModel{.label = "Opaque", .rawValue = 0},
        inspector::EnumOptionModel{.label = "Masked", .rawValue = 1},
        inspector::EnumOptionModel{.label = "Translucent", .rawValue = 2},
    };
    static constexpr std::array kMobilityOptions{
        inspector::EnumOptionModel{.label = "Static", .rawValue = 1},
        inspector::EnumOptionModel{.label = "Movable", .rawValue = 0},
    };
    static constexpr std::array kTags{
        inspector::TagModel{.label = "Architecture", .width = 82.0F},
        inspector::TagModel{.label = "Review", .width = 52.0F},
    };
    static constexpr std::array<inspector::RowModel, 4> kTransformRows{
        inspector::Float3RowModel{.key = UiKey{1000},
                                  .label = "Position",
                                  .value = {4.5F, 0.0F, -2.25F},
                                  .access = inspector::PropertyAccess::ReadOnly},
        inspector::Float3RowModel{.key = UiKey{1001},
                                  .label = "Rotation",
                                  .value = {0.0F, 45.0F, 0.0F},
                                  .access = inspector::PropertyAccess::ReadOnly},
        inspector::Float3RowModel{.key = UiKey{1002},
                                  .label = "Scale",
                                  .value = {1.0F, 1.0F, 1.0F},
                                  .access = inspector::PropertyAccess::ReadOnly},
        inspector::EnumRowModel{.key = UiKey{1003},
                                .label = "Mobility",
                                .options = kMobilityOptions,
                                .rawValue = 1,
                                .access = inspector::PropertyAccess::ReadOnly,
                                .presentation = inspector::EnumPresentation::Segments},
    };
    static constexpr std::array<inspector::RowModel, 5> kRenderingRows{
        inspector::BoolRowModel{.key = UiKey{1010},
                                .label = "Visible",
                                .checked = true,
                                .access = inspector::PropertyAccess::ReadOnly},
        inspector::IntegerRowModel{.key = UiKey{1011},
                                   .label = "Render Layer",
                                   .value = 2,
                                   .access = inspector::PropertyAccess::ReadOnly},
        inspector::FloatRowModel{.key = UiKey{1012},
                                 .label = "Roughness",
                                 .value = 0.42F,
                                 .access = inspector::PropertyAccess::ReadOnly},
        inspector::EnumRowModel{.key = UiKey{1013},
                                .label = "Blend Mode",
                                .options = kEnumOptions,
                                .rawValue = 0,
                                .access = inspector::PropertyAccess::ReadOnly},
        inspector::AssetRowModel{.label = "Material",
                                 .value = "M_PaintedSteel_Worn",
                                 .thumbnail = inspector::ThumbnailKind::Material},
    };
    static constexpr std::array<inspector::RowModel, 1> kMetadataRows{
        inspector::TagsRowModel{.label = "Tags", .tags = kTags},
    };
    return {
        inspector::SectionModel{.key = UiKey{1100},
                                .title = "TRANSFORM",
                                .bodySurfaceHeight = 105.0F,
                                .rows = kTransformRows},
        inspector::SectionModel{.key = UiKey{1101},
                                .title = "RENDERING",
                                .bodySurfaceHeight = 151.0F,
                                .rows = kRenderingRows},
        inspector::SectionModel{.key = UiKey{1102},
                                .title = "METADATA",
                                .bodySurfaceHeight = 52.0F,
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
         .kind = hierarchy::RowKind::SceneRoot,
         .expandable = true,
         .expanded = true,
         .visibilityActionEnabled = false,
         .lockActionEnabled = false},
        {.key = UiKey{101},
         .label = "World",
         .depth = 1,
         .kind = hierarchy::RowKind::Collection,
         .expandable = true,
         .expanded = true},
        {.key = UiKey{102},
         .label = "Environment",
         .depth = 2,
         .kind = hierarchy::RowKind::Collection,
         .expandable = true,
         .expanded = true},
        {.key = UiKey{103}, .label = "Sunlight", .depth = 3, .kind = hierarchy::RowKind::Light},
        {.key = UiKey{104},
         .label = "Sky and Fog",
         .depth = 3,
         .kind = hierarchy::RowKind::Environment,
         .locked = true},
        {.key = UiKey{105},
         .label = "Architecture",
         .depth = 2,
         .kind = hierarchy::RowKind::Collection,
         .expandable = true,
         .expanded = true},
        {.key = UiKey{106},
         .label = "Main Hall",
         .depth = 3,
         .kind = hierarchy::RowKind::Geometry,
         .selected = true},
        {.key = UiKey{107},
         .label = "Entrance Props",
         .depth = 3,
         .kind = hierarchy::RowKind::Prefab},
        {.key = UiKey{108},
         .label = "Diagnostic Lights",
         .depth = 3,
         .kind = hierarchy::RowKind::Light,
         .visible = false},
        {.key = UiKey{109},
         .label = "Gameplay",
         .depth = 1,
         .kind = hierarchy::RowKind::Collection,
         .expandable = true,
         .expanded = true},
        {.key = UiKey{110},
         .label = "Cameras",
         .depth = 2,
         .kind = hierarchy::RowKind::Collection,
         .expandable = true,
         .expanded = true},
        {.key = UiKey{111},
         .label = "Cinematic Camera",
         .depth = 3,
         .kind = hierarchy::RowKind::Camera},
        {.key = UiKey{112},
         .label = "Player Start",
         .depth = 2,
         .identityIcon = ui_theme::EditorIconRole::EditorPlayerStart},
        {.key = UiKey{113},
         .label = "UI",
         .depth = 1,
         .kind = hierarchy::RowKind::Collection,
         .expandable = true,
         .expanded = true},
        {.key = UiKey{114},
         .label = "HUD Anchor",
         .depth = 2,
         .identityIcon = ui_theme::EditorIconRole::EditorHudAnchor},
        {.key = UiKey{115},
         .label = "Audio",
         .depth = 1,
         .kind = hierarchy::RowKind::Collection,
         .expandable = true,
         .expanded = true},
        {.key = UiKey{116},
         .label = "Ambience",
         .depth = 2,
         .identityIcon = ui_theme::EditorIconRole::EditorAmbience},
    };
    for (const auto& row : review.rows_) {
        if (row.selected) {
            review.primaryRow_ = row.key;
        }
    }
    review.inspectorSections_ = BuildInspectorSections();
    DUCT_TRY(hierarchy::ValidateModel(review.Model()));
    DUCT_TRY(inspector::ValidateModel(review.InspectorModel()));
    return Result<SceneVisualReview>::Ok(std::move(review));
}

auto SceneVisualReview::Model() const noexcept -> hierarchy::Model {
    return {.activeTab = hierarchy::Tab::Scene,
            .tabEnabled = {true, false, false},
            .rows = rows_,
            .filter = filter_,
            .scrollOffset = scrollOffset_};
}

auto SceneVisualReview::InspectorModel() const noexcept -> inspector::Model {
    const auto selected =
        std::find_if(rows_.begin(), rows_.end(), [](const auto& row) { return row.selected; });
    const std::string_view selectedName =
        selected != rows_.end() ? selected->label : std::string_view{"Review Object"};
    const auto kind = selected != rows_.end() ? selected->kind : hierarchy::RowKind::Object;
    const auto icon = selected != rows_.end() ? hierarchy::IconForRow(*selected)
                                              : ui_theme::EditorIconRole::EditorObject;
    return {.identity = {.name = selectedName,
                         .typeLabel = kind == hierarchy::RowKind::Geometry ? "Static Mesh Actor"
                                                                           : "Scene Entity",
                         .status = "Review",
                         .icon = icon},
            .sections = inspectorSections_,
            .scrollOffset = inspectorScrollOffset_};
}

auto SceneVisualReview::ApplyInspector(std::span<const inspector::Intent> intents) -> Result<void> {
    auto next = *this;
    for (const auto& intent : intents) {
        DUCT_TRY(next.ApplyInspectorOne(intent));
    }
    DUCT_TRY(inspector::ValidateModel(next.InspectorModel()));
    *this = std::move(next);
    return Result<void>::Ok();
}

auto SceneVisualReview::ApplyInspectorOne(const inspector::Intent& intent) -> Result<void> {
    if (const auto* expanded = std::get_if<inspector::SetSectionExpandedIntent>(&intent)) {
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
    if (const auto* scroll = std::get_if<inspector::SetScrollIntent>(&intent)) {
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

auto SceneVisualReview::Apply(std::span<const hierarchy::Intent> intents) -> Result<void> {
    auto next = *this;
    for (const auto& intent : intents) {
        DUCT_TRY(next.ApplyOne(intent));
    }
    DUCT_TRY(hierarchy::ValidateModel(next.Model()));
    *this = std::move(next);
    return Result<void>::Ok();
}

auto SceneVisualReview::ApplyOne(const hierarchy::Intent& intent) -> Result<void> {
    return std::visit(
        [this](const auto& value) -> Result<void> {
            using Intent = std::decay_t<decltype(value)>;
            if constexpr (std::is_same_v<Intent, hierarchy::SelectTabIntent>) {
                if (value.tab != hierarchy::Tab::Scene) {
                    return Result<void>::Err(
                        ErrorCode::InvalidData,
                        "Scene visual review supports only the Scene hierarchy tab",
                        ErrorSubsystem::Editor);
                }
            } else if constexpr (std::is_same_v<Intent, hierarchy::SetFilterIntent>) {
                if (value.filter.size() > kMaximumFilterLength) {
                    return Result<void>::Err(ErrorCode::InvalidData,
                                             "Scene visual-review filter is too long",
                                             ErrorSubsystem::Editor);
                }
                filter_ = value.filter;
                scrollOffset_ = 0.0F;
            } else if constexpr (std::is_same_v<Intent, hierarchy::SelectRowIntent>) {
                auto* row = FindRow(rows_, value.key);
                if (row == nullptr) {
                    return Result<void>::Err(
                        ErrorCode::InvalidData,
                        "Scene visual review received an unknown hierarchy row",
                        ErrorSubsystem::Editor);
                }
                if (!row->selectable) {
                    return Result<void>::Err(ErrorCode::InvalidData,
                                             "Scene visual review cannot select this hierarchy row",
                                             ErrorSubsystem::Editor);
                }
                const auto mode = SelectionModeFromModifiers(value.ctrl, value.shift);
                if (mode == SelectionMode::Replace) {
                    for (auto& candidate : rows_) {
                        candidate.selected = false;
                    }
                } else if (mode == SelectionMode::Extend) {
                    DUCT_TRY_ASSIGN(auto visible, hierarchy::ProjectRows(Model()));
                    std::optional<std::size_t> anchor;
                    std::optional<std::size_t> clicked;
                    for (std::size_t index = 0; index < visible.size(); ++index) {
                        if (rows_[visible[index]].key == primaryRow_) {
                            anchor = index;
                        }
                        if (rows_[visible[index]].key == value.key) {
                            clicked = index;
                        }
                    }
                    if (anchor.has_value() && clicked.has_value()) {
                        for (std::size_t index = std::min(*anchor, *clicked);
                             index <= std::max(*anchor, *clicked); ++index) {
                            auto& candidate = rows_[visible[index]];
                            candidate.selected = candidate.selected || candidate.selectable;
                        }
                    }
                }
                if (mode == SelectionMode::Toggle && row->selected) {
                    row->selected = false;
                    if (primaryRow_ == row->key) {
                        primaryRow_ = {};
                        for (const auto& candidate : rows_) {
                            if (candidate.selected) {
                                primaryRow_ = candidate.key;
                                break;
                            }
                        }
                    }
                } else {
                    row->selected = true;
                    primaryRow_ = row->key;
                }
            } else if constexpr (std::is_same_v<Intent, hierarchy::SetRowExpandedIntent>) {
                auto* row = FindRow(rows_, value.key);
                if (row == nullptr) {
                    return Result<void>::Err(
                        ErrorCode::InvalidData,
                        "Scene visual review received an unknown hierarchy row",
                        ErrorSubsystem::Editor);
                }
                if (!row->expandable) {
                    return Result<void>::Err(
                        ErrorCode::InvalidData,
                        "Scene visual review cannot expand a hierarchy leaf row",
                        ErrorSubsystem::Editor);
                }
                row->expanded = value.expanded;
            } else if constexpr (std::is_same_v<Intent, hierarchy::SetRowVisibleIntent>) {
                auto* row = FindRow(rows_, value.key);
                if (row == nullptr) {
                    return Result<void>::Err(
                        ErrorCode::InvalidData,
                        "Scene visual review received an unknown hierarchy row",
                        ErrorSubsystem::Editor);
                }
                if (!row->visibilityActionEnabled) {
                    return Result<void>::Err(
                        ErrorCode::InvalidData,
                        "Scene visual review visibility action is unavailable for this row",
                        ErrorSubsystem::Editor);
                }
                row->visible = value.visible;
            } else if constexpr (std::is_same_v<Intent, hierarchy::SetRowLockedIntent>) {
                auto* row = FindRow(rows_, value.key);
                if (row == nullptr) {
                    return Result<void>::Err(
                        ErrorCode::InvalidData,
                        "Scene visual review received an unknown hierarchy row",
                        ErrorSubsystem::Editor);
                }
                if (!row->lockActionEnabled) {
                    return Result<void>::Err(
                        ErrorCode::InvalidData,
                        "Scene visual review lock action is unavailable for this row",
                        ErrorSubsystem::Editor);
                }
                row->locked = value.locked;
            } else if constexpr (std::is_same_v<Intent, hierarchy::SetScrollIntent>) {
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
