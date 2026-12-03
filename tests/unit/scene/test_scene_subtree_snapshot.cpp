#include "engine/camera/camera_component.h"
#include "engine/core/identity/asset_id.h"
#include "engine/core/identity/typed_guid.h"
#include "engine/core/reflection/type_registry.h"
#include "engine/ecs/world.h"
#include "engine/resource/resource_handle.h"
#include "engine/scene/components/camera_view.h"
#include "engine/scene/components/environment.h"
#include "engine/scene/components/hierarchy.h"
#include "engine/scene/components/light.h"
#include "engine/scene/components/mesh_renderer.h"
#include "engine/scene/components/name_tag.h"
#include "engine/scene/components/scene_id.h"
#include "engine/scene/components/scene_unknown_component_store.h"
#include "engine/scene/components/viewport.h"
#include "engine/scene/scene_lightmaps.h"
#include "engine/scene/scene_serializer.h"
#include "engine/scene/scene_world.h"
#include "engine/serialization/reflection_registry.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

namespace {

struct UnregisteredComponent {
    std::uint32_t value = 0;
};

struct FailingRestoreComponent {
    std::uint32_t value = 0;
};

struct PoisoningRestoreComponent {
    std::uint32_t value = 0;
};

using duct::ecs::EntityHandle;
using Snapshot = duct::scene::SubtreeSnapshot;

void Initialize(duct::scene::World& sceneWorld) {
    ASSERT_TRUE(sceneWorld.InitializeSnapshotCodecs().IsOk());
}

auto QueueSnapshot(const duct::ecs::World& world)
    -> std::pair<std::vector<EntityHandle>, std::unordered_set<EntityHandle, EntityHandle::Hash>> {
    const auto queueResult = world.GetSingleton<duct::scene::TransformDirtyQueue>();
    EXPECT_TRUE(queueResult.IsOk());
    if (queueResult.IsErr()) {
        return {};
    }
    return {queueResult.Unwrap().get().entities, queueResult.Unwrap().get().queued};
}

auto CaptureAndDestroy(duct::scene::World& sceneWorld, EntityHandle entity)
    -> duct::Result<Snapshot> {
    auto captureResult = sceneWorld.CaptureSubtree(entity);
    if (captureResult.IsErr()) {
        return duct::Result<Snapshot>::Err(std::move(captureResult).TakeError());
    }
    auto snapshot = std::move(captureResult).Unwrap();
    auto destroyResult = sceneWorld.DestroyEntity(entity);
    if (destroyResult.IsErr()) {
        return duct::Result<Snapshot>::Err(std::move(destroyResult).TakeError());
    }
    return duct::Result<Snapshot>::Ok(std::move(snapshot));
}

struct SiblingFixture {
    duct::ecs::World world;
    duct::scene::World sceneWorld;
    EntityHandle external = EntityHandle::Null();
    EntityHandle root = EntityHandle::Null();
    EntityHandle externalSibling = EntityHandle::Null();
    EntityHandle firstChild = EntityHandle::Null();
    EntityHandle secondChild = EntityHandle::Null();

    SiblingFixture() : sceneWorld(world) {}

    void Setup() {
        Initialize(sceneWorld);
        external = sceneWorld.CreateEntity().Unwrap();
        root = sceneWorld.CreateEntity().Unwrap();
        externalSibling = sceneWorld.CreateEntity().Unwrap();
        firstChild = sceneWorld.CreateEntity().Unwrap();
        secondChild = sceneWorld.CreateEntity().Unwrap();
        ASSERT_TRUE(sceneWorld.SetParent(root, external).IsOk());
        ASSERT_TRUE(sceneWorld.SetParent(externalSibling, external).IsOk());
        ASSERT_TRUE(sceneWorld.SetParent(firstChild, root).IsOk());
        ASSERT_TRUE(sceneWorld.SetParent(secondChild, root).IsOk());
    }
};

TEST(SceneSubtreeSnapshot, CaptureRequiresExplicitInitialization) {
    duct::ecs::World world;
    duct::scene::World sceneWorld(world);
    const auto entity = sceneWorld.CreateEntity().Unwrap();

    const auto result = sceneWorld.CaptureSubtree(entity);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::NotInitialized);
    EXPECT_EQ(world.GetEntityCount(), 1U);
    EXPECT_TRUE(world.IsEntityValid(entity));
}

TEST(SceneSubtreeSnapshot, InitializeSnapshotCodecsIsIdempotent) {
    duct::ecs::World world;
    duct::scene::World sceneWorld(world);
    Initialize(sceneWorld);

    const auto secondInitialization = sceneWorld.InitializeSnapshotCodecs();

    ASSERT_TRUE(secondInitialization.IsOk());
}

TEST(SceneSubtreeSnapshot, CaptureRejectsUnregisteredComponentWithoutMutation) {
    duct::ecs::World world;
    duct::scene::World sceneWorld(world);
    Initialize(sceneWorld);
    const auto entity = sceneWorld.CreateEntity().Unwrap();
    ASSERT_TRUE(
        world.AddComponent<UnregisteredComponent>(entity, UnregisteredComponent{17}).IsOk());
    const auto sceneId = sceneWorld.GetSceneId(entity).value();

    const auto result = sceneWorld.CaptureSubtree(entity);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::ComponentTypeNotFound);
    const auto message = std::string(result.GetError().Message());
    const auto diagnostic =
        std::string(duct::ecs::detail::ComponentDiagnosticName<UnregisteredComponent>());
    EXPECT_NE(message.find(diagnostic), std::string::npos);
    EXPECT_NE(message.find(duct::core::FormatGuid(sceneId)), std::string::npos);
    EXPECT_EQ(world.GetEntityCount(), 1U);
    EXPECT_TRUE(world.IsEntityValid(entity));
    EXPECT_TRUE(world.HasComponent<UnregisteredComponent>(entity));
}

TEST(SceneSubtreeSnapshot, CloneAndRestorePreserveTheRootSlot) {
    duct::ecs::World rawSource;
    duct::scene::World source(rawSource);
    Initialize(source);
    const auto left = source.CreateEntity().Unwrap();
    const auto right = source.CreateEntity().Unwrap();
    const auto moved = source.CreateEntity().Unwrap();
    ASSERT_TRUE(source.ClearParentAt(moved, 1).IsOk());
    const std::array ids{*source.GetSceneId(left), *source.GetSceneId(moved),
                         *source.GetSceneId(right)};

    duct::ecs::World rawClone;
    duct::scene::World clone(rawClone);
    const auto cloned = source.CloneTo(clone);
    ASSERT_TRUE(cloned.IsOk()) << cloned.GetError().Message();
    const auto expected = [&](const duct::scene::World& world) {
        return std::vector{*world.FindBySceneId(ids[0]), *world.FindBySceneId(ids[1]),
                           *world.FindBySceneId(ids[2])};
    };
    EXPECT_EQ(clone.GetRootEntities(), expected(clone));

    auto snapshot = CaptureAndDestroy(source, moved);
    ASSERT_TRUE(snapshot.IsOk());
    ASSERT_TRUE(source.RestoreSubtree(snapshot.Unwrap()).IsOk());
    EXPECT_EQ(source.GetRootEntities(), expected(source));
}

TEST(SceneSubtreeSnapshot, RestoreRestoresPersistentIds) {
    SiblingFixture fixture;
    fixture.Setup();

    const auto externalId = fixture.sceneWorld.GetSceneId(fixture.external).value();
    const auto rootId = fixture.sceneWorld.GetSceneId(fixture.root).value();
    const auto firstChildId = fixture.sceneWorld.GetSceneId(fixture.firstChild).value();
    const auto secondChildId = fixture.sceneWorld.GetSceneId(fixture.secondChild).value();
    auto snapshotResult = CaptureAndDestroy(fixture.sceneWorld, fixture.root);
    ASSERT_TRUE(snapshotResult.IsOk());
    auto snapshot = std::move(snapshotResult).Unwrap();

    ASSERT_TRUE(fixture.sceneWorld.RestoreSubtree(snapshot).IsOk());

    const auto restoredRoot = fixture.sceneWorld.FindBySceneId(rootId);
    ASSERT_TRUE(restoredRoot.has_value());
    EXPECT_EQ(fixture.sceneWorld.GetSceneId(*restoredRoot).value(), rootId);
    const auto restoredChildren = fixture.sceneWorld.GetChildren(*restoredRoot);
    ASSERT_EQ(restoredChildren.size(), 2U);
    EXPECT_EQ(fixture.sceneWorld.GetSceneId(restoredChildren[0]).value(), firstChildId);
    EXPECT_EQ(fixture.sceneWorld.GetSceneId(restoredChildren[1]).value(), secondChildId);
    EXPECT_TRUE(fixture.sceneWorld.FindBySceneId(externalId).has_value());
}

TEST(SceneSubtreeSnapshot, RestoreRestoresSiblingOrder) {
    SiblingFixture fixture;
    fixture.Setup();
    const auto rootId = fixture.sceneWorld.GetSceneId(fixture.root).value();
    const auto externalId = fixture.sceneWorld.GetSceneId(fixture.external).value();
    const auto externalSiblingId = fixture.sceneWorld.GetSceneId(fixture.externalSibling).value();
    const auto firstChildId = fixture.sceneWorld.GetSceneId(fixture.firstChild).value();
    const auto secondChildId = fixture.sceneWorld.GetSceneId(fixture.secondChild).value();
    auto snapshotResult = CaptureAndDestroy(fixture.sceneWorld, fixture.root);
    ASSERT_TRUE(snapshotResult.IsOk());
    auto snapshot = std::move(snapshotResult).Unwrap();

    ASSERT_TRUE(fixture.sceneWorld.RestoreSubtree(snapshot).IsOk());

    const auto restoredRoot = fixture.sceneWorld.FindBySceneId(rootId).value();
    const auto restoredChildren = fixture.sceneWorld.GetChildren(restoredRoot);
    ASSERT_EQ(restoredChildren.size(), 2U);
    EXPECT_EQ(fixture.sceneWorld.GetSceneId(restoredChildren[0]).value(), firstChildId);
    EXPECT_EQ(fixture.sceneWorld.GetSceneId(restoredChildren[1]).value(), secondChildId);
    const auto restoredExternalChildren =
        fixture.sceneWorld.GetChildren(fixture.sceneWorld.FindBySceneId(externalId).value());
    ASSERT_EQ(restoredExternalChildren.size(), 2U);
    EXPECT_EQ(fixture.sceneWorld.GetSceneId(restoredExternalChildren[0]).value(), rootId);
    EXPECT_EQ(fixture.sceneWorld.GetSceneId(restoredExternalChildren[1]).value(),
              externalSiblingId);
}

// Locked semantics: CaptureSubtree copies the subtree at capture time.
// RestoreSubtree only recreates entities whose SceneEntityIds are currently
// absent (a collision is AlreadyExists) and never merges post-capture changes
// into a live entity; after the live subtree is removed, the restore reproduces
// the capture-time components/name/hierarchy and uses the captured sibling
// index among whatever siblings exist at restore time.
TEST(SceneSubtreeSnapshot, CaptureIsPointInTimeAndRestoreNeverMergesPostCaptureChanges) {
    SiblingFixture fixture;
    fixture.Setup();
    ASSERT_TRUE(fixture.sceneWorld.SetName(fixture.root, "CapturedName").IsOk());
    const auto rootId = fixture.sceneWorld.GetSceneId(fixture.root).value();
    const auto externalId = fixture.sceneWorld.GetSceneId(fixture.external).value();
    auto snapshotResult = fixture.sceneWorld.CaptureSubtree(fixture.root);
    ASSERT_TRUE(snapshotResult.IsOk());
    auto snapshot = std::move(snapshotResult).Unwrap();

    ASSERT_TRUE(fixture.sceneWorld.SetName(fixture.root, "ChangedAfterCapture").IsOk());
    ASSERT_TRUE(fixture.world.AddComponent<duct::scene::MeshRenderer>(fixture.root).IsOk());
    const auto lateSibling = fixture.sceneWorld.CreateEntity().Unwrap();
    const auto lateSiblingId = fixture.sceneWorld.GetSceneId(lateSibling).value();
    ASSERT_TRUE(fixture.sceneWorld.SetParentAt(lateSibling, fixture.external, 0).IsOk());
    ASSERT_TRUE(fixture.sceneWorld.DestroyEntity(fixture.externalSibling).IsOk());
    const auto entityCountWithLiveRoot = fixture.world.GetEntityCount();

    const auto liveRestore = fixture.sceneWorld.RestoreSubtree(snapshot);

    ASSERT_TRUE(liveRestore.IsErr());
    EXPECT_EQ(liveRestore.GetError().Code(), duct::ErrorCode::AlreadyExists);
    EXPECT_EQ(fixture.world.GetEntityCount(), entityCountWithLiveRoot);
    EXPECT_EQ(fixture.sceneWorld.GetName(fixture.root), "ChangedAfterCapture");
    EXPECT_TRUE(fixture.world.HasComponent<duct::scene::MeshRenderer>(fixture.root));

    ASSERT_TRUE(fixture.sceneWorld.DestroyEntity(fixture.root).IsOk());
    ASSERT_TRUE(fixture.sceneWorld.RestoreSubtree(snapshot).IsOk());

    const auto restoredRoot = fixture.sceneWorld.FindBySceneId(rootId);
    ASSERT_TRUE(restoredRoot.has_value());
    EXPECT_EQ(fixture.sceneWorld.GetName(*restoredRoot), "CapturedName");
    EXPECT_FALSE(fixture.world.HasComponent<duct::scene::MeshRenderer>(*restoredRoot));
    const auto externalChildren =
        fixture.sceneWorld.GetChildren(fixture.sceneWorld.FindBySceneId(externalId).value());
    ASSERT_EQ(externalChildren.size(), 2U);
    EXPECT_EQ(fixture.sceneWorld.GetSceneId(externalChildren[0]).value(), rootId);
    EXPECT_EQ(fixture.sceneWorld.GetSceneId(externalChildren[1]).value(), lateSiblingId);
}

TEST(SceneSubtreeSnapshot, RestoreRestoresUnknownBytes) {
    SiblingFixture fixture;
    fixture.Setup();
    const auto rootId = fixture.sceneWorld.GetSceneId(fixture.root).value();
    auto& unknownStore =
        fixture.world.GetSingleton<duct::scene::UnknownComponentStore>().Unwrap().get();
    const std::vector<std::byte> expectedPayload{std::byte{0x01}, std::byte{0xA0}, std::byte{0xFF}};
    unknownStore.byEntity[rootId] = {duct::scene::UnknownComponentRecord{
        .typeHash = 0xAA55, .schemaVersion = 9, .payload = expectedPayload}};

    auto snapshotResult = CaptureAndDestroy(fixture.sceneWorld, fixture.root);
    ASSERT_TRUE(snapshotResult.IsOk());
    auto snapshot = std::move(snapshotResult).Unwrap();
    ASSERT_TRUE(fixture.sceneWorld.RestoreSubtree(snapshot).IsOk());

    const auto restoredUnknown = fixture.sceneWorld.GetUnknownComponents(rootId);
    ASSERT_EQ(restoredUnknown.size(), 1U);
    EXPECT_EQ(restoredUnknown[0].typeHash, 0xAA55U);
    EXPECT_EQ(restoredUnknown[0].schemaVersion, 9U);
    EXPECT_EQ(restoredUnknown[0].payload, expectedPayload);
}

TEST(SceneSubtreeSnapshot, RestoreRestoresName) {
    SiblingFixture fixture;
    fixture.Setup();
    ASSERT_TRUE(fixture.sceneWorld.SetName(fixture.root, "SnapshotRoot").IsOk());
    const auto rootId = fixture.sceneWorld.GetSceneId(fixture.root).value();
    auto snapshotResult = CaptureAndDestroy(fixture.sceneWorld, fixture.root);
    ASSERT_TRUE(snapshotResult.IsOk());
    auto snapshot = std::move(snapshotResult).Unwrap();

    ASSERT_TRUE(fixture.sceneWorld.RestoreSubtree(snapshot).IsOk());

    EXPECT_EQ(fixture.sceneWorld.GetName(fixture.sceneWorld.FindBySceneId(rootId).value()),
              "SnapshotRoot");
}

TEST(SceneSubtreeSnapshot, RestoreRestoresTag) {
    SiblingFixture fixture;
    fixture.Setup();
    ASSERT_TRUE(fixture.sceneWorld.SetTag(fixture.root, "SnapshotTag").IsOk());
    const auto rootId = fixture.sceneWorld.GetSceneId(fixture.root).value();
    auto snapshotResult = CaptureAndDestroy(fixture.sceneWorld, fixture.root);
    ASSERT_TRUE(snapshotResult.IsOk());
    auto snapshot = std::move(snapshotResult).Unwrap();

    ASSERT_TRUE(fixture.sceneWorld.RestoreSubtree(snapshot).IsOk());

    const auto restored = fixture.sceneWorld.FindByTag("SnapshotTag");
    ASSERT_TRUE(restored.has_value());
    EXPECT_EQ(fixture.sceneWorld.GetSceneId(*restored).value(), rootId);
}

TEST(SceneSubtreeSnapshot, RestoreIdCollisionDoesNotMutateIndicesOrDirtyQueue) {
    duct::ecs::World world;
    duct::scene::World sceneWorld(world);
    Initialize(sceneWorld);
    const auto source = sceneWorld.CreateEntity().Unwrap();
    const auto sourceId = sceneWorld.GetSceneId(source).value();
    auto snapshotResult = CaptureAndDestroy(sceneWorld, source);
    ASSERT_TRUE(snapshotResult.IsOk());
    auto snapshot = std::move(snapshotResult).Unwrap();
    const auto occupant = sceneWorld.CreateEntityWithId(sourceId).Unwrap();
    const auto countBefore = world.GetEntityCount();
    const auto queueBefore = QueueSnapshot(world);

    const auto result = sceneWorld.RestoreSubtree(snapshot);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::AlreadyExists);
    EXPECT_EQ(world.GetEntityCount(), countBefore);
    EXPECT_EQ(sceneWorld.FindBySceneId(sourceId).value(), occupant);
    const auto queueAfter = QueueSnapshot(world);
    EXPECT_EQ(queueAfter.first, queueBefore.first);
    EXPECT_EQ(queueAfter.second, queueBefore.second);
}

TEST(SceneSubtreeSnapshot, RestoreTagCollisionDoesNotMutateExistingEntity) {
    duct::ecs::World world;
    duct::scene::World sceneWorld(world);
    Initialize(sceneWorld);
    const auto source = sceneWorld.CreateEntity().Unwrap();
    ASSERT_TRUE(sceneWorld.SetTag(source, "occupied-tag").IsOk());
    auto snapshotResult = CaptureAndDestroy(sceneWorld, source);
    ASSERT_TRUE(snapshotResult.IsOk());
    auto snapshot = std::move(snapshotResult).Unwrap();
    const auto occupant = sceneWorld.CreateEntity().Unwrap();
    ASSERT_TRUE(sceneWorld.SetTag(occupant, "occupied-tag").IsOk());
    const auto countBefore = world.GetEntityCount();
    const auto queueBefore = QueueSnapshot(world);

    const auto result = sceneWorld.RestoreSubtree(snapshot);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::AlreadyExists);
    EXPECT_EQ(world.GetEntityCount(), countBefore);
    EXPECT_EQ(sceneWorld.FindByTag("occupied-tag").value(), occupant);
    const auto queueAfter = QueueSnapshot(world);
    EXPECT_EQ(queueAfter.first, queueBefore.first);
    EXPECT_EQ(queueAfter.second, queueBefore.second);
}

TEST(SceneSubtreeSnapshot, RestoreMissingExternalParentDoesNotMutateWorld) {
    duct::ecs::World world;
    duct::scene::World sceneWorld(world);
    Initialize(sceneWorld);
    const auto external = sceneWorld.CreateEntity().Unwrap();
    const auto child = sceneWorld.CreateEntity().Unwrap();
    ASSERT_TRUE(sceneWorld.SetParent(child, external).IsOk());
    auto snapshotResult = CaptureAndDestroy(sceneWorld, child);
    ASSERT_TRUE(snapshotResult.IsOk());
    auto snapshot = std::move(snapshotResult).Unwrap();
    ASSERT_TRUE(sceneWorld.DestroyEntity(external).IsOk());
    const auto countBefore = world.GetEntityCount();
    const auto queueBefore = QueueSnapshot(world);

    const auto result = sceneWorld.RestoreSubtree(snapshot);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::EntityNotFound);
    EXPECT_EQ(world.GetEntityCount(), countBefore);
    const auto queueAfter = QueueSnapshot(world);
    EXPECT_EQ(queueAfter.first, queueBefore.first);
    EXPECT_EQ(queueAfter.second, queueBefore.second);
}

TEST(SceneSubtreeSnapshot, RestoreRollbackRestoresDirtyQueueExactly) {
    duct::ecs::World world;
    duct::scene::World sceneWorld(world);
    Initialize(sceneWorld);
    const auto codecResult =
        sceneWorld.RegisterSnapshotCodec<FailingRestoreComponent, std::uint32_t>(
            "test::FailingRestoreComponent",
            [](const FailingRestoreComponent& value) -> duct::Result<std::uint32_t> {
                return duct::Result<std::uint32_t>::Ok(value.value);
            },
            [](duct::ecs::World&, EntityHandle, const std::uint32_t&) -> duct::Result<void> {
                return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                               "intentional restore failure",
                                               duct::ErrorSubsystem::Application);
            });
    ASSERT_TRUE(codecResult.IsOk());

    const auto external = sceneWorld.CreateEntity().Unwrap();
    const auto source = sceneWorld.CreateEntity().Unwrap();
    ASSERT_TRUE(sceneWorld.SetParent(source, external).IsOk());
    ASSERT_TRUE(sceneWorld.SetTag(source, "rollback-tag").IsOk());
    const auto sourceId = sceneWorld.GetSceneId(source).value();
    auto& unknownStore = world.GetSingleton<duct::scene::UnknownComponentStore>().Unwrap().get();
    unknownStore.byEntity[sourceId] = {duct::scene::UnknownComponentRecord{.typeHash = 0x1234}};
    ASSERT_TRUE(
        world.AddComponent<FailingRestoreComponent>(source, FailingRestoreComponent{3}).IsOk());
    auto snapshotResult = CaptureAndDestroy(sceneWorld, source);
    ASSERT_TRUE(snapshotResult.IsOk());
    auto snapshot = std::move(snapshotResult).Unwrap();

    const auto survivor = sceneWorld.CreateEntity().Unwrap();
    ASSERT_TRUE(sceneWorld.SetTag(survivor, "survivor-tag").IsOk());
    const auto survivorId = sceneWorld.GetSceneId(survivor).value();
    unknownStore.byEntity[survivorId] = {duct::scene::UnknownComponentRecord{.typeHash = 0x5678}};
    auto& queue = world.GetSingleton<duct::scene::TransformDirtyQueue>().Unwrap().get();
    queue.entities = {survivor};
    queue.queued = {survivor};
    const auto entityCountBefore = world.GetEntityCount();
    const auto queueBefore = QueueSnapshot(world);

    const auto result = sceneWorld.RestoreSubtree(snapshot);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
    EXPECT_EQ(world.GetEntityCount(), entityCountBefore);
    EXPECT_FALSE(sceneWorld.FindBySceneId(snapshot.RootId()).has_value());
    EXPECT_FALSE(sceneWorld.FindBySceneId(sourceId).has_value());
    EXPECT_EQ(sceneWorld.FindBySceneId(survivorId).value(), survivor);
    EXPECT_FALSE(sceneWorld.FindByTag("rollback-tag").has_value());
    EXPECT_EQ(sceneWorld.FindByTag("survivor-tag").value(), survivor);
    EXPECT_FALSE(sceneWorld.HasUnknownComponents(sourceId));
    const auto survivorUnknown = sceneWorld.GetUnknownComponents(survivorId);
    ASSERT_EQ(survivorUnknown.size(), 1U);
    EXPECT_EQ(survivorUnknown.front().typeHash, 0x5678U);
    EXPECT_TRUE(sceneWorld.GetChildren(external).empty());
    const auto queueAfter = QueueSnapshot(world);
    EXPECT_EQ(queueAfter.first, queueBefore.first);
    EXPECT_EQ(queueAfter.second, queueBefore.second);
}

// The restore path mutates tags, unknown records, hierarchy links and indices
// before the final world validation. This codec restores successfully but
// corrupts a pre-existing external parent's Children list, so the validation
// fails after those mutations and the rollback must restore every one of them.
TEST(SceneSubtreeSnapshot, RestoreFailureRestoresIndicesTagsUnknownAndExternalChildren) {
    duct::ecs::World world;
    duct::scene::World sceneWorld(world);
    Initialize(sceneWorld);

    const auto external = sceneWorld.CreateEntity().Unwrap();
    const auto source = sceneWorld.CreateEntity().Unwrap();
    ASSERT_TRUE(sceneWorld.SetParent(source, external).IsOk());
    ASSERT_TRUE(sceneWorld.SetTag(source, "source-tag").IsOk());
    const auto sourceId = sceneWorld.GetSceneId(source).value();
    auto& unknownStore = world.GetSingleton<duct::scene::UnknownComponentStore>().Unwrap().get();
    unknownStore.byEntity[sourceId] = {duct::scene::UnknownComponentRecord{.typeHash = 0x1234}};

    const auto survivor = sceneWorld.CreateEntity().Unwrap();
    ASSERT_TRUE(sceneWorld.SetTag(survivor, "survivor-tag").IsOk());
    const auto survivorId = sceneWorld.GetSceneId(survivor).value();
    unknownStore.byEntity[survivorId] = {duct::scene::UnknownComponentRecord{.typeHash = 0x5678}};

    const auto codecResult =
        sceneWorld.RegisterSnapshotCodec<PoisoningRestoreComponent, std::uint32_t>(
            "test::PoisoningRestoreComponent",
            [](const PoisoningRestoreComponent& value) -> duct::Result<std::uint32_t> {
                return duct::Result<std::uint32_t>::Ok(value.value);
            },
            [external, survivor](duct::ecs::World& restoreWorld, EntityHandle,
                                 const std::uint32_t&) -> duct::Result<void> {
                auto* children = restoreWorld.TryGetComponent<duct::scene::Children>(external);
                EXPECT_NE(children, nullptr);
                if (children != nullptr) {
                    children->entities = {survivor};
                }
                return duct::Result<void>::Ok();
            });
    ASSERT_TRUE(codecResult.IsOk());
    ASSERT_TRUE(
        world.AddComponent<PoisoningRestoreComponent>(source, PoisoningRestoreComponent{5}).IsOk());

    auto snapshotResult = CaptureAndDestroy(sceneWorld, source);
    ASSERT_TRUE(snapshotResult.IsOk());
    auto snapshot = std::move(snapshotResult).Unwrap();
    ASSERT_TRUE(sceneWorld.GetChildren(external).empty());
    ASSERT_FALSE(sceneWorld.FindByTag("source-tag").has_value());
    ASSERT_FALSE(sceneWorld.HasUnknownComponents(sourceId));
    const auto entityCountBefore = world.GetEntityCount();
    const auto queueBefore = QueueSnapshot(world);

    const auto result = sceneWorld.RestoreSubtree(snapshot);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
    EXPECT_EQ(world.GetEntityCount(), entityCountBefore);
    EXPECT_FALSE(sceneWorld.FindBySceneId(sourceId).has_value());
    EXPECT_FALSE(sceneWorld.FindByTag("source-tag").has_value());
    EXPECT_EQ(sceneWorld.FindByTag("survivor-tag").value(), survivor);
    EXPECT_FALSE(sceneWorld.HasUnknownComponents(sourceId));
    EXPECT_EQ(sceneWorld.GetUnknownComponents(survivorId).size(), 1U);
    EXPECT_TRUE(sceneWorld.GetChildren(external).empty());
    const auto queueAfter = QueueSnapshot(world);
    EXPECT_EQ(queueAfter.first, queueBefore.first);
    EXPECT_EQ(queueAfter.second, queueBefore.second);
    EXPECT_TRUE(sceneWorld.CaptureSubtree(survivor).IsOk());
}

TEST(SceneSubtreeSnapshot, RestorePreservesResourceRefAssetIdsAndClearsCachedHandles) {
    duct::ecs::World world;
    duct::scene::World sceneWorld(world);
    Initialize(sceneWorld);
    const auto entity = sceneWorld.CreateEntity().Unwrap();
    duct::scene::MeshRenderer mesh;
    mesh.meshRef.assetId = duct::core::AssetId{11, 12};
    duct::resource::Ref<duct::resource::MaterialResource> firstMaterial;
    firstMaterial.assetId = duct::core::AssetId{13, 14};
    duct::resource::Ref<duct::resource::MaterialResource> secondMaterial;
    secondMaterial.assetId = duct::core::AssetId{17, 18};
    mesh.materials = {firstMaterial, secondMaterial};
    mesh.meshRef.CacheHandle({3, 4});
    mesh.materials[0].CacheHandle({5, 6});
    mesh.materials[1].CacheHandle({9, 10});
    ASSERT_TRUE(world.AddComponent<duct::scene::MeshRenderer>(entity, mesh).IsOk());
    duct::scene::EnvironmentComponent environment;
    environment.environment.assetId = duct::core::AssetId{15, 16};
    environment.environment.CacheHandle({7, 8});
    ASSERT_TRUE(world.AddComponent<duct::scene::EnvironmentComponent>(entity, environment).IsOk());

    auto snapshotResult = CaptureAndDestroy(sceneWorld, entity);
    ASSERT_TRUE(snapshotResult.IsOk());
    auto snapshot = std::move(snapshotResult).Unwrap();
    ASSERT_TRUE(sceneWorld.RestoreSubtree(snapshot).IsOk());

    const auto restored = sceneWorld.FindBySceneId(snapshot.RootId()).value();
    const auto* restoredMesh = world.TryGetComponent<duct::scene::MeshRenderer>(restored);
    const auto* restoredEnvironment =
        world.TryGetComponent<duct::scene::EnvironmentComponent>(restored);
    ASSERT_NE(restoredMesh, nullptr);
    ASSERT_NE(restoredEnvironment, nullptr);
    EXPECT_EQ(restoredMesh->meshRef.assetId, mesh.meshRef.assetId);
    ASSERT_EQ(restoredMesh->materials.size(), 2U);
    EXPECT_EQ(restoredMesh->materials[0].assetId, mesh.materials[0].assetId);
    EXPECT_EQ(restoredMesh->materials[1].assetId, mesh.materials[1].assetId);
    EXPECT_TRUE(restoredMesh->meshRef.GetCachedHandle().IsNull());
    EXPECT_TRUE(restoredMesh->materials[0].GetCachedHandle().IsNull());
    EXPECT_TRUE(restoredMesh->materials[1].GetCachedHandle().IsNull());
    EXPECT_EQ(restoredEnvironment->environment.assetId, environment.environment.assetId);
    EXPECT_TRUE(restoredEnvironment->environment.GetCachedHandle().IsNull());
}

TEST(SceneSubtreeSnapshot, RestoreDoesNotMutateSceneCameraView) {
    duct::ecs::World world;
    duct::scene::World sceneWorld(world);
    Initialize(sceneWorld);
    const auto entity = sceneWorld.CreateEntity().Unwrap();
    auto& view = world.SetSingleton<duct::scene::CameraView>();
    view.hasActiveCamera = true;
    view.cameraPosition = {1.0F, 2.0F, 3.0F};
    const auto viewBefore = view;

    auto snapshotResult = CaptureAndDestroy(sceneWorld, entity);
    ASSERT_TRUE(snapshotResult.IsOk());
    auto snapshot = std::move(snapshotResult).Unwrap();
    ASSERT_TRUE(sceneWorld.RestoreSubtree(snapshot).IsOk());

    EXPECT_EQ(view.hasActiveCamera, viewBefore.hasActiveCamera);
    EXPECT_EQ(view.cameraPosition, viewBefore.cameraPosition);
}

TEST(SceneSubtreeSnapshot, RestoreDoesNotMutateSceneViewport) {
    duct::ecs::World world;
    duct::scene::World sceneWorld(world);
    Initialize(sceneWorld);
    const auto entity = sceneWorld.CreateEntity().Unwrap();
    auto& viewport = world.SetSingleton<duct::scene::Viewport>();
    viewport.aspectRatio = 1.25F;
    const auto viewportBefore = viewport;

    auto snapshotResult = CaptureAndDestroy(sceneWorld, entity);
    ASSERT_TRUE(snapshotResult.IsOk());
    auto snapshot = std::move(snapshotResult).Unwrap();
    ASSERT_TRUE(sceneWorld.RestoreSubtree(snapshot).IsOk());

    EXPECT_EQ(viewport.aspectRatio, viewportBefore.aspectRatio);
}

TEST(SceneSubtreeSnapshot, DestroyRejectsStaleChildReferenceBeforeMutation) {
    duct::ecs::World world;
    duct::scene::World sceneWorld(world);
    Initialize(sceneWorld);
    const auto root = sceneWorld.CreateEntity().Unwrap();
    const auto countBefore = world.GetEntityCount();
    const auto staleChild = EntityHandle{999, 1};
    ASSERT_TRUE(world.AddComponent<duct::scene::Children>(root, duct::scene::Children{{staleChild}})
                    .IsOk());

    const auto result = sceneWorld.DestroyEntity(root);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::EntityNotFound);
    EXPECT_EQ(world.GetEntityCount(), countBefore);
    EXPECT_TRUE(world.IsEntityValid(root));
}

TEST(SceneSubtreeSnapshot, DestroyRejectsDuplicateChildReferenceBeforeMutation) {
    duct::ecs::World world;
    duct::scene::World sceneWorld(world);
    Initialize(sceneWorld);
    const auto root = sceneWorld.CreateEntity().Unwrap();
    const auto child = sceneWorld.CreateEntity().Unwrap();
    const auto countBefore = world.GetEntityCount();
    ASSERT_TRUE(
        world.AddComponent<duct::scene::Children>(root, duct::scene::Children{{child, child}})
            .IsOk());

    const auto result = sceneWorld.DestroyEntity(root);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
    EXPECT_EQ(world.GetEntityCount(), countBefore);
    EXPECT_TRUE(world.IsEntityValid(root));
    EXPECT_TRUE(world.IsEntityValid(child));
}

TEST(SceneSubtreeSnapshot, DestroyRejectsSceneIdIndexMismatchBeforeMutation) {
    duct::ecs::World world;
    duct::scene::World sceneWorld(world);
    Initialize(sceneWorld);
    const auto entity = sceneWorld.CreateEntity().Unwrap();
    const auto indexedId = sceneWorld.GetSceneId(entity).value();
    const duct::core::SceneEntityId replacementId{42, 99};
    auto* sceneId = world.TryGetComponent<duct::scene::SceneId>(entity);
    ASSERT_NE(sceneId, nullptr);
    sceneId->value = replacementId;
    const auto countBefore = world.GetEntityCount();

    const auto result = sceneWorld.DestroyEntity(entity);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
    EXPECT_EQ(world.GetEntityCount(), countBefore);
    EXPECT_TRUE(world.IsEntityValid(entity));
    EXPECT_FALSE(sceneWorld.FindBySceneId(indexedId).has_value());
    EXPECT_EQ(sceneWorld.GetSceneId(entity).value(), replacementId);
}

TEST(SceneSubtreeSnapshot, DestroyRejectsDuplicateSceneIdBeforeMutation) {
    duct::ecs::World world;
    duct::scene::World sceneWorld(world);
    Initialize(sceneWorld);
    const auto first = sceneWorld.CreateEntity().Unwrap();
    const auto second = sceneWorld.CreateEntity().Unwrap();
    const auto duplicateId = sceneWorld.GetSceneId(first).value();
    auto* secondSceneId = world.TryGetComponent<duct::scene::SceneId>(second);
    ASSERT_NE(secondSceneId, nullptr);
    secondSceneId->value = duplicateId;
    const auto countBefore = world.GetEntityCount();

    const auto result = sceneWorld.DestroyEntity(first);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::AlreadyExists);
    EXPECT_EQ(world.GetEntityCount(), countBefore);
    EXPECT_TRUE(world.IsEntityValid(first));
    EXPECT_TRUE(world.IsEntityValid(second));
}

TEST(SceneSubtreeSnapshot, DestroyRejectsParentChildrenMismatchBeforeMutation) {
    duct::ecs::World world;
    duct::scene::World sceneWorld(world);
    Initialize(sceneWorld);
    const auto root = sceneWorld.CreateEntity().Unwrap();
    const auto child = sceneWorld.CreateEntity().Unwrap();
    const auto countBefore = world.GetEntityCount();
    ASSERT_TRUE(
        world.AddComponent<duct::scene::Children>(root, duct::scene::Children{{child}}).IsOk());

    const auto result = sceneWorld.DestroyEntity(root);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
    EXPECT_EQ(world.GetEntityCount(), countBefore);
    EXPECT_TRUE(world.IsEntityValid(root));
    EXPECT_TRUE(world.IsEntityValid(child));
}

TEST(SceneSubtreeSnapshot, DestroyRejectsHierarchyCycleBeforeMutation) {
    duct::ecs::World world;
    duct::scene::World sceneWorld(world);
    Initialize(sceneWorld);
    const auto root = sceneWorld.CreateEntity().Unwrap();
    const auto child = sceneWorld.CreateEntity().Unwrap();
    const auto countBefore = world.GetEntityCount();
    ASSERT_TRUE(world.AddComponent<duct::scene::Parent>(root, duct::scene::Parent{child}).IsOk());
    ASSERT_TRUE(world.AddComponent<duct::scene::Parent>(child, duct::scene::Parent{root}).IsOk());
    ASSERT_TRUE(
        world.AddComponent<duct::scene::Children>(root, duct::scene::Children{{child}}).IsOk());
    ASSERT_TRUE(
        world.AddComponent<duct::scene::Children>(child, duct::scene::Children{{root}}).IsOk());

    const auto result = sceneWorld.DestroyEntity(root);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
    EXPECT_EQ(world.GetEntityCount(), countBefore);
    EXPECT_TRUE(world.IsEntityValid(root));
    EXPECT_TRUE(world.IsEntityValid(child));
}

TEST(SceneSubtreeSnapshot, DestroyClearsSubtreeUnknownRecords) {
    duct::ecs::World world;
    duct::scene::World sceneWorld(world);
    Initialize(sceneWorld);
    const auto root = sceneWorld.CreateEntity().Unwrap();
    const auto child = sceneWorld.CreateEntity().Unwrap();
    ASSERT_TRUE(sceneWorld.SetParent(child, root).IsOk());
    const auto rootId = sceneWorld.GetSceneId(root).value();
    const auto childId = sceneWorld.GetSceneId(child).value();
    auto& store = world.GetSingleton<duct::scene::UnknownComponentStore>().Unwrap().get();
    store.byEntity[rootId] = {duct::scene::UnknownComponentRecord{.typeHash = 1}};
    store.byEntity[childId] = {duct::scene::UnknownComponentRecord{.typeHash = 2}};

    ASSERT_TRUE(sceneWorld.DestroyEntity(root).IsOk());

    EXPECT_FALSE(sceneWorld.HasUnknownComponents(rootId));
    EXPECT_FALSE(sceneWorld.HasUnknownComponents(childId));
}

TEST(SceneSubtreeSnapshot, DestroyRemovesSubtreeFromDirtyQueue) {
    duct::ecs::World world;
    duct::scene::World sceneWorld(world);
    Initialize(sceneWorld);
    const auto root = sceneWorld.CreateEntity().Unwrap();
    const auto child = sceneWorld.CreateEntity().Unwrap();
    ASSERT_TRUE(sceneWorld.SetParent(child, root).IsOk());

    ASSERT_TRUE(sceneWorld.DestroyEntity(root).IsOk());

    const auto dirtyQueue = world.GetSingleton<duct::scene::TransformDirtyQueue>().Unwrap();
    const auto& queue = dirtyQueue.get();
    EXPECT_TRUE(queue.entities.empty());
    EXPECT_TRUE(queue.queued.empty());
}

TEST(SceneSubtreeSnapshot, CameraUnregisteredCaptureFails) {
    duct::ecs::World world;
    duct::scene::World sceneWorld(world);
    Initialize(sceneWorld);
    const auto entity = sceneWorld.CreateEntity().Unwrap();
    duct::camera::CameraComponent camera;
    camera.projection = duct::camera::ProjectionType::Orthographic;
    ASSERT_TRUE(world.AddComponent<duct::camera::CameraComponent>(entity, camera).IsOk());

    const auto result = sceneWorld.CaptureSubtree(entity);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::ComponentTypeNotFound);
}

TEST(SceneSubtreeSnapshot, CameraSnapshotRegistrationIsIdempotent) {
    duct::ecs::World world;
    duct::scene::World sceneWorld(world);
    Initialize(sceneWorld);

    ASSERT_TRUE(duct::camera::RegisterSceneSnapshot(sceneWorld).IsOk());
    const auto secondRegistration = duct::camera::RegisterSceneSnapshot(sceneWorld);

    ASSERT_TRUE(secondRegistration.IsOk());
    const auto diagnosticName = sceneWorld.GetSnapshotCodecDiagnosticName(
        duct::ecs::ComponentTypeIdOf<duct::camera::CameraComponent>());
    ASSERT_TRUE(diagnosticName.has_value());
    EXPECT_EQ(*diagnosticName, "duct::camera::CameraComponent");
}

TEST(SceneSubtreeSnapshot, CameraSnapshotRegistrationRejectsConflictingCodec) {
    duct::ecs::World world;
    duct::scene::World sceneWorld(world);
    Initialize(sceneWorld);
    const auto conflictingRegistration =
        sceneWorld
            .RegisterSnapshotCodec<duct::camera::CameraComponent, duct::camera::CameraComponent>(
                "test::ConflictingCamera",
                [](const duct::camera::CameraComponent& value)
                    -> duct::Result<duct::camera::CameraComponent> {
                    return duct::Result<duct::camera::CameraComponent>::Ok(value);
                },
                [](duct::ecs::World&, duct::ecs::EntityHandle, const duct::camera::CameraComponent&)
                    -> duct::Result<void> { return duct::Result<void>::Ok(); });
    ASSERT_TRUE(conflictingRegistration.IsOk());

    const auto result = duct::camera::RegisterSceneSnapshot(sceneWorld);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::AlreadyExists);
    const auto diagnosticName = sceneWorld.GetSnapshotCodecDiagnosticName(
        duct::ecs::ComponentTypeIdOf<duct::camera::CameraComponent>());
    ASSERT_TRUE(diagnosticName.has_value());
    EXPECT_EQ(*diagnosticName, "test::ConflictingCamera");
}

TEST(SceneSubtreeSnapshot, CameraRoundTripRestoresAllFields) {
    duct::ecs::World world;
    duct::scene::World sceneWorld(world);
    Initialize(sceneWorld);
    ASSERT_TRUE(duct::camera::RegisterSceneSnapshot(sceneWorld).IsOk());
    const auto entity = sceneWorld.CreateEntity().Unwrap();
    duct::camera::CameraComponent camera;
    camera.projection = duct::camera::ProjectionType::Orthographic;
    camera.fovY = 1.1F;
    camera.nearPlane = 0.25F;
    camera.farPlane = 250.0F;
    camera.orthoSize = 42.0F;
    camera.priority = -7;
    camera.active = false;
    ASSERT_TRUE(world.AddComponent<duct::camera::CameraComponent>(entity, camera).IsOk());

    auto snapshotResult = CaptureAndDestroy(sceneWorld, entity);
    ASSERT_TRUE(snapshotResult.IsOk());
    auto snapshot = std::move(snapshotResult).Unwrap();
    ASSERT_TRUE(sceneWorld.RestoreSubtree(snapshot).IsOk());

    const auto restored = sceneWorld.FindBySceneId(snapshot.RootId()).value();
    const auto* restoredCamera = world.TryGetComponent<duct::camera::CameraComponent>(restored);
    ASSERT_NE(restoredCamera, nullptr);
    EXPECT_EQ(restoredCamera->projection, camera.projection);
    EXPECT_EQ(restoredCamera->fovY, camera.fovY);
    EXPECT_EQ(restoredCamera->nearPlane, camera.nearPlane);
    EXPECT_EQ(restoredCamera->farPlane, camera.farPlane);
    EXPECT_EQ(restoredCamera->orthoSize, camera.orthoSize);
    EXPECT_EQ(restoredCamera->priority, camera.priority);
    EXPECT_EQ(restoredCamera->active, camera.active);
}

TEST(SceneSubtreeSnapshot, CameraPersistenceRemainsForbidden) {
    duct::ecs::World world;
    duct::scene::World sceneWorld(world);
    Initialize(sceneWorld);
    const auto entity = sceneWorld.CreateEntity().Unwrap();
    duct::camera::CameraComponent camera;
    ASSERT_TRUE(world.AddComponent<duct::camera::CameraComponent>(entity, camera).IsOk());

    duct::core::TypeRegistry typeRegistry;
    duct::serial::ReflectionRegistry reflection(typeRegistry);
    ASSERT_TRUE(duct::camera::CameraComponent::RegisterReflection(reflection).IsOk());
    ASSERT_TRUE(duct::camera::RegisterScenePersistence(typeRegistry).IsOk());
    duct::scene::Serializer serializer(typeRegistry);

    const auto saveResult = serializer.Save(sceneWorld);

    ASSERT_TRUE(saveResult.IsErr());
    EXPECT_NE(std::string(saveResult.GetError().Message()).find("forbidden"), std::string::npos);
}

TEST(SceneSubtreeSnapshot, CapturesAndDeletesDeepHierarchy) {
    constexpr std::size_t kDepth = 4096;
    duct::ecs::World world;
    duct::scene::World sceneWorld(world);
    Initialize(sceneWorld);
    const auto root = sceneWorld.CreateEntity().Unwrap();
    auto parent = root;
    const auto rootId = sceneWorld.GetSceneId(root).value();
    for (std::size_t i = 1; i < kDepth; ++i) {
        const auto child = sceneWorld.CreateEntity().Unwrap();
        ASSERT_TRUE(sceneWorld.SetParent(child, parent).IsOk());
        parent = child;
    }

    auto result = CaptureAndDestroy(sceneWorld, root);

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    const auto& snapshot = result.Unwrap();
    EXPECT_EQ(snapshot.EntityCount(), kDepth);
    EXPECT_EQ(snapshot.RootId(), rootId);
    EXPECT_EQ(world.GetEntityCount(), 0U);
}

TEST(SceneSubtreeSnapshot, NewIdentitiesRemapHierarchyAndUnknownComponentsWithoutChangingSource) {
    duct::ecs::World world;
    duct::scene::World sceneWorld(world);
    Initialize(sceneWorld);
    const auto root = sceneWorld.CreateEntity().Unwrap();
    const auto child = sceneWorld.CreateEntity().Unwrap();
    ASSERT_TRUE(sceneWorld.SetName(root, "Root").IsOk());
    ASSERT_TRUE(sceneWorld.SetParent(child, root).IsOk());
    const auto rootId = *sceneWorld.GetSceneId(root);
    const auto childId = *sceneWorld.GetSceneId(child);
    auto& store = world.GetSingleton<duct::scene::UnknownComponentStore>().Unwrap().get();
    store.byEntity[childId] = {duct::scene::UnknownComponentRecord{.typeHash = 0x1234}};
    const auto snapshot = sceneWorld.CaptureSubtree(root).Unwrap();
    const auto metadata = snapshot.EntityMetadata();
    const auto rootMetadata =
        std::ranges::find(metadata, rootId, &duct::scene::SubtreeEntityMetadata::id);
    ASSERT_NE(rootMetadata, metadata.end());
    EXPECT_EQ(rootMetadata->name, "Root");
    const auto copyRootId = duct::core::GenerateSceneEntityIdV4();
    const auto copyChildId = duct::core::GenerateSceneEntityIdV4();
    const duct::scene::SubtreeIdentityMap ids{{rootId, {copyRootId, false}},
                                              {childId, {copyChildId, false}}};
    ASSERT_TRUE(sceneWorld.RestoreSubtreeWithIds(snapshot, ids, {}).IsOk());
    const auto copyRoot = sceneWorld.FindBySceneId(copyRootId);
    const auto copyChild = sceneWorld.FindBySceneId(copyChildId);
    ASSERT_TRUE(copyRoot);
    ASSERT_TRUE(copyChild);
    EXPECT_EQ(sceneWorld.GetParent(*copyChild), *copyRoot);
    EXPECT_EQ(sceneWorld.GetChildren(*copyRoot), std::vector<EntityHandle>{*copyChild});
    EXPECT_EQ(sceneWorld.GetParent(child), root);
    EXPECT_EQ(sceneWorld.GetChildren(root), std::vector<EntityHandle>{child});
    EXPECT_EQ(sceneWorld.FindBySceneId(rootId), root);
    EXPECT_EQ(sceneWorld.EntityCount(), 4U);
    const auto copiedUnknown = sceneWorld.GetUnknownComponents(copyChildId);
    ASSERT_EQ(copiedUnknown.size(), 1U);
    EXPECT_EQ(copiedUnknown[0].typeHash, 0x1234U);
    EXPECT_EQ(sceneWorld.GetUnknownComponents(childId).size(), 1U);
}

TEST(SceneSubtreeSnapshot, NewIdentityCollisionLeavesWorldUnchanged) {
    duct::ecs::World world;
    duct::scene::World sceneWorld(world);
    Initialize(sceneWorld);
    const auto source = sceneWorld.CreateEntity().Unwrap();
    const auto sourceId = *sceneWorld.GetSceneId(source);
    const auto snapshot = sceneWorld.CaptureSubtree(source).Unwrap();
    const duct::scene::SubtreeIdentityMap ids{{sourceId, {sourceId, false}}};
    const auto result = sceneWorld.RestoreSubtreeWithIds(snapshot, ids, {});
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::AlreadyExists);
    EXPECT_EQ(sceneWorld.EntityCount(), 1U);
    EXPECT_EQ(sceneWorld.FindBySceneId(sourceId), source);
}

TEST(SceneSubtreeSnapshot, FailedNewIdentityRestoreRollsBackCreatedEntitiesAndHierarchy) {
    duct::ecs::World world;
    duct::scene::World sceneWorld(world);
    Initialize(sceneWorld);
    ASSERT_TRUE((sceneWorld.RegisterSnapshotCodec<FailingRestoreComponent, FailingRestoreComponent>(
                     "FailingRestoreComponent",
                     [](const FailingRestoreComponent& value) {
                         return duct::Result<FailingRestoreComponent>::Ok(value);
                     },
                     [](duct::ecs::World&, EntityHandle, const FailingRestoreComponent&) {
                         return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                                        "Restore rejected",
                                                        duct::ErrorSubsystem::Application);
                     }))
                    .IsOk());
    const auto parent = sceneWorld.CreateEntity().Unwrap();
    const auto root = sceneWorld.CreateEntity().Unwrap();
    ASSERT_TRUE(
        world.AddComponent<FailingRestoreComponent>(root, FailingRestoreComponent{}).IsOk());
    const auto rootId = *sceneWorld.GetSceneId(root);
    const auto copyId = duct::core::GenerateSceneEntityIdV4();
    const auto snapshot = sceneWorld.CaptureSubtree(root).Unwrap();
    const auto before = QueueSnapshot(world);
    const auto result = sceneWorld.RestoreSubtreeWithIds(
        snapshot, {{rootId, {copyId, false}}}, {.parentId = sceneWorld.GetSceneId(parent)});
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(sceneWorld.EntityCount(), 2U);
    EXPECT_FALSE(sceneWorld.FindBySceneId(copyId));
    EXPECT_TRUE(sceneWorld.GetChildren(parent).empty());
    EXPECT_EQ(QueueSnapshot(world), before);
}

TEST(SceneSubtreeSnapshot, CloneReplacesTheSceneLightmapSetIncludingAnAbsentSet) {
    using namespace duct;
    ecs::World sourceWorld, destinationWorld, emptySourceWorld, emptyDestinationWorld;
    scene::World source(sourceWorld), destination(destinationWorld), emptySource(emptySourceWorld),
        emptyDestination(emptyDestinationWorld);
    Initialize(source);
    Initialize(emptySource);
    const core::AssetId bakedAsset{3, 4};
    source.SetBakedLightmapAssetId(bakedAsset);
    destination.SetBakedLightmapAssetId({1, 2});
    emptyDestination.SetBakedLightmapAssetId({1, 2});
    const auto receiver = source.CreateEntity().Unwrap();
    const auto id = *source.GetSceneId(receiver);
    auto baked = std::make_shared<scene::LightmapSet>();
    baked->atlas = {1, 1};
    baked->surfaces.emplace(id, scene::LightmapSurface{.mesh = {1, 2},
                                                       .artifact = {3, 4},
                                                       .uvScaleBias = {.5F, .5F, 0, 0}});
    const auto stale = std::make_shared<scene::LightmapSet>(scene::LightmapSet{.atlas = {2, 1}});
    ASSERT_TRUE(source.SetLightmaps(baked).IsOk());
    ASSERT_TRUE(destination.SetLightmaps(stale).IsOk());
    ASSERT_TRUE(emptyDestination.SetLightmaps(stale).IsOk());

    ASSERT_TRUE(source.CloneTo(destination).IsOk());
    EXPECT_TRUE(destination.FindBySceneId(id));
    EXPECT_EQ(destination.GetLightmaps(), baked.get());
    EXPECT_EQ(destination.GetBakedLightmapAssetId(), bakedAsset);
    ASSERT_TRUE(emptySource.CloneTo(emptyDestination).IsOk());
    EXPECT_EQ(emptyDestination.GetLightmaps(), nullptr);
    EXPECT_TRUE(emptyDestination.GetBakedLightmapAssetId().IsNull());
}

TEST(SceneSubtreeSnapshot, WholeWorldCodecFailureRollsBackAllRootsAndLeavesSourceIntact) {
    duct::ecs::World sourceWorld;
    duct::scene::World source(sourceWorld);
    Initialize(source);
    duct::ecs::World destinationWorld;
    duct::scene::World destination(destinationWorld);
    Initialize(destination);
    const auto sourceLightmaps =
        std::make_shared<duct::scene::LightmapSet>(duct::scene::LightmapSet{.atlas = {1, 1}});
    const auto destinationLightmaps =
        std::make_shared<duct::scene::LightmapSet>(duct::scene::LightmapSet{.atlas = {2, 1}});
    ASSERT_TRUE(source.SetLightmaps(sourceLightmaps).IsOk());
    ASSERT_TRUE(destination.SetLightmaps(destinationLightmaps).IsOk());
    int restored = 0;
    ASSERT_TRUE(
        (source.RegisterSnapshotCodec<FailingRestoreComponent, FailingRestoreComponent>(
             "FailingRestoreComponent",
             [](const FailingRestoreComponent& value) {
                 return duct::Result<FailingRestoreComponent>::Ok(value);
             },
             [&](duct::ecs::World& world, EntityHandle entity,
                 const FailingRestoreComponent& value) {
                 if (++restored == 2)
                     return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                                    "second root restore failed",
                                                    duct::ErrorSubsystem::Application);
                 return world.AddComponent<FailingRestoreComponent>(entity, value).Map([](auto&&) {
                 });
             }))
            .IsOk());
    std::vector<EntityHandle> roots;
    std::vector<duct::core::SceneEntityId> ids;
    for (std::uint32_t value = 0; value < 3; ++value) {
        const auto root = source.CreateEntity().Unwrap();
        ASSERT_TRUE(source.SetName(root, "Root " + std::to_string(value)).IsOk());
        ASSERT_TRUE(source.SetTag(root, "root-" + std::to_string(value)).IsOk());
        ASSERT_TRUE(
            sourceWorld.AddComponent<FailingRestoreComponent>(root, FailingRestoreComponent{value})
                .IsOk());
        roots.push_back(root);
        ids.push_back(*source.GetSceneId(root));
    }
    const auto before = QueueSnapshot(sourceWorld);
    const auto cloned = source.CloneTo(destination);
    ASSERT_TRUE(cloned.IsErr());
    EXPECT_EQ(cloned.GetError().Code(), duct::ErrorCode::InvalidData);
    EXPECT_EQ(restored, 2);
    EXPECT_EQ(source.GetLightmaps(), sourceLightmaps.get());
    EXPECT_EQ(destination.GetLightmaps(), destinationLightmaps.get());
    EXPECT_EQ(destination.EntityCount(), 0U);
    EXPECT_TRUE(QueueSnapshot(destinationWorld).first.empty());
    EXPECT_TRUE(QueueSnapshot(destinationWorld).second.empty());
    for (std::size_t i = 0; i < roots.size(); ++i) {
        EXPECT_FALSE(destination.FindBySceneId(ids[i]));
        EXPECT_EQ(source.FindBySceneId(ids[i]), roots[i]);
        EXPECT_EQ(source.GetName(roots[i]), "Root " + std::to_string(i));
        EXPECT_EQ(source.FindByTag("root-" + std::to_string(i)), roots[i]);
        EXPECT_FALSE(destination.FindByTag("root-" + std::to_string(i)));
        EXPECT_EQ(sourceWorld.GetComponent<FailingRestoreComponent>(roots[i]).Unwrap().get().value,
                  i);
    }
    EXPECT_EQ(source.EntityCount(), 3U);
    EXPECT_EQ(QueueSnapshot(sourceWorld), before);
}

} // namespace

TEST(SceneSubtreeSnapshot, LocalLightShadowFieldsSurviveSubtreeRestoreAndPlayClone) {
    using namespace duct;
    ecs::World backing;
    scene::World authored(backing);
    Initialize(authored);
    const auto entity = authored.CreateEntity().Unwrap();
    const auto id = *authored.GetSceneId(entity);
    const auto add = [&]<typename Light>() {
        ASSERT_TRUE(backing
                        .AddComponent<Light>(entity, Light{.baked = true,
                                                           .castsShadow = true,
                                                           .shadowDepthBias = 4.0F,
                                                           .shadowNormalOffset = 0.0F})
                        .IsOk());
    };
    add.operator()<scene::PointLight>();
    add.operator()<scene::SpotLight>();
    add.operator()<scene::RectangleLight>();
    auto snapshot = authored.CaptureSubtree(entity);
    ASSERT_TRUE(snapshot.IsOk()) << FormatError(snapshot.GetError());
    ASSERT_TRUE(authored.DestroyEntity(entity).IsOk());
    ASSERT_TRUE(authored.RestoreSubtree(snapshot.Unwrap()).IsOk());
    ecs::World runtime;
    scene::World play(runtime);
    Initialize(play);
    const auto cloned = authored.CloneTo(play);
    ASSERT_TRUE(cloned.IsOk()) << FormatError(cloned.GetError());
    for (const auto* scene : {&authored, &play}) {
        const auto restored = scene->FindBySceneId(id);
        ASSERT_TRUE(restored);
        const auto check = [&]<typename Light>() {
            const auto* light = scene->GetWorld().TryGetComponent<Light>(*restored);
            ASSERT_NE(light, nullptr);
            EXPECT_TRUE(light->baked);
            EXPECT_TRUE(light->castsShadow);
            EXPECT_FLOAT_EQ(light->shadowDepthBias, 4.0F);
            EXPECT_FLOAT_EQ(light->shadowNormalOffset, 0.0F);
        };
        check.operator()<scene::PointLight>();
        check.operator()<scene::SpotLight>();
        check.operator()<scene::RectangleLight>();
    }
}

TEST(SceneSubtreeSnapshot, CloneAndDeleteUndoRetainGroupsButCopyDoesNotJoinSets) {
    using namespace duct;
    ecs::World storage;
    scene::World world(storage);
    ASSERT_TRUE(world.InitializeSnapshotCodecs().IsOk());
    const auto other = world.CreateEntity().Unwrap();
    const auto root = world.CreateEntity().Unwrap();
    const auto child = world.CreateEntity().Unwrap();
    ASSERT_TRUE(world.SetParent(child, root).IsOk());
    const auto rootId = *world.GetSceneId(root);
    const auto childId = *world.GetSceneId(child);
    const auto otherId = *world.GetSceneId(other);
    const auto layer = world.CreateLayer("Lighting", {4, 5, 6}).Unwrap();
    ASSERT_TRUE(world.SetEntityLayer(rootId, layer).IsOk());
    ASSERT_TRUE(world.SetLayerFlags(layer, true, true).IsOk());
    const std::array members{childId, otherId, rootId};
    const auto set = world.CreateSelectionSet("Rig", members).Unwrap();

    ecs::World cloneStorage;
    scene::World clone(cloneStorage);
    ASSERT_TRUE(world.CloneTo(clone).IsOk());
    EXPECT_EQ(clone.GetEntityLayer(rootId), layer);
    EXPECT_TRUE(clone.FindLayer(layer)->hidden);
    EXPECT_TRUE(clone.FindLayer(layer)->locked);
    EXPECT_EQ(clone.FindSelectionSet(set)->members, (std::vector{childId, otherId, rootId}));

    auto snapshot = world.CaptureSubtree(root);
    ASSERT_TRUE(snapshot.IsOk());
    ASSERT_TRUE(world.DestroyEntity(root).IsOk());
    EXPECT_EQ(world.FindSelectionSet(set)->members, (std::vector{otherId}));
    ASSERT_TRUE(world.RestoreSubtree(snapshot.Unwrap()).IsOk());
    EXPECT_EQ(world.GetEntityLayer(rootId), layer);
    EXPECT_EQ(world.FindSelectionSet(set)->members, (std::vector{childId, otherId, rootId}));

    const auto duplicateRootId = core::GenerateSceneEntityIdV4();
    const scene::SubtreeIdentityMap copy{{rootId, {duplicateRootId}},
                                         {childId, {core::GenerateSceneEntityIdV4()}}};
    ASSERT_TRUE(world.RestoreSubtreeWithIds(snapshot.Unwrap(), copy, {}).IsOk());
    EXPECT_EQ(world.GetEntityLayer(duplicateRootId), layer);
    EXPECT_EQ(world.FindSelectionSet(set)->members, (std::vector{childId, otherId, rootId}));
}
