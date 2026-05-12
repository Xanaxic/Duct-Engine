#include "engine/resource/resource_types/material_resource.h"

#include "engine/core/identity/asset_id.h"
#include "engine/core/error/result.h"

#include <bit>
#include <cstddef>
#include <cstdint>
#include <cmath>
#include <cstring>
#include <iomanip>
#include <sstream>
#include <string>
#include <utility>

namespace {

static_assert(std::endian::native == std::endian::little,
              "ductmaterial requires little-endian platform");

// --- Little-endian write helpers ---

[[nodiscard]] auto HexU32(std::uint32_t value) -> std::string {
    std::ostringstream oss;
    oss << std::hex << std::uppercase << std::setw(8) << std::setfill('0') << value;
    return oss.str();
}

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

void WriteFloat3LE(std::vector<std::byte>& out, const duct::math::float3& v) {
    WriteFloatLE(out, v.x);
    WriteFloatLE(out, v.y);
    WriteFloatLE(out, v.z);
}

void WriteU64LE(std::vector<std::byte>& out, std::uint64_t value) {
    WriteU32LE(out, static_cast<std::uint32_t>(value & 0xFFFFFFFFULL));
    WriteU32LE(out, static_cast<std::uint32_t>((value >> 32) & 0xFFFFFFFFULL));
}

// --- Little-endian read helpers ---

std::uint32_t ReadU32LE(const std::byte* data) {
    return static_cast<std::uint32_t>(data[0]) | (static_cast<std::uint32_t>(data[1]) << 8) |
           (static_cast<std::uint32_t>(data[2]) << 16) |
           (static_cast<std::uint32_t>(data[3]) << 24);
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

duct::math::float3 ReadFloat3LE(const std::byte* data) {
    return {ReadFloatLE(data), ReadFloatLE(data + 4), ReadFloatLE(data + 8)};
}

std::uint64_t ReadU64LE(const std::byte* data) {
    return static_cast<std::uint64_t>(ReadU32LE(data)) |
           (static_cast<std::uint64_t>(ReadU32LE(data + 4)) << 32);
}

} // namespace

namespace duct::resource {

static constexpr std::uint32_t kMagicDMAT = 0x54414D44; // "DMAT" in LE
static constexpr std::uint32_t kVersionV0 = 1;
static constexpr std::uint32_t kVersionV1 = 2;
static constexpr std::size_t kMaterialFileSizeV0 = 64;
static constexpr std::size_t kMaterialFileSizeV1 = 136;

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
    auto validation = ValidateMaterial(material);
    if (validation.IsErr()) {
        return Result<std::vector<std::byte>>::Err(validation.GetError(),
                                                    std::string(validation.GetMessage()));
    }

    const auto& factor = material.GetAlbedoFactor();
    const auto& albedoRef = material.GetAlbedoMap();
    const auto& normalRef = material.GetNormalMap();
    const auto& metallicRoughnessRef = material.GetMetallicRoughnessMap();
    const auto& emissiveRef = material.GetEmissiveMap();

    std::vector<std::byte> out;
    out.reserve(kMaterialFileSizeV1);

    // Fixed-size little-endian header shared by v0 and v1.
    WriteU32LE(out, kMagicDMAT);
    WriteU32LE(out, kVersionV1);
    WriteU32LE(out, 0); // flags
    WriteU32LE(out, 0); // reserved0
    WriteU32LE(out, 0); // reserved1
    WriteU32LE(out, 0); // reserved2
    WriteU32LE(out, 0); // reserved3
    WriteU32LE(out, 0); // reserved4

    WriteFloat4LE(out, factor);
    WriteFloatLE(out, material.GetMetallicFactor());
    WriteFloatLE(out, material.GetRoughnessFactor());
    WriteFloatLE(out, material.GetNormalScale());
    WriteFloat3LE(out, material.GetEmissiveFactor());

    WriteU64LE(out, albedoRef.assetId.hi);
    WriteU64LE(out, albedoRef.assetId.lo);
    WriteU64LE(out, normalRef.assetId.hi);
    WriteU64LE(out, normalRef.assetId.lo);
    WriteU64LE(out, metallicRoughnessRef.assetId.hi);
    WriteU64LE(out, metallicRoughnessRef.assetId.lo);
    WriteU64LE(out, emissiveRef.assetId.hi);
    WriteU64LE(out, emissiveRef.assetId.lo);

    return Result<std::vector<std::byte>>::Ok(std::move(out));
}

auto ValidateMaterial(const MaterialResource& material) -> Result<void> {
    const auto& factor = material.GetAlbedoFactor();
    if (!std::isfinite(factor.x) || !std::isfinite(factor.y) || !std::isfinite(factor.z) ||
        !std::isfinite(factor.w)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "baseColorFactor contains non-finite values");
    }

    const float metallic = material.GetMetallicFactor();
    if (!std::isfinite(metallic) || metallic < 0.0f || metallic > 1.0f) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "metallicFactor must be finite and in [0, 1]");
    }

    const float roughness = material.GetRoughnessFactor();
    if (!std::isfinite(roughness) || roughness < 0.0f || roughness > 1.0f) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "roughnessFactor must be finite and in [0, 1]");
    }

    const float normalScale = material.GetNormalScale();
    if (!std::isfinite(normalScale) || normalScale < 0.0f || normalScale > 2.0f) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "normalScale must be finite and in [0, 2]");
    }

    const auto& emissive = material.GetEmissiveFactor();
    if (!std::isfinite(emissive.x) || !std::isfinite(emissive.y) ||
        !std::isfinite(emissive.z) || emissive.x < 0.0f || emissive.y < 0.0f ||
        emissive.z < 0.0f) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "emissiveFactor must be finite and non-negative");
    }

    return Result<void>::Ok();
}

} // namespace duct::resource

auto duct::resource::ResourceTraits<duct::resource::MaterialResource>::LoadFromBytes(
    std::span<const std::byte> data) -> duct::Result<duct::resource::MaterialResource> {

    using namespace duct::resource;

    if (data.size() != kMaterialFileSizeV0 && data.size() != kMaterialFileSizeV1) {
        return duct::Result<MaterialResource>::Err(
            duct::ErrorCode::InvalidData,
            "Size mismatch: have " + std::to_string(data.size()) + " bytes, expected " +
                std::to_string(kMaterialFileSizeV0) + " or " +
                std::to_string(kMaterialFileSizeV1) + " bytes");
    }

    const std::byte* ptr = data.data();

    std::uint32_t magic = ReadU32LE(ptr);
    if (magic != kMagicDMAT) {
        return duct::Result<MaterialResource>::Err(
            duct::ErrorCode::InvalidData,
            "Bad magic: expected 0x" + HexU32(kMagicDMAT) + " (DMAT), got 0x" + HexU32(magic));
    }
    ptr += 4;

    std::uint32_t version = ReadU32LE(ptr);
    if ((version == kVersionV0 && data.size() != kMaterialFileSizeV0) ||
        (version == kVersionV1 && data.size() != kMaterialFileSizeV1)) {
        return duct::Result<MaterialResource>::Err(
            duct::ErrorCode::InvalidData,
            "Version " + std::to_string(version) + " has malformed size " +
                std::to_string(data.size()));
    }

    if (version != kVersionV0 && version != kVersionV1) {
        return duct::Result<MaterialResource>::Err(
            duct::ErrorCode::InvalidData,
            "Unsupported version: " + std::to_string(version) + ", expected 1 or 2");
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

    float metallicFactor = 0.0f;
    float roughnessFactor = 0.5f;
    float normalScale = 1.0f;
    duct::math::float3 emissiveFactor{0.0f, 0.0f, 0.0f};

    if (version == kVersionV1) {
        metallicFactor = ReadFloatLE(ptr);
        ptr += 4;
        roughnessFactor = ReadFloatLE(ptr);
        ptr += 4;
        normalScale = ReadFloatLE(ptr);
        ptr += 4;
        emissiveFactor = ReadFloat3LE(ptr);
        ptr += 12;
    }

    std::uint64_t albedoHi = ReadU64LE(ptr);
    ptr += 8;
    std::uint64_t albedoLo = ReadU64LE(ptr);
    ptr += 8;

    MaterialTextureSlots slots;
    slots.albedoMap.assetId = duct::core::AssetId{albedoHi, albedoLo};

    if (version == kVersionV1) {
        const std::uint64_t normalHi = ReadU64LE(ptr);
        ptr += 8;
        const std::uint64_t normalLo = ReadU64LE(ptr);
        ptr += 8;
        const std::uint64_t mrHi = ReadU64LE(ptr);
        ptr += 8;
        const std::uint64_t mrLo = ReadU64LE(ptr);
        ptr += 8;
        const std::uint64_t emissiveHi = ReadU64LE(ptr);
        ptr += 8;
        const std::uint64_t emissiveLo = ReadU64LE(ptr);

        slots.normalMap.assetId = duct::core::AssetId{normalHi, normalLo};
        slots.metallicRoughnessMap.assetId = duct::core::AssetId{mrHi, mrLo};
        slots.emissiveMap.assetId = duct::core::AssetId{emissiveHi, emissiveLo};
    }

    MaterialResource material(baseColorFactor, metallicFactor, roughnessFactor, normalScale,
                              emissiveFactor, std::move(slots));
    auto validation = ValidateMaterial(material);
    if (validation.IsErr()) {
        return duct::Result<MaterialResource>::Err(validation.GetError(),
                                                   std::string(validation.GetMessage()));
    }

    return duct::Result<MaterialResource>::Ok(std::move(material));
}
