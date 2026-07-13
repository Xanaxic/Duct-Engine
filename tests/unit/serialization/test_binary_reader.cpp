#include "engine/core/hash/crc32.h"
#include "engine/core/math/quat.h"
#include "engine/serialization/binary_reader.h"
#include "engine/serialization/binary_writer.h"
#include "engine/serialization/reflection_macros.h"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <gtest/gtest.h>
#include <limits>
#include <string>
#include <vector>

using namespace duct;

// ── Test component ──

struct TestData {
    std::int32_t id = 0;
    float value = 0.0f;
    std::string name{};

    DUCT_REFLECT()
};

DUCT_REFLECT_BEGIN_STABLE(TestData, "duct::test::BinaryReaderTestData")
DUCT_PROPERTY(id, "ID")
DUCT_PROPERTY(value, "Value")
DUCT_PROPERTY(name, "Name")
DUCT_REFLECT_END()

struct TransientData {
    std::int32_t persisted = 0;
    std::int32_t runtimeOnly = 0;
};

struct FooterBoundaryData {
    std::int32_t first = 0;
    std::int32_t second = 0;
};

struct QuatData {
    duct::math::Quat rotation{};
    float scalar = 0.0f;

    DUCT_REFLECT()
};

DUCT_REFLECT_BEGIN_STABLE(QuatData, "duct::test::QuatData")
DUCT_PROPERTY(rotation, "Rotation")
DUCT_PROPERTY(scalar, "Scalar")
DUCT_REFLECT_END()

struct CallbackAccessData {
    std::int32_t value = 0;
    std::int32_t valueSetterCount = 0;
    std::int32_t cachedDouble = 0;
    std::string text{};
    std::int32_t textSetterCount = 0;
    std::size_t cachedTextLength = 0;
};

struct IntAndStringData {
    std::int32_t prefix = 0;
    std::string text{};
};

namespace {

constexpr std::uint64_t kCallbackAccessTypeHash = 0x43414C4C4241434BULL;
constexpr std::uint64_t kFailingCallbackAccessTypeHash = 0x4641494C43414C4CULL;
constexpr std::uint64_t kIntAndStringTypeHash = 0x494E54535452494EULL;

auto GetCallbackValue(const void* object, void* outValue) -> Result<void> {
    if (object == nullptr || outValue == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData, "callback value getter received null",
                                 duct::ErrorSubsystem::Serialization);
    }
    const auto* typed = static_cast<const CallbackAccessData*>(object);
    *static_cast<std::int32_t*>(outValue) = typed->value;
    return Result<void>::Ok();
}

auto SetCallbackValue(void* object, const void* value) -> Result<void> {
    if (object == nullptr || value == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData, "callback value setter received null",
                                 duct::ErrorSubsystem::Serialization);
    }
    auto* typed = static_cast<CallbackAccessData*>(object);
    typed->value = *static_cast<const std::int32_t*>(value);
    typed->cachedDouble = typed->value * 2;
    ++typed->valueSetterCount;
    return Result<void>::Ok();
}

auto GetCallbackText(const void* object, void* outValue) -> Result<void> {
    if (object == nullptr || outValue == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData, "callback text getter received null",
                                 duct::ErrorSubsystem::Serialization);
    }
    const auto* typed = static_cast<const CallbackAccessData*>(object);
    *static_cast<std::string*>(outValue) = typed->text;
    return Result<void>::Ok();
}

auto SetCallbackText(void* object, const void* value) -> Result<void> {
    if (object == nullptr || value == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData, "callback text setter received null",
                                 duct::ErrorSubsystem::Serialization);
    }
    auto* typed = static_cast<CallbackAccessData*>(object);
    typed->text = *static_cast<const std::string*>(value);
    typed->cachedTextLength = typed->text.size();
    ++typed->textSetterCount;
    return Result<void>::Ok();
}

auto FailCallbackTextSetter(void* object, const void* value) -> Result<void> {
    if (object == nullptr || value == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData, "callback text setter received null",
                                 duct::ErrorSubsystem::Serialization);
    }
    return Result<void>::Err(ErrorCode::InvalidData, "intentional callback setter failure",
                             duct::ErrorSubsystem::Serialization);
}

auto MakeCallbackAccessDesc() -> core::ComponentTypeDesc {
    core::ComponentTypeDesc desc;
    desc.typeHash = kCallbackAccessTypeHash;
    desc.typeName = "duct::test::CallbackAccessData";
    desc.hasStableTypeName = true;
    desc.size = sizeof(CallbackAccessData);
    desc.alignment = alignof(CallbackAccessData);
    // Callback accessors do not address object storage through PropertyInfo::offset.
    desc.properties.push_back({
        .name = "value",
        .offset = 0,
        .size = sizeof(std::int32_t),
        .type = core::PropertyType::Int32,
        .hints = core::PropertyHints::None,
        .version = 1,
        .access =
            core::PropertyAccessor{
                .kind = core::PropertyAccessKind::Callback,
                .getter = &GetCallbackValue,
                .setter = &SetCallbackValue,
            },
    });
    desc.properties.push_back({
        .name = "text",
        .offset = 0,
        .size = sizeof(std::string),
        .type = core::PropertyType::String,
        .hints = core::PropertyHints::None,
        .version = 1,
        .access =
            core::PropertyAccessor{
                .kind = core::PropertyAccessKind::Callback,
                .getter = &GetCallbackText,
                .setter = &SetCallbackText,
            },
    });
    return desc;
}

auto MakeFailingCallbackAccessDesc() -> core::ComponentTypeDesc {
    auto desc = MakeCallbackAccessDesc();
    desc.typeHash = kFailingCallbackAccessTypeHash;
    desc.typeName = "duct::test::FailingCallbackAccessData";
    desc.properties[1].access.setter = &FailCallbackTextSetter;
    return desc;
}

auto MakeIntAndStringDesc() -> core::ComponentTypeDesc {
    core::ComponentTypeDesc desc;
    desc.typeHash = kIntAndStringTypeHash;
    desc.typeName = "duct::test::IntAndStringData";
    desc.hasStableTypeName = true;
    desc.size = sizeof(IntAndStringData);
    desc.alignment = alignof(IntAndStringData);
    // Both accessors are callback-based because the owner is not standard-layout.
    desc.properties.push_back({
        .name = "prefix",
        .offset = 0,
        .size = sizeof(std::int32_t),
        .type = core::PropertyType::Int32,
        .hints = core::PropertyHints::None,
        .version = 1,
        .access =
            core::MakePropertyAccessor<IntAndStringData, std::int32_t, &IntAndStringData::prefix>(),
    });
    desc.properties.push_back({
        .name = "text",
        .offset = 0,
        .size = sizeof(std::string),
        .type = core::PropertyType::String,
        .hints = core::PropertyHints::None,
        .version = 1,
        .access =
            core::MakePropertyAccessor<IntAndStringData, std::string, &IntAndStringData::text>(),
    });
    return desc;
}

auto ReadU16LE(const std::vector<std::byte>& data, std::size_t offset) -> std::uint16_t {
    return static_cast<std::uint16_t>(data[offset]) |
           (static_cast<std::uint16_t>(data[offset + 1]) << 8);
}

auto ReadU32LE(const std::vector<std::byte>& data, std::size_t offset) -> std::uint32_t {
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

// Recompute the CRC-32/ISO-HDLC checksum as the writer would, for test helpers that
// need to patch a blob and then fix up the footer.
auto ComputeChecksum(const std::vector<std::byte>& data) -> std::uint64_t {
    const auto footerOffset = data.size() - sizeof(std::uint64_t);
    const auto crc = duct::core::Crc32(data.data() + sizeof(serial::BinaryHeader),
                                       footerOffset - sizeof(serial::BinaryHeader));
    return static_cast<std::uint64_t>(crc);
}

auto FindFirstObjectDataSizeOffset(const std::vector<std::byte>& data) -> std::size_t {
    auto offset = sizeof(serial::BinaryHeader);
    const auto typeCount = ReadU32LE(data, offset);
    offset += sizeof(std::uint32_t);

    for (std::uint32_t i = 0; i < typeCount; ++i) {
        offset += sizeof(std::uint64_t);
        const auto nameLength = ReadU16LE(data, offset);
        offset += sizeof(std::uint16_t) + nameLength;
    }

    offset += sizeof(std::uint32_t); // objectCount
    offset += sizeof(std::uint16_t); // typeIndex
    offset += sizeof(std::uint16_t); // schemaVersion
    return offset;
}

auto FindFirstTypeNameOffset(const std::vector<std::byte>& data) -> std::size_t {
    auto offset = sizeof(serial::BinaryHeader);
    const auto typeCount = ReadU32LE(data, offset);
    EXPECT_TRUE(typeCount > 0);
    offset += sizeof(std::uint32_t);
    offset += sizeof(std::uint64_t); // typeHash
    offset += sizeof(std::uint16_t); // nameLength
    return offset;
}

} // namespace

// Test 1: Round-trip — write then read
TEST(BinaryReader, RoundTrip) {
    core::TypeRegistry typeRegistry;
    serial::ReflectionRegistry refReg(typeRegistry);
    ASSERT_TRUE(TestData::RegisterReflection(refReg).IsOk());

    TestData original;
    original.id = 123;
    original.value = 45.67f;
    original.name = "HelloWorld";

    serial::BinaryWriter writer(typeRegistry);
    writer.BeginDocument();
    ASSERT_TRUE(writer.WriteObject(&original, TestData::StaticTypeHash()).IsOk());
    auto data = writer.EndDocument().Unwrap();

    serial::BinaryReader reader(typeRegistry);
    ASSERT_TRUE(reader.BeginDocument(data).IsOk());
    ASSERT_TRUE(reader.GetObjectCount() == 1);

    TestData restored;
    auto readRes = reader.ReadObject(&restored, TestData::StaticTypeHash());
    ASSERT_TRUE(readRes.IsOk());
    ASSERT_TRUE(reader.HasReadAllObjects());

    ASSERT_TRUE(restored.id == original.id);
    ASSERT_TRUE(restored.value == original.value);
    ASSERT_TRUE(restored.name == original.name);
}

// Test 2: Checksum validation passes for valid data
TEST(BinaryReader, ChecksumValid) {
    core::TypeRegistry typeRegistry;
    serial::ReflectionRegistry refReg(typeRegistry);
    ASSERT_TRUE(TestData::RegisterReflection(refReg).IsOk());

    TestData obj{42, 3.14f, "test"};
    serial::BinaryWriter writer(typeRegistry);
    writer.BeginDocument();
    ASSERT_TRUE(writer.WriteObject(&obj, TestData::StaticTypeHash()).IsOk());
    auto data = writer.EndDocument().Unwrap();

    serial::BinaryReader reader(typeRegistry);
    ASSERT_TRUE(reader.BeginDocument(data).IsOk());
    ASSERT_TRUE(reader.ValidateChecksum().IsOk());
}

// Test 3: magic mismatch returns error
TEST(BinaryReader, MagicMismatch) {
    core::TypeRegistry typeRegistry;
    serial::ReflectionRegistry refReg(typeRegistry);
    ASSERT_TRUE(TestData::RegisterReflection(refReg).IsOk());

    TestData obj{};
    serial::BinaryWriter writer(typeRegistry);
    writer.BeginDocument();
    ASSERT_TRUE(writer.WriteObject(&obj, TestData::StaticTypeHash()).IsOk());
    auto data = writer.EndDocument().Unwrap();

    // Corrupt magic
    data[0] = std::byte{0xFF};

    serial::BinaryReader reader(typeRegistry);
    auto res = reader.BeginDocument(data);
    ASSERT_TRUE(res.IsErr());
    ASSERT_TRUE(res.GetError().Code() == ErrorCode::InvalidData);
}

TEST(BinaryReader, RejectsNonZeroHeaderFlags) {
    core::TypeRegistry typeRegistry;
    serial::ReflectionRegistry refReg(typeRegistry);
    ASSERT_TRUE(TestData::RegisterReflection(refReg).IsOk());

    TestData obj{};
    serial::BinaryWriter writer(typeRegistry);
    writer.BeginDocument();
    ASSERT_TRUE(writer.WriteObject(&obj, TestData::StaticTypeHash()).IsOk());
    auto data = writer.EndDocument().Unwrap();

    WriteU32LE(data, offsetof(serial::BinaryHeader, flags), 1);

    serial::BinaryReader reader(typeRegistry);
    auto res = reader.BeginDocument(data);
    ASSERT_TRUE(res.IsErr());
    EXPECT_EQ(res.GetError().Code(), ErrorCode::InvalidData);
    EXPECT_NE(std::string(res.GetError().Message()).find("flags"), std::string::npos);
}

TEST(BinaryReader, RejectsNonZeroReservedHeaderBytes) {
    core::TypeRegistry typeRegistry;
    serial::ReflectionRegistry refReg(typeRegistry);
    ASSERT_TRUE(TestData::RegisterReflection(refReg).IsOk());

    TestData obj{};
    serial::BinaryWriter writer(typeRegistry);
    writer.BeginDocument();
    ASSERT_TRUE(writer.WriteObject(&obj, TestData::StaticTypeHash()).IsOk());
    auto data = writer.EndDocument().Unwrap();

    data[offsetof(serial::BinaryHeader, reserved) + 7U] = std::byte{0x01};

    serial::BinaryReader reader(typeRegistry);
    auto res = reader.BeginDocument(data);
    ASSERT_TRUE(res.IsErr());
    EXPECT_EQ(res.GetError().Code(), ErrorCode::InvalidData);
    EXPECT_NE(std::string(res.GetError().Message()).find("reserved"), std::string::npos);
}

// Test 4: typeHash not registered returns error
TEST(BinaryReader, TypeHashNotRegistered) {
    core::TypeRegistry typeRegistry;
    serial::ReflectionRegistry refReg(typeRegistry);
    ASSERT_TRUE(TestData::RegisterReflection(refReg).IsOk());

    TestData obj{};
    serial::BinaryWriter writer(typeRegistry);
    writer.BeginDocument();
    ASSERT_TRUE(writer.WriteObject(&obj, TestData::StaticTypeHash()).IsOk());
    auto data = writer.EndDocument().Unwrap();

    // Create a fresh TypeRegistry without registering TestData
    core::TypeRegistry emptyRegistry;
    serial::BinaryReader reader(emptyRegistry);
    ASSERT_TRUE(reader.BeginDocument(data).IsOk());

    TestData restored;
    auto res = reader.ReadObject(&restored, TestData::StaticTypeHash());
    ASSERT_TRUE(res.IsErr());
    ASSERT_TRUE(res.GetError().Code() == ErrorCode::ComponentTypeNotFound);
}

TEST(BinaryReader, StoredTypeNameMismatchRejected) {
    core::TypeRegistry typeRegistry;
    serial::ReflectionRegistry refReg(typeRegistry);
    ASSERT_TRUE(TestData::RegisterReflection(refReg).IsOk());

    TestData obj{42, 3.14f, "test"};
    serial::BinaryWriter writer(typeRegistry);
    writer.BeginDocument();
    ASSERT_TRUE(writer.WriteObject(&obj, TestData::StaticTypeHash()).IsOk());
    auto data = writer.EndDocument().Unwrap();

    const auto nameOffset = FindFirstTypeNameOffset(data);
    ASSERT_TRUE(nameOffset < data.size());
    data[nameOffset] = std::byte{'X'}; // "TestData" -> "XestData", same hash table entry.
    WriteU64LE(data, data.size() - sizeof(std::uint64_t), ComputeChecksum(data));

    serial::BinaryReader reader(typeRegistry);
    ASSERT_TRUE(reader.BeginDocument(data).IsOk());
    ASSERT_TRUE(reader.ValidateChecksum().IsOk());

    TestData restored;
    auto result = reader.ReadObject(&restored, TestData::StaticTypeHash());
    ASSERT_TRUE(result.IsErr());
    ASSERT_TRUE(result.GetError().Code() == ErrorCode::InvalidData);
}

// Test 5: Empty data returns error
TEST(BinaryReader, EmptyData) {
    core::TypeRegistry typeRegistry;
    serial::BinaryReader reader(typeRegistry);
    std::vector<std::byte> empty;
    auto res = reader.BeginDocument(empty);
    ASSERT_TRUE(res.IsErr());
}

// Test 6: Multiple objects round-trip
TEST(BinaryReader, MultipleObjects) {
    core::TypeRegistry typeRegistry;
    serial::ReflectionRegistry refReg(typeRegistry);
    ASSERT_TRUE(TestData::RegisterReflection(refReg).IsOk());

    serial::BinaryWriter writer(typeRegistry);
    writer.BeginDocument();

    TestData obj1{1, 1.0f, "First"};
    TestData obj2{2, 2.0f, "Second"};
    TestData obj3{3, 3.0f, "Third"};

    ASSERT_TRUE(writer.WriteObject(&obj1, TestData::StaticTypeHash()).IsOk());
    ASSERT_TRUE(writer.WriteObject(&obj2, TestData::StaticTypeHash()).IsOk());
    ASSERT_TRUE(writer.WriteObject(&obj3, TestData::StaticTypeHash()).IsOk());
    auto data = writer.EndDocument().Unwrap();

    serial::BinaryReader reader(typeRegistry);
    ASSERT_TRUE(reader.BeginDocument(data).IsOk());
    ASSERT_TRUE(reader.GetObjectCount() == 3);

    TestData r1, r2, r3;
    ASSERT_TRUE(reader.ReadObject(&r1, TestData::StaticTypeHash()).IsOk());
    ASSERT_TRUE(reader.ReadObject(&r2, TestData::StaticTypeHash()).IsOk());
    ASSERT_TRUE(reader.ReadObject(&r3, TestData::StaticTypeHash()).IsOk());

    ASSERT_TRUE(r1.id == 1 && r1.name == "First");
    ASSERT_TRUE(r2.id == 2 && r2.name == "Second");
    ASSERT_TRUE(r3.id == 3 && r3.name == "Third");
}

// Test 7: huge typeCount returns error before allocating type table
TEST(BinaryReader, HugeTypeCountRejected) {
    std::vector<std::byte> data(sizeof(serial::BinaryHeader) + sizeof(std::uint32_t) +
                                    sizeof(std::uint32_t) + sizeof(std::uint64_t),
                                std::byte{0});

    WriteU32LE(data, 0, serial::kBinaryMagic);
    WriteU32LE(data, 4, serial::kBinaryFormatVersion);
    WriteU32LE(data, 8, 0);

    auto offset = sizeof(serial::BinaryHeader);
    const auto typeCount = std::numeric_limits<std::uint32_t>::max();
    WriteU32LE(data, offset, typeCount);

    core::TypeRegistry typeRegistry;
    serial::BinaryReader reader(typeRegistry);
    auto res = reader.BeginDocument(data);
    ASSERT_TRUE(res.IsErr());
    ASSERT_TRUE(res.GetError().Code() == ErrorCode::InvalidData);
}

// Test 8: Transient properties are not serialized and keep caller defaults
TEST(BinaryReader, TransientPropertySkipped) {
    constexpr std::uint64_t kTransientTypeHash = 0x544553545452414EULL;

    core::TypeRegistry typeRegistry;
    core::ComponentTypeDesc desc;
    desc.typeHash = kTransientTypeHash;
    desc.typeName = "TransientData";
    desc.hasStableTypeName = true;
    desc.size = sizeof(TransientData);
    desc.alignment = alignof(TransientData);
    desc.properties.push_back({
        .name = "persisted",
        .offset = offsetof(TransientData, persisted),
        .size = sizeof(std::int32_t),
        .type = core::PropertyType::Int32,
        .hints = core::PropertyHints::None,
        .version = 1,
        .access = core::PropertyAccessor{.kind = core::PropertyAccessKind::OffsetTrivialCopy},
    });
    desc.properties.push_back({
        .name = "runtimeOnly",
        .offset = offsetof(TransientData, runtimeOnly),
        .size = sizeof(std::int32_t),
        .type = core::PropertyType::Int32,
        .hints = core::PropertyHints::Transient,
        .version = 1,
        .access = core::PropertyAccessor{.kind = core::PropertyAccessKind::OffsetTrivialCopy},
    });
    ASSERT_TRUE(typeRegistry.RegisterComponent(desc).IsOk());

    TransientData original{.persisted = 42, .runtimeOnly = 777};
    serial::BinaryWriter writer(typeRegistry);
    writer.BeginDocument();
    ASSERT_TRUE(writer.WriteObject(&original, kTransientTypeHash).IsOk());
    auto data = writer.EndDocument().Unwrap();

    TransientData restored{.persisted = 0, .runtimeOnly = 1234};
    serial::BinaryReader reader(typeRegistry);
    ASSERT_TRUE(reader.BeginDocument(data).IsOk());
    ASSERT_TRUE(reader.ReadObject(&restored, kTransientTypeHash).IsOk());

    ASSERT_TRUE(restored.persisted == 42);
    ASSERT_TRUE(restored.runtimeOnly == 1234);
}

// Test 9: Object payload must not be allowed to consume checksum bytes
TEST(BinaryReader, ObjectPayloadCannotConsumeFooter) {
    constexpr std::uint64_t kFooterBoundaryTypeHash = 0x464F4F5445524244ULL;

    core::TypeRegistry writerRegistry;
    core::ComponentTypeDesc writerDesc;
    writerDesc.typeHash = kFooterBoundaryTypeHash;
    writerDesc.typeName = "FooterBoundaryData";
    writerDesc.hasStableTypeName = true;
    writerDesc.size = sizeof(FooterBoundaryData);
    writerDesc.alignment = alignof(FooterBoundaryData);
    writerDesc.properties.push_back({
        .name = "first",
        .offset = offsetof(FooterBoundaryData, first),
        .size = sizeof(std::int32_t),
        .type = core::PropertyType::Int32,
        .hints = core::PropertyHints::None,
        .version = 1,
        .access = core::PropertyAccessor{.kind = core::PropertyAccessKind::OffsetTrivialCopy},
    });
    ASSERT_TRUE(writerRegistry.RegisterComponent(writerDesc).IsOk());

    FooterBoundaryData original{.first = 17, .second = 29};
    serial::BinaryWriter writer(writerRegistry);
    writer.BeginDocument();
    ASSERT_TRUE(writer.WriteObject(&original, kFooterBoundaryTypeHash).IsOk());
    auto data = writer.EndDocument().Unwrap();
    WriteU32LE(data, FindFirstObjectDataSizeOffset(data), sizeof(std::int32_t) * 2U);

    core::TypeRegistry readerRegistry;
    core::ComponentTypeDesc readerDesc = writerDesc;
    readerDesc.properties.push_back({
        .name = "second",
        .offset = offsetof(FooterBoundaryData, second),
        .size = sizeof(std::int32_t),
        .type = core::PropertyType::Int32,
        .hints = core::PropertyHints::None,
        .version = 1,
        .access = core::PropertyAccessor{.kind = core::PropertyAccessKind::OffsetTrivialCopy},
    });
    ASSERT_TRUE(readerRegistry.RegisterComponent(readerDesc).IsOk());

    FooterBoundaryData restored;
    serial::BinaryReader reader(readerRegistry);
    ASSERT_TRUE(reader.BeginDocument(data).IsOk());
    auto res = reader.ReadObject(&restored, kFooterBoundaryTypeHash);
    ASSERT_TRUE(res.IsErr());
    ASSERT_TRUE(res.GetError().Code() == ErrorCode::InvalidData);
}

// Test 10: Quat binary round-trip preserves x/y/z/w
TEST(BinaryReader, QuatRoundTrip) {
    core::TypeRegistry typeRegistry;
    serial::ReflectionRegistry refReg(typeRegistry);
    ASSERT_TRUE(QuatData::RegisterReflection(refReg).IsOk());

    QuatData original;
    original.rotation = duct::math::Quat{0.1f, 0.2f, 0.3f, 0.4f};
    original.scalar = 7.5f;

    serial::BinaryWriter writer(typeRegistry);
    writer.BeginDocument();
    ASSERT_TRUE(writer.WriteObject(&original, QuatData::StaticTypeHash()).IsOk());
    auto data = writer.EndDocument().Unwrap();

    serial::BinaryReader reader(typeRegistry);
    ASSERT_TRUE(reader.BeginDocument(data).IsOk());
    ASSERT_TRUE(reader.GetObjectCount() == 1);

    QuatData restored;
    ASSERT_TRUE(reader.ReadObject(&restored, QuatData::StaticTypeHash()).IsOk());

    ASSERT_TRUE(restored.rotation.x == original.rotation.x);
    ASSERT_TRUE(restored.rotation.y == original.rotation.y);
    ASSERT_TRUE(restored.rotation.z == original.rotation.z);
    ASSERT_TRUE(restored.rotation.w == original.rotation.w);
    ASSERT_TRUE(restored.scalar == original.scalar);
}

// Test 11: HasReadAllObjects detects unread payload before checksum
TEST(BinaryReader, UnreadPayloadDetected) {
    core::TypeRegistry typeRegistry;
    serial::ReflectionRegistry refReg(typeRegistry);
    ASSERT_TRUE(TestData::RegisterReflection(refReg).IsOk());

    TestData original{7, 8.0f, "Payload"};
    serial::BinaryWriter writer(typeRegistry);
    writer.BeginDocument();
    ASSERT_TRUE(writer.WriteObject(&original, TestData::StaticTypeHash()).IsOk());
    auto data = writer.EndDocument().Unwrap();

    const auto checksumOffset = data.size() - sizeof(std::uint64_t);
    data.insert(data.begin() + static_cast<std::ptrdiff_t>(checksumOffset), std::byte{0xAB});
    WriteU64LE(data, data.size() - sizeof(std::uint64_t), ComputeChecksum(data));

    serial::BinaryReader reader(typeRegistry);
    ASSERT_TRUE(reader.BeginDocument(data).IsOk());
    ASSERT_TRUE(reader.ValidateChecksum().IsOk());

    TestData restored;
    ASSERT_TRUE(reader.ReadObject(&restored, TestData::StaticTypeHash()).IsOk());
    ASSERT_TRUE(!reader.HasReadAllObjects());
}

TEST(BinaryReader, CallbackSetterRoundTripUsesAccessors) {
    core::TypeRegistry typeRegistry;
    ASSERT_TRUE(typeRegistry.RegisterComponent(MakeCallbackAccessDesc()).IsOk());

    CallbackAccessData original;
    original.value = 21;
    original.text = "callback text";

    serial::BinaryWriter writer(typeRegistry);
    writer.BeginDocument();
    ASSERT_TRUE(writer.WriteObject(&original, kCallbackAccessTypeHash).IsOk());
    auto data = writer.EndDocument().Unwrap();

    serial::BinaryReader reader(typeRegistry);
    ASSERT_TRUE(reader.BeginDocument(data).IsOk());

    CallbackAccessData restored;
    ASSERT_TRUE(reader.ReadObject(&restored, kCallbackAccessTypeHash).IsOk());

    EXPECT_EQ(restored.value, 21);
    EXPECT_EQ(restored.valueSetterCount, 1);
    EXPECT_EQ(restored.cachedDouble, 42);
    EXPECT_EQ(restored.text, "callback text");
    EXPECT_EQ(restored.textSetterCount, 1);
    EXPECT_EQ(restored.cachedTextLength, restored.text.size());
}

TEST(BinaryReader, CallbackSetterFailureLeavesTargetPartiallyAppliedAndCursorUnadvanced) {
    core::TypeRegistry typeRegistry;
    ASSERT_TRUE(typeRegistry.RegisterComponent(MakeFailingCallbackAccessDesc()).IsOk());

    CallbackAccessData original;
    original.value = 21;
    original.text = "setter failure";

    serial::BinaryWriter writer(typeRegistry);
    writer.BeginDocument();
    ASSERT_TRUE(writer.WriteObject(&original, kFailingCallbackAccessTypeHash).IsOk());
    auto data = writer.EndDocument().Unwrap();

    serial::BinaryReader reader(typeRegistry);
    ASSERT_TRUE(reader.BeginDocument(data).IsOk());

    CallbackAccessData restored;
    restored.value = -1;
    restored.cachedDouble = -2;
    restored.text = "unchanged";
    auto result = reader.ReadObject(&restored, kFailingCallbackAccessTypeHash);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), ErrorCode::InvalidData);
    EXPECT_EQ(restored.value, 21);
    EXPECT_EQ(restored.valueSetterCount, 1);
    EXPECT_EQ(restored.cachedDouble, 42);
    EXPECT_EQ(restored.text, "unchanged");
    EXPECT_EQ(restored.textSetterCount, 0);
    EXPECT_EQ(restored.cachedTextLength, 0U);
    EXPECT_FALSE(reader.HasReadAllObjects());
}

TEST(BinaryReader, StringLengthCannotReadPastObjectPayload) {
    core::TypeRegistry typeRegistry;
    ASSERT_TRUE(typeRegistry.RegisterComponent(MakeIntAndStringDesc()).IsOk());

    IntAndStringData original{.prefix = 99, .text = "payload-overrun"};
    serial::BinaryWriter writer(typeRegistry);
    writer.BeginDocument();
    ASSERT_TRUE(writer.WriteObject(&original, kIntAndStringTypeHash).IsOk());
    auto data = writer.EndDocument().Unwrap();

    WriteU32LE(data, FindFirstObjectDataSizeOffset(data),
               sizeof(std::int32_t) + sizeof(std::uint32_t));
    WriteU64LE(data, data.size() - sizeof(std::uint64_t), ComputeChecksum(data));

    serial::BinaryReader reader(typeRegistry);
    ASSERT_TRUE(reader.BeginDocument(data).IsOk());
    ASSERT_TRUE(reader.ValidateChecksum().IsOk());

    IntAndStringData restored{.prefix = -1, .text = "unchanged"};
    auto result = reader.ReadObject(&restored, kIntAndStringTypeHash);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), ErrorCode::InvalidData);
    EXPECT_EQ(restored.prefix, -1);
    EXPECT_EQ(restored.text, "unchanged");
}
