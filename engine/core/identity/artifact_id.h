#pragma once

#include "engine/core/identity/asset_id.h"
#include "engine/core/identity/typed_guid.h"

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <utility>

namespace duct::core {

struct ArtifactIdTag;
using ArtifactId = TypedGuid<ArtifactIdTag>;
using ArtifactIdHash = TypedGuidHash<ArtifactIdTag>;

struct ArtifactIdentityInput {
    AssetId assetId{};
    std::uint64_t contentHash = 0;
    std::string_view importerProfile{};
    std::string_view subassetKey{};
    std::string_view platform{};
    std::string_view format{};
};

namespace detail {

inline constexpr std::uint64_t kFnv64Offset = 14695981039346656037ULL;
inline constexpr std::uint64_t kFnv64Prime = 1099511628211ULL;

[[nodiscard]] constexpr auto Fnva64Update(std::uint64_t hash, std::byte byte) noexcept
    -> std::uint64_t {
    hash ^= static_cast<std::uint64_t>(static_cast<unsigned char>(byte));
    hash *= kFnv64Prime;
    return hash;
}

[[nodiscard]] constexpr auto Fnva64UpdateUint64(std::uint64_t hash, std::uint64_t value) noexcept
    -> std::uint64_t {
    for (int shift = 56; shift >= 0; shift -= 8) {
        hash = Fnva64Update(hash, static_cast<std::byte>((value >> shift) & 0xFFULL));
    }
    return hash;
}

[[nodiscard]] constexpr auto Fnva64UpdateString(std::uint64_t hash,
                                                std::string_view value) noexcept
    -> std::uint64_t {
    hash = Fnva64UpdateUint64(hash, static_cast<std::uint64_t>(value.size()));
    for (char c : value) {
        hash = Fnva64Update(hash, static_cast<std::byte>(static_cast<unsigned char>(c)));
    }
    return hash;
}

} // namespace detail

[[nodiscard]] inline constexpr auto ComputeArtifactContentHash(
    std::span<const std::byte> bytes) noexcept -> std::uint64_t {
    std::uint64_t hash = detail::kFnv64Offset;
    for (std::byte byte : bytes) {
        hash = detail::Fnva64Update(hash, byte);
    }
    return hash;
}

[[nodiscard]] inline constexpr auto DeriveArtifactId(const ArtifactIdentityInput& input) noexcept
    -> ArtifactId {
    std::uint64_t hi = detail::Fnva64UpdateString(detail::kFnv64Offset, "duct.artifact.v1.hi");
    hi = detail::Fnva64UpdateUint64(hi, input.assetId.hi);
    hi = detail::Fnva64UpdateUint64(hi, input.assetId.lo);
    hi = detail::Fnva64UpdateUint64(hi, input.contentHash);
    hi = detail::Fnva64UpdateString(hi, input.importerProfile);
    hi = detail::Fnva64UpdateString(hi, input.subassetKey);
    hi = detail::Fnva64UpdateString(hi, input.platform);
    hi = detail::Fnva64UpdateString(hi, input.format);

    std::uint64_t lo = detail::Fnva64UpdateString(detail::kFnv64Offset, "duct.artifact.v1.lo");
    lo = detail::Fnva64UpdateString(lo, input.format);
    lo = detail::Fnva64UpdateString(lo, input.platform);
    lo = detail::Fnva64UpdateString(lo, input.subassetKey);
    lo = detail::Fnva64UpdateString(lo, input.importerProfile);
    lo = detail::Fnva64UpdateUint64(lo, input.contentHash);
    lo = detail::Fnva64UpdateUint64(lo, input.assetId.lo);
    lo = detail::Fnva64UpdateUint64(lo, input.assetId.hi);

    if (hi == 0 && lo == 0) {
        lo = 1;
    }
    return ArtifactId{hi, lo};
}

[[nodiscard]] inline auto ParseArtifactId(std::string_view text) -> Result<ArtifactId> {
    auto result = ParseGuid(text);
    if (result.IsErr()) {
        return Result<ArtifactId>::Err(result.GetError(), std::string(result.GetMessage()));
    }
    return Result<ArtifactId>::Ok(ArtifactId{std::move(result).Unwrap()});
}

} // namespace duct::core
