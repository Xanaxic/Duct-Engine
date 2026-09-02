#include "engine/ui/editor_documents/create_mesh_entity_command.h"

#include "engine/core/error/error.h"
#include "engine/core/error/error_code.h"
#include "engine/core/error/result.h"
#include "engine/ecs/world.h"
#include "engine/scene/components/mesh_renderer.h"
#include "engine/scene/scene_world.h"
#include "engine/ui/editor_documents/scene_command_context.h"

#include <memory>
#include <string>
#include <string_view>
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

CreateMeshEntityCommand::CreateMeshEntityCommand(CreateMeshEntityDesc desc)
    : entityId_(desc.entityId), name_(std::move(desc.name)),
      label_(name_.empty() ? std::string{"Create Mesh Entity"} : "Create " + name_),
      transform_(desc.transform), parentId_(desc.parentId), meshAssetId_(desc.meshAssetId),
      materialAssetId_(desc.materialAssetId) {}

auto CreateMeshEntityCommand::Create(CreateMeshEntityDesc desc)
    -> Result<std::unique_ptr<CreateMeshEntityCommand>> {
    if (desc.entityId.IsNull()) {
        return Result<std::unique_ptr<CreateMeshEntityCommand>>::Err(
            ErrorCode::InvalidData, "CreateMeshEntityCommand: entityId must be a stable identity",
            duct::ErrorSubsystem::Editor);
    }
    if (desc.meshAssetId.IsNull() || desc.materialAssetId.IsNull()) {
        return Result<std::unique_ptr<CreateMeshEntityCommand>>::Err(
            ErrorCode::InvalidData,
            "CreateMeshEntityCommand: mesh and material AssetId are required",
            duct::ErrorSubsystem::Editor);
    }
    return Result<std::unique_ptr<CreateMeshEntityCommand>>::Ok(
        std::unique_ptr<CreateMeshEntityCommand>(new CreateMeshEntityCommand(std::move(desc))));
}

auto CreateMeshEntityCommand::Apply(editor_framework::IEditorCommandContext& ctx) -> Result<void> {
    auto worldResult = ResolveSceneWorld(ctx, "CreateMeshEntityCommand");
    if (worldResult.IsErr()) {
        return Result<void>::Err(std::move(worldResult).TakeError());
    }
    scene::SceneWorld& world = *worldResult.Unwrap();

    auto created = world.CreateEntityWithId(entityId_);
    if (created.IsErr()) {
        return duct::PropagateError(std::move(created).TakeError(),
                                    "CreateMeshEntityCommand: create entity");
    }
    const ecs::EntityHandle entity = created.Unwrap();

    if (!name_.empty()) {
        auto named = world.SetName(entity, name_);
        if (named.IsErr()) {
            return RollbackCreatedEntity(
                world, entity,
                std::move(named).TakeError().WithContext("CreateMeshEntityCommand: set name"));
        }
    }

    auto transformed = world.SetTransform(entity, transform_);
    if (transformed.IsErr()) {
        return RollbackCreatedEntity(world, entity,
                                     std::move(transformed)
                                         .TakeError()
                                         .WithContext("CreateMeshEntityCommand: set transform"));
    }

    if (parentId_.has_value()) {
        auto parent = world.FindBySceneId(*parentId_);
        if (!parent.has_value()) {
            return RollbackCreatedEntity(
                world, entity,
                Error(ErrorCode::EntityNotFound,
                      "CreateMeshEntityCommand: parent SceneEntityId not found in SceneWorld",
                      duct::ErrorSubsystem::Editor));
        }
        auto parented = world.SetParent(entity, *parent);
        if (parented.IsErr()) {
            return RollbackCreatedEntity(
                world, entity,
                std::move(parented).TakeError().WithContext("CreateMeshEntityCommand: set parent"));
        }
    }

    scene::MeshRenderer renderer{};
    renderer.meshRef.assetId = meshAssetId_;
    renderer.materialRef.assetId = materialAssetId_;
    auto added = world.GetWorld().AddComponent<scene::MeshRenderer>(entity, renderer);
    if (added.IsErr()) {
        return RollbackCreatedEntity(
            world, entity,
            std::move(added).TakeError().WithContext("CreateMeshEntityCommand: add MeshRenderer"));
    }
    return Result<void>::Ok();
}

auto CreateMeshEntityCommand::Revert(editor_framework::IEditorCommandContext& ctx) -> Result<void> {
    auto worldResult = ResolveSceneWorld(ctx, "CreateMeshEntityCommand");
    if (worldResult.IsErr()) {
        return Result<void>::Err(std::move(worldResult).TakeError());
    }
    scene::SceneWorld& world = *worldResult.Unwrap();

    auto entity = world.FindBySceneId(entityId_);
    if (!entity.has_value()) {
        return Result<void>::Err(
            ErrorCode::EntityNotFound,
            "CreateMeshEntityCommand: created SceneEntityId not found during revert",
            duct::ErrorSubsystem::Editor);
    }
    if (!world.GetChildren(*entity).empty()) {
        return Result<void>::Err(
            ErrorCode::InvalidState,
            "CreateMeshEntityCommand: refusing to revert while the created entity owns children",
            duct::ErrorSubsystem::Editor);
    }

    auto destroyed = world.DestroyEntity(*entity);
    if (destroyed.IsErr()) {
        return duct::PropagateError(std::move(destroyed).TakeError(),
                                    "CreateMeshEntityCommand: destroy entity");
    }
    return Result<void>::Ok();
}

auto CreateMeshEntityCommand::Label() const -> std::string_view {
    return label_;
}

} // namespace duct::editor_documents
