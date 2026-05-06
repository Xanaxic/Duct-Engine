#include "engine/resource/resource_types/material_resource.h"

#include "engine/core/asset_id.h"
#include "engine/core/error/result.h"

#include <bit>
#include <cmath>
#include <cstring>
#include <string>
#include <utility>

namespace {

static_assert(std::endian::native == std::endian::little,
              "ductmaterial v0 requires little-endian platform");

// --- Little-endian write helpers ---

void WriteU32LE(std::vector<std::byte>& out, std::uint32_t value) {
    out.push_back(static_cast<std::byte>(value & 0xFFU));
    out.push_back(static_cast<std::byte>((value >> 8) & 0xFFU));
    out.push_back(static_cast<std::byte>((value >> 16) & 0xFFU));
    out.push_back(static_cast<std::byte>((value >> 24) & 0xFFU));
}

void WriteFloatLE(std::vector<std::byte>& out, float value) {
    std::uint32_t bits;
    std::memcpy(&bits, &value, sizeof(bits));
    WriteU32LE(out, bits);
}

void WriteFloat4LE(std::vector<std::byte>& out, const duct::math::float4& v) {
    WriteFloatLE(out, v.x);
    WriteFloatLE(out, v.y);
    WriteFloatLE(out, v.z);
    WriteFloatLE(out, v.w);
}

void WriteU64LE(std::vector<std::byte>& out, std::uint64_t value) {
    WriteU32LE(out, static_cast<std::uint32_t>(value & 0xFFFFFFFFULL));
    WriteU32LE(out, static_cast<std::uint32_t>((value >> 32) & 0xFFFFFFFFULL));
}

// --- Little-endian read helpers ---

std::uint32_t ReadU32LE(const std::byte* data) {
    return static_cast<std::uint32_t>(data[0]) | (static_cast<std::uint32_t>(data[1]) << 8) |
           (static_cast<std::uint32_t>(data[2]) << 16) | (static_cast<std::uint32_t>(data[3]) << 24);
}

float ReadFloatLE(const std::byte* data) {
    std::uint32_t bits = ReadU32LE(data);
    float value;
    std::memcpy(&value, &bits, sizeof(value));
    return value;
}

duct::math::float4 ReadFloat4LE(const std::byte* data) {
    return {ReadFloatLE(data), ReadFloatLE(data + 4), ReadFloatLE(data + 8),
            ReadFloatLE(data + 12)};
}

std::uint64_t ReadU64LE(const std::byte* data) {
    return static_cast<std::uint64_t>(ReadU32LE(data)) |
           (static_cast<std::uint64_t>(ReadU32LE(data + 4)) << 32);
}

} // namespace

namespace duct::resource {

static constexpr std::uint32_t kMagicDMAT = 0x54414D44; // "DMAT" in LE
static constexpr std::uint32_t kVersionV0 = 1;
static constexpr std::size_t kMaterialFileSize = 64;

MaterialResource::MaterialResource()
    : ResourceBase(ResourceTypeHash("duct.resource.MaterialResource")) {}

MaterialResource::MaterialResource(duct::math::float4 albedoFactor, float metallicFactor,
                                   float roughnessFactor, float normalScale,
                                   duct::math::float3 emissiveFactor,
                                   MaterialTextureSlots textureSlots)
    : ResourceBase(ResourceTypeHash("duct.resource.MaterialResource")), albedoFactor_(albedoFactor),
      metallicFactor_(metallicFactor), roughnessFactor_(roughnessFactor), normalScale_(normalScale),
      emissiveFactor_(emissiveFactor), textureSlots_(std::move(textureSlots)) {}

auto MaterialResource::GetAlbedoFactor() const noexcept -> const duct::math::float4& {
    return albedoFactor_;
}

auto MaterialResource::GetMetallicFactor() const noexcept -> float { return metallicFactor_; }

auto MaterialResource::GetRoughnessFactor() const noexcept -> float { return roughnessFactor_; }

auto MaterialResource::GetNormalScale() const noexcept -> float { return normalScale_; }

auto MaterialResource::GetEmissiveFactor() const noexcept -> const duct::math::float3& {
    return emissiveFactor_;
}

auto MaterialResource::GetAlbedoMap() const noexcept -> const ResourceRef<TextureResource>& {
    return textureSlots_.albedoMap;
}

auto MaterialResource::GetNormalMap() const noexcept -> const ResourceRef<TextureResource>& {
    return textureSlots_.normalMap;
}

auto MaterialResource::GetMetallicRoughnessMap() const noexcept
    -> const ResourceRef<TextureResource>& {
    return textureSlots_.metallicRoughnessMap;
}

auto MaterialResource::GetEmissiveMap() const noexcept -> const ResourceRef<TextureResource>& {
    return textureSlots_.emissiveMap;
}

auto WriteMaterialToBytes(const MaterialResource& material) -> Result<std::vector<std::byte>> {
    const auto& factor = material.GetAlbedoFactor();
    if (!std::isfinite(factor.x) || !std::isfinite(factor.y) || !std::isfinite(factor.z) ||
        !std::isfinite(factor.w)) {
        return Result<std::vector<std::byte>>::Err(ErrorCode::InvalidData,
                                                    "baseColorFactor contains non-finite values");
    }

    const auto& albedoRef = material.GetAlbedoMap();

    std::vector<std::byte> out;
    out.reserve(kMaterialFileSize);

    // Header
    WriteU32LE(out, kMagicDMAT);
    WriteU32LE(out, kVersionV0);
    WriteU32LE(out, 0); // flags
    WriteU32LE(out, 0); // reserved0
    WriteU32LE(out, 0); // reserved1
    WriteU32LE(out, 0); // reserved2
    WriteU32LE(out, 0); // reserved3
    WriteU32LE(out, 0); // reserved4

    // baseColorFactor
    WriteFloat4LE(out, factor);

    // albedoTexture AssetId
    WriteU64LE(out, albedoRef.assetId.hi);
    WriteU64LE(out, albedoRef.assetId.lo);

    return Result<std::vector<std::byte>>::Ok(std::move(out));
}

} // namespace duct::resource

auto duct::resource::ResourceTraits<duct::resource::MaterialResource>::LoadFromBytes(
    std::span<const std::byte> data) -> duct::Result<duct::resource::MaterialResource> {

    using namespace duct::resource;

    if (data.size() != kMaterialFileSize) {
        return duct::Result<MaterialResource>::Err(
            duct::ErrorCode::InvalidData,
            "Size mismatch: have " + std::to_string(data.size()) + " bytes, expected " +
                std::to_string(kMaterialFileSize) + " bytes");
    }

    const std::byte* ptr = data.data();

    std::uint32_t magic = ReadU32LE(ptr);
    if (magic != kMagicDMAT) {
        return duct::Result<MaterialResource>::Err(
            duct::ErrorCode::InvalidData,
            "Bad magic: expected 0x" + std::to_string(kMagicDMAT) + " (DMAT), got 0x" +
                std::to_string(magic));
    }
    ptr += 4;

    std::uint32_t version = ReadU32LE(ptr);
    if (version != kVersionV0) {
        return duct::Result<MaterialResource>::Err(
            duct::ErrorCode::InvalidData,
            "Unsupported version: " + std::to_string(version) + ", expected " +
                std::to_string(kVersionV0));
    }
    ptr += 4;

    std::uint32_t flags = ReadU32LE(ptr);
    if (flags != 0) {
        return duct::Result<MaterialResource>::Err(duct::ErrorCode::InvalidData,
                                                    "Non-zero flags: " + std::to_string(flags));
    }
    ptr += 4;

    // 5 reserved fields
    for (int i = 0; i < 5; ++i) {
        std::uint32_t reserved = ReadU32LE(ptr);
        if (reserved != 0) {
            return duct::Result<MaterialResource>::Err(
                duct::ErrorCode::InvalidData,
                "Non-zero reserved" + std::to_string(i) + ": " + std::to_string(reserved));
        }
        ptr += 4;
    }

    duct::math::float4 baseColorFactor = ReadFloat4LE(ptr);
    ptr += 16;

    if (!std::isfinite(baseColorFactor.x) || !std::isfinite(baseColorFactor.y) ||
        !std::isfinite(baseColorFactor.z) || !std::isfinite(baseColorFactor.w)) {
        return duct::Result<MaterialResource>::Err(duct::ErrorCode::InvalidData,
                                                    "baseColorFactor contains non-finite values");
    }

    std::uint64_t albedoHi = ReadU64LE(ptr);
    ptr += 8;
    std::uint64_t albedoLo = ReadU64LE(ptr);

    duct::core::AssetId albedoAssetId{albedoHi, albedoLo};

    MaterialTextureSlots slots;
    slots.albedoMap.assetId = albedoAssetId;

    return duct::Result<MaterialResource>::Ok(
        MaterialResource(baseColorFactor, 0.0f, 0.5f, 1.0f,
                         duct::math::float3{0.0f, 0.0f, 0.0f}, std::move(slots)));
}
