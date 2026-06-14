#pragma once

#include "engine/core/error/result.h"

#include <cstddef>
#include <cstdint>
#include <span>

namespace duct::networking {

// PacketReader decodes primitive values from a little-endian wire byte buffer
// produced by PacketWriter. It does not own the bytes — the caller must keep the
// underlying buffer alive for the reader's lifetime.
//
// TRANSACTIONAL READS (fuzz-safety contract, spec §6.1): every read first
// bounds-checks. If there are not enough bytes remaining, the read returns
// Err(InvalidData) AND leaves the cursor unchanged — never an out-of-bounds
// read, never a silent truncation or zero-fill. A reader fed arbitrary or
// malformed bytes therefore only ever returns Ok or Err, never crashes.
class PacketReader {
  public:
    explicit PacketReader(std::span<const std::byte> bytes) noexcept;

    auto ReadU8() -> Result<std::uint8_t>;
    auto ReadU16() -> Result<std::uint16_t>;
    auto ReadU32() -> Result<std::uint32_t>;
    auto ReadU64() -> Result<std::uint64_t>;

    auto ReadI8() -> Result<std::int8_t>;
    auto ReadI16() -> Result<std::int16_t>;
    auto ReadI32() -> Result<std::int32_t>;
    auto ReadI64() -> Result<std::int64_t>;

    auto ReadF32() -> Result<float>;
    auto ReadF64() -> Result<double>;

    /// Read exactly `count` raw bytes (no length prefix). Err and cursor
    /// unchanged if fewer than `count` remain. The returned span views the
    /// reader's underlying buffer.
    auto ReadBytes(std::size_t count) -> Result<std::span<const std::byte>>;

    /// Read a 4-byte little-endian length prefix, then that many bytes. Err and
    /// cursor unchanged if the prefix is missing or exceeds the bytes remaining.
    auto ReadBlob() -> Result<std::span<const std::byte>>;

    [[nodiscard]] auto Remaining() const noexcept -> std::size_t;
    [[nodiscard]] auto BytesConsumed() const noexcept -> std::size_t;
    [[nodiscard]] auto AtEnd() const noexcept -> bool;

  private:
    template <typename Unsigned> auto ReadLittleEndian() -> Result<Unsigned>;

    std::span<const std::byte> bytes_;
    std::size_t cursor_ = 0;
};

} // namespace duct::networking
