#include "engine/core/identity/asset_id.h"
#include "engine/core/reflection/type_registry.h"
#include "engine/ecs/world.h"
#include "engine/scene/components/mesh_renderer.h"
#include "engine/scene/components/transform.h"
#include "engine/scene/scene_serializer.h"
#include "engine/scene/scene_world.h"
#include "engine/serialization/binary_reader.h"
#include "engine/serialization/binary_writer.h"

#include <algorithm>
#include <cstddef>
#include <gtest/gtest.h>

TEST(MeshRendererSerialization, MeshRendererBinaryRoundtrip) {
    duct::core::TypeRegistry typeRegistry;
    duct::serial::ReflectionRegistry refReg(typeRegistry);
    ASSERT_TRUE(duct::scene::MeshRenderer::RegisterReflection(refReg).IsOk());

    duct::scene::MeshRenderer original;
    original.meshRef.assetId = duct::core::AssetId{100, 200};
    original.materialRef.assetId = duct::core::AssetId{300, 400};
    original.visible = false;

    // Write
    duct::serial::BinaryWriter writer(typeRegistry);
    writer.BeginDocument();
    ASSERT_TRUE(writer.WriteObject(&original, duct::scene::MeshRenderer::StaticTypeHash()).IsOk());
    auto blob = writer.EndDocument().Unwrap();
    ASSERT_TRUE(!blob.empty());

    // Read
    duct::serial::BinaryReader reader(typeRegistry);
    ASSERT_TRUE(reader.BeginDocument(blob).IsOk());
    duct::scene::MeshRenderer loaded;
    ASSERT_TRUE(reader.ReadObject(&loaded, duct::scene::MeshRenderer::StaticTypeHash()).IsOk());
    ASSERT_TRUE(reader.ValidateChecksum().IsOk());

    ASSERT_TRUE((loaded.meshRef.assetId == duct::core::AssetId{100, 200}));
    ASSERT_TRUE((loaded.materialRef.assetId == duct::core::AssetId{300, 400}));
    ASSERT_TRUE(loaded.visible == false);
}

TEST(MeshRendererSerialization, MeshRendererCacheNotSerialized) {
    duct::core::TypeRegistry typeRegistry;
    duct::serial::ReflectionRegistry refReg(typeRegistry);
    ASSERT_TRUE(duct::scene::MeshRenderer::RegisterReflection(refReg).IsOk());

    duct::scene::MeshRenderer original;
    original.meshRef.assetId = duct::core::AssetId{1, 1};
    original.meshRef.CacheHandle({42, 5}); // set cache on meshRef
    original.materialRef.assetId = duct::core::AssetId{2, 2};
    original.materialRef.CacheHandle({99, 7}); // set cache on materialRef too

    duct::serial::BinaryWriter writer(typeRegistry);
    writer.BeginDocument();
    ASSERT_TRUE(writer.WriteObject(&original, duct::scene::MeshRenderer::StaticTypeHash()).IsOk());
    auto blob = writer.EndDocument().Unwrap();

    duct::serial::BinaryReader reader(typeRegistry);
    ASSERT_TRUE(reader.BeginDocument(blob).IsOk());
    duct::scene::MeshRenderer loaded;
    loaded.meshRef.CacheHandle({123, 4});
    loaded.materialRef.CacheHandle({124, 5});
    ASSERT_TRUE(reader.ReadObject(&loaded, duct::scene::MeshRenderer::StaticTypeHash()).IsOk());

    // AssetIds should survive, but both caches must be null after the AssetId accessor setter.
    ASSERT_TRUE((loaded.meshRef.assetId == duct::core::AssetId{1, 1}));
    ASSERT_TRUE(loaded.meshRef.GetCachedHandle().IsNull());
    ASSERT_TRUE((loaded.materialRef.assetId == duct::core::AssetId{2, 2}));
    ASSERT_TRUE(loaded.materialRef.GetCachedHandle().IsNull());
}

TEST(MeshRendererSerialization, ReflectionAssetRefsExposeAssetIdOnly) {
    duct::core::TypeRegistry typeRegistry;
    duct::serial::ReflectionRegistry refReg(typeRegistry);
    ASSERT_TRUE(duct::scene::MeshRenderer::RegisterReflection(refReg).IsOk());

    auto typeResult = typeRegistry.GetComponentType(duct::scene::MeshRenderer::StaticTypeHash());
    ASSERT_TRUE(typeResult.IsOk());
    const auto& properties = typeResult.Unwrap().get().properties;
    auto meshRefIt =
        std::find_if(properties.begin(), properties.end(),
                     [](const duct::core::PropertyInfo& p) { return p.name == "meshRef"; });
    ASSERT_TRUE(meshRefIt != properties.end());

    EXPECT_TRUE(meshRefIt->type == duct::core::PropertyType::AssetId);
    EXPECT_TRUE(meshRefIt->size == sizeof(duct::core::AssetId));
    EXPECT_TRUE(meshRefIt->access.kind == duct::core::PropertyAccessKind::Callback);

    duct::scene::MeshRenderer renderer;
    renderer.meshRef.assetId = duct::core::AssetId{5, 6};
    renderer.meshRef.CacheHandle({77, 8});

    auto value = meshRefIt->GetValue<duct::core::AssetId>(&renderer);
    ASSERT_TRUE(value.IsOk());
    EXPECT_TRUE((value.Unwrap() == duct::core::AssetId{5, 6}));

    ASSERT_TRUE(
        meshRefIt->SetValue<duct::core::AssetId>(&renderer, duct::core::AssetId{9, 10}).IsOk());
    EXPECT_TRUE((renderer.meshRef.assetId == duct::core::AssetId{9, 10}));
    EXPECT_TRUE(renderer.meshRef.GetCachedHandle().IsNull());
}

TEST(MeshRendererSerialization, SceneSaveLoadWithMeshRenderer) {
    duct::core::TypeRegistry typeRegistry;
    duct::ecs::World world;
    duct::scene::SceneWorld sceneWorld(world);
    duct::scene::SceneSerializer serializer(typeRegistry);

    auto e = sceneWorld.CreateEntity().Unwrap();
    auto& t = world.GetComponent<duct::scene::Transform>(e).Unwrap().get();
    t.position = duct::math::float3{1.0f, 2.0f, 3.0f};

    auto addResult = world.AddComponent<duct::scene::MeshRenderer>(e);
    ASSERT_TRUE(addResult.IsOk());
    auto& mr = addResult.Unwrap().get();
    mr.meshRef.assetId = duct::core::AssetId{10, 20};
    mr.materialRef.assetId = duct::core::AssetId{30, 40};
    mr.visible = false;

    auto saveResult = serializer.Save(sceneWorld);
    ASSERT_TRUE(saveResult.IsOk());
    auto data = saveResult.Unwrap();

    duct::ecs::World world2;
    duct::scene::SceneWorld sceneWorld2(world2);
    ASSERT_TRUE(serializer.Load(sceneWorld2, data).IsOk());

    std::size_t found = 0;
    world2.ForEachEntityWith<const duct::scene::Transform>(
        [&](duct::ecs::EntityHandle entity, const duct::scene::Transform& loaded) {
            ++found;
            ASSERT_TRUE(loaded.position.x == 1.0f);
            ASSERT_TRUE(loaded.position.y == 2.0f);
            ASSERT_TRUE(loaded.position.z == 3.0f);

            auto* loadedMR = world2.TryGetComponent<duct::scene::MeshRenderer>(entity);
            ASSERT_TRUE(loadedMR != nullptr);
            ASSERT_TRUE((loadedMR->meshRef.assetId == duct::core::AssetId{10, 20}));
            ASSERT_TRUE((loadedMR->materialRef.assetId == duct::core::AssetId{30, 40}));
            ASSERT_TRUE(loadedMR->visible == false);
            // Cache should be null after deserialization
            ASSERT_TRUE(loadedMR->meshRef.GetCachedHandle().IsNull());
            ASSERT_TRUE(loadedMR->materialRef.GetCachedHandle().IsNull());
        });
    ASSERT_TRUE(found == 1);
}

TEST(MeshRendererSerialization, SceneSaveLoadMixedEntities) {
    duct::core::TypeRegistry typeRegistry;
    duct::ecs::World world;
    duct::scene::SceneWorld sceneWorld(world);
    duct::scene::SceneSerializer serializer(typeRegistry);

    // Entity 1: has MeshRenderer
    auto e1 = sceneWorld.CreateEntity().Unwrap();
    auto addResult = world.AddComponent<duct::scene::MeshRenderer>(e1);
    ASSERT_TRUE(addResult.IsOk());
    addResult.Unwrap().get().meshRef.assetId = duct::core::AssetId{1, 0};

    // Entity 2: no MeshRenderer
    auto e2 = sceneWorld.CreateEntity().Unwrap();
    ASSERT_TRUE(sceneWorld.SetName(e2, "NoRenderer").IsOk());

    auto saveResult = serializer.Save(sceneWorld);
    ASSERT_TRUE(saveResult.IsOk());
    auto data = saveResult.Unwrap();

    duct::ecs::World world2;
    duct::scene::SceneWorld sceneWorld2(world2);
    ASSERT_TRUE(serializer.Load(sceneWorld2, data).IsOk());

    // Verify
    auto names = sceneWorld2.FindByName("NoRenderer");
    ASSERT_TRUE(names.size() == 1);
    auto* mr2 = world2.TryGetComponent<duct::scene::MeshRenderer>(names[0]);
    ASSERT_TRUE(mr2 == nullptr); // should NOT have MeshRenderer

    // Count MeshRenderers
    std::size_t mrCount = 0;
    world2.ForEachEntityWith<const duct::scene::MeshRenderer>(
        [&](duct::ecs::EntityHandle, const duct::scene::MeshRenderer& loadedMR) {
            ++mrCount;
            ASSERT_TRUE((loadedMR.meshRef.assetId == duct::core::AssetId{1, 0}));
        });
    ASSERT_TRUE(mrCount == 1);
}

TEST(MeshRendererSerialization, V1LoadRejected) {
    duct::core::TypeRegistry typeRegistry;

    // Register Transform reflection for BinaryWriter.
    duct::serial::ReflectionRegistry refReg(typeRegistry);
    ASSERT_TRUE(duct::scene::Transform::RegisterReflection(refReg).IsOk());

    // Produce a valid BinaryWriter blob for an empty transform section.
    duct::serial::BinaryWriter transformWriter(typeRegistry);
    transformWriter.BeginDocument();
    auto transformData = transformWriter.EndDocument().Unwrap();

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

    // v4 is a clean break: pre-v4 scenes (no stable SceneEntityId) are rejected.
    auto result = serializer.Load(sceneWorld, data);
    ASSERT_TRUE(result.IsErr());
    ASSERT_TRUE(result.GetError() == duct::ErrorCode::SchemaVersionMismatch);
}
