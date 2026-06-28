#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>

namespace duct::core {

inline constexpr std::uint64_t kFnv1a64OffsetBasis = 14695981039346656037ULL;
inline constexpr std::uint64_t kFnv1a64Prime = 1099511628211ULL;

[[nodiscard]] inline constexpr auto Fnv1a64Init() noexcept -> std::uint64_t {
    return kFnv1a64OffsetBasis;
}

[[nodiscard]] inline constexpr auto Fnv1a64AppendByte(std::uint64_t hash,
                                                      std::uint8_t value) noexcept
    -> std::uint64_t {
    hash ^= value;
    hash *= kFnv1a64Prime;
    return hash;
}

[[nodiscard]] inline constexpr auto Fnv1a64AppendU64LE(std::uint64_t hash,
                                                       std::uint64_t value) noexcept
    -> std::uint64_t {
    for (std::uint32_t shift = 0; shift < 64U; shift += 8U) {
        hash = Fnv1a64AppendByte(hash, static_cast<std::uint8_t>((value >> shift) & 0xFFU));
    }
    return hash;
}

[[nodiscard]] inline constexpr auto Fnv1a64AppendStringBytes(std::uint64_t hash,
                                                             std::string_view value) noexcept
    -> std::uint64_t {
    for (const char c : value) {
        hash = Fnv1a64AppendByte(hash, static_cast<std::uint8_t>(static_cast<unsigned char>(c)));
    }
    return hash;
}

[[nodiscard]] inline constexpr auto Fnv1a64AppendLengthPrefixedString(
    std::uint64_t hash, std::string_view value) noexcept -> std::uint64_t {
    hash = Fnv1a64AppendStringBytes(hash, value);
    return Fnv1a64AppendU64LE(hash, static_cast<std::uint64_t>(value.size()));
}

[[nodiscard]] inline constexpr auto Fnv1a64HashStringBytes(std::string_view value) noexcept
    -> std::uint64_t {
    return Fnv1a64AppendStringBytes(Fnv1a64Init(), value);
}

[[nodiscard]] inline auto Fnv1a64AppendBytes(std::uint64_t hash,
                                             std::span<const std::byte> bytes) noexcept
    -> std::uint64_t {
    for (const std::byte byte : bytes) {
        hash = Fnv1a64AppendByte(hash, static_cast<std::uint8_t>(byte));
    }
    return hash;
}

[[nodiscard]] inline auto Fnv1a64HashBytes(std::span<const std::byte> bytes) noexcept
    -> std::uint64_t {
    return Fnv1a64AppendBytes(Fnv1a64Init(), bytes);
}

} // namespace duct::core
