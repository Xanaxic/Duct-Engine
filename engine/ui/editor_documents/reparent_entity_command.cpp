#include "engine/ui/editor_documents/reparent_entity_command.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/scene/scene_world.h"
#include "engine/scene/systems/compute_world_transforms.h"
#include "engine/scene/transform_utils.h"
#include "engine/ui/editor_documents/scene_command_support_internal.h"
#include "engine/ui/editor_documents/scene_entity_selection.h"
#include "engine/ui/editor_framework/editor_composite_command.h"

#include <algorithm>
#include <iterator>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace duct::editor_documents {

ReparentEntityCommand::ReparentEntityCommand(ConstructionToken, core::SceneEntityId childId,
                                             std::optional<core::SceneEntityId> beforeParentId,
                                             std::optional<core::SceneEntityId> afterParentId,
                                             std::optional<std::size_t> beforeSiblingIndex,
                                             std::optional<std::size_t> afterSiblingIndex,
                                             scene::Transform beforeLocal,
                                             scene::Transform afterLocal)
    : childId_(childId), beforeParentId_(beforeParentId), afterParentId_(afterParentId),
      beforeSiblingIndex_(beforeSiblingIndex), afterSiblingIndex_(afterSiblingIndex),
      beforeLocal_(beforeLocal), afterLocal_(afterLocal) {}

auto ReparentEntityCommand::Create(scene::World& world, core::SceneEntityId childId,
                                   std::optional<core::SceneEntityId> afterParentId,
                                   std::optional<std::size_t> siblingIndex)
    -> Result<std::unique_ptr<ReparentEntityCommand>> {
    auto child = world.FindBySceneId(childId);
    if (!child.has_value()) {
        return Result<std::unique_ptr<ReparentEntityCommand>>::Err(
            ErrorCode::EntityNotFound,
            "ReparentEntityCommand: child SceneEntityId not found in SceneWorld",
            duct::ErrorSubsystem::Editor);
    }

    std::optional<core::SceneEntityId> beforeParentId;
    const auto beforeParent = world.GetParent(*child);
    if (beforeParent.has_value()) {
        beforeParentId = world.GetSceneId(*beforeParent);
        if (!beforeParentId.has_value()) {
            return Result<std::unique_ptr<ReparentEntityCommand>>::Err(
                ErrorCode::InvalidData,
                "ReparentEntityCommand: current parent has no persistent SceneEntityId",
                duct::ErrorSubsystem::Editor);
        }
    }
    DUCT_TRY_ASSIGN(const auto beforeSiblingIndex,
                    detail::FindSiblingIndex(world, beforeParent.value_or(ecs::kNullEntity), *child,
                                             "ReparentEntityCommand"));

    if (beforeParentId == afterParentId && !siblingIndex) {
        return Result<std::unique_ptr<ReparentEntityCommand>>::Err(
            ErrorCode::InvalidData, "ReparentEntityCommand: requested parent is already active",
            duct::ErrorSubsystem::Editor);
    }

    auto afterSiblingIndex = siblingIndex.value_or(world.GetRootEntities().size());
    scene::ComputeWorldTransforms(world.GetWorld()).OnUpdate();
    const auto* local = world.GetWorld().TryGetComponent<scene::Transform>(*child);
    const auto* resolved = world.GetWorld().TryGetComponent<scene::LocalToWorld>(*child);
    if (local == nullptr || resolved == nullptr) {
        return Result<std::unique_ptr<ReparentEntityCommand>>::Err(
            ErrorCode::ComponentTypeNotFound, "Reparent child has no transform",
            ErrorSubsystem::Editor);
    }
    const auto beforeLocal = *local;
    const auto childWorld = resolved->matrix;
    auto parentWorld = math::float4x4::Identity();
    if (afterParentId.has_value()) {
        auto afterParent = world.FindBySceneId(*afterParentId);
        if (!afterParent.has_value()) {
            return Result<std::unique_ptr<ReparentEntityCommand>>::Err(
                ErrorCode::EntityNotFound,
                "ReparentEntityCommand: destination parent SceneEntityId not found in SceneWorld",
                duct::ErrorSubsystem::Editor);
        }
        if (!siblingIndex) {
            afterSiblingIndex = world.GetChildren(*afterParent).size();
        }
        const auto* resolvedParent =
            world.GetWorld().TryGetComponent<scene::LocalToWorld>(*afterParent);
        if (resolvedParent == nullptr) {
            return Result<std::unique_ptr<ReparentEntityCommand>>::Err(
                ErrorCode::ComponentTypeNotFound, "Reparent destination has no world transform",
                ErrorSubsystem::Editor);
        }
        parentWorld = resolvedParent->matrix;
    }

    auto afterLocal = beforeLocal;
    if (beforeParentId != afterParentId) {
        DUCT_TRY_ASSIGN(afterLocal, scene::DecomposeWorldMatrixToLocal(childWorld, parentWorld));
    }
    auto command = std::make_unique<ReparentEntityCommand>(
        ConstructionToken{}, childId, beforeParentId, afterParentId, beforeSiblingIndex,
        afterSiblingIndex, beforeLocal, afterLocal);
    return Result<std::unique_ptr<ReparentEntityCommand>>::Ok(std::move(command));
}

auto ReparentEntityCommand::WriteParent(editor_framework::ICommandContext& ctx,
                                        const std::optional<core::SceneEntityId>& parentId,
                                        const std::optional<std::size_t>& siblingIndex,
                                        const scene::Transform& local) -> Result<void> {
    auto worldResult = detail::ResolveSceneWorld(ctx, "ReparentEntityCommand");
    if (worldResult.IsErr()) {
        return Result<void>::Err(std::move(worldResult).TakeError());
    }
    scene::World& world = *worldResult.Unwrap();

    auto child = world.FindBySceneId(childId_);
    if (!child.has_value()) {
        return Result<void>::Err(
            ErrorCode::EntityNotFound,
            "ReparentEntityCommand: child SceneEntityId not found during apply/revert",
            duct::ErrorSubsystem::Editor);
    }

    if (world.GetWorld().TryGetComponent<scene::Transform>(*child) == nullptr) {
        return Result<void>::Err(ErrorCode::ComponentRequired,
                                 "Reparent child lost its transform before apply/revert",
                                 ErrorSubsystem::Editor);
    }

    if (!siblingIndex.has_value()) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "ReparentEntityCommand: placement requires a sibling index",
                                 duct::ErrorSubsystem::Editor);
    }
    if (!parentId.has_value()) {
        DUCT_TRY(world.ClearParentAt(*child, *siblingIndex));
        return world.SetTransform(*child, local);
    }

    auto parent = world.FindBySceneId(*parentId);
    if (!parent.has_value()) {
        return Result<void>::Err(
            ErrorCode::EntityNotFound,
            "ReparentEntityCommand: parent SceneEntityId not found during apply/revert",
            duct::ErrorSubsystem::Editor);
    }

    DUCT_TRY(world.SetParentAt(*child, *parent, *siblingIndex));
    return world.SetTransform(*child, local);
}

auto ReparentEntityCommand::Apply(editor_framework::ICommandContext& ctx) -> Result<void> {
    return WriteParent(ctx, afterParentId_, afterSiblingIndex_, afterLocal_);
}

auto ReparentEntityCommand::Revert(editor_framework::ICommandContext& ctx) -> Result<void> {
    return WriteParent(ctx, beforeParentId_, beforeSiblingIndex_, beforeLocal_);
}

auto ReparentEntityCommand::Label() const -> std::string_view {
    return "Reparent Entity";
}

auto CanReparentEntities(const scene::World& world, std::span<const core::SceneEntityId> selected,
                         std::optional<core::SceneEntityId> parent) -> bool {
    const auto filtered = FilterSelectedRoots(world, selected);
    if (filtered.IsErr())
        return false;
    if (parent.has_value()) {
        const auto handle = world.FindBySceneId(*parent);
        if (!handle.has_value())
            return false;
        auto ancestor = world.GetParent(*handle);
        while (ancestor.has_value()) {
            const auto id = world.GetSceneId(*ancestor);
            if (id.has_value() && std::ranges::find(selected, *id) != selected.end())
                return false;
            ancestor = world.GetParent(*ancestor);
        }
    }
    return std::ranges::any_of(filtered.Unwrap(), [&](auto id) {
        return id != parent &&
               (parent.has_value() || world.GetParent(*world.FindBySceneId(id)).has_value());
    });
}

auto CreateReparentEntitiesCommand(scene::World& world,
                                   std::span<const core::SceneEntityId> selected,
                                   std::optional<core::SceneEntityId> parent,
                                   std::optional<std::size_t> siblingIndex)
    -> Result<std::unique_ptr<editor_framework::ICommand>> {
    DUCT_TRY_ASSIGN(auto roots, FilterSelectedRoots(world, selected));
    const auto parentHandle =
        parent ? world.FindBySceneId(*parent) : std::optional{ecs::kNullEntity};
    if (!parentHandle) {
        return Result<std::unique_ptr<editor_framework::ICommand>>::Err(
            ErrorCode::EntityNotFound, "Reparent destination was not found",
            ErrorSubsystem::Editor);
    }
    if (!siblingIndex) {
        std::erase_if(roots, [&](auto id) {
            return id == parent || (!parent && !world.GetParent(*world.FindBySceneId(id)));
        });
    }

    std::unordered_set<ecs::EntityHandle, ecs::EntityHandle::Hash> moving;
    for (auto id : roots) {
        moving.insert(*world.FindBySceneId(id));
    }
    for (auto ancestor = *parentHandle; !ancestor.IsNull();
         ancestor = world.GetParent(ancestor).value_or(ecs::kNullEntity)) {
        if (moving.contains(ancestor)) {
            return Result<std::unique_ptr<editor_framework::ICommand>>::Err(
                ErrorCode::InvalidData, "Cannot move into a selected subtree",
                ErrorSubsystem::Editor);
        }
    }
    if (siblingIndex) {
        // The UI may have selected the sources in any order. The stored tree supplies their order.
        auto pending = world.GetRootEntities();
        std::ranges::reverse(pending);
        roots.clear();
        while (!pending.empty()) {
            const auto entity = pending.back();
            pending.pop_back();
            if (moving.contains(entity)) {
                roots.push_back(*world.GetSceneId(entity));
                continue;
            }
            const auto children = world.GetChildren(entity);
            pending.insert(pending.end(), children.rbegin(), children.rend());
        }
    }

    auto remaining = parent ? world.GetChildren(*parentHandle) : world.GetRootEntities();
    const auto beforeDestination = remaining;
    std::erase_if(remaining, [&](auto entity) { return moving.contains(entity); });
    const auto slot = siblingIndex.value_or(remaining.size());
    if (slot > remaining.size()) {
        return Result<std::unique_ptr<editor_framework::ICommand>>::Err(
            ErrorCode::InvalidData, "Reparent insertion index is out of range",
            ErrorSubsystem::Editor);
    }
    const auto anchor = slot < remaining.size() ? remaining[slot] : ecs::kNullEntity;
    std::vector<ecs::EntityHandle> ordered;
    ordered.reserve(roots.size());
    for (auto id : roots) {
        ordered.push_back(*world.FindBySceneId(id));
    }
    remaining.insert(remaining.begin() + static_cast<std::ptrdiff_t>(slot), ordered.begin(),
                     ordered.end());
    if (remaining == beforeDestination) {
        return Result<std::unique_ptr<editor_framework::ICommand>>::Ok(nullptr);
    }

    // Simulate each command's input. A fixed unselected anchor preserves the requested
    // slot while not-yet-moved sources still occupy their old positions.
    std::unordered_map<ecs::EntityHandle, std::vector<ecs::EntityHandle>, ecs::EntityHandle::Hash>
        order;
    order.emplace(*parentHandle, beforeDestination);
    std::vector<std::unique_ptr<editor_framework::ICommand>> commands;
    for (std::size_t i = 0; i < roots.size(); ++i) {
        const auto entity = ordered[i];
        const auto oldParent = world.GetParent(entity).value_or(ecs::kNullEntity);
        auto source = order.find(oldParent);
        if (source == order.end()) {
            source = order
                         .emplace(oldParent, oldParent.IsNull() ? world.GetRootEntities()
                                                                : world.GetChildren(oldParent))
                         .first;
        }
        auto& previous = source->second;
        const auto found = std::ranges::find(previous, entity);
        if (found == previous.end()) {
            return Result<std::unique_ptr<editor_framework::ICommand>>::Err(
                ErrorCode::InvalidData, "Missing source in its sibling list",
                ErrorSubsystem::Editor);
        }
        const auto before = static_cast<std::size_t>(found - previous.begin());
        previous.erase(found);
        auto& destination = order.at(*parentHandle);
        const auto insertion = std::ranges::find(destination, anchor);
        const auto after = static_cast<std::size_t>(insertion - destination.begin());
        destination.insert(insertion, entity);
        if (oldParent != *parentHandle || before != after) {
            DUCT_TRY_ASSIGN(auto command,
                            ReparentEntityCommand::Create(world, roots[i], parent, after));
            command->beforeSiblingIndex_ = before;
            commands.push_back(std::move(command));
        }
    }
    if (commands.size() == 1) {
        return Result<std::unique_ptr<editor_framework::ICommand>>::Ok(std::move(commands.front()));
    }
    return editor_framework::CompositeCommand::Create(
               parent.has_value() ? "Set Parent" : "Clear Parent", std::move(commands))
        .Map([](auto command) -> std::unique_ptr<editor_framework::ICommand> { return command; });
}

} // namespace duct::editor_documents
