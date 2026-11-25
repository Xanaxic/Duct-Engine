#include "engine/ui/editor_documents/create_entity_command.h"
#include "engine/ui/editor_documents/instantiate_subtree_command.h"

#include "engine/core/math/epsilon.h"
#include "engine/ecs/world.h"
#include "engine/scene/components/environment.h"
#include "engine/scene/components/light.h"
#include "engine/scene/components/name_tag.h"
#include "engine/scene/components/reflection_probe.h"
#include "engine/scene/components/transform.h"
#include "engine/scene/scene_world.h"
#include "engine/ui/editor_documents/scene_command_context.h"
#include "engine/ui/editor_documents/set_transform_command.h"
#include "engine/ui/editor_framework/editor_command_stack.h"

#include <gtest/gtest.h>

#include <array>
#include <memory>
#include <optional>
#include <string>

namespace {

using duct::editor_documents::CreateEntityCommand;
using duct::editor_documents::SceneCommandContext;
using duct::editor_documents::SetTransformCommand;
using duct::editor_framework::CommandStack;

TEST(CreateEnvironmentCommand, RedoPreservesIdentityAndCreatesAnActivePhysicalSky) {
    using namespace duct;
    ecs::World world;
    scene::World scene(world);
    SceneCommandContext context(scene);
    CommandStack stack;
    auto command = std::make_unique<editor_documents::CreateEnvironmentCommand>();
    const auto id = command->EntityId();
    ASSERT_TRUE(stack.Execute(std::move(command), context).IsOk());
    for (int attempt = 0; attempt < 2; ++attempt) {
        const auto entity = scene.FindBySceneId(id);
        ASSERT_TRUE(entity);
        EXPECT_EQ(scene.GetName(*entity), "Environment");
        EXPECT_TRUE(world.HasComponent<scene::Transform>(*entity));
        const auto* environment = world.TryGetComponent<scene::EnvironmentComponent>(*entity);
        ASSERT_NE(environment, nullptr);
        EXPECT_EQ(environment->skyMode, scene::SkyMode::Physical);
        EXPECT_TRUE(environment->isActive);
        ASSERT_TRUE(stack.Undo(context).IsOk());
        EXPECT_FALSE(scene.FindBySceneId(id));
        ASSERT_TRUE(stack.Redo(context).IsOk());
    }
    EXPECT_EQ(scene::EnvironmentComponent{}.skyMode, scene::SkyMode::Hdri);
}

TEST(CreateDirectionalLightCommand, RedoRetainsAnchorOrientationAndIdentity) {
    duct::ecs::World world;
    duct::scene::World scene(world);
    SceneCommandContext context(scene);
    CommandStack stack;
    auto command = std::make_unique<duct::editor_documents::CreateDirectionalLightCommand>(
        duct::math::float3{3, 7, -2});
    const auto id = command->EntityId();
    ASSERT_TRUE(stack.Execute(std::move(command), context).IsOk());
    for (int attempt = 0; attempt < 2; ++attempt) {
        const auto entity = scene.FindBySceneId(id);
        ASSERT_TRUE(entity.has_value());
        EXPECT_FALSE(scene.GetParent(*entity));
        const auto* transform = world.TryGetComponent<duct::scene::Transform>(*entity);
        ASSERT_NE(transform, nullptr);
        EXPECT_EQ(transform->position, (duct::math::float3{3, 7, -2}));
        const auto emission = transform->rotation.RotateVector({0, 0, 1});
        EXPECT_NEAR(emission.y, -1, 1e-5F);
        EXPECT_NEAR(emission.z, 0, 1e-5F);
        const auto* light = world.TryGetComponent<duct::scene::DirectionalLight>(*entity);
        ASSERT_NE(light, nullptr);
        EXPECT_FALSE(light->castsShadow);
        ASSERT_TRUE(stack.Undo(context).IsOk());
        ASSERT_TRUE(stack.Redo(context).IsOk());
    }
}

TEST(CreateEntityCommand, ExecuteUndoRedoPreservesPersistentIdentity) {
    duct::ecs::World world;
    duct::scene::World sceneWorld{world};
    SceneCommandContext context{sceneWorld};
    CommandStack stack;

    auto command = std::make_unique<CreateEntityCommand>(std::nullopt, "Created");
    const auto entityId = command->EntityId();
    ASSERT_TRUE(stack.Execute(std::move(command), context).IsOk());

    const auto firstHandle = sceneWorld.FindBySceneId(entityId);
    ASSERT_TRUE(firstHandle.has_value());
    EXPECT_EQ(sceneWorld.GetName(*firstHandle), "Created");

    ASSERT_TRUE(stack.Undo(context).IsOk());
    EXPECT_FALSE(sceneWorld.FindBySceneId(entityId).has_value());

    ASSERT_TRUE(stack.Redo(context).IsOk());
    const auto redoHandle = sceneWorld.FindBySceneId(entityId);
    ASSERT_TRUE(redoHandle.has_value());
    EXPECT_EQ(sceneWorld.GetSceneId(*redoHandle), entityId);
    EXPECT_EQ(sceneWorld.GetName(*redoHandle), "Created");
}

TEST(CreateEntityCommand, UndoRedoComposesWithSetTransformCommand) {
    duct::ecs::World world;
    duct::scene::World sceneWorld{world};
    SceneCommandContext context{sceneWorld};
    CommandStack stack;

    auto create = std::make_unique<CreateEntityCommand>();
    const auto entityId = create->EntityId();
    ASSERT_TRUE(stack.Execute(std::move(create), context).IsOk());

    duct::scene::Transform before;
    duct::scene::Transform after;
    after.position = duct::math::float3{3.0F, 4.0F, 5.0F};
    ASSERT_TRUE(
        stack.Execute(std::make_unique<SetTransformCommand>(entityId, before, after), context)
            .IsOk());

    ASSERT_TRUE(stack.Undo(context).IsOk());
    auto entity = sceneWorld.FindBySceneId(entityId);
    ASSERT_TRUE(entity.has_value());
    auto undoneResult = world.GetComponent<duct::scene::Transform>(*entity);
    ASSERT_TRUE(undoneResult.IsOk());
    const auto& undone = undoneResult.Unwrap().get();
    EXPECT_FLOAT_EQ(undone.position.x, 0.0F);

    ASSERT_TRUE(stack.Undo(context).IsOk());
    EXPECT_FALSE(sceneWorld.FindBySceneId(entityId).has_value());

    ASSERT_TRUE(stack.Redo(context).IsOk());
    ASSERT_TRUE(stack.Redo(context).IsOk());
    entity = sceneWorld.FindBySceneId(entityId);
    ASSERT_TRUE(entity.has_value());
    auto redoneResult = world.GetComponent<duct::scene::Transform>(*entity);
    ASSERT_TRUE(redoneResult.IsOk());
    const auto& redone = redoneResult.Unwrap().get();
    EXPECT_FLOAT_EQ(redone.position.x, 3.0F);
    EXPECT_FLOAT_EQ(redone.position.y, 4.0F);
    EXPECT_FLOAT_EQ(redone.position.z, 5.0F);
}

TEST(CreateEntityCommand, ParentAndNameSurviveUndoRedo) {
    duct::ecs::World world;
    duct::scene::World sceneWorld{world};
    SceneCommandContext context{sceneWorld};
    CommandStack stack;
    const auto parent = sceneWorld.CreateEntity().Unwrap();
    const auto parentId = sceneWorld.GetSceneId(parent).value();

    auto command = std::make_unique<CreateEntityCommand>(parentId, "Child");
    const auto childId = command->EntityId();
    ASSERT_TRUE(stack.Execute(std::move(command), context).IsOk());
    auto child = sceneWorld.FindBySceneId(childId);
    ASSERT_TRUE(child.has_value());
    EXPECT_EQ(sceneWorld.GetParent(*child), parent);
    EXPECT_EQ(sceneWorld.GetName(*child), "Child");

    ASSERT_TRUE(stack.Undo(context).IsOk());
    EXPECT_FALSE(sceneWorld.FindBySceneId(childId).has_value());
    EXPECT_TRUE(sceneWorld.GetChildren(parent).empty());

    ASSERT_TRUE(stack.Redo(context).IsOk());
    child = sceneWorld.FindBySceneId(childId);
    ASSERT_TRUE(child.has_value());
    EXPECT_EQ(sceneWorld.GetParent(*child), parent);
    EXPECT_EQ(sceneWorld.GetName(*child), "Child");
}

TEST(CreateEntityCommand, MissingParentFailsWithoutLeakingEntityOrHistory) {
    duct::ecs::World world;
    duct::scene::World sceneWorld{world};
    SceneCommandContext context{sceneWorld};
    CommandStack stack;

    const auto missingParent = duct::core::GenerateSceneEntityIdV4();
    auto command = std::make_unique<CreateEntityCommand>(missingParent, "Orphan");
    const auto entityId = command->EntityId();
    auto result = stack.Execute(std::move(command), context);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::EntityNotFound);
    EXPECT_EQ(sceneWorld.EntityCount(), 0U);
    EXPECT_FALSE(sceneWorld.FindBySceneId(entityId).has_value());
    EXPECT_FALSE(stack.CanUndo());
    EXPECT_FALSE(stack.IsDirty());
}

TEST(CreateEntityCommand, MissingCreatedEntityMakesUndoFailWithoutAdvancingHistory) {
    duct::ecs::World world;
    duct::scene::World sceneWorld{world};
    SceneCommandContext context{sceneWorld};
    CommandStack stack;

    auto command = std::make_unique<CreateEntityCommand>();
    const auto entityId = command->EntityId();
    ASSERT_TRUE(stack.Execute(std::move(command), context).IsOk());
    const auto entity = sceneWorld.FindBySceneId(entityId);
    ASSERT_TRUE(entity.has_value());
    ASSERT_TRUE(sceneWorld.DestroyEntity(*entity).IsOk());

    auto result = stack.Undo(context);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::EntityNotFound);
    EXPECT_TRUE(stack.CanUndo());
    EXPECT_TRUE(stack.IsDirty());
}

TEST(CreateEntityCommand, IdentityCollisionFailsWithoutMutatingCommandHistory) {
    duct::ecs::World world;
    duct::scene::World sceneWorld{world};
    SceneCommandContext context{sceneWorld};
    CommandStack stack;

    auto command = std::make_unique<CreateEntityCommand>();
    const auto entityId = command->EntityId();
    ASSERT_TRUE(sceneWorld.CreateEntityWithId(entityId).IsOk());

    auto result = stack.Execute(std::move(command), context);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::AlreadyExists);
    EXPECT_EQ(sceneWorld.EntityCount(), 1U);
    EXPECT_FALSE(stack.CanUndo());
    EXPECT_FALSE(stack.IsDirty());
}

TEST(InstantiateSubtreeCommand, UndoRedoRetainsIdsAndNamesForFollowingCommands) {
    duct::ecs::World world;
    duct::scene::World sceneWorld(world);
    ASSERT_TRUE(sceneWorld.InitializeSnapshotCodecs().IsOk());
    const auto root = sceneWorld.CreateEntity().Unwrap();
    const auto child = sceneWorld.CreateEntity().Unwrap();
    ASSERT_TRUE(sceneWorld.SetName(root, "Root").IsOk());
    ASSERT_TRUE(sceneWorld.SetName(child, "Child").IsOk());
    ASSERT_TRUE(sceneWorld.SetParent(child, root).IsOk());
    const std::array selected{*sceneWorld.GetSceneId(root)};
    auto entities =
        duct::editor_documents::CreateDuplicateEntitiesCommand(sceneWorld, selected, selected[0])
            .Unwrap();
    const auto copyId = entities.selection[0];
    SceneCommandContext context(sceneWorld);
    CommandStack stack;
    ASSERT_TRUE(stack.Execute(std::move(entities.command), context).IsOk());
    EXPECT_EQ(sceneWorld.EntityCount(), 4U);
    const auto copy = *sceneWorld.FindBySceneId(copyId);
    const auto childId = *sceneWorld.GetSceneId(sceneWorld.GetChildren(copy)[0]);
    EXPECT_EQ(sceneWorld.GetName(copy), "Root.001");
    EXPECT_EQ(sceneWorld.GetName(*sceneWorld.FindBySceneId(childId)), "Child");
    ASSERT_TRUE(stack.Undo(context).IsOk());
    EXPECT_EQ(sceneWorld.EntityCount(), 2U);
    EXPECT_FALSE(stack.CanUndo());
    ASSERT_TRUE(stack.Redo(context).IsOk());
    EXPECT_EQ(sceneWorld.EntityCount(), 4U);
    EXPECT_TRUE(sceneWorld.FindBySceneId(copyId));
    EXPECT_TRUE(sceneWorld.FindBySceneId(childId));
    duct::scene::Transform after;
    after.position = {8, 0, 0};
    ASSERT_TRUE(
        stack
            .Execute(std::make_unique<SetTransformCommand>(copyId, duct::scene::Transform{}, after),
                     context)
            .IsOk());
    ASSERT_TRUE(stack.Undo(context).IsOk());
    ASSERT_TRUE(stack.Undo(context).IsOk());
    ASSERT_TRUE(stack.Redo(context).IsOk());
    ASSERT_TRUE(stack.Redo(context).IsOk());
    EXPECT_EQ(world.TryGetComponent<duct::scene::Transform>(*sceneWorld.FindBySceneId(copyId))
                  ->position.x,
              8);
}

TEST(InstantiateSubtreeCommand, PasteAllocatesEachTagOnceWithinBatchAndRedoChecksNewOccupation) {
    duct::ecs::World world;
    duct::scene::World sceneWorld(world);
    ASSERT_TRUE(sceneWorld.InitializeSnapshotCodecs().IsOk());
    const auto first = sceneWorld.CreateEntity().Unwrap();
    const auto second = sceneWorld.CreateEntity().Unwrap();
    ASSERT_TRUE(sceneWorld.SetTag(first, "SharedTag").IsOk());
    const std::array firstSelection{*sceneWorld.GetSceneId(first)};
    auto clipboard =
        duct::editor_documents::CaptureSceneClipboard(sceneWorld, firstSelection).Unwrap();
    ASSERT_TRUE(sceneWorld.RemoveTag(first).IsOk());
    ASSERT_TRUE(sceneWorld.SetTag(second, "SharedTag").IsOk());
    const std::array secondSelection{*sceneWorld.GetSceneId(second)};
    auto secondClipboard =
        duct::editor_documents::CaptureSceneClipboard(sceneWorld, secondSelection).Unwrap();
    clipboard.push_back(std::move(secondClipboard[0]));
    ASSERT_TRUE(sceneWorld.RemoveTag(second).IsOk());
    auto entities =
        duct::editor_documents::CreatePasteEntitiesCommand(sceneWorld, clipboard, std::nullopt)
            .Unwrap();
    const auto copies = entities.selection;
    SceneCommandContext context(sceneWorld);
    CommandStack stack;
    ASSERT_TRUE(stack.Execute(std::move(entities.command), context).IsOk());
    EXPECT_EQ(sceneWorld.EntityCount(), 4U);
    EXPECT_EQ(sceneWorld.GetSceneId(*sceneWorld.FindByTag("SharedTag")), copies[0]);
    EXPECT_FALSE(world.TryGetComponent<duct::scene::Tag>(*sceneWorld.FindBySceneId(copies[1])));
    ASSERT_TRUE(stack.Undo(context).IsOk());
    EXPECT_FALSE(sceneWorld.FindByTag("SharedTag"));
    ASSERT_TRUE(sceneWorld.SetTag(first, "SharedTag").IsOk());
    const auto redo = stack.Redo(context);
    ASSERT_TRUE(redo.IsErr());
    EXPECT_EQ(redo.GetError().Code(), duct::ErrorCode::AlreadyExists);
    EXPECT_EQ(sceneWorld.EntityCount(), 2U);
    EXPECT_EQ(sceneWorld.FindByTag("SharedTag"), first);
    EXPECT_FALSE(sceneWorld.FindBySceneId(copies[0]));
    EXPECT_FALSE(sceneWorld.FindBySceneId(copies[1]));
}

TEST(InstantiateSubtreeCommand, ClipboardPastesIntoDifferentSceneAtTopLevel) {
    duct::ecs::World sourceWorld;
    duct::scene::World source(sourceWorld);
    ASSERT_TRUE(source.InitializeSnapshotCodecs().IsOk());
    const auto parent = source.CreateEntity().Unwrap();
    const auto child = source.CreateEntity().Unwrap();
    ASSERT_TRUE(source.SetName(child, "Lamp").IsOk());
    ASSERT_TRUE(source.SetTag(child, "LampTag").IsOk());
    ASSERT_TRUE(source.SetParent(child, parent).IsOk());
    const std::array selected{*source.GetSceneId(child)};
    const auto clipboard = duct::editor_documents::CaptureSceneClipboard(source, selected).Unwrap();
    duct::ecs::World destinationWorld;
    duct::scene::World destination(destinationWorld);
    ASSERT_TRUE(destination.InitializeSnapshotCodecs().IsOk());
    auto entities =
        duct::editor_documents::CreatePasteEntitiesCommand(destination, clipboard, std::nullopt)
            .Unwrap();
    const auto copyId = entities.selection[0];
    SceneCommandContext context(destination);
    CommandStack stack;
    ASSERT_TRUE(stack.Execute(std::move(entities.command), context).IsOk());
    const auto copy = *destination.FindBySceneId(copyId);
    EXPECT_FALSE(destination.GetParent(copy));
    EXPECT_EQ(destination.GetName(copy), "Lamp");
    EXPECT_EQ(destination.FindByTag("LampTag"), copy);
    EXPECT_EQ(source.FindByTag("LampTag"), child);
    EXPECT_EQ(source.EntityCount(), 2U);
    EXPECT_EQ(destination.EntityCount(), 1U);
}

TEST(InstantiateSubtreeCommand, CopySuffixGrowsBeyond999AndStripsExactlyThreeDigits) {
    duct::ecs::World world;
    duct::scene::World sceneWorld(world);
    ASSERT_TRUE(sceneWorld.InitializeSnapshotCodecs().IsOk());
    const auto source = sceneWorld.CreateEntity().Unwrap();
    ASSERT_TRUE(sceneWorld.SetName(source, "Box.999").IsOk());
    for (int number = 1; number < 999; ++number) {
        const auto entity = sceneWorld.CreateEntity().Unwrap();
        auto digits = std::to_string(number);
        digits.insert(0, 3 - digits.size(), '0');
        ASSERT_TRUE(sceneWorld.SetName(entity, "Box." + digits).IsOk());
    }
    const std::array selected{*sceneWorld.GetSceneId(source)};
    auto entities =
        duct::editor_documents::CreateDuplicateEntitiesCommand(sceneWorld, selected, selected[0])
            .Unwrap();
    const auto copyId = entities.selection[0];
    SceneCommandContext context(sceneWorld);
    CommandStack stack;
    ASSERT_TRUE(stack.Execute(std::move(entities.command), context).IsOk());
    EXPECT_EQ(sceneWorld.GetName(*sceneWorld.FindBySceneId(copyId)), "Box.1000");
    const std::array copySelected{copyId};
    auto second =
        duct::editor_documents::CreateDuplicateEntitiesCommand(sceneWorld, copySelected, copyId)
            .Unwrap();
    const auto secondId = second.selection[0];
    ASSERT_TRUE(stack.Execute(std::move(second.command), context).IsOk());
    EXPECT_EQ(sceneWorld.GetName(*sceneWorld.FindBySceneId(secondId)), "Box.1000.001");
}

TEST(InstantiateSubtreeCommand, DuplicateAppendsToOriginalParentAndPreservesLocalTransform) {
    duct::ecs::World world;
    duct::scene::World sceneWorld(world);
    ASSERT_TRUE(sceneWorld.InitializeSnapshotCodecs().IsOk());
    const auto parent = sceneWorld.CreateEntity().Unwrap();
    const auto first = sceneWorld.CreateEntity().Unwrap();
    const auto last = sceneWorld.CreateEntity().Unwrap();
    ASSERT_TRUE(sceneWorld.SetParent(first, parent).IsOk());
    ASSERT_TRUE(sceneWorld.SetParent(last, parent).IsOk());
    duct::scene::Transform local;
    local.position = {1, 2, 3};
    local.scale = {2, 3, 4};
    ASSERT_TRUE(sceneWorld.SetTransform(first, local).IsOk());
    const std::array selected{*sceneWorld.GetSceneId(first)};
    auto entities =
        duct::editor_documents::CreateDuplicateEntitiesCommand(sceneWorld, selected, selected[0])
            .Unwrap();
    const auto copyId = entities.selection[0];
    SceneCommandContext context(sceneWorld);
    CommandStack stack;
    ASSERT_TRUE(stack.Execute(std::move(entities.command), context).IsOk());
    const auto copy = *sceneWorld.FindBySceneId(copyId);
    EXPECT_EQ(sceneWorld.GetChildren(parent),
              (std::vector<duct::ecs::EntityHandle>{first, last, copy}));
    const auto* transform = world.TryGetComponent<duct::scene::Transform>(copy);
    ASSERT_NE(transform, nullptr);
    EXPECT_EQ(transform->position, (duct::math::float3{1, 2, 3}));
    EXPECT_EQ(transform->scale, (duct::math::float3{2, 3, 4}));
}

} // namespace

TEST(CreateReflectionProbeCommand, DefaultsAndUniqueNameSurviveUndoRedoWithOneIdentity) {
    duct::ecs::World world;
    duct::scene::World scene{world};
    SceneCommandContext context{scene};
    CommandStack stack;
    auto existing = scene.CreateEntity();
    ASSERT_TRUE(existing.IsOk());
    ASSERT_TRUE(scene.SetName(existing.Unwrap(), "Reflection Probe").IsOk());
    auto command = std::make_unique<duct::editor_documents::CreateReflectionProbeCommand>();
    const auto id = command->EntityId();
    ASSERT_TRUE(stack.Execute(std::move(command), context).IsOk());
    auto entity = scene.FindBySceneId(id);
    ASSERT_TRUE(entity.has_value());
    EXPECT_EQ(scene.GetName(*entity), "Reflection Probe.001");
    EXPECT_FALSE(scene.GetParent(*entity).has_value());
    const auto* transform = world.TryGetComponent<duct::scene::Transform>(*entity);
    ASSERT_NE(transform, nullptr);
    EXPECT_FLOAT_EQ(transform->position.x, 0);
    EXPECT_FLOAT_EQ(transform->rotation.w, 1);
    EXPECT_FLOAT_EQ(transform->scale.x, 10);
    EXPECT_FLOAT_EQ(transform->scale.y, 10);
    EXPECT_FLOAT_EQ(transform->scale.z, 10);
    const auto* probe = world.TryGetComponent<duct::scene::ReflectionProbe>(*entity);
    ASSERT_NE(probe, nullptr);
    EXPECT_FLOAT_EQ(probe->captureOffset.x, 0);
    EXPECT_FLOAT_EQ(probe->blendDistance, .5F);
    EXPECT_EQ(probe->priority, 0);
    EXPECT_TRUE(probe->reflection.IsNull());
    ASSERT_TRUE(stack.Undo(context).IsOk());
    EXPECT_FALSE(scene.FindBySceneId(id).has_value());
    ASSERT_TRUE(stack.Redo(context).IsOk());
    entity = scene.FindBySceneId(id);
    ASSERT_TRUE(entity.has_value());
    EXPECT_EQ(scene.GetName(*entity), "Reflection Probe.001");
    EXPECT_TRUE(world.HasComponent<duct::scene::ReflectionProbe>(*entity));
}

TEST(InstantiateSubtreeCommand, DuplicateAndPasteClearOnlyDerivedReflectionReferences) {
    duct::ecs::World world;
    duct::scene::World scene{world};
    ASSERT_TRUE(scene.InitializeSnapshotCodecs().IsOk());
    SceneCommandContext context{scene};
    CommandStack stack;
    auto entity = scene.CreateEntity();
    ASSERT_TRUE(entity.IsOk());
    duct::scene::ReflectionProbe source;
    source.captureOffset = {.1F, .2F, .3F};
    source.reflection.assetId = {0x32, 91};
    ASSERT_TRUE(world.AddComponent<duct::scene::ReflectionProbe>(entity.Unwrap(), source).IsOk());
    const std::array ids{*scene.GetSceneId(entity.Unwrap())};
    auto duplicate = duct::editor_documents::CreateDuplicateEntitiesCommand(scene, ids, {});
    ASSERT_TRUE(duplicate.IsOk());
    const auto copyId = duplicate.Unwrap().selection.front();
    ASSERT_TRUE(stack.Execute(std::move(duplicate.Unwrap().command), context).IsOk());
    const auto* copy =
        world.TryGetComponent<duct::scene::ReflectionProbe>(*scene.FindBySceneId(copyId));
    ASSERT_NE(copy, nullptr);
    EXPECT_TRUE(copy->reflection.IsNull());
    EXPECT_FLOAT_EQ(copy->captureOffset.z, .3F);
    auto clipboard = duct::editor_documents::CaptureSceneClipboard(scene, ids);
    ASSERT_TRUE(clipboard.IsOk());
    auto paste = duct::editor_documents::CreatePasteEntitiesCommand(scene, clipboard.Unwrap(), {});
    ASSERT_TRUE(paste.IsOk());
    const auto pasteId = paste.Unwrap().selection.front();
    ASSERT_TRUE(stack.Execute(std::move(paste.Unwrap().command), context).IsOk());
    EXPECT_TRUE(world.TryGetComponent<duct::scene::ReflectionProbe>(*scene.FindBySceneId(pasteId))
                    ->reflection.IsNull());
    EXPECT_EQ(
        world.TryGetComponent<duct::scene::ReflectionProbe>(entity.Unwrap())->reflection.assetId,
        source.reflection.assetId);
}
