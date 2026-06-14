#pragma once

#include "engine/core/error/result.h"

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace duct::networking {

// Maximum size of a single wire packet, in bytes. A fixed protocol-level
// constant chosen near a conservative UDP MTU so a packet never relies on IP
// fragmentation. Writing past it fails explicitly. See batch-N0 spec §6.1.
inline constexpr std::size_t kMaxPacketBytes = 1400;

// PacketWriter encodes primitive values into a little-endian wire byte buffer.
//
// This is an INDEPENDENT wire codec — it deliberately does NOT reuse the
// persistent BinaryWriter, because wire-protocol and on-disk formats evolve
// under different constraints (a wire format is negotiated per protocol version
// and may break wholesale; a persisted format must stay migratable). Mixing them
// would let one side's compatibility rules contaminate the other.
//
// Encoding rules (frozen — golden-byte tests pin these):
//   - all multi-byte integers are little-endian, written by explicit byte split
//     (never memcpy of the host representation);
//   - floats are encoded via std::bit_cast to the same-width unsigned integer,
//     then little-endian (no assumptions about host float byte order);
//   - WriteBlob writes a 4-byte little-endian uint32 length prefix, then bytes;
//   - any write that would exceed kMaxPacketBytes fails with InvalidData and
//     leaves the buffer unchanged (no silent growth, no partial write).
class PacketWriter {
  public:
    auto WriteU8(std::uint8_t value) -> Result<void>;
    auto WriteU16(std::uint16_t value) -> Result<void>;
    auto WriteU32(std::uint32_t value) -> Result<void>;
    auto WriteU64(std::uint64_t value) -> Result<void>;

    auto WriteI8(std::int8_t value) -> Result<void>;
    auto WriteI16(std::int16_t value) -> Result<void>;
    auto WriteI32(std::int32_t value) -> Result<void>;
    auto WriteI64(std::int64_t value) -> Result<void>;

    auto WriteF32(float value) -> Result<void>;
    auto WriteF64(double value) -> Result<void>;

    /// Append raw bytes with no length prefix (fixed-length field; the reader
    /// must know the count out of band).
    auto WriteBytes(std::span<const std::byte> bytes) -> Result<void>;

    /// Append a 4-byte little-endian length prefix followed by the bytes.
    auto WriteBlob(std::span<const std::byte> bytes) -> Result<void>;

    /// The encoded bytes accumulated so far.
    [[nodiscard]] auto Bytes() const noexcept -> std::span<const std::byte>;
    [[nodiscard]] auto Size() const noexcept -> std::size_t;

    void Clear() noexcept;

  private:
    /// Append `additional` bytes worth of capacity check; Err (InvalidData) and
    /// no mutation if it would exceed kMaxPacketBytes.
    [[nodiscard]] auto CheckCapacity(std::size_t additional) const -> Result<void>;

    template <typename Unsigned> auto WriteLittleEndian(Unsigned value) -> Result<void>;

    std::vector<std::byte> buffer_;
};

} // namespace duct::networking
