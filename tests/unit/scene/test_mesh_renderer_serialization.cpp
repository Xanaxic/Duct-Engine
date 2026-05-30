#include "engine/core/identity/asset_id.h"
#include "engine/core/reflection/type_registry.h"
#include "engine/ecs/world.h"
#include "engine/scene/components/mesh_renderer.h"
#include "engine/scene/components/transform.h"
#include "engine/scene/scene_serializer.h"
#include "engine/scene/scene_world.h"
#include "engine/serialization/binary_reader.h"
#include "engine/serialization/binary_writer.h"

#include <cassert>
#include <cstddef>

static void TestMeshRendererBinaryRoundtrip() {
    duct::core::TypeRegistry typeRegistry;
    duct::serial::ReflectionRegistry refReg(typeRegistry);
    assert(duct::scene::MeshRenderer::RegisterReflection(refReg).IsOk());

    duct::scene::MeshRenderer original;
    original.meshRef.assetId = duct::core::AssetId{100, 200};
    original.materialRef.assetId = duct::core::AssetId{300, 400};
    original.visible = false;

    // Write
    duct::serial::BinaryWriter writer(typeRegistry);
    writer.BeginDocument();
    assert(writer.WriteObject(&original, duct::scene::MeshRenderer::StaticTypeHash()).IsOk());
    auto blob = writer.EndDocument();
    assert(!blob.empty());

    // Read
    duct::serial::BinaryReader reader(typeRegistry);
    assert(reader.BeginDocument(blob).IsOk());
    duct::scene::MeshRenderer loaded;
    assert(reader.ReadObject(&loaded, duct::scene::MeshRenderer::StaticTypeHash()).IsOk());
    assert(reader.ValidateChecksum().IsOk());

    assert((loaded.meshRef.assetId == duct::core::AssetId{100, 200}));
    assert((loaded.materialRef.assetId == duct::core::AssetId{300, 400}));
    assert(loaded.visible == false);
}

static void TestMeshRendererCacheNotSerialized() {
    duct::core::TypeRegistry typeRegistry;
    duct::serial::ReflectionRegistry refReg(typeRegistry);
    assert(duct::scene::MeshRenderer::RegisterReflection(refReg).IsOk());

    duct::scene::MeshRenderer original;
    original.meshRef.assetId = duct::core::AssetId{1, 1};
    original.meshRef.CacheHandle({42, 5}); // set cache on meshRef
    original.materialRef.assetId = duct::core::AssetId{2, 2};
    original.materialRef.CacheHandle({99, 7}); // set cache on materialRef too

    duct::serial::BinaryWriter writer(typeRegistry);
    writer.BeginDocument();
    assert(writer.WriteObject(&original, duct::scene::MeshRenderer::StaticTypeHash()).IsOk());
    auto blob = writer.EndDocument();

    duct::serial::BinaryReader reader(typeRegistry);
    assert(reader.BeginDocument(blob).IsOk());
    duct::scene::MeshRenderer loaded;
    assert(reader.ReadObject(&loaded, duct::scene::MeshRenderer::StaticTypeHash()).IsOk());

    // AssetIds should survive, but both caches must be null (cleared by memset in ReadPropertyValue)
    assert((loaded.meshRef.assetId == duct::core::AssetId{1, 1}));
    assert(loaded.meshRef.GetCachedHandle().IsNull());
    assert((loaded.materialRef.assetId == duct::core::AssetId{2, 2}));
    assert(loaded.materialRef.GetCachedHandle().IsNull());
}

static void TestSceneSaveLoadWithMeshRenderer() {
    duct::core::TypeRegistry typeRegistry;
    duct::ecs::World world;
    duct::scene::SceneWorld sceneWorld(world);
    duct::scene::SceneSerializer serializer(typeRegistry);

    auto e = sceneWorld.CreateEntity();
    auto& t = world.GetComponent<duct::scene::Transform>(e).Unwrap().get();
    t.position = duct::math::float3{1.0f, 2.0f, 3.0f};

    auto addResult = world.AddComponent<duct::scene::MeshRenderer>(e);
    assert(addResult.IsOk());
    auto& mr = addResult.Unwrap().get();
    mr.meshRef.assetId = duct::core::AssetId{10, 20};
    mr.materialRef.assetId = duct::core::AssetId{30, 40};
    mr.visible = false;

    auto saveResult = serializer.Save(sceneWorld);
    assert(saveResult.IsOk());
    auto data = saveResult.Unwrap();

    duct::ecs::World world2;
    duct::scene::SceneWorld sceneWorld2(world2);
    assert(serializer.Load(sceneWorld2, data).IsOk());

    std::size_t found = 0;
    world2.ForEachEntityWith<const duct::scene::Transform>(
        [&](duct::ecs::EntityHandle entity, const duct::scene::Transform& loaded) {
            ++found;
            assert(loaded.position.x == 1.0f);
            assert(loaded.position.y == 2.0f);
            assert(loaded.position.z == 3.0f);

            auto* loadedMR = world2.TryGetComponent<duct::scene::MeshRenderer>(entity);
            assert(loadedMR != nullptr);
            assert((loadedMR->meshRef.assetId == duct::core::AssetId{10, 20}));
            assert((loadedMR->materialRef.assetId == duct::core::AssetId{30, 40}));
            assert(loadedMR->visible == false);
            // Cache should be null after deserialization
            assert(loadedMR->meshRef.GetCachedHandle().IsNull());
            assert(loadedMR->materialRef.GetCachedHandle().IsNull());
        });
    assert(found == 1);
}

static void TestSceneSaveLoadMixedEntities() {
    duct::core::TypeRegistry typeRegistry;
    duct::ecs::World world;
    duct::scene::SceneWorld sceneWorld(world);
    duct::scene::SceneSerializer serializer(typeRegistry);

    // Entity 1: has MeshRenderer
    auto e1 = sceneWorld.CreateEntity();
    auto addResult = world.AddComponent<duct::scene::MeshRenderer>(e1);
    assert(addResult.IsOk());
    addResult.Unwrap().get().meshRef.assetId = duct::core::AssetId{1, 0};

    // Entity 2: no MeshRenderer
    auto e2 = sceneWorld.CreateEntity();
    assert(sceneWorld.SetName(e2, "NoRenderer").IsOk());

    auto saveResult = serializer.Save(sceneWorld);
    assert(saveResult.IsOk());
    auto data = saveResult.Unwrap();

    duct::ecs::World world2;
    duct::scene::SceneWorld sceneWorld2(world2);
    assert(serializer.Load(sceneWorld2, data).IsOk());

    // Verify
    auto names = sceneWorld2.FindByName("NoRenderer");
    assert(names.size() == 1);
    auto* mr2 = world2.TryGetComponent<duct::scene::MeshRenderer>(names[0]);
    assert(mr2 == nullptr); // should NOT have MeshRenderer

    // Count MeshRenderers
    std::size_t mrCount = 0;
    world2.ForEachEntityWith<const duct::scene::MeshRenderer>(
        [&](duct::ecs::EntityHandle, const duct::scene::MeshRenderer& loadedMR) {
            ++mrCount;
            assert((loadedMR.meshRef.assetId == duct::core::AssetId{1, 0}));
        });
    assert(mrCount == 1);
}

static void TestV1LoadSkipsMeshRenderer() {
    duct::core::TypeRegistry typeRegistry;

    // Register Transform reflection for BinaryWriter.
    duct::serial::ReflectionRegistry refReg(typeRegistry);
    assert(duct::scene::Transform::RegisterReflection(refReg).IsOk());

    // Produce a valid BinaryWriter blob for an empty transform section.
    duct::serial::BinaryWriter transformWriter(typeRegistry);
    transformWriter.BeginDocument();
    auto transformData = transformWriter.EndDocument();

    // Craft a v1 file: header + valid transform blob, no MeshRenderer section.
    std::vector<std::byte> data;
    auto pushU32 = [&](std::uint32_t v) {
        data.push_back(static_cast<std::byte>(v & 0xFF));
        data.push_back(static_cast<std::byte>((v >> 8) & 0xFF));
        data.push_back(static_cast<std::byte>((v >> 16) & 0xFF));
        data.push_back(static_cast<std::byte>((v >> 24) & 0xFF));
    };
    pushU32(0x304E4353);                                       // magic "SCN0"
    pushU32(1);                                                // version = 1
    pushU32(0);                                                // entityCount = 0
    pushU32(static_cast<std::uint32_t>(transformData.size())); // transformSectionSize
    data.insert(data.end(), transformData.begin(), transformData.end());

    duct::ecs::World world;
    duct::scene::SceneWorld sceneWorld(world);
    duct::scene::SceneSerializer serializer(typeRegistry);

    auto result = serializer.Load(sceneWorld, data);
    assert(result.IsOk()); // v1 should load fine
}

int main() {
    TestMeshRendererBinaryRoundtrip();
    TestMeshRendererCacheNotSerialized();
    TestSceneSaveLoadWithMeshRenderer();
    TestSceneSaveLoadMixedEntities();
    TestV1LoadSkipsMeshRenderer();
    return 0;
}
