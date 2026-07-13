#include "engine/networking/packet_reader.h"
#include "engine/networking/packet_writer.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <gtest/gtest.h>
#include <vector>

namespace {

using duct::networking::PacketReader;
using duct::networking::PacketWriter;

// Helper: build a byte span from an initializer list of integer literals.
[[nodiscard]] auto MakeBytes(std::initializer_list<int> values) -> std::vector<std::byte> {
    std::vector<std::byte> bytes;
    bytes.reserve(values.size());
    for (int v : values) {
        bytes.push_back(static_cast<std::byte>(v));
    }
    return bytes;
}

// ── Golden bytes: pin the wire format byte-for-byte (little-endian). ──────────

TEST(PacketCodec, GoldenU32IsLittleEndian) {
    PacketWriter writer;
    ASSERT_TRUE(writer.WriteU32(0x01020304U).IsOk());

    const auto bytes = writer.Bytes();
    ASSERT_EQ(bytes.size(), 4U);
    EXPECT_EQ(bytes[0], std::byte{0x04});
    EXPECT_EQ(bytes[1], std::byte{0x03});
    EXPECT_EQ(bytes[2], std::byte{0x02});
    EXPECT_EQ(bytes[3], std::byte{0x01});
}

TEST(PacketCodec, GoldenU64IsLittleEndian) {
    PacketWriter writer;
    ASSERT_TRUE(writer.WriteU64(0x0102030405060708ULL).IsOk());

    const auto bytes = writer.Bytes();
    ASSERT_EQ(bytes.size(), 8U);
    EXPECT_EQ(bytes[0], std::byte{0x08});
    EXPECT_EQ(bytes[7], std::byte{0x01});
}

TEST(PacketCodec, GoldenF32BitPattern) {
    PacketWriter writer;
    ASSERT_TRUE(writer.WriteF32(1.0F).IsOk()); // IEEE-754: 0x3F800000

    const auto bytes = writer.Bytes();
    ASSERT_EQ(bytes.size(), 4U);
    EXPECT_EQ(bytes[0], std::byte{0x00});
    EXPECT_EQ(bytes[1], std::byte{0x00});
    EXPECT_EQ(bytes[2], std::byte{0x80});
    EXPECT_EQ(bytes[3], std::byte{0x3F});
}

TEST(PacketCodec, GoldenBlobU32LengthPrefixThenBytes) {
    PacketWriter writer;
    const auto payload = MakeBytes({0xAA, 0xBB, 0xCC});
    ASSERT_TRUE(writer.WriteBlob(payload).IsOk());

    const auto bytes = writer.Bytes();
    ASSERT_EQ(bytes.size(), 4U + 3U);
    // length prefix = 3, little-endian
    EXPECT_EQ(bytes[0], std::byte{0x03});
    EXPECT_EQ(bytes[1], std::byte{0x00});
    EXPECT_EQ(bytes[2], std::byte{0x00});
    EXPECT_EQ(bytes[3], std::byte{0x00});
    EXPECT_EQ(bytes[4], std::byte{0xAA});
    EXPECT_EQ(bytes[6], std::byte{0xCC});
}

// ── Round-trip: write then read recovers every supported type. ───────────────

TEST(PacketCodec, RoundTripMixedTypes) {
    PacketWriter writer;
    ASSERT_TRUE(writer.WriteU8(0xFEU).IsOk());
    ASSERT_TRUE(writer.WriteI16(-1234).IsOk());
    ASSERT_TRUE(writer.WriteU32(0xDEADBEEFU).IsOk());
    ASSERT_TRUE(writer.WriteI64(-9000000000LL).IsOk());
    ASSERT_TRUE(writer.WriteF32(3.5F).IsOk());
    ASSERT_TRUE(writer.WriteF64(-2.25).IsOk());

    PacketReader reader(writer.Bytes());
    EXPECT_EQ(reader.ReadU8().Unwrap(), 0xFEU);
    EXPECT_EQ(reader.ReadI16().Unwrap(), -1234);
    EXPECT_EQ(reader.ReadU32().Unwrap(), 0xDEADBEEFU);
    EXPECT_EQ(reader.ReadI64().Unwrap(), -9000000000LL);
    EXPECT_EQ(reader.ReadF32().Unwrap(), 3.5F);
    EXPECT_EQ(reader.ReadF64().Unwrap(), -2.25);
    EXPECT_TRUE(reader.AtEnd());
}

TEST(PacketCodec, RoundTripBlob) {
    PacketWriter writer;
    const auto payload = MakeBytes({1, 2, 3, 4, 5});
    ASSERT_TRUE(writer.WriteBlob(payload).IsOk());

    PacketReader reader(writer.Bytes());
    auto blob = reader.ReadBlob();
    ASSERT_TRUE(blob.IsOk());
    ASSERT_EQ(blob.Unwrap().size(), 5U);
    EXPECT_EQ(blob.Unwrap()[4], std::byte{5});
}

// ── Malformed input: explicit Err, cursor unchanged, no OOB read. ────────────

TEST(PacketCodec, ReadPastEndReturnsErr) {
    const auto bytes = MakeBytes({0x01, 0x02}); // only 2 bytes
    PacketReader reader(bytes);

    auto value = reader.ReadU32(); // needs 4
    ASSERT_TRUE(value.IsErr());
    EXPECT_EQ(value.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(PacketCodec, FailedReadLeavesCursorUnchanged) {
    // Transactional contract (spec §6.1): a failed read consumes nothing, so a
    // following read that DOES fit still succeeds from the same position.
    const auto bytes = MakeBytes({0xAB, 0xCD}); // 2 bytes
    PacketReader reader(bytes);

    ASSERT_TRUE(reader.ReadU32().IsErr()); // needs 4 → fails
    EXPECT_EQ(reader.BytesConsumed(), 0U); // cursor not advanced

    auto u16 = reader.ReadU16(); // 2 fits
    ASSERT_TRUE(u16.IsOk());
    EXPECT_EQ(u16.Unwrap(), 0xCDABU);
}

TEST(PacketCodec, BlobLengthExceedingRemainingReturnsErrAndRestores) {
    // length prefix = 10 but only 2 payload bytes follow.
    const auto bytes = MakeBytes({0x0A, 0x00, 0x00, 0x00, 0x11, 0x22});
    PacketReader reader(bytes);

    auto blob = reader.ReadBlob();
    ASSERT_TRUE(blob.IsErr());
    EXPECT_EQ(blob.GetError().Code(), duct::ErrorCode::InvalidData);
    EXPECT_EQ(reader.BytesConsumed(), 0U); // prefix consumption rolled back
}

TEST(PacketCodec, TruncatedBlobPrefixReturnsErr) {
    const auto bytes = MakeBytes({0x01, 0x02}); // fewer than 4 prefix bytes
    PacketReader reader(bytes);

    auto blob = reader.ReadBlob();
    ASSERT_TRUE(blob.IsErr());
    EXPECT_EQ(reader.BytesConsumed(), 0U);
}

// ── Fuzz-seed: arbitrary bytes never crash, never OOB; only Ok or Err. ───────

TEST(PacketCodec, FuzzSeedArbitraryBytesNeverCrash) {
    // Drive a small set of seed buffers through a fixed read program. The only
    // acceptable outcomes are Ok or Err; reads must never go out of bounds.
    const std::array<std::vector<std::byte>, 5> seeds = {
        MakeBytes({}),
        MakeBytes({0xFF}),
        MakeBytes({0xFF, 0xFF, 0xFF, 0xFF}),
        MakeBytes({0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF}),
        MakeBytes({0x00, 0x00, 0x00, 0x10, 0x01}), // blob prefix=16, 1 byte follows
    };

    for (const auto& seed : seeds) {
        PacketReader reader(seed);
        // A representative read program over untrusted input.
        (void)reader.ReadU8();
        (void)reader.ReadU32();
        (void)reader.ReadBlob();
        (void)reader.ReadF64();
        // Invariant: cursor never exceeds the buffer.
        EXPECT_LE(reader.BytesConsumed(), seed.size());
    }
}

// ── Overflow: writing past kMaxPacketBytes fails, buffer unchanged. ──────────

TEST(PacketCodec, WriteBeyondMaxPacketBytesReturnsErr) {
    PacketWriter writer;
    const std::vector<std::byte> chunk(duct::networking::kMaxPacketBytes, std::byte{0});
    ASSERT_TRUE(writer.WriteBytes(chunk).IsOk()); // exactly at the limit
    EXPECT_EQ(writer.Size(), duct::networking::kMaxPacketBytes);

    auto overflow = writer.WriteU8(0); // one byte past
    ASSERT_TRUE(overflow.IsErr());
    EXPECT_EQ(overflow.GetError().Code(), duct::ErrorCode::InvalidData);
    EXPECT_EQ(writer.Size(), duct::networking::kMaxPacketBytes); // unchanged
}

TEST(PacketCodec, OversizedBlobFailsAtomically) {
    PacketWriter writer;
    ASSERT_TRUE(writer.WriteU8(0x7FU).IsOk());
    const std::vector<std::byte> big(duct::networking::kMaxPacketBytes, std::byte{0});

    auto blob = writer.WriteBlob(big); // prefix + payload exceeds limit
    ASSERT_TRUE(blob.IsErr());
    EXPECT_EQ(writer.Size(), 1U); // no dangling length prefix written
}

TEST(PacketCodec, HugeSpanSizeDoesNotOverflowCapacityCheck) {
    // Regression: CheckCapacity must not compute buffer_.size() + additional and
    // let a near-SIZE_MAX span wrap back under kMaxPacketBytes. Construct a span
    // whose .size() is enormous (without allocating) and confirm the write is
    // rejected and the buffer is unchanged.
    PacketWriter writer;
    ASSERT_TRUE(writer.WriteU8(0xABU).IsOk());
    ASSERT_EQ(writer.Size(), 1U);

    // A span describing a huge byte count. Never dereferenced — WriteBytes must
    // reject on the size check before touching memory.
    const auto* dummy = reinterpret_cast<const std::byte*>(alignof(std::max_align_t));
    std::span<const std::byte> huge(dummy, static_cast<std::size_t>(-1) - 8U);

    auto result = writer.WriteBytes(huge);
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
    EXPECT_EQ(writer.Size(), 1U); // unchanged — no overflow bypass, no copy
}

} // namespace
