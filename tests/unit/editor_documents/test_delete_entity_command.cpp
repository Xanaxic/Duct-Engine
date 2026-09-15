#include "engine/camera/camera_component.h"
#include "engine/core/reflection/type_registry.h"
#include "engine/ecs/world.h"
#include "engine/scene/components/hierarchy.h"
#include "engine/scene/components/mesh_renderer.h"
#include "engine/scene/components/scene_unknown_component_store.h"
#include "engine/scene/scene_serializer.h"
#include "engine/scene/scene_world.h"
#include "engine/serialization/reflection_registry.h"
#include "engine/ui/editor_documents/delete_entity_command.h"
#include "engine/ui/editor_documents/scene_command_context.h"
#include "engine/ui/editor_documents/scene_document.h"
#include "engine/ui/editor_framework/editor_command_context.h"
#include "engine/ui/editor_framework/editor_command_stack.h"
#include "engine/ui/editor_framework/editor_document_types.h"

#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <utility>

namespace {

struct UnregisteredComponent {
    std::uint32_t value = 0;
};

class WrongContext final : public duct::editor_framework::ICommandContext {
  public:
    [[nodiscard]] auto DocumentType() const noexcept
        -> duct::editor_framework::DocumentType override {
        return duct::editor_framework::DocumentType::Material;
    }
};

class DeleteEntityCommandTest : public ::testing::Test {
  protected:
    void SetUp() override { ASSERT_TRUE(sceneWorld.InitializeSnapshotCodecs().IsOk()); }

    duct::ecs::World world;
    duct::scene::World sceneWorld{world};
    duct::editor_framework::CommandStack commandStack;
};

TEST_F(DeleteEntityCommandTest, ExecuteUndoRedoRestoresPersistentIdentityAndName) {
    const auto root = sceneWorld.CreateEntity().Unwrap();
    const auto child = sceneWorld.CreateEntity().Unwrap();
    ASSERT_TRUE(sceneWorld.SetName(root, "Root").IsOk());
    ASSERT_TRUE(sceneWorld.SetName(child, "Child").IsOk());
    ASSERT_TRUE(sceneWorld.SetParent(child, root).IsOk());
    const auto rootId = sceneWorld.GetSceneId(root).value();
    const auto childId = sceneWorld.GetSceneId(child).value();

    auto command = duct::editor_documents::DeleteEntityCommand::Create(sceneWorld, rootId);
    ASSERT_TRUE(command.IsOk()) << command.GetError().Message();
    duct::editor_documents::SceneCommandContext context(sceneWorld);
    ASSERT_TRUE(commandStack.Execute(std::move(command).Unwrap(), context).IsOk());
    ASSERT_FALSE(sceneWorld.FindBySceneId(rootId).has_value());

    ASSERT_TRUE(commandStack.Undo(context).IsOk());
    const auto restoredRoot = sceneWorld.FindBySceneId(rootId);
    const auto restoredChild = sceneWorld.FindBySceneId(childId);
    ASSERT_TRUE(restoredRoot.has_value());
    ASSERT_TRUE(restoredChild.has_value());
    EXPECT_EQ(sceneWorld.GetName(*restoredRoot), "Root");
    EXPECT_EQ(sceneWorld.GetName(*restoredChild), "Child");

    ASSERT_TRUE(commandStack.Redo(context).IsOk());
    EXPECT_FALSE(sceneWorld.FindBySceneId(rootId).has_value());
}

TEST_F(DeleteEntityCommandTest, SubtreeMeshRendererAndUnknownSurviveUndo) {
    const auto root = sceneWorld.CreateEntity().Unwrap();
    const auto child = sceneWorld.CreateEntity().Unwrap();
    ASSERT_TRUE(sceneWorld.SetParent(child, root).IsOk());
    ASSERT_TRUE(world.AddComponent<duct::scene::MeshRenderer>(child).IsOk());
    const auto childId = sceneWorld.GetSceneId(child).value();
    auto store = world.GetSingleton<duct::scene::UnknownComponentStore>().Unwrap();
    store.get().byEntity[childId].push_back(duct::scene::UnknownComponentRecord{
        .typeHash = 0xCAFEU,
        .schemaVersion = 3,
        .payload = {std::byte{0x01}, std::byte{0x02}, std::byte{0x03}},
    });

    auto command = duct::editor_documents::DeleteEntityCommand::Create(
        sceneWorld, sceneWorld.GetSceneId(root).value());
    ASSERT_TRUE(command.IsOk());
    duct::editor_documents::SceneCommandContext context(sceneWorld);
    ASSERT_TRUE(commandStack.Execute(std::move(command).Unwrap(), context).IsOk());
    ASSERT_TRUE(commandStack.Undo(context).IsOk());

    const auto restoredChild = sceneWorld.FindBySceneId(childId);
    ASSERT_TRUE(restoredChild.has_value());
    EXPECT_TRUE(world.HasComponent<duct::scene::MeshRenderer>(*restoredChild));
    const auto unknown = sceneWorld.GetUnknownComponents(childId);
    ASSERT_EQ(unknown.size(), 1U);
    EXPECT_EQ(unknown.front().typeHash, 0xCAFEU);
    EXPECT_EQ(unknown.front().schemaVersion, 3U);
    ASSERT_EQ(unknown.front().payload.size(), 3U);
    EXPECT_EQ(unknown.front().payload[1], std::byte{0x02});
}

TEST_F(DeleteEntityCommandTest, UndoRestoresOriginalSiblingIndexAmongSurvivingSiblings) {
    const auto parent = sceneWorld.CreateEntity().Unwrap();
    const auto first = sceneWorld.CreateEntity().Unwrap();
    const auto deleted = sceneWorld.CreateEntity().Unwrap();
    const auto last = sceneWorld.CreateEntity().Unwrap();
    ASSERT_TRUE(sceneWorld.SetParent(first, parent).IsOk());
    ASSERT_TRUE(sceneWorld.SetParent(deleted, parent).IsOk());
    ASSERT_TRUE(sceneWorld.SetParent(last, parent).IsOk());
    const auto firstId = sceneWorld.GetSceneId(first).value();
    const auto deletedId = sceneWorld.GetSceneId(deleted).value();
    const auto lastId = sceneWorld.GetSceneId(last).value();

    auto command = duct::editor_documents::DeleteEntityCommand::Create(sceneWorld, deletedId);
    ASSERT_TRUE(command.IsOk());
    duct::editor_documents::SceneCommandContext context(sceneWorld);
    ASSERT_TRUE(commandStack.Execute(std::move(command).Unwrap(), context).IsOk());
    ASSERT_TRUE(commandStack.Undo(context).IsOk());

    const auto children = sceneWorld.GetChildren(parent);
    ASSERT_EQ(children.size(), 3U);
    EXPECT_EQ(sceneWorld.GetSceneId(children[0]).value(), firstId);
    EXPECT_EQ(sceneWorld.GetSceneId(children[1]).value(), deletedId);
    EXPECT_EQ(sceneWorld.GetSceneId(children[2]).value(), lastId);
}

TEST_F(DeleteEntityCommandTest, NestedDeletesSupportRepeatedUndoRedoCycle) {
    const auto parent = sceneWorld.CreateEntity().Unwrap();
    const auto child = sceneWorld.CreateEntity().Unwrap();
    ASSERT_TRUE(sceneWorld.SetParent(child, parent).IsOk());
    const auto parentId = sceneWorld.GetSceneId(parent).value();
    const auto childId = sceneWorld.GetSceneId(child).value();
    duct::editor_documents::SceneCommandContext context(sceneWorld);

    auto deleteChild = duct::editor_documents::DeleteEntityCommand::Create(sceneWorld, childId);
    ASSERT_TRUE(deleteChild.IsOk()) << deleteChild.GetError().Message();
    ASSERT_TRUE(commandStack.Execute(std::move(deleteChild).Unwrap(), context).IsOk());
    auto deleteParent = duct::editor_documents::DeleteEntityCommand::Create(sceneWorld, parentId);
    ASSERT_TRUE(deleteParent.IsOk()) << deleteParent.GetError().Message();
    ASSERT_TRUE(commandStack.Execute(std::move(deleteParent).Unwrap(), context).IsOk());

    const auto verifyRestoredHierarchy = [&]() {
        const auto restoredParent = sceneWorld.FindBySceneId(parentId);
        const auto restoredChild = sceneWorld.FindBySceneId(childId);
        ASSERT_TRUE(restoredParent.has_value());
        ASSERT_TRUE(restoredChild.has_value());
        const auto children = sceneWorld.GetChildren(*restoredParent);
        ASSERT_EQ(children.size(), 1U);
        EXPECT_EQ(sceneWorld.GetSceneId(children.front()).value(), childId);
        EXPECT_EQ(sceneWorld.GetParent(*restoredChild), restoredParent);
    };

    ASSERT_TRUE(commandStack.Undo(context).IsOk());
    const auto restoredParent = sceneWorld.FindBySceneId(parentId);
    ASSERT_TRUE(restoredParent.has_value());
    EXPECT_FALSE(world.HasComponent<duct::scene::Children>(*restoredParent));
    ASSERT_TRUE(commandStack.Undo(context).IsOk());
    verifyRestoredHierarchy();

    ASSERT_TRUE(commandStack.Redo(context).IsOk());
    ASSERT_TRUE(commandStack.Redo(context).IsOk());
    EXPECT_FALSE(sceneWorld.FindBySceneId(parentId).has_value());
    EXPECT_FALSE(sceneWorld.FindBySceneId(childId).has_value());

    ASSERT_TRUE(commandStack.Undo(context).IsOk());
    ASSERT_TRUE(commandStack.Undo(context).IsOk());
    verifyRestoredHierarchy();
}

TEST_F(DeleteEntityCommandTest, ExecuteAfterUndoInvalidatesRedoBranch) {
    const auto first = sceneWorld.CreateEntity().Unwrap();
    const auto second = sceneWorld.CreateEntity().Unwrap();
    const auto firstId = sceneWorld.GetSceneId(first).value();
    const auto secondId = sceneWorld.GetSceneId(second).value();
    duct::editor_documents::SceneCommandContext context(sceneWorld);

    auto firstDelete = duct::editor_documents::DeleteEntityCommand::Create(sceneWorld, firstId);
    ASSERT_TRUE(firstDelete.IsOk());
    ASSERT_TRUE(commandStack.Execute(std::move(firstDelete).Unwrap(), context).IsOk());
    ASSERT_TRUE(commandStack.Undo(context).IsOk());
    ASSERT_TRUE(commandStack.CanRedo());
    ASSERT_TRUE(sceneWorld.FindBySceneId(firstId).has_value());

    auto secondDelete = duct::editor_documents::DeleteEntityCommand::Create(sceneWorld, secondId);
    ASSERT_TRUE(secondDelete.IsOk());
    ASSERT_TRUE(commandStack.Execute(std::move(secondDelete).Unwrap(), context).IsOk());

    EXPECT_FALSE(commandStack.CanRedo());
    const auto redo = commandStack.Redo(context);
    ASSERT_TRUE(redo.IsErr());
    EXPECT_EQ(redo.GetError().Code(), duct::ErrorCode::InvalidData);
    EXPECT_TRUE(sceneWorld.FindBySceneId(firstId).has_value());
    EXPECT_FALSE(sceneWorld.FindBySceneId(secondId).has_value());
}

TEST_F(DeleteEntityCommandTest, ApplyAfterExternalDeleteFailsWithoutSideEffects) {
    const auto root = sceneWorld.CreateEntity().Unwrap();
    const auto child = sceneWorld.CreateEntity().Unwrap();
    ASSERT_TRUE(sceneWorld.SetParent(child, root).IsOk());
    const auto rootId = sceneWorld.GetSceneId(root).value();
    const auto childId = sceneWorld.GetSceneId(child).value();
    auto command = duct::editor_documents::DeleteEntityCommand::Create(sceneWorld, rootId);
    ASSERT_TRUE(command.IsOk());
    ASSERT_TRUE(sceneWorld.DestroyEntity(root).IsOk());
    duct::editor_documents::SceneCommandContext context(sceneWorld);
    const auto entityCountBefore = world.GetEntityCount();

    const auto result = commandStack.Execute(std::move(command).Unwrap(), context);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::EntityNotFound);
    EXPECT_EQ(world.GetEntityCount(), entityCountBefore);
    EXPECT_FALSE(sceneWorld.FindBySceneId(rootId).has_value());
    EXPECT_FALSE(sceneWorld.FindBySceneId(childId).has_value());
    EXPECT_FALSE(commandStack.CanUndo());
    EXPECT_FALSE(commandStack.CanRedo());
    EXPECT_FALSE(commandStack.IsDirty());
}

TEST_F(DeleteEntityCommandTest, CameraComponentRestoredButSaveStillForbidden) {
    ASSERT_TRUE(duct::camera::RegisterSceneSnapshot(sceneWorld).IsOk());
    const auto entity = sceneWorld.CreateEntity().Unwrap();
    duct::camera::CameraComponent camera;
    camera.projection = duct::camera::ProjectionType::Orthographic;
    camera.fovY = 1.2F;
    ASSERT_TRUE(world.AddComponent<duct::camera::CameraComponent>(entity, camera).IsOk());
    const auto id = sceneWorld.GetSceneId(entity).value();

    auto command = duct::editor_documents::DeleteEntityCommand::Create(sceneWorld, id);
    ASSERT_TRUE(command.IsOk());
    duct::editor_documents::SceneCommandContext context(sceneWorld);
    ASSERT_TRUE(commandStack.Execute(std::move(command).Unwrap(), context).IsOk());
    ASSERT_TRUE(commandStack.Undo(context).IsOk());

    const auto restored = sceneWorld.FindBySceneId(id);
    ASSERT_TRUE(restored.has_value());
    ASSERT_NE(world.TryGetComponent<duct::camera::CameraComponent>(*restored), nullptr);
    EXPECT_EQ(world.TryGetComponent<duct::camera::CameraComponent>(*restored)->fovY, camera.fovY);

    duct::core::TypeRegistry types;
    duct::serial::ReflectionRegistry reflection(types);
    ASSERT_TRUE(duct::camera::CameraComponent::RegisterReflection(reflection).IsOk());
    ASSERT_TRUE(duct::camera::RegisterScenePersistence(types).IsOk());
    duct::scene::Serializer serializer(types);
    const auto save = serializer.Save(sceneWorld);
    ASSERT_TRUE(save.IsErr());
    EXPECT_NE(std::string(save.GetError().Message()).find("forbidden"), std::string::npos);
}

TEST_F(DeleteEntityCommandTest, UnregisteredComponentRefusesCreateWithoutHistory) {
    const auto entity = sceneWorld.CreateEntity().Unwrap();
    ASSERT_TRUE(world.AddComponent<UnregisteredComponent>(entity, UnregisteredComponent{7}).IsOk());
    const auto id = sceneWorld.GetSceneId(entity).value();
    const auto result = duct::editor_documents::DeleteEntityCommand::Create(sceneWorld, id);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::ComponentTypeNotFound);
    EXPECT_FALSE(commandStack.CanUndo());
    EXPECT_TRUE(world.IsEntityValid(entity));
}

TEST_F(DeleteEntityCommandTest, MissingRootFailsWithoutHistory) {
    const auto result = duct::editor_documents::DeleteEntityCommand::Create(
        sceneWorld, duct::core::GenerateSceneEntityIdV4());

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::EntityNotFound);
    EXPECT_FALSE(commandStack.CanUndo());
    EXPECT_EQ(world.GetEntityCount(), 0U);
}

TEST_F(DeleteEntityCommandTest, WrongContextTypeFailsWithoutTouchingWorld) {
    const auto entity = sceneWorld.CreateEntity().Unwrap();
    const auto id = sceneWorld.GetSceneId(entity).value();
    auto command = duct::editor_documents::DeleteEntityCommand::Create(sceneWorld, id);
    ASSERT_TRUE(command.IsOk());
    WrongContext context;

    const auto result = command.Unwrap()->Apply(context);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::ComponentTypeMismatch);
    EXPECT_TRUE(world.IsEntityValid(entity));
}

TEST_F(DeleteEntityCommandTest, SceneDocumentDirtyFollowsDeleteAndUndo) {
    duct::core::TypeRegistry types;
    duct::scene::Serializer serializer(types);
    auto document = duct::editor_documents::SceneDocument::Create(
        "Scenes/Test.ductscene", {}, sceneWorld, serializer, commandStack, false);
    ASSERT_TRUE(document.IsOk());
    const auto entity = sceneWorld.CreateEntity().Unwrap();
    const auto id = sceneWorld.GetSceneId(entity).value();
    auto command = duct::editor_documents::DeleteEntityCommand::Create(sceneWorld, id);
    ASSERT_TRUE(command.IsOk());

    ASSERT_TRUE(
        commandStack.Execute(std::move(command).Unwrap(), document.Unwrap()->CommandContext())
            .IsOk());
    EXPECT_TRUE(document.Unwrap()->IsDirty());
    ASSERT_TRUE(commandStack.Undo(document.Unwrap()->CommandContext()).IsOk());
    EXPECT_FALSE(document.Unwrap()->IsDirty());
}

} // namespace
