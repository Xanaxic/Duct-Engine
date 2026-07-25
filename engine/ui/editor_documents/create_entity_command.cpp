#include "engine/ui/editor_documents/create_entity_command.h"

#include "engine/core/error/error_code.h"
#include "engine/scene/scene_world.h"
#include "engine/ui/editor_documents/scene_command_context.h"

#include <string>
#include <utility>

namespace duct::editor_documents {

namespace {

[[nodiscard]] auto ResolveSceneWorld(editor_framework::IEditorCommandContext& ctx,
                                     std::string_view commandName) -> Result<scene::SceneWorld*> {
    auto* sceneContext = dynamic_cast<SceneCommandContext*>(&ctx);
    if (sceneContext == nullptr) {
        return Result<scene::SceneWorld*>::Err(ErrorCode::ComponentTypeMismatch,
                                               std::string(commandName) +
                                                   ": expected SceneCommandContext",
                                               duct::ErrorSubsystem::Editor);
    }
    return Result<scene::SceneWorld*>::Ok(&sceneContext->World());
}

[[nodiscard]] auto RollbackCreatedEntity(scene::SceneWorld& world, ecs::EntityHandle entity,
                                         Error error) -> Result<void> {
    auto rollback = world.DestroyEntity(entity);
    if (rollback.IsErr()) {
        error = std::move(error).WithRelated(std::move(rollback).TakeError());
    }
    return Result<void>::Err(std::move(error));
}

} // namespace

CreateEntityCommand::CreateEntityCommand(std::optional<core::SceneEntityId> parentId,
                                         std::string initialName)
    : entityId_(core::GenerateSceneEntityIdV4()), parentId_(parentId),
      initialName_(std::move(initialName)) {}

auto CreateEntityCommand::Apply(editor_framework::IEditorCommandContext& ctx) -> Result<void> {
    auto worldResult = ResolveSceneWorld(ctx, "CreateEntityCommand");
    if (worldResult.IsErr()) {
        return Result<void>::Err(std::move(worldResult).TakeError());
    }
    scene::SceneWorld& world = *worldResult.Unwrap();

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
            return RollbackCreatedEntity(
                world, entity,
                std::move(named).TakeError().WithContext("CreateEntityCommand: set initial name"));
        }
    }

    if (parent.has_value()) {
        auto parented = world.SetParent(entity, *parent);
        if (parented.IsErr()) {
            return RollbackCreatedEntity(
                world, entity,
                std::move(parented).TakeError().WithContext("CreateEntityCommand: set parent"));
        }
    }

    return Result<void>::Ok();
}

auto CreateEntityCommand::Revert(editor_framework::IEditorCommandContext& ctx) -> Result<void> {
    auto worldResult = ResolveSceneWorld(ctx, "CreateEntityCommand");
    if (worldResult.IsErr()) {
        return Result<void>::Err(std::move(worldResult).TakeError());
    }
    scene::SceneWorld& world = *worldResult.Unwrap();

    auto entity = world.FindBySceneId(entityId_);
    if (!entity.has_value()) {
        return Result<void>::Err(
            ErrorCode::EntityNotFound,
            "CreateEntityCommand: created SceneEntityId not found during revert",
            duct::ErrorSubsystem::Editor);
    }
    if (!world.GetChildren(*entity).empty()) {
        return Result<void>::Err(
            ErrorCode::InvalidState,
            "CreateEntityCommand: refusing to revert while the created entity owns children",
            duct::ErrorSubsystem::Editor);
    }

    auto destroyed = world.DestroyEntity(*entity);
    if (destroyed.IsErr()) {
        return duct::PropagateError(std::move(destroyed).TakeError(),
                                    "CreateEntityCommand: destroy entity");
    }
    return Result<void>::Ok();
}

auto CreateEntityCommand::Label() const -> std::string_view {
    return "Create Entity";
}

} // namespace duct::editor_documents
