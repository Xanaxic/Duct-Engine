#include "engine/ui/editor_documents/delete_entity_command.h"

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

[[nodiscard]] auto ResolveRoot(scene::SceneWorld& world, core::SceneEntityId rootId,
                               std::string_view commandName) -> Result<ecs::EntityHandle> {
    const auto root = world.FindBySceneId(rootId);
    if (!root.has_value()) {
        return Result<ecs::EntityHandle>::Err(ErrorCode::EntityNotFound,
                                              std::string(commandName) +
                                                  ": root SceneEntityId not found in SceneWorld",
                                              duct::ErrorSubsystem::Editor);
    }
    return Result<ecs::EntityHandle>::Ok(*root);
}

} // namespace

auto DeleteEntityCommand::Create(scene::SceneWorld& world, core::SceneEntityId rootId)
    -> Result<std::unique_ptr<DeleteEntityCommand>> {
    auto root = ResolveRoot(world, rootId, "DeleteEntityCommand::Create");
    if (root.IsErr()) {
        return Result<std::unique_ptr<DeleteEntityCommand>>::Err(std::move(root).TakeError());
    }
    auto snapshot = world.CaptureSubtree(root.Unwrap());
    if (snapshot.IsErr()) {
        return Result<std::unique_ptr<DeleteEntityCommand>>::Err(std::move(snapshot).TakeError());
    }
    return Result<std::unique_ptr<DeleteEntityCommand>>::Ok(std::unique_ptr<DeleteEntityCommand>(
        new DeleteEntityCommand(rootId, std::move(snapshot).Unwrap())));
}

auto DeleteEntityCommand::Apply(editor_framework::IEditorCommandContext& ctx) -> Result<void> {
    auto worldResult = ResolveSceneWorld(ctx, "DeleteEntityCommand");
    if (worldResult.IsErr()) {
        return Result<void>::Err(std::move(worldResult).TakeError());
    }
    scene::SceneWorld& world = *worldResult.Unwrap();

    auto rootResult = ResolveRoot(world, rootId_, "DeleteEntityCommand");
    if (rootResult.IsErr()) {
        return Result<void>::Err(std::move(rootResult).TakeError());
    }
    const auto root = rootResult.Unwrap();

    return world.DestroyEntity(root);
}

auto DeleteEntityCommand::Revert(editor_framework::IEditorCommandContext& ctx) -> Result<void> {
    auto worldResult = ResolveSceneWorld(ctx, "DeleteEntityCommand");
    if (worldResult.IsErr()) {
        return Result<void>::Err(std::move(worldResult).TakeError());
    }
    return worldResult.Unwrap()->RestoreSubtree(snapshot_);
}

auto DeleteEntityCommand::Label() const -> std::string_view {
    return "Delete Entity";
}

} // namespace duct::editor_documents
