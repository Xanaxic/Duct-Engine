#include "engine/networking/packet_writer.h"

#include <bit>
#include <cstring>
#include <type_traits>

namespace duct::networking {

auto PacketWriter::CheckCapacity(std::size_t additional) const -> Result<void> {
    // Overflow-safe: compute headroom by subtraction so a maliciously large
    // `additional` cannot wrap buffer_.size() + additional back under the limit.
    if (additional > kMaxPacketBytes || buffer_.size() > kMaxPacketBytes - additional) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "PacketWriter: write would exceed kMaxPacketBytes",
                                 duct::ErrorSubsystem::Networking);
    }
    return Result<void>::Ok();
}

template <typename Unsigned> auto PacketWriter::WriteLittleEndian(Unsigned value) -> Result<void> {
    static_assert(std::is_unsigned_v<Unsigned>, "WriteLittleEndian requires an unsigned type");
    auto capacity = CheckCapacity(sizeof(Unsigned));
    if (capacity.IsErr()) {
        return capacity;
    }
    for (std::size_t i = 0; i < sizeof(Unsigned); ++i) {
        buffer_.push_back(static_cast<std::byte>((value >> (8 * i)) & 0xFFU));
    }
    return Result<void>::Ok();
}

auto PacketWriter::WriteU8(std::uint8_t value) -> Result<void> {
    return WriteLittleEndian<std::uint8_t>(value);
}

auto PacketWriter::WriteU16(std::uint16_t value) -> Result<void> {
    return WriteLittleEndian<std::uint16_t>(value);
}

auto PacketWriter::WriteU32(std::uint32_t value) -> Result<void> {
    return WriteLittleEndian<std::uint32_t>(value);
}

auto PacketWriter::WriteU64(std::uint64_t value) -> Result<void> {
    return WriteLittleEndian<std::uint64_t>(value);
}

auto PacketWriter::WriteI8(std::int8_t value) -> Result<void> {
    return WriteLittleEndian<std::uint8_t>(static_cast<std::uint8_t>(value));
}

auto PacketWriter::WriteI16(std::int16_t value) -> Result<void> {
    return WriteLittleEndian<std::uint16_t>(static_cast<std::uint16_t>(value));
}

auto PacketWriter::WriteI32(std::int32_t value) -> Result<void> {
    return WriteLittleEndian<std::uint32_t>(static_cast<std::uint32_t>(value));
}

auto PacketWriter::WriteI64(std::int64_t value) -> Result<void> {
    return WriteLittleEndian<std::uint64_t>(static_cast<std::uint64_t>(value));
}

auto PacketWriter::WriteF32(float value) -> Result<void> {
    return WriteLittleEndian<std::uint32_t>(std::bit_cast<std::uint32_t>(value));
}

auto PacketWriter::WriteF64(double value) -> Result<void> {
    return WriteLittleEndian<std::uint64_t>(std::bit_cast<std::uint64_t>(value));
}

auto PacketWriter::WriteBytes(std::span<const std::byte> bytes) -> Result<void> {
    auto capacity = CheckCapacity(bytes.size());
    if (capacity.IsErr()) {
        return capacity;
    }
    buffer_.insert(buffer_.end(), bytes.begin(), bytes.end());
    return Result<void>::Ok();
}

auto PacketWriter::WriteBlob(std::span<const std::byte> bytes) -> Result<void> {
    if (bytes.size() > 0xFFFFFFFFULL) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "PacketWriter: blob exceeds u32 length prefix range",
                                 duct::ErrorSubsystem::Networking);
    }
    // Reserve both prefix and payload before mutating, so an oversized blob fails
    // atomically (no dangling length prefix in the buffer).
    auto capacity = CheckCapacity(sizeof(std::uint32_t) + bytes.size());
    if (capacity.IsErr()) {
        return capacity;
    }
    auto prefix = WriteU32(static_cast<std::uint32_t>(bytes.size()));
    if (prefix.IsErr()) {
        return prefix;
    }
    return WriteBytes(bytes);
}

auto PacketWriter::Bytes() const noexcept -> std::span<const std::byte> {
    return std::span<const std::byte>(buffer_.data(), buffer_.size());
}

auto PacketWriter::Size() const noexcept -> std::size_t {
    return buffer_.size();
}

void PacketWriter::Clear() noexcept {
    buffer_.clear();
}

} // namespace duct::networking
