// Tests for A2: CRC-32 checksum integrity and binary format version enforcement.
//
// Covers:
//   (a) Flipping one byte in the payload causes ValidateChecksum() to return an error.
//   (b) A file with version != kBinaryFormatVersion returns ErrorCode::SchemaVersionMismatch
//       from BeginDocument(), not a vague checksum error.

#include "engine/serialization/binary_reader.h"
#include "engine/serialization/binary_writer.h"
#include "engine/serialization/reflection_macros.h"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <gtest/gtest.h>
#include <vector>

using namespace duct;

// ── Minimal test component ──

struct ChecksumTestData {
    std::int32_t value = 0;
    DUCT_REFLECT()
};

DUCT_REFLECT_BEGIN_STABLE(ChecksumTestData, "duct::test::CsumTestData")
DUCT_PROPERTY(value, "Value")
DUCT_REFLECT_END()

namespace {

// Build a valid v2 blob for one ChecksumTestData object.
auto MakeValidBlob(core::TypeRegistry& reg) -> std::vector<std::byte> {
    serial::ReflectionRegistry refReg(reg);
    EXPECT_TRUE(ChecksumTestData::RegisterReflection(refReg).IsOk());

    ChecksumTestData obj;
    obj.value = 0x12345678;

    serial::BinaryWriter writer(reg);
    writer.BeginDocument();
    EXPECT_TRUE(writer.WriteObject(&obj, ChecksumTestData::StaticTypeHash()).IsOk());
    auto blob = writer.EndDocument().Unwrap();
    EXPECT_TRUE(!blob.empty());
    return blob;
}

} // namespace

// Test A2-a: Flipping one byte in the payload must cause CRC validation to fail.
TEST(ChecksumAndVersion, CrcRejectsBitFlip) {
    core::TypeRegistry reg;
    auto blob = MakeValidBlob(reg);

    // Sanity: unmodified blob passes.
    {
        serial::BinaryReader reader(reg);
        ASSERT_TRUE(reader.BeginDocument(blob).IsOk());
        ASSERT_TRUE(reader.ValidateChecksum().IsOk());
    }

    // Flip one byte in the middle of the payload (well past the header).
    const std::size_t flipOffset = sizeof(serial::BinaryHeader) + 4;
    ASSERT_TRUE(flipOffset < blob.size() - 8); // must be inside payload, not footer
    blob[flipOffset] ^= std::byte{0x01};

    serial::BinaryReader reader(reg);
    ASSERT_TRUE(reader.BeginDocument(blob).IsOk()); // header is still valid
    auto res = reader.ValidateChecksum();
    ASSERT_TRUE(res.IsErr());
    ASSERT_TRUE(res.GetError().Code() == ErrorCode::InvalidData);
}

// Test A2-b: A file with version field != kBinaryFormatVersion must return
// SchemaVersionMismatch from BeginDocument(), not fall through to CRC validation.
TEST(ChecksumAndVersion, VersionMismatchReturnsSchemaError) {
    core::TypeRegistry reg;
    auto blob = MakeValidBlob(reg);

    // Overwrite the version field (bytes 4-7 in the header, little-endian).
    const std::uint32_t oldVersion = 1; // v1 used additive checksum
    blob[4] = static_cast<std::byte>(oldVersion & 0xFF);
    blob[5] = static_cast<std::byte>((oldVersion >> 8) & 0xFF);
    blob[6] = static_cast<std::byte>((oldVersion >> 16) & 0xFF);
    blob[7] = static_cast<std::byte>((oldVersion >> 24) & 0xFF);

    serial::BinaryReader reader(reg);
    auto res = reader.BeginDocument(blob);
    ASSERT_TRUE(res.IsErr());
    ASSERT_TRUE(res.GetError().Code() == ErrorCode::SchemaVersionMismatch);
}

// Test A2-c: A file with a future version also returns SchemaVersionMismatch.
TEST(ChecksumAndVersion, FutureVersionReturnsSchemaError) {
    core::TypeRegistry reg;
    auto blob = MakeValidBlob(reg);

    const std::uint32_t futureVersion = serial::kBinaryFormatVersion + 1;
    blob[4] = static_cast<std::byte>(futureVersion & 0xFF);
    blob[5] = static_cast<std::byte>((futureVersion >> 8) & 0xFF);
    blob[6] = static_cast<std::byte>((futureVersion >> 16) & 0xFF);
    blob[7] = static_cast<std::byte>((futureVersion >> 24) & 0xFF);

    serial::BinaryReader reader(reg);
    auto res = reader.BeginDocument(blob);
    ASSERT_TRUE(res.IsErr());
    ASSERT_TRUE(res.GetError().Code() == ErrorCode::SchemaVersionMismatch);
}
