#include "engine/ui/editor_documents/create_mesh_entity_command.h"

#include "engine/core/identity/scene_entity_id.h"
#include "engine/ecs/world.h"
#include "engine/rendering/scene_renderer/builtin_assets.h"
#include "engine/scene/components/mesh_renderer.h"
#include "engine/scene/scene_serializer.h"
#include "engine/scene/scene_world.h"
#include "engine/ui/editor_documents/scene_command_context.h"
#include "engine/ui/editor_framework/editor_command_stack.h"
#include "engine/ui/editor_framework/editor_reflection_context.h"

#include <gtest/gtest.h>

#include <memory>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

namespace {

using duct::editor_documents::CreateMeshEntityCommand;
using duct::editor_documents::CreateMeshEntityDesc;
using duct::editor_documents::SceneCommandContext;
using duct::editor_framework::CommandStack;

[[nodiscard]] auto
MakeBoxDesc(duct::core::SceneEntityId entityId = duct::core::GenerateSceneEntityIdV4(),
            std::string name = "Box") -> CreateMeshEntityDesc {
    duct::scene::Transform transform{};
    transform.position = {1.0F, 0.0F, 2.0F};
    return CreateMeshEntityDesc{
        .entityId = entityId,
        .name = std::move(name),
        .transform = transform,
        .meshAssetId = duct::scene_renderer::kEditorBoxMeshAssetId,
        .materialAssetIds = {duct::scene_renderer::kEditorBoxMaterialAssetId},
    };
}

void ExpectMeshRenderer(duct::scene::World& sceneWorld, duct::ecs::World& world,
                        duct::core::SceneEntityId entityId, duct::core::AssetId meshId,
                        duct::core::AssetId materialId) {
    const auto handle = sceneWorld.FindBySceneId(entityId);
    ASSERT_TRUE(handle.has_value());
    auto renderer = world.GetComponent<duct::scene::MeshRenderer>(*handle);
    ASSERT_TRUE(renderer.IsOk()) << renderer.GetError().Message();
    EXPECT_EQ(renderer.Unwrap().get().meshRef.assetId, meshId);
    ASSERT_EQ(renderer.Unwrap().get().materials.size(), 1U);
    EXPECT_EQ(renderer.Unwrap().get().materials[0].assetId, materialId);
    EXPECT_NE(renderer.Unwrap().get().meshRef.assetId, duct::scene_renderer::kPreviewMeshAssetId);
    EXPECT_NE(renderer.Unwrap().get().materials[0].assetId,
              duct::scene_renderer::kPreviewMaterialAssetId);
}

} // namespace

TEST(CreateMeshEntityCommand, CreateRejectsNullStableIdentities) {
    auto nullEntity = CreateMeshEntityCommand::Create(MakeBoxDesc({}));
    ASSERT_TRUE(nullEntity.IsErr());
    EXPECT_EQ(nullEntity.GetError().Code(), duct::ErrorCode::InvalidData);

    auto desc = MakeBoxDesc();
    desc.meshAssetId = {};
    auto nullMesh = CreateMeshEntityCommand::Create(std::move(desc));
    ASSERT_TRUE(nullMesh.IsErr());
    EXPECT_EQ(nullMesh.GetError().Code(), duct::ErrorCode::InvalidData);

    auto nullMaterialDesc = MakeBoxDesc();
    nullMaterialDesc.materialAssetIds = {duct::core::AssetId{}};
    auto nullMaterial = CreateMeshEntityCommand::Create(std::move(nullMaterialDesc));
    ASSERT_TRUE(nullMaterial.IsErr());
    EXPECT_EQ(nullMaterial.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(CreateMeshEntityCommand, RepeatedCreateUsesUniqueIdsAndOfficialBoxAssets) {
    duct::ecs::World world;
    duct::scene::World sceneWorld{world};
    SceneCommandContext context{sceneWorld};
    CommandStack stack;

    std::unordered_set<duct::core::SceneEntityId, duct::core::SceneEntityIdHash> ids;
    constexpr int kCount = 100;
    ids.reserve(kCount);
    for (int index = 0; index < kCount; ++index) {
        auto created = CreateMeshEntityCommand::Create(MakeBoxDesc());
        ASSERT_TRUE(created.IsOk()) << created.GetError().Message();
        auto command = std::move(created).Unwrap();
        const auto entityId = command->EntityId();
        EXPECT_TRUE(ids.insert(entityId).second);
        EXPECT_EQ(command->MeshAssetId(), duct::scene_renderer::kEditorBoxMeshAssetId);
        ASSERT_EQ(command->MaterialAssetIds().size(), 1U);
        EXPECT_EQ(command->MaterialAssetIds()[0], duct::scene_renderer::kEditorBoxMaterialAssetId);
        ASSERT_TRUE(stack.Execute(std::move(command), context).IsOk());
        ExpectMeshRenderer(sceneWorld, world, entityId, duct::scene_renderer::kEditorBoxMeshAssetId,
                           duct::scene_renderer::kEditorBoxMaterialAssetId);
    }
    EXPECT_EQ(ids.size(), static_cast<std::size_t>(kCount));
    EXPECT_EQ(sceneWorld.EntityCount(), static_cast<std::size_t>(kCount));
}

TEST(CreateMeshEntityCommand, MissingParentRollsBackHalfBuiltEntity) {
    duct::ecs::World world;
    duct::scene::World sceneWorld{world};
    SceneCommandContext context{sceneWorld};
    CommandStack stack;

    auto desc = MakeBoxDesc();
    desc.parentId = duct::core::GenerateSceneEntityIdV4();
    auto created = CreateMeshEntityCommand::Create(std::move(desc));
    ASSERT_TRUE(created.IsOk()) << created.GetError().Message();
    const auto entityId = created.Unwrap()->EntityId();
    auto result = stack.Execute(std::move(created).Unwrap(), context);
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::EntityNotFound);
    EXPECT_EQ(sceneWorld.EntityCount(), 0U);
    EXPECT_FALSE(sceneWorld.FindBySceneId(entityId).has_value());
    EXPECT_FALSE(stack.CanUndo());
}

TEST(CreateMeshEntityCommand, UndoRedoRoundTripPreservesIdentity) {
    duct::ecs::World world;
    duct::scene::World sceneWorld{world};
    SceneCommandContext context{sceneWorld};
    CommandStack stack;

    constexpr int kCount = 100;
    std::vector<duct::core::SceneEntityId> ids;
    ids.reserve(kCount);
    for (int index = 0; index < kCount; ++index) {
        auto created = CreateMeshEntityCommand::Create(MakeBoxDesc());
        ASSERT_TRUE(created.IsOk()) << created.GetError().Message();
        ids.push_back(created.Unwrap()->EntityId());
        ASSERT_TRUE(stack.Execute(std::move(created).Unwrap(), context).IsOk());
    }

    for (int index = 0; index < kCount; ++index) {
        ASSERT_TRUE(stack.Undo(context).IsOk());
    }
    EXPECT_EQ(sceneWorld.EntityCount(), 0U);

    for (int index = 0; index < kCount; ++index) {
        ASSERT_TRUE(stack.Redo(context).IsOk());
        ExpectMeshRenderer(sceneWorld, world, ids[static_cast<std::size_t>(index)],
                           duct::scene_renderer::kEditorBoxMeshAssetId,
                           duct::scene_renderer::kEditorBoxMaterialAssetId);
    }
    EXPECT_EQ(sceneWorld.EntityCount(), static_cast<std::size_t>(kCount));
}

TEST(CreateMeshEntityCommand, NewCreateAfterUndoTruncatesRedoBranch) {
    duct::ecs::World world;
    duct::scene::World sceneWorld{world};
    SceneCommandContext context{sceneWorld};
    CommandStack stack;

    auto first = CreateMeshEntityCommand::Create(MakeBoxDesc());
    ASSERT_TRUE(first.IsOk()) << first.GetError().Message();
    const auto firstId = first.Unwrap()->EntityId();
    ASSERT_TRUE(stack.Execute(std::move(first).Unwrap(), context).IsOk());

    auto second = CreateMeshEntityCommand::Create(MakeBoxDesc());
    ASSERT_TRUE(second.IsOk()) << second.GetError().Message();
    const auto secondId = second.Unwrap()->EntityId();
    ASSERT_TRUE(stack.Execute(std::move(second).Unwrap(), context).IsOk());

    ASSERT_TRUE(stack.Undo(context).IsOk());
    EXPECT_FALSE(sceneWorld.FindBySceneId(secondId).has_value());
    EXPECT_TRUE(stack.CanRedo());

    auto third = CreateMeshEntityCommand::Create(MakeBoxDesc());
    ASSERT_TRUE(third.IsOk()) << third.GetError().Message();
    const auto thirdId = third.Unwrap()->EntityId();
    ASSERT_TRUE(stack.Execute(std::move(third).Unwrap(), context).IsOk());
    EXPECT_FALSE(stack.CanRedo());
    EXPECT_TRUE(sceneWorld.FindBySceneId(firstId).has_value());
    EXPECT_TRUE(sceneWorld.FindBySceneId(thirdId).has_value());
    EXPECT_FALSE(sceneWorld.FindBySceneId(secondId).has_value());
}

TEST(CreateMeshEntityCommand, SerializerRoundTripPreservesBoxAssetIds) {
    auto reflection = duct::editor_framework::ReflectionContext::Create();
    ASSERT_TRUE(reflection.IsOk()) << reflection.GetError().Message();
    duct::scene::Serializer serializer(reflection.Unwrap().Types());

    duct::ecs::World world;
    duct::scene::World sceneWorld{world};
    SceneCommandContext context{sceneWorld};
    CommandStack stack;

    auto created = CreateMeshEntityCommand::Create(MakeBoxDesc());
    ASSERT_TRUE(created.IsOk()) << created.GetError().Message();
    const auto entityId = created.Unwrap()->EntityId();
    ASSERT_TRUE(stack.Execute(std::move(created).Unwrap(), context).IsOk());

    auto saved = serializer.Save(sceneWorld);
    ASSERT_TRUE(saved.IsOk()) << saved.GetError().Message();

    duct::ecs::World loadedWorld;
    duct::scene::World loadedScene{loadedWorld};
    auto loaded = serializer.Load(loadedScene, saved.Unwrap());
    ASSERT_TRUE(loaded.IsOk()) << loaded.GetError().Message();
    EXPECT_FALSE(loaded.Unwrap().HasUnknownComponents());
    ExpectMeshRenderer(loadedScene, loadedWorld, entityId,
                       duct::scene_renderer::kEditorBoxMeshAssetId,
                       duct::scene_renderer::kEditorBoxMaterialAssetId);
}
