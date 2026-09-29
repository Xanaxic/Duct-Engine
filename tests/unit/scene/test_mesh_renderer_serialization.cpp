#include "engine/core/identity/asset_id.h"
#include "engine/core/reflection/type_registry.h"
#include "engine/ecs/world.h"
#include "engine/resource/resource_types/mesh_resource.h"
#include "engine/scene/components/mesh_renderer.h"
#include "engine/scene/components/transform.h"
#include "engine/scene/scene_serializer.h"
#include "engine/scene/scene_world.h"
#include "engine/scene/serialization/asset_reflection_bridge.h"
#include "engine/serialization/binary_reader.h"
#include "engine/serialization/binary_writer.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <gtest/gtest.h>
#include <optional>
#include <vector>

struct AssetRefArrayProbe {
    std::vector<duct::resource::Ref<duct::resource::MeshResource>> meshes;
    DUCT_REFLECT()
};

DUCT_ASSET_REF_ARRAY_REFLECT(duct::resource::MeshResource)

DUCT_REFLECT_BEGIN(AssetRefArrayProbe)
DUCT_PROPERTY(meshes, "Meshes")
DUCT_REFLECT_END()

namespace {

void AppendAssetIdBytes(std::vector<std::byte>& bytes, duct::core::AssetId id) {
    for (const auto value : {id.hi, id.lo}) {
        for (int shift = 0; shift < 64; shift += 8) {
            bytes.push_back(static_cast<std::byte>((value >> shift) & 0xFFU));
        }
    }
}

void WriteU32LeAt(std::vector<std::byte>& data, std::size_t offset, std::uint32_t value) {
    data[offset] = static_cast<std::byte>(value & 0xFFU);
    data[offset + 1] = static_cast<std::byte>((value >> 8U) & 0xFFU);
    data[offset + 2] = static_cast<std::byte>((value >> 16U) & 0xFFU);
    data[offset + 3] = static_cast<std::byte>((value >> 24U) & 0xFFU);
}

[[nodiscard]] auto FindArrayCountOffset(const std::vector<std::byte>& data, duct::core::AssetId id)
    -> std::optional<std::size_t> {
    std::vector<std::byte> encoded;
    AppendAssetIdBytes(encoded, id);
    if (data.size() < encoded.size() + 4) {
        return std::nullopt;
    }
    for (std::size_t offset = 4; offset + encoded.size() <= data.size(); ++offset) {
        if (std::equal(encoded.begin(), encoded.end(),
                       data.begin() + static_cast<std::ptrdiff_t>(offset))) {
            return offset - 4;
        }
    }
    return std::nullopt;
}

void ExpectAssetIdRoundTrip(const std::vector<duct::core::AssetId>& ids) {
    duct::core::TypeRegistry types;
    duct::serial::ReflectionRegistry reflection(types);
    ASSERT_TRUE(AssetRefArrayProbe::RegisterReflection(reflection).IsOk());

    AssetRefArrayProbe original;
    for (const auto& id : ids) {
        duct::resource::Ref<duct::resource::MeshResource> ref;
        ref.assetId = id;
        ref.CacheHandle({7, 3});
        original.meshes.push_back(ref);
    }

    duct::serial::BinaryWriter writer(types);
    writer.BeginDocument();
    auto written = writer.WriteObject(&original, AssetRefArrayProbe::StaticTypeHash(),
                                      duct::serial::SchemaKind::TestOnly);
    ASSERT_TRUE(written.IsOk()) << written.GetError().Message();
    auto blob = writer.EndDocument();
    ASSERT_TRUE(blob.IsOk()) << blob.GetError().Message();

    duct::serial::BinaryReader reader(types);
    ASSERT_TRUE(reader.BeginDocument(blob.Unwrap()).IsOk());
    AssetRefArrayProbe loaded;
    auto read = reader.ReadObject(&loaded, AssetRefArrayProbe::StaticTypeHash(),
                                  duct::serial::SchemaKind::TestOnly);
    ASSERT_TRUE(read.IsOk()) << read.GetError().Message();
    ASSERT_EQ(loaded.meshes.size(), ids.size());
    for (std::size_t index = 0; index < ids.size(); ++index) {
        EXPECT_EQ(loaded.meshes[index].assetId.hi, ids[index].hi);
        EXPECT_EQ(loaded.meshes[index].assetId.lo, ids[index].lo);
        EXPECT_TRUE(loaded.meshes[index].GetCachedHandle().IsNull());
    }
}

} // namespace

TEST(MeshRendererSerialization, MeshRendererBinaryRoundtrip) {
    duct::core::TypeRegistry typeRegistry;
    duct::serial::ReflectionRegistry refReg(typeRegistry);
    ASSERT_TRUE(duct::scene::MeshRenderer::RegisterReflection(refReg).IsOk());

    duct::scene::MeshRenderer original;
    original.meshRef.assetId = duct::core::AssetId{100, 200};
    original.materials = {duct::resource::Ref<duct::resource::MaterialResource>{}};
    original.materials.back().assetId = duct::core::AssetId{300, 400};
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
    ASSERT_EQ(loaded.materials.size(), 1U);
    ASSERT_TRUE((loaded.materials[0].assetId == duct::core::AssetId{300, 400}));
    ASSERT_TRUE(loaded.visible == false);
}

TEST(MeshRendererSerialization, MeshRendererCacheNotSerialized) {
    duct::core::TypeRegistry typeRegistry;
    duct::serial::ReflectionRegistry refReg(typeRegistry);
    ASSERT_TRUE(duct::scene::MeshRenderer::RegisterReflection(refReg).IsOk());

    duct::scene::MeshRenderer original;
    original.meshRef.assetId = duct::core::AssetId{1, 1};
    original.meshRef.CacheHandle({42, 5}); // set cache on meshRef
    original.materials = {duct::resource::Ref<duct::resource::MaterialResource>{}};
    original.materials.back().assetId = duct::core::AssetId{2, 2};
    original.materials.back().CacheHandle({99, 7});

    duct::serial::BinaryWriter writer(typeRegistry);
    writer.BeginDocument();
    ASSERT_TRUE(writer.WriteObject(&original, duct::scene::MeshRenderer::StaticTypeHash()).IsOk());
    auto blob = writer.EndDocument().Unwrap();

    duct::serial::BinaryReader reader(typeRegistry);
    ASSERT_TRUE(reader.BeginDocument(blob).IsOk());
    duct::scene::MeshRenderer loaded;
    loaded.meshRef.CacheHandle({123, 4});
    ASSERT_TRUE(reader.ReadObject(&loaded, duct::scene::MeshRenderer::StaticTypeHash()).IsOk());

    // AssetIds should survive, but both caches must be null after the AssetId accessor setter.
    ASSERT_TRUE((loaded.meshRef.assetId == duct::core::AssetId{1, 1}));
    ASSERT_TRUE(loaded.meshRef.GetCachedHandle().IsNull());
    ASSERT_EQ(loaded.materials.size(), 1U);
    ASSERT_TRUE((loaded.materials[0].assetId == duct::core::AssetId{2, 2}));
    ASSERT_TRUE(loaded.materials[0].GetCachedHandle().IsNull());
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
    duct::scene::World sceneWorld(world);
    duct::scene::Serializer serializer(typeRegistry);

    auto e = sceneWorld.CreateEntity().Unwrap();
    auto& t = world.GetComponent<duct::scene::Transform>(e).Unwrap().get();
    t.position = duct::math::float3{1.0f, 2.0f, 3.0f};

    auto addResult = world.AddComponent<duct::scene::MeshRenderer>(e);
    ASSERT_TRUE(addResult.IsOk());
    auto& mr = addResult.Unwrap().get();
    mr.meshRef.assetId = duct::core::AssetId{10, 20};
    mr.materials = {duct::resource::Ref<duct::resource::MaterialResource>{}};
    mr.materials.back().assetId = duct::core::AssetId{30, 40};
    mr.visible = false;

    auto saveResult = serializer.Save(sceneWorld);
    ASSERT_TRUE(saveResult.IsOk());
    auto data = saveResult.Unwrap();

    duct::ecs::World world2;
    duct::scene::World sceneWorld2(world2);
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
            ASSERT_EQ(loadedMR->materials.size(), 1U);
            ASSERT_TRUE((loadedMR->materials[0].assetId == duct::core::AssetId{30, 40}));
            ASSERT_TRUE(loadedMR->visible == false);
            ASSERT_TRUE(loadedMR->meshRef.GetCachedHandle().IsNull());
            ASSERT_TRUE(loadedMR->materials[0].GetCachedHandle().IsNull());
        });
    ASSERT_TRUE(found == 1);
}

TEST(MeshRendererSerialization, SceneSaveLoadMixedEntities) {
    duct::core::TypeRegistry typeRegistry;
    duct::ecs::World world;
    duct::scene::World sceneWorld(world);
    duct::scene::Serializer serializer(typeRegistry);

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
    duct::scene::World sceneWorld2(world2);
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

TEST(AssetRefArraySerialization, ArrayRoundTripEmpty) {
    ExpectAssetIdRoundTrip({});
}

TEST(AssetRefArraySerialization, ArrayRoundTripOne) {
    ExpectAssetIdRoundTrip({duct::core::AssetId{0x1111222233334444ULL, 0x5555666677778888ULL}});
}

TEST(AssetRefArraySerialization, ArrayRoundTripMany) {
    ExpectAssetIdRoundTrip({
        duct::core::AssetId{1, 2},
        duct::core::AssetId{3, 4},
        duct::core::AssetId{5, 6},
        duct::core::AssetId{7, 8},
        duct::core::AssetId{9, 10},
    });
}

TEST(AssetRefArraySerialization, ArrayTruncatedPayloadReturnsError) {
    const duct::core::AssetId id{0x1111222233334444ULL, 0x5555666677778888ULL};
    duct::core::TypeRegistry types;
    duct::serial::ReflectionRegistry reflection(types);
    ASSERT_TRUE(AssetRefArrayProbe::RegisterReflection(reflection).IsOk());
    AssetRefArrayProbe original;
    duct::resource::Ref<duct::resource::MeshResource> ref;
    ref.assetId = id;
    original.meshes.push_back(ref);

    duct::serial::BinaryWriter writer(types);
    writer.BeginDocument();
    ASSERT_TRUE(writer
                    .WriteObject(&original, AssetRefArrayProbe::StaticTypeHash(),
                                 duct::serial::SchemaKind::TestOnly)
                    .IsOk());
    auto blob = writer.EndDocument();
    ASSERT_TRUE(blob.IsOk());
    auto data = blob.Unwrap();
    const auto countOffset = FindArrayCountOffset(data, id);
    ASSERT_TRUE(countOffset.has_value());
    WriteU32LeAt(data, *countOffset, 2U);

    duct::serial::BinaryReader reader(types);
    ASSERT_TRUE(reader.BeginDocument(data).IsOk());
    AssetRefArrayProbe loaded;
    const auto result = reader.ReadObject(&loaded, AssetRefArrayProbe::StaticTypeHash(),
                                          duct::serial::SchemaKind::TestOnly);
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(MeshRendererSerialization, MaterialsRoundTrip) {
    for (const std::size_t count : {std::size_t{0}, std::size_t{1}, std::size_t{3}}) {
        duct::core::TypeRegistry typeRegistry;
        duct::serial::ReflectionRegistry reflection(typeRegistry);
        ASSERT_TRUE(duct::scene::MeshRenderer::RegisterReflection(reflection).IsOk());
        duct::scene::MeshRenderer original;
        original.meshRef.assetId = duct::core::AssetId{9, 9};
        for (std::size_t index = 0; index < count; ++index) {
            duct::resource::Ref<duct::resource::MaterialResource> material;
            material.assetId = duct::core::AssetId{index + 1, 40};
            material.CacheHandle({1, 1});
            original.materials.push_back(material);
        }
        duct::serial::BinaryWriter writer(typeRegistry);
        writer.BeginDocument();
        auto written = writer.WriteObject(&original, duct::scene::MeshRenderer::StaticTypeHash());
        ASSERT_TRUE(written.IsOk()) << written.GetError().Message();
        auto blob = writer.EndDocument();
        ASSERT_TRUE(blob.IsOk());
        duct::serial::BinaryReader reader(typeRegistry);
        ASSERT_TRUE(reader.BeginDocument(blob.Unwrap()).IsOk());
        duct::scene::MeshRenderer loaded;
        ASSERT_TRUE(reader.ReadObject(&loaded, duct::scene::MeshRenderer::StaticTypeHash()).IsOk());
        ASSERT_EQ(loaded.materials.size(), count);
        for (std::size_t index = 0; index < count; ++index) {
            EXPECT_EQ(loaded.materials[index].assetId.hi, index + 1);
            EXPECT_EQ(loaded.materials[index].assetId.lo, 40U);
            EXPECT_TRUE(loaded.materials[index].GetCachedHandle().IsNull());
        }
    }
}

TEST(AssetRefArraySerialization, ArrayCountOverflowReturnsError) {
    const duct::core::AssetId id{0x1111222233334444ULL, 0x5555666677778888ULL};
    duct::core::TypeRegistry types;
    duct::serial::ReflectionRegistry reflection(types);
    ASSERT_TRUE(AssetRefArrayProbe::RegisterReflection(reflection).IsOk());
    AssetRefArrayProbe original;
    duct::resource::Ref<duct::resource::MeshResource> ref;
    ref.assetId = id;
    original.meshes.push_back(ref);

    duct::serial::BinaryWriter writer(types);
    writer.BeginDocument();
    ASSERT_TRUE(writer
                    .WriteObject(&original, AssetRefArrayProbe::StaticTypeHash(),
                                 duct::serial::SchemaKind::TestOnly)
                    .IsOk());
    auto blob = writer.EndDocument();
    ASSERT_TRUE(blob.IsOk());
    auto data = blob.Unwrap();
    const auto countOffset = FindArrayCountOffset(data, id);
    ASSERT_TRUE(countOffset.has_value());
    WriteU32LeAt(data, *countOffset, 0xFFFFFFFFU);

    duct::serial::BinaryReader reader(types);
    ASSERT_TRUE(reader.BeginDocument(data).IsOk());
    AssetRefArrayProbe loaded;
    const auto result = reader.ReadObject(&loaded, AssetRefArrayProbe::StaticTypeHash(),
                                          duct::serial::SchemaKind::TestOnly);
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
}
