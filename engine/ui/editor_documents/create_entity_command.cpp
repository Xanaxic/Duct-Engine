#include "engine/ui/editor_documents/create_entity_command.h"

#include "engine/core/error/error_code.h"
#include "engine/scene/scene_world.h"
#include "engine/ui/editor_documents/scene_command_support_internal.h"

#include <string>
#include <utility>

namespace duct::editor_documents {

CreateEntityCommand::CreateEntityCommand(std::optional<core::SceneEntityId> parentId,
                                         std::string initialName)
    : entityId_(core::GenerateSceneEntityIdV4()), parentId_(parentId),
      initialName_(std::move(initialName)) {}

auto CreateEntityCommand::Apply(editor_framework::ICommandContext& ctx) -> Result<void> {
    auto worldResult = detail::ResolveSceneWorld(ctx, "CreateEntityCommand");
    if (worldResult.IsErr()) {
        return Result<void>::Err(std::move(worldResult).TakeError());
    }
    scene::World& world = *worldResult.Unwrap();

    std::optional<ecs::EntityHandle> parent;
    if (parentId_.has_value()) {
        parent = world.FindBySceneId(*parentId_);
        if (!parent.has_value()) {
            return Result<void>::Err(
                ErrorCode::EntityNotFound,
                "CreateEntityCommand: parent SceneEntityId not found in SceneWorld",
                duct::ErrorSubsystem::Editor);
        }
    }

    auto created = world.CreateEntityWithId(entityId_);
    if (created.IsErr()) {
        return duct::PropagateError(std::move(created).TakeError(),
                                    "CreateEntityCommand: create entity");
    }
    const ecs::EntityHandle entity = created.Unwrap();

    if (!initialName_.empty()) {
        auto named = world.SetName(entity, initialName_);
        if (named.IsErr()) {
            return detail::RollbackCreatedEntity(
                world, entity,
                std::move(named).TakeError().WithContext("CreateEntityCommand: set initial name"));
        }
    }

    if (parent.has_value()) {
        auto parented = world.SetParent(entity, *parent);
        if (parented.IsErr()) {
            return detail::RollbackCreatedEntity(
                world, entity,
                std::move(parented).TakeError().WithContext("CreateEntityCommand: set parent"));
        }
    }

    return Result<void>::Ok();
}

auto CreateEntityCommand::Revert(editor_framework::ICommandContext& ctx) -> Result<void> {
    return detail::RevertCreatedEntity(ctx, entityId_, "CreateEntityCommand");
}

auto CreateEntityCommand::Label() const -> std::string_view {
    return "Create Entity";
}

} // namespace duct::editor_documents
