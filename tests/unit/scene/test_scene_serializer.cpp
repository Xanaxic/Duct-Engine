#include "engine/core/identity/asset_id.h"
#include "engine/core/identity/scene_entity_id.h"
#include "engine/core/math/epsilon.h"
#include "engine/core/reflection/type_registry.h"
#include "engine/ecs/world.h"
#include "engine/scene/components/environment.h"
#include "engine/scene/components/light.h"
#include "engine/scene/components/mesh_renderer.h"
#include "engine/scene/components/scene_id.h"
#include "engine/scene/components/transform.h"
#include "engine/scene/scene_serializer.h"
#include "engine/scene/scene_world.h"
#include "engine/serialization/binary_writer.h"

#include <cstddef>
#include <cstdint>
#include <gtest/gtest.h>
#include <initializer_list>
#include <vector>

using namespace duct;

namespace {

constexpr std::uint32_t kCurrentSceneVersion = 5;

auto FloatEq(float a, float b) -> bool {
    return duct::math::NearlyEqual(a, b, 0.0001F, 0.0001F);
}

void AppendU32Le(std::vector<std::byte>& data, std::uint32_t value) {
    data.push_back(static_cast<std::byte>(value & 0xFFU));
    data.push_back(static_cast<std::byte>((value >> 8U) & 0xFFU));
    data.push_back(static_cast<std::byte>((value >> 16U) & 0xFFU));
    data.push_back(static_cast<std::byte>((value >> 24U) & 0xFFU));
}

auto MakeBytes(std::initializer_list<unsigned char> vals) -> std::vector<std::byte> {
    std::vector<std::byte> result;
    for (auto v : vals) {
        result.push_back(static_cast<std::byte>(v));
    }
    return result;
}

auto MakeSceneHeader(std::uint32_t version, std::uint32_t entityCount,
                     std::uint32_t transformSectionSize) -> std::vector<std::byte> {
    std::vector<std::byte> data;
    AppendU32Le(data, 0x304E4353U);
    AppendU32Le(data, version);
    AppendU32Le(data, entityCount);
    AppendU32Le(data, transformSectionSize);
    return data;
}

auto ReadU32Le(const std::vector<std::byte>& data, std::size_t at) -> std::uint32_t {
    return static_cast<std::uint32_t>(data[at]) | (static_cast<std::uint32_t>(data[at + 1]) << 8) |
           (static_cast<std::uint32_t>(data[at + 2]) << 16) |
           (static_cast<std::uint32_t>(data[at + 3]) << 24);
}

auto FindMetadataOffset(const std::vector<std::byte>& data) -> std::size_t {
    const auto entityCount = static_cast<std::size_t>(ReadU32Le(data, 8));
    const auto transformSectionSize = static_cast<std::size_t>(ReadU32Le(data, 12));

    std::size_t offset = 16 + entityCount * 16 + transformSectionSize;
    for (int section = 0; section < 3; ++section) {
        const auto sectionSize = static_cast<std::size_t>(ReadU32Le(data, offset));
        offset += sizeof(std::uint32_t) + sectionSize;
    }
    return offset;
}

} // namespace

TEST(SceneSerializer, SaveLoadEmptyScene) {
    core::TypeRegistry typeRegistry;
    ecs::World world;
    scene::SceneWorld sceneWorld(world);
    scene::SceneSerializer serializer(typeRegistry);

    auto saveResult = serializer.Save(sceneWorld);
    ASSERT_TRUE(saveResult.IsOk());
    auto data = saveResult.Unwrap();

    // Load into fresh world
    ecs::World world2;
    scene::SceneWorld sceneWorld2(world2);
    auto loadResult = serializer.Load(sceneWorld2, data);
    ASSERT_TRUE(loadResult.IsOk());
}

TEST(SceneSerializer, SaveLoadOneEntity) {
    core::TypeRegistry typeRegistry;
    ecs::World world;
    scene::SceneWorld sceneWorld(world);
    scene::SceneSerializer serializer(typeRegistry);

    auto e = sceneWorld.CreateEntity().Unwrap();
    auto& t = world.GetComponent<scene::Transform>(e).Unwrap().get();
    t.position = duct::math::float3{1.0F, 2.0F, 3.0F};

    auto saveResult = serializer.Save(sceneWorld);
    ASSERT_TRUE(saveResult.IsOk());
    auto data = saveResult.Unwrap();

    ecs::World world2;
    scene::SceneWorld sceneWorld2(world2);
    ASSERT_TRUE(serializer.Load(sceneWorld2, data).IsOk());

    std::size_t found = 0;
    world2.ForEachEntityWith<const scene::Transform>(
        [&](ecs::EntityHandle /*entity*/, const scene::Transform& loaded) {
            ++found;
            ASSERT_TRUE(FloatEq(loaded.position.x, 1.0F));
            ASSERT_TRUE(FloatEq(loaded.position.y, 2.0F));
            ASSERT_TRUE(FloatEq(loaded.position.z, 3.0F));
        });
    ASSERT_TRUE(found == 1);
}

TEST(SceneSerializer, SaveLoadNamedEntity) {
    core::TypeRegistry typeRegistry;
    ecs::World world;
    scene::SceneWorld sceneWorld(world);
    scene::SceneSerializer serializer(typeRegistry);

    auto e = sceneWorld.CreateEntity().Unwrap();
    ASSERT_TRUE(sceneWorld.SetName(e, "TestEntity").IsOk());

    auto saveResult = serializer.Save(sceneWorld);
    ASSERT_TRUE(saveResult.IsOk());
    auto data = saveResult.Unwrap();

    ecs::World world2;
    scene::SceneWorld sceneWorld2(world2);
    ASSERT_TRUE(serializer.Load(sceneWorld2, data).IsOk());

    auto names = sceneWorld2.FindByName("TestEntity");
    ASSERT_TRUE(names.size() == 1);
}

TEST(SceneSerializer, SaveLoadParentChild) {
    core::TypeRegistry typeRegistry;
    ecs::World world;
    scene::SceneWorld sceneWorld(world);
    scene::SceneSerializer serializer(typeRegistry);

    auto parent = sceneWorld.CreateEntity().Unwrap();
    auto child = sceneWorld.CreateEntity().Unwrap();
    ASSERT_TRUE(sceneWorld.SetName(parent, "Parent").IsOk());
    ASSERT_TRUE(sceneWorld.SetName(child, "Child").IsOk());
    ASSERT_TRUE(sceneWorld.SetParent(child, parent).IsOk());

    auto saveResult = serializer.Save(sceneWorld);
    ASSERT_TRUE(saveResult.IsOk());
    auto data = saveResult.Unwrap();

    ecs::World world2;
    scene::SceneWorld sceneWorld2(world2);
    ASSERT_TRUE(serializer.Load(sceneWorld2, data).IsOk());

    // Verify parent-child relationship survives save/load
    auto loadedParents = sceneWorld2.FindByName("Parent");
    ASSERT_TRUE(loadedParents.size() == 1);
    auto loadedChildren = sceneWorld2.FindByName("Child");
    ASSERT_TRUE(loadedChildren.size() == 1);

    auto loadedParent = loadedParents[0];
    auto loadedChild = loadedChildren[0];

    auto gotParent = sceneWorld2.GetParent(loadedChild);
    ASSERT_TRUE(gotParent.has_value());
    ASSERT_TRUE(gotParent.value() == loadedParent);

    auto children = sceneWorld2.GetChildren(loadedParent);
    ASSERT_TRUE(children.size() == 1);
    ASSERT_TRUE(children[0] == loadedChild);
}

TEST(SceneSerializer, SaveLoadTag) {
    core::TypeRegistry typeRegistry;
    ecs::World world;
    scene::SceneWorld sceneWorld(world);
    scene::SceneSerializer serializer(typeRegistry);

    auto e = sceneWorld.CreateEntity().Unwrap();
    ASSERT_TRUE(sceneWorld.SetTag(e, "MainCamera").IsOk());

    auto saveResult = serializer.Save(sceneWorld);
    ASSERT_TRUE(saveResult.IsOk());
    auto data = saveResult.Unwrap();

    ecs::World world2;
    scene::SceneWorld sceneWorld2(world2);
    ASSERT_TRUE(serializer.Load(sceneWorld2, data).IsOk());

    auto found = sceneWorld2.FindByTag("MainCamera");
    ASSERT_TRUE(found.has_value());
}

TEST(SceneSerializer, BadMagicReturnsError) {
    core::TypeRegistry typeRegistry;
    ecs::World world;
    scene::SceneWorld sceneWorld(world);
    scene::SceneSerializer serializer(typeRegistry);

    auto data = MakeBytes({0xFF, 0xFF, 0xFF, 0xFF, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
                           0x00, 0x00, 0x00, 0x00});

    auto result = serializer.Load(sceneWorld, data);
    ASSERT_TRUE(result.IsErr());
    ASSERT_TRUE(result.GetError().Code() == ErrorCode::InvalidData);
}

TEST(SceneSerializer, NonCurrentVersionReturnsSchemaMismatch) {
    core::TypeRegistry typeRegistry;
    ecs::World world;
    scene::SceneWorld sceneWorld(world);
    scene::SceneSerializer serializer(typeRegistry);

    auto data = MakeSceneHeader(kCurrentSceneVersion + 1U, 0, 0);

    auto result = serializer.Load(sceneWorld, data);
    ASSERT_TRUE(result.IsErr());
    ASSERT_TRUE(result.GetError().Code() == ErrorCode::SchemaVersionMismatch);
}

TEST(SceneSerializer, TruncatedHeaderReturnsError) {
    core::TypeRegistry typeRegistry;
    ecs::World world;
    scene::SceneWorld sceneWorld(world);
    scene::SceneSerializer serializer(typeRegistry);

    auto data = MakeBytes({0x53, 0x43}); // Only 2 bytes
    auto result = serializer.Load(sceneWorld, data);
    ASSERT_TRUE(result.IsErr());
}

TEST(SceneSerializer, TruncatedSceneIdTableReturnsError) {
    core::TypeRegistry typeRegistry;
    ecs::World world;
    scene::SceneWorld sceneWorld(world);
    scene::SceneSerializer serializer(typeRegistry);

    auto data = MakeSceneHeader(kCurrentSceneVersion, 0xFFFFFFFFU, 0);

    auto result = serializer.Load(sceneWorld, data);
    ASSERT_TRUE(result.IsErr());
    ASSERT_TRUE(result.GetError().Code() == ErrorCode::InvalidData);
    ASSERT_TRUE(world.GetEntityCount() == 0);
}

TEST(SceneSerializer, LoadIntoNonEmptyWorldReturnsError) {
    core::TypeRegistry typeRegistry;
    ecs::World world;
    scene::SceneWorld sceneWorld(world);
    scene::SceneSerializer serializer(typeRegistry);

    // Add an entity first
    (void)sceneWorld.CreateEntity().Unwrap();

    auto data = MakeSceneHeader(kCurrentSceneVersion, 0, 0);
    auto result = serializer.Load(sceneWorld, data);
    ASSERT_TRUE(result.IsErr());
    ASSERT_TRUE(result.GetError().Code() == ErrorCode::InvalidData);
    ASSERT_TRUE(std::string(result.GetError().Message()).find("requires an empty world") !=
                std::string::npos);
}

TEST(SceneSerializer, SaveRejectsRawTransformWithoutSceneId) {
    core::TypeRegistry typeRegistry;
    ecs::World world;
    scene::SceneWorld sceneWorld(world);
    scene::SceneSerializer serializer(typeRegistry);

    auto rawEntity = world.CreateEntity();
    ASSERT_TRUE(world.AddComponent<scene::Transform>(rawEntity).IsOk());

    auto saveResult = serializer.Save(sceneWorld);
    ASSERT_TRUE(saveResult.IsErr());
    ASSERT_TRUE(saveResult.GetError().Code() == ErrorCode::InvalidData);
    ASSERT_TRUE(std::string(saveResult.GetError().Message()).find("missing SceneId") != std::string::npos);
}

TEST(SceneSerializer, FailedLoadLeavesWorldEmpty) {
    core::TypeRegistry typeRegistry;
    ecs::World world;
    scene::SceneWorld sceneWorld(world);
    scene::SceneSerializer serializer(typeRegistry);

    (void)sceneWorld.CreateEntity().Unwrap();
    auto saveResult = serializer.Save(sceneWorld);
    ASSERT_TRUE(saveResult.IsOk());
    auto data = saveResult.Unwrap();
    data.pop_back(); // Remove metadata flags after a valid transform section.

    ecs::World loadWorld;
    scene::SceneWorld loadSceneWorld(loadWorld);
    auto result = serializer.Load(loadSceneWorld, data);
    ASSERT_TRUE(result.IsErr());
    ASSERT_TRUE(loadWorld.GetEntityCount() == 0);
    ASSERT_TRUE(loadSceneWorld.GetSceneEntityCount() == 0);
}

TEST(SceneSerializer, SaveLoadMeshRendererRoundtrip) {
    core::TypeRegistry typeRegistry;
    ecs::World world;
    scene::SceneWorld sceneWorld(world);
    scene::SceneSerializer serializer(typeRegistry);

    auto e = sceneWorld.CreateEntity().Unwrap();
    auto addResult = world.AddComponent<scene::MeshRenderer>(e);
    ASSERT_TRUE(addResult.IsOk());
    auto& mr = addResult.Unwrap().get();
    mr.meshRef.assetId = core::AssetId{100, 200};
    mr.materialRef.assetId = core::AssetId{300, 400};
    mr.visible = false;

    auto saveResult = serializer.Save(sceneWorld);
    ASSERT_TRUE(saveResult.IsOk());
    auto data = saveResult.Unwrap();

    ecs::World world2;
    scene::SceneWorld sceneWorld2(world2);
    ASSERT_TRUE(serializer.Load(sceneWorld2, data).IsOk());

    std::size_t found = 0;
    world2.ForEachEntityWith<const scene::MeshRenderer>(
        [&](ecs::EntityHandle, const scene::MeshRenderer& loaded) {
            ++found;
            ASSERT_TRUE((loaded.meshRef.assetId == core::AssetId{100, 200}));
            ASSERT_TRUE((loaded.materialRef.assetId == core::AssetId{300, 400}));
            ASSERT_TRUE(loaded.visible == false);
            ASSERT_TRUE(loaded.meshRef.GetCachedHandle().IsNull());
        });
    ASSERT_TRUE(found == 1);
}

TEST(SceneSerializer, SaveLoadMixedMeshRendererPresence) {
    core::TypeRegistry typeRegistry;
    ecs::World world;
    scene::SceneWorld sceneWorld(world);
    scene::SceneSerializer serializer(typeRegistry);

    auto e1 = sceneWorld.CreateEntity().Unwrap();
    ASSERT_TRUE(sceneWorld.SetName(e1, "WithMR").IsOk());
    auto addResult = world.AddComponent<scene::MeshRenderer>(e1);
    ASSERT_TRUE(addResult.IsOk());
    addResult.Unwrap().get().meshRef.assetId = core::AssetId{7, 7};

    auto e2 = sceneWorld.CreateEntity().Unwrap();
    ASSERT_TRUE(sceneWorld.SetName(e2, "WithoutMR").IsOk());
    // No MeshRenderer

    auto saveResult = serializer.Save(sceneWorld);
    ASSERT_TRUE(saveResult.IsOk());
    auto data = saveResult.Unwrap();

    ecs::World world2;
    scene::SceneWorld sceneWorld2(world2);
    ASSERT_TRUE(serializer.Load(sceneWorld2, data).IsOk());

    auto with = sceneWorld2.FindByName("WithMR");
    ASSERT_TRUE(with.size() == 1);
    auto* mr = world2.TryGetComponent<scene::MeshRenderer>(with[0]);
    ASSERT_TRUE(mr != nullptr);
    ASSERT_TRUE((mr->meshRef.assetId == core::AssetId{7, 7}));

    auto without = sceneWorld2.FindByName("WithoutMR");
    ASSERT_TRUE(without.size() == 1);
    auto* noMR = world2.TryGetComponent<scene::MeshRenderer>(without[0]);
    ASSERT_TRUE(noMR == nullptr);
}

TEST(SceneSerializer, SaveLoadDirectionalLightRoundtrip) {
    core::TypeRegistry typeRegistry;
    ecs::World world;
    scene::SceneWorld sceneWorld(world);
    scene::SceneSerializer serializer(typeRegistry);

    auto e = sceneWorld.CreateEntity().Unwrap();
    auto addResult = world.AddComponent<scene::DirectionalLight>(e);
    ASSERT_TRUE(addResult.IsOk());
    auto& light = addResult.Unwrap().get();
    light.directionTowardLight = duct::math::float3{0.0F, -1.0F, 0.25F};
    light.color = duct::math::float3{0.7F, 0.8F, 1.0F};
    light.intensity = 2.5F;
    light.ambientStrength = 0.05F;

    auto saveResult = serializer.Save(sceneWorld);
    ASSERT_TRUE(saveResult.IsOk());
    auto data = saveResult.Unwrap();

    ecs::World world2;
    scene::SceneWorld sceneWorld2(world2);
    ASSERT_TRUE(serializer.Load(sceneWorld2, data).IsOk());

    std::size_t found = 0;
    world2.ForEachEntityWith<const scene::DirectionalLight>(
        [&](ecs::EntityHandle, const scene::DirectionalLight& loaded) {
            ++found;
            ASSERT_TRUE(
                duct::math::NearlyEqual(loaded.directionTowardLight, light.directionTowardLight));
            ASSERT_TRUE(duct::math::NearlyEqual(loaded.color, light.color));
            ASSERT_TRUE(FloatEq(loaded.intensity, light.intensity));
            ASSERT_TRUE(FloatEq(loaded.ambientStrength, light.ambientStrength));
        });
    ASSERT_TRUE(found == 1);
}

TEST(SceneSerializer, SaveLoadMixedDirectionalLightPresence) {
    core::TypeRegistry typeRegistry;
    ecs::World world;
    scene::SceneWorld sceneWorld(world);
    scene::SceneSerializer serializer(typeRegistry);

    auto e1 = sceneWorld.CreateEntity().Unwrap();
    ASSERT_TRUE(sceneWorld.SetName(e1, "WithLight").IsOk());
    auto addResult = world.AddComponent<scene::DirectionalLight>(e1);
    ASSERT_TRUE(addResult.IsOk());
    addResult.Unwrap().get().intensity = 4.0F;

    auto e2 = sceneWorld.CreateEntity().Unwrap();
    ASSERT_TRUE(sceneWorld.SetName(e2, "WithoutLight").IsOk());

    auto saveResult = serializer.Save(sceneWorld);
    ASSERT_TRUE(saveResult.IsOk());
    auto data = saveResult.Unwrap();

    ecs::World world2;
    scene::SceneWorld sceneWorld2(world2);
    ASSERT_TRUE(serializer.Load(sceneWorld2, data).IsOk());

    auto with = sceneWorld2.FindByName("WithLight");
    ASSERT_TRUE(with.size() == 1);
    auto* loadedLight = world2.TryGetComponent<scene::DirectionalLight>(with[0]);
    ASSERT_TRUE(loadedLight != nullptr);
    ASSERT_TRUE(FloatEq(loadedLight->intensity, 4.0F));

    auto without = sceneWorld2.FindByName("WithoutLight");
    ASSERT_TRUE(without.size() == 1);
    auto* noLight = world2.TryGetComponent<scene::DirectionalLight>(without[0]);
    ASSERT_TRUE(noLight == nullptr);
}

TEST(SceneSerializer, SaveLoadEnvironmentRoundtrip) {
    core::TypeRegistry typeRegistry;
    ecs::World world;
    scene::SceneWorld sceneWorld(world);
    scene::SceneSerializer serializer(typeRegistry);

    auto e = sceneWorld.CreateEntity().Unwrap();
    auto addResult = world.AddComponent<scene::EnvironmentComponent>(e);
    ASSERT_TRUE(addResult.IsOk());
    auto& environment = addResult.Unwrap().get();
    environment.environment.assetId = core::AssetId{0xA0A0U, 0xB0B0U};
    environment.environment.CacheHandle({55, 6});
    environment.isActive = false;

    auto saveResult = serializer.Save(sceneWorld);
    ASSERT_TRUE(saveResult.IsOk());
    auto data = saveResult.Unwrap();

    ecs::World world2;
    scene::SceneWorld sceneWorld2(world2);
    ASSERT_TRUE(serializer.Load(sceneWorld2, data).IsOk());

    std::size_t found = 0;
    world2.ForEachEntityWith<const scene::EnvironmentComponent>(
        [&](ecs::EntityHandle, const scene::EnvironmentComponent& loaded) {
            ++found;
            ASSERT_TRUE((loaded.environment.assetId == core::AssetId{0xA0A0U, 0xB0B0U}));
            ASSERT_TRUE(loaded.environment.GetCachedHandle().IsNull());
            ASSERT_TRUE(!loaded.isActive);
        });
    ASSERT_TRUE(found == 1);
}

TEST(SceneSerializer, CorruptedMeshSectionCleansUp) {
    core::TypeRegistry typeRegistry;
    ecs::World world;
    scene::SceneWorld sceneWorld(world);
    scene::SceneSerializer serializer(typeRegistry);

    auto e = sceneWorld.CreateEntity().Unwrap();
    auto addResult = world.AddComponent<scene::MeshRenderer>(e);
    ASSERT_TRUE(addResult.IsOk());

    auto saveResult = serializer.Save(sceneWorld);
    ASSERT_TRUE(saveResult.IsOk());
    auto data = saveResult.Unwrap();

    // Truncate the data so the mesh section is incomplete
    data.resize(data.size() - 10); // remove some bytes from the end

    ecs::World loadWorld;
    scene::SceneWorld loadSceneWorld(loadWorld);
    auto result = serializer.Load(loadSceneWorld, data);
    ASSERT_TRUE(result.IsErr());
    ASSERT_TRUE(loadWorld.GetEntityCount() == 0); // cleanup worked
    ASSERT_TRUE(loadSceneWorld.GetSceneEntityCount() == 0);
}

TEST(SceneSerializer, CorruptedDirectionalLightSectionReturnsError) {
    core::TypeRegistry typeRegistry;
    ecs::World world;
    scene::SceneWorld sceneWorld(world);
    scene::SceneSerializer serializer(typeRegistry);

    auto e = sceneWorld.CreateEntity().Unwrap();
    auto addResult = world.AddComponent<scene::DirectionalLight>(e);
    ASSERT_TRUE(addResult.IsOk());

    auto saveResult = serializer.Save(sceneWorld);
    ASSERT_TRUE(saveResult.IsOk());
    auto data = saveResult.Unwrap();
    data.resize(data.size() - 8);

    ecs::World loadWorld;
    scene::SceneWorld loadSceneWorld(loadWorld);
    auto result = serializer.Load(loadSceneWorld, data);
    ASSERT_TRUE(result.IsErr());
    ASSERT_TRUE(loadWorld.GetEntityCount() == 0);
    ASSERT_TRUE(loadSceneWorld.GetSceneEntityCount() == 0);
}

TEST(SceneSerializer, SceneEntityIdStableAcrossSaveLoad) {
    core::TypeRegistry typeRegistry;
    ecs::World world;
    scene::SceneWorld sceneWorld(world);
    scene::SceneSerializer serializer(typeRegistry);

    auto e1 = sceneWorld.CreateEntity().Unwrap();
    auto e2 = sceneWorld.CreateEntity().Unwrap();
    auto id1 = sceneWorld.GetSceneId(e1);
    auto id2 = sceneWorld.GetSceneId(e2);
    ASSERT_TRUE(id1.has_value());
    ASSERT_TRUE(id2.has_value());
    ASSERT_TRUE(id1.value() != id2.value());

    auto saveResult = serializer.Save(sceneWorld);
    ASSERT_TRUE(saveResult.IsOk());
    auto data = saveResult.Unwrap();

    ecs::World world2;
    scene::SceneWorld sceneWorld2(world2);
    ASSERT_TRUE(serializer.Load(sceneWorld2, data).IsOk());

    // The persistent ids survive the round trip and resolve to live entities.
    auto found1 = sceneWorld2.FindBySceneId(id1.value());
    auto found2 = sceneWorld2.FindBySceneId(id2.value());
    ASSERT_TRUE(found1.has_value());
    ASSERT_TRUE(found2.has_value());
    ASSERT_TRUE(sceneWorld2.GetSceneId(found1.value()).value() == id1.value());
    ASSERT_TRUE(sceneWorld2.GetSceneId(found2.value()).value() == id2.value());
}

TEST(SceneSerializer, ParentLinkResolvesBySceneId) {
    core::TypeRegistry typeRegistry;
    ecs::World world;
    scene::SceneWorld sceneWorld(world);
    scene::SceneSerializer serializer(typeRegistry);

    auto parent = sceneWorld.CreateEntity().Unwrap();
    auto child = sceneWorld.CreateEntity().Unwrap();
    ASSERT_TRUE(sceneWorld.SetParent(child, parent).IsOk());
    auto parentId = sceneWorld.GetSceneId(parent).value();
    auto childId = sceneWorld.GetSceneId(child).value();

    auto saveResult = serializer.Save(sceneWorld);
    ASSERT_TRUE(saveResult.IsOk());
    auto data = saveResult.Unwrap();

    ecs::World world2;
    scene::SceneWorld sceneWorld2(world2);
    ASSERT_TRUE(serializer.Load(sceneWorld2, data).IsOk());

    // The child's resolved parent has the parent's persistent id, regardless of
    // record/creation order.
    auto loadedChild = sceneWorld2.FindBySceneId(childId);
    ASSERT_TRUE(loadedChild.has_value());
    auto gotParent = sceneWorld2.GetParent(loadedChild.value());
    ASSERT_TRUE(gotParent.has_value());
    ASSERT_TRUE(sceneWorld2.GetSceneId(gotParent.value()).value() == parentId);
}

TEST(SceneSerializer, NullSceneIdRejected) {
    core::TypeRegistry typeRegistry;
    ecs::World world;
    scene::SceneWorld sceneWorld(world);
    scene::SceneSerializer serializer(typeRegistry);

    (void)sceneWorld.CreateEntity().Unwrap();
    auto saveResult = serializer.Save(sceneWorld);
    ASSERT_TRUE(saveResult.IsOk());
    auto data = saveResult.Unwrap();

    // The id table starts right after the 16-byte header. Zero the first id.
    ASSERT_TRUE(data.size() >= 32);
    for (std::size_t i = 16; i < 32; ++i) {
        data[i] = static_cast<std::byte>(0);
    }

    ecs::World world2;
    scene::SceneWorld sceneWorld2(world2);
    auto result = serializer.Load(sceneWorld2, data);
    ASSERT_TRUE(result.IsErr());
    ASSERT_TRUE(result.GetError().Code() == ErrorCode::InvalidData);
    ASSERT_TRUE(world2.GetEntityCount() == 0);
}

TEST(SceneSerializer, DuplicateSceneIdRejected) {
    core::TypeRegistry typeRegistry;
    ecs::World world;
    scene::SceneWorld sceneWorld(world);
    scene::SceneSerializer serializer(typeRegistry);

    (void)sceneWorld.CreateEntity().Unwrap();
    (void)sceneWorld.CreateEntity().Unwrap();
    auto saveResult = serializer.Save(sceneWorld);
    ASSERT_TRUE(saveResult.IsOk());
    auto data = saveResult.Unwrap();

    // Two entities => two 16-byte ids after the header. Copy the first id over
    // the second to force a duplicate.
    ASSERT_TRUE(data.size() >= 48);
    for (std::size_t i = 0; i < 16; ++i) {
        data[32 + i] = data[16 + i];
    }

    ecs::World world2;
    scene::SceneWorld sceneWorld2(world2);
    auto result = serializer.Load(sceneWorld2, data);
    ASSERT_TRUE(result.IsErr());
    ASSERT_TRUE(result.GetError().Code() == ErrorCode::InvalidData);
    ASSERT_TRUE(world2.GetEntityCount() == 0);
}

TEST(SceneSerializer, SaveRejectsDuplicateSceneIds) {
    core::TypeRegistry typeRegistry;
    ecs::World world;
    scene::SceneWorld sceneWorld(world);
    scene::SceneSerializer serializer(typeRegistry);

    auto first = sceneWorld.CreateEntity().Unwrap();
    auto second = sceneWorld.CreateEntity().Unwrap();
    auto firstId = sceneWorld.GetSceneId(first);
    ASSERT_TRUE(firstId.has_value());

    auto& secondSceneId = world.GetComponent<scene::SceneId>(second).Unwrap().get();
    secondSceneId.value = firstId.value();

    auto saveResult = serializer.Save(sceneWorld);
    ASSERT_TRUE(saveResult.IsErr());
    ASSERT_TRUE(saveResult.GetError().Code() == ErrorCode::AlreadyExists);
}

TEST(SceneSerializer, LoadRebuildsStaleIndicesAfterDirectWorldClear) {
    core::TypeRegistry typeRegistry;
    ecs::World world;
    scene::SceneWorld sceneWorld(world);
    scene::SceneSerializer serializer(typeRegistry);

    auto entity = sceneWorld.CreateEntity().Unwrap();
    auto id = sceneWorld.GetSceneId(entity);
    ASSERT_TRUE(id.has_value());

    auto saveResult = serializer.Save(sceneWorld);
    ASSERT_TRUE(saveResult.IsOk());
    auto data = saveResult.Unwrap();

    world.Clear();
    ASSERT_TRUE(world.GetEntityCount() == 0);
    ASSERT_TRUE(!sceneWorld.FindBySceneId(id.value()).has_value());

    auto loadResult = serializer.Load(sceneWorld, data);
    ASSERT_TRUE(loadResult.IsOk());

    auto loaded = sceneWorld.FindBySceneId(id.value());
    ASSERT_TRUE(loaded.has_value());
    ASSERT_TRUE(world.IsEntityValid(loaded.value()));
}

TEST(SceneSerializer, UnknownMetadataFlagRejected) {
    core::TypeRegistry typeRegistry;
    ecs::World world;
    scene::SceneWorld sceneWorld(world);
    scene::SceneSerializer serializer(typeRegistry);

    (void)sceneWorld.CreateEntity().Unwrap();
    auto saveResult = serializer.Save(sceneWorld);
    ASSERT_TRUE(saveResult.IsOk());
    auto data = saveResult.Unwrap();

    auto metadataOffset = FindMetadataOffset(data);
    ASSERT_TRUE(metadataOffset < data.size());
    data[metadataOffset] = static_cast<std::byte>(0x80);

    ecs::World world2;
    scene::SceneWorld sceneWorld2(world2);
    auto result = serializer.Load(sceneWorld2, data);
    ASSERT_TRUE(result.IsErr());
    ASSERT_TRUE(result.GetError().Code() == ErrorCode::InvalidData);
    ASSERT_TRUE(world2.GetEntityCount() == 0);
    ASSERT_TRUE(sceneWorld2.GetSceneEntityCount() == 0);
}

TEST(SceneSerializer, GoldenCurrentLayoutRoundtrip) {
    core::TypeRegistry typeRegistry;
    scene::SceneSerializer serializer(typeRegistry);

    // A fixed SceneEntityId so the on-disk layout is fully deterministic. This
    // golden locks the current header + id-table layout against silent drift.
    const core::SceneEntityId kFixedId{0x0011223344556677ULL, 0x8899AABBCCDDEEFFULL};

    // Build a 1-entity buffer, then overwrite the random id table with the
    // fixed id (id table is the 16 bytes right after the 16-byte header).
    std::vector<std::byte> seed;
    {
        ecs::World world;
        scene::SceneWorld sceneWorld(world);
        (void)sceneWorld.CreateEntity().Unwrap();
        auto saveResult = serializer.Save(sceneWorld);
        ASSERT_TRUE(saveResult.IsOk());
        seed = saveResult.Unwrap();
    }
    ASSERT_TRUE(seed.size() >= 32);
    auto writeU64 = [&](std::size_t at, std::uint64_t v) {
        for (int i = 0; i < 8; ++i) {
            seed[at + static_cast<std::size_t>(i)] =
                static_cast<std::byte>((v >> (i * 8)) & 0xFFULL);
        }
    };
    writeU64(16, kFixedId.hi);
    writeU64(24, kFixedId.lo);

    // Load the fixed-id scene, then re-save: the round trip must preserve the id.
    ecs::World world2;
    scene::SceneWorld sceneWorld2(world2);
    ASSERT_TRUE(serializer.Load(sceneWorld2, seed).IsOk());
    ASSERT_TRUE(sceneWorld2.FindBySceneId(kFixedId).has_value());

    auto reSaveResult = serializer.Save(sceneWorld2);
    ASSERT_TRUE(reSaveResult.IsOk());
    auto golden = reSaveResult.Unwrap();
    ASSERT_TRUE(golden.size() >= 32);

    auto byteAt = [&](std::size_t at) { return static_cast<unsigned char>(golden[at]); };
    auto readU32 = [&](std::size_t at) -> std::uint32_t {
        return static_cast<std::uint32_t>(byteAt(at)) |
               (static_cast<std::uint32_t>(byteAt(at + 1)) << 8) |
               (static_cast<std::uint32_t>(byteAt(at + 2)) << 16) |
               (static_cast<std::uint32_t>(byteAt(at + 3)) << 24);
    };

    // Header layout: magic "SCN0", current version, entityCount 1.
    ASSERT_TRUE(readU32(0) == 0x304E4353U);
    ASSERT_TRUE(readU32(4) == kCurrentSceneVersion);
    ASSERT_TRUE(readU32(8) == 1U);

    // Id table: the fixed id, little-endian hi then lo, at offset 16.
    for (int i = 0; i < 8; ++i) {
        ASSERT_TRUE(byteAt(16 + static_cast<std::size_t>(i)) ==
                    static_cast<unsigned char>((kFixedId.hi >> (i * 8)) & 0xFFULL));
        ASSERT_TRUE(byteAt(24 + static_cast<std::size_t>(i)) ==
                    static_cast<unsigned char>((kFixedId.lo >> (i * 8)) & 0xFFULL));
    }
}
