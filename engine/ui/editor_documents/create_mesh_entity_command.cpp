#include "engine/ui/editor_documents/create_mesh_entity_command.h"

#include "engine/core/error/error.h"
#include "engine/core/error/error_code.h"
#include "engine/core/error/result.h"
#include "engine/ecs/world.h"
#include "engine/scene/components/mesh_renderer.h"
#include "engine/scene/scene_world.h"
#include "engine/ui/editor_documents/scene_command_support_internal.h"

#include <algorithm>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace duct::editor_documents {

CreateMeshEntityCommand::CreateMeshEntityCommand(CreateMeshEntityDesc desc)
    : entityId_(desc.entityId), name_(std::move(desc.name)),
      label_(name_.empty() ? std::string{"Create Mesh Entity"} : "Create " + name_),
      transform_(desc.transform), parentId_(desc.parentId), meshAssetId_(desc.meshAssetId),
      materialAssetIds_(std::move(desc.materialAssetIds)) {}

auto CreateMeshEntityCommand::Create(CreateMeshEntityDesc desc)
    -> Result<std::unique_ptr<CreateMeshEntityCommand>> {
    if (desc.entityId.IsNull()) {
        return Result<std::unique_ptr<CreateMeshEntityCommand>>::Err(
            ErrorCode::InvalidData, "CreateMeshEntityCommand: entityId must be a stable identity",
            duct::ErrorSubsystem::Editor);
    }
    if (desc.meshAssetId.IsNull() || desc.materialAssetIds.empty() ||
        std::any_of(desc.materialAssetIds.begin(), desc.materialAssetIds.end(),
                    [](core::AssetId id) { return id.IsNull(); })) {
        return Result<std::unique_ptr<CreateMeshEntityCommand>>::Err(
            ErrorCode::InvalidData,
            "CreateMeshEntityCommand: mesh and material AssetIds are required",
            duct::ErrorSubsystem::Editor);
    }
    return Result<std::unique_ptr<CreateMeshEntityCommand>>::Ok(
        std::unique_ptr<CreateMeshEntityCommand>(new CreateMeshEntityCommand(std::move(desc))));
}

auto CreateMeshEntityCommand::Apply(editor_framework::ICommandContext& ctx) -> Result<void> {
    auto worldResult = detail::ResolveSceneWorld(ctx, "CreateMeshEntityCommand");
    if (worldResult.IsErr()) {
        return Result<void>::Err(std::move(worldResult).TakeError());
    }
    scene::World& world = *worldResult.Unwrap();

    auto created = world.CreateEntityWithId(entityId_);
    if (created.IsErr()) {
        return duct::PropagateError(std::move(created).TakeError(),
                                    "CreateMeshEntityCommand: create entity");
    }
    const ecs::EntityHandle entity = created.Unwrap();

    if (!name_.empty()) {
        auto named = world.SetName(entity, name_);
        if (named.IsErr()) {
            return detail::RollbackCreatedEntity(
                world, entity,
                std::move(named).TakeError().WithContext("CreateMeshEntityCommand: set name"));
        }
    }

    auto transformed = world.SetTransform(entity, transform_);
    if (transformed.IsErr()) {
        return detail::RollbackCreatedEntity(
            world, entity,
            std::move(transformed)
                .TakeError()
                .WithContext("CreateMeshEntityCommand: set transform"));
    }

    if (parentId_.has_value()) {
        auto parent = world.FindBySceneId(*parentId_);
        if (!parent.has_value()) {
            return detail::RollbackCreatedEntity(
                world, entity,
                Error(ErrorCode::EntityNotFound,
                      "CreateMeshEntityCommand: parent SceneEntityId not found in SceneWorld",
                      duct::ErrorSubsystem::Editor));
        }
        auto parented = world.SetParent(entity, *parent);
        if (parented.IsErr()) {
            return detail::RollbackCreatedEntity(
                world, entity,
                std::move(parented).TakeError().WithContext("CreateMeshEntityCommand: set parent"));
        }
    }

    scene::MeshRenderer renderer{};
    renderer.meshRef.assetId = meshAssetId_;
    renderer.materials.reserve(materialAssetIds_.size());
    for (const auto& materialAssetId : materialAssetIds_) {
        duct::resource::Ref<duct::resource::MaterialResource> material;
        material.assetId = materialAssetId;
        renderer.materials.push_back(material);
    }
    auto added = world.GetWorld().AddComponent<scene::MeshRenderer>(entity, renderer);
    if (added.IsErr()) {
        return detail::RollbackCreatedEntity(
            world, entity,
            std::move(added).TakeError().WithContext("CreateMeshEntityCommand: add MeshRenderer"));
    }
    return Result<void>::Ok();
}

auto CreateMeshEntityCommand::Revert(editor_framework::ICommandContext& ctx) -> Result<void> {
    return detail::RevertCreatedEntity(ctx, entityId_, "CreateMeshEntityCommand");
}

auto CreateMeshEntityCommand::Label() const -> std::string_view {
    return label_;
}

} // namespace duct::editor_documents
