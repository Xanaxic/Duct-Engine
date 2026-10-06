#include "engine/ui/editor_documents/scene_command_support_internal.h"

#include "engine/core/error/error_code.h"
#include "engine/scene/scene_world.h"
#include "engine/ui/editor_documents/scene_command_context.h"

#include <algorithm>
#include <iterator>
#include <string>
#include <utility>

namespace duct::editor_documents::detail {

auto FilterSelectedRoots(const scene::World& world, std::span<const core::SceneEntityId> selected)
    -> Result<std::vector<core::SceneEntityId>> {
    std::vector<core::SceneEntityId> roots;
    for (const auto id : selected) {
        const auto handle = world.FindBySceneId(id);
        if (!handle.has_value()) {
            return Result<std::vector<core::SceneEntityId>>::Err(
                ErrorCode::EntityNotFound, "Selected SceneEntityId not found in SceneWorld",
                ErrorSubsystem::Editor);
        }
        auto ancestor = world.GetParent(*handle);
        while (ancestor.has_value()) {
            const auto ancestorId = world.GetSceneId(*ancestor);
            if (ancestorId.has_value() &&
                std::find(selected.begin(), selected.end(), *ancestorId) != selected.end()) {
                break;
            }
            ancestor = world.GetParent(*ancestor);
        }
        if (!ancestor.has_value()) {
            roots.push_back(id);
        }
    }
    return Result<std::vector<core::SceneEntityId>>::Ok(std::move(roots));
}

auto ResolveSceneWorld(editor_framework::ICommandContext& ctx, std::string_view commandName)
    -> Result<scene::World*> {
    auto* sceneContext = dynamic_cast<SceneCommandContext*>(&ctx);
    if (sceneContext == nullptr) {
        return Result<scene::World*>::Err(ErrorCode::ComponentTypeMismatch,
                                          std::string(commandName) +
                                              ": expected SceneCommandContext",
                                          duct::ErrorSubsystem::Editor);
    }
    return Result<scene::World*>::Ok(&sceneContext->World());
}

auto FindSiblingIndex(const scene::World& world, ecs::EntityHandle parent, ecs::EntityHandle child,
                      std::string_view commandName) -> Result<std::size_t> {
    const auto children = world.GetChildren(parent);
    const auto found = std::find(children.begin(), children.end(), child);
    if (found == children.end()) {
        return Result<std::size_t>::Err(ErrorCode::InvalidData,
                                        std::string(commandName) +
                                            ": Parent/Children hierarchy is inconsistent",
                                        duct::ErrorSubsystem::Editor);
    }
    return Result<std::size_t>::Ok(
        static_cast<std::size_t>(std::distance(children.begin(), found)));
}

auto RollbackCreatedEntity(scene::World& world, ecs::EntityHandle entity, Error error)
    -> Result<void> {
    auto rollback = world.DestroyEntity(entity);
    if (rollback.IsErr()) {
        error = std::move(error).WithRelated(std::move(rollback).TakeError());
    }
    return Result<void>::Err(std::move(error));
}

auto RevertCreatedEntity(editor_framework::ICommandContext& ctx, core::SceneEntityId entityId,
                         std::string_view commandName) -> Result<void> {
    auto worldResult = ResolveSceneWorld(ctx, commandName);
    if (worldResult.IsErr()) {
        return Result<void>::Err(std::move(worldResult).TakeError());
    }
    scene::World& world = *worldResult.Unwrap();

    auto entity = world.FindBySceneId(entityId);
    if (!entity.has_value()) {
        return Result<void>::Err(ErrorCode::EntityNotFound,
                                 std::string(commandName) +
                                     ": created SceneEntityId not found during revert",
                                 duct::ErrorSubsystem::Editor);
    }
    if (!world.GetChildren(*entity).empty()) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 std::string(commandName) +
                                     ": refusing to revert while the created entity owns children",
                                 duct::ErrorSubsystem::Editor);
    }

    auto destroyed = world.DestroyEntity(*entity);
    if (destroyed.IsErr()) {
        return duct::PropagateError(std::move(destroyed).TakeError(),
                                    std::string(commandName) + ": destroy entity");
    }
    return Result<void>::Ok();
}

} // namespace duct::editor_documents::detail
