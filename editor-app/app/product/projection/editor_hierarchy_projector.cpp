#include "editor-app/app/product/projection/editor_hierarchy_projector.h"
#include "editor-app/app/product/projection/editor_light_identity.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/ecs/world.h"
#include "engine/scene/components/irradiance_volume.h"
#include "engine/scene/components/light.h"
#include "engine/scene/components/reflection_probe.h"
#include "engine/scene/components/scene_id.h"
#include "engine/scene/scene_world.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace duct::editor {

namespace {

struct EntityRecord {
    ecs::EntityHandle handle{};
    core::SceneEntityId id{};
};

[[nodiscard]] auto SceneIdLess(core::SceneEntityId left, core::SceneEntityId right) noexcept
    -> bool {
    return left.hi < right.hi || (left.hi == right.hi && left.lo < right.lo);
}

} // namespace

auto ValidateHierarchyUiState(const HierarchyUiState& state) -> Result<void> {
    if (state.activeTab != hierarchy::Tab::Scene || !std::isfinite(state.scrollOffset) ||
        state.scrollOffset < 0.0F) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "Product hierarchy state requires the real Scene tab and a finite scroll offset",
            ErrorSubsystem::Editor);
    }
    if (std::any_of(state.collapsedEntities.begin(), state.collapsedEntities.end(),
                    [](core::SceneEntityId id) { return id.IsNull(); })) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Product hierarchy collapsed state contains a null entity id",
                                 ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

auto HierarchyProjection::Project(const HierarchyProjectorInput& input)
    -> Result<HierarchyProjection> {
    if (input.sceneWorld == nullptr || input.uiState == nullptr || input.frame.frameSerial == 0 ||
        input.frame.activeDocumentName.empty()) {
        return Result<HierarchyProjection>::Err(
            ErrorCode::InvalidData,
            "Hierarchy projection requires a live scene, frame, document, and UI state",
            ErrorSubsystem::Editor);
    }
    if (input.capabilities.layers || input.capabilities.selectionSets) {
        return Result<HierarchyProjection>::Err(
            ErrorCode::InvalidData,
            "Hierarchy capability was enabled without a product backend implementation",
            ErrorSubsystem::Editor);
    }
    DUCT_TRY(ValidateHierarchyUiState(*input.uiState));

    HierarchyProjection projection;
    projection.activeTab_ = input.uiState->activeTab;
    projection.tabEnabled_ = {true, input.capabilities.layers, input.capabilities.selectionSets};
    projection.filter_ = input.uiState->filter;
    projection.scrollOffset_ = input.uiState->scrollOffset;

    std::vector<EntityRecord> entities;
    input.sceneWorld->GetWorld().ForEachEntityWith<const scene::SceneId>(
        [&entities](ecs::EntityHandle handle, const scene::SceneId& sceneId) {
            if (!sceneId.value.IsNull()) {
                entities.push_back({.handle = handle, .id = sceneId.value});
            }
        });
    std::sort(entities.begin(), entities.end(),
              [](const EntityRecord& left, const EntityRecord& right) {
                  return SceneIdLess(left.id, right.id);
              });

    std::unordered_map<ecs::EntityHandle, core::SceneEntityId, ecs::EntityHandle::Hash> idsByHandle;
    idsByHandle.reserve(entities.size());
    for (const EntityRecord& entity : entities) {
        if (!idsByHandle.emplace(entity.handle, entity.id).second) {
            return Result<HierarchyProjection>::Err(
                ErrorCode::InvalidData, "Hierarchy projection encountered duplicate entities",
                ErrorSubsystem::Editor);
        }
    }

    projection.rowStorage_.push_back({
        .key = UiKey{1},
        .address = {.kind = HierarchyAddressKind::SceneRoot},
        .label = std::string(input.frame.activeDocumentName),
        .kind = hierarchy::RowKind::SceneRoot,
        .expandable = !entities.empty(),
        .expanded = !entities.empty() && input.uiState->sceneRootExpanded,
        .selectable = false,
    });

    std::vector<EntityRecord> roots;
    roots.reserve(entities.size());
    for (const EntityRecord& entity : entities) {
        const auto parent = input.sceneWorld->GetParent(entity.handle);
        if (!parent.has_value()) {
            roots.push_back(entity);
            continue;
        }
        if (!idsByHandle.contains(*parent)) {
            return Result<HierarchyProjection>::Err(
                ErrorCode::InvalidData,
                "Hierarchy projection encountered a parent without persistent scene identity",
                ErrorSubsystem::Editor);
        }
    }

    std::unordered_set<core::SceneEntityId, core::SceneEntityIdHash> visited;
    std::uint64_t nextKey = 2;
    std::function<Result<void>(const EntityRecord&, std::size_t)> appendEntity;
    appendEntity = [&](const EntityRecord& record, std::size_t depth) -> Result<void> {
        if (!visited.insert(record.id).second) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Hierarchy projection encountered a hierarchy cycle",
                                     ErrorSubsystem::Editor);
        }

        const auto childHandles = input.sceneWorld->GetChildren(record.handle);
        std::vector<EntityRecord> children;
        children.reserve(childHandles.size());
        for (ecs::EntityHandle child : childHandles) {
            const auto found = idsByHandle.find(child);
            if (found == idsByHandle.end()) {
                return Result<void>::Err(
                    ErrorCode::InvalidData,
                    "Hierarchy projection encountered a child without persistent scene identity",
                    ErrorSubsystem::Editor);
            }
            children.push_back({.handle = child, .id = found->second});
        }

        std::string label = input.sceneWorld->GetName(record.handle);
        if (label.empty()) {
            label = FallbackEntityLabel(record.id);
        }
        const auto* edit = !input.readOnly && input.uiState->nameEdit &&
                                   input.uiState->nameEdit->entity == record.id
                               ? &*input.uiState->nameEdit
                               : nullptr;
        const auto light = LightIdentityIcon(input.sceneWorld->GetWorld(), record.handle);
        projection.rowStorage_.push_back({
            .key = UiKey{nextKey++},
            .address = {.kind = HierarchyAddressKind::Entity, .entity = record.id},
            .label = std::move(label),
            .depth = depth,
            .kind =
                light == ui_theme::EditorIconRole::EditorAreaLight
                    ? hierarchy::RowKind::RectangleLight
                : light == ui_theme::EditorIconRole::EditorSpotLight ? hierarchy::RowKind::SpotLight
                : light == ui_theme::EditorIconRole::EditorPointLight
                    ? hierarchy::RowKind::PointLight
                : light ? hierarchy::RowKind::Light
                : input.sceneWorld->GetWorld().HasComponent<scene::ReflectionProbe>(record.handle)
                    ? hierarchy::RowKind::ReflectionProbe
                : input.sceneWorld->GetWorld().HasComponent<scene::IrradianceVolume>(record.handle)
                    ? hierarchy::RowKind::IrradianceVolume
                    : hierarchy::RowKind::Object,
            .expandable = !children.empty(),
            .expanded = !children.empty() && !input.uiState->collapsedEntities.contains(record.id),
            .selected =
                std::find(input.frame.selectedEntities.begin(), input.frame.selectedEntities.end(),
                          record.id) != input.frame.selectedEntities.end(),
            .visible = input.hidden == nullptr || !input.hidden->contains(record.id),
            .locked = input.locked != nullptr && input.locked->contains(record.id),
            .selectable = !input.readOnly,
            .visibilityActionEnabled = input.capabilities.visibility && !input.readOnly,
            .lockActionEnabled = input.capabilities.locking && !input.readOnly,
            .editing = edit != nullptr,
            .editingName = edit ? edit->draft : std::string{},
            .editingFocus = edit && edit->focusRequested,
        });
        for (const EntityRecord& child : children) {
            DUCT_TRY(appendEntity(child, depth + 1));
        }
        return Result<void>::Ok();
    };

    for (const EntityRecord& root : roots) {
        DUCT_TRY(appendEntity(root, 1));
    }
    if (visited.size() != entities.size()) {
        return Result<HierarchyProjection>::Err(
            ErrorCode::InvalidData,
            "Hierarchy projection found entities disconnected by an invalid hierarchy",
            ErrorSubsystem::Editor);
    }

    projection.RebuildViews();
    DUCT_TRY(hierarchy::ValidateModel(projection.model_));
    return Result<HierarchyProjection>::Ok(std::move(projection));
}

HierarchyProjection::HierarchyProjection(HierarchyProjection&& other) noexcept
    : activeTab_(other.activeTab_), tabEnabled_(other.tabEnabled_),
      filter_(std::move(other.filter_)), scrollOffset_(other.scrollOffset_),
      rowStorage_(std::move(other.rowStorage_)) {
    RebuildViews();
}

auto HierarchyProjection::operator=(HierarchyProjection&& other) noexcept -> HierarchyProjection& {
    if (this == &other) {
        return *this;
    }
    activeTab_ = other.activeTab_;
    tabEnabled_ = other.tabEnabled_;
    filter_ = std::move(other.filter_);
    scrollOffset_ = other.scrollOffset_;
    rowStorage_ = std::move(other.rowStorage_);
    RebuildViews();
    return *this;
}

void HierarchyProjection::RebuildViews() {
    rows_.clear();
    rows_.reserve(rowStorage_.size());
    for (const RowStorage& row : rowStorage_) {
        rows_.push_back({
            .key = row.key,
            .label = row.label,
            .depth = row.depth,
            .kind = row.kind,
            .expandable = row.expandable,
            .expanded = row.expanded,
            .selected = row.selected,
            .visible = row.visible,
            .locked = row.locked,
            .selectable = row.selectable,
            .visibilityActionEnabled = row.visibilityActionEnabled,
            .lockActionEnabled = row.lockActionEnabled,
            .editing = row.editing,
            .editingName = row.editingName,
            .editingFocus = row.editingFocus,
        });
    }
    model_ = {.activeTab = activeTab_,
              .tabEnabled = tabEnabled_,
              .rows = rows_,
              .filter = filter_,
              .scrollOffset = scrollOffset_};
}

auto HierarchyProjection::Model() const noexcept -> const hierarchy::Model& {
    return model_;
}

auto HierarchyProjection::Resolve(UiKey key) const -> Result<HierarchyAddress> {
    const auto found = std::find_if(rowStorage_.begin(), rowStorage_.end(),
                                    [key](const RowStorage& row) { return row.key == key; });
    if (found == rowStorage_.end()) {
        return Result<HierarchyAddress>::Err(ErrorCode::InvalidData,
                                             "Hierarchy intent references an unknown UI key",
                                             ErrorSubsystem::Editor);
    }
    return Result<HierarchyAddress>::Ok(found->address);
}

} // namespace duct::editor
