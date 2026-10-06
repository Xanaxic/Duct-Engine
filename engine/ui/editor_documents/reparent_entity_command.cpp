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
                                   std::optional<core::SceneEntityId> afterParentId)
    -> Result<std::unique_ptr<ReparentEntityCommand>> {
    auto child = world.FindBySceneId(childId);
    if (!child.has_value()) {
        return Result<std::unique_ptr<ReparentEntityCommand>>::Err(
            ErrorCode::EntityNotFound,
            "ReparentEntityCommand: child SceneEntityId not found in SceneWorld",
            duct::ErrorSubsystem::Editor);
    }

    std::optional<core::SceneEntityId> beforeParentId;
    std::optional<std::size_t> beforeSiblingIndex;
    const auto beforeParent = world.GetParent(*child);
    if (beforeParent.has_value()) {
        beforeParentId = world.GetSceneId(*beforeParent);
        if (!beforeParentId.has_value()) {
            return Result<std::unique_ptr<ReparentEntityCommand>>::Err(
                ErrorCode::InvalidData,
                "ReparentEntityCommand: current parent has no persistent SceneEntityId",
                duct::ErrorSubsystem::Editor);
        }
        auto index =
            detail::FindSiblingIndex(world, *beforeParent, *child, "ReparentEntityCommand");
        if (index.IsErr()) {
            return Result<std::unique_ptr<ReparentEntityCommand>>::Err(
                std::move(index).TakeError());
        }
        beforeSiblingIndex = index.Unwrap();
    }

    if (beforeParentId == afterParentId) {
        return Result<std::unique_ptr<ReparentEntityCommand>>::Err(
            ErrorCode::InvalidData, "ReparentEntityCommand: requested parent is already active",
            duct::ErrorSubsystem::Editor);
    }

    std::optional<std::size_t> afterSiblingIndex;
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
        afterSiblingIndex = world.GetChildren(*afterParent).size();
        const auto* resolvedParent =
            world.GetWorld().TryGetComponent<scene::LocalToWorld>(*afterParent);
        if (resolvedParent == nullptr) {
            return Result<std::unique_ptr<ReparentEntityCommand>>::Err(
                ErrorCode::ComponentTypeNotFound, "Reparent destination has no world transform",
                ErrorSubsystem::Editor);
        }
        parentWorld = resolvedParent->matrix;
    }

    DUCT_TRY_ASSIGN(auto afterLocal, scene::DecomposeWorldMatrixToLocal(childWorld, parentWorld));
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

    if (!parentId.has_value()) {
        if (siblingIndex.has_value()) {
            return Result<void>::Err(
                ErrorCode::InvalidState,
                "ReparentEntityCommand: root parent state must not have a sibling index",
                duct::ErrorSubsystem::Editor);
        }
        DUCT_TRY(world.ClearParent(*child));
        return world.SetTransform(*child, local);
    }

    if (!siblingIndex.has_value()) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "ReparentEntityCommand: parented state requires a sibling index",
                                 duct::ErrorSubsystem::Editor);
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
                                   std::optional<core::SceneEntityId> parent)
    -> Result<std::unique_ptr<editor_framework::ICommand>> {
    DUCT_TRY_ASSIGN(auto roots, FilterSelectedRoots(world, selected));
    struct RemovedSibling {
        std::optional<core::SceneEntityId> parent;
        std::optional<std::size_t> index;
    };
    std::vector<RemovedSibling> removed;
    std::vector<std::unique_ptr<editor_framework::ICommand>> commands;
    for (const auto id : roots) {
        if (id == parent) {
            continue;
        }
        const auto handle = *world.FindBySceneId(id);
        const auto beforeParent = world.GetParent(handle);
        if (!parent.has_value() && !beforeParent.has_value()) {
            continue;
        }
        DUCT_TRY_ASSIGN(auto command, ReparentEntityCommand::Create(world, id, parent));
        const RemovedSibling original{command->beforeParentId_, command->beforeSiblingIndex_};
        // Each command captures the hierarchy it will see during forward execution. Reverse
        // execution can then restore an index without relying on siblings restored later.
        for (const auto& previous : removed) {
            if (original.parent == previous.parent && original.index.has_value() &&
                previous.index.has_value() && *previous.index < *original.index) {
                --*command->beforeSiblingIndex_;
            }
        }
        if (command->afterSiblingIndex_.has_value()) {
            *command->afterSiblingIndex_ += commands.size();
        }
        removed.push_back(original);
        commands.push_back(std::move(command));
    }
    if (commands.empty()) {
        return Result<std::unique_ptr<editor_framework::ICommand>>::Ok(nullptr);
    }
    if (commands.size() == 1) {
        return Result<std::unique_ptr<editor_framework::ICommand>>::Ok(std::move(commands.front()));
    }
    return editor_framework::CompositeCommand::Create(
               parent.has_value() ? "Set Parent" : "Clear Parent", std::move(commands))
        .Map([](auto command) -> std::unique_ptr<editor_framework::ICommand> { return command; });
}

} // namespace duct::editor_documents
