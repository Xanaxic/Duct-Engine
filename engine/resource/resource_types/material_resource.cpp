#include "engine/resource/resource_types/material_resource.h"
#include "engine/core/error/result.h"

#include <cmath>
#include <cstring>
#include <span>
#include <utility>

namespace duct::resource {

namespace {

constexpr std::uint32_t kMagicDMAT = 0x54414D44; // "DMAT" in LE
constexpr std::uint32_t kVersionV0 = 1;
constexpr std::size_t kFileSize = 64;

void WriteU32LE(std::vector<std::byte>& out, std::uint32_t value) {
    out.push_back(static_cast<std::byte>(value & 0xFFU));
    out.push_back(static_cast<std::byte>((value >> 8) & 0xFFU));
    out.push_back(static_cast<std::byte>((value >> 16) & 0xFFU));
    out.push_back(static_cast<std::byte>((value >> 24) & 0xFFU));
}

void WriteU64LE(std::vector<std::byte>& out, std::uint64_t value) {
    WriteU32LE(out, static_cast<std::uint32_t>(value & 0xFFFFFFFFULL));
    WriteU32LE(out, static_cast<std::uint32_t>((value >> 32U) & 0xFFFFFFFFULL));
}

void WriteFloatLE(std::vector<std::byte>& out, float value) {
    std::uint32_t bits = 0;
    std::memcpy(&bits, &value, sizeof(bits));
    WriteU32LE(out, bits);
}

void WriteFloat4LE(std::vector<std::byte>& out, const duct::math::float4& value) {
    WriteFloatLE(out, value.x);
    WriteFloatLE(out, value.y);
    WriteFloatLE(out, value.z);
    WriteFloatLE(out, value.w);
}

std::uint32_t ReadU32LE(const std::byte* data) {
    return static_cast<std::uint32_t>(data[0]) |
           (static_cast<std::uint32_t>(data[1]) << 8U) |
           (static_cast<std::uint32_t>(data[2]) << 16U) |
           (static_cast<std::uint32_t>(data[3]) << 24U);
}

std::uint64_t ReadU64LE(const std::byte* data) {
    return static_cast<std::uint64_t>(ReadU32LE(data)) |
           (static_cast<std::uint64_t>(ReadU32LE(data + 4)) << 32U);
}

float ReadFloatLE(const std::byte* data) {
    const std::uint32_t bits = ReadU32LE(data);
    float value = 0.0F;
    std::memcpy(&value, &bits, sizeof(value));
    return value;
}

duct::math::float4 ReadFloat4LE(const std::byte* data) {
    return {ReadFloatLE(data), ReadFloatLE(data + 4), ReadFloatLE(data + 8),
            ReadFloatLE(data + 12)};
}

bool Float4Finite(const duct::math::float4& value) {
    return std::isfinite(value.x) && std::isfinite(value.y) && std::isfinite(value.z) &&
           std::isfinite(value.w);
}

} // namespace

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

auto MaterialResource::GetMetallicFactor() const noexcept -> float {
    return metallicFactor_;
}

auto MaterialResource::GetRoughnessFactor() const noexcept -> float {
    return roughnessFactor_;
}

auto MaterialResource::GetNormalScale() const noexcept -> float {
    return normalScale_;
}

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
    const auto& albedo = material.GetAlbedoFactor();
    if (!Float4Finite(albedo)) {
        return Result<std::vector<std::byte>>::Err(ErrorCode::InvalidData,
                                                   "Material albedo factor is not finite");
    }

    std::vector<std::byte> out;
    out.reserve(kFileSize);
    WriteU32LE(out, kMagicDMAT);
    WriteU32LE(out, kVersionV0);
    WriteU32LE(out, 0U);
    for (std::uint32_t i = 0; i < 5U; ++i) {
        WriteU32LE(out, 0U);
    }
    WriteFloat4LE(out, albedo);
    WriteU64LE(out, material.GetAlbedoMap().assetId.hi);
    WriteU64LE(out, material.GetAlbedoMap().assetId.lo);
    return Result<std::vector<std::byte>>::Ok(std::move(out));
}

} // namespace duct::resource

auto duct::resource::ResourceTraits<duct::resource::MaterialResource>::LoadFromBytes(
    std::span<const std::byte> data) -> duct::Result<duct::resource::MaterialResource> {
    using namespace duct::resource;

    if (data.size() != kFileSize) {
        return duct::Result<MaterialResource>::Err(duct::ErrorCode::InvalidData,
                                                   ".ductmaterial size mismatch");
    }

    const std::byte* ptr = data.data();
    if (ReadU32LE(ptr) != kMagicDMAT) {
        return duct::Result<MaterialResource>::Err(duct::ErrorCode::InvalidData,
                                                   "Bad .ductmaterial magic");
    }
    ptr += 4;
    if (ReadU32LE(ptr) != kVersionV0) {
        return duct::Result<MaterialResource>::Err(duct::ErrorCode::InvalidData,
                                                   "Unsupported .ductmaterial version");
    }
    ptr += 4;
    if (ReadU32LE(ptr) != 0U) {
        return duct::Result<MaterialResource>::Err(duct::ErrorCode::InvalidData,
                                                   "Unsupported .ductmaterial flags");
    }
    ptr += 4;
    for (std::uint32_t i = 0; i < 5U; ++i) {
        if (ReadU32LE(ptr) != 0U) {
            return duct::Result<MaterialResource>::Err(duct::ErrorCode::InvalidData,
                                                       "Non-zero .ductmaterial reserved field");
        }
        ptr += 4;
    }

    const auto albedo = ReadFloat4LE(ptr);
    ptr += 16;
    if (!Float4Finite(albedo)) {
        return duct::Result<MaterialResource>::Err(duct::ErrorCode::InvalidData,
                                                   "Non-finite .ductmaterial albedo factor");
    }

    MaterialTextureSlots slots;
    slots.albedoMap.assetId = duct::core::AssetId{ReadU64LE(ptr), ReadU64LE(ptr + 8)};
    return duct::Result<MaterialResource>::Ok(
        MaterialResource(albedo, 0.0F, 0.5F, 1.0F, {0.0F, 0.0F, 0.0F}, slots));
}
