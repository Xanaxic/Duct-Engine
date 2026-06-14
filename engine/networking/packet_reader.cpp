#include "engine/networking/packet_reader.h"

#include <bit>
#include <type_traits>

namespace duct::networking {

PacketReader::PacketReader(std::span<const std::byte> bytes) noexcept : bytes_(bytes) {}

template <typename Unsigned> auto PacketReader::ReadLittleEndian() -> Result<Unsigned> {
    static_assert(std::is_unsigned_v<Unsigned>, "ReadLittleEndian requires an unsigned type");
    if (Remaining() < sizeof(Unsigned)) {
        // Transactional: cursor unchanged on failure.
        return Result<Unsigned>::Err(ErrorCode::InvalidData,
                                     "PacketReader: not enough bytes remaining");
    }
    Unsigned value = 0;
    for (std::size_t i = 0; i < sizeof(Unsigned); ++i) {
        value |= static_cast<Unsigned>(static_cast<Unsigned>(bytes_[cursor_ + i]) << (8 * i));
    }
    cursor_ += sizeof(Unsigned);
    return Result<Unsigned>::Ok(value);
}

auto PacketReader::ReadU8() -> Result<std::uint8_t> { return ReadLittleEndian<std::uint8_t>(); }
auto PacketReader::ReadU16() -> Result<std::uint16_t> { return ReadLittleEndian<std::uint16_t>(); }
auto PacketReader::ReadU32() -> Result<std::uint32_t> { return ReadLittleEndian<std::uint32_t>(); }
auto PacketReader::ReadU64() -> Result<std::uint64_t> { return ReadLittleEndian<std::uint64_t>(); }

auto PacketReader::ReadI8() -> Result<std::int8_t> {
    auto raw = ReadLittleEndian<std::uint8_t>();
    if (raw.IsErr()) {
        return Result<std::int8_t>::Err(raw.GetError(), std::string(raw.GetMessage()));
    }
    return Result<std::int8_t>::Ok(static_cast<std::int8_t>(raw.Unwrap()));
}

auto PacketReader::ReadI16() -> Result<std::int16_t> {
    auto raw = ReadLittleEndian<std::uint16_t>();
    if (raw.IsErr()) {
        return Result<std::int16_t>::Err(raw.GetError(), std::string(raw.GetMessage()));
    }
    return Result<std::int16_t>::Ok(static_cast<std::int16_t>(raw.Unwrap()));
}

auto PacketReader::ReadI32() -> Result<std::int32_t> {
    auto raw = ReadLittleEndian<std::uint32_t>();
    if (raw.IsErr()) {
        return Result<std::int32_t>::Err(raw.GetError(), std::string(raw.GetMessage()));
    }
    return Result<std::int32_t>::Ok(static_cast<std::int32_t>(raw.Unwrap()));
}

auto PacketReader::ReadI64() -> Result<std::int64_t> {
    auto raw = ReadLittleEndian<std::uint64_t>();
    if (raw.IsErr()) {
        return Result<std::int64_t>::Err(raw.GetError(), std::string(raw.GetMessage()));
    }
    return Result<std::int64_t>::Ok(static_cast<std::int64_t>(raw.Unwrap()));
}

auto PacketReader::ReadF32() -> Result<float> {
    auto raw = ReadLittleEndian<std::uint32_t>();
    if (raw.IsErr()) {
        return Result<float>::Err(raw.GetError(), std::string(raw.GetMessage()));
    }
    return Result<float>::Ok(std::bit_cast<float>(raw.Unwrap()));
}

auto PacketReader::ReadF64() -> Result<double> {
    auto raw = ReadLittleEndian<std::uint64_t>();
    if (raw.IsErr()) {
        return Result<double>::Err(raw.GetError(), std::string(raw.GetMessage()));
    }
    return Result<double>::Ok(std::bit_cast<double>(raw.Unwrap()));
}

auto PacketReader::ReadBytes(std::size_t count) -> Result<std::span<const std::byte>> {
    if (Remaining() < count) {
        return Result<std::span<const std::byte>>::Err(
            ErrorCode::InvalidData, "PacketReader: not enough bytes remaining for ReadBytes");
    }
    auto view = bytes_.subspan(cursor_, count);
    cursor_ += count;
    return Result<std::span<const std::byte>>::Ok(view);
}

auto PacketReader::ReadBlob() -> Result<std::span<const std::byte>> {
    // Snapshot the cursor: the length prefix and payload must be consumed
    // together or not at all, so a valid prefix followed by a short payload
    // leaves the reader exactly where it started.
    const std::size_t start = cursor_;
    auto length = ReadU32();
    if (length.IsErr()) {
        return Result<std::span<const std::byte>>::Err(length.GetError(),
                                                       std::string(length.GetMessage()));
    }
    if (Remaining() < length.Unwrap()) {
        cursor_ = start; // restore: blob length exceeds remaining bytes
        return Result<std::span<const std::byte>>::Err(
            ErrorCode::InvalidData, "PacketReader: blob length exceeds bytes remaining");
    }
    auto view = bytes_.subspan(cursor_, length.Unwrap());
    cursor_ += length.Unwrap();
    return Result<std::span<const std::byte>>::Ok(view);
}

auto PacketReader::Remaining() const noexcept -> std::size_t { return bytes_.size() - cursor_; }

auto PacketReader::BytesConsumed() const noexcept -> std::size_t { return cursor_; }

auto PacketReader::AtEnd() const noexcept -> bool { return cursor_ >= bytes_.size(); }

} // namespace duct::networking
