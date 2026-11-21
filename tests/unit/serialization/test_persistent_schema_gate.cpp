#include "engine/core/hash/crc32.h"
#include "engine/core/identity/asset_id.h"
#include "engine/core/identity/entity_handle.h"
#include "engine/core/identity/scene_entity_id.h"
#include "engine/core/reflection/type_registry.h"
#include "engine/scene/components/mesh_renderer.h"
#include "engine/serialization/binary_reader.h"
#include "engine/serialization/binary_writer.h"
#include "engine/serialization/reflection_macros.h"
#include "engine/serialization/serialization_schema.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <gtest/gtest.h>
#include <string>
#include <utility>
#include <vector>

namespace {

struct RuntimeHandleComponent {
    duct::ecs::EntityHandle entity{};

    DUCT_REFLECT()
};

DUCT_REFLECT_BEGIN_STABLE(RuntimeHandleComponent, "duct::test::RuntimeHandleComponent")
DUCT_PROPERTY(entity, "Entity")
DUCT_REFLECT_END()

struct ParserNamedComponent {
    std::int32_t value = 0;

    DUCT_REFLECT()
};

DUCT_REFLECT_BEGIN(ParserNamedComponent)
DUCT_PROPERTY(value, "Value")
DUCT_REFLECT_END()

struct PersistentPilotComponent {
    std::int32_t id = 0;
    float weight = 0.0F;
    duct::core::AssetId asset{};
    duct::core::SceneEntityId sceneEntity{};
    duct::ecs::EntityHandle runtimeOnly{};

    DUCT_REFLECT()
};

enum class MissingMetadataEnum : std::uint8_t {
    A = 1,
};

struct MissingEnumMetadataComponent {
    MissingMetadataEnum value = MissingMetadataEnum::A;
};

DUCT_REFLECT_BEGIN_STABLE(PersistentPilotComponent, "duct::test::PersistentPilotComponent")
DUCT_PROPERTY(id, "ID")
DUCT_PROPERTY(weight, "Weight")
DUCT_PROPERTY(asset, "Asset")
DUCT_PROPERTY(sceneEntity, "Scene Entity")
DUCT_PROPERTY_TRANSIENT(runtimeOnly, "Runtime Only")
DUCT_REFLECT_END()

[[nodiscard]] auto ReadU16LE(const std::vector<std::byte>& data, std::size_t offset)
    -> std::uint16_t {
    return static_cast<std::uint16_t>(data[offset]) |
           (static_cast<std::uint16_t>(data[offset + 1]) << 8);
}

[[nodiscard]] auto ReadU32LE(const std::vector<std::byte>& data, std::size_t offset)
    -> std::uint32_t {
    return static_cast<std::uint32_t>(data[offset]) |
           (static_cast<std::uint32_t>(data[offset + 1]) << 8) |
           (static_cast<std::uint32_t>(data[offset + 2]) << 16) |
           (static_cast<std::uint32_t>(data[offset + 3]) << 24);
}

void WriteU32LE(std::vector<std::byte>& data, std::size_t offset, std::uint32_t value) {
    data[offset] = static_cast<std::byte>(value & 0xFF);
    data[offset + 1] = static_cast<std::byte>((value >> 8) & 0xFF);
    data[offset + 2] = static_cast<std::byte>((value >> 16) & 0xFF);
    data[offset + 3] = static_cast<std::byte>((value >> 24) & 0xFF);
}

void WriteU64LE(std::vector<std::byte>& data, std::size_t offset, std::uint64_t value) {
    for (int i = 0; i < 8; ++i) {
        data[offset + static_cast<std::size_t>(i)] =
            static_cast<std::byte>((value >> (i * 8)) & 0xFF);
    }
}

[[nodiscard]] auto ReadU64LE(const std::vector<std::byte>& data, std::size_t offset)
    -> std::uint64_t {
    std::uint64_t value = 0;
    for (int i = 0; i < 8; ++i) {
        value |= static_cast<std::uint64_t>(data[offset + static_cast<std::size_t>(i)]) << (i * 8);
    }
    return value;
}

[[nodiscard]] auto ComputeChecksum(const std::vector<std::byte>& data) -> std::uint64_t {
    const auto footerOffset = data.size() - sizeof(std::uint64_t);
    const auto crc = duct::core::Crc32(data.data() + sizeof(duct::serial::BinaryHeader),
                                       footerOffset - sizeof(duct::serial::BinaryHeader));
    return static_cast<std::uint64_t>(crc);
}

[[nodiscard]] auto FindFirstTypeNameOffset(const std::vector<std::byte>& data) -> std::size_t {
    auto offset = sizeof(duct::serial::BinaryHeader);
    const auto typeCount = ReadU32LE(data, offset);
    EXPECT_TRUE(typeCount > 0);
    offset += sizeof(std::uint32_t);
    offset += sizeof(std::uint64_t);
    offset += sizeof(std::uint16_t);
    return offset;
}

[[nodiscard]] auto FindFirstObjectDataSizeOffset(const std::vector<std::byte>& data)
    -> std::size_t {
    auto offset = sizeof(duct::serial::BinaryHeader);
    const auto typeCount = ReadU32LE(data, offset);
    offset += sizeof(std::uint32_t);

    for (std::uint32_t i = 0; i < typeCount; ++i) {
        offset += sizeof(std::uint64_t);
        const auto nameLength = ReadU16LE(data, offset);
        offset += sizeof(std::uint16_t) + nameLength;
    }

    offset += sizeof(std::uint32_t);
    offset += sizeof(std::uint16_t);
    offset += sizeof(std::uint16_t);
    return offset;
}

[[nodiscard]] auto MakeMissingEnumMetadataDesc() -> duct::core::ComponentTypeDesc {
    duct::core::ComponentTypeDesc desc;
    desc.typeHash = duct::core::StableTypeHash("duct::test::MissingEnumMetadataComponent");
    desc.typeName = "duct::test::MissingEnumMetadataComponent";
    desc.hasStableTypeName = true;
    desc.size = sizeof(MissingEnumMetadataComponent);
    desc.alignment = alignof(MissingEnumMetadataComponent);
    desc.properties.push_back({
        .name = "value",
        .offset = offsetof(MissingEnumMetadataComponent, value),
        .size = sizeof(MissingMetadataEnum),
        .type = duct::core::PropertyType::Enum,
        .hints = duct::core::PropertyHints::None,
        .version = 1,
        .access =
            duct::core::PropertyAccessor{
                .kind = duct::core::PropertyAccessKind::OffsetTrivialCopy,
            },
        .enumHash = duct::core::StableTypeHash("duct::test::MissingMetadataEnum"),
    });
    return desc;
}

} // namespace

TEST(PersistentSchemaGate, PersistentRejectsEntityHandleBeforeWrite) {
    duct::core::TypeRegistry typeRegistry;
    duct::serial::ReflectionRegistry reflection(typeRegistry);
    ASSERT_TRUE(RuntimeHandleComponent::RegisterReflection(reflection).IsOk());

    RuntimeHandleComponent component{.entity = duct::ecs::EntityHandle{3, 9}};
    duct::serial::BinaryWriter writer(typeRegistry);
    writer.BeginDocument();

    const auto result = writer.WriteObject(&component, RuntimeHandleComponent::StaticTypeHash());
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
    EXPECT_TRUE(std::string(result.GetError().Message()).find("runtime handles are forbidden") !=
                std::string::npos);
}

TEST(PersistentSchemaGate, PersistentRejectsParserDerivedTypeName) {
    duct::core::TypeRegistry typeRegistry;
    duct::serial::ReflectionRegistry reflection(typeRegistry);
    ASSERT_TRUE(ParserNamedComponent::RegisterReflection(reflection).IsOk());

    ParserNamedComponent component{.value = 42};
    duct::serial::BinaryWriter writer(typeRegistry);
    writer.BeginDocument();

    const auto result = writer.WriteObject(&component, ParserNamedComponent::StaticTypeHash());
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
    EXPECT_TRUE(std::string(result.GetError().Message()).find("stable type name") !=
                std::string::npos);
}

TEST(PersistentSchemaGate, TestOnlyAllowsParserDerivedTypeNameExplicitly) {
    duct::core::TypeRegistry typeRegistry;
    duct::serial::ReflectionRegistry reflection(typeRegistry);
    ASSERT_TRUE(ParserNamedComponent::RegisterReflection(reflection).IsOk());

    ParserNamedComponent component{.value = 42};
    duct::serial::BinaryWriter writer(typeRegistry);
    writer.BeginDocument();

    ASSERT_TRUE(writer
                    .WriteObject(&component, ParserNamedComponent::StaticTypeHash(),
                                 duct::serial::SchemaKind::TestOnly)
                    .IsOk());
}

TEST(PersistentSchemaGate, TestOnlySchemaAllowsEntityHandleCodecExplicitly) {
    duct::core::TypeRegistry typeRegistry;
    duct::serial::ReflectionRegistry reflection(typeRegistry);
    ASSERT_TRUE(RuntimeHandleComponent::RegisterReflection(reflection).IsOk());

    RuntimeHandleComponent original{.entity = duct::ecs::EntityHandle{41, 7}};
    duct::serial::BinaryWriter writer(typeRegistry);
    writer.BeginDocument();
    ASSERT_TRUE(writer
                    .WriteObject(&original, RuntimeHandleComponent::StaticTypeHash(),
                                 duct::serial::SchemaKind::TestOnly)
                    .IsOk());
    auto data = writer.EndDocument().Unwrap();

    RuntimeHandleComponent restored;
    duct::serial::BinaryReader reader(typeRegistry);
    ASSERT_TRUE(reader.BeginDocument(data).IsOk());
    ASSERT_TRUE(reader
                    .ReadObject(&restored, RuntimeHandleComponent::StaticTypeHash(),
                                duct::serial::SchemaKind::TestOnly)
                    .IsOk());

    EXPECT_TRUE(restored.entity == original.entity);
}

TEST(PersistentSchemaGate, TestOnlyEntityHandleCodecGoldenLayout) {
    // Wire-layout lock for the shared EntityHandle codec: u64, low 32 bits index,
    // high 32 bits generation, little-endian.
    duct::core::TypeRegistry typeRegistry;
    duct::serial::ReflectionRegistry reflection(typeRegistry);
    ASSERT_TRUE(RuntimeHandleComponent::RegisterReflection(reflection).IsOk());

    RuntimeHandleComponent original{.entity = duct::ecs::EntityHandle{0x89ABCDEFU, 0x01234567U}};
    duct::serial::BinaryWriter writer(typeRegistry);
    writer.BeginDocument();
    ASSERT_TRUE(writer
                    .WriteObject(&original, RuntimeHandleComponent::StaticTypeHash(),
                                 duct::serial::SchemaKind::TestOnly)
                    .IsOk());
    auto data = writer.EndDocument().Unwrap();

    const auto payloadOffset = FindFirstObjectDataSizeOffset(data) + sizeof(std::uint32_t);
    ASSERT_LE(payloadOffset + sizeof(std::uint64_t), data.size());
    const auto packed = ReadU64LE(data, payloadOffset);
    EXPECT_EQ(packed, 0x0123456789ABCDEFULL);
}

TEST(PersistentSchemaGate, PersistentPilotSkipsRuntimeOnlyField) {
    duct::core::TypeRegistry typeRegistry;
    duct::serial::ReflectionRegistry reflection(typeRegistry);
    ASSERT_TRUE(PersistentPilotComponent::RegisterReflection(reflection).IsOk());

    PersistentPilotComponent original;
    original.id = 17;
    original.weight = 2.5F;
    original.asset = duct::core::AssetId{10, 20};
    original.sceneEntity = duct::core::SceneEntityId{30, 40};
    original.runtimeOnly = duct::ecs::EntityHandle{50, 60};

    duct::serial::BinaryWriter writer(typeRegistry);
    writer.BeginDocument();
    ASSERT_TRUE(writer.WriteObject(&original, PersistentPilotComponent::StaticTypeHash()).IsOk());
    auto data = writer.EndDocument().Unwrap();

    PersistentPilotComponent restored;
    restored.runtimeOnly = duct::ecs::EntityHandle{99, 100};
    duct::serial::BinaryReader reader(typeRegistry);
    ASSERT_TRUE(reader.BeginDocument(data).IsOk());
    ASSERT_TRUE(reader.ReadObject(&restored, PersistentPilotComponent::StaticTypeHash()).IsOk());

    EXPECT_TRUE(restored.id == original.id);
    EXPECT_TRUE(restored.weight == original.weight);
    EXPECT_TRUE(restored.asset == original.asset);
    EXPECT_TRUE(restored.sceneEntity == original.sceneEntity);
    EXPECT_TRUE((restored.runtimeOnly == duct::ecs::EntityHandle{99, 100}));
}

TEST(PersistentSchemaGate, MeshRendererResourceRefsValidateAsAssetIdOnly) {
    duct::core::TypeRegistry typeRegistry;
    duct::serial::ReflectionRegistry reflection(typeRegistry);
    ASSERT_TRUE(duct::scene::MeshRenderer::RegisterReflection(reflection).IsOk());

    auto typeResult = typeRegistry.GetComponentType(duct::scene::MeshRenderer::StaticTypeHash());
    ASSERT_TRUE(typeResult.IsOk());
    const auto& desc = typeResult.Unwrap().get();
    ASSERT_TRUE(
        duct::serial::ValidateSchema(desc, duct::serial::SchemaKind::Persistent, typeRegistry)
            .IsOk());

    const auto meshRef = std::find_if(
        desc.properties.begin(), desc.properties.end(),
        [](const duct::core::PropertyInfo& property) { return property.name == "meshRef"; });
    ASSERT_TRUE(meshRef != desc.properties.end());
    EXPECT_TRUE(meshRef->type == duct::core::PropertyType::AssetId);
    EXPECT_TRUE(meshRef->size == sizeof(duct::core::AssetId));
    EXPECT_TRUE(meshRef->access.kind == duct::core::PropertyAccessKind::Callback);
}

TEST(PersistentSchemaGate, MeshRendererSchemaAddsMobilityAfterMaterials) {
    duct::core::TypeRegistry typeRegistry;
    duct::serial::ReflectionRegistry reflection(typeRegistry);
    ASSERT_TRUE(duct::scene::MeshRenderer::RegisterReflection(reflection).IsOk());
    auto typeResult = typeRegistry.GetComponentType(duct::scene::MeshRenderer::StaticTypeHash());
    ASSERT_TRUE(typeResult.IsOk());
    const auto& desc = typeResult.Unwrap().get();
    EXPECT_EQ(desc.schemaVersion, 3U);
    const auto materials = std::find_if(
        desc.properties.begin(), desc.properties.end(),
        [](const duct::core::PropertyInfo& property) { return property.name == "materials"; });
    ASSERT_NE(materials, desc.properties.end());
    EXPECT_EQ(materials->type, duct::core::PropertyType::Array);
    EXPECT_EQ(materials->elementType, duct::core::PropertyType::AssetId);
    EXPECT_EQ(materials->version, 2U);
    ASSERT_EQ(desc.properties.back().name, "mobility");
    EXPECT_EQ(desc.properties.back().version, 3U);
    EXPECT_EQ(desc.properties.back().type, duct::core::PropertyType::Enum);
}

TEST(PersistentSchemaGate, StoredTypeNameMismatchStillRejected) {
    duct::core::TypeRegistry typeRegistry;
    duct::serial::ReflectionRegistry reflection(typeRegistry);
    ASSERT_TRUE(PersistentPilotComponent::RegisterReflection(reflection).IsOk());

    PersistentPilotComponent original{.id = 1, .weight = 2.0F};
    duct::serial::BinaryWriter writer(typeRegistry);
    writer.BeginDocument();
    ASSERT_TRUE(writer.WriteObject(&original, PersistentPilotComponent::StaticTypeHash()).IsOk());
    auto data = writer.EndDocument().Unwrap();

    const auto nameOffset = FindFirstTypeNameOffset(data);
    ASSERT_TRUE(nameOffset < data.size());
    data[nameOffset] = std::byte{'X'};
    WriteU64LE(data, data.size() - sizeof(std::uint64_t), ComputeChecksum(data));

    duct::serial::BinaryReader reader(typeRegistry);
    ASSERT_TRUE(reader.BeginDocument(data).IsOk());
    ASSERT_TRUE(reader.ValidateChecksum().IsOk());

    PersistentPilotComponent restored;
    const auto result = reader.ReadObject(&restored, PersistentPilotComponent::StaticTypeHash());
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
}

TEST(PersistentSchemaGate, UnsupportedPersistentSchemaReturnsErr) {
    duct::core::ComponentTypeDesc desc;
    desc.typeHash = duct::core::StableTypeHash("duct::test::UnsupportedSchema");
    desc.typeName = "duct::test::UnsupportedSchema";
    desc.hasStableTypeName = true;
    desc.size = sizeof(std::uint32_t);
    desc.alignment = alignof(std::uint32_t);
    desc.properties.push_back({
        .name = "unknown",
        .offset = 0,
        .size = sizeof(std::uint32_t),
        .type = duct::core::PropertyType::Unknown,
        .hints = duct::core::PropertyHints::None,
        .version = 1,
    });

    const auto result = duct::serial::ValidateSchema(desc, duct::serial::SchemaKind::Persistent);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
    EXPECT_TRUE(std::string(result.GetError().Message()).find("no binary serialization codec") !=
                std::string::npos);
}

TEST(SerializationSchema, SerializedCodecWidthMatchesWireLayout) {
    using duct::core::PropertyType;
    const std::pair<PropertyType, std::size_t> expected[] = {
        {PropertyType::Unknown, 0},
        {PropertyType::Bool, 1},
        {PropertyType::Int8, 1},
        {PropertyType::Int16, 2},
        {PropertyType::Int32, 4},
        {PropertyType::Int64, 8},
        {PropertyType::Uint8, 1},
        {PropertyType::Uint16, 2},
        {PropertyType::Uint32, 4},
        {PropertyType::Uint64, 8},
        {PropertyType::Float32, 4},
        {PropertyType::Float64, 8},
        {PropertyType::String, 0},
        {PropertyType::Float2, sizeof(float) * 2U},
        {PropertyType::Float3, sizeof(float) * 3U},
        {PropertyType::Float4, sizeof(float) * 4U},
        {PropertyType::Double2, 0},
        {PropertyType::Double3, 0},
        {PropertyType::Double4, 0},
        {PropertyType::Quat, sizeof(float) * 4U},
        {PropertyType::EntityHandle, 8},
        {PropertyType::ResourceHandle, 0},
        {PropertyType::AssetId, sizeof(duct::core::AssetId)},
        {PropertyType::SceneEntityId, sizeof(duct::core::SceneEntityId)},
        {PropertyType::Enum, 0},
        {PropertyType::Array, 0},
    };
    for (const auto& [type, width] : expected) {
        EXPECT_EQ(duct::serial::SerializedCodecWidth(type), width);
    }
}

TEST(PersistentSchemaGate, ArrayRejectsUnsupportedElementType) {
    auto getter = [](const void*, void*) -> duct::Result<void> { return duct::Result<void>::Ok(); };
    auto setter = [](void*, const void*) -> duct::Result<void> { return duct::Result<void>::Ok(); };
    duct::core::ComponentTypeDesc desc;
    desc.typeHash = duct::core::StableTypeHash("duct::test::UnsupportedArrayElement");
    desc.typeName = "duct::test::UnsupportedArrayElement";
    desc.hasStableTypeName = true;
    desc.size = sizeof(std::vector<duct::core::AssetId>);
    desc.alignment = alignof(std::vector<duct::core::AssetId>);
    desc.properties.push_back({
        .name = "values",
        .offset = 0,
        .size = sizeof(std::vector<duct::core::AssetId>),
        .type = duct::core::PropertyType::Array,
        .elementType = duct::core::PropertyType::Float32,
        .hints = duct::core::PropertyHints::None,
        .version = 1,
        .access =
            duct::core::PropertyAccessor{
                .kind = duct::core::PropertyAccessKind::Callback,
                .getter = +getter,
                .setter = +setter,
            },
    });

    const auto result = duct::serial::ValidateSchema(desc, duct::serial::SchemaKind::Persistent);
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
    EXPECT_NE(std::string(result.GetError().Message()).find("is not supported"), std::string::npos);
}

TEST(PersistentSchemaGate, EnumPropertyRequiresRegisteredEnumMetadata) {
    duct::core::TypeRegistry typeRegistry;
    auto desc = MakeMissingEnumMetadataDesc();
    ASSERT_TRUE(typeRegistry.RegisterComponent(std::move(desc)).IsOk());

    MissingEnumMetadataComponent component;
    duct::serial::BinaryWriter writer(typeRegistry);
    writer.BeginDocument();
    const auto result = writer.WriteObject(
        &component, duct::core::StableTypeHash("duct::test::MissingEnumMetadataComponent"));
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
    EXPECT_NE(std::string(result.GetError().Message()).find("enum metadata is not registered"),
              std::string::npos);
}

TEST(PersistentSchemaGate, EnumSchemaValidationWithoutRegistryRequiresTypeRegistry) {
    auto desc = MakeMissingEnumMetadataDesc();

    const auto result = duct::serial::ValidateSchema(desc, duct::serial::SchemaKind::Persistent);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
    EXPECT_NE(std::string(result.GetError().Message())
                  .find("enum schema validation requires TypeRegistry"),
              std::string::npos);
}

TEST(PersistentSchemaGate, MalformedSchemaRejectsMissingAccessor) {
    duct::core::ComponentTypeDesc desc;
    desc.typeHash = duct::core::StableTypeHash("duct::test::MissingAccessor");
    desc.typeName = "duct::test::MissingAccessor";
    desc.hasStableTypeName = true;
    desc.size = sizeof(std::uint32_t);
    desc.alignment = alignof(std::uint32_t);
    desc.properties.push_back({
        .name = "value",
        .offset = 0,
        .size = sizeof(std::uint32_t),
        .type = duct::core::PropertyType::Uint32,
        .hints = duct::core::PropertyHints::None,
        .version = 1,
    });

    const auto result = duct::serial::ValidateSchema(desc, duct::serial::SchemaKind::Persistent);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(std::string(result.GetError().Message()).find("accessor is not registered") !=
                std::string::npos);
}

TEST(PersistentSchemaGate, MalformedSchemaRejectsUndersizedCodecStorage) {
    duct::core::ComponentTypeDesc desc;
    desc.typeHash = duct::core::StableTypeHash("duct::test::UndersizedCodec");
    desc.typeName = "duct::test::UndersizedCodec";
    desc.hasStableTypeName = true;
    desc.size = sizeof(std::uint64_t);
    desc.alignment = alignof(std::uint64_t);
    desc.properties.push_back({
        .name = "value",
        .offset = 0,
        .size = sizeof(std::uint8_t),
        .type = duct::core::PropertyType::Uint64,
        .hints = duct::core::PropertyHints::None,
        .version = 1,
        .access =
            duct::core::PropertyAccessor{
                .kind = duct::core::PropertyAccessKind::OffsetTrivialCopy,
            },
    });

    const auto result = duct::serial::ValidateSchema(desc, duct::serial::SchemaKind::Persistent);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(std::string(result.GetError().Message()).find("smaller than the decoded value") !=
                std::string::npos);
}

TEST(PersistentSchemaGate, MalformedSchemaRejectsStringOffsetTrivialCopy) {
    duct::core::ComponentTypeDesc desc;
    desc.typeHash = duct::core::StableTypeHash("duct::test::StringOffsetTrivialCopy");
    desc.typeName = "duct::test::StringOffsetTrivialCopy";
    desc.hasStableTypeName = true;
    desc.size = sizeof(std::string);
    desc.alignment = alignof(std::string);
    desc.properties.push_back({
        .name = "name",
        .offset = 0,
        .size = sizeof(std::string),
        .type = duct::core::PropertyType::String,
        .hints = duct::core::PropertyHints::None,
        .version = 1,
        .access =
            duct::core::PropertyAccessor{
                .kind = duct::core::PropertyAccessKind::OffsetTrivialCopy,
            },
    });

    const auto result = duct::serial::ValidateSchema(desc, duct::serial::SchemaKind::Persistent);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(std::string(result.GetError().Message()).find("OffsetTrivialCopy") !=
                std::string::npos);
}

TEST(PersistentSchemaGate, MalformedSchemaRejectsOffsetOverflow) {
    duct::core::ComponentTypeDesc desc;
    desc.typeHash = duct::core::StableTypeHash("duct::test::OffsetOverflow");
    desc.typeName = "duct::test::OffsetOverflow";
    desc.hasStableTypeName = true;
    desc.size = sizeof(std::uint32_t);
    desc.alignment = alignof(std::uint32_t);
    desc.properties.push_back({
        .name = "value",
        .offset = static_cast<std::size_t>(-1),
        .size = sizeof(std::uint32_t),
        .type = duct::core::PropertyType::Uint32,
        .hints = duct::core::PropertyHints::None,
        .version = 1,
        .access =
            duct::core::PropertyAccessor{
                .kind = duct::core::PropertyAccessKind::OffsetTrivialCopy,
            },
    });

    const auto result = duct::serial::ValidateSchema(desc, duct::serial::SchemaKind::Persistent);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(std::string(result.GetError().Message()).find("extends beyond component size") !=
                std::string::npos);
}

TEST(PersistentSchemaGate, MalformedSchemaRejectsOversizedPropertyStorage) {
    duct::core::ComponentTypeDesc desc;
    desc.typeHash = duct::core::StableTypeHash("duct::test::OversizedPropertyStorage");
    desc.typeName = "duct::test::OversizedPropertyStorage";
    desc.hasStableTypeName = true;
    desc.size = sizeof(std::uint64_t);
    desc.alignment = alignof(std::uint64_t);
    desc.properties.push_back({
        .name = "value",
        .offset = sizeof(std::uint32_t),
        .size = sizeof(std::uint64_t),
        .type = duct::core::PropertyType::Uint32,
        .hints = duct::core::PropertyHints::None,
        .version = 1,
        .access =
            duct::core::PropertyAccessor{
                .kind = duct::core::PropertyAccessKind::OffsetTrivialCopy,
            },
    });

    const auto result = duct::serial::ValidateSchema(desc, duct::serial::SchemaKind::Persistent);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(std::string(result.GetError().Message()).find("extends beyond component size") !=
                std::string::npos);
}

TEST(PersistentSchemaGate, CorruptedPayloadReturnsErrWithoutDefaultFallback) {
    duct::core::TypeRegistry typeRegistry;
    duct::serial::ReflectionRegistry reflection(typeRegistry);
    ASSERT_TRUE(PersistentPilotComponent::RegisterReflection(reflection).IsOk());

    PersistentPilotComponent original{.id = 4, .weight = 5.0F};
    duct::serial::BinaryWriter writer(typeRegistry);
    writer.BeginDocument();
    ASSERT_TRUE(writer.WriteObject(&original, PersistentPilotComponent::StaticTypeHash()).IsOk());
    auto data = writer.EndDocument().Unwrap();

    const auto dataSizeOffset = FindFirstObjectDataSizeOffset(data);
    WriteU32LE(data, dataSizeOffset, 0xFFFF'FFFFU);
    WriteU64LE(data, data.size() - sizeof(std::uint64_t), ComputeChecksum(data));

    duct::serial::BinaryReader reader(typeRegistry);
    ASSERT_TRUE(reader.BeginDocument(data).IsOk());
    PersistentPilotComponent restored;
    const auto result = reader.ReadObject(&restored, PersistentPilotComponent::StaticTypeHash());
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
}
