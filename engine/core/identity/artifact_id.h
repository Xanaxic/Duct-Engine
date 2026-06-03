#pragma once

#include "engine/core/hash/sha256.h"
#include "engine/core/identity/asset_id.h"
#include "engine/core/identity/typed_guid.h"

#include <cstddef>
#include <cstdint>
#include <array>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace duct::core {

struct ArtifactIdTag;
using ArtifactId = TypedGuid<ArtifactIdTag>;
using ArtifactIdHash = TypedGuidHash<ArtifactIdTag>;

struct ArtifactIdentityInput {
    AssetId assetId{};
    Sha256Digest sourceContentHash{};
    std::string_view importerProfile{};
    std::string_view subassetKey{};
    std::string_view platform{};
    std::string_view format{};
};

namespace detail {

inline constexpr std::string_view kArtifactIdentityDomain = "duct.artifact-id.sha256.v1";

inline auto AppendLe32(std::vector<std::byte>& bytes, std::uint32_t value) -> void {
    bytes.push_back(static_cast<std::byte>(value & 0xFFU));
    bytes.push_back(static_cast<std::byte>((value >> 8U) & 0xFFU));
    bytes.push_back(static_cast<std::byte>((value >> 16U) & 0xFFU));
    bytes.push_back(static_cast<std::byte>((value >> 24U) & 0xFFU));
}

inline auto AppendGuidPayload(std::vector<std::byte>& bytes, AssetId id) -> void {
    for (int shift = 56; shift >= 0; shift -= 8) {
        bytes.push_back(static_cast<std::byte>((id.hi >> shift) & 0xFFULL));
    }
    for (int shift = 56; shift >= 0; shift -= 8) {
        bytes.push_back(static_cast<std::byte>((id.lo >> shift) & 0xFFULL));
    }
}

inline auto AppendField(std::vector<std::byte>& bytes, std::uint8_t tag,
                        std::span<const std::byte> payload) -> void {
    bytes.push_back(static_cast<std::byte>(tag));
    AppendLe32(bytes, static_cast<std::uint32_t>(payload.size()));
    bytes.insert(bytes.end(), payload.begin(), payload.end());
}

inline auto AppendStringField(std::vector<std::byte>& bytes, std::uint8_t tag,
                              std::string_view payload) -> void {
    AppendField(bytes, tag,
                std::as_bytes(std::span{payload.data(), static_cast<std::size_t>(payload.size())}));
}

} // namespace detail

[[nodiscard]] inline auto DeriveArtifactId(const ArtifactIdentityInput& input)
    -> ArtifactId {
    std::vector<std::byte> bytes;
    bytes.reserve(160);
    detail::AppendStringField(bytes, 0x00U, detail::kArtifactIdentityDomain);

    std::vector<std::byte> assetIdPayload;
    assetIdPayload.reserve(16);
    detail::AppendGuidPayload(assetIdPayload, input.assetId);
    detail::AppendField(bytes, 0x01U,
                        std::span<const std::byte>{assetIdPayload.data(), assetIdPayload.size()});

    detail::AppendField(bytes, 0x02U,
                        std::span<const std::byte>{input.sourceContentHash.bytes.data(),
                                                   input.sourceContentHash.bytes.size()});
    detail::AppendStringField(bytes, 0x03U, input.importerProfile);
    detail::AppendStringField(bytes, 0x04U, input.subassetKey);
    detail::AppendStringField(bytes, 0x05U, input.platform);
    detail::AppendStringField(bytes, 0x06U, input.format);

    const auto digest = Sha256(bytes);

    std::uint64_t hi = 0;
    std::uint64_t lo = 0;
    for (std::size_t i = 0; i < 8; ++i) {
        hi = (hi << 8U) | static_cast<std::uint64_t>(static_cast<unsigned char>(digest.bytes[i]));
    }
    for (std::size_t i = 8; i < 16; ++i) {
        lo = (lo << 8U) | static_cast<std::uint64_t>(static_cast<unsigned char>(digest.bytes[i]));
    }

    // Duct custom deterministic UUID: SHA-256 truncated to 128 bits, RFC variant, version 8.
    hi = (hi & 0xFFFFFFFFFFFF0FFFULL) | 0x0000000000008000ULL;
    lo = (lo & 0x3FFFFFFFFFFFFFFFULL) | 0x8000000000000000ULL;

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
