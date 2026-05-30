#include "engine/core/hash/crc32.h"
#include "engine/core/math/quat.h"
#include "engine/serialization/binary_reader.h"
#include "engine/serialization/binary_writer.h"
#include "engine/serialization/reflection_macros.h"

#include <cassert>
#include <cstddef>
#include <cstdint>
#include <cstring>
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

DUCT_REFLECT_BEGIN(TestData)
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
    math::Quat rotation{};
    float scalar = 0.0f;

    DUCT_REFLECT()
};

DUCT_REFLECT_BEGIN(QuatData)
DUCT_PROPERTY(rotation, "Rotation")
DUCT_PROPERTY(scalar, "Scalar")
DUCT_REFLECT_END()

namespace {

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

} // namespace

// Test 1: Round-trip — write then read
static void TestRoundTrip() {
    core::TypeRegistry typeRegistry;
    serial::ReflectionRegistry refReg(typeRegistry);
    assert(TestData::RegisterReflection(refReg).IsOk());

    TestData original;
    original.id = 123;
    original.value = 45.67f;
    original.name = "HelloWorld";

    serial::BinaryWriter writer(typeRegistry);
    writer.BeginDocument();
    assert(writer.WriteObject(&original, TestData::StaticTypeHash()).IsOk());
    auto data = writer.EndDocument();

    serial::BinaryReader reader(typeRegistry);
    assert(reader.BeginDocument(data).IsOk());
    assert(reader.GetObjectCount() == 1);

    TestData restored;
    auto readRes = reader.ReadObject(&restored, TestData::StaticTypeHash());
    assert(readRes.IsOk());
    assert(reader.HasReadAllObjects());

    assert(restored.id == original.id);
    assert(restored.value == original.value);
    assert(restored.name == original.name);
}

// Test 2: Checksum validation passes for valid data
static void TestChecksumValid() {
    core::TypeRegistry typeRegistry;
    serial::ReflectionRegistry refReg(typeRegistry);
    assert(TestData::RegisterReflection(refReg).IsOk());

    TestData obj{42, 3.14f, "test"};
    serial::BinaryWriter writer(typeRegistry);
    writer.BeginDocument();
    assert(writer.WriteObject(&obj, TestData::StaticTypeHash()).IsOk());
    auto data = writer.EndDocument();

    serial::BinaryReader reader(typeRegistry);
    assert(reader.BeginDocument(data).IsOk());
    assert(reader.ValidateChecksum().IsOk());
}

// Test 3: magic mismatch returns error
static void TestMagicMismatch() {
    core::TypeRegistry typeRegistry;
    serial::ReflectionRegistry refReg(typeRegistry);
    assert(TestData::RegisterReflection(refReg).IsOk());

    TestData obj{};
    serial::BinaryWriter writer(typeRegistry);
    writer.BeginDocument();
    assert(writer.WriteObject(&obj, TestData::StaticTypeHash()).IsOk());
    auto data = writer.EndDocument();

    // Corrupt magic
    data[0] = std::byte{0xFF};

    serial::BinaryReader reader(typeRegistry);
    auto res = reader.BeginDocument(data);
    assert(res.IsErr());
    assert(res.GetError() == ErrorCode::InvalidData);
}

// Test 4: typeHash not registered returns error
static void TestTypeHashNotRegistered() {
    core::TypeRegistry typeRegistry;
    serial::ReflectionRegistry refReg(typeRegistry);
    assert(TestData::RegisterReflection(refReg).IsOk());

    TestData obj{};
    serial::BinaryWriter writer(typeRegistry);
    writer.BeginDocument();
    assert(writer.WriteObject(&obj, TestData::StaticTypeHash()).IsOk());
    auto data = writer.EndDocument();

    // Create a fresh TypeRegistry without registering TestData
    core::TypeRegistry emptyRegistry;
    serial::BinaryReader reader(emptyRegistry);
    assert(reader.BeginDocument(data).IsOk());

    TestData restored;
    auto res = reader.ReadObject(&restored, TestData::StaticTypeHash());
    assert(res.IsErr());
    assert(res.GetError() == ErrorCode::ComponentTypeNotFound);
}

// Test 5: Empty data returns error
static void TestEmptyData() {
    core::TypeRegistry typeRegistry;
    serial::BinaryReader reader(typeRegistry);
    std::vector<std::byte> empty;
    auto res = reader.BeginDocument(empty);
    assert(res.IsErr());
}

// Test 6: Multiple objects round-trip
static void TestMultipleObjects() {
    core::TypeRegistry typeRegistry;
    serial::ReflectionRegistry refReg(typeRegistry);
    assert(TestData::RegisterReflection(refReg).IsOk());

    serial::BinaryWriter writer(typeRegistry);
    writer.BeginDocument();

    TestData obj1{1, 1.0f, "First"};
    TestData obj2{2, 2.0f, "Second"};
    TestData obj3{3, 3.0f, "Third"};

    assert(writer.WriteObject(&obj1, TestData::StaticTypeHash()).IsOk());
    assert(writer.WriteObject(&obj2, TestData::StaticTypeHash()).IsOk());
    assert(writer.WriteObject(&obj3, TestData::StaticTypeHash()).IsOk());
    auto data = writer.EndDocument();

    serial::BinaryReader reader(typeRegistry);
    assert(reader.BeginDocument(data).IsOk());
    assert(reader.GetObjectCount() == 3);

    TestData r1, r2, r3;
    assert(reader.ReadObject(&r1, TestData::StaticTypeHash()).IsOk());
    assert(reader.ReadObject(&r2, TestData::StaticTypeHash()).IsOk());
    assert(reader.ReadObject(&r3, TestData::StaticTypeHash()).IsOk());

    assert(r1.id == 1 && r1.name == "First");
    assert(r2.id == 2 && r2.name == "Second");
    assert(r3.id == 3 && r3.name == "Third");
}

// Test 7: huge typeCount returns error before allocating type table
static void TestHugeTypeCountRejected() {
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
    assert(res.IsErr());
    assert(res.GetError() == ErrorCode::InvalidData);
}

// Test 8: Transient properties are not serialized and keep caller defaults
static void TestTransientPropertySkipped() {
    constexpr std::uint64_t kTransientTypeHash = 0x544553545452414EULL;

    core::TypeRegistry typeRegistry;
    core::ComponentTypeDesc desc;
    desc.typeHash = kTransientTypeHash;
    desc.typeName = "TransientData";
    desc.size = sizeof(TransientData);
    desc.alignment = alignof(TransientData);
    desc.properties.push_back({
        .name = "persisted",
        .offset = offsetof(TransientData, persisted),
        .size = sizeof(std::int32_t),
        .type = core::PropertyType::Int32,
        .hints = core::PropertyHints::None,
        .version = 1,
    });
    desc.properties.push_back({
        .name = "runtimeOnly",
        .offset = offsetof(TransientData, runtimeOnly),
        .size = sizeof(std::int32_t),
        .type = core::PropertyType::Int32,
        .hints = core::PropertyHints::Transient,
        .version = 1,
    });
    assert(typeRegistry.RegisterComponent(desc).IsOk());

    TransientData original{.persisted = 42, .runtimeOnly = 777};
    serial::BinaryWriter writer(typeRegistry);
    writer.BeginDocument();
    assert(writer.WriteObject(&original, kTransientTypeHash).IsOk());
    auto data = writer.EndDocument();

    TransientData restored{.persisted = 0, .runtimeOnly = 1234};
    serial::BinaryReader reader(typeRegistry);
    assert(reader.BeginDocument(data).IsOk());
    assert(reader.ReadObject(&restored, kTransientTypeHash).IsOk());

    assert(restored.persisted == 42);
    assert(restored.runtimeOnly == 1234);
}

// Test 9: Object payload must not be allowed to consume checksum bytes
static void TestObjectPayloadCannotConsumeFooter() {
    constexpr std::uint64_t kFooterBoundaryTypeHash = 0x464F4F5445524244ULL;

    core::TypeRegistry writerRegistry;
    core::ComponentTypeDesc writerDesc;
    writerDesc.typeHash = kFooterBoundaryTypeHash;
    writerDesc.typeName = "FooterBoundaryData";
    writerDesc.size = sizeof(FooterBoundaryData);
    writerDesc.alignment = alignof(FooterBoundaryData);
    writerDesc.properties.push_back({
        .name = "first",
        .offset = offsetof(FooterBoundaryData, first),
        .size = sizeof(std::int32_t),
        .type = core::PropertyType::Int32,
        .hints = core::PropertyHints::None,
        .version = 1,
    });
    assert(writerRegistry.RegisterComponent(writerDesc).IsOk());

    FooterBoundaryData original{.first = 17, .second = 29};
    serial::BinaryWriter writer(writerRegistry);
    writer.BeginDocument();
    assert(writer.WriteObject(&original, kFooterBoundaryTypeHash).IsOk());
    auto data = writer.EndDocument();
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
    });
    assert(readerRegistry.RegisterComponent(readerDesc).IsOk());

    FooterBoundaryData restored;
    serial::BinaryReader reader(readerRegistry);
    assert(reader.BeginDocument(data).IsOk());
    auto res = reader.ReadObject(&restored, kFooterBoundaryTypeHash);
    assert(res.IsErr());
    assert(res.GetError() == ErrorCode::InvalidData);
}

// Test 10: Quat binary round-trip preserves x/y/z/w
static void TestQuatRoundTrip() {
    core::TypeRegistry typeRegistry;
    serial::ReflectionRegistry refReg(typeRegistry);
    assert(QuatData::RegisterReflection(refReg).IsOk());

    QuatData original;
    original.rotation = math::Quat{0.1f, 0.2f, 0.3f, 0.4f};
    original.scalar = 7.5f;

    serial::BinaryWriter writer(typeRegistry);
    writer.BeginDocument();
    assert(writer.WriteObject(&original, QuatData::StaticTypeHash()).IsOk());
    auto data = writer.EndDocument();

    serial::BinaryReader reader(typeRegistry);
    assert(reader.BeginDocument(data).IsOk());
    assert(reader.GetObjectCount() == 1);

    QuatData restored;
    assert(reader.ReadObject(&restored, QuatData::StaticTypeHash()).IsOk());

    assert(restored.rotation.x == original.rotation.x);
    assert(restored.rotation.y == original.rotation.y);
    assert(restored.rotation.z == original.rotation.z);
    assert(restored.rotation.w == original.rotation.w);
    assert(restored.scalar == original.scalar);
}

// Test 11: HasReadAllObjects detects unread payload before checksum
static void TestUnreadPayloadDetected() {
    core::TypeRegistry typeRegistry;
    serial::ReflectionRegistry refReg(typeRegistry);
    assert(TestData::RegisterReflection(refReg).IsOk());

    TestData original{7, 8.0f, "Payload"};
    serial::BinaryWriter writer(typeRegistry);
    writer.BeginDocument();
    assert(writer.WriteObject(&original, TestData::StaticTypeHash()).IsOk());
    auto data = writer.EndDocument();

    const auto checksumOffset = data.size() - sizeof(std::uint64_t);
    data.insert(data.begin() + static_cast<std::ptrdiff_t>(checksumOffset), std::byte{0xAB});
    WriteU64LE(data, data.size() - sizeof(std::uint64_t), ComputeChecksum(data));

    serial::BinaryReader reader(typeRegistry);
    assert(reader.BeginDocument(data).IsOk());
    assert(reader.ValidateChecksum().IsOk());

    TestData restored;
    assert(reader.ReadObject(&restored, TestData::StaticTypeHash()).IsOk());
    assert(!reader.HasReadAllObjects());
}

int main() {
    TestRoundTrip();
    TestChecksumValid();
    TestMagicMismatch();
    TestTypeHashNotRegistered();
    TestEmptyData();
    TestMultipleObjects();
    TestHugeTypeCountRejected();
    TestTransientPropertySkipped();
    TestObjectPayloadCannotConsumeFooter();
    TestQuatRoundTrip();
    TestUnreadPayloadDetected();

    return 0;
}
