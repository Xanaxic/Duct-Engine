#include "engine/camera/camera_component.h"
#include "engine/core/hash/crc32.h"
#include "engine/core/hash/sha256.h"
#include "engine/core/identity/asset_id.h"
#include "engine/core/identity/scene_entity_id.h"
#include "engine/core/math/epsilon.h"
#include "engine/core/reflection/type_registry.h"
#include "engine/ecs/world.h"
#include "engine/scene/components/environment.h"
#include "engine/scene/components/light.h"
#include "engine/scene/components/mesh_renderer.h"
#include "engine/scene/components/ocean.h"
#include "engine/scene/components/scene_id.h"
#include "engine/scene/components/scene_unknown_component_store.h"
#include "engine/scene/components/transform.h"
#include "engine/scene/components/velocity.h"
#include "engine/scene/scene_serializer.h"
#include "engine/scene/scene_world.h"
#include "engine/scene/serialization/asset_reflection_bridge.h"
#include "engine/scene/serialization/scene_component_persistence.h"
#include "engine/serialization/binary_writer.h"
#include "engine/serialization/reflection_macros.h"
#include "engine/serialization/reflection_registry.h"

#include <algorithm>
#include <bit>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <gtest/gtest.h>
#include <initializer_list>
#include <limits>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

#ifndef DUCT_SCENE_COMPAT_FIXTURE_DIR
#error "DUCT_SCENE_COMPAT_FIXTURE_DIR must point to the checked-in scene compatibility fixtures"
#endif

using namespace duct;

DUCT_ASSET_REF_ARRAY_REFLECT(duct::resource::MaterialResource)

struct UnclassifiedDummyComponent {
    std::int32_t value = 0;
    DUCT_REFLECT()
};

DUCT_REFLECT_BEGIN_STABLE(UnclassifiedDummyComponent, "duct::test::UnclassifiedDummyComponent")
DUCT_PROPERTY(value, "Value")
DUCT_REFLECT_END()

// Exact reflected layout from 333571b7. A separate registry writes this historical payload;
// production must preserve it opaquely rather than decoding it into the current component.
struct DirectionalLightSchema2 {
    math::float3 directionTowardLight{0.0F, 1.0F, 0.0F};
    math::float3 color{1.0F, 1.0F, 1.0F};
    float intensity = 1.0F;
    float ambientStrength = 0.03F;
    float shadowDepthBias = 1.0F;
    float shadowNormalOffset = 1.0F;
    bool castsShadow = false;
    DUCT_REFLECT()
};

DUCT_REFLECT_BEGIN_STABLE(DirectionalLightSchema2, "duct::scene::DirectionalLight")
DUCT_PROPERTY(directionTowardLight, "Direction Toward Light")
DUCT_PROPERTY(color, "Color")
DUCT_PROPERTY(intensity, "Intensity")
DUCT_PROPERTY(ambientStrength, "Ambient Strength")
DUCT_VERSION(2)
DUCT_PROPERTY(castsShadow, "Casts Shadow")
DUCT_PROPERTY(shadowDepthBias, "Shadow Depth Bias")
DUCT_PROPERTY(shadowNormalOffset, "Shadow Normal Offset")
DUCT_REFLECT_END()

struct DirectionalLightSchema3 {
    math::float3 color{1, 1, 1};
    float intensity = 1.0F;
    float ambientStrength = 0.03F;
    float shadowDepthBias = 0.75F;
    float shadowNormalOffset = 1.5F;
    float shadowDistance = 73.0F;
    bool castsShadow = true;
    DUCT_REFLECT()
};

DUCT_REFLECT_BEGIN_STABLE(DirectionalLightSchema3, "duct::scene::DirectionalLight")
DUCT_PROPERTY(color, "Color")
DUCT_PROPERTY(intensity, "Intensity")
DUCT_PROPERTY(ambientStrength, "Ambient Strength")
DUCT_VERSION(3)
DUCT_PROPERTY(castsShadow, "Casts Shadow")
DUCT_PROPERTY(shadowDepthBias, "Shadow Depth Bias")
DUCT_PROPERTY(shadowNormalOffset, "Shadow Normal Offset")
DUCT_PROPERTY(shadowDistance, "Shadow Distance")
DUCT_REFLECT_END()

struct DirectionalLightSchema6 {
    math::float3 color{1, 1, 1};
    float intensity = 2.F;
    float ambientStrength = 0.03F;
    float shadowDepthBias = 1.F;
    float shadowNormalOffset = 1.F;
    float shadowDistance = 100.F;
    bool castsShadow = true;
    float angularDiameter = 0.03F;
    float volumetricScattering = 2.F;
    float contactShadowLength = 0.22F;
    DUCT_REFLECT()
};

DUCT_REFLECT_BEGIN_STABLE(DirectionalLightSchema6, "duct::scene::DirectionalLight")
DUCT_PROPERTY(color, "Color")
DUCT_PROPERTY(intensity, "Intensity")
DUCT_PROPERTY(ambientStrength, "Ambient Strength")
DUCT_VERSION(3)
DUCT_PROPERTY(castsShadow, "Casts Shadow")
DUCT_PROPERTY(shadowDepthBias, "Shadow Depth Bias")
DUCT_PROPERTY(shadowNormalOffset, "Shadow Normal Offset")
DUCT_PROPERTY(shadowDistance, "Shadow Distance")
DUCT_VERSION(4)
DUCT_PROPERTY(angularDiameter, "Angular Diameter")
DUCT_VERSION(5)
DUCT_PROPERTY(volumetricScattering, "Volumetric Scattering")
DUCT_VERSION(6)
DUCT_PROPERTY(contactShadowLength, "Contact Length")
DUCT_REFLECT_END()

// Reflection sorts the version-1 wire fields by member offset, not macro order.
struct AuthoredPointLightRecord {
    math::float3 color{0.25F, std::bit_cast<float>(0x7fc00053U), 2.0F};
    float intensity = -1.0F;
    float range = 6.0F;
    bool enabled = false;
    DUCT_REFLECT()
};

DUCT_REFLECT_BEGIN_STABLE(AuthoredPointLightRecord, "duct::scene::PointLight")
DUCT_PROPERTY(enabled, "Enabled")
DUCT_PROPERTY(color, "Color")
DUCT_PROPERTY(intensity, "Intensity")
DUCT_PROPERTY(range, "Range")
DUCT_REFLECT_END()

struct AuthoredSpotLightRecord {
    math::float3 color{0.2F, 0.6F, 1.0F};
    float intensity = 2.0F;
    float range = std::numeric_limits<float>::infinity();
    float innerHalfAngle = 0.6F;
    float outerHalfAngle = 0.4F;
    bool enabled = true;
    DUCT_REFLECT()
};

DUCT_REFLECT_BEGIN_STABLE(AuthoredSpotLightRecord, "duct::scene::SpotLight")
DUCT_PROPERTY(enabled, "Enabled")
DUCT_PROPERTY(color, "Color")
DUCT_PROPERTY(intensity, "Intensity")
DUCT_PROPERTY(range, "Range")
DUCT_PROPERTY(innerHalfAngle, "Inner Half Angle")
DUCT_PROPERTY(outerHalfAngle, "Outer Half Angle")
DUCT_REFLECT_END()

struct AuthoredRectangleLightRecord {
    math::float3 color{0.15F, 0.5F, 0.8F};
    float luminance = 8.0F;
    float width = 0.75F;
    float height = 0.25F;
    float range = 4.0F;
    bool enabled = false;
    DUCT_REFLECT()
};

DUCT_REFLECT_BEGIN_STABLE(AuthoredRectangleLightRecord, "duct::scene::RectangleLight")
DUCT_PROPERTY(enabled, "Enabled")
DUCT_PROPERTY(color, "Color")
DUCT_PROPERTY(luminance, "Luminance")
DUCT_PROPERTY(width, "Width")
DUCT_PROPERTY(height, "Height")
DUCT_PROPERTY(range, "Range")
DUCT_REFLECT_END()

struct EnvironmentSchema1 {
    core::AssetId environment{91, 92};
    bool isActive = false;
    DUCT_REFLECT()
};

DUCT_REFLECT_BEGIN_STABLE(EnvironmentSchema1, "duct::scene::EnvironmentComponent")
DUCT_PROPERTY(environment, "Environment")
DUCT_PROPERTY(isActive, "Active")
DUCT_REFLECT_END()

struct MeshRendererSchema1 {
    core::AssetId meshRef{100, 200};
    bool visible = false;
    DUCT_REFLECT()
};

DUCT_REFLECT_BEGIN_STABLE(MeshRendererSchema1, "duct::scene::MeshRenderer")
DUCT_PROPERTY(meshRef, "Mesh")
DUCT_PROPERTY(visible, "Visible")
DUCT_REFLECT_END()

struct MeshRendererSchema2 {
    core::AssetId meshRef{100, 200};
    std::vector<resource::Ref<resource::MaterialResource>> materials{
        resource::Ref<resource::MaterialResource>{core::AssetId{300, 400}}};
    bool visible = false;
    DUCT_REFLECT()
};

DUCT_REFLECT_BEGIN_STABLE(MeshRendererSchema2, "duct::scene::MeshRenderer")
DUCT_PROPERTY(meshRef, "Mesh")
DUCT_PROPERTY(visible, "Visible")
DUCT_VERSION(2)
DUCT_PROPERTY(materials, "Materials")
DUCT_REFLECT_END()

namespace {

constexpr std::uint32_t kSceneMagic = 0x304E4353U;
constexpr std::size_t kSceneHeaderBytes = 40;

// SHA-256 of tests/data/scene_compat/v5/empty-scene-v5.scene (see that folder's README).
constexpr std::string_view kSyntheticV5SceneSha256 =
    "f9c9cf6a75646619117437862268abfa69576011eb903626abf4735cf761d355";

struct SceneHeader {
    std::uint32_t magic = 0;
    std::uint32_t version = 0;
    std::uint32_t entityCount = 0;
};

struct SceneRecordView {
    core::SceneEntityId entity{};
    std::uint64_t typeHash = 0;
    std::uint32_t schemaVersion = 0;
    std::vector<std::byte> payload{};
};

auto FloatEq(float a, float b) -> bool {
    return duct::math::NearlyEqual(a, b, 0.0001F, 0.0001F);
}

void AppendU32Le(std::vector<std::byte>& data, std::uint32_t value) {
    data.push_back(static_cast<std::byte>(value & 0xFFU));
    data.push_back(static_cast<std::byte>((value >> 8U) & 0xFFU));
    data.push_back(static_cast<std::byte>((value >> 16U) & 0xFFU));
    data.push_back(static_cast<std::byte>((value >> 24U) & 0xFFU));
}

void AppendU64Le(std::vector<std::byte>& data, std::uint64_t value) {
    for (int shift = 0; shift < 64; shift += 8) {
        data.push_back(static_cast<std::byte>((value >> shift) & 0xFFULL));
    }
}

void AppendHeader(std::vector<std::byte>& data, std::uint32_t entityCount) {
    AppendU32Le(data, kSceneMagic);
    AppendU32Le(data, 9); // Hand-written component-only fixture.
    AppendU32Le(data, entityCount);
    AppendU64Le(data, 0);
    AppendU64Le(data, 0);
    AppendU32Le(data, std::bit_cast<std::uint32_t>(16.F));
    AppendU32Le(data, 2048);
    AppendU32Le(data, static_cast<std::uint32_t>(scene::LightmapQuality::Final));
}

void AppendSceneEntityIdLe(std::vector<std::byte>& data, core::SceneEntityId id) {
    AppendU64Le(data, id.hi);
    AppendU64Le(data, id.lo);
}

auto MakeBytes(std::initializer_list<unsigned char> vals) -> std::vector<std::byte> {
    std::vector<std::byte> result;
    for (auto v : vals) {
        result.push_back(static_cast<std::byte>(v));
    }
    return result;
}

auto ReadU32Le(const std::vector<std::byte>& data, std::size_t at) -> std::uint32_t {
    return static_cast<std::uint32_t>(data[at]) | (static_cast<std::uint32_t>(data[at + 1]) << 8) |
           (static_cast<std::uint32_t>(data[at + 2]) << 16) |
           (static_cast<std::uint32_t>(data[at + 3]) << 24);
}

void WriteU32Le(std::vector<std::byte>& data, std::size_t at, std::uint32_t value) {
    data[at] = static_cast<std::byte>(value & 0xFFU);
    data[at + 1] = static_cast<std::byte>((value >> 8U) & 0xFFU);
    data[at + 2] = static_cast<std::byte>((value >> 16U) & 0xFFU);
    data[at + 3] = static_cast<std::byte>((value >> 24U) & 0xFFU);
}

auto ReadFileBytes(const std::filesystem::path& path) -> std::vector<std::byte> {
    std::ifstream stream(path, std::ios::binary | std::ios::ate);
    if (!stream) {
        ADD_FAILURE() << "Failed to open fixture: " << path.string();
        return {};
    }
    const std::streamsize size = stream.tellg();
    if (size < 0) {
        ADD_FAILURE() << "Failed to read fixture size: " << path.string();
        return {};
    }
    std::vector<std::byte> data(static_cast<std::size_t>(size));
    stream.seekg(0, std::ios::beg);
    stream.read(reinterpret_cast<char*>(data.data()), size);
    if (!stream) {
        ADD_FAILURE() << "Failed to read fixture: " << path.string();
        return {};
    }
    return data;
}

auto ReadU64Le(const std::vector<std::byte>& data, std::size_t at) -> std::uint64_t {
    std::uint64_t value = 0;
    for (std::size_t i = 0; i < 8; ++i) {
        value |= static_cast<std::uint64_t>(data[at + i]) << (i * 8);
    }
    return value;
}

auto ReadSceneEntityIdLe(const std::vector<std::byte>& data, std::size_t at)
    -> core::SceneEntityId {
    return core::SceneEntityId{ReadU64Le(data, at), ReadU64Le(data, at + 8)};
}

auto ParseHeader(const std::vector<std::byte>& data) -> SceneHeader {
    return SceneHeader{
        .magic = ReadU32Le(data, 0),
        .version = ReadU32Le(data, 4),
        .entityCount = ReadU32Le(data, 8),
    };
}

auto ParseIdentityTable(const std::vector<std::byte>& data) -> std::vector<core::SceneEntityId> {
    const auto header = ParseHeader(data);
    std::vector<core::SceneEntityId> ids;
    ids.reserve(header.entityCount);
    std::size_t offset = kSceneHeaderBytes;
    for (std::uint32_t i = 0; i < header.entityCount; ++i) {
        ids.push_back(ReadSceneEntityIdLe(data, offset));
        offset += 16;
    }
    return ids;
}

// Walks the v8 layout: 36-byte header, id table, metadata envelope, records.
auto ParseRecords(const std::vector<std::byte>& data) -> std::vector<SceneRecordView> {
    const auto header = ParseHeader(data);
    std::size_t offset = kSceneHeaderBytes + static_cast<std::size_t>(header.entityCount) * 16;
    const auto metadataSize = ReadU32Le(data, offset);
    offset += 4 + metadataSize;
    const auto recordCount = ReadU32Le(data, offset);
    offset += 4;

    std::vector<SceneRecordView> records;
    records.reserve(recordCount);
    for (std::uint32_t i = 0; i < recordCount; ++i) {
        SceneRecordView record;
        record.entity = ReadSceneEntityIdLe(data, offset);
        offset += 16;
        record.typeHash = ReadU64Le(data, offset);
        offset += 8;
        record.schemaVersion = ReadU32Le(data, offset);
        offset += 4;
        const auto payloadSize = ReadU32Le(data, offset);
        offset += 4;
        offset += 4; // payloadCrc
        record.payload.assign(data.begin() + static_cast<std::ptrdiff_t>(offset),
                              data.begin() + static_cast<std::ptrdiff_t>(offset) +
                                  static_cast<std::ptrdiff_t>(payloadSize));
        offset += payloadSize;
        records.push_back(std::move(record));
    }
    return records;
}

// Locates one component record by (entity, typeHash) and exposes the byte ranges
// needed to damage the record independently of its payload CRC.
struct RecordLocation {
    std::size_t payloadOffset = 0;
    std::size_t payloadSize = 0;
    std::size_t payloadCrcOffset = 0;
};

auto FindRecord(const std::vector<std::byte>& data, core::SceneEntityId entity,
                std::uint64_t typeHash) -> std::optional<RecordLocation> {
    const auto header = ParseHeader(data);
    std::size_t offset = kSceneHeaderBytes + static_cast<std::size_t>(header.entityCount) * 16;
    const auto metadataSize = ReadU32Le(data, offset);
    offset += 4 + metadataSize;
    const auto recordCount = ReadU32Le(data, offset);
    offset += 4;

    for (std::uint32_t i = 0; i < recordCount; ++i) {
        const auto recordEntity = ReadSceneEntityIdLe(data, offset);
        offset += 16;
        const auto recordTypeHash = ReadU64Le(data, offset);
        offset += 8;
        offset += 4; // schemaVersion
        const auto payloadSize = ReadU32Le(data, offset);
        offset += 4;
        const auto payloadCrcOffset = offset;
        offset += 4;
        if (recordEntity == entity && recordTypeHash == typeHash) {
            return RecordLocation{
                .payloadOffset = offset,
                .payloadSize = payloadSize,
                .payloadCrcOffset = payloadCrcOffset,
            };
        }
        offset += payloadSize;
    }
    return std::nullopt;
}

// Inserts a component record before the group segment, computing its payload CRC.
auto AppendRecord(std::vector<std::byte> data, core::SceneEntityId entity, std::uint64_t typeHash,
                  std::uint32_t schemaVersion, std::vector<std::byte> payload)
    -> std::vector<std::byte> {
    const auto header = ParseHeader(data);
    std::size_t offset = kSceneHeaderBytes + static_cast<std::size_t>(header.entityCount) * 16;
    const auto metadataSize = ReadU32Le(data, offset);
    const std::size_t recordCountPos = offset + 4 + metadataSize;
    const auto count = ReadU32Le(data, recordCountPos);
    auto recordsEnd = recordCountPos + 4;
    for (std::uint32_t i = 0; i < count; ++i)
        recordsEnd += 36 + ReadU32Le(data, recordsEnd + 28);

    std::vector<std::byte> result;
    result.insert(result.end(), data.begin(),
                  data.begin() + static_cast<std::ptrdiff_t>(recordCountPos));
    AppendU32Le(result, ReadU32Le(data, recordCountPos) + 1U);
    result.insert(result.end(), data.begin() + static_cast<std::ptrdiff_t>(recordCountPos + 4),
                  data.begin() + static_cast<std::ptrdiff_t>(recordsEnd));

    AppendSceneEntityIdLe(result, entity);
    AppendU64Le(result, typeHash);
    AppendU32Le(result, schemaVersion);
    AppendU32Le(result, static_cast<std::uint32_t>(payload.size()));
    AppendU32Le(result, duct::core::Crc32(std::span<const std::byte>{payload}));
    result.insert(result.end(), payload.begin(), payload.end());
    result.insert(result.end(), data.begin() + static_cast<std::ptrdiff_t>(recordsEnd), data.end());
    return result;
}

auto MakeEntityBytes(const core::SceneEntityId& id) -> std::vector<std::byte> {
    std::vector<std::byte> data;
    AppendHeader(data, 1);
    AppendSceneEntityIdLe(data, id);
    AppendU32Le(data, 1); // metadataSize: one flags byte per entity
    data.push_back(static_cast<std::byte>(0));
    AppendU32Le(data, 0); // recordCount
    return data;
}

auto StoreOf(ecs::World& world) -> scene::UnknownComponentStore& {
    auto storeResult = world.GetSingleton<scene::UnknownComponentStore>();
    EXPECT_TRUE(storeResult.IsOk());
    return storeResult.Unwrap().get();
}

} // namespace

TEST(SceneSerializer, SaveLoadEmptyScene) {
    core::TypeRegistry typeRegistry;
    ecs::World world;
    scene::World sceneWorld(world);
    scene::Serializer serializer(typeRegistry);

    auto saveResult = serializer.Save(sceneWorld);
    ASSERT_TRUE(saveResult.IsOk());
    auto data = saveResult.Unwrap();

    ecs::World world2;
    scene::World sceneWorld2(world2);
    auto loadResult = serializer.Load(sceneWorld2, data);
    ASSERT_TRUE(loadResult.IsOk());
    EXPECT_EQ(loadResult.Unwrap().entityCount, 0u);
    EXPECT_FALSE(loadResult.Unwrap().HasUnknownComponents());
}

TEST(SceneSerializer, LightmapSettingsRoundTripAndEarlierScenesUseDefaults) {
    core::TypeRegistry typeRegistry;
    scene::Serializer serializer(typeRegistry);
    ecs::World sourceWorld;
    scene::World source(sourceWorld);
    const auto entity = source.CreateEntity().Unwrap();
    const auto id = *source.GetSceneId(entity);
    ASSERT_TRUE(source.SetTag(entity, "Baked receiver").IsOk());
    const core::AssetId lightmap{0x1020304050607080ULL, 0x90A0B0C0D0E0F001ULL};
    source.SetBakedLightmapAssetId(lightmap);
    const scene::LightmapBakeSettings authored{32.F, 4096, scene::LightmapQuality::Preview};
    ASSERT_TRUE(source.SetLightmapBakeSettings(authored).IsOk());
    const auto saved = serializer.Save(source);
    ASSERT_TRUE(saved.IsOk()) << saved.GetError().Message();
    auto v9 = saved.Unwrap();
    v9.resize(v9.size() - 16); // Default flags/color and three empty group counts.
    WriteU32Le(v9, 4, 9);
    ASSERT_GE(v9.size(), kSceneHeaderBytes);
    EXPECT_EQ(ReadU32Le(v9, 4), 9U);
    EXPECT_EQ(ReadU32Le(v9, 36), 0U);
    auto v8 = v9;
    WriteU32Le(v8, 4, 8);
    v8.erase(v8.begin() + 36, v8.begin() + kSceneHeaderBytes);
    EXPECT_EQ(ReadU64Le(v8, 12), lightmap.hi);
    EXPECT_EQ(ReadU64Le(v8, 20), lightmap.lo);
    EXPECT_FLOAT_EQ(std::bit_cast<float>(ReadU32Le(v8, 28)), 32.F);
    EXPECT_EQ(ReadU32Le(v8, 32), 4096U);
    auto v7 = v8;
    WriteU32Le(v7, 4, 7);
    v7.erase(v7.begin() + 28, v7.begin() + 36);
    auto v6 = v7;
    WriteU32Le(v6, 4, 6);
    v6.erase(v6.begin() + 12, v6.begin() + 28);
    const std::array<const std::vector<std::byte>*, 4> versions{&v9, &v8, &v7, &v6};
    for (const bool editing : {false, true}) {
        for (const auto* bytes : versions) {
            ecs::World loadedWorld;
            scene::World loaded(loadedWorld);
            loaded.SetBakedLightmapAssetId({1, 2});
            auto result = editing ? serializer.LoadForEditing(loaded, *bytes)
                                  : serializer.Load(loaded, *bytes);
            ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
            EXPECT_EQ(loaded.GetBakedLightmapAssetId(), bytes == &v6 ? core::AssetId{} : lightmap);
            EXPECT_EQ(loaded.GetLightmapBakeSettings(),
                      (bytes == &v9   ? authored
                       : bytes == &v8 ? scene::LightmapBakeSettings{32.F, 4096}
                                      : scene::LightmapBakeSettings{}));
            EXPECT_EQ(loaded.GetLightmaps(), nullptr);
            const auto receiver = loaded.FindBySceneId(id);
            ASSERT_TRUE(receiver);
            EXPECT_EQ(loaded.FindByTag("Baked receiver"), receiver);
        }
    }
}

TEST(SceneSerializer, SaveLoadOneEntity) {
    core::TypeRegistry typeRegistry;
    ecs::World world;
    scene::World sceneWorld(world);
    scene::Serializer serializer(typeRegistry);

    auto e = sceneWorld.CreateEntity().Unwrap();
    auto& t = world.GetComponent<scene::Transform>(e).Unwrap().get();
    t.position = duct::math::float3{1.0F, 2.0F, 3.0F};

    auto saveResult = serializer.Save(sceneWorld);
    ASSERT_TRUE(saveResult.IsOk());
    auto data = saveResult.Unwrap();

    ecs::World world2;
    scene::World sceneWorld2(world2);
    ASSERT_TRUE(serializer.Load(sceneWorld2, data).IsOk());

    std::size_t found = 0;
    world2.ForEachEntityWith<const scene::Transform>(
        [&](ecs::EntityHandle /*entity*/, const scene::Transform& loaded) {
            ++found;
            ASSERT_TRUE(FloatEq(loaded.position.x, 1.0F));
            ASSERT_TRUE(FloatEq(loaded.position.y, 2.0F));
            ASSERT_TRUE(FloatEq(loaded.position.z, 3.0F));
        });
    ASSERT_EQ(found, 1u);
}

TEST(SceneSerializer, SaveLoadNamedEntity) {
    core::TypeRegistry typeRegistry;
    ecs::World world;
    scene::World sceneWorld(world);
    scene::Serializer serializer(typeRegistry);

    auto e = sceneWorld.CreateEntity().Unwrap();
    ASSERT_TRUE(sceneWorld.SetName(e, "TestEntity").IsOk());

    auto saveResult = serializer.Save(sceneWorld);
    ASSERT_TRUE(saveResult.IsOk());
    auto data = saveResult.Unwrap();

    ecs::World world2;
    scene::World sceneWorld2(world2);
    ASSERT_TRUE(serializer.Load(sceneWorld2, data).IsOk());

    auto names = sceneWorld2.FindByName("TestEntity");
    ASSERT_EQ(names.size(), 1u);
}

TEST(SceneSerializer, SaveLoadParentChild) {
    core::TypeRegistry typeRegistry;
    ecs::World world;
    scene::World sceneWorld(world);
    scene::Serializer serializer(typeRegistry);

    auto parent = sceneWorld.CreateEntity().Unwrap();
    auto child = sceneWorld.CreateEntity().Unwrap();
    ASSERT_TRUE(sceneWorld.SetName(parent, "Parent").IsOk());
    ASSERT_TRUE(sceneWorld.SetName(child, "Child").IsOk());
    ASSERT_TRUE(sceneWorld.SetParent(child, parent).IsOk());

    auto saveResult = serializer.Save(sceneWorld);
    ASSERT_TRUE(saveResult.IsOk());
    auto data = saveResult.Unwrap();

    ecs::World world2;
    scene::World sceneWorld2(world2);
    ASSERT_TRUE(serializer.Load(sceneWorld2, data).IsOk());

    auto loadedParents = sceneWorld2.FindByName("Parent");
    ASSERT_EQ(loadedParents.size(), 1u);
    auto loadedChildren = sceneWorld2.FindByName("Child");
    ASSERT_EQ(loadedChildren.size(), 1u);

    auto gotParent = sceneWorld2.GetParent(loadedChildren[0]);
    ASSERT_TRUE(gotParent.has_value());
    ASSERT_TRUE(gotParent.value() == loadedParents[0]);
}

TEST(SceneSerializer, CurrentFormatRoundTripPreservesRootAndChildOrder) {
    core::TypeRegistry types;
    ecs::World sourceWorld;
    scene::World source(sourceWorld);
    scene::Serializer serializer(types);
    const auto first = source.CreateEntity().Unwrap();
    const auto parent = source.CreateEntity().Unwrap();
    const auto a = source.CreateEntity().Unwrap();
    const auto b = source.CreateEntity().Unwrap();
    ASSERT_TRUE(source.SetParent(a, parent).IsOk());
    ASSERT_TRUE(source.SetParentAt(b, parent, 0).IsOk());
    ASSERT_TRUE(source.ClearParentAt(parent, 0).IsOk());

    const auto saved = serializer.Save(source);
    ASSERT_TRUE(saved.IsOk()) << saved.GetError().Message();
    EXPECT_EQ(ReadU32Le(saved.Unwrap(), 4), 10U);
    ecs::World targetWorld;
    scene::World target(targetWorld);
    ASSERT_TRUE(serializer.Load(target, saved.Unwrap()).IsOk());
    const auto load = [&](auto handle) {
        return *target.FindBySceneId(*source.GetSceneId(handle));
    };
    EXPECT_EQ(target.GetRootEntities(), (std::vector{load(parent), load(first)}));
    EXPECT_EQ(target.GetChildren(load(parent)), (std::vector{load(b), load(a)}));
}

TEST(SceneSerializer, GroupsRoundTripDeterministicallyAndRejectMalformedReferences) {
    core::TypeRegistry types;
    scene::Serializer serializer(types);
    ecs::World storage;
    scene::World world(storage);
    const auto a = *world.GetSceneId(world.CreateEntity().Unwrap());
    const auto b = *world.GetSceneId(world.CreateEntity().Unwrap());
    const auto baseline = serializer.Save(world);
    ASSERT_TRUE(baseline.IsOk());
    constexpr std::size_t kEmptyGroupsBytes = 16;
    const auto groupStart = baseline.Unwrap().size() - kEmptyGroupsBytes;

    const scene::SceneLayerId lights{11, 12};
    const scene::SceneLayerId props{21, 22};
    const scene::SelectionSetId stage{31, 32};
    const scene::SelectionSetId actors{41, 42};
    ASSERT_TRUE(world.InsertLayerAt({lights, "A", {1, 2, 3}, true, false}, 1).IsOk());
    ASSERT_TRUE(world.InsertLayerAt({props, "B", {4, 5, 6}, false, true}, 2).IsOk());
    ASSERT_TRUE(world.MoveLayer(props, 1).IsOk());
    ASSERT_TRUE(world.SetLayerColor(scene::kDefaultSceneLayerId, {7, 8, 9}).IsOk());
    ASSERT_TRUE(world.SetLayerFlags(scene::kDefaultSceneLayerId, false, true).IsOk());
    ASSERT_TRUE(world.SetEntityLayer(b, lights).IsOk());
    ASSERT_TRUE(world.SetEntityLayer(a, props).IsOk());
    ASSERT_TRUE(world.InsertSelectionSetAt({stage, "C", {b, a}}, 0).IsOk());
    ASSERT_TRUE(world.InsertSelectionSetAt({actors, "D", {a}}, 0).IsOk());
    ASSERT_TRUE(world.MoveSelectionSet(stage, 0).IsOk());
    const auto saved = serializer.Save(world);
    ASSERT_TRUE(saved.IsOk()) << saved.GetError().Message();

    ecs::World loadedStorage;
    scene::World loaded(loadedStorage);
    ASSERT_TRUE(serializer.LoadForEditing(loaded, saved.Unwrap()).IsOk());
    ASSERT_EQ(loaded.GetLayers().size(), 3U);
    EXPECT_EQ(loaded.GetLayers()[0].colorSrgb, (std::array<std::uint8_t, 3>{7, 8, 9}));
    EXPECT_TRUE(loaded.GetLayers()[0].locked);
    EXPECT_EQ(loaded.GetLayers()[1].id, props);
    EXPECT_EQ(loaded.GetLayers()[2].id, lights);
    EXPECT_TRUE(loaded.FindLayer(lights)->hidden);
    EXPECT_TRUE(loaded.FindLayer(props)->locked);
    EXPECT_EQ(loaded.GetEntityLayer(a), props);
    EXPECT_EQ(loaded.GetEntityLayer(b), lights);
    ASSERT_EQ(loaded.GetSelectionSets().size(), 2U);
    EXPECT_EQ(loaded.GetSelectionSets()[0].id, stage);
    EXPECT_EQ(loaded.GetSelectionSets()[1].id, actors);
    EXPECT_EQ(loaded.GetSelectionSets()[0].members, (std::vector{b, a}));
    const auto resaved = serializer.Save(loaded);
    ASSERT_TRUE(resaved.IsOk());
    EXPECT_EQ(resaved.Unwrap(), saved.Unwrap());
    const auto names = scene::ReadEntityNames(saved.Unwrap());
    ASSERT_TRUE(names.IsOk());
    EXPECT_EQ(names.Unwrap().size(), 2U);

    constexpr std::size_t kLayerBytes = 16 + 4 + 1 + 3 + 1;
    const auto layers = groupStart + 4 + 4;
    const auto assignments = layers + 2 * kLayerBytes + 4;
    const auto sets = assignments + 2 * 32 + 4;
    const auto firstMembers = sets + 16 + 4 + 1 + 4;
    const auto secondSet = firstMembers + 2 * 16;
    const auto& bytes = saved.Unwrap();
    EXPECT_EQ(ReadSceneEntityIdLe(bytes, assignments), a);

    const auto rejected = [&](std::vector<std::byte> corrupted) {
        ecs::World targetStorage;
        scene::World target(targetStorage);
        const auto result = serializer.Load(target, corrupted);
        EXPECT_TRUE(result.IsErr());
        if (result.IsErr())
            EXPECT_EQ(result.GetError().Code(), ErrorCode::InvalidData);
        EXPECT_EQ(target.EntityCount(), 0U);
        EXPECT_EQ(target.GetLayers().size(), 1U);
        EXPECT_TRUE(target.GetSelectionSets().empty());
    };
    for (const auto flags : {groupStart, layers + kLayerBytes - 1}) {
        SCOPED_TRACE(flags);
        auto corrupted = bytes;
        corrupted[flags] = std::byte{0x80};
        rejected(std::move(corrupted));
    }
    for (const auto reference : {assignments, assignments + 16, firstMembers}) {
        SCOPED_TRACE(reference);
        auto corrupted = bytes;
        std::fill_n(corrupted.begin() + static_cast<std::ptrdiff_t>(reference), 16, std::byte{});
        rejected(std::move(corrupted));
    }
    for (const auto& [first, duplicate] :
         {std::pair{layers, layers + kLayerBytes}, std::pair{assignments, assignments + 32},
          std::pair{sets, secondSet}, std::pair{firstMembers, firstMembers + 16}}) {
        SCOPED_TRACE(duplicate);
        auto corrupted = bytes;
        std::copy_n(bytes.begin() + static_cast<std::ptrdiff_t>(first), 16,
                    corrupted.begin() + static_cast<std::ptrdiff_t>(duplicate));
        rejected(std::move(corrupted));
    }
    auto trailing = bytes;
    trailing.push_back(std::byte{0x40});
    rejected(std::move(trailing));
}

TEST(SceneSerializer, SaveLoadTag) {
    core::TypeRegistry typeRegistry;
    ecs::World world;
    scene::World sceneWorld(world);
    scene::Serializer serializer(typeRegistry);

    auto e = sceneWorld.CreateEntity().Unwrap();
    ASSERT_TRUE(sceneWorld.SetTag(e, "MainCamera").IsOk());

    auto saveResult = serializer.Save(sceneWorld);
    ASSERT_TRUE(saveResult.IsOk());
    auto data = saveResult.Unwrap();

    ecs::World world2;
    scene::World sceneWorld2(world2);
    ASSERT_TRUE(serializer.Load(sceneWorld2, data).IsOk());

    auto found = sceneWorld2.FindByTag("MainCamera");
    ASSERT_TRUE(found.has_value());
}

TEST(SceneSerializer, NoPlaceholderRowsForAbsentComponents) {
    // N transform-only entities must produce exactly N records — records exist
    // only when the component exists.
    core::TypeRegistry typeRegistry;
    ecs::World world;
    scene::World sceneWorld(world);
    scene::Serializer serializer(typeRegistry);

    constexpr std::uint32_t kEntityCount = 32;
    for (std::uint32_t i = 0; i < kEntityCount; ++i) {
        (void)sceneWorld.CreateEntity().Unwrap();
    }

    auto saveResult = serializer.Save(sceneWorld);
    ASSERT_TRUE(saveResult.IsOk());
    auto data = saveResult.Unwrap();

    auto records = ParseRecords(data);
    ASSERT_EQ(records.size(), kEntityCount);
    for (const auto& record : records) {
        EXPECT_EQ(record.typeHash, scene::Transform::StaticTypeHash());
    }
}

TEST(SceneSerializer, SaveLoadMeshRendererRoundtrip) {
    core::TypeRegistry typeRegistry;
    ecs::World world;
    scene::World sceneWorld(world);
    scene::Serializer serializer(typeRegistry);

    auto e = sceneWorld.CreateEntity().Unwrap();
    auto addResult = world.AddComponent<scene::MeshRenderer>(e);
    ASSERT_TRUE(addResult.IsOk());
    auto& mr = addResult.Unwrap().get();
    mr.meshRef.assetId = core::AssetId{100, 200};
    mr.materials = {duct::resource::Ref<duct::resource::MaterialResource>{}};
    mr.materials.back().assetId = core::AssetId{300, 400};
    mr.visible = false;
    mr.mobility = scene::MeshMobility::Static;

    auto saveResult = serializer.Save(sceneWorld);
    ASSERT_TRUE(saveResult.IsOk());
    auto data = saveResult.Unwrap();

    ecs::World world2;
    scene::World sceneWorld2(world2);
    ASSERT_TRUE(serializer.Load(sceneWorld2, data).IsOk());

    std::size_t found = 0;
    world2.ForEachEntityWith<const scene::MeshRenderer>(
        [&](ecs::EntityHandle, const scene::MeshRenderer& loaded) {
            ++found;
            ASSERT_TRUE((loaded.meshRef.assetId == core::AssetId{100, 200}));
            ASSERT_EQ(loaded.materials.size(), 1U);
            ASSERT_TRUE((loaded.materials[0].assetId == core::AssetId{300, 400}));
            ASSERT_TRUE(loaded.visible == false);
            EXPECT_EQ(loaded.mobility, scene::MeshMobility::Static);
            ASSERT_TRUE(loaded.meshRef.GetCachedHandle().IsNull());
        });
    ASSERT_EQ(found, 1u);
}

TEST(SceneSerializer, LoadsEarlierMeshRendererSchemasWithDefaultMobility) {
    core::TypeRegistry sceneTypes;
    scene::Serializer serializer(sceneTypes);
    ecs::World sourceWorld;
    scene::World source(sourceWorld);
    const auto entity = source.CreateEntity().Unwrap();
    const auto id = source.GetSceneId(entity).value();
    const auto seed = serializer.Save(source);
    ASSERT_TRUE(seed.IsOk()) << FormatError(seed.GetError());
    const auto check = [&]<typename T>(const T& value, std::uint32_t version) {
        SCOPED_TRACE(version);
        core::TypeRegistry payloadTypes;
        serial::ReflectionRegistry reflection(payloadTypes);
        ASSERT_TRUE(T::RegisterReflection(reflection).IsOk());
        serial::BinaryWriter writer(payloadTypes);
        writer.BeginDocument();
        const auto written = writer.WriteObject(&value, T::StaticTypeHash());
        ASSERT_TRUE(written.IsOk()) << FormatError(written.GetError());
        auto payload = writer.EndDocument();
        ASSERT_TRUE(payload.IsOk()) << FormatError(payload.GetError());
        const auto data = AppendRecord(seed.Unwrap(), id, T::StaticTypeHash(), version,
                                       std::move(payload).Unwrap());
        for (const bool editing : {false, true}) {
            SCOPED_TRACE(editing);
            ecs::World world;
            scene::World loaded(world);
            const auto result =
                editing ? serializer.LoadForEditing(loaded, data) : serializer.Load(loaded, data);
            ASSERT_TRUE(result.IsOk()) << FormatError(result.GetError());
            EXPECT_TRUE(result.Unwrap().unknownComponents.empty());
            const auto found = loaded.FindBySceneId(id);
            ASSERT_TRUE(found.has_value());
            const auto* mesh = world.TryGetComponent<scene::MeshRenderer>(*found);
            ASSERT_NE(mesh, nullptr);
            EXPECT_EQ(mesh->meshRef.assetId, value.meshRef);
            EXPECT_FALSE(mesh->visible);
            EXPECT_EQ(mesh->mobility, scene::MeshMobility::Movable);
            if constexpr (requires { value.materials; }) {
                ASSERT_EQ(mesh->materials.size(), 1U);
                EXPECT_EQ(mesh->materials[0].assetId, value.materials[0].assetId);
            } else {
                EXPECT_TRUE(mesh->materials.empty());
            }
        }
    };
    check(MeshRendererSchema1{}, 1);
    check(MeshRendererSchema2{}, 2);
}

TEST(SceneSerializer, SaveLoadMixedMeshRendererPresence) {
    core::TypeRegistry typeRegistry;
    ecs::World world;
    scene::World sceneWorld(world);
    scene::Serializer serializer(typeRegistry);

    auto e1 = sceneWorld.CreateEntity().Unwrap();
    ASSERT_TRUE(sceneWorld.SetName(e1, "WithMR").IsOk());
    auto addResult = world.AddComponent<scene::MeshRenderer>(e1);
    ASSERT_TRUE(addResult.IsOk());
    addResult.Unwrap().get().meshRef.assetId = core::AssetId{7, 7};

    auto e2 = sceneWorld.CreateEntity().Unwrap();
    ASSERT_TRUE(sceneWorld.SetName(e2, "WithoutMR").IsOk());

    auto saveResult = serializer.Save(sceneWorld);
    ASSERT_TRUE(saveResult.IsOk());
    auto data = saveResult.Unwrap();

    // The entity without MeshRenderer must have no MeshRenderer record.
    auto records = ParseRecords(data);
    std::size_t meshRecords = 0;
    for (const auto& record : records) {
        if (record.typeHash == scene::MeshRenderer::StaticTypeHash()) {
            ++meshRecords;
        }
    }
    ASSERT_EQ(meshRecords, 1u);

    ecs::World world2;
    scene::World sceneWorld2(world2);
    ASSERT_TRUE(serializer.Load(sceneWorld2, data).IsOk());

    auto with = sceneWorld2.FindByName("WithMR");
    ASSERT_EQ(with.size(), 1u);
    auto* mr = world2.TryGetComponent<scene::MeshRenderer>(with[0]);
    ASSERT_TRUE(mr != nullptr);
    ASSERT_TRUE((mr->meshRef.assetId == core::AssetId{7, 7}));

    auto without = sceneWorld2.FindByName("WithoutMR");
    ASSERT_EQ(without.size(), 1u);
    ASSERT_TRUE(world2.TryGetComponent<scene::MeshRenderer>(without[0]) == nullptr);
}

TEST(SceneSerializer, SaveLoadDirectionalLightRoundtrip) {
    core::TypeRegistry typeRegistry;
    ecs::World world;
    scene::World sceneWorld(world);
    scene::Serializer serializer(typeRegistry);

    auto e = sceneWorld.CreateEntity().Unwrap();
    auto addResult = world.AddComponent<scene::DirectionalLight>(e);
    ASSERT_TRUE(addResult.IsOk());
    auto& light = addResult.Unwrap().get();
    scene::Transform pose;
    pose.rotation = math::TryFromToRotation({0, 0, -1}, {0, -1, 0.25F}).Unwrap();
    ASSERT_TRUE(sceneWorld.SetTransform(e, pose).IsOk());
    light.color = duct::math::float3{0.7F, 0.8F, 1.0F};
    light.intensity = 2.5F;
    light.ambientStrength = 0.05F;

    auto saveResult = serializer.Save(sceneWorld);
    ASSERT_TRUE(saveResult.IsOk());
    auto data = saveResult.Unwrap();

    ecs::World world2;
    scene::World sceneWorld2(world2);
    ASSERT_TRUE(serializer.Load(sceneWorld2, data).IsOk());

    std::size_t found = 0;
    world2.ForEachEntityWith<const scene::DirectionalLight>(
        [&](ecs::EntityHandle entity, const scene::DirectionalLight& loaded) {
            ++found;
            const auto* loadedPose = world2.TryGetComponent<scene::Transform>(entity);
            ASSERT_NE(loadedPose, nullptr);
            EXPECT_EQ(loadedPose->rotation, pose.rotation);
            ASSERT_TRUE(duct::math::NearlyEqual(loaded.color, light.color));
            ASSERT_TRUE(FloatEq(loaded.intensity, light.intensity));
            ASSERT_TRUE(FloatEq(loaded.ambientStrength, light.ambientStrength));
        });
    ASSERT_EQ(found, 1u);
}

TEST(SceneSerializer, OceanPersistsAndSurvivesSubtreeSnapshots) {
    core::TypeRegistry types;
    ecs::World ecs;
    scene::World world(ecs);
    scene::Serializer serializer(types);
    const auto created = world.CreateEntity();
    ASSERT_TRUE(created.IsOk());
    const auto entity = created.Unwrap();
    ASSERT_TRUE(world.SetTransform(entity, {.position = {1, 4, 2}}).IsOk());
    scene::OceanComponent authored;
    scene::ApplyOceanPreset(authored, scene::OceanPreset::Storm);
    authored.quality = scene::OceanQuality::Ultra;
    authored.swellWavelength = 1200.0F;
    authored.waterScatterColor = {.02F, .08F, .12F};
    authored.capillaryStrength = 0.25F;
    authored.waveOcclusionStrength = 0.75F;
    authored.langmuirStrength = 0.35F;
    authored.spindriftStrength = 0.6F;
    authored.refractionStrength = 0.4F;
    authored.causticsStrength = 1.5F;
    authored.contactFoamWidth = 1.2F;
    authored.ssrStrength = 0.375F;
    authored.foamFreshDecay = 0.5F;
    authored.foamOldDecay = 0.03F;
    authored.foamAgingTransfer = 0.7F;
    authored.foamDiffusion = 0.2F;
    authored.bubbleColor = {0.2F, 0.65F, 0.5F};
    authored.foamOldColorScale = 0.91F;
    authored.debugView = scene::OceanDebugView::SsrConfidence;
    ASSERT_TRUE(ecs.AddComponent<scene::OceanComponent>(entity, authored).IsOk());

    const auto saved = serializer.Save(world);
    ASSERT_TRUE(saved.IsOk()) << FormatError(saved.GetError());
    const auto records = ParseRecords(saved.Unwrap());
    const auto record = std::ranges::find(records, scene::OceanComponent::StaticTypeHash(),
                                          &SceneRecordView::typeHash);
    ASSERT_NE(record, records.end());
    EXPECT_EQ(record->schemaVersion, 5U);
    duct::ecs::World decodedEcs, clonedEcs, restoredEcs;
    scene::World decoded(decodedEcs), clone(clonedEcs), restored(restoredEcs);
    ASSERT_TRUE(serializer.Load(decoded, saved.Unwrap()).IsOk());
    ASSERT_TRUE(world.InitializeSnapshotCodecs().IsOk());
    ASSERT_TRUE(world.CloneTo(clone).IsOk());
    const auto snapshot = world.CaptureSubtree(entity);
    ASSERT_TRUE(snapshot.IsOk()) << FormatError(snapshot.GetError());
    ASSERT_TRUE(restored.InitializeSnapshotCodecs().IsOk());
    const auto restoredSubtree = restored.RestoreSubtree(snapshot.Unwrap());
    ASSERT_TRUE(restoredSubtree.IsOk()) << FormatError(restoredSubtree.GetError());
    for (const auto& [candidate, path] :
         {std::pair{&decoded, "scene file"}, std::pair{&clone, "scene clone"},
          std::pair{&restored, "subtree restore"}}) {
        SCOPED_TRACE(path);
        const auto found = candidate->FindBySceneId(*world.GetSceneId(entity));
        ASSERT_TRUE(found);
        const auto* ocean = candidate->GetWorld().TryGetComponent<scene::OceanComponent>(*found);
        ASSERT_NE(ocean, nullptr);
        EXPECT_EQ(ocean->quality, authored.quality);
        EXPECT_EQ(ocean->preset, authored.preset);
        EXPECT_EQ(ocean->waterScatterColor, authored.waterScatterColor);
        EXPECT_FLOAT_EQ(ocean->swellWavelength, authored.swellWavelength);
        EXPECT_FLOAT_EQ(ocean->foamJacobianThreshold, authored.foamJacobianThreshold);
        EXPECT_FLOAT_EQ(ocean->capillaryStrength, authored.capillaryStrength);
        EXPECT_FLOAT_EQ(ocean->waveOcclusionStrength, authored.waveOcclusionStrength);
        EXPECT_FLOAT_EQ(ocean->langmuirStrength, authored.langmuirStrength);
        EXPECT_FLOAT_EQ(ocean->spindriftStrength, authored.spindriftStrength);
        EXPECT_FLOAT_EQ(ocean->refractionStrength, authored.refractionStrength);
        EXPECT_FLOAT_EQ(ocean->causticsStrength, authored.causticsStrength);
        EXPECT_FLOAT_EQ(ocean->contactFoamWidth, authored.contactFoamWidth);
        EXPECT_FLOAT_EQ(ocean->ssrStrength, authored.ssrStrength);
        EXPECT_FLOAT_EQ(ocean->foamFreshDecay, authored.foamFreshDecay);
        EXPECT_FLOAT_EQ(ocean->foamOldDecay, authored.foamOldDecay);
        EXPECT_FLOAT_EQ(ocean->foamAgingTransfer, authored.foamAgingTransfer);
        EXPECT_FLOAT_EQ(ocean->foamDiffusion, authored.foamDiffusion);
        EXPECT_EQ(ocean->bubbleColor, authored.bubbleColor);
        EXPECT_FLOAT_EQ(ocean->foamOldColorScale, authored.foamOldColorScale);
        EXPECT_EQ(ocean->debugView, scene::OceanDebugView::SsrConfidence);
    }
}

TEST(SceneSerializer, OceanEarlierSchemasPreserveAuthoredValuesAndDefaultMissingFields) {
    core::TypeRegistry types;
    scene::Serializer serializer(types);
    ecs::World originalEcs;
    scene::World original(originalEcs);
    const auto entity = original.CreateEntity().Unwrap();
    const auto id = *original.GetSceneId(entity);
    auto saved = serializer.Save(original);
    ASSERT_TRUE(saved.IsOk());

    const auto hash = scene::OceanComponent::StaticTypeHash();
    for (const std::uint32_t version : {1U, 2U, 3U, 4U}) {
        SCOPED_TRACE(version);
        auto schema = types.GetComponentType(hash).Unwrap().get();
        schema.schemaVersion = version;
        std::erase_if(schema.properties,
                      [version](const auto& property) { return property.version > version; });
        core::TypeRegistry payloadTypes;
        ASSERT_TRUE(
            payloadTypes.RegisterEnum(types.GetEnumType("duct::scene::OceanPreset").Unwrap().get())
                .IsOk());
        ASSERT_TRUE(
            payloadTypes.RegisterEnum(types.GetEnumType("duct::scene::OceanQuality").Unwrap().get())
                .IsOk());
        ASSERT_TRUE(
            payloadTypes
                .RegisterEnum(types.GetEnumType("duct::scene::OceanDebugView").Unwrap().get())
                .IsOk());
        ASSERT_TRUE(payloadTypes.RegisterComponent(std::move(schema)).IsOk());

        const scene::OceanComponent authored{.capillaryStrength = 0.25F,
                                             .waveOcclusionStrength = 0.75F,
                                             .shortWaveFade = 0.42F,
                                             .causticsStrength = 1.75F,
                                             .bubbleColor = {0.8F, 0.9F, 1.0F},
                                             .foamFreshDecay = 4.0F,
                                             .foamOldDecay = 0.4F,
                                             .foamAgingTransfer = 1.25F,
                                             .foamDiffusion = 0.04F,
                                             .foamOldColorScale = 0.68F,
                                             .langmuirStrength = 0.4F,
                                             .spindriftStrength = 0.6F};
        serial::BinaryWriter writer(payloadTypes);
        writer.BeginDocument();
        ASSERT_TRUE(writer.WriteObject(&authored, hash).IsOk());
        const auto payload = writer.EndDocument();
        ASSERT_TRUE(payload.IsOk());
        const auto data = AppendRecord(saved.Unwrap(), id, hash, version, payload.Unwrap());

        ecs::World restoredEcs;
        scene::World restored(restoredEcs);
        const auto loaded = serializer.LoadForEditing(restored, data);
        ASSERT_TRUE(loaded.IsOk()) << FormatError(loaded.GetError());
        EXPECT_TRUE(loaded.Unwrap().unknownComponents.empty());
        const auto found = restored.FindBySceneId(id);
        ASSERT_TRUE(found);
        const auto* ocean = restoredEcs.TryGetComponent<scene::OceanComponent>(*found);
        ASSERT_NE(ocean, nullptr);
        EXPECT_FLOAT_EQ(ocean->shortWaveFade, authored.shortWaveFade);
        EXPECT_FLOAT_EQ(ocean->capillaryStrength,
                        version >= 2 ? authored.capillaryStrength : 0.40F);
        EXPECT_FLOAT_EQ(ocean->waveOcclusionStrength,
                        version >= 2 ? authored.waveOcclusionStrength : 1.0F);
        EXPECT_FLOAT_EQ(ocean->langmuirStrength, version >= 3 ? authored.langmuirStrength : 1.0F);
        EXPECT_FLOAT_EQ(ocean->spindriftStrength, version >= 3 ? authored.spindriftStrength : 1.0F);
        EXPECT_FLOAT_EQ(ocean->refractionStrength, 1.0F);
        EXPECT_FLOAT_EQ(ocean->causticsStrength, version >= 4 ? 1.75F : 1.0F);
        EXPECT_FLOAT_EQ(ocean->ssrStrength, 1.0F);
        EXPECT_FLOAT_EQ(ocean->contactFoamWidth, 0.65F);
        EXPECT_FLOAT_EQ(ocean->foamFreshDecay, authored.foamFreshDecay);
        EXPECT_FLOAT_EQ(ocean->foamOldDecay, authored.foamOldDecay);
        EXPECT_FLOAT_EQ(ocean->foamAgingTransfer, authored.foamAgingTransfer);
        EXPECT_FLOAT_EQ(ocean->foamDiffusion, authored.foamDiffusion);
        EXPECT_EQ(ocean->bubbleColor, authored.bubbleColor);
        EXPECT_FLOAT_EQ(ocean->foamOldColorScale, authored.foamOldColorScale);
        const auto upgraded = serializer.Save(restored);
        ASSERT_TRUE(upgraded.IsOk()) << FormatError(upgraded.GetError());
        const auto records = ParseRecords(upgraded.Unwrap());
        const auto current = std::ranges::find(records, hash, &SceneRecordView::typeHash);
        ASSERT_NE(current, records.end());
        EXPECT_EQ(current->schemaVersion, 5U);
        ecs::World roundTripEcs;
        scene::World roundTrip(roundTripEcs);
        const auto reloaded = serializer.Load(roundTrip, upgraded.Unwrap());
        ASSERT_TRUE(reloaded.IsOk()) << FormatError(reloaded.GetError());
        const auto encodedAgain = serializer.Save(roundTrip);
        ASSERT_TRUE(encodedAgain.IsOk()) << FormatError(encodedAgain.GetError());
        EXPECT_EQ(upgraded.Unwrap(), encodedAgain.Unwrap());
    }
}

TEST(SceneSerializer, SaveLoadEnvironmentRoundtrip) {
    core::TypeRegistry typeRegistry;
    ecs::World world;
    scene::World sceneWorld(world);
    scene::Serializer serializer(typeRegistry);

    auto e = sceneWorld.CreateEntity().Unwrap();
    auto addResult = world.AddComponent<scene::EnvironmentComponent>(e);
    ASSERT_TRUE(addResult.IsOk());
    auto& environment = addResult.Unwrap().get();
    environment.environment.assetId = core::AssetId{0xA0A0U, 0xB0B0U};
    environment.environment.CacheHandle({55, 6});
    environment.isActive = false;
    environment.exposureMode = scene::ExposureMode::Auto;
    environment.manualEV = 2.5F;
    environment.compensationEV = -1.25F;
    environment.minEV = -12.0F;
    environment.maxEV = 12.0F;
    environment.lowPercent = 15.0F;
    environment.highPercent = 85.0F;
    environment.speedUp = 4.0F;
    environment.speedDown = 2.0F;
    environment.aoEnabled = false;
    environment.aoRadius = 0.80F;
    environment.aoIntensity = 0.35F;
    environment.bloomEnabled = true;
    environment.bloomIntensity = 0.37F;
    environment.bloomThreshold = 2.4F;
    environment.bloomSoftKnee = 0.23F;
    environment.bloomFilterRadius = 1.5F;

    auto saveResult = serializer.Save(sceneWorld);
    ASSERT_TRUE(saveResult.IsOk());
    auto data = saveResult.Unwrap();
    const auto records = ParseRecords(data);
    const auto record = std::ranges::find(records, scene::EnvironmentComponent::StaticTypeHash(),
                                          &SceneRecordView::typeHash);
    ASSERT_NE(record, records.end());
    EXPECT_EQ(record->schemaVersion, 8U);

    ecs::World world2;
    scene::World sceneWorld2(world2);
    ASSERT_TRUE(serializer.Load(sceneWorld2, data).IsOk());

    ecs::World playWorld;
    scene::World play(playWorld);
    ASSERT_TRUE(sceneWorld.InitializeSnapshotCodecs().IsOk());
    const auto cloned = sceneWorld.CloneTo(play);
    ASSERT_TRUE(cloned.IsOk()) << FormatError(cloned.GetError());
    const auto id = sceneWorld.GetSceneId(e).value();
    for (auto* copy : {&sceneWorld2, &play}) {
        const auto entity = copy->FindBySceneId(id);
        ASSERT_TRUE(entity.has_value());
        const auto* loaded = copy->GetWorld().TryGetComponent<scene::EnvironmentComponent>(*entity);
        ASSERT_NE(loaded, nullptr);
        EXPECT_EQ(loaded->environment.assetId, environment.environment.assetId);
        EXPECT_TRUE(loaded->environment.GetCachedHandle().IsNull());
        EXPECT_FALSE(loaded->isActive);
        EXPECT_EQ(loaded->Exposure(), environment.Exposure());
        EXPECT_EQ(loaded->aoEnabled, environment.aoEnabled);
        EXPECT_FLOAT_EQ(loaded->aoRadius, environment.aoRadius);
        EXPECT_FLOAT_EQ(loaded->aoIntensity, environment.aoIntensity);
        EXPECT_EQ(loaded->Bloom(), environment.Bloom());
    }
}

TEST(SceneSerializer, EnvironmentSchema1LoadsTypedWithNeutralExposureInBothReaders) {
    core::TypeRegistry payloadTypes;
    serial::ReflectionRegistry reflection(payloadTypes);
    ASSERT_TRUE(EnvironmentSchema1::RegisterReflection(reflection).IsOk());
    const EnvironmentSchema1 authored;
    serial::BinaryWriter writer(payloadTypes);
    writer.BeginDocument();
    ASSERT_TRUE(writer.WriteObject(&authored, EnvironmentSchema1::StaticTypeHash()).IsOk());
    auto payload = writer.EndDocument();
    ASSERT_TRUE(payload.IsOk());
    core::TypeRegistry sceneTypes;
    scene::Serializer serializer(sceneTypes);
    ecs::World sourceWorld;
    scene::World source(sourceWorld);
    const auto sourceEntity = source.CreateEntity().Unwrap();
    const auto id = source.GetSceneId(sourceEntity).value();
    auto seed = serializer.Save(source);
    ASSERT_TRUE(seed.IsOk()) << FormatError(seed.GetError());
    const auto data =
        AppendRecord(std::move(seed).Unwrap(), id, EnvironmentSchema1::StaticTypeHash(), 1,
                     std::move(payload).Unwrap());
    for (const bool editing : {false, true}) {
        SCOPED_TRACE(editing);
        ecs::World world;
        scene::World reopened(world);
        auto loaded =
            editing ? serializer.LoadForEditing(reopened, data) : serializer.Load(reopened, data);
        ASSERT_TRUE(loaded.IsOk()) << FormatError(loaded.GetError());
        EXPECT_TRUE(loaded.Unwrap().unknownComponents.empty());
        const auto entity = reopened.FindBySceneId(id);
        ASSERT_TRUE(entity.has_value());
        const auto* sky = world.TryGetComponent<scene::EnvironmentComponent>(*entity);
        ASSERT_NE(sky, nullptr);
        EXPECT_EQ(sky->environment.assetId, authored.environment);
        EXPECT_EQ(sky->isActive, authored.isActive);
        EXPECT_EQ(sky->Exposure(),
                  (scene::ExposureSettings{scene::ExposureMode::Manual, 0.0F, 0.0F, -16.0F, 24.0F,
                                           5.0F, 90.0F, 3.0F, 1.0F}));
        EXPECT_EQ(scene::ComputeExposureMultiplier(sky->manualEV, sky->compensationEV), 1.0F);
        EXPECT_TRUE(sky->aoEnabled);
        EXPECT_FLOAT_EQ(sky->aoRadius, 0.45F);
        EXPECT_FLOAT_EQ(sky->aoIntensity, 1.0F);
        EXPECT_EQ(sky->Bloom(), scene::kDefaultBloomSettings);
        EXPECT_EQ(sky->PhysicalSky(), scene::kDefaultPhysicalSkySettings);
    }
}

void ExpectHistoricalEnvironmentFields(std::uint32_t version) {
    core::TypeRegistry sceneTypes;
    serial::ReflectionRegistry reflection(sceneTypes);
    ASSERT_TRUE(scene::EnvironmentComponent::RegisterReflection(reflection).IsOk());
    const auto hash = scene::EnvironmentComponent::StaticTypeHash();
    const auto current = sceneTypes.GetComponentType(hash);
    ASSERT_TRUE(current.IsOk());
    auto schema = current.Unwrap().get();
    schema.schemaVersion = version;
    // Freeze the old wire order independently of the current reflection order.
    schema.properties.clear();
    const auto& currentFields = current.Unwrap().get().properties;
    for (const auto* name :
         {"environment", "isActive", "exposureMode", "manualEV", "compensationEV", "minEV", "maxEV",
          "lowPercent", "highPercent", "speedUp", "speedDown"}) {
        const auto field = std::ranges::find(currentFields, name, &core::PropertyInfo::name);
        ASSERT_NE(field, currentFields.end()) << name;
        schema.properties.push_back(*field);
    }
    if (version >= 3) {
        for (const auto* name : {"aoEnabled", "aoRadius", "aoIntensity"}) {
            const auto field = std::ranges::find(currentFields, name, &core::PropertyInfo::name);
            ASSERT_NE(field, currentFields.end()) << name;
            schema.properties.push_back(*field);
        }
    }
    if (version >= 4) {
        for (const auto* name : {"bloomEnabled", "bloomIntensity", "bloomThreshold",
                                 "bloomSoftKnee", "bloomFilterRadius"}) {
            const auto field = std::ranges::find(currentFields, name, &core::PropertyInfo::name);
            ASSERT_NE(field, currentFields.end()) << name;
            schema.properties.push_back(*field);
        }
    }
    if (version == 5) {
        // The old enum's underlying byte carried TAA = 1 after all v4 properties.
        schema.properties.push_back({
            .name = "antiAliasing",
            .size = 1,
            .type = core::PropertyType::Uint8,
            .version = 5,
            .access = {
                .kind = core::PropertyAccessKind::Callback,
                .getter =
                    [](const void*, void* value) {
                        *static_cast<std::uint8_t*>(value) = 1;
                        return Result<void>::Ok();
                    },
                .setter = [](void*, const void*) { return Result<void>::Ok(); },
            },
        });
    }
    if (version == 7) {
        for (const auto* name :
             {"skyMode", "skyIntensity", "skyHaze", "skyOzone", "skyGroundAlbedo", "skyShowSunDisk",
              "skyAerialPerspective", "fogEnabled", "fogDensity", "fogHeight", "fogHeightFalloff",
              "fogStartDistance", "fogMaxOpacity", "fogColor", "fogSunInscattering"}) {
            const auto field = std::ranges::find(currentFields, name, &core::PropertyInfo::name);
            ASSERT_NE(field, currentFields.end()) << name;
            schema.properties.push_back(*field);
        }
    }
    core::TypeRegistry payloadTypes;
    const auto exposureMode = sceneTypes.GetEnumType("duct::scene::ExposureMode");
    ASSERT_TRUE(exposureMode.IsOk());
    ASSERT_TRUE(payloadTypes.RegisterEnum(exposureMode.Unwrap().get()).IsOk());
    if (version == 7) {
        const auto skyMode = sceneTypes.GetEnumType("duct::scene::SkyMode");
        ASSERT_TRUE(skyMode.IsOk());
        ASSERT_TRUE(payloadTypes.RegisterEnum(skyMode.Unwrap().get()).IsOk());
    }
    ASSERT_TRUE(payloadTypes.RegisterComponent(std::move(schema)).IsOk());
    const scene::EnvironmentComponent authored{.environment = {.assetId = {36, 7}},
                                               .isActive = false,
                                               .exposureMode = scene::ExposureMode::Auto,
                                               .manualEV = 2.5F,
                                               .compensationEV = -1.25F,
                                               .minEV = -12.0F,
                                               .maxEV = 16.0F,
                                               .lowPercent = 10.0F,
                                               .highPercent = 80.0F,
                                               .speedUp = 4.0F,
                                               .speedDown = 2.0F,
                                               .aoEnabled = false,
                                               .aoRadius = 0.7F,
                                               .aoIntensity = 0.3F,
                                               .bloomEnabled = true,
                                               .bloomIntensity = 0.25F,
                                               .skyMode = scene::SkyMode::Physical,
                                               .fogEnabled = true,
                                               .fogDensity = .145F};
    serial::BinaryWriter writer(payloadTypes);
    writer.BeginDocument();
    const auto written = writer.WriteObject(&authored, hash);
    ASSERT_TRUE(written.IsOk()) << FormatError(written.GetError());
    auto payload = writer.EndDocument();
    ASSERT_TRUE(payload.IsOk());

    scene::Serializer serializer(sceneTypes);
    ecs::World sourceWorld;
    scene::World source(sourceWorld);
    const auto sourceEntity = source.CreateEntity().Unwrap();
    const auto id = source.GetSceneId(sourceEntity).value();
    auto seed = serializer.Save(source);
    ASSERT_TRUE(seed.IsOk());
    const auto data =
        AppendRecord(std::move(seed).Unwrap(), id, hash, version, std::move(payload).Unwrap());
    for (const bool editing : {false, true}) {
        SCOPED_TRACE(editing);
        ecs::World world;
        scene::World reopened(world);
        const auto loaded =
            editing ? serializer.LoadForEditing(reopened, data) : serializer.Load(reopened, data);
        ASSERT_TRUE(loaded.IsOk()) << FormatError(loaded.GetError());
        EXPECT_TRUE(loaded.Unwrap().unknownComponents.empty());
        const auto entity = reopened.FindBySceneId(id);
        ASSERT_TRUE(entity.has_value());
        const auto* sky = world.TryGetComponent<scene::EnvironmentComponent>(*entity);
        ASSERT_NE(sky, nullptr);
        EXPECT_EQ(sky->environment.assetId, authored.environment.assetId);
        EXPECT_EQ(sky->isActive, authored.isActive);
        EXPECT_EQ(sky->Exposure(), authored.Exposure());
        EXPECT_EQ(sky->aoEnabled, version == 2);
        EXPECT_FLOAT_EQ(sky->aoRadius, version == 2 ? 0.45F : authored.aoRadius);
        EXPECT_FLOAT_EQ(sky->aoIntensity, version == 2 ? 1.0F : authored.aoIntensity);
        EXPECT_EQ(sky->Bloom(), version >= 4 ? authored.Bloom() : scene::kDefaultBloomSettings);
        EXPECT_EQ(sky->PhysicalSky(),
                  version == 7 ? authored.PhysicalSky() : scene::kDefaultPhysicalSkySettings);
        EXPECT_FALSE(sky->fogVolumetric);
        EXPECT_FLOAT_EQ(sky->fogVolumetricDistance, 64.F);
        auto saved = serializer.Save(reopened);
        ASSERT_TRUE(saved.IsOk()) << FormatError(saved.GetError());
        ecs::World roundTripEcs;
        scene::World roundTrip(roundTripEcs);
        auto roundTripLoad = serializer.Load(roundTrip, saved.Unwrap());
        ASSERT_TRUE(roundTripLoad.IsOk()) << FormatError(roundTripLoad.GetError());
        const auto* reloaded = roundTripEcs.TryGetComponent<scene::EnvironmentComponent>(
            roundTrip.FindBySceneId(id).value());
        ASSERT_NE(reloaded, nullptr);
        EXPECT_EQ(reloaded->PhysicalSky(), sky->PhysicalSky());
        EXPECT_EQ(reloaded->Exposure(), sky->Exposure());
        EXPECT_EQ(reloaded->Bloom(), sky->Bloom());
    }
}

TEST(SceneSerializer, EnvironmentSchema2RetainsExposureAndDefaultsAmbientOcclusion) {
    ExpectHistoricalEnvironmentFields(2);
}

TEST(SceneSerializer, EnvironmentSchema3RetainsAmbientOcclusionAndDefaultsBloom) {
    ExpectHistoricalEnvironmentFields(3);
}

TEST(SceneSerializer, EnvironmentSchema4RetainsBloom) {
    ExpectHistoricalEnvironmentFields(4);
}

TEST(SceneSerializer, EnvironmentSchema5IgnoresRetiredAntiAliasingAndRetainsAuthoredFields) {
    ExpectHistoricalEnvironmentFields(5);
}

TEST(SceneSerializer, EnvironmentSchema6KeepsHdriWithDefaultPhysicalFields) {
    ExpectHistoricalEnvironmentFields(6);
}

TEST(SceneSerializer, EnvironmentSchema7RetainsHeightFogAndDefaultsVolumetricOff) {
    ExpectHistoricalEnvironmentFields(7);
}

TEST(SceneSerializer, PhysicalSkyValidationKeepsHdriOpaqueAndRejectsNonfinitePhysicalFields) {
    using enum scene::PhysicalSkyFieldIssue;
    scene::EnvironmentComponent env;
    env.skyIntensity = std::numeric_limits<float>::infinity();
    EXPECT_EQ(scene::ValidatePhysicalSkyFields(env.PhysicalSky()), None);
    env.skyMode = scene::SkyMode::Physical;
    EXPECT_EQ(scene::ValidatePhysicalSkyFields(env.PhysicalSky()), Intensity);
    env.skyIntensity = 8.F;
    env.skyHaze = 0.F;
    env.skyOzone = 2.F;
    env.skyGroundAlbedo = {0.F, .45F, .9F};
    EXPECT_EQ(scene::ValidatePhysicalSkyFields(env.PhysicalSky()), None);
    env.skyGroundAlbedo.z = .901F;
    EXPECT_NE(scene::ValidatePhysicalSkyFields(env.PhysicalSky()), None);
    env.skyGroundAlbedo.z = .9F;
    env.fogHeight = std::numeric_limits<float>::quiet_NaN();
    EXPECT_EQ(scene::ValidatePhysicalSkyFields(env.PhysicalSky()), None);
    EXPECT_EQ(scene::ValidateFogFields(env.PhysicalSky()), scene::FogFieldIssue::Height);
}

TEST(SceneSerializer, FogValidationWorksInHdriAndPhysical) {
    using enum scene::FogFieldIssue;
    scene::EnvironmentComponent env;
    for (const auto mode : {scene::SkyMode::Hdri, scene::SkyMode::Physical}) {
        env.skyMode = mode;
        env.fogEnabled = true;
        env.fogDensity = 1.0F;
        env.fogHeight = -25.F;
        env.fogStartDistance = 0.F;
        EXPECT_EQ(scene::ValidateFogFields(env.PhysicalSky()), None);
        env.fogStartDistance = -1.F;
        EXPECT_EQ(scene::ValidateFogFields(env.PhysicalSky()), StartDistance);
        env.fogStartDistance = 0.F;
        env.fogDensity = std::numeric_limits<float>::infinity();
        EXPECT_EQ(scene::ValidateFogFields(env.PhysicalSky()), Density);
        env.fogDensity = std::numeric_limits<float>::quiet_NaN();
        EXPECT_EQ(scene::ValidateFogFields(env.PhysicalSky()), Density);
    }
}

TEST(SceneSerializer, EnvironmentSchema8RoundTripsPhysicalAndVolumetricFields) {
    core::TypeRegistry types;
    scene::Serializer serializer(types);
    ecs::World world;
    scene::World authored(world);
    const auto entity = authored.CreateEntity().Unwrap();
    const auto id = authored.GetSceneId(entity).value();
    const scene::EnvironmentComponent settings{.skyMode = scene::SkyMode::Physical,
                                               .skyIntensity = 3.F,
                                               .skyHaze = 0.F,
                                               .skyOzone = 0.F,
                                               .skyGroundAlbedo = {.1F, .9F, 0.F},
                                               .skyShowSunDisk = false,
                                               .skyAerialPerspective = false,
                                               .fogEnabled = true,
                                               .fogDensity = .3F,
                                               .fogHeight = -20.F,
                                               .fogHeightFalloff = .2F,
                                               .fogStartDistance = 400.F,
                                               .fogMaxOpacity = .77F,
                                               .fogColor = {.9F, .1F, .3F},
                                               .fogSunInscattering = 2.F,
                                               .fogVolumetric = true,
                                               .fogVolumetricDistance = 96.F,
                                               .fogVolumetricAnisotropy = -.5F,
                                               .fogVolumetricExtinctionScale = 2.F};
    ASSERT_TRUE(world.AddComponent<scene::EnvironmentComponent>(entity, settings).IsOk());
    auto saved = serializer.Save(authored);
    ASSERT_TRUE(saved.IsOk()) << FormatError(saved.GetError());
    ecs::World reopenedEcs;
    scene::World reopened(reopenedEcs);
    auto loaded = serializer.Load(reopened, saved.Unwrap());
    ASSERT_TRUE(loaded.IsOk()) << FormatError(loaded.GetError());
    EXPECT_TRUE(loaded.Unwrap().unknownComponents.empty());
    const auto* environment = reopenedEcs.TryGetComponent<scene::EnvironmentComponent>(
        reopened.FindBySceneId(id).value());
    ASSERT_NE(environment, nullptr);
    EXPECT_TRUE(environment->environment.IsNull());
    EXPECT_EQ(environment->PhysicalSky(), settings.PhysicalSky());
}

TEST(SceneSerializer, BadMagicReturnsError) {
    core::TypeRegistry typeRegistry;
    ecs::World world;
    scene::World sceneWorld(world);
    scene::Serializer serializer(typeRegistry);

    auto data = MakeBytes({0xFF, 0xFF, 0xFF, 0xFF, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
                           0x00, 0x00, 0x00, 0x00});

    auto result = serializer.Load(sceneWorld, data);
    ASSERT_TRUE(result.IsErr());
    ASSERT_TRUE(result.GetError().Code() == ErrorCode::InvalidData);
}

TEST(SceneSerializer, UnsupportedOuterVersionReturnsSchemaMismatch) {
    core::TypeRegistry typeRegistry;
    ecs::World world;
    scene::World sceneWorld(world);
    scene::Serializer serializer(typeRegistry);

    for (const std::uint32_t version : {5U, scene::kSceneFormatVersion + 1U}) {
        std::vector<std::byte> data;
        AppendU32Le(data, kSceneMagic);
        AppendU32Le(data, version);
        AppendU32Le(data, 0);
        AppendU32Le(data, 0);

        auto result = serializer.Load(sceneWorld, data);
        ASSERT_TRUE(result.IsErr());
        ASSERT_TRUE(result.GetError().Code() == ErrorCode::SchemaVersionMismatch);
        ASSERT_EQ(world.GetEntityCount(), 0u);
    }
}

// Synthetic outer-format fixture: a v5 scene shell around embedded document bytes that use the
// v1 binary inner format. It is not the output of any revision's writer; it only locks the outer
// scene version gate (the current reader rejects it at the entry check below).
TEST(SceneSerializer, SyntheticV5OuterFormatFixtureRejectedWithSchemaMismatch) {
    const std::filesystem::path fixturePath =
        std::filesystem::path{DUCT_SCENE_COMPAT_FIXTURE_DIR} / "empty-scene-v5.scene";
    const auto data = ReadFileBytes(fixturePath);
    ASSERT_FALSE(data.empty());
    EXPECT_EQ(core::FormatSha256Hex(core::Sha256(std::span<const std::byte>{data})),
              std::string{kSyntheticV5SceneSha256});
    // Synthetic v5 outer shell with an intact header, not a corrupted file.
    EXPECT_EQ(ReadU32Le(data, 0), kSceneMagic);
    EXPECT_EQ(ReadU32Le(data, 4), 5U);

    core::TypeRegistry typeRegistry;
    ecs::World world;
    scene::World sceneWorld(world);
    scene::Serializer serializer(typeRegistry);

    auto result = serializer.Load(sceneWorld, data);
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), ErrorCode::SchemaVersionMismatch);
    EXPECT_EQ(world.GetEntityCount(), 0u);
}

TEST(SceneSerializer, TruncatedHeaderReturnsError) {
    core::TypeRegistry typeRegistry;
    ecs::World world;
    scene::World sceneWorld(world);
    scene::Serializer serializer(typeRegistry);

    auto data = MakeBytes({0x53, 0x43}); // Only 2 bytes
    auto result = serializer.Load(sceneWorld, data);
    ASSERT_TRUE(result.IsErr());
}

TEST(SceneSerializer, TruncatedSceneIdTableReturnsError) {
    core::TypeRegistry typeRegistry;
    ecs::World world;
    scene::World sceneWorld(world);
    scene::Serializer serializer(typeRegistry);

    std::vector<std::byte> data;
    AppendHeader(data, 0xFFFFFFFFU);
    AppendU32Le(data, 0);

    auto result = serializer.Load(sceneWorld, data);
    ASSERT_TRUE(result.IsErr());
    ASSERT_TRUE(result.GetError().Code() == ErrorCode::InvalidData);
    ASSERT_EQ(world.GetEntityCount(), 0u);
}

TEST(SceneSerializer, TruncatedMetadataReturnsError) {
    core::TypeRegistry typeRegistry;
    ecs::World world;
    scene::World sceneWorld(world);
    scene::Serializer serializer(typeRegistry);

    std::vector<std::byte> data;
    AppendHeader(data, 1);
    AppendSceneEntityIdLe(data, core::SceneEntityId{1, 2});
    AppendU32Le(data, 0xFFFFFFFFU); // metadataSize far beyond the file

    auto result = serializer.Load(sceneWorld, data);
    ASSERT_TRUE(result.IsErr());
    ASSERT_TRUE(result.GetError().Code() == ErrorCode::InvalidData);
    ASSERT_EQ(world.GetEntityCount(), 0u);
}

TEST(SceneSerializer, TruncatedRecordStreamReturnsError) {
    core::TypeRegistry typeRegistry;
    ecs::World world;
    scene::World sceneWorld(world);
    scene::Serializer serializer(typeRegistry);

    std::vector<std::byte> data;
    AppendHeader(data, 0);
    AppendU32Le(data, 0); // metadataSize
    AppendU32Le(data, 1); // recordCount, but no records follow

    auto result = serializer.Load(sceneWorld, data);
    ASSERT_TRUE(result.IsErr());
    ASSERT_TRUE(result.GetError().Code() == ErrorCode::InvalidData);
    ASSERT_EQ(world.GetEntityCount(), 0u);
}

TEST(SceneSerializer, LoadIntoNonEmptyWorldReturnsError) {
    core::TypeRegistry typeRegistry;
    ecs::World world;
    scene::World sceneWorld(world);
    scene::Serializer serializer(typeRegistry);

    (void)sceneWorld.CreateEntity().Unwrap();

    std::vector<std::byte> data;
    AppendHeader(data, 0);
    AppendU32Le(data, 0);

    auto result = serializer.Load(sceneWorld, data);
    ASSERT_TRUE(result.IsErr());
    ASSERT_TRUE(result.GetError().Code() == ErrorCode::InvalidData);
    ASSERT_TRUE(std::string(result.GetError().Message()).find("requires an empty world") !=
                std::string::npos);
}

TEST(SceneSerializer, SaveRejectsRawTransformWithoutSceneId) {
    core::TypeRegistry typeRegistry;
    ecs::World world;
    scene::World sceneWorld(world);
    scene::Serializer serializer(typeRegistry);

    auto rawEntity = world.CreateEntity();
    ASSERT_TRUE(world.AddComponent<scene::Transform>(rawEntity).IsOk());

    auto saveResult = serializer.Save(sceneWorld);
    ASSERT_TRUE(saveResult.IsErr());
    ASSERT_TRUE(saveResult.GetError().Code() == ErrorCode::InvalidData);
    ASSERT_TRUE(std::string(saveResult.GetError().Message()).find("missing SceneId") !=
                std::string::npos);
}

TEST(SceneSerializer, FailedLoadLeavesWorldEmpty) {
    core::TypeRegistry typeRegistry;
    ecs::World world;
    scene::World sceneWorld(world);
    scene::Serializer serializer(typeRegistry);

    (void)sceneWorld.CreateEntity().Unwrap();
    auto saveResult = serializer.Save(sceneWorld);
    ASSERT_TRUE(saveResult.IsOk());
    auto data = saveResult.Unwrap();
    const auto id = ReadSceneEntityIdLe(data, kSceneHeaderBytes);
    const auto record = FindRecord(data, id, scene::Transform::StaticTypeHash());
    ASSERT_TRUE(record);
    data.resize(record->payloadOffset + record->payloadSize - 1); // Truncate the component payload.

    ecs::World loadWorld;
    scene::World loadSceneWorld(loadWorld);
    auto result = serializer.Load(loadSceneWorld, data);
    ASSERT_TRUE(result.IsErr());
    ASSERT_EQ(loadWorld.GetEntityCount(), 0u);
    ASSERT_EQ(loadSceneWorld.EntityCount(), 0u);
}

TEST(SceneSerializer, FailedLoadAfterMutationLeavesWorldAndStoreEmpty) {
    // Two entities with the same tag fail the second SetTag after entity
    // creation; rollback must leave the world and store empty.
    core::TypeRegistry typeRegistry;
    ecs::World world;
    scene::World sceneWorld(world);
    scene::Serializer serializer(typeRegistry);

    auto first = sceneWorld.CreateEntity().Unwrap();
    auto second = sceneWorld.CreateEntity().Unwrap();
    ASSERT_TRUE(sceneWorld.SetTag(first, "AAA").IsOk());
    ASSERT_TRUE(sceneWorld.SetTag(second, "BBB").IsOk());

    auto saveResult = serializer.Save(sceneWorld);
    ASSERT_TRUE(saveResult.IsOk());
    auto data = saveResult.Unwrap();

    // Overwrite the second entity's tag bytes with the first entity's tag.
    // The first tag uses the metadata envelope after two IDs.
    // Entity 0: flags(1) + len(4) + "AAA"(3); entity 1: flags(1) + len(4) + "BBB"(3).
    const auto metadataAt = kSceneHeaderBytes + 2 * 16 + 4;
    const auto secondTagAt = metadataAt + 1 + 4 + 3 + 1 + 4;
    ASSERT_TRUE(data.size() >= secondTagAt + 3);
    for (std::size_t i = 0; i < 3; ++i) {
        data[secondTagAt + i] = data[metadataAt + 1 + 4 + i];
    }

    ecs::World loadWorld;
    scene::World loadSceneWorld(loadWorld);
    auto result = serializer.Load(loadSceneWorld, data);
    ASSERT_TRUE(result.IsErr());
    ASSERT_EQ(loadWorld.GetEntityCount(), 0u);
    ASSERT_EQ(loadSceneWorld.EntityCount(), 0u);
    ASSERT_TRUE(StoreOf(loadWorld).byEntity.empty());
}

TEST(SceneSerializer, UnknownComponentLoadsAndSavesBackVerbatim) {
    core::TypeRegistry typeRegistry;
    ecs::World world;
    scene::World sceneWorld(world);
    scene::Serializer serializer(typeRegistry);

    auto entity = sceneWorld.CreateEntity().Unwrap();
    const auto id = sceneWorld.GetSceneId(entity);
    ASSERT_TRUE(id.has_value());

    auto saved = serializer.Save(sceneWorld);
    ASSERT_TRUE(saved.IsOk());
    const std::vector<std::byte> unknownPayload{std::byte{0x01}, std::byte{0x02}, std::byte{0x03},
                                                std::byte{0xFF}};
    auto data =
        AppendRecord(std::move(saved).Unwrap(), id.value(), 0xDEADBEEFU, 3U, unknownPayload);

    ecs::World world2;
    scene::World sceneWorld2(world2);
    auto loadResult = serializer.Load(sceneWorld2, data);
    ASSERT_TRUE(loadResult.IsOk()) << loadResult.GetError().Message();
    const auto& report = loadResult.Unwrap();
    ASSERT_TRUE(report.HasUnknownComponents());
    ASSERT_EQ(report.unknownComponents.size(), 1u);
    EXPECT_EQ(report.unknownComponents[0].typeHash, 0xDEADBEEFU);
    EXPECT_EQ(report.unknownComponents[0].schemaVersion, 3u);
    EXPECT_EQ(report.unknownComponents[0].count, 1u);
    ASSERT_EQ(report.unknownComponents[0].entities.size(), 1u);
    EXPECT_EQ(report.unknownComponents[0].entities[0], id.value());

    // The opaque payload lands in the store byte-for-byte; no ECS component
    // is created for it.
    auto records = sceneWorld2.GetUnknownComponents(id.value());
    ASSERT_EQ(records.size(), 1u);
    EXPECT_EQ(records[0].typeHash, 0xDEADBEEFU);
    EXPECT_EQ(records[0].schemaVersion, 3u);
    EXPECT_EQ(records[0].payload, unknownPayload);

    // Save writes the unknown record back verbatim, including trailing bytes.
    auto reSaved = serializer.Save(sceneWorld2);
    ASSERT_TRUE(reSaved.IsOk());
    const auto writtenRecords = ParseRecords(reSaved.Unwrap());
    const auto unknown =
        std::find_if(writtenRecords.begin(), writtenRecords.end(),
                     [](const SceneRecordView& record) { return record.typeHash == 0xDEADBEEFU; });
    ASSERT_TRUE(unknown != writtenRecords.end());
    EXPECT_EQ(unknown->entity, id.value());
    EXPECT_EQ(unknown->schemaVersion, 3u);
    EXPECT_EQ(unknown->payload, unknownPayload);
}

TEST(SceneSerializer, ReadsLocalLightRecordsByIdentityEvenWhenValuesAreInvalid) {
    core::TypeRegistry payloadTypes;
    serial::ReflectionRegistry reflection(payloadTypes);
    ASSERT_TRUE(AuthoredPointLightRecord::RegisterReflection(reflection).IsOk());
    ASSERT_TRUE(AuthoredSpotLightRecord::RegisterReflection(reflection).IsOk());
    ASSERT_TRUE(AuthoredRectangleLightRecord::RegisterReflection(reflection).IsOk());
    const auto encode = [&]<typename T>(const T& value) -> Result<std::vector<std::byte>> {
        serial::BinaryWriter writer(payloadTypes);
        writer.BeginDocument();
        auto written = writer.WriteObject(&value, T::StaticTypeHash());
        if (written.IsErr())
            return Result<std::vector<std::byte>>::Err(std::move(written).TakeError());
        return writer.EndDocument();
    };
    auto pointPayload = encode(AuthoredPointLightRecord{});
    ASSERT_TRUE(pointPayload.IsOk()) << FormatError(pointPayload.GetError());
    auto spotPayload = encode(AuthoredSpotLightRecord{});
    ASSERT_TRUE(spotPayload.IsOk()) << FormatError(spotPayload.GetError());
    auto rectanglePayload = encode(AuthoredRectangleLightRecord{});
    ASSERT_TRUE(rectanglePayload.IsOk()) << FormatError(rectanglePayload.GetError());

    core::TypeRegistry sceneTypes;
    scene::Serializer serializer(sceneTypes);
    ecs::World backing;
    scene::World authored(backing);
    const auto a = authored.CreateEntity().Unwrap();
    const auto b = authored.CreateEntity().Unwrap();
    const auto c = authored.CreateEntity().Unwrap();
    const auto aId = authored.GetSceneId(a).value();
    const auto bId = authored.GetSceneId(b).value();
    const auto cId = authored.GetSceneId(c).value();
    ASSERT_NE(aId, bId);
    ASSERT_TRUE(authored.SetName(a, "Fixture light").IsOk());
    ASSERT_TRUE(authored.SetName(b, "Fixture light").IsOk());
    auto seed = serializer.Save(authored);
    ASSERT_TRUE(seed.IsOk()) << FormatError(seed.GetError());
    auto data = AppendRecord(std::move(seed).Unwrap(), aId,
                             AuthoredPointLightRecord::StaticTypeHash(), 1, pointPayload.Unwrap());
    data = AppendRecord(std::move(data), bId, AuthoredSpotLightRecord::StaticTypeHash(), 1,
                        spotPayload.Unwrap());
    data = AppendRecord(std::move(data), cId, AuthoredRectangleLightRecord::StaticTypeHash(), 1,
                        rectanglePayload.Unwrap());

    for (const bool editing : {false, true}) {
        SCOPED_TRACE(editing);
        ecs::World reopenedWorld;
        scene::World reopened(reopenedWorld);
        auto loaded =
            editing ? serializer.LoadForEditing(reopened, data) : serializer.Load(reopened, data);
        ASSERT_TRUE(loaded.IsOk()) << FormatError(loaded.GetError());
        EXPECT_TRUE(loaded.Unwrap().unknownComponents.empty());
        ASSERT_TRUE(reopened.FindBySceneId(aId).has_value());
        ASSERT_TRUE(reopened.FindBySceneId(bId).has_value());
        ASSERT_TRUE(reopened.FindBySceneId(cId).has_value());
        EXPECT_EQ(reopened.GetName(*reopened.FindBySceneId(aId)), "Fixture light");
        EXPECT_EQ(reopened.GetName(*reopened.FindBySceneId(bId)), "Fixture light");
        const auto* point =
            reopenedWorld.TryGetComponent<scene::PointLight>(reopened.FindBySceneId(aId).value());
        const auto* spot =
            reopenedWorld.TryGetComponent<scene::SpotLight>(reopened.FindBySceneId(bId).value());
        const auto* rectangle = reopenedWorld.TryGetComponent<scene::RectangleLight>(
            reopened.FindBySceneId(cId).value());
        ASSERT_NE(point, nullptr);
        ASSERT_NE(spot, nullptr);
        ASSERT_NE(rectangle, nullptr);
        EXPECT_FALSE(point->enabled);
        EXPECT_FLOAT_EQ(point->color.x, .25F);
        EXPECT_FLOAT_EQ(point->intensity, -1.0F);
        EXPECT_EQ(std::bit_cast<std::uint32_t>(point->color.y), 0x7fc00053U);
        EXPECT_FLOAT_EQ(point->color.z, 2.F);
        EXPECT_FLOAT_EQ(point->range, 6.0F);
        EXPECT_TRUE(spot->enabled);
        EXPECT_EQ(spot->color, (math::float3{.2F, .6F, 1.F}));
        EXPECT_FLOAT_EQ(spot->intensity, 2.F);
        EXPECT_EQ(spot->range, std::numeric_limits<float>::infinity());
        EXPECT_FLOAT_EQ(spot->innerHalfAngle, 0.6F);
        EXPECT_FLOAT_EQ(spot->outerHalfAngle, 0.4F);
        EXPECT_EQ(rectangle->color, (math::float3{.15F, .5F, .8F}));
        EXPECT_FLOAT_EQ(rectangle->luminance, 8.0F);
        EXPECT_FLOAT_EQ(rectangle->width, .75F);
        EXPECT_FLOAT_EQ(rectangle->height, .25F);
        EXPECT_FLOAT_EQ(rectangle->range, 4.0F);
        EXPECT_FALSE(rectangle->enabled);
        EXPECT_FALSE(point->baked);
        EXPECT_FALSE(spot->baked);
        EXPECT_FALSE(rectangle->baked);
        const auto defaults = [](const auto& light) {
            EXPECT_FALSE(light.castsShadow);
            EXPECT_FLOAT_EQ(light.shadowDepthBias, 1.0F);
            EXPECT_FLOAT_EQ(light.shadowNormalOffset, 0.5F);
        };
        defaults(*point);
        defaults(*spot);
        defaults(*rectangle);
    }
}

TEST(SceneSerializer, LocalLightSchema2RetainsBakedAndDefaultsShadows) {
    core::TypeRegistry sceneTypes;
    scene::Serializer serializer(sceneTypes);
    ecs::World world;
    scene::World scene(world);
    const auto entity = scene.CreateEntity().Unwrap();
    const auto id = *scene.GetSceneId(entity);
    auto saved = serializer.Save(scene);
    ASSERT_TRUE(saved.IsOk());
    auto data = std::move(saved).Unwrap();
    const auto add = [&]<typename T>() {
        const auto hash = T::StaticTypeHash();
        auto schema = sceneTypes.GetComponentType(hash).Unwrap().get();
        schema.schemaVersion = 2;
        std::erase_if(schema.properties, [](const auto& prop) { return prop.version > 2; });
        core::TypeRegistry payloadTypes;
        ASSERT_TRUE(payloadTypes.RegisterComponent(std::move(schema)).IsOk());
        const T value{.baked = true};
        serial::BinaryWriter writer(payloadTypes);
        writer.BeginDocument();
        ASSERT_TRUE(writer.WriteObject(&value, hash).IsOk());
        const auto payload = writer.EndDocument();
        ASSERT_TRUE(payload.IsOk());
        data = AppendRecord(std::move(data), id, hash, 2, payload.Unwrap());
    };
    add.operator()<scene::PointLight>();
    add.operator()<scene::SpotLight>();
    add.operator()<scene::RectangleLight>();
    for (const bool editing : {false, true}) {
        ecs::World loadedWorld;
        scene::World loadedScene(loadedWorld);
        const auto loaded = editing ? serializer.LoadForEditing(loadedScene, data)
                                    : serializer.Load(loadedScene, data);
        ASSERT_TRUE(loaded.IsOk()) << FormatError(loaded.GetError());
        EXPECT_TRUE(loaded.Unwrap().unknownComponents.empty());
        ASSERT_TRUE(loadedScene.FindBySceneId(id));
        const auto restored = *loadedScene.FindBySceneId(id);
        const auto check = [&]<typename T>() {
            const auto* light = loadedWorld.TryGetComponent<T>(restored);
            ASSERT_NE(light, nullptr);
            EXPECT_TRUE(light->baked);
            EXPECT_FALSE(light->castsShadow);
            EXPECT_FLOAT_EQ(light->shadowDepthBias, 1.0F);
            EXPECT_FLOAT_EQ(light->shadowNormalOffset, 0.5F);
            EXPECT_FLOAT_EQ(light->volumetricScattering, 1.F);
            if constexpr (requires { light->sourceRadius; })
                EXPECT_FLOAT_EQ(light->sourceRadius, 0.F);
        };
        check.operator()<scene::PointLight>();
        check.operator()<scene::SpotLight>();
        check.operator()<scene::RectangleLight>();
    }
}

TEST(SceneSerializer, LocalLightsRoundTripBakedShadowScatteringAndSourceRadius) {
    core::TypeRegistry registry;
    scene::Serializer serializer(registry);
    ecs::World originalWorld;
    scene::World original(originalWorld);
    const auto entity = original.CreateEntity().Unwrap();
    const auto id = original.GetSceneId(entity).value();
    ASSERT_TRUE(
        originalWorld
            .AddComponent<scene::PointLight>(entity, scene::PointLight{.baked = true,
                                                                       .castsShadow = true,
                                                                       .shadowDepthBias = 3.5F,
                                                                       .shadowNormalOffset = 0.25F,
                                                                       .volumetricScattering = 2.5F,
                                                                       .sourceRadius = 0.37F})
            .IsOk());
    ASSERT_TRUE(
        originalWorld
            .AddComponent<scene::SpotLight>(entity, scene::SpotLight{.baked = true,
                                                                     .castsShadow = true,
                                                                     .shadowDepthBias = 3.5F,
                                                                     .shadowNormalOffset = 0.25F,
                                                                     .volumetricScattering = 2.5F,
                                                                     .sourceRadius = 0.37F})
            .IsOk());
    ASSERT_TRUE(originalWorld
                    .AddComponent<scene::RectangleLight>(
                        entity, scene::RectangleLight{.baked = true,
                                                      .castsShadow = true,
                                                      .shadowDepthBias = 3.5F,
                                                      .shadowNormalOffset = 4.25F,
                                                      .volumetricScattering = 2.5F})
                    .IsOk());
    auto bytes = serializer.Save(original);
    ASSERT_TRUE(bytes.IsOk()) << FormatError(bytes.GetError());
    ecs::World reopenedWorld;
    scene::World reopened(reopenedWorld);
    auto load = serializer.Load(reopened, bytes.Unwrap());
    ASSERT_TRUE(load.IsOk()) << FormatError(load.GetError());
    const auto loaded = reopened.FindBySceneId(id);
    ASSERT_TRUE(loaded.has_value());
    const auto check = [&]<typename T>(float normalOffset) {
        const auto* light = reopenedWorld.TryGetComponent<T>(*loaded);
        ASSERT_NE(light, nullptr);
        EXPECT_TRUE(light->baked);
        const auto records = ParseRecords(bytes.Unwrap());
        const auto record =
            std::ranges::find(records, T::StaticTypeHash(), &SceneRecordView::typeHash);
        ASSERT_NE(record, records.end());
        if constexpr (requires { light->sourceRadius; }) {
            EXPECT_EQ(record->schemaVersion, 5U);
            EXPECT_FLOAT_EQ(light->sourceRadius, 0.37F);
        } else {
            EXPECT_EQ(record->schemaVersion, 4U);
        }
        EXPECT_TRUE(light->castsShadow);
        EXPECT_FLOAT_EQ(light->shadowDepthBias, 3.5F);
        EXPECT_FLOAT_EQ(light->shadowNormalOffset, normalOffset);
        EXPECT_FLOAT_EQ(light->volumetricScattering, 2.5F);
    };
    check.operator()<scene::PointLight>(0.25F);
    check.operator()<scene::SpotLight>(0.25F);
    check.operator()<scene::RectangleLight>(4.25F);
}

TEST(SceneSerializer, DirectionalLightSchema2LoadsAsOpaqueRecord) {
    core::TypeRegistry payloadRegistry;
    serial::ReflectionRegistry reflection(payloadRegistry);
    ASSERT_TRUE(DirectionalLightSchema2::RegisterReflection(reflection).IsOk());
    DirectionalLightSchema2 light;
    light.castsShadow = true;
    serial::BinaryWriter writer(payloadRegistry);
    writer.BeginDocument();
    ASSERT_TRUE(writer.WriteObject(&light, DirectionalLightSchema2::StaticTypeHash()).IsOk());
    auto payload = writer.EndDocument();
    ASSERT_TRUE(payload.IsOk());

    core::TypeRegistry registry;
    ecs::World world;
    scene::World sceneWorld(world);
    scene::Serializer serializer(registry);
    const auto entity = sceneWorld.CreateEntity().Unwrap();
    const auto id = sceneWorld.GetSceneId(entity).value();
    auto saved = serializer.Save(sceneWorld);
    ASSERT_TRUE(saved.IsOk());
    const auto data = AppendRecord(std::move(saved).Unwrap(), id,
                                   scene::DirectionalLight::StaticTypeHash(), 2U, payload.Unwrap());

    ecs::World loadedWorld;
    scene::World loadedScene(loadedWorld);
    auto loaded = serializer.Load(loadedScene, data);
    ASSERT_TRUE(loaded.IsOk()) << FormatError(loaded.GetError());
    ASSERT_EQ(loaded.Unwrap().unknownComponents.size(), 1U);
    EXPECT_EQ(loaded.Unwrap().unknownComponents[0].schemaVersion, 2U);
    ASSERT_TRUE(loadedScene.FindBySceneId(id).has_value());
    EXPECT_EQ(
        loadedWorld.TryGetComponent<scene::DirectionalLight>(loadedScene.FindBySceneId(id).value()),
        nullptr);
    const auto records = loadedScene.GetUnknownComponents(id);
    ASSERT_EQ(records.size(), 1U);
    EXPECT_EQ(records[0].typeHash, scene::DirectionalLight::StaticTypeHash());
    EXPECT_EQ(records[0].schemaVersion, 2U);
    EXPECT_EQ(records[0].payload, payload.Unwrap());
    const auto resaved = serializer.Save(loadedScene);
    ASSERT_TRUE(resaved.IsOk());
    const auto written = ParseRecords(resaved.Unwrap());
    const auto stored =
        std::find_if(written.begin(), written.end(), [](const SceneRecordView& record) {
            return record.typeHash == scene::DirectionalLight::StaticTypeHash();
        });
    ASSERT_NE(stored, written.end());
    EXPECT_EQ(stored->schemaVersion, 2U);
    EXPECT_EQ(stored->payload, payload.Unwrap());
}

TEST(SceneSerializer, DirectionalLightSchema3DefaultsAddedFieldsAndWritesSchema7) {
    core::TypeRegistry payloadRegistry;
    serial::ReflectionRegistry reflection(payloadRegistry);
    ASSERT_TRUE(DirectionalLightSchema3::RegisterReflection(reflection).IsOk());
    const DirectionalLightSchema3 historical;
    serial::BinaryWriter writer(payloadRegistry);
    writer.BeginDocument();
    ASSERT_TRUE(writer.WriteObject(&historical, DirectionalLightSchema3::StaticTypeHash()).IsOk());
    auto payload = writer.EndDocument();
    ASSERT_TRUE(payload.IsOk());
    core::TypeRegistry registry;
    scene::Serializer serializer(registry);
    ecs::World world;
    scene::World sceneWorld(world);
    const auto entity = sceneWorld.CreateEntity().Unwrap();
    const auto id = sceneWorld.GetSceneId(entity).value();
    auto seed = serializer.Save(sceneWorld);
    ASSERT_TRUE(seed.IsOk());
    const auto bytes =
        AppendRecord(std::move(seed).Unwrap(), id, scene::DirectionalLight::StaticTypeHash(), 3U,
                     payload.Unwrap());

    ecs::World reopenedWorld;
    scene::World reopened(reopenedWorld);
    auto report = serializer.Load(reopened, bytes);
    ASSERT_TRUE(report.IsOk()) << FormatError(report.GetError());
    EXPECT_FALSE(report.Unwrap().HasUnknownComponents());
    ASSERT_TRUE(reopened.FindBySceneId(id).has_value());
    auto* light =
        reopenedWorld.TryGetComponent<scene::DirectionalLight>(*reopened.FindBySceneId(id));
    ASSERT_NE(light, nullptr);
    EXPECT_FLOAT_EQ(light->angularDiameter, scene::kDirectionalLightDefaultAngularDiameter);
    EXPECT_FLOAT_EQ(light->volumetricScattering, 1.F);
    EXPECT_FLOAT_EQ(light->contactShadowLength, 0.F);
    EXPECT_FLOAT_EQ(light->lightShaftIntensity, 0.F);
    EXPECT_FLOAT_EQ(light->shadowDistance, historical.shadowDistance);
    EXPECT_TRUE(light->castsShadow);
    light->angularDiameter = 0.05F;
    light->volumetricScattering = 3.F;
    light->lightShaftIntensity = std::bit_cast<float>(0x7fc00076U);
    light->contactShadowLength = 0.8F; // Invalid author input survives persistence.
    const auto saved = serializer.Save(reopened);
    ASSERT_TRUE(saved.IsOk());
    const auto records = ParseRecords(saved.Unwrap());
    const auto record = std::ranges::find(records, scene::DirectionalLight::StaticTypeHash(),
                                          &SceneRecordView::typeHash);
    ASSERT_NE(record, records.end());
    EXPECT_EQ(record->schemaVersion, 7U);
    ecs::World roundTripWorld;
    scene::World roundTrip(roundTripWorld);
    ASSERT_TRUE(serializer.Load(roundTrip, saved.Unwrap()).IsOk());
    ASSERT_TRUE(roundTrip.FindBySceneId(id).has_value());
    const auto* restored =
        roundTripWorld.TryGetComponent<scene::DirectionalLight>(*roundTrip.FindBySceneId(id));
    ASSERT_NE(restored, nullptr);
    EXPECT_FLOAT_EQ(restored->angularDiameter, 0.05F);
    EXPECT_FLOAT_EQ(restored->volumetricScattering, 3.F);
    EXPECT_FLOAT_EQ(restored->contactShadowLength, 0.8F);
    EXPECT_EQ(std::bit_cast<std::uint32_t>(restored->lightShaftIntensity), 0x7fc00076U);
}

TEST(SceneSerializer, DirectionalLightSchema6KeepsContactLengthAndDisablesShaftsByDefault) {
    core::TypeRegistry payloadRegistry;
    serial::ReflectionRegistry reflection(payloadRegistry);
    ASSERT_TRUE(DirectionalLightSchema6::RegisterReflection(reflection).IsOk());
    const DirectionalLightSchema6 historical;
    serial::BinaryWriter writer(payloadRegistry);
    writer.BeginDocument();
    ASSERT_TRUE(writer.WriteObject(&historical, DirectionalLightSchema6::StaticTypeHash()).IsOk());
    const auto payload = writer.EndDocument();
    ASSERT_TRUE(payload.IsOk());
    core::TypeRegistry registry;
    scene::Serializer serializer(registry);
    ecs::World world;
    scene::World sceneWorld(world);
    const auto entity = sceneWorld.CreateEntity().Unwrap();
    const auto id = sceneWorld.GetSceneId(entity).value();
    const auto seed = serializer.Save(sceneWorld);
    ASSERT_TRUE(seed.IsOk());
    const auto bytes = AppendRecord(seed.Unwrap(), id, scene::DirectionalLight::StaticTypeHash(),
                                    6U, payload.Unwrap());
    ecs::World reopenedWorld;
    scene::World reopened(reopenedWorld);
    const auto loaded = serializer.Load(reopened, bytes);
    ASSERT_TRUE(loaded.IsOk()) << FormatError(loaded.GetError());
    EXPECT_FALSE(loaded.Unwrap().HasUnknownComponents());
    const auto target = reopened.FindBySceneId(id);
    ASSERT_TRUE(target.has_value());
    const auto* light = reopenedWorld.TryGetComponent<scene::DirectionalLight>(*target);
    ASSERT_NE(light, nullptr);
    EXPECT_TRUE(light->castsShadow);
    EXPECT_FLOAT_EQ(light->contactShadowLength, historical.contactShadowLength);
    EXPECT_FLOAT_EQ(light->lightShaftIntensity, 0.F);
}

TEST(SceneSerializer, SameTypeHashDifferentSchemaIsLoadError) {
    // Uniqueness is (entity, typeHash). A current Transform plus a
    // schema-mismatch Transform is dual authority, not opaque passthrough.
    core::TypeRegistry typeRegistry;
    ecs::World world;
    scene::World sceneWorld(world);
    scene::Serializer serializer(typeRegistry);

    auto entity = sceneWorld.CreateEntity().Unwrap();
    const auto id = sceneWorld.GetSceneId(entity);
    ASSERT_TRUE(id.has_value());

    auto saved = serializer.Save(sceneWorld);
    ASSERT_TRUE(saved.IsOk());
    auto data = AppendRecord(std::move(saved).Unwrap(), id.value(),
                             scene::Transform::StaticTypeHash(), 999U, {std::byte{0xAB}});

    ecs::World world2;
    scene::World sceneWorld2(world2);
    auto loadResult = serializer.Load(sceneWorld2, data);
    ASSERT_TRUE(loadResult.IsErr());
    EXPECT_NE(std::string(loadResult.GetError().Message()).find("Duplicate component record"),
              std::string::npos);
    EXPECT_EQ(world2.GetEntityCount(), 0u);
}

TEST(SceneSerializer, OptionalPersistableSchemaMismatchPassesThroughAsUnknown) {
    core::TypeRegistry typeRegistry;
    ecs::World world;
    scene::World sceneWorld(world);
    scene::Serializer serializer(typeRegistry);

    auto entity = sceneWorld.CreateEntity().Unwrap();
    const auto id = sceneWorld.GetSceneId(entity);
    ASSERT_TRUE(id.has_value());

    auto saved = serializer.Save(sceneWorld);
    ASSERT_TRUE(saved.IsOk());
    const std::vector<std::byte> payload{std::byte{0xAB}};
    auto data = AppendRecord(std::move(saved).Unwrap(), id.value(),
                             scene::MeshRenderer::StaticTypeHash(), 999U, payload);

    ecs::World world2;
    scene::World sceneWorld2(world2);
    auto loadResult = serializer.Load(sceneWorld2, data);
    ASSERT_TRUE(loadResult.IsOk()) << loadResult.GetError().Message();
    const auto& report = loadResult.Unwrap();
    ASSERT_TRUE(report.HasUnknownComponents());
    ASSERT_EQ(report.unknownComponents.size(), 1u);
    EXPECT_EQ(report.unknownComponents[0].typeHash, scene::MeshRenderer::StaticTypeHash());
    EXPECT_EQ(report.unknownComponents[0].schemaVersion, 999u);
    EXPECT_TRUE(world2.TryGetComponent<scene::MeshRenderer>(
                    sceneWorld2.FindBySceneId(id.value()).value()) == nullptr);

    auto records = sceneWorld2.GetUnknownComponents(id.value());
    ASSERT_EQ(records.size(), 1u);
    EXPECT_EQ(records[0].payload, payload);

    auto reSaved = serializer.Save(sceneWorld2);
    ASSERT_TRUE(reSaved.IsOk()) << reSaved.GetError().Message();
}

TEST(SceneSerializer, MismatchOnlyTransformLoadsThenSaveFails) {
    // One Transform record of a foreign schema satisfies "exactly one
    // Transform record". CreateEntityWithId still installs a current
    // Transform, so Save cannot emit both authorities.
    core::TypeRegistry typeRegistry;
    scene::Serializer serializer(typeRegistry);
    const auto id = core::SceneEntityId{0x11, 0x22};
    auto data = AppendRecord(MakeEntityBytes(id), id, scene::Transform::StaticTypeHash(), 999U,
                             {std::byte{0xAB}});

    ecs::World world;
    scene::World sceneWorld(world);
    auto loadResult = serializer.Load(sceneWorld, data);
    ASSERT_TRUE(loadResult.IsOk()) << loadResult.GetError().Message();
    ASSERT_TRUE(loadResult.Unwrap().HasUnknownComponents());
    EXPECT_TRUE(world.TryGetComponent<scene::Transform>(sceneWorld.FindBySceneId(id).value()) !=
                nullptr);
    ASSERT_EQ(sceneWorld.GetUnknownComponents(id).size(), 1u);

    auto saveResult = serializer.Save(sceneWorld);
    ASSERT_TRUE(saveResult.IsErr());
    EXPECT_NE(std::string(saveResult.GetError().Message()).find("Duplicate component record"),
              std::string::npos);
}

TEST(SceneSerializer, PersistableAndUnknownSameTypeHashFailsSave) {
    core::TypeRegistry typeRegistry;
    ecs::World world;
    scene::World sceneWorld(world);
    scene::Serializer serializer(typeRegistry);

    auto entity = sceneWorld.CreateEntity().Unwrap();
    const auto id = sceneWorld.GetSceneId(entity);
    ASSERT_TRUE(id.has_value());
    StoreOf(world).byEntity[id.value()].push_back(scene::UnknownComponentRecord{
        .typeHash = scene::Transform::StaticTypeHash(),
        .schemaVersion = 999U,
        .payload = {std::byte{0xAB}},
    });

    auto saveResult = serializer.Save(sceneWorld);
    ASSERT_TRUE(saveResult.IsErr());
    EXPECT_NE(std::string(saveResult.GetError().Message()).find("Duplicate component record"),
              std::string::npos);
}

TEST(SceneSerializer, OrphanUnknownStoreFailsSave) {
    core::TypeRegistry typeRegistry;
    ecs::World world;
    scene::World sceneWorld(world);
    scene::Serializer serializer(typeRegistry);
    (void)sceneWorld.CreateEntity().Unwrap();

    StoreOf(world).byEntity[core::SceneEntityId{0xFE, 0xED}].push_back(
        scene::UnknownComponentRecord{
            .typeHash = 0xDEADBEEFU,
            .schemaVersion = 1U,
            .payload = {std::byte{0x01}},
        });

    auto saveResult = serializer.Save(sceneWorld);
    ASSERT_TRUE(saveResult.IsErr());
    EXPECT_NE(std::string(saveResult.GetError().Message()).find("not present in the save set"),
              std::string::npos);
}

TEST(SceneSerializer, RecordOrderIsIdentityTableThenTypeHash) {
    core::TypeRegistry typeRegistry;
    ecs::World world;
    scene::World sceneWorld(world);
    scene::Serializer serializer(typeRegistry);

    auto first = sceneWorld.CreateEntity().Unwrap();
    auto second = sceneWorld.CreateEntity().Unwrap();
    const auto firstId = sceneWorld.GetSceneId(first);
    const auto secondId = sceneWorld.GetSceneId(second);
    ASSERT_TRUE(firstId.has_value());
    ASSERT_TRUE(secondId.has_value());
    ASSERT_TRUE(world.AddComponent<scene::MeshRenderer>(first).IsOk());
    ASSERT_TRUE(world.AddComponent<scene::DirectionalLight>(second).IsOk());
    StoreOf(world).byEntity[firstId.value()].push_back(scene::UnknownComponentRecord{
        .typeHash = 0x1U,
        .schemaVersion = 1U,
        .payload = {std::byte{0x01}},
    });
    StoreOf(world).byEntity[secondId.value()].push_back(scene::UnknownComponentRecord{
        .typeHash = 0xFFFFFFFFFFFFFFFFULL,
        .schemaVersion = 1U,
        .payload = {std::byte{0x02}},
    });

    auto saved = serializer.Save(sceneWorld);
    ASSERT_TRUE(saved.IsOk()) << saved.GetError().Message();
    const auto data = saved.Unwrap();
    const auto identity = ParseIdentityTable(data);
    const auto records = ParseRecords(data);
    ASSERT_EQ(identity.size(), 2u);
    ASSERT_EQ(records.size(), 6u);

    std::unordered_map<core::SceneEntityId, std::size_t, core::SceneEntityIdHash> tableIndex;
    for (std::size_t i = 0; i < identity.size(); ++i) {
        tableIndex.emplace(identity[i], i);
    }
    std::size_t previousEntityIndex = 0;
    std::uint64_t previousTypeHash = 0;
    core::SceneEntityId previousEntity{};
    for (std::size_t i = 0; i < records.size(); ++i) {
        const auto found = tableIndex.find(records[i].entity);
        ASSERT_TRUE(found != tableIndex.end());
        if (i == 0 || records[i].entity != previousEntity) {
            EXPECT_GE(found->second, previousEntityIndex);
            previousEntityIndex = found->second;
            previousEntity = records[i].entity;
            previousTypeHash = records[i].typeHash;
            continue;
        }
        EXPECT_LT(previousTypeHash, records[i].typeHash);
        previousTypeHash = records[i].typeHash;
    }
}

TEST(SceneSerializer, UnknownRecordWithUnknownEntityRejected) {
    core::TypeRegistry typeRegistry;
    ecs::World world;
    scene::World sceneWorld(world);
    scene::Serializer serializer(typeRegistry);

    auto entity = sceneWorld.CreateEntity().Unwrap();
    const auto id = sceneWorld.GetSceneId(entity);
    ASSERT_TRUE(id.has_value());

    auto saved = serializer.Save(sceneWorld);
    ASSERT_TRUE(saved.IsOk());
    auto data = AppendRecord(std::move(saved).Unwrap(), core::SceneEntityId{0xFE, 0xED},
                             0xDEADBEEFU, 1U, {std::byte{0x01}});

    ecs::World world2;
    scene::World sceneWorld2(world2);
    auto result = serializer.Load(sceneWorld2, data);
    ASSERT_TRUE(result.IsErr());
    ASSERT_EQ(world2.GetEntityCount(), 0u);
}

TEST(SceneSerializer, DuplicateEntityTypeHashRejected) {
    core::TypeRegistry typeRegistry;
    ecs::World world;
    scene::World sceneWorld(world);
    scene::Serializer serializer(typeRegistry);

    auto entity = sceneWorld.CreateEntity().Unwrap();
    const auto id = sceneWorld.GetSceneId(entity);
    ASSERT_TRUE(id.has_value());

    auto saved = serializer.Save(sceneWorld);
    ASSERT_TRUE(saved.IsOk());
    auto data =
        AppendRecord(std::move(saved).Unwrap(), id.value(), 0xDEADBEEFU, 1U, {std::byte{0x01}});
    data = AppendRecord(std::move(data), id.value(), 0xDEADBEEFU, 1U, {std::byte{0x02}});

    ecs::World world2;
    scene::World sceneWorld2(world2);
    auto result = serializer.Load(sceneWorld2, data);
    ASSERT_TRUE(result.IsErr());
    ASSERT_TRUE(std::string(result.GetError().Message()).find("Duplicate component record") !=
                std::string::npos);
    ASSERT_EQ(world2.GetEntityCount(), 0u);
}

TEST(SceneSerializer, MissingTransformRecordRejected) {
    core::TypeRegistry typeRegistry;
    ecs::World world;
    scene::World sceneWorld(world);
    scene::Serializer serializer(typeRegistry);

    // One identity entity but a record stream without any Transform record.
    auto data = MakeEntityBytes(core::SceneEntityId{0x11, 0x22});

    ecs::World world2;
    scene::World sceneWorld2(world2);
    auto result = serializer.Load(sceneWorld2, data);
    ASSERT_TRUE(result.IsErr());
    ASSERT_TRUE(std::string(result.GetError().Message()).find("exactly one Transform record") !=
                std::string::npos);
    ASSERT_EQ(world2.GetEntityCount(), 0u);
}

TEST(SceneSerializer, CorruptedRecordPayloadCrcRejected) {
    core::TypeRegistry typeRegistry;
    ecs::World world;
    scene::World sceneWorld(world);
    scene::Serializer serializer(typeRegistry);

    auto entity = sceneWorld.CreateEntity().Unwrap();
    const auto id = sceneWorld.GetSceneId(entity);
    ASSERT_TRUE(id.has_value());

    auto saved = serializer.Save(sceneWorld);
    ASSERT_TRUE(saved.IsOk());
    auto data = AppendRecord(std::move(saved).Unwrap(), id.value(), 0xDEADBEEFU, 1U,
                             {std::byte{0x01}, std::byte{0x02}, std::byte{0x03}});
    const auto record = FindRecord(data, *id, 0xDEADBEEFU);
    ASSERT_TRUE(record);
    data[record->payloadOffset] ^= std::byte{0xFF};

    ecs::World world2;
    scene::World sceneWorld2(world2);
    auto result = serializer.Load(sceneWorld2, data);
    ASSERT_TRUE(result.IsErr());
    ASSERT_TRUE(std::string(result.GetError().Message()).find("CRC") != std::string::npos);
    ASSERT_EQ(world2.GetEntityCount(), 0u);
}

TEST(SceneSerializer, EmbeddedDocumentChecksumRejectedWithValidRecordCrc) {
    // A component payload is its own binary document with its own checksum. Damage only
    // the nested document and repair the outer record CRC: Load must reach the nested
    // checksum gate, not stop at the record CRC.
    core::TypeRegistry typeRegistry;
    ecs::World world;
    scene::World sceneWorld(world);
    scene::Serializer serializer(typeRegistry);

    auto entity = sceneWorld.CreateEntity().Unwrap();
    const auto id = sceneWorld.GetSceneId(entity);
    ASSERT_TRUE(id.has_value());

    auto saveResult = serializer.Save(sceneWorld);
    ASSERT_TRUE(saveResult.IsOk());
    auto data = saveResult.Unwrap();

    auto location = FindRecord(data, id.value(), scene::Transform::StaticTypeHash());
    ASSERT_TRUE(location.has_value());
    ASSERT_GT(location->payloadSize, sizeof(serial::BinaryHeader) + sizeof(std::uint64_t));

    // Flip the last payload byte of the nested document: BeginDocument still parses
    // its header and tables, so ValidateChecksum is the gate that must reject.
    const std::size_t corruptAt =
        location->payloadOffset + location->payloadSize - sizeof(std::uint64_t) - 1U;
    data[corruptAt] ^= std::byte{0xFF};

    const auto payloadCrc = duct::core::Crc32(std::span<const std::byte>{
        data.data() + static_cast<std::ptrdiff_t>(location->payloadOffset), location->payloadSize});
    WriteU32Le(data, location->payloadCrcOffset, payloadCrc);

    ecs::World world2;
    scene::World sceneWorld2(world2);
    auto loadResult = serializer.Load(sceneWorld2, data);
    ASSERT_TRUE(loadResult.IsErr());
    EXPECT_NE(std::string(loadResult.GetError().Message()).find("Checksum validation failed"),
              std::string::npos);
    EXPECT_EQ(std::string(loadResult.GetError().Message()).find("payload CRC mismatch"),
              std::string::npos);
    EXPECT_EQ(world2.GetEntityCount(), 0u);
    EXPECT_EQ(sceneWorld2.EntityCount(), 0u);
    EXPECT_TRUE(StoreOf(world2).byEntity.empty());
}

TEST(SceneSerializer, UnknownMetadataFlagRejected) {
    core::TypeRegistry typeRegistry;
    ecs::World world;
    scene::World sceneWorld(world);
    scene::Serializer serializer(typeRegistry);

    // entityCount 1 with a one-byte metadata envelope whose flags are unknown.
    std::vector<std::byte> data;
    AppendHeader(data, 1);
    AppendSceneEntityIdLe(data, core::SceneEntityId{0x11, 0x22});
    AppendU32Le(data, 1); // metadataSize
    data.push_back(static_cast<std::byte>(0x80));
    AppendU32Le(data, 0); // recordCount

    ecs::World world2;
    scene::World sceneWorld2(world2);
    auto result = serializer.Load(sceneWorld2, data);
    ASSERT_TRUE(result.IsErr());
    ASSERT_TRUE(result.GetError().Code() == ErrorCode::InvalidData);
    ASSERT_EQ(world2.GetEntityCount(), 0u);
}

TEST(SceneSerializer, UnclassifiedReflectedTypeFailsSave) {
    // Classification is process-global by typeHash. Camera may already be
    // Forbidden from an earlier test, so this uses a unique dummy type that
    // is reflected but never classified.
    core::TypeRegistry typeRegistry;
    serial::ReflectionRegistry reflection(typeRegistry);
    ASSERT_TRUE(UnclassifiedDummyComponent::RegisterReflection(reflection).IsOk());

    ecs::World world;
    scene::World sceneWorld(world);
    scene::Serializer serializer(typeRegistry);
    (void)sceneWorld.CreateEntity().Unwrap();

    auto saveResult = serializer.Save(sceneWorld);
    ASSERT_TRUE(saveResult.IsErr());
    ASSERT_TRUE(std::string(saveResult.GetError().Message()).find("unclassified") !=
                std::string::npos);
    ASSERT_TRUE(std::string(saveResult.GetError().Message())
                    .find("duct::test::UnclassifiedDummyComponent") != std::string::npos);
}

TEST(SceneSerializer, ForbiddenCameraComponentFailsSave) {
    core::TypeRegistry typeRegistry;
    serial::ReflectionRegistry reflection(typeRegistry);
    ASSERT_TRUE(camera::CameraComponent::RegisterReflection(reflection).IsOk());
    ASSERT_TRUE(camera::RegisterScenePersistence(typeRegistry).IsOk());

    ecs::World world;
    scene::World sceneWorld(world);
    scene::Serializer serializer(typeRegistry);
    auto entity = sceneWorld.CreateEntity().Unwrap();
    const auto id = sceneWorld.GetSceneId(entity);
    ASSERT_TRUE(id.has_value());
    ASSERT_TRUE(world.AddComponent<camera::CameraComponent>(entity).IsOk());

    auto saveResult = serializer.Save(sceneWorld);
    ASSERT_TRUE(saveResult.IsErr());
    ASSERT_TRUE(std::string(saveResult.GetError().Message()).find("forbidden") !=
                std::string::npos);
    ASSERT_TRUE(
        std::string(saveResult.GetError().Message()).find(duct::core::FormatGuid(id.value())) !=
        std::string::npos);
}

TEST(SceneSerializer, RuntimeOnlyVelocityIsIgnored) {
    core::TypeRegistry typeRegistry;
    ecs::World world;
    scene::World sceneWorld(world);
    scene::Serializer serializer(typeRegistry);

    auto entity = sceneWorld.CreateEntity().Unwrap();
    ASSERT_TRUE(world.AddComponent<scene::Velocity>(entity, scene::Velocity{}).IsOk());

    auto saveResult = serializer.Save(sceneWorld);
    ASSERT_TRUE(saveResult.IsOk());
    auto data = saveResult.Unwrap();

    auto records = ParseRecords(data);
    ASSERT_EQ(records.size(), 1u);
    EXPECT_EQ(records[0].typeHash, scene::Transform::StaticTypeHash());
}

TEST(SceneSerializer, DestroyEntityRemovesUnknownRecordsFromSave) {
    core::TypeRegistry typeRegistry;
    ecs::World world;
    scene::World sceneWorld(world);
    scene::Serializer serializer(typeRegistry);

    auto entity = sceneWorld.CreateEntity().Unwrap();
    const auto id = sceneWorld.GetSceneId(entity);
    ASSERT_TRUE(id.has_value());

    auto saved = serializer.Save(sceneWorld);
    ASSERT_TRUE(saved.IsOk());
    auto data =
        AppendRecord(std::move(saved).Unwrap(), id.value(), 0xDEADBEEFU, 1U, {std::byte{0x01}});

    ecs::World world2;
    scene::World sceneWorld2(world2);
    ASSERT_TRUE(serializer.Load(sceneWorld2, data).IsOk());
    ASSERT_TRUE(sceneWorld2.HasUnknownComponents(id.value()));

    ASSERT_TRUE(sceneWorld2.DestroyEntity(sceneWorld2.FindBySceneId(id.value()).value()).IsOk());
    ASSERT_FALSE(sceneWorld2.HasUnknownComponents(id.value()));

    auto reSaved = serializer.Save(sceneWorld2);
    ASSERT_TRUE(reSaved.IsOk());
    const auto writtenRecords = ParseRecords(reSaved.Unwrap());
    const auto unknown =
        std::find_if(writtenRecords.begin(), writtenRecords.end(),
                     [](const SceneRecordView& record) { return record.typeHash == 0xDEADBEEFU; });
    ASSERT_TRUE(unknown == writtenRecords.end());
}

TEST(SceneSerializer, SceneEntityIdStableAcrossSaveLoad) {
    core::TypeRegistry typeRegistry;
    ecs::World world;
    scene::World sceneWorld(world);
    scene::Serializer serializer(typeRegistry);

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
    scene::World sceneWorld2(world2);
    ASSERT_TRUE(serializer.Load(sceneWorld2, data).IsOk());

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
    scene::World sceneWorld(world);
    scene::Serializer serializer(typeRegistry);

    auto parent = sceneWorld.CreateEntity().Unwrap();
    auto child = sceneWorld.CreateEntity().Unwrap();
    ASSERT_TRUE(sceneWorld.SetParent(child, parent).IsOk());
    auto parentId = sceneWorld.GetSceneId(parent).value();
    auto childId = sceneWorld.GetSceneId(child).value();

    auto saveResult = serializer.Save(sceneWorld);
    ASSERT_TRUE(saveResult.IsOk());
    auto data = saveResult.Unwrap();

    ecs::World world2;
    scene::World sceneWorld2(world2);
    ASSERT_TRUE(serializer.Load(sceneWorld2, data).IsOk());

    auto loadedChild = sceneWorld2.FindBySceneId(childId);
    ASSERT_TRUE(loadedChild.has_value());
    auto gotParent = sceneWorld2.GetParent(loadedChild.value());
    ASSERT_TRUE(gotParent.has_value());
    ASSERT_TRUE(sceneWorld2.GetSceneId(gotParent.value()).value() == parentId);
}

TEST(SceneSerializer, NullSceneIdRejected) {
    core::TypeRegistry typeRegistry;
    ecs::World world;
    scene::World sceneWorld(world);
    scene::Serializer serializer(typeRegistry);

    (void)sceneWorld.CreateEntity().Unwrap();
    auto saveResult = serializer.Save(sceneWorld);
    ASSERT_TRUE(saveResult.IsOk());
    auto data = saveResult.Unwrap();

    // The id table starts after the fixed header. Zero the first id.
    ASSERT_TRUE(data.size() >= kSceneHeaderBytes + 16);
    for (std::size_t i = kSceneHeaderBytes; i < kSceneHeaderBytes + 16; ++i) {
        data[i] = static_cast<std::byte>(0);
    }

    ecs::World world2;
    scene::World sceneWorld2(world2);
    auto result = serializer.Load(sceneWorld2, data);
    ASSERT_TRUE(result.IsErr());
    ASSERT_TRUE(result.GetError().Code() == ErrorCode::InvalidData);
    ASSERT_EQ(world2.GetEntityCount(), 0u);
}

TEST(SceneSerializer, DuplicateSceneIdRejected) {
    core::TypeRegistry typeRegistry;
    ecs::World world;
    scene::World sceneWorld(world);
    scene::Serializer serializer(typeRegistry);

    (void)sceneWorld.CreateEntity().Unwrap();
    (void)sceneWorld.CreateEntity().Unwrap();
    auto saveResult = serializer.Save(sceneWorld);
    ASSERT_TRUE(saveResult.IsOk());
    auto data = saveResult.Unwrap();

    // Two entities => two 16-byte ids after the fixed header. Copy the first
    // id over the second to force a duplicate.
    ASSERT_TRUE(data.size() >= kSceneHeaderBytes + 32);
    for (std::size_t i = 0; i < 16; ++i) {
        data[kSceneHeaderBytes + 16 + i] = data[kSceneHeaderBytes + i];
    }

    ecs::World world2;
    scene::World sceneWorld2(world2);
    auto result = serializer.Load(sceneWorld2, data);
    ASSERT_TRUE(result.IsErr());
    ASSERT_TRUE(result.GetError().Code() == ErrorCode::InvalidData);
    ASSERT_EQ(world2.GetEntityCount(), 0u);
}

TEST(SceneSerializer, SaveRejectsDuplicateSceneIds) {
    core::TypeRegistry typeRegistry;
    ecs::World world;
    scene::World sceneWorld(world);
    scene::Serializer serializer(typeRegistry);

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
    scene::World sceneWorld(world);
    scene::Serializer serializer(typeRegistry);

    auto entity = sceneWorld.CreateEntity().Unwrap();
    auto id = sceneWorld.GetSceneId(entity);
    ASSERT_TRUE(id.has_value());

    auto saveResult = serializer.Save(sceneWorld);
    ASSERT_TRUE(saveResult.IsOk());
    auto data = saveResult.Unwrap();

    world.Clear();
    ASSERT_EQ(world.GetEntityCount(), 0u);
    ASSERT_TRUE(!sceneWorld.FindBySceneId(id.value()).has_value());

    auto loadResult = serializer.Load(sceneWorld, data);
    ASSERT_TRUE(loadResult.IsOk());

    auto loaded = sceneWorld.FindBySceneId(id.value());
    ASSERT_TRUE(loaded.has_value());
    ASSERT_TRUE(world.IsEntityValid(loaded.value()));
}

TEST(SceneSerializer, GoldenCurrentLayoutRoundtrip) {
    core::TypeRegistry typeRegistry;
    scene::Serializer serializer(typeRegistry);

    // A fixed SceneEntityId so the on-disk layout is fully deterministic. This
    // golden locks the header, identity table, records and empty v10 group segment.
    const core::SceneEntityId kFixedId{0x0011223344556677ULL, 0x8899AABBCCDDEEFFULL};

    std::vector<std::byte> seed;
    {
        ecs::World world;
        scene::World sceneWorld(world);
        (void)sceneWorld.CreateEntity().Unwrap();
        auto saveResult = serializer.Save(sceneWorld);
        ASSERT_TRUE(saveResult.IsOk());
        seed = saveResult.Unwrap();
    }
    ASSERT_TRUE(seed.size() >= 77);
    auto writeU64 = [&](std::size_t at, std::uint64_t v) {
        for (int i = 0; i < 8; ++i) {
            seed[at + static_cast<std::size_t>(i)] =
                static_cast<std::byte>((v >> (i * 8)) & 0xFFULL);
        }
    };
    // Patch both stable entity IDs: the table entry and the component record.
    writeU64(kSceneHeaderBytes, kFixedId.hi);
    writeU64(kSceneHeaderBytes + 8, kFixedId.lo);
    writeU64(kSceneHeaderBytes + 25, kFixedId.hi);
    writeU64(kSceneHeaderBytes + 33, kFixedId.lo);

    ecs::World world2;
    scene::World sceneWorld2(world2);
    auto loadResult = serializer.Load(sceneWorld2, seed);
    ASSERT_TRUE(loadResult.IsOk()) << loadResult.GetError().Message();
    ASSERT_TRUE(sceneWorld2.FindBySceneId(kFixedId).has_value());

    auto reSaveResult = serializer.Save(sceneWorld2);
    ASSERT_TRUE(reSaveResult.IsOk());
    auto golden = reSaveResult.Unwrap();

    // Header layout: magic "SCN0", current version 10, entityCount 1, null baked Lightmap.
    EXPECT_EQ(ReadU32Le(golden, 0), kSceneMagic);
    EXPECT_EQ(ReadU32Le(golden, 4), scene::kSceneFormatVersion);
    EXPECT_EQ(ReadU32Le(golden, 8), 1u);

    EXPECT_EQ(ReadU64Le(golden, 12), 0u);
    EXPECT_EQ(ReadU64Le(golden, 20), 0u);

    // Id table: the fixed id, little-endian hi then lo.
    EXPECT_EQ(ReadU64Le(golden, kSceneHeaderBytes), kFixedId.hi);
    EXPECT_EQ(ReadU64Le(golden, kSceneHeaderBytes + 8), kFixedId.lo);

    // Metadata envelope: entityCount 1, one zero flags byte.
    EXPECT_EQ(ReadU32Le(golden, kSceneHeaderBytes + 16), 1u);
    EXPECT_EQ(static_cast<unsigned char>(golden[kSceneHeaderBytes + 20]), 0u);

    // Record stream: exactly one Transform record for the fixed id.
    auto records = ParseRecords(golden);
    ASSERT_EQ(records.size(), 1u);
    EXPECT_EQ(records[0].entity, kFixedId);
    const auto groups = MakeBytes({0, 128, 128, 128, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0});
    EXPECT_TRUE(std::ranges::equal(std::span{golden}.last(groups.size()), groups));
    EXPECT_EQ(records[0].typeHash, scene::Transform::StaticTypeHash());
    EXPECT_EQ(records[0].schemaVersion,
              typeRegistry.GetComponentType(scene::Transform::StaticTypeHash())
                  .Unwrap()
                  .get()
                  .schemaVersion);
}

TEST(SceneSerializer, LoadsTenThousandLevelHierarchy) {
    constexpr std::size_t kDepth = 10000;
    core::TypeRegistry typeRegistry;
    ecs::World world;
    scene::World source(world);
    scene::Serializer serializer(typeRegistry);
    std::vector<core::SceneEntityId> ids;
    auto parent = source.CreateEntity().Unwrap();
    ids.push_back(source.GetSceneId(parent).value());
    for (std::size_t i = 1; i < kDepth; ++i) {
        const auto child = source.CreateEntity().Unwrap();
        ASSERT_TRUE(source.SetParent(child, parent).IsOk());
        ids.push_back(source.GetSceneId(child).value());
        parent = child;
    }
    auto saved = serializer.Save(source);
    ASSERT_TRUE(saved.IsOk()) << saved.GetError().Message();
    ecs::World loadedWorld;
    scene::World loaded(loadedWorld);

    const auto loadStart = std::chrono::steady_clock::now();
    auto result = serializer.Load(loaded, saved.Unwrap());
    RecordProperty("load_ms", std::to_string(std::chrono::duration_cast<std::chrono::milliseconds>(
                                                 std::chrono::steady_clock::now() - loadStart)
                                                 .count()));

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    EXPECT_EQ(result.Unwrap().entityCount, kDepth);
    auto current = loaded.FindBySceneId(ids.back()).value();
    for (std::size_t i = kDepth; i > 0; --i) {
        EXPECT_EQ(loaded.GetSceneId(current).value(), ids[i - 1]);
        const auto loadedParent = loaded.GetParent(current);
        if (i > 1) {
            ASSERT_TRUE(loadedParent.has_value());
            current = *loadedParent;
        } else {
            EXPECT_FALSE(loadedParent.has_value());
        }
    }
    const auto leaf = loaded.FindBySceneId(ids.back()).value();
    const auto root = loaded.FindBySceneId(ids.front()).value();
    EXPECT_TRUE(loaded.SetParent(root, leaf).IsErr());
}

TEST(SceneSerializer, EntityNameDirectoryReadsMetadataWithoutLoadingComponents) {
    core::TypeRegistry types;
    scene::Serializer serializer(types);
    ecs::World ecs;
    scene::World world(ecs);
    const auto parent = world.CreateEntity().Unwrap();
    const auto child = world.CreateEntity().Unwrap();
    ASSERT_TRUE(world.SetName(parent, "Hall").IsOk());
    ASSERT_TRUE(world.SetName(child, "North Probe").IsOk());
    ASSERT_TRUE(world.SetParent(child, parent).IsOk());
    auto saved = serializer.Save(world);
    ASSERT_TRUE(saved.IsOk());
    auto names = scene::ReadEntityNames(saved.Unwrap());
    ASSERT_TRUE(names.IsOk()) << names.GetError().Message();
    ASSERT_EQ(names.Unwrap().size(), 2U);
    const auto entry =
        std::ranges::find(names.Unwrap(), *world.GetSceneId(child), &scene::EntityName::id);
    ASSERT_NE(entry, names.Unwrap().end());
    EXPECT_EQ(entry->name, "North Probe");
    EXPECT_EQ(entry->parentId, *world.GetSceneId(parent));
    // Name inspection owns only the metadata envelope, not component payload validation.
    auto bytes = saved.Unwrap();
    bytes[4] = std::byte{5};
    auto wrongVersion = scene::ReadEntityNames(bytes);
    ASSERT_TRUE(wrongVersion.IsErr());
    EXPECT_EQ(wrongVersion.GetError().Code(), ErrorCode::SchemaVersionMismatch);
    bytes = saved.Unwrap();
    bytes.resize(12 + 2 * 16 + 4); // envelope length remains, body is missing
    EXPECT_TRUE(scene::ReadEntityNames(bytes).IsErr());
    bytes = saved.Unwrap();
    std::copy_n(bytes.begin() + kSceneHeaderBytes, 16, bytes.begin() + kSceneHeaderBytes + 16);
    EXPECT_TRUE(scene::ReadEntityNames(bytes).IsErr());
    EXPECT_EQ(world.EntityCount(), 2U);
}
