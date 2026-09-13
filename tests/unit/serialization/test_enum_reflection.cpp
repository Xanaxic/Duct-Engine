// Unit tests for enum-property reflection (spec §E4-A).
//
// Covers the property-to-enum bridge added for the read-only Inspector:
//   - an enum-typed field declared with DUCT_ENUM_PROPERTY reports
//     PropertyType::Enum and the correct enumHash + underlying size
//   - DUCT_REGISTER_ENUM_BEGIN/VALUE/END registers an EnumTypeDesc whose
//     GetName/GetRawValue round-trip the enumerators
//   - the stored value (underlying integer) resolves to its name via the
//     property's enumHash -> TypeRegistry::GetEnumType -> GetName chain
//   - enum registration is idempotent for an identical enum

#include "engine/core/hash/crc32.h"
#include "engine/core/reflection/type_registry.h"
#include "engine/serialization/binary_reader.h"
#include "engine/serialization/binary_writer.h"
#include "engine/serialization/reflection_macros.h"
#include "engine/serialization/reflection_registry.h"

#include <cstddef>
#include <cstdint>
#include <gtest/gtest.h>
#include <string>
#include <utility>
#include <vector>

using namespace duct;

namespace {

enum class TestProjection : std::uint8_t {
    Perspective = 0,
    Orthographic = 1,
};

#define TEST_PROJECTION_STABLE_NAME "tests::TestProjection"

struct EnumPropComponent {
    TestProjection projection = TestProjection::Perspective;
    float fovY = 1.0F;

    DUCT_REFLECT()
};

enum class SignedShortMode : std::int16_t {
    Negative = -2,
    Positive = 7,
};

#define TEST_SHORT_MODE_STABLE_NAME "tests::SignedShortMode"

struct Enum16Component {
    SignedShortMode mode = SignedShortMode::Negative;

    DUCT_REFLECT()
};

enum class HighBitFlags : std::uint64_t {
    Low = 1,
    High = std::uint64_t{1} << 63U,
};

#define TEST_HIGH_BIT_FLAGS_STABLE_NAME "tests::HighBitFlags"

struct Enum64Component {
    HighBitFlags flags = HighBitFlags::High;

    DUCT_REFLECT()
};

} // namespace

DUCT_REFLECT_BEGIN_STABLE(EnumPropComponent, "tests::EnumPropComponent")
DUCT_REGISTER_ENUM_BEGIN(TestProjection, TEST_PROJECTION_STABLE_NAME)
DUCT_ENUM_VALUE(TestProjection, Perspective)
DUCT_ENUM_VALUE(TestProjection, Orthographic)
DUCT_REGISTER_ENUM_END(registry);
DUCT_ENUM_PROPERTY(projection, "Projection", TEST_PROJECTION_STABLE_NAME)
DUCT_PROPERTY(fovY, "FOV Y")
DUCT_REFLECT_END()

DUCT_REFLECT_BEGIN_STABLE(Enum16Component, "tests::Enum16Component")
DUCT_REGISTER_ENUM_BEGIN(SignedShortMode, TEST_SHORT_MODE_STABLE_NAME)
DUCT_ENUM_VALUE(SignedShortMode, Negative)
DUCT_ENUM_VALUE(SignedShortMode, Positive)
DUCT_REGISTER_ENUM_END(registry);
DUCT_ENUM_PROPERTY(mode, "Mode", TEST_SHORT_MODE_STABLE_NAME)
DUCT_REFLECT_END()

DUCT_REFLECT_BEGIN_STABLE(Enum64Component, "tests::Enum64Component")
DUCT_REGISTER_ENUM_BEGIN(HighBitFlags, TEST_HIGH_BIT_FLAGS_STABLE_NAME)
DUCT_ENUM_VALUE(HighBitFlags, Low)
DUCT_ENUM_VALUE(HighBitFlags, High)
DUCT_REGISTER_ENUM_END(registry);
DUCT_ENUM_PROPERTY(flags, "Flags", TEST_HIGH_BIT_FLAGS_STABLE_NAME)
DUCT_REFLECT_END()

namespace {

[[nodiscard]] auto MakeEnumDesc(std::string name) -> core::EnumTypeDesc {
    core::EnumTypeDesc desc;
    desc.enumHash = core::StableTypeHash(name);
    desc.enumName = std::move(name);
    desc.underlyingSize = sizeof(std::int32_t);
    desc.underlyingIsSigned = true;
    desc.values = {
        core::EnumValueInfo{.name = "A", .rawValue = 1},
        core::EnumValueInfo{.name = "B", .rawValue = 2},
    };
    return desc;
}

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

void WriteU64LE(std::vector<std::byte>& data, std::size_t offset, std::uint64_t value) {
    for (int i = 0; i < 8; ++i) {
        data[offset + static_cast<std::size_t>(i)] =
            static_cast<std::byte>((value >> (i * 8)) & 0xFF);
    }
}

void RewriteChecksum(std::vector<std::byte>& data) {
    const auto footerOffset = data.size() - sizeof(std::uint64_t);
    const auto crc = core::Crc32(data.data() + sizeof(serial::BinaryHeader),
                                 footerOffset - sizeof(serial::BinaryHeader));
    WriteU64LE(data, footerOffset, static_cast<std::uint64_t>(crc));
}

[[nodiscard]] auto FindFirstObjectPayloadOffset(const std::vector<std::byte>& data) -> std::size_t {
    auto offset = sizeof(serial::BinaryHeader);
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
    offset += sizeof(std::uint32_t);
    return offset;
}

TEST(EnumReflection, EnumPropertyHasEnumTypeAndHash) {
    core::TypeRegistry registry;
    serial::ReflectionRegistry refReg(registry);
    ASSERT_TRUE(EnumPropComponent::RegisterReflection(refReg).IsOk());

    auto typeResult = registry.GetComponentType(EnumPropComponent::StaticTypeHash());
    ASSERT_TRUE(typeResult.IsOk());
    const auto& desc = typeResult.Unwrap().get();

    const core::PropertyInfo* projectionProp = nullptr;
    for (const auto& prop : desc.properties) {
        if (prop.name == "projection") {
            projectionProp = &prop;
        }
    }
    ASSERT_NE(projectionProp, nullptr);
    EXPECT_EQ(projectionProp->type, core::PropertyType::Enum);
    EXPECT_EQ(projectionProp->enumHash, core::StableTypeHash(TEST_PROJECTION_STABLE_NAME));
    // Stored as the underlying integer (uint8_t), not a wide int.
    EXPECT_EQ(projectionProp->size, sizeof(TestProjection));
}

TEST(EnumReflection, NonEnumPropertyHasZeroEnumHash) {
    core::TypeRegistry registry;
    serial::ReflectionRegistry refReg(registry);
    ASSERT_TRUE(EnumPropComponent::RegisterReflection(refReg).IsOk());
    auto componentTypeResult = registry.GetComponentType(EnumPropComponent::StaticTypeHash());
    ASSERT_TRUE(componentTypeResult.IsOk());
    const auto& desc = componentTypeResult.Unwrap().get();

    for (const auto& prop : desc.properties) {
        if (prop.name == "fovY") {
            EXPECT_EQ(prop.type, core::PropertyType::Float32);
            EXPECT_EQ(prop.enumHash, 0u);
        }
    }
}

TEST(EnumReflection, RegisteredEnumRoundTripsNameAndValue) {
    core::TypeRegistry registry;
    serial::ReflectionRegistry refReg(registry);
    ASSERT_TRUE(EnumPropComponent::RegisterReflection(refReg).IsOk());

    auto enumResult = registry.GetEnumType(core::StableTypeHash(TEST_PROJECTION_STABLE_NAME));
    ASSERT_TRUE(enumResult.IsOk());
    const auto& enumDesc = enumResult.Unwrap().get();
    EXPECT_EQ(enumDesc.underlyingSize, sizeof(TestProjection));
    EXPECT_FALSE(enumDesc.underlyingIsSigned);

    auto name0 = enumDesc.GetName(0);
    ASSERT_TRUE(name0.IsOk());
    EXPECT_EQ(name0.Unwrap(), "Perspective");
    auto name1 = enumDesc.GetName(1);
    ASSERT_TRUE(name1.IsOk());
    EXPECT_EQ(name1.Unwrap(), "Orthographic");

    auto value = enumDesc.GetRawValue("Orthographic");
    ASSERT_TRUE(value.IsOk());
    EXPECT_EQ(value.Unwrap(), 1);

    // Unregistered integer -> explicit error, not a silent default.
    EXPECT_TRUE(enumDesc.GetName(99).IsErr());
}

TEST(EnumReflection, StoredValueResolvesToNameViaProperty) {
    core::TypeRegistry registry;
    serial::ReflectionRegistry refReg(registry);
    ASSERT_TRUE(EnumPropComponent::RegisterReflection(refReg).IsOk());
    auto componentTypeResult = registry.GetComponentType(EnumPropComponent::StaticTypeHash());
    ASSERT_TRUE(componentTypeResult.IsOk());
    const auto& desc = componentTypeResult.Unwrap().get();

    EnumPropComponent instance;
    instance.projection = TestProjection::Orthographic;

    const core::PropertyInfo* projectionProp = nullptr;
    for (const auto& prop : desc.properties) {
        if (prop.name == "projection") {
            projectionProp = &prop;
        }
    }
    ASSERT_NE(projectionProp, nullptr);

    // Read the underlying integer through the property accessor.
    std::uint8_t raw = 0;
    ASSERT_TRUE(projectionProp->CopyValue(&instance, &raw).IsOk());
    EXPECT_EQ(raw, 1u);

    // Resolve integer -> name via the property's enumHash (the Inspector path).
    auto enumResult = registry.GetEnumType(projectionProp->enumHash);
    ASSERT_TRUE(enumResult.IsOk());
    auto name = enumResult.Unwrap().get().GetName(raw);
    ASSERT_TRUE(name.IsOk());
    EXPECT_EQ(name.Unwrap(), "Orthographic");
}

TEST(EnumReflection, EnumRegistrationIsIdempotent) {
    core::TypeRegistry registry;
    serial::ReflectionRegistry refReg(registry);
    // Registering the same component (hence the same enum) twice must succeed.
    ASSERT_TRUE(EnumPropComponent::RegisterReflection(refReg).IsOk());
    ASSERT_TRUE(EnumPropComponent::RegisterReflection(refReg).IsOk());
    EXPECT_TRUE(refReg.ContainsEnum(core::StableTypeHash(TEST_PROJECTION_STABLE_NAME)));
}

TEST(EnumReflection, EnumRegistrationRejectsSameNameDifferentValues) {
    core::TypeRegistry registry;
    serial::ReflectionRegistry refReg(registry);

    auto first = MakeEnumDesc("tests::MismatchEnum");
    auto second = MakeEnumDesc("tests::MismatchEnum");
    second.values[1] = core::EnumValueInfo{.name = "C", .rawValue = 3};

    ASSERT_TRUE(refReg.RegisterEnum(std::move(first)).IsOk());
    auto result = refReg.RegisterEnum(std::move(second));
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), ErrorCode::AlreadyExists);
    EXPECT_NE(std::string(result.GetError().Message()).find("metadata mismatch"),
              std::string::npos);
}

TEST(EnumReflection, EnumWriterRejectsUnknownRawValue) {
    core::TypeRegistry registry;
    serial::ReflectionRegistry refReg(registry);
    ASSERT_TRUE(EnumPropComponent::RegisterReflection(refReg).IsOk());

    EnumPropComponent instance;
    instance.projection = static_cast<TestProjection>(99);

    serial::BinaryWriter writer(registry);
    writer.BeginDocument();
    const auto result = writer.WriteObject(&instance, EnumPropComponent::StaticTypeHash());

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), ErrorCode::InvalidData);
    EXPECT_NE(std::string(result.GetError().Message()).find("enum raw value is not registered"),
              std::string::npos);
}

TEST(EnumReflection, EnumReaderRejectsUnknownRawValueBeforeApplying) {
    core::TypeRegistry registry;
    serial::ReflectionRegistry refReg(registry);
    ASSERT_TRUE(EnumPropComponent::RegisterReflection(refReg).IsOk());

    EnumPropComponent original;
    original.projection = TestProjection::Orthographic;
    original.fovY = 75.0F;

    serial::BinaryWriter writer(registry);
    writer.BeginDocument();
    ASSERT_TRUE(writer.WriteObject(&original, EnumPropComponent::StaticTypeHash()).IsOk());
    auto document = writer.EndDocument();
    ASSERT_TRUE(document.IsOk()) << document.GetError().Message();

    auto data = document.Unwrap();
    const auto payloadOffset = FindFirstObjectPayloadOffset(data);
    ASSERT_LT(payloadOffset, data.size() - sizeof(std::uint64_t));
    ASSERT_EQ(static_cast<std::uint8_t>(data[payloadOffset]), 1u);
    data[payloadOffset] = std::byte{99};
    RewriteChecksum(data);

    EnumPropComponent restored;
    restored.projection = TestProjection::Perspective;
    restored.fovY = 10.0F;

    serial::BinaryReader reader(registry);
    ASSERT_TRUE(reader.BeginDocument(data).IsOk());
    ASSERT_TRUE(reader.ValidateChecksum().IsOk());
    const auto result = reader.ReadObject(&restored, EnumPropComponent::StaticTypeHash());

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), ErrorCode::InvalidData);
    EXPECT_NE(std::string(result.GetError().Message()).find("enum raw value is not registered"),
              std::string::npos);
    EXPECT_EQ(restored.projection, TestProjection::Perspective);
    EXPECT_FLOAT_EQ(restored.fovY, 10.0F);
}

TEST(EnumReflection, SignedInt16EnumRoundTripsThroughBinaryCodec) {
    core::TypeRegistry registry;
    serial::ReflectionRegistry refReg(registry);
    ASSERT_TRUE(Enum16Component::RegisterReflection(refReg).IsOk());

    auto componentTypeResult = registry.GetComponentType(Enum16Component::StaticTypeHash());
    ASSERT_TRUE(componentTypeResult.IsOk());
    const auto& desc = componentTypeResult.Unwrap().get();
    ASSERT_EQ(desc.properties.size(), 1u);
    EXPECT_EQ(desc.properties[0].type, core::PropertyType::Enum);
    EXPECT_EQ(desc.properties[0].size, sizeof(SignedShortMode));

    auto enumDesc = registry.GetEnumType(core::StableTypeHash(TEST_SHORT_MODE_STABLE_NAME));
    ASSERT_TRUE(enumDesc.IsOk());
    EXPECT_EQ(enumDesc.Unwrap().get().underlyingSize, sizeof(SignedShortMode));
    EXPECT_TRUE(enumDesc.Unwrap().get().underlyingIsSigned);
    EXPECT_EQ(enumDesc.Unwrap().get().GetRawValue("Negative").Unwrap(), 0xFFFEu);
    EXPECT_EQ(enumDesc.Unwrap().get().GetName(0xFFFE).Unwrap(), "Negative");

    Enum16Component original;
    original.mode = SignedShortMode::Negative;

    serial::BinaryWriter writer(registry);
    writer.BeginDocument();
    ASSERT_TRUE(writer.WriteObject(&original, Enum16Component::StaticTypeHash()).IsOk());
    auto data = writer.EndDocument();
    ASSERT_TRUE(data.IsOk()) << data.GetError().Message();

    Enum16Component restored;
    restored.mode = SignedShortMode::Positive;
    serial::BinaryReader reader(registry);
    ASSERT_TRUE(reader.BeginDocument(data.Unwrap()).IsOk());
    ASSERT_TRUE(reader.ReadObject(&restored, Enum16Component::StaticTypeHash()).IsOk());
    EXPECT_EQ(restored.mode, SignedShortMode::Negative);
}

TEST(EnumReflection, UnsignedUint64HighBitEnumRoundTripsThroughMetadataAndBinaryCodec) {
    core::TypeRegistry registry;
    serial::ReflectionRegistry refReg(registry);
    ASSERT_TRUE(Enum64Component::RegisterReflection(refReg).IsOk());

    auto componentTypeResult = registry.GetComponentType(Enum64Component::StaticTypeHash());
    ASSERT_TRUE(componentTypeResult.IsOk());
    const auto& desc = componentTypeResult.Unwrap().get();
    ASSERT_EQ(desc.properties.size(), 1u);
    EXPECT_EQ(desc.properties[0].type, core::PropertyType::Enum);
    EXPECT_EQ(desc.properties[0].size, sizeof(HighBitFlags));

    auto enumDesc = registry.GetEnumType(core::StableTypeHash(TEST_HIGH_BIT_FLAGS_STABLE_NAME));
    ASSERT_TRUE(enumDesc.IsOk());
    const auto& metadata = enumDesc.Unwrap().get();
    EXPECT_EQ(metadata.underlyingSize, sizeof(HighBitFlags));
    EXPECT_FALSE(metadata.underlyingIsSigned);

    const std::uint64_t highBit = std::uint64_t{1} << 63U;
    auto rawValue = metadata.GetRawValue("High");
    ASSERT_TRUE(rawValue.IsOk());
    EXPECT_EQ(rawValue.Unwrap(), highBit);

    auto name = metadata.GetName(highBit);
    ASSERT_TRUE(name.IsOk());
    EXPECT_EQ(name.Unwrap(), "High");

    Enum64Component original;
    original.flags = HighBitFlags::High;

    serial::BinaryWriter writer(registry);
    writer.BeginDocument();
    ASSERT_TRUE(writer.WriteObject(&original, Enum64Component::StaticTypeHash()).IsOk());
    auto data = writer.EndDocument();
    ASSERT_TRUE(data.IsOk()) << data.GetError().Message();

    Enum64Component restored;
    restored.flags = HighBitFlags::Low;
    serial::BinaryReader reader(registry);
    ASSERT_TRUE(reader.BeginDocument(data.Unwrap()).IsOk());
    ASSERT_TRUE(reader.ReadObject(&restored, Enum64Component::StaticTypeHash()).IsOk());
    EXPECT_EQ(restored.flags, HighBitFlags::High);
}

} // namespace
