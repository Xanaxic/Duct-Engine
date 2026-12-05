#include "editor-app/app/product/interaction/editor_scene_edit_coordinator.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/core/identity/scene_entity_id.h"
#include "engine/core/log/log.h"
#include "engine/core/math/epsilon.h"
#include "engine/core/reflection/type_registry.h"
#include "engine/rendering/scene_renderer/builtin_assets.h"
#include "engine/scene/components/environment.h"
#include "engine/scene/components/irradiance_volume.h"
#include "engine/scene/components/ocean.h"
#include "engine/scene/components/reflection_probe.h"
#include "engine/scene/components/scene_id.h"
#include "engine/scene/components/transform.h"
#include "engine/scene/scene_world.h"
#include "engine/ui/editor_documents/create_entity_command.h"
#include "engine/ui/editor_documents/create_mesh_entity_command.h"
#include "engine/ui/editor_documents/delete_entity_command.h"
#include "engine/ui/editor_documents/rename_entity_command.h"
#include "engine/ui/editor_documents/reparent_entity_command.h"
#include "engine/ui/editor_documents/scene_entity_selection.h"
#include "engine/ui/editor_documents/scene_group_commands.h"
#include "engine/ui/editor_documents/set_trivial_reflected_property_command.h"
#include "engine/ui/editor_framework/edit_context.h"
#include "engine/ui/editor_framework/editor_composite_command.h"
#include "engine/ui/editor_framework/editor_document.h"
#include "engine/ui/editor_framework/editor_reflection_context.h"
#include "engine/ui/editor_tools/editor_tool.h"
#include "engine/ui/editor_tools/editor_tool_manager.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <string_view>
#include <unordered_set>
#include <utility>
#include <variant>
#include <vector>

namespace duct::editor {

namespace {

constexpr log::Category kLogCategory{"SceneEditCoordinator"};
constexpr std::string_view kNameWhitespace = " \t\r\n\f\v";

[[nodiscard]] auto ToolName(ToolId tool) -> std::string_view {
    switch (tool) {
    case ToolId::Select:
        return "select";
    case ToolId::Move:
        return "translate";
    case ToolId::Rotate:
        return "rotate";
    case ToolId::Scale:
        return "scale";
    case ToolId::Create:
        return "create";
    }
    return {};
}

[[nodiscard]] auto TransformIsFinite(const scene::Transform& transform) noexcept -> bool {
    return math::IsFinite(transform.position) && math::IsFinite(transform.rotation) &&
           math::IsFinite(transform.scale);
}

[[nodiscard]] auto TransformsNearlyEqual(const scene::Transform& left,
                                         const scene::Transform& right) noexcept -> bool {
    return math::NearlyEqual(left.position, right.position) &&
           math::NearlyEqual(left.rotation, right.rotation) &&
           math::NearlyEqual(left.scale, right.scale);
}

[[nodiscard]] auto ObservationCanBegin(const GizmoObservation& observation) noexcept -> bool {
    return observation.started && observation.usingGizmo && observation.available &&
           !observation.entityId.IsNull() && TransformIsFinite(observation.source) &&
           TransformIsFinite(observation.candidate);
}

[[nodiscard]] auto ResolveInspectorProperty(const InspectorPropertyAddress& address,
                                            const editor_framework::ReflectionContext& reflection)
    -> Result<core::PropertyInfo> {
    auto component = reflection.Types().GetComponentType(address.componentTypeHash);
    if (component.IsErr()) {
        return Result<core::PropertyInfo>::Err(std::move(component).TakeError());
    }
    const auto& properties = component.Unwrap().get().properties;
    const auto found = std::find_if(properties.begin(), properties.end(),
                                    [&address](const core::PropertyInfo& property) {
                                        return property.name == address.propertyName;
                                    });
    if (found == properties.end() || found->type != address.propertyType ||
        found->size != address.propertySize) {
        return Result<core::PropertyInfo>::Err(
            ErrorCode::InvalidData,
            "Inspector property address no longer matches the reflection contract",
            ErrorSubsystem::Editor);
    }
    if (!found->CanWrite()) {
        return Result<core::PropertyInfo>::Err(
            ErrorCode::InvalidData, "Inspector property is read-only", ErrorSubsystem::Editor);
    }
    return Result<core::PropertyInfo>::Ok(*found);
}

[[nodiscard]] auto ValidateInspectorValue(const core::PropertyInfo& property,
                                          const inspector::PropertyValue& value,
                                          const editor_framework::ReflectionContext& reflection,
                                          const math::float3* previousVector)
    -> Result<const void*> {
    switch (property.type) {
    case core::PropertyType::Bool:
        if (const auto* typed = std::get_if<bool>(&value)) {
            return Result<const void*>::Ok(typed);
        }
        break;
    case core::PropertyType::Int32:
        if (const auto* typed = std::get_if<std::int32_t>(&value)) {
            return Result<const void*>::Ok(typed);
        }
        break;
    case core::PropertyType::Float32:
        if (const auto* typed = std::get_if<float>(&value);
            typed != nullptr && std::isfinite(*typed)) {
            return Result<const void*>::Ok(typed);
        }
        break;
    case core::PropertyType::Float3:
        if (const auto* typed = std::get_if<math::float3>(&value)) {
            // A finite axis stays editable even if another axis is damaged. An edit may retain
            // an unchanged nonfinite component, but may never introduce or replace one.
            const auto acceptable = [](float candidate, float previous) {
                return std::isfinite(candidate) || std::bit_cast<std::uint32_t>(candidate) ==
                                                       std::bit_cast<std::uint32_t>(previous);
            };
            if (math::IsFinite(*typed) ||
                (previousVector && acceptable(typed->x, previousVector->x) &&
                 acceptable(typed->y, previousVector->y) &&
                 acceptable(typed->z, previousVector->z)))
                return Result<const void*>::Ok(typed);
        }
        break;
    case core::PropertyType::Quat:
        if (const auto* typed = std::get_if<math::Quat>(&value);
            typed != nullptr && math::IsFinite(*typed) &&
            math::Dot(*typed, *typed) > math::kEpsilon) {
            return Result<const void*>::Ok(typed);
        }
        break;
    case core::PropertyType::Enum:
        if (const auto* typed = std::get_if<std::uint64_t>(&value)) {
            auto enumType = reflection.Types().GetEnumType(property.enumHash);
            if (enumType.IsErr()) {
                return Result<const void*>::Err(std::move(enumType).TakeError());
            }
            const std::uint64_t canonical = core::CanonicalizeEnumRawValue(*typed, property.size);
            if (canonical != *typed || enumType.Unwrap().get().GetName(canonical).IsErr()) {
                return Result<const void*>::Err(ErrorCode::InvalidData,
                                                "Inspector enum value is not registered",
                                                ErrorSubsystem::Editor);
            }
            return Result<const void*>::Ok(typed);
        }
        break;
    default:
        return Result<const void*>::Err(
            ErrorCode::InvalidData,
            "Inspector property type has no undoable product writeback path",
            ErrorSubsystem::Editor);
    }
    return Result<const void*>::Err(ErrorCode::InvalidData,
                                    "Inspector property value type does not match reflection",
                                    ErrorSubsystem::Editor);
}

[[nodiscard]] auto AsPropertyEdit(const inspector::Intent& intent)
    -> const inspector::EditPropertyIntent* {
    return std::get_if<inspector::EditPropertyIntent>(&intent);
}

} // namespace

SceneEditCoordinator::SceneEditCoordinator(editor_framework::EditContext& editContext,
                                           SceneInteractionSession& interaction,
                                           SelectionController& selection) noexcept
    : editContext_(&editContext), interaction_(&interaction), selection_(&selection) {}

auto SceneEditCoordinator::SetToolSettings(const SceneToolSettings& settings) -> Result<void> {
    if ((settings.space != CoordinateSpace::World && settings.space != CoordinateSpace::Local) ||
        (settings.pivotPoint != PivotPoint::Median && settings.pivotPoint != PivotPoint::Active &&
         settings.pivotPoint != PivotPoint::Individual) ||
        settings.gridSizeIndex >= kSceneGridSizeOptions.size() ||
        settings.angleStepIndex >= kSceneAngleStepOptions.size()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Scene tool settings are outside their domain",
                                 ErrorSubsystem::Editor);
    }
    toolSettings_ = settings;
    return Result<void>::Ok();
}

auto SceneEditCoordinator::GizmoToolSettings() const noexcept -> GizmoSettings {
    const auto& settings = toolSettings_;
    return {
        .space = settings.space == CoordinateSpace::Local ? editor_widgets::GizmoMode::Local
                                                          : editor_widgets::GizmoMode::World,
        .translationStep =
            settings.gridSnap ? kSceneGridSizeOptions[settings.gridSizeIndex].step : 0.0F,
        .angleStepDegrees =
            settings.angleSnap ? kSceneAngleStepOptions[settings.angleStepIndex].step : 0.0F,
    };
}

void SceneEditCoordinator::SetToolManager(ToolManager* tools) noexcept {
    tools_ = tools;
}

void SceneEditCoordinator::SetActiveDocument(editor_framework::IDocument* document) noexcept {
    if (activeDocument_ != document) {
        ++documentGeneration_;
        pendingLockPulse_.reset();
    }
    activeDocument_ = document;
}

auto SceneEditCoordinator::DocumentGeneration() const noexcept -> std::uint64_t {
    return documentGeneration_;
}

auto SceneEditCoordinator::SelectionGeneration() const noexcept -> std::uint64_t {
    return selection_->Generation();
}

auto SceneEditCoordinator::HasActiveInteraction() const noexcept -> bool {
    return interaction_->IsActive();
}

auto SceneEditCoordinator::CancelActive(InteractionCancelReason reason) -> Result<void> {
    return interaction_->Cancel(reason);
}

void SceneEditCoordinator::BeginFrame() {
    interaction_->ResetHeartbeat();
    ownerFactsObserved_ = false;
    lastOwnerFacts_ = {};
}

auto SceneEditCoordinator::EndFrame() -> Result<void> {
    if (!interaction_->IsActive()) {
        return Result<void>::Ok();
    }
    const auto* identity = interaction_->Identity();
    if (identity != nullptr && identity->documentGeneration != documentGeneration_) {
        return CancelActive(InteractionCancelReason::DocumentChanging);
    }
    if (identity != nullptr && identity->selectionGeneration != selection_->Generation()) {
        return CancelActive(InteractionCancelReason::SelectionChanging);
    }
    if (interaction_->Kind() == InteractionKind::GizmoTransform) {
        if (!interaction_->OwnerObservedThisFrame()) {
            return CancelActive(InteractionCancelReason::OwnerNotObserved);
        }
        if (ownerFactsObserved_ && lastOwnerFacts_.navigationCaptured) {
            return CancelActive(InteractionCancelReason::PointerCaptureLost);
        }
        if (ownerFactsObserved_ && !lastOwnerFacts_.imageFocused) {
            return CancelActive(InteractionCancelReason::ViewportFocusLost);
        }
        return Result<void>::Ok();
    }
    if (interaction_->Kind() == InteractionKind::InspectorProperty &&
        !interaction_->OwnerObservedThisFrame()) {
        return CancelActive(InteractionCancelReason::OwnerNotObserved);
    }
    return Result<void>::Ok();
}

auto SceneEditCoordinator::AbortFrame(InteractionCancelReason reason) -> Result<void> {
    return CancelActive(reason);
}

auto SceneEditCoordinator::RequestSelection(const SelectionRequest& request) -> Result<void> {
    DUCT_TRY(selection_->Apply(request, editContext_->sceneWorld, *editContext_, *interaction_));
    if (request.source == SelectionSource::DocumentLifecycle) {
        hidden_.clear();
        locked_.clear();
    }
    return Result<void>::Ok();
}

auto SceneEditCoordinator::PrimarySceneEntity() const -> std::optional<core::SceneEntityId> {
    const auto& primary = editContext_->selection.primary;
    if (editContext_->sceneWorld == nullptr || !primary.has_value()) {
        return std::nullopt;
    }
    return editContext_->sceneWorld->GetSceneId(*primary);
}

auto SceneEditCoordinator::CanSelectSceneEntities() const -> bool {
    return editContext_->sceneWorld != nullptr &&
           editContext_->sceneWorld->GetWorld().HasEntitiesWith<const scene::SceneId>();
}

auto SceneEditCoordinator::CanDeselectAll() const noexcept -> bool {
    return editContext_->selection.HasSelection();
}

auto SceneEditCoordinator::SelectAll() -> Result<void> {
    return SelectSceneEntities(false);
}

auto SceneEditCoordinator::InvertSelection() -> Result<void> {
    return SelectSceneEntities(true);
}

auto SceneEditCoordinator::DeselectAll() -> Result<void> {
    return RequestSelection({.source = SelectionSource::Command});
}

auto SceneEditCoordinator::SelectSceneEntities(bool invert) -> Result<void> {
    if (editContext_->sceneWorld == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidState, "Scene selection requires a SceneWorld",
                                 ErrorSubsystem::Editor);
    }
    SelectionRequest request{.source = SelectionSource::Command};
    const auto primary = PrimarySceneEntity();
    const auto& hidden = EffectiveHiddenSceneIds();
    editContext_->sceneWorld->GetWorld().ForEachEntityWith<const scene::SceneId>(
        [&](ecs::EntityHandle handle, const scene::SceneId& identity) {
            if (hidden.contains(identity.value)) {
                return;
            }
            if (invert ? !editContext_->selection.Contains(handle) : primary != identity.value) {
                request.targets.push_back(identity.value);
            }
        });
    if (!invert && primary.has_value() && !hidden.contains(*primary)) {
        request.targets.push_back(*primary);
    }
    return RequestSelection(request);
}

auto SceneEditCoordinator::HiddenSceneIds() const noexcept
    -> const std::unordered_set<core::SceneEntityId, core::SceneEntityIdHash>& {
    return hidden_;
}

auto SceneEditCoordinator::LockedSceneIds() const noexcept
    -> const std::unordered_set<core::SceneEntityId, core::SceneEntityIdHash>& {
    return locked_;
}

namespace {
using SceneIds = std::unordered_set<core::SceneEntityId, core::SceneEntityIdHash>;

void CollectEffective(const scene::World* world, const SceneIds& locals, SceneIds& effective,
                      bool scene::SceneLayer::* flag) {
    effective.clear();
    if (!world) {
        return;
    }
    std::vector<ecs::EntityHandle> pending;
    for (auto id : locals) {
        if (auto entity = world->FindBySceneId(id)) {
            pending.push_back(*entity);
        }
    }
    while (!pending.empty()) {
        const auto entity = pending.back();
        pending.pop_back();
        if (auto id = world->GetSceneId(entity); id && effective.insert(*id).second) {
            const auto children = world->GetChildren(entity);
            pending.insert(pending.end(), children.begin(), children.end());
        }
    }
    std::unordered_set<scene::SceneLayerId, scene::SceneLayerIdHash> flagged;
    for (const auto& layer : world->GetLayers()) {
        if (layer.*flag)
            flagged.insert(layer.id);
    }
    if (!flagged.empty()) {
        world->GetWorld().ForEachEntityWith<const scene::SceneId>(
            [&](ecs::EntityHandle, const scene::SceneId& identity) {
                if (flagged.contains(world->GetEntityLayer(identity.value)))
                    effective.insert(identity.value);
            });
    }
}
} // namespace

auto SceneEditCoordinator::EffectiveHiddenSceneIds() const -> const SceneIds& {
    CollectEffective(editContext_->sceneWorld, hidden_, effectiveHidden_,
                     &scene::SceneLayer::hidden);
    return effectiveHidden_;
}

auto SceneEditCoordinator::EffectiveHiddenSceneIds(const scene::World& world) const
    -> const SceneIds& {
    CollectEffective(&world, hidden_, effectiveHidden_, &scene::SceneLayer::hidden);
    return effectiveHidden_;
}

auto SceneEditCoordinator::EffectiveLockedSceneIds() const -> const SceneIds& {
    CollectEffective(editContext_->sceneWorld, locked_, effectiveLocked_,
                     &scene::SceneLayer::locked);
    return effectiveLocked_;
}

auto SceneEditCoordinator::FindLockSource(core::SceneEntityId id) const
    -> std::optional<SceneLockSource> {
    const auto* world = editContext_->sceneWorld;
    if (!world)
        return std::nullopt;
    const auto handle = world->FindBySceneId(id);
    if (!handle)
        return std::nullopt;
    if (!locked_.empty()) {
        for (auto entity = handle; entity; entity = world->GetParent(*entity)) {
            if (auto source = world->GetSceneId(*entity); source && locked_.contains(*source))
                return SceneLockSource{*source};
        }
    }
    const auto* layer = world->FindLayer(world->GetEntityLayer(id));
    return layer && layer->locked ? std::optional{SceneLockSource{layer->id}} : std::nullopt;
}

auto SceneEditCoordinator::FindSubtreeLockSource(std::span<const core::SceneEntityId> ids) const
    -> std::optional<SceneLockSource> {
    const auto* world = editContext_->sceneWorld;
    if (!world ||
        (locked_.empty() && std::ranges::none_of(world->GetLayers(), &scene::SceneLayer::locked))) {
        return std::nullopt;
    }
    for (auto id : ids) {
        if (auto source = FindLockSource(id)) {
            return source;
        }
        const auto entity = world->FindBySceneId(id);
        if (!entity) {
            continue;
        }
        auto pending = world->GetChildren(*entity);
        while (!pending.empty()) {
            const auto current = pending.back();
            pending.pop_back();
            if (auto entityId = world->GetSceneId(current)) {
                if (auto source = FindLockSource(*entityId))
                    return source;
            }
            const auto children = world->GetChildren(current);
            pending.insert(pending.end(), children.begin(), children.end());
        }
    }
    return std::nullopt;
}

void SceneEditCoordinator::PulseLockSource(core::SceneEntityId id) {
    pendingLockPulse_ = FindLockSource(id);
}

auto SceneEditCoordinator::TakeLockPulse() -> std::optional<SceneLockSource> {
    return std::exchange(pendingLockPulse_, std::nullopt);
}

auto SceneEditCoordinator::BlockLocked(core::SceneEntityId id) -> bool {
    if (auto source = FindLockSource(id)) {
        pendingLockPulse_ = source;
        return true;
    }
    return false;
}

auto SceneEditCoordinator::CanTransformSelection() const -> bool {
    return std::ranges::none_of(SelectedSceneIds(),
                                [&](auto id) { return FindLockSource(id).has_value(); });
}

auto SceneEditCoordinator::HasSelectedSceneEntities() const -> bool {
    return !SelectedSceneIds().empty();
}

auto SceneEditCoordinator::CanUnhideAll() const -> bool {
    return !hidden_.empty();
}

auto SceneEditCoordinator::SetEntitiesVisible(std::span<const core::SceneEntityId> ids,
                                              bool visible) -> Result<void> {
    if (editContext_->sceneWorld == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidState, "Visibility requires a SceneWorld",
                                 ErrorSubsystem::Editor);
    }
    for (const auto id : ids) {
        if (!editContext_->sceneWorld->FindBySceneId(id).has_value()) {
            return Result<void>::Err(ErrorCode::EntityNotFound, "Visibility target is missing",
                                     ErrorSubsystem::Editor);
        }
    }
    for (const auto id : ids) {
        if (visible) {
            hidden_.erase(id);
        } else {
            hidden_.insert(id);
        }
    }
    return Result<void>::Ok();
}

auto SceneEditCoordinator::SetEntityVisible(core::SceneEntityId id, bool visible) -> Result<void> {
    return SetEntitiesVisible(std::span{&id, 1}, visible);
}

auto SceneEditCoordinator::Hide() -> Result<void> {
    const auto ids = SelectedSceneIds();
    DUCT_TRY(RequestSelection({.source = SelectionSource::Command}));
    return SetEntitiesVisible(ids, false);
}

auto SceneEditCoordinator::UnhideAll() -> Result<void> {
    hidden_.clear();
    return Result<void>::Ok();
}

void SceneEditCoordinator::UnlockAll() noexcept {
    locked_.clear();
}

auto SceneEditCoordinator::Isolate() -> Result<void> {
    if (editContext_->sceneWorld == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidState, "Isolate requires a SceneWorld",
                                 ErrorSubsystem::Editor);
    }
    auto& world = *editContext_->sceneWorld;
    DUCT_TRY_ASSIGN(const auto roots,
                    editor_documents::FilterSelectedRoots(world, SelectedSceneIds()));
    if (roots.empty()) {
        return Result<void>::Ok();
    }
    std::unordered_set<core::SceneEntityId, core::SceneEntityIdHash> kept;
    std::vector<ecs::EntityHandle> pending;
    for (const auto id : roots) {
        const auto entity = *world.FindBySceneId(id);
        pending.push_back(entity);
        for (auto parent = world.GetParent(entity); parent; parent = world.GetParent(*parent)) {
            if (auto ancestor = world.GetSceneId(*parent))
                kept.insert(*ancestor);
        }
    }
    while (!pending.empty()) {
        const auto entity = pending.back();
        pending.pop_back();
        if (const auto id = world.GetSceneId(entity)) {
            kept.insert(*id);
        }
        const auto children = world.GetChildren(entity);
        pending.insert(pending.end(), children.begin(), children.end());
    }
    hidden_.clear();
    world.GetWorld().ForEachEntityWith<const scene::SceneId>(
        [&](ecs::EntityHandle, const scene::SceneId& identity) {
            if (!kept.contains(identity.value)) {
                hidden_.insert(identity.value);
            }
        });
    return Result<void>::Ok();
}

auto SceneEditCoordinator::SetEntityLocked(core::SceneEntityId id, bool locked) -> Result<void> {
    return SetEntitiesLocked(std::span{&id, 1}, locked);
}

auto SceneEditCoordinator::SetEntitiesLocked(std::span<const core::SceneEntityId> ids, bool locked)
    -> Result<void> {
    const auto* world = editContext_->sceneWorld;
    if (!world || std::ranges::any_of(ids, [&](auto id) { return !world->FindBySceneId(id); })) {
        return Result<void>::Err(ErrorCode::EntityNotFound, "Lock target is missing",
                                 ErrorSubsystem::Editor);
    }
    for (auto id : ids) {
        if (locked) {
            locked_.insert(id);
        } else {
            locked_.erase(id);
        }
    }
    if (HasActiveInteraction() && !CanTransformSelection()) {
        DUCT_TRY(CancelActive(InteractionCancelReason::TargetInvalidated));
    }
    return Result<void>::Ok();
}

auto SceneEditCoordinator::ToggleLock() -> Result<void> {
    const auto ids = SelectedSceneIds();
    const bool allLocked =
        std::ranges::all_of(ids, [&](const auto id) { return locked_.contains(id); });
    for (const auto id : ids) {
        DUCT_TRY(SetEntityLocked(id, !allLocked));
    }
    return Result<void>::Ok();
}

auto SceneEditCoordinator::RequestTool(ToolId tool) -> Result<void> {
    if (tools_ == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "EditorSceneEditCoordinator has no tool manager",
                                 ErrorSubsystem::Editor);
    }
    const auto name = ToolName(tool);
    if (name.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorSceneEditCoordinator received an unknown tool",
                                 ErrorSubsystem::Editor);
    }
    if (tools_->ActiveToolName() == name) {
        return Result<void>::Ok();
    }
    DUCT_TRY(CancelActive(InteractionCancelReason::ToolChanging));
    return tools_->Activate(name);
}

auto SceneEditCoordinator::PlaceBox(const BoxPlacementRequest& request) -> Result<void> {
    return PlaceMesh({request.worldPosition,
                      scene_renderer::kEditorBoxMeshAssetId,
                      {scene_renderer::kEditorBoxMaterialAssetId},
                      "Box"});
}

auto SceneEditCoordinator::PlaceMesh(const MeshPlacementRequest& request) -> Result<void> {
    if (editContext_->sceneWorld == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "EditorSceneEditCoordinator PlaceMesh requires a SceneWorld",
                                 ErrorSubsystem::Editor);
    }
    if (activeDocument_ == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "EditorSceneEditCoordinator PlaceMesh requires an active document",
                                 ErrorSubsystem::Editor);
    }
    if (!math::IsFinite(request.worldPosition)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "EditorSceneEditCoordinator PlaceMesh requires a finite position",
                                 ErrorSubsystem::Editor);
    }

    if (HasActiveInteraction())
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Mesh placement requires an idle Scene interaction",
                                 ErrorSubsystem::Editor);
    scene::Transform transform{};
    transform.position = request.worldPosition;
    DUCT_TRY_ASSIGN(auto command, editor_documents::CreateMeshEntityCommand::Create({
                                      .entityId = core::GenerateSceneEntityIdV4(),
                                      .name = request.name,
                                      .transform = transform,
                                      .meshAssetId = request.meshId,
                                      .materialAssetIds = request.materialIds,
                                  }));
    const auto entityId = command->EntityId();
    DUCT_TRY(activeDocument_->CommandStack().Execute(std::move(command),
                                                     activeDocument_->CommandContext()));
    // The command is committed at this point; selecting the new entity is a follow-up
    // step and its failure must not rewrite the completed placement as an error.
    if (auto selected = RequestSelection(SelectionRequest{
            .source = SelectionSource::Create,
            .targets = {entityId},
        });
        selected.IsErr()) {
        DUCT_LOG_ERROR_OBJECT(kLogCategory, selected.GetError());
    }
    return Result<void>::Ok();
}

auto SceneEditCoordinator::SelectedSceneIds() const -> std::vector<core::SceneEntityId> {
    std::vector<core::SceneEntityId> ids;
    if (editContext_->sceneWorld != nullptr) {
        for (const auto entity : editContext_->selection.selected) {
            if (const auto id = editContext_->sceneWorld->GetSceneId(entity); id.has_value()) {
                ids.push_back(*id);
            }
        }
    }
    return ids;
}

auto SceneEditCoordinator::CanEditScene() const -> bool {
    return activeDocument_ != nullptr && editContext_->sceneWorld != nullptr &&
           !HasActiveInteraction() && !activeDocument_->CommandStack().IsMergeGestureActive();
}

auto SceneEditCoordinator::CanCreateEmpty() const -> bool {
    return CanEditScene();
}

auto SceneEditCoordinator::CanCreateEmptyChild() const -> bool {
    return CanEditScene() && PrimarySceneEntity().has_value();
}

auto SceneEditCoordinator::CanCreateBox() const -> bool {
    return CanEditScene();
}

auto SceneEditCoordinator::CanResetTransform() const -> bool {
    return CanEditScene() && !SelectedSceneIds().empty() && CanTransformSelection();
}

auto SceneEditCoordinator::CanSetParent() const -> bool {
    if (!CanEditScene()) {
        return false;
    }
    const auto ids = SelectedSceneIds();
    const auto primary = PrimarySceneEntity();
    return !ids.empty() && primary.has_value() &&
           editor_documents::CanReparentEntities(*editContext_->sceneWorld, ids, primary);
}

auto SceneEditCoordinator::CanClearParent() const -> bool {
    if (!CanEditScene()) {
        return false;
    }
    const auto ids = SelectedSceneIds();
    return !ids.empty() &&
           editor_documents::CanReparentEntities(*editContext_->sceneWorld, ids, std::nullopt);
}

auto SceneEditCoordinator::ExecuteSceneCommand(std::unique_ptr<editor_framework::ICommand> command)
    -> Result<void> {
    if (!command)
        return Result<void>::Ok();
    return activeDocument_->CommandStack().Execute(std::move(command),
                                                   activeDocument_->CommandContext());
}

auto SceneEditCoordinator::ExecuteGroupCommand(std::unique_ptr<editor_framework::ICommand> command,
                                               bool changesLayerLock) -> Result<void> {
    if (activeDocument_ && editContext_->sceneWorld && changesLayerLock &&
        interaction_->Kind() == InteractionKind::GizmoTransform) {
        DUCT_TRY(CancelActive(InteractionCancelReason::TargetInvalidated));
    }
    if (!CanEditScene()) {
        return Result<void>::Err(ErrorCode::InvalidState, "Scene groups require an editable scene",
                                 ErrorSubsystem::Editor);
    }
    return ExecuteSceneCommand(std::move(command));
}

namespace {
auto UniqueGroupName(std::string_view base, const auto& groups) -> std::string {
    std::string name{base};
    for (std::size_t suffix = 2;
         std::ranges::any_of(groups, [&](const auto& group) { return group.name == name; });
         ++suffix) {
        name = std::string{base} + " " + std::to_string(suffix);
    }
    return name;
}
} // namespace

auto SceneEditCoordinator::CreateLayer() -> Result<scene::SceneLayerId> {
    const auto* world = editContext_->sceneWorld;
    if (!world)
        return Result<scene::SceneLayerId>::Err(ErrorCode::InvalidState, "Scene is unavailable",
                                                ErrorSubsystem::Editor);
    const auto layers = world->GetLayers();
    const auto& palette = scene::kDefaultLayerPaletteSrgb;
    return CreateLayer(UniqueGroupName("New Layer", layers),
                       palette[(layers.size() - 1) % palette.size()]);
}

auto SceneEditCoordinator::CreateSelectionSetFromSelection() -> Result<scene::SelectionSetId> {
    const auto* world = editContext_->sceneWorld;
    if (!world)
        return Result<scene::SelectionSetId>::Err(ErrorCode::InvalidState, "Scene is unavailable",
                                                  ErrorSubsystem::Editor);
    return CreateSelectionSet(UniqueGroupName("Selection Set", world->GetSelectionSets()),
                              SelectedSceneIds());
}

auto SceneEditCoordinator::CreateLayer(std::string name, std::array<std::uint8_t, 3> colorSrgb)
    -> Result<scene::SceneLayerId> {
    const auto id = scene::GenerateSceneLayerIdV4();
    DUCT_TRY(ExecuteGroupCommand(std::make_unique<editor_documents::CreateLayerCommand>(
        scene::SceneLayer{id, std::move(name), colorSrgb})));
    return Result<scene::SceneLayerId>::Ok(id);
}

auto SceneEditCoordinator::MoveGroup(std::variant<scene::SceneLayerId, scene::SelectionSetId> id,
                                     std::size_t index) -> Result<void> {
    return ExecuteGroupCommand(
        std::make_unique<editor_documents::MoveSceneGroupCommand>(id, index));
}

auto SceneEditCoordinator::DeleteLayer(scene::SceneLayerId id) -> Result<void> {
    return ExecuteGroupCommand(std::make_unique<editor_documents::DeleteLayerCommand>(id), true);
}

auto SceneEditCoordinator::RenameLayer(scene::SceneLayerId id, std::string name) -> Result<void> {
    return ExecuteGroupCommand(
        std::make_unique<editor_documents::RenameLayerCommand>(id, std::move(name)));
}

auto SceneEditCoordinator::SetLayerColor(scene::SceneLayerId id,
                                         std::array<std::uint8_t, 3> colorSrgb) -> Result<void> {
    return ExecuteGroupCommand(
        std::make_unique<editor_documents::SetLayerColorCommand>(id, colorSrgb));
}

auto SceneEditCoordinator::SetLayerFlags(scene::SceneLayerId id, bool hidden, bool locked)
    -> Result<void> {
    const auto* world = editContext_->sceneWorld;
    const auto* layer = world ? world->FindLayer(id) : nullptr;
    return ExecuteGroupCommand(
        std::make_unique<editor_documents::SetLayerFlagsCommand>(id, hidden, locked),
        layer && layer->locked != locked);
}

auto SceneEditCoordinator::AssignEntitiesLayer(std::span<const core::SceneEntityId> entities,
                                               scene::SceneLayerId layer) -> Result<void> {
    return ExecuteGroupCommand(
        std::make_unique<editor_documents::AssignEntitiesLayerCommand>(entities, layer), true);
}

auto SceneEditCoordinator::CreateSelectionSet(std::string name,
                                              std::span<const core::SceneEntityId> members)
    -> Result<scene::SelectionSetId> {
    const auto id = scene::GenerateSelectionSetIdV4();
    DUCT_TRY(ExecuteGroupCommand(std::make_unique<editor_documents::CreateSelectionSetCommand>(
        scene::SelectionSet{id, std::move(name), {members.begin(), members.end()}})));
    return Result<scene::SelectionSetId>::Ok(id);
}

auto SceneEditCoordinator::DeleteSelectionSet(scene::SelectionSetId id) -> Result<void> {
    return ExecuteGroupCommand(std::make_unique<editor_documents::DeleteSelectionSetCommand>(id));
}

auto SceneEditCoordinator::RenameSelectionSet(scene::SelectionSetId id, std::string name)
    -> Result<void> {
    return ExecuteGroupCommand(
        std::make_unique<editor_documents::RenameSelectionSetCommand>(id, std::move(name)));
}

auto SceneEditCoordinator::AddSelectionSetMembers(scene::SelectionSetId id,
                                                  std::span<const core::SceneEntityId> members)
    -> Result<void> {
    return ChangeSelectionSetMembers(id, members, true);
}

auto SceneEditCoordinator::RemoveSelectionSetMembers(scene::SelectionSetId id,
                                                     std::span<const core::SceneEntityId> members)
    -> Result<void> {
    return ChangeSelectionSetMembers(id, members, false);
}

auto SceneEditCoordinator::ChangeSelectionSetMembers(
    scene::SelectionSetId id, std::span<const core::SceneEntityId> candidates, bool add)
    -> Result<void> {
    if (!CanEditScene()) {
        return Result<void>::Err(ErrorCode::InvalidState, "Scene groups require an editable scene",
                                 ErrorSubsystem::Editor);
    }
    const auto& world = *editContext_->sceneWorld;
    const auto* set = world.FindSelectionSet(id);
    if (!set) {
        return Result<void>::Err(ErrorCode::InvalidData, "Selection set is missing",
                                 ErrorSubsystem::Editor);
    }
    if (candidates.empty())
        return Result<void>::Ok();

    std::unordered_set<core::SceneEntityId, core::SceneEntityIdHash> present;
    present.reserve(set->members.size());
    present.insert(set->members.begin(), set->members.end());
    std::vector<core::SceneEntityId> delta;
    for (const auto entity : candidates) {
        if (!world.FindBySceneId(entity))
            continue;
        if (add ? present.insert(entity).second : present.erase(entity) != 0)
            delta.push_back(entity);
    }
    if (delta.empty())
        return Result<void>::Ok();
    using Edit = editor_documents::SelectionSetMemberEdit;
    return ExecuteSceneCommand(std::make_unique<editor_documents::ModifySelectionSetMembersCommand>(
        id, delta, add ? Edit::Add : Edit::Remove));
}

auto SceneEditCoordinator::ClearLayerFlag(bool scene::SceneLayer::* flag) -> Result<void> {
    if (!editContext_->sceneWorld) {
        return Result<void>::Err(ErrorCode::InvalidState, "Scene groups require a scene",
                                 ErrorSubsystem::Editor);
    }
    const bool unlock = flag == &scene::SceneLayer::locked;
    std::vector<std::unique_ptr<editor_framework::ICommand>> commands;
    for (const auto& layer : editContext_->sceneWorld->GetLayers()) {
        if (layer.*flag) {
            commands.push_back(std::make_unique<editor_documents::SetLayerFlagsCommand>(
                layer.id, unlock && layer.hidden, !unlock && layer.locked));
        }
    }
    if (commands.empty())
        return Result<void>::Ok();
    DUCT_TRY_ASSIGN(auto command,
                    editor_framework::CompositeCommand::Create(
                        unlock ? "Unlock All Layers" : "Unhide All Layers", std::move(commands)));
    return ExecuteGroupCommand(std::move(command), unlock);
}

auto SceneEditCoordinator::UnhideAllLayers() -> Result<void> {
    return ClearLayerFlag(&scene::SceneLayer::hidden);
}

auto SceneEditCoordinator::UnlockAllLayers() -> Result<void> {
    return ClearLayerFlag(&scene::SceneLayer::locked);
}

auto SceneEditCoordinator::ResetTransform(editor_documents::ResetTransformComponent component)
    -> Result<void> {
    if (!CanResetTransform())
        return Result<void>::Ok();
    DUCT_TRY_ASSIGN(auto command, editor_documents::CreateResetTransformsCommand(
                                      *editContext_->sceneWorld, SelectedSceneIds(), component));
    return ExecuteSceneCommand(std::move(command));
}

auto SceneEditCoordinator::ResetPosition() -> Result<void> {
    return ResetTransform(editor_documents::ResetTransformComponent::Position);
}
auto SceneEditCoordinator::ResetRotation() -> Result<void> {
    return ResetTransform(editor_documents::ResetTransformComponent::Rotation);
}
auto SceneEditCoordinator::ResetScale() -> Result<void> {
    return ResetTransform(editor_documents::ResetTransformComponent::Scale);
}

auto SceneEditCoordinator::SetParent() -> Result<void> {
    for (auto id : SelectedSceneIds()) {
        if (BlockLocked(id))
            return Result<void>::Ok();
    }
    if (!CanSetParent())
        return Result<void>::Ok();
    DUCT_TRY_ASSIGN(auto command,
                    editor_documents::CreateReparentEntitiesCommand(
                        *editContext_->sceneWorld, SelectedSceneIds(), PrimarySceneEntity()));
    return ExecuteSceneCommand(std::move(command));
}

auto SceneEditCoordinator::ClearParent() -> Result<void> {
    for (auto id : SelectedSceneIds()) {
        if (BlockLocked(id))
            return Result<void>::Ok();
    }
    if (!CanClearParent())
        return Result<void>::Ok();
    DUCT_TRY_ASSIGN(auto command, editor_documents::CreateReparentEntitiesCommand(
                                      *editContext_->sceneWorld, SelectedSceneIds(), std::nullopt));
    return ExecuteSceneCommand(std::move(command));
}

auto SceneEditCoordinator::CreateEmptyEntity(std::optional<core::SceneEntityId> parent)
    -> Result<void> {
    if (parent && BlockLocked(*parent))
        return Result<void>::Ok();
    auto command = std::make_unique<editor_documents::CreateEntityCommand>(parent, "Empty");
    const auto id = command->EntityId();
    DUCT_TRY(ExecuteSceneCommand(std::move(command)));
    if (auto selected = RequestSelection({.source = SelectionSource::Create, .targets = {id}});
        selected.IsErr()) {
        DUCT_LOG_ERROR_OBJECT(kLogCategory, selected.GetError());
    }
    return Result<void>::Ok();
}

auto SceneEditCoordinator::CopyAvailability() const -> editor_framework::CommandAvailability {
    if (editContext_->sceneWorld == nullptr) {
        return {.executable = false, .reason = "Scene action is unavailable"};
    }
    const bool available = !SelectedSceneIds().empty();
    return {.executable = available, .reason = available ? "" : "Select an object"};
}

auto SceneEditCoordinator::SelectedSceneEditAvailability() const
    -> editor_framework::CommandAvailability {
    if (!CanEditScene()) {
        return {.executable = false, .reason = "Scene action is unavailable"};
    }
    return CopyAvailability();
}

auto SceneEditCoordinator::PasteAvailability() const -> editor_framework::CommandAvailability {
    if (!CanEditScene()) {
        return {.executable = false, .reason = "Scene action is unavailable"};
    }
    const bool available = !clipboard_.empty();
    return {.executable = available, .reason = available ? "" : "Clipboard is empty"};
}

auto SceneEditCoordinator::Copy() -> Result<void> {
    DUCT_TRY_ASSIGN(auto clipboard, editor_documents::CaptureSceneClipboard(
                                        *editContext_->sceneWorld, SelectedSceneIds()));
    clipboard_ = std::move(clipboard);
    return Result<void>::Ok();
}

auto SceneEditCoordinator::Cut() -> Result<void> {
    const auto ids = SelectedSceneIds();
    if (auto locked = FindSubtreeLockSource(ids)) {
        pendingLockPulse_ = locked;
        return Result<void>::Ok();
    }
    DUCT_TRY_ASSIGN(auto clipboard,
                    editor_documents::CaptureSceneClipboard(*editContext_->sceneWorld, ids));
    DUCT_TRY_ASSIGN(auto command,
                    editor_documents::CreateDeleteEntitiesCommand(*editContext_->sceneWorld, ids));
    DUCT_TRY(ExecuteSceneCommand(std::move(command)));
    clipboard_ = std::move(clipboard);
    return ReconcileSelection();
}

auto SceneEditCoordinator::Instantiate(editor_documents::InstantiatedEntities entities)
    -> Result<void> {
    DUCT_TRY(ExecuteSceneCommand(std::move(entities.command)));
    if (auto selected = RequestSelection(
            {.source = SelectionSource::Create, .targets = std::move(entities.selection)});
        selected.IsErr()) {
        DUCT_LOG_ERROR_OBJECT(kLogCategory, selected.GetError());
    }
    return Result<void>::Ok();
}

auto SceneEditCoordinator::DeleteSelected() -> Result<void> {
    const auto ids = SelectedSceneIds();
    if (ids.empty() || !CanEditScene())
        return Result<void>::Ok();
    if (auto locked = FindSubtreeLockSource(ids)) {
        pendingLockPulse_ = locked;
        return Result<void>::Ok();
    }
    DUCT_TRY_ASSIGN(auto command,
                    editor_documents::CreateDeleteEntitiesCommand(*editContext_->sceneWorld, ids));
    DUCT_TRY(ExecuteSceneCommand(std::move(command)));
    return ReconcileSelection();
}

auto SceneEditCoordinator::MoveHierarchyEntities(std::span<const core::SceneEntityId> ids,
                                                 std::optional<core::SceneEntityId> parent,
                                                 std::size_t index) -> Result<void> {
    if (!CanEditScene())
        return Result<void>::Ok();
    if (parent && BlockLocked(*parent))
        return Result<void>::Ok();
    for (auto id : ids) {
        if (BlockLocked(id))
            return Result<void>::Ok();
    }
    DUCT_TRY_ASSIGN(auto command, editor_documents::CreateReparentEntitiesCommand(
                                      *editContext_->sceneWorld, ids, parent, index));
    return ExecuteSceneCommand(std::move(command));
}

auto SceneEditCoordinator::Duplicate() -> Result<void> {
    auto& world = *editContext_->sceneWorld;
    DUCT_TRY_ASSIGN(auto roots, editor_documents::FilterSelectedRoots(world, SelectedSceneIds()));
    for (auto id : roots) {
        if (auto parent = world.GetParent(*world.FindBySceneId(id))) {
            if (auto parentId = world.GetSceneId(*parent); parentId && BlockLocked(*parentId)) {
                return Result<void>::Ok();
            }
        }
    }
    DUCT_TRY_ASSIGN(auto entities,
                    editor_documents::CreateDuplicateEntitiesCommand(
                        *editContext_->sceneWorld, SelectedSceneIds(), PrimarySceneEntity()));
    return Instantiate(std::move(entities));
}

auto SceneEditCoordinator::Paste() -> Result<void> {
    DUCT_TRY_ASSIGN(auto entities, editor_documents::CreatePasteEntitiesCommand(
                                       *editContext_->sceneWorld, clipboard_, std::nullopt));
    return Instantiate(std::move(entities));
}

auto SceneEditCoordinator::Paste(math::float3 at) -> Result<void> {
    const auto median = editor_documents::MedianWorldOrigins(
        std::span<const editor_documents::ClipboardSubtree>{clipboard_},
        [](const auto& subtree) -> const math::float4x4& { return subtree.worldTransform; });
    DUCT_TRY_ASSIGN(auto entities, editor_documents::CreatePasteEntitiesCommand(
                                       *editContext_->sceneWorld, clipboard_, at - median));
    return Instantiate(std::move(entities));
}

auto SceneEditCoordinator::CreateEmpty() -> Result<void> {
    return CanCreateEmpty() ? CreateEmptyEntity(std::nullopt) : Result<void>::Ok();
}
auto SceneEditCoordinator::CreateEmptyChild() -> Result<void> {
    return CanCreateEmptyChild() ? CreateEmptyEntity(PrimarySceneEntity()) : Result<void>::Ok();
}
auto SceneEditCoordinator::CreateBox() -> Result<void> {
    return CanCreateBox() ? PlaceBox({.worldPosition = {0, 0, 0}}) : Result<void>::Ok();
}

auto SceneEditCoordinator::CreateDirectionalLight(math::float3 position) -> Result<void> {
    if (!CanEditScene())
        return Result<void>::Ok();
    auto command = std::make_unique<editor_documents::CreateDirectionalLightCommand>(position);
    const auto id = command->EntityId();
    return Instantiate({.command = std::move(command), .selection = {id}});
}

auto SceneEditCoordinator::CreateLocalLight(editor_documents::LocalLightKind kind,
                                            math::float3 position, math::float3 axis)
    -> Result<void> {
    if (!CanEditScene())
        return Result<void>::Ok();
    scene::Transform transform{.position = position};
    if (kind != editor_documents::LocalLightKind::Point) {
        // The placement normal is already unit length. Near vertical, use world +Z for roll.
        auto right = math::Cross(math::float3{0, 1, 0}, axis);
        if (math::LengthSquared(right) <= math::kEpsilon * math::kEpsilon)
            right = math::Cross(math::float3{0, 0, 1}, axis);
        right /= math::Length(right);
        const auto up = math::Cross(axis, right);
        transform.rotation =
            math::Quat::FromMat3(
                {{{right.x, right.y, right.z}, {up.x, up.y, up.z}, {axis.x, axis.y, axis.z}}})
                .Normalized();
    }
    auto command = std::make_unique<editor_documents::CreateLocalLightCommand>(kind, transform);
    const auto id = command->EntityId();
    return Instantiate({.command = std::move(command), .selection = {id}});
}

auto SceneEditCoordinator::CreateReflectionProbe() -> Result<void> {
    if (!CanEditScene())
        return Result<void>::Ok();
    auto command = std::make_unique<editor_documents::CreateReflectionProbeCommand>();
    const auto id = command->EntityId();
    return Instantiate({.command = std::move(command), .selection = {id}});
}

auto SceneEditCoordinator::AssignEnvironmentAsset(
    core::SceneEntityId entity, core::AssetId asset,
    const editor_framework::ReflectionContext& reflection) -> Result<void> {
    if (!activeDocument_ || !editContext_->sceneWorld)
        return Result<void>::Err(ErrorCode::InvalidState, "HDRI assignment requires a Scene",
                                 ErrorSubsystem::Editor);
    auto& sceneWorld = *editContext_->sceneWorld;
    const auto target = sceneWorld.FindBySceneId(entity);
    const auto* component =
        target ? sceneWorld.GetWorld().TryGetComponent<scene::EnvironmentComponent>(*target)
               : nullptr;
    if (!component || component->skyMode != scene::SkyMode::Hdri)
        return Result<void>::Err(ErrorCode::InvalidState, "HDRI slot is no longer visible",
                                 ErrorSubsystem::Editor);
    if (component->environment.assetId == asset)
        return Result<void>::Ok();
    const auto componentType = scene::EnvironmentComponent::StaticTypeHash();
    DUCT_TRY_ASSIGN(auto property,
                    ResolveInspectorProperty({entity, componentType, "environment",
                                              core::PropertyType::AssetId, sizeof(core::AssetId)},
                                             reflection));
    DUCT_TRY_ASSIGN(auto command, editor_documents::SetTrivialReflectedPropertyCommand::Create(
                                      sceneWorld, reflection.Editors(), entity, componentType,
                                      std::move(property), &asset));
    DUCT_TRY(CancelActive(InteractionCancelReason::TargetInvalidated));
    return ExecuteSceneCommand(std::move(command));
}

auto SceneEditCoordinator::CreateEnvironment() -> Result<void> {
    if (!CanEditScene())
        return Result<void>::Ok();
    auto command = std::make_unique<editor_documents::CreateEnvironmentCommand>();
    const auto id = command->EntityId();
    return Instantiate({.command = std::move(command), .selection = {id}});
}

auto SceneEditCoordinator::CreateOcean() -> Result<void> {
    if (!CanEditScene())
        return Result<void>::Ok();
    auto command = std::make_unique<editor_documents::CreateOceanCommand>();
    const auto id = command->EntityId();
    return Instantiate({.command = std::move(command), .selection = {id}});
}

auto SceneEditCoordinator::SelectOrCreateEnvironment() -> Result<void> {
    if (!CanEditScene())
        return Result<void>::Ok();
    std::optional<core::SceneEntityId> active;
    std::optional<core::SceneEntityId> inactive;
    editContext_->sceneWorld->GetWorld()
        .ForEachEntityWith<const scene::EnvironmentComponent, const scene::SceneId>(
            [&](auto, const scene::EnvironmentComponent& environment, const scene::SceneId& id) {
                auto& chosen = environment.isActive ? active : inactive;
                if (!chosen ||
                    std::pair{id.value.hi, id.value.lo} < std::pair{chosen->hi, chosen->lo})
                    chosen = id.value;
            });
    const auto target = active ? active : inactive;
    return target ? RequestSelection({.source = SelectionSource::Command, .targets = {*target}})
                  : CreateEnvironment();
}

auto SceneEditCoordinator::CreateIrradianceVolume() -> Result<void> {
    if (!CanEditScene())
        return Result<void>::Ok();
    auto command = std::make_unique<editor_documents::CreateIrradianceVolumeCommand>();
    const auto id = command->EntityId();
    return Instantiate({.command = std::move(command), .selection = {id}});
}

auto SceneEditCoordinator::FitIrradianceVolume(core::SceneEntityId id, const math::AABB& bounds)
    -> Result<void> {
    if (!CanEditScene())
        return Result<void>::Ok();
    const auto entity = editContext_->sceneWorld->FindBySceneId(id);
    if (!entity ||
        !editContext_->sceneWorld->GetWorld().HasComponent<scene::IrradianceVolume>(*entity))
        return Result<void>::Err(ErrorCode::EntityNotFound, "Irradiance volume no longer exists",
                                 ErrorSubsystem::Editor);
    DUCT_TRY(CancelActive(InteractionCancelReason::ToolChanging));
    const std::array selected{id};
    DUCT_TRY_ASSIGN(auto targets,
                    editor_documents::CaptureTransformTargets(*editContext_->sceneWorld, selected));
    const auto& target = targets.front();
    auto after = target.beforeLocal;
    DUCT_TRY_ASSIGN(auto inverse, target.parentWorld.TryInverse());
    const auto center = math::Center(bounds);
    const auto position = inverse * math::float4{center.x, center.y, center.z, 1};
    after.position = {position.x, position.y, position.z};
    const auto basis = target.parentWorld * math::float4x4::TRS({}, after.rotation, {1, 1, 1});
    const auto& m = basis.m;
    const math::float3 lengths{math::Length(math::float3{m[0][0], m[0][1], m[0][2]}),
                               math::Length(math::float3{m[1][0], m[1][1], m[1][2]}),
                               math::Length(math::float3{m[2][0], m[2][1], m[2][2]})};
    const auto padding = 2 * editContext_->sceneWorld->GetWorld()
                                 .TryGetComponent<scene::IrradianceVolume>(*entity)
                                 ->spacing;
    const auto size = bounds.max - bounds.min + math::float3{padding, padding, padding};
    if (size.x <= 0 || size.y <= 0 || size.z <= 0)
        return Result<void>::Err(ErrorCode::InvalidData, "Scene bounds must have positive size",
                                 ErrorSubsystem::Editor);
    after.scale = {std::copysign(size.x / lengths.x, after.scale.x),
                   std::copysign(size.y / lengths.y, after.scale.y),
                   std::copysign(size.z / lengths.z, after.scale.z)};
    const std::array changes{editor_documents::TransformChange{id, target.beforeLocal, after}};
    DUCT_TRY_ASSIGN(auto command, editor_documents::CreateSetTransformsCommand(changes));
    return command ? ExecuteSceneCommand(std::move(command)) : Result<void>::Ok();
}

auto SceneEditCoordinator::RenameEntity(core::SceneEntityId id, std::string name) -> Result<void> {
    if (!CanEditScene()) {
        return Result<void>::Err(ErrorCode::InvalidState, "Rename requires an editable scene",
                                 ErrorSubsystem::Editor);
    }
    const auto entity = editContext_->sceneWorld->FindBySceneId(id);
    if (!entity) {
        return Result<void>::Err(ErrorCode::EntityNotFound, "Rename target no longer exists",
                                 ErrorSubsystem::Editor);
    }
    if (BlockLocked(id))
        return Result<void>::Ok();
    const auto first = name.find_first_not_of(kNameWhitespace);
    name = first == std::string::npos
               ? std::string{}
               : name.substr(first, name.find_last_not_of(kNameWhitespace) - first + 1);
    const auto before = editContext_->sceneWorld->GetName(*entity);
    if (name.empty() || name == before) {
        return Result<void>::Ok();
    }
    return ExecuteSceneCommand(
        std::make_unique<editor_documents::RenameEntityCommand>(id, before, std::move(name)));
}

auto SceneEditCoordinator::GizmoTransform() -> Result<scene::Transform> {
    if (!CanTransformSelection())
        return Result<scene::Transform>::Ok({});
    if (const auto* preview = interaction_->GizmoPreview(); preview != nullptr) {
        return Result<scene::Transform>::Ok(*preview);
    }
    const auto primary = PrimarySceneEntity();
    if (!primary.has_value() || editContext_->sceneWorld == nullptr) {
        return Result<scene::Transform>::Ok({});
    }
    auto& world = *editContext_->sceneWorld;
    DUCT_TRY_ASSIGN(auto targets,
                    editor_documents::CaptureTransformTargets(world, SelectedSceneIds()));
    const auto entity = *world.FindBySceneId(*primary);
    const auto* resolved = world.GetWorld().TryGetComponent<scene::LocalToWorld>(entity);
    if (resolved == nullptr || targets.empty()) {
        return Result<scene::Transform>::Err(ErrorCode::ComponentTypeNotFound,
                                             "Gizmo requires a world transform",
                                             ErrorSubsystem::Editor);
    }
    scene::Transform gizmo;
    gizmo.position = resolved->matrix.GetTranslation();
    if (toolSettings_.pivotPoint == PivotPoint::Median) {
        gizmo.position = editor_documents::MedianWorldOrigins(
            std::span<const editor_documents::TransformTarget>{targets},
            [](const auto& target) -> const math::float4x4& { return target.beforeWorld; });
    }
    const bool probeScale = tools_ != nullptr && tools_->ActiveToolName() == "scale" &&
                            world.GetWorld().HasComponent<scene::ReflectionProbe>(entity);
    if (toolSettings_.space == CoordinateSpace::Local && !probeScale) {
        // Rotation remains defined when a scale axis is zero or too small to decompose.
        for (auto current = std::optional{entity}; current.has_value();
             current = world.GetParent(*current)) {
            const auto* transform = world.GetWorld().TryGetComponent<scene::Transform>(*current);
            if (transform == nullptr) {
                return Result<scene::Transform>::Err(ErrorCode::ComponentTypeNotFound,
                                                     "Gizmo ancestor requires a Transform",
                                                     ErrorSubsystem::Editor);
            }
            gizmo.rotation = transform->rotation * gizmo.rotation;
        }
        gizmo.rotation = gizmo.rotation.Normalized();
    }
    return Result<scene::Transform>::Ok(gizmo);
}

auto SceneEditCoordinator::ReconcileSelection() -> Result<void> {
    if (editContext_->sceneWorld == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "EditorSceneEditCoordinator reconcile requires a SceneWorld",
                                 ErrorSubsystem::Editor);
    }
    return selection_->Reconcile(*editContext_->sceneWorld, *editContext_, *interaction_);
}

auto SceneEditCoordinator::NotifyDocumentChanging() -> Result<void> {
    return CancelActive(InteractionCancelReason::DocumentChanging);
}

auto SceneEditCoordinator::NotifyModalOpening() -> Result<void> {
    return CancelActive(InteractionCancelReason::ModalOpening);
}

auto SceneEditCoordinator::ObserveGizmo(const GizmoObservation& observation,
                                        GizmoOwnerFacts ownerFacts) -> Result<void> {
    lastOwnerFacts_ = ownerFacts;
    ownerFactsObserved_ = true;
    if (!CanTransformSelection()) {
        if (observation.started) {
            for (const auto id : SelectedSceneIds()) {
                if (BlockLocked(id))
                    break;
            }
        }
        return interaction_->Kind() == InteractionKind::GizmoTransform
                   ? CancelActive(InteractionCancelReason::TargetInvalidated)
                   : Result<void>::Ok();
    }

    const auto cancelObserved = [&](InteractionCancelReason reason) -> Result<void> {
        auto cancelled = CancelActive(reason);
        if (!observation.usingGizmo) {
            interaction_->NotePointerReleased();
        }
        return cancelled;
    };
    const auto previewObserved = [&]() -> Result<void> {
        auto previewed =
            interaction_->PreviewGizmo(*editContext_->sceneWorld, observation.candidate,
                                       observation.scaleDelta, observation.uniformScale);
        if (previewed.IsOk())
            return previewed;
        auto cancelled = cancelObserved(InteractionCancelReason::PreviewFailed);
        if (cancelled.IsErr()) {
            return Result<void>::Err(
                std::move(previewed).TakeError().WithRelated(std::move(cancelled).TakeError()));
        }
        return previewed;
    };

    if (!observation.usingGizmo) {
        interaction_->NotePointerReleased();
    }

    if (interaction_->Kind() == InteractionKind::InspectorProperty) {
        if (ownerFacts.navigationCaptured || !ownerFacts.imageFocused ||
            interaction_->AwaitingPointerRelease() || !ObservationCanBegin(observation)) {
            return Result<void>::Ok();
        }
        DUCT_TRY(CancelActive(InteractionCancelReason::ToolChanging));
    }

    if (!interaction_->IsActive()) {
        if (ownerFacts.navigationCaptured || !ownerFacts.imageFocused) {
            return Result<void>::Ok();
        }
        if (interaction_->AwaitingPointerRelease() || !ObservationCanBegin(observation)) {
            return Result<void>::Ok();
        }
        if (editContext_->sceneWorld == nullptr) {
            return Result<void>::Err(ErrorCode::InvalidState,
                                     "EditorSceneEditCoordinator gizmo begin requires a SceneWorld",
                                     ErrorSubsystem::Editor);
        }
        if (activeDocument_ == nullptr) {
            return Result<void>::Err(
                ErrorCode::InvalidState,
                "EditorSceneEditCoordinator gizmo begin requires an active document",
                ErrorSubsystem::Editor);
        }

        InteractionIdentity identity{
            .documentGeneration = documentGeneration_,
            .selectionGeneration = selection_->Generation(),
            .entityId = observation.entityId,
        };
        DUCT_TRY(interaction_->BeginGizmo(identity, observation.operation, observation.source,
                                          *activeDocument_, *editContext_->sceneWorld,
                                          SelectedSceneIds(), toolSettings_.pivotPoint,
                                          toolSettings_.space));
        interaction_->ObserveOwner();
        if (observation.changed)
            return previewObserved();
        return Result<void>::Ok();
    }

    interaction_->ObserveOwner();
    if (ownerFacts.navigationCaptured) {
        return cancelObserved(InteractionCancelReason::PointerCaptureLost);
    }
    if (!ownerFacts.imageFocused) {
        return cancelObserved(InteractionCancelReason::ViewportFocusLost);
    }
    const auto* identity = interaction_->Identity();
    if (identity == nullptr) {
        return cancelObserved(InteractionCancelReason::TargetInvalidated);
    }
    const auto* frozenOperation = interaction_->GizmoOperation();
    if (frozenOperation != nullptr && observation.available &&
        observation.operation != *frozenOperation) {
        return cancelObserved(InteractionCancelReason::ToolChanging);
    }
    if (!observation.available || observation.entityId.IsNull() ||
        observation.entityId != identity->entityId) {
        return cancelObserved(InteractionCancelReason::TargetInvalidated);
    }
    if (!TransformIsFinite(observation.source) || !TransformIsFinite(observation.candidate)) {
        return cancelObserved(InteractionCancelReason::PreviewFailed);
    }
    if (editContext_->sceneWorld == nullptr) {
        return cancelObserved(InteractionCancelReason::TargetInvalidated);
    }

    if (observation.usingGizmo) {
        if (!observation.changed) {
            return Result<void>::Ok();
        }
        return previewObserved();
    }

    if (!observation.ended) {
        return cancelObserved(InteractionCancelReason::PointerCaptureLost);
    }

    const auto* before = interaction_->GizmoBefore();
    if (before == nullptr) {
        return cancelObserved(InteractionCancelReason::TargetInvalidated);
    }
    if (TransformsNearlyEqual(*before, observation.candidate)) {
        return interaction_->FinishWithoutCommand();
    }
    DUCT_TRY(previewObserved());
    return interaction_->CommitGizmo();
}

auto SceneEditCoordinator::InspectorInputGeneration() const noexcept -> std::uint64_t {
    return interaction_->InspectorInputGeneration();
}

auto SceneEditCoordinator::ActiveInspectorKey() const noexcept -> const UiKey* {
    return interaction_->InspectorKey();
}

auto SceneEditCoordinator::DispatchInspector(std::span<const inspector::Intent> intents,
                                             const inspector::OwnerObservation& observation,
                                             const InspectorProjection& projection,
                                             const editor_framework::ReflectionContext& reflection,
                                             const inspector::OwnerObservation& quickObservation)
    -> Result<void> {
    for (const auto& intent : intents) {
        if (const auto* layer = std::get_if<inspector::SetEntityLayerIntent>(&intent)) {
            if (CanEditScene()) {
                DUCT_TRY_ASSIGN(auto id, projection.ResolveLayer(layer->index));
                auto selected = SelectedSceneIds();
                std::erase_if(selected, [&](auto entity) {
                    return editContext_->sceneWorld->GetEntityLayer(entity) == id;
                });
                if (!selected.empty())
                    DUCT_TRY(AssignEntitiesLayer(selected, id));
            }
        }
    }
    const auto primary = PrimarySceneEntity();
    if (interaction_->Kind() == InteractionKind::GizmoTransform)
        return Result<void>::Ok();
    if (auto locked = primary ? FindLockSource(*primary) : std::nullopt) {
        if (std::ranges::any_of(intents, [](const auto& intent) {
                return std::holds_alternative<inspector::EditPropertyIntent>(intent) ||
                       std::holds_alternative<inspector::InvokeActionIntent>(intent) ||
                       std::holds_alternative<inspector::AssignAssetIntent>(intent);
            })) {
            pendingLockPulse_ = locked;
        }
        return Result<void>::Ok();
    }

    const auto makeCommand = [&](const InspectorPropertyAddress& address,
                                 const inspector::PropertyValue& value)
        -> Result<std::unique_ptr<editor_documents::SetTrivialReflectedPropertyCommand>> {
        if (editContext_->sceneWorld == nullptr) {
            return Result<std::unique_ptr<editor_documents::SetTrivialReflectedPropertyCommand>>::
                Err(ErrorCode::InvalidState,
                    "EditorSceneEditCoordinator Inspector write requires a SceneWorld",
                    ErrorSubsystem::Editor);
        }
        DUCT_TRY_ASSIGN(core::PropertyInfo property, ResolveInspectorProperty(address, reflection));
        math::float3 previousVector;
        const auto* vector = property.type == core::PropertyType::Float3
                                 ? std::get_if<math::float3>(&value)
                                 : nullptr;
        if (vector && !math::IsFinite(*vector)) {
            const auto entity = editContext_->sceneWorld->FindBySceneId(address.entity);
            if (!entity)
                return Result<
                    std::unique_ptr<editor_documents::SetTrivialReflectedPropertyCommand>>::
                    Err(ErrorCode::EntityNotFound, "Inspector property entity no longer exists",
                        ErrorSubsystem::Editor);
            DUCT_TRY_ASSIGN(auto instance,
                            reflection.Editors().GetInstance(editContext_->sceneWorld->GetWorld(),
                                                             *entity, address.componentTypeHash));
            if (!instance.IsPresent())
                return Result<
                    std::unique_ptr<editor_documents::SetTrivialReflectedPropertyCommand>>::
                    Err(ErrorCode::ComponentRequired,
                        "Inspector property component no longer exists", ErrorSubsystem::Editor);
            DUCT_TRY(property.CopyValue(instance.instance, &previousVector));
        }
        DUCT_TRY_ASSIGN(
            const void* newValue,
            ValidateInspectorValue(property, value, reflection,
                                   vector && !math::IsFinite(*vector) ? &previousVector : nullptr));
        return editor_documents::SetTrivialReflectedPropertyCommand::Create(
            *editContext_->sceneWorld, reflection.Editors(), address.entity,
            address.componentTypeHash, std::move(property), newValue);
    };

    const auto makeOceanPreset = [&](const InspectorPropertyAddress& address,
                                     const inspector::PropertyValue& value)
        -> Result<std::unique_ptr<editor_framework::ICommand>> {
        DUCT_TRY_ASSIGN(auto presetProperty, ResolveInspectorProperty(address, reflection));
        DUCT_TRY_ASSIGN(const auto presetValue,
                        ValidateInspectorValue(presetProperty, value, reflection, nullptr));
        auto& world = *editContext_->sceneWorld;
        const auto entity = world.FindBySceneId(address.entity);
        const auto* current =
            entity ? world.GetWorld().TryGetComponent<scene::OceanComponent>(*entity) : nullptr;
        if (!current)
            return Result<std::unique_ptr<editor_framework::ICommand>>::Err(
                ErrorCode::ComponentRequired, "Ocean preset requires a live Ocean",
                ErrorSubsystem::Editor);
        auto after = *current;
        scene::ApplyOceanPreset(after, static_cast<scene::OceanPreset>(
                                           *static_cast<const std::uint64_t*>(presetValue)));
        DUCT_TRY_ASSIGN(const auto type,
                        reflection.Types().GetComponentType(address.componentTypeHash));
        std::vector<std::unique_ptr<editor_framework::ICommand>> commands;
        const auto add = [&]<class T>(std::string_view name, T previous, T next) -> Result<void> {
            if (previous == next)
                return Result<void>::Ok();
            const auto& fields = type.get().properties;
            const auto property = std::ranges::find(fields, name, &core::PropertyInfo::name);
            if (property == fields.end())
                return Result<void>::Err(ErrorCode::InvalidState,
                                         "Ocean preset field is not reflected",
                                         ErrorSubsystem::Editor);
            DUCT_TRY_ASSIGN(auto child,
                            editor_documents::SetTrivialReflectedPropertyCommand::Create(
                                world, reflection.Editors(), address.entity,
                                address.componentTypeHash, *property, &next));
            commands.push_back(std::move(child));
            return Result<void>::Ok();
        };
        DUCT_TRY(add("preset", current->preset, after.preset));
        for (const auto& field : scene::OceanScalarFields())
            DUCT_TRY(add(field.name, current->*field.member, after.*field.member));
        if (commands.empty())
            return Result<std::unique_ptr<editor_framework::ICommand>>::Ok(nullptr);
        DUCT_TRY_ASSIGN(auto compound, editor_framework::CompositeCommand::Create(
                                           "Set Ocean Preset", std::move(commands)));
        return Result<std::unique_ptr<editor_framework::ICommand>>::Ok(std::move(compound));
    };

    const auto beginContinuous = [&](UiKey key,
                                     const InspectorPropertyAddress& address) -> Result<void> {
        if (activeDocument_ == nullptr) {
            return Result<void>::Err(
                ErrorCode::InvalidState,
                "EditorSceneEditCoordinator Inspector begin requires an active document",
                ErrorSubsystem::Editor);
        }
        InteractionIdentity identity{
            .documentGeneration = documentGeneration_,
            .selectionGeneration = selection_->Generation(),
            .entityId = address.entity,
        };
        DUCT_TRY(interaction_->BeginInspector(identity, key, address, *activeDocument_));
        return Result<void>::Ok();
    };

    std::vector<bool> consumed(intents.size(), false);
    auto dispatched = Result<void>::Ok();
    for (std::size_t index = 0; index < intents.size(); ++index) {
        if (consumed[index]) {
            continue;
        }
        const auto* edit = AsPropertyEdit(intents[index]);
        if (edit == nullptr) {
            continue;
        }
        consumed[index] = true;

        const auto applyFailure = [&](Result<void> error) -> Result<void> {
            if (interaction_->Kind() == InteractionKind::InspectorProperty) {
                auto cancelled = CancelActive(InteractionCancelReason::PreviewFailed);
                if (cancelled.IsErr()) {
                    return Result<void>::Err(
                        std::move(error).TakeError().WithRelated(std::move(cancelled).TakeError()));
                }
            }
            return error;
        };

        switch (edit->phase) {
        case inspector::PropertyEditPhase::Begin: {
            std::size_t updateIndex = intents.size();
            std::size_t commitIndex = intents.size();
            for (std::size_t look = index + 1; look < intents.size(); ++look) {
                const auto* next = AsPropertyEdit(intents[look]);
                if (next == nullptr || next->key != edit->key) {
                    continue;
                }
                if (next->phase == inspector::PropertyEditPhase::Begin ||
                    next->phase == inspector::PropertyEditPhase::Cancel) {
                    break;
                }
                if (next->phase == inspector::PropertyEditPhase::Update &&
                    updateIndex == intents.size()) {
                    updateIndex = look;
                }
                if (next->phase == inspector::PropertyEditPhase::Commit) {
                    commitIndex = look;
                    break;
                }
            }
            auto resolved = projection.ResolveProperty(edit->key);
            if (resolved.IsErr()) {
                dispatched = applyFailure(Result<void>::Err(std::move(resolved).TakeError()));
                break;
            }
            const InspectorPropertyAddress address = std::move(resolved).Unwrap();
            // A replacement control has already started receiving input. Roll back a lost
            // previous owner without invalidating the new control's native input generation.
            if (interaction_->Kind() == InteractionKind::InspectorProperty) {
                dispatched = interaction_->CancelInspector();
                if (dispatched.IsErr())
                    break;
            }
            if (commitIndex < intents.size() && updateIndex < intents.size()) {
                const auto* update = AsPropertyEdit(intents[updateIndex]);
                if (address.componentTypeHash == scene::OceanComponent::StaticTypeHash() &&
                    address.propertyName == "preset") {
                    consumed[updateIndex] = consumed[commitIndex] = true;
                    auto command = makeOceanPreset(address, update->value);
                    if (command.IsErr()) {
                        dispatched =
                            applyFailure(Result<void>::Err(std::move(command).TakeError()));
                    } else if (auto owned = std::move(command).Unwrap()) {
                        if (!activeDocument_) {
                            dispatched =
                                Result<void>::Err(ErrorCode::InvalidState,
                                                  "Ocean preset requires an active scene document",
                                                  ErrorSubsystem::Editor);
                        } else {
                            dispatched = activeDocument_->CommandStack().Execute(
                                std::move(owned), activeDocument_->CommandContext());
                        }
                    }
                    break;
                }
                auto command = makeCommand(address, update->value);
                if (command.IsErr()) {
                    dispatched = applyFailure(Result<void>::Err(std::move(command).TakeError()));
                    break;
                }
                if (activeDocument_ == nullptr) {
                    dispatched = applyFailure(Result<void>::Err(
                        ErrorCode::InvalidState,
                        "EditorSceneEditCoordinator Inspector write requires an active document",
                        ErrorSubsystem::Editor));
                    break;
                }
                auto owned = std::move(command).Unwrap();
                consumed[updateIndex] = true;
                consumed[commitIndex] = true;
                if (!owned->WritesDistinctValue()) {
                    break;
                }
                auto executed = activeDocument_->CommandStack().Execute(
                    std::move(owned), activeDocument_->CommandContext());
                if (executed.IsErr()) {
                    dispatched = applyFailure(std::move(executed));
                    break;
                }
                break;
            }
            auto begun = beginContinuous(edit->key, address);
            if (begun.IsErr()) {
                dispatched = applyFailure(std::move(begun));
                break;
            }
            break;
        }
        case inspector::PropertyEditPhase::Update: {
            if (interaction_->Kind() != InteractionKind::InspectorProperty ||
                interaction_->InspectorKey() == nullptr ||
                *interaction_->InspectorKey() != edit->key) {
                dispatched = applyFailure(
                    Result<void>::Err(ErrorCode::InvalidState,
                                      "Inspector property update does not match the active edit",
                                      ErrorSubsystem::Editor));
                break;
            }
            const auto* frozen = interaction_->InspectorAddress();
            if (frozen == nullptr) {
                dispatched = applyFailure(Result<void>::Err(
                    ErrorCode::InvalidState, "Inspector property update has no frozen address",
                    ErrorSubsystem::Editor));
                break;
            }
            auto projected = projection.ResolveProperty(edit->key);
            if (projected.IsErr()) {
                dispatched = applyFailure(Result<void>::Err(std::move(projected).TakeError()));
                break;
            }
            if (projected.Unwrap() != *frozen) {
                dispatched = applyFailure(CancelActive(InteractionCancelReason::TargetInvalidated));
                break;
            }
            auto command = makeCommand(*frozen, edit->value);
            if (command.IsErr()) {
                dispatched = applyFailure(Result<void>::Err(std::move(command).TakeError()));
                break;
            }
            auto owned = std::move(command).Unwrap();
            if (!owned->WritesDistinctValue()) {
                break;
            }
            auto updated = interaction_->UpdateInspector(std::move(owned));
            if (updated.IsErr()) {
                dispatched = applyFailure(std::move(updated));
                break;
            }
            break;
        }
        case inspector::PropertyEditPhase::Commit: {
            if (interaction_->Kind() != InteractionKind::InspectorProperty ||
                interaction_->InspectorKey() == nullptr ||
                *interaction_->InspectorKey() != edit->key) {
                dispatched = applyFailure(Result<void>::Err(
                    ErrorCode::InvalidState, "Inspector commit does not match the active edit",
                    ErrorSubsystem::Editor));
                break;
            }
            Result<void> committed = Result<void>::Ok();
            if (interaction_->Identity() != nullptr) {
                committed = interaction_->FinishWithoutCommand();
            }
            if (committed.IsErr()) {
                dispatched = applyFailure(std::move(committed));
                break;
            }
            break;
        }
        case inspector::PropertyEditPhase::Cancel: {
            if (interaction_->Kind() != InteractionKind::InspectorProperty) {
                break;
            }
            if (interaction_->InspectorKey() != nullptr &&
                *interaction_->InspectorKey() != edit->key) {
                dispatched = applyFailure(Result<void>::Err(
                    ErrorCode::InvalidState, "Inspector cancel does not match the active edit",
                    ErrorSubsystem::Editor));
                break;
            }
            auto cancelled = interaction_->CancelInspector();
            if (cancelled.IsErr()) {
                dispatched = std::move(cancelled);
                break;
            }
            break;
        }
        }
        if (dispatched.IsErr()) {
            return dispatched;
        }
    }

    if (interaction_->Kind() != InteractionKind::InspectorProperty) {
        return Result<void>::Ok();
    }
    const auto* key = interaction_->InspectorKey();
    const auto& owner =
        key != nullptr && quickObservation.observedKey == *key ? quickObservation : observation;
    if (owner.paneDrawn && key != nullptr && owner.observedKey == *key) {
        interaction_->ObserveOwner();
        if (!owner.pointerInsideControl && !owner.ownsEditFocus) {
            return CancelActive(InteractionCancelReason::PointerLeftControl);
        }
    }
    return Result<void>::Ok();
}

} // namespace duct::editor
