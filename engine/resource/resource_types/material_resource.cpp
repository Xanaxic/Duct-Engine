#include "engine/resource/resource_types/material_resource.h"

#include "engine/core/error/result.h"
#include "engine/core/error/result_macros.h"
#include "engine/core/identity/asset_id.h"
#include "engine/resource/resource_types/resource_binary_io.h"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iomanip>
#include <sstream>
#include <string>
#include <utility>

namespace {

using duct::resource::detail::ReadFloat3LE;
using duct::resource::detail::ReadFloat4LE;
using duct::resource::detail::ReadFloatLE;
using duct::resource::detail::ReadU32LE;
using duct::resource::detail::ReadU64LE;
using duct::resource::detail::WriteFloat3LE;
using duct::resource::detail::WriteFloat4LE;
using duct::resource::detail::WriteFloatLE;
using duct::resource::detail::WriteU32LE;
using duct::resource::detail::WriteU64LE;

[[nodiscard]] auto HexU32(std::uint32_t value) -> std::string {
    std::ostringstream oss;
    oss << std::hex << std::uppercase << std::setw(8) << std::setfill('0') << value;
    return oss.str();
}

} // namespace

namespace duct::resource {

static constexpr std::uint32_t kMagicDMAT = 0x54414D44; // "DMAT" in LE
static constexpr std::uint32_t kFormatVersion1 = 1;
static constexpr std::uint32_t kFormatVersion2 = 2;
static constexpr std::uint32_t kFormatVersionCurrent = 5;
static constexpr std::size_t kMaterialFileSizeFormat1 = 64;
static constexpr std::size_t kMaterialFileSizeFormat2 = 136;
static constexpr std::size_t kMaterialFileSizeCurrent = 360;
static constexpr std::uint32_t kMaterialFlagDoubleSided = 1U << 0U;

MaterialResource::MaterialResource() : Resource(TypeHash("duct.resource.MaterialResource")) {}

MaterialResource::MaterialResource(duct::math::float4 albedoFactor, float metallicFactor,
                                   float roughnessFactor, float normalScale,
                                   duct::math::float3 emissiveFactor,
                                   MaterialTextureSlots textureSlots, MaterialAlphaMode alphaMode,
                                   float alphaCutoff, bool doubleSided, float occlusionStrength)
    : Resource(TypeHash("duct.resource.MaterialResource")), albedoFactor_(albedoFactor),
      metallicFactor_(metallicFactor), roughnessFactor_(roughnessFactor), normalScale_(normalScale),
      occlusionStrength_(occlusionStrength), emissiveFactor_(emissiveFactor),
      textureSlots_(std::move(textureSlots)), alphaMode_(alphaMode), alphaCutoff_(alphaCutoff),
      doubleSided_(doubleSided) {}

auto MaterialResource::GetSchemaVersion() const noexcept -> MaterialSchemaVersion {
    return schemaVersion_;
}

auto MaterialResource::GetMaterialModel() const noexcept -> MaterialModelId {
    return materialModel_;
}

auto MaterialResource::GetBaseColorFactor() const noexcept -> const duct::math::float4& {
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

auto MaterialResource::GetAlphaMode() const noexcept -> MaterialAlphaMode {
    return alphaMode_;
}

auto MaterialResource::IsShadowCaster() const noexcept -> bool {
    return alphaMode_ == MaterialAlphaMode::Opaque || alphaMode_ == MaterialAlphaMode::Mask;
}

auto MaterialResource::GetAlphaCutoff() const noexcept -> float {
    return alphaCutoff_;
}

auto MaterialResource::IsDoubleSided() const noexcept -> bool {
    return doubleSided_;
}

auto MaterialResource::GetBaseColorMap() const noexcept -> const Ref<TextureResource>& {
    return textureSlots_.baseColorMap.texture;
}

auto MaterialResource::GetNormalMap() const noexcept -> const Ref<TextureResource>& {
    return textureSlots_.normalMap.texture;
}

auto MaterialResource::GetMetallicRoughnessMap() const noexcept -> const Ref<TextureResource>& {
    return textureSlots_.metallicRoughnessMap.texture;
}

auto MaterialResource::GetEmissiveMap() const noexcept -> const Ref<TextureResource>& {
    return textureSlots_.emissiveMap.texture;
}

auto MaterialResource::GetOcclusionMap() const noexcept -> const Ref<TextureResource>& {
    return textureSlots_.occlusionMap.texture;
}

auto MaterialResource::GetOcclusionStrength() const noexcept -> float {
    return occlusionStrength_;
}

auto MaterialResource::TextureRefs() const noexcept -> std::array<MaterialTextureRef, 5> {
    return {{
        {MaterialTextureSlot::BaseColor, &textureSlots_.baseColorMap},
        {MaterialTextureSlot::Normal, &textureSlots_.normalMap},
        {MaterialTextureSlot::MetallicRoughness, &textureSlots_.metallicRoughnessMap},
        {MaterialTextureSlot::Emissive, &textureSlots_.emissiveMap},
        {MaterialTextureSlot::Occlusion, &textureSlots_.occlusionMap},
    }};
}

auto MaterialTextureSlotName(MaterialTextureSlot slot) noexcept -> std::string_view {
    switch (slot) {
    case MaterialTextureSlot::BaseColor:
        return "Base color";
    case MaterialTextureSlot::Normal:
        return "Normal";
    case MaterialTextureSlot::MetallicRoughness:
        return "Metallic-roughness";
    case MaterialTextureSlot::Emissive:
        return "Emissive";
    case MaterialTextureSlot::Occlusion:
        return "Occlusion";
    }
    return "Texture";
}

auto WriteMaterialToBytes(const MaterialResource& material) -> Result<std::vector<std::byte>> {
    DUCT_TRY(ValidateMaterial(material));

    const auto& factor = material.GetBaseColorFactor();
    std::vector<std::byte> out;
    out.reserve(kMaterialFileSizeCurrent);

    WriteU32LE(out, kMagicDMAT);
    WriteU32LE(out, kFormatVersionCurrent);
    WriteU32LE(out, static_cast<std::uint32_t>(MaterialSchemaVersion::Current));
    WriteU32LE(out, static_cast<std::uint32_t>(material.GetMaterialModel()));
    WriteU32LE(out, material.IsDoubleSided() ? kMaterialFlagDoubleSided : 0U);
    WriteU32LE(out, static_cast<std::uint32_t>(material.GetAlphaMode()));
    WriteU32LE(out, 0); // reserved1
    WriteU32LE(out, 0); // reserved2

    WriteFloat4LE(out, factor);
    WriteFloatLE(out, material.GetMetallicFactor());
    WriteFloatLE(out, material.GetRoughnessFactor());
    WriteFloatLE(out, material.GetNormalScale());
    WriteFloatLE(out, material.GetAlphaCutoff());
    WriteFloat3LE(out, material.GetEmissiveFactor());
    WriteFloatLE(out, material.GetOcclusionStrength());

    for (const auto& entry : material.TextureRefs()) {
        const auto& binding = *entry.binding;
        const auto& sampling = binding.sampling;
        WriteU64LE(out, binding.texture.assetId.hi);
        WriteU64LE(out, binding.texture.assetId.lo);
        WriteU32LE(out, static_cast<std::uint32_t>(sampling.sampler.wrapU));
        WriteU32LE(out, static_cast<std::uint32_t>(sampling.sampler.wrapV));
        WriteU32LE(out, static_cast<std::uint32_t>(sampling.sampler.magFilter));
        WriteU32LE(out, static_cast<std::uint32_t>(sampling.sampler.minFilter));
        WriteU32LE(out, sampling.texCoord);
        WriteFloatLE(out, sampling.transform.offset.x);
        WriteFloatLE(out, sampling.transform.offset.y);
        WriteFloatLE(out, sampling.transform.rotation);
        WriteFloatLE(out, sampling.transform.scale.x);
        WriteFloatLE(out, sampling.transform.scale.y);
    }

    return Result<std::vector<std::byte>>::Ok(std::move(out));
}

auto ValidateMaterial(const MaterialResource& material) -> Result<void> {
    if (material.GetSchemaVersion() != MaterialSchemaVersion::Current) {
        return Result<void>::Err(ErrorCode::InvalidData, "material schema version is not current",
                                 duct::ErrorSubsystem::Resource);
    }
    if (material.GetMaterialModel() != MaterialModelId::StandardPBR) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "unsupported material model: only StandardPBR is supported",
                                 duct::ErrorSubsystem::Resource);
    }

    const auto& factor = material.GetBaseColorFactor();
    if (!std::isfinite(factor.x) || !std::isfinite(factor.y) || !std::isfinite(factor.z) ||
        !std::isfinite(factor.w)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "baseColorFactor contains non-finite values",
                                 duct::ErrorSubsystem::Resource);
    }

    const float metallic = material.GetMetallicFactor();
    if (!std::isfinite(metallic) || metallic < 0.0f || metallic > 1.0f) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "metallicFactor must be finite and in [0, 1]",
                                 duct::ErrorSubsystem::Resource);
    }

    const float roughness = material.GetRoughnessFactor();
    if (!std::isfinite(roughness) || roughness < 0.0f || roughness > 1.0f) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "roughnessFactor must be finite and in [0, 1]",
                                 duct::ErrorSubsystem::Resource);
    }

    const float normalScale = material.GetNormalScale();
    if (!std::isfinite(normalScale) || normalScale < 0.0f || normalScale > 2.0f) {
        return Result<void>::Err(ErrorCode::InvalidData, "normalScale must be finite and in [0, 2]",
                                 duct::ErrorSubsystem::Resource);
    }

    const auto alphaMode = static_cast<std::uint32_t>(material.GetAlphaMode());
    if (alphaMode > static_cast<std::uint32_t>(MaterialAlphaMode::Blend)) {
        return Result<void>::Err(ErrorCode::InvalidData, "alphaMode must be Opaque, Mask, or Blend",
                                 duct::ErrorSubsystem::Resource);
    }

    const auto& emissive = material.GetEmissiveFactor();
    if (!std::isfinite(emissive.x) || !std::isfinite(emissive.y) || !std::isfinite(emissive.z) ||
        emissive.x < 0.0f || emissive.y < 0.0f || emissive.z < 0.0f) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "emissiveFactor must be finite and non-negative",
                                 duct::ErrorSubsystem::Resource);
    }

    const float occlusionStrength = material.GetOcclusionStrength();
    if (!std::isfinite(occlusionStrength) || occlusionStrength < 0.0f || occlusionStrength > 1.0f) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "occlusionStrength must be finite and in [0, 1]",
                                 duct::ErrorSubsystem::Resource);
    }

    const float alphaCutoff = material.GetAlphaCutoff();
    if (!std::isfinite(alphaCutoff) || alphaCutoff < 0.0f || alphaCutoff > 1.0f) {
        return Result<void>::Err(ErrorCode::InvalidData, "alphaCutoff must be finite and in [0, 1]",
                                 duct::ErrorSubsystem::Resource);
    }

    for (const auto& entry : material.TextureRefs()) {
        const auto& sampling = entry.binding->sampling;
        const auto& sampler = sampling.sampler;
        if (static_cast<std::uint32_t>(sampler.wrapU) >
                static_cast<std::uint32_t>(TextureWrap::Mirror) ||
            static_cast<std::uint32_t>(sampler.wrapV) >
                static_cast<std::uint32_t>(TextureWrap::Mirror) ||
            static_cast<std::uint32_t>(sampler.magFilter) >
                static_cast<std::uint32_t>(TextureFilter::Linear) ||
            static_cast<std::uint32_t>(sampler.minFilter) >
                static_cast<std::uint32_t>(TextureMinFilter::LinearMipmapLinear)) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Unknown material texture sampler mode",
                                     ErrorSubsystem::Resource);
        }
        const auto& transform = sampling.transform;
        if (!std::isfinite(transform.offset.x) || !std::isfinite(transform.offset.y) ||
            !std::isfinite(transform.rotation) || !std::isfinite(transform.scale.x) ||
            !std::isfinite(transform.scale.y)) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Material texture transform must be finite",
                                     ErrorSubsystem::Resource);
        }
    }
    return Result<void>::Ok();
}

} // namespace duct::resource

namespace {

auto ReadLegacyMaterialForMigration(std::span<const std::byte> data) -> duct::Result<
    std::pair<duct::resource::MaterialResource, duct::resource::MaterialMigrationReport>> {
    using namespace duct::resource;

    if (data.size() != kMaterialFileSizeFormat1 && data.size() != kMaterialFileSizeFormat2) {
        return duct::Result<std::pair<MaterialResource, MaterialMigrationReport>>::Err(
            duct::ErrorCode::InvalidData,
            "Legacy material size mismatch: have " + std::to_string(data.size()) + " bytes",
            duct::ErrorSubsystem::Resource);
    }

    const std::byte* ptr = data.data();
    const std::uint32_t magic = ReadU32LE(ptr);
    if (magic != kMagicDMAT) {
        return duct::Result<std::pair<MaterialResource, MaterialMigrationReport>>::Err(
            duct::ErrorCode::InvalidData,
            "Bad magic: expected 0x" + HexU32(kMagicDMAT) + " (DMAT), got 0x" + HexU32(magic),
            duct::ErrorSubsystem::Resource);
    }
    ptr += 4;

    const std::uint32_t version = ReadU32LE(ptr);
    if ((version == kFormatVersion1 && data.size() != kMaterialFileSizeFormat1) ||
        (version == kFormatVersion2 && data.size() != kMaterialFileSizeFormat2)) {
        return duct::Result<std::pair<MaterialResource, MaterialMigrationReport>>::Err(
            duct::ErrorCode::InvalidData,
            "Legacy version " + std::to_string(version) + " has malformed size " +
                std::to_string(data.size()),
            duct::ErrorSubsystem::Resource);
    }
    if (version != kFormatVersion1 && version != kFormatVersion2) {
        return duct::Result<std::pair<MaterialResource, MaterialMigrationReport>>::Err(
            duct::ErrorCode::InvalidData,
            "Unsupported legacy material version for migration: " + std::to_string(version),
            duct::ErrorSubsystem::Resource);
    }
    ptr += 4;

    const std::uint32_t flags = ReadU32LE(ptr);
    if (flags != 0) {
        return duct::Result<std::pair<MaterialResource, MaterialMigrationReport>>::Err(
            duct::ErrorCode::InvalidData, "Non-zero legacy flags: " + std::to_string(flags),
            duct::ErrorSubsystem::Resource);
    }
    ptr += 4;

    for (int i = 0; i < 5; ++i) {
        const std::uint32_t reserved = ReadU32LE(ptr);
        if (reserved != 0) {
            return duct::Result<std::pair<MaterialResource, MaterialMigrationReport>>::Err(
                duct::ErrorCode::InvalidData,
                "Non-zero legacy reserved" + std::to_string(i) + ": " + std::to_string(reserved),
                duct::ErrorSubsystem::Resource);
        }
        ptr += 4;
    }

    duct::math::float4 baseColorFactor = ReadFloat4LE(ptr);
    ptr += 16;

    float metallicFactor = 0.0f;
    float roughnessFactor = 0.5f;
    float normalScale = 1.0f;
    duct::math::float3 emissiveFactor{0.0f, 0.0f, 0.0f};

    if (version == kFormatVersion2) {
        metallicFactor = ReadFloatLE(ptr);
        ptr += 4;
        roughnessFactor = ReadFloatLE(ptr);
        ptr += 4;
        normalScale = ReadFloatLE(ptr);
        ptr += 4;
        emissiveFactor = ReadFloat3LE(ptr);
        ptr += 12;
    }

    const std::uint64_t albedoHi = ReadU64LE(ptr);
    ptr += 8;
    const std::uint64_t albedoLo = ReadU64LE(ptr);
    ptr += 8;

    MaterialTextureSlots slots;
    slots.baseColorMap.texture.assetId = duct::core::AssetId{albedoHi, albedoLo};

    if (version == kFormatVersion2) {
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

        slots.normalMap.texture.assetId = duct::core::AssetId{normalHi, normalLo};
        slots.metallicRoughnessMap.texture.assetId = duct::core::AssetId{mrHi, mrLo};
        slots.emissiveMap.texture.assetId = duct::core::AssetId{emissiveHi, emissiveLo};
    }

    MaterialResource material(baseColorFactor, metallicFactor, roughnessFactor, normalScale,
                              emissiveFactor, std::move(slots));
    auto validation = ValidateMaterial(material);
    if (validation.IsErr()) {
        return duct::Result<std::pair<MaterialResource, MaterialMigrationReport>>::Err(
            std::move(validation).TakeError());
    }

    MaterialMigrationReport report;
    report.sourceFormatVersion = version;
    report.migrated = true;
    report.message = "migrated legacy DMAT material to current StandardPBR schema";
    return duct::Result<std::pair<MaterialResource, MaterialMigrationReport>>::Ok(
        std::pair<MaterialResource, MaterialMigrationReport>{std::move(material),
                                                             std::move(report)});
}

} // namespace

auto duct::resource::MigrateMaterialBytesToCurrent(std::span<const std::byte> data)
    -> duct::Result<std::pair<MaterialResource, MaterialMigrationReport>> {
    return ReadLegacyMaterialForMigration(data);
}

auto duct::resource::Traits<duct::resource::MaterialResource>::LoadFromBytes(
    std::span<const std::byte> data) -> duct::Result<duct::resource::MaterialResource> {

    using namespace duct::resource;

    if (data.size() < 8) {
        return duct::Result<MaterialResource>::Err(duct::ErrorCode::InvalidData,
                                                   "Material header is truncated",
                                                   duct::ErrorSubsystem::Resource);
    }

    const std::byte* ptr = data.data();

    std::uint32_t magic = ReadU32LE(ptr);
    if (magic != kMagicDMAT) {
        return duct::Result<MaterialResource>::Err(duct::ErrorCode::InvalidData,
                                                   "Bad magic: expected 0x" + HexU32(kMagicDMAT) +
                                                       " (DMAT), got 0x" + HexU32(magic),
                                                   duct::ErrorSubsystem::Resource);
    }
    ptr += 4;

    const std::uint32_t formatVersion = ReadU32LE(ptr);
    if (formatVersion != kFormatVersionCurrent) {
        return duct::Result<MaterialResource>::Err(
            duct::ErrorCode::InvalidData,
            "Unsupported runtime material format version: " + std::to_string(formatVersion) +
                "; reimport the source or cook the material before runtime load",
            duct::ErrorSubsystem::Resource);
    }
    ptr += 4;

    if (data.size() != kMaterialFileSizeCurrent) {
        return duct::Result<MaterialResource>::Err(
            duct::ErrorCode::InvalidData,
            "Size mismatch: have " + std::to_string(data.size()) + " bytes, expected " +
                std::to_string(kMaterialFileSizeCurrent) + " bytes for current material schema",
            duct::ErrorSubsystem::Resource);
    }

    const std::uint32_t schemaVersion = ReadU32LE(ptr);
    if (schemaVersion != static_cast<std::uint32_t>(MaterialSchemaVersion::Current)) {
        return duct::Result<MaterialResource>::Err(duct::ErrorCode::InvalidData,
                                                   "Unsupported material schema version: " +
                                                       std::to_string(schemaVersion),
                                                   duct::ErrorSubsystem::Resource);
    }
    ptr += 4;

    const std::uint32_t materialModel = ReadU32LE(ptr);
    if (materialModel != static_cast<std::uint32_t>(MaterialModelId::StandardPBR)) {
        return duct::Result<MaterialResource>::Err(duct::ErrorCode::InvalidData,
                                                   "Unsupported material model id: " +
                                                       std::to_string(materialModel),
                                                   duct::ErrorSubsystem::Resource);
    }
    ptr += 4;

    const std::uint32_t flags = ReadU32LE(ptr);
    if ((flags & ~kMaterialFlagDoubleSided) != 0U) {
        return duct::Result<MaterialResource>::Err(
            duct::ErrorCode::InvalidData, "Unknown material flags: " + std::to_string(flags),
            duct::ErrorSubsystem::Resource);
    }
    const bool doubleSided = (flags & kMaterialFlagDoubleSided) != 0U;
    ptr += 4;

    const std::uint32_t alphaModeValue = ReadU32LE(ptr);
    if (alphaModeValue > static_cast<std::uint32_t>(MaterialAlphaMode::Blend)) {
        return duct::Result<MaterialResource>::Err(duct::ErrorCode::InvalidData,
                                                   "Unknown material alpha mode: " +
                                                       std::to_string(alphaModeValue),
                                                   duct::ErrorSubsystem::Resource);
    }
    const auto alphaMode = static_cast<MaterialAlphaMode>(alphaModeValue);
    ptr += 4;

    for (int i = 0; i < 2; ++i) {
        const std::uint32_t reserved = ReadU32LE(ptr);
        if (reserved != 0) {
            return duct::Result<MaterialResource>::Err(duct::ErrorCode::InvalidData,
                                                       "Non-zero reserved" + std::to_string(i) +
                                                           ": " + std::to_string(reserved),
                                                       duct::ErrorSubsystem::Resource);
        }
        ptr += 4;
    }

    duct::math::float4 baseColorFactor = ReadFloat4LE(ptr);
    ptr += 16;

    const float metallicFactor = ReadFloatLE(ptr);
    ptr += 4;
    const float roughnessFactor = ReadFloatLE(ptr);
    ptr += 4;
    const float normalScale = ReadFloatLE(ptr);
    ptr += 4;
    const float alphaCutoff = ReadFloatLE(ptr);
    ptr += 4;
    const duct::math::float3 emissiveFactor = ReadFloat3LE(ptr);
    ptr += 12;
    const float occlusionStrength = ReadFloatLE(ptr);
    ptr += 4;

    MaterialTextureSlots slots;
    const std::array bindings{&slots.baseColorMap, &slots.normalMap, &slots.metallicRoughnessMap,
                              &slots.emissiveMap, &slots.occlusionMap};
    for (auto* binding : bindings) {
        const auto hi = ReadU64LE(ptr);
        ptr += 8;
        const auto lo = ReadU64LE(ptr);
        ptr += 8;
        binding->texture.assetId = {hi, lo};
        auto& sampling = binding->sampling;
        sampling.sampler.wrapU = static_cast<TextureWrap>(ReadU32LE(ptr));
        ptr += 4;
        sampling.sampler.wrapV = static_cast<TextureWrap>(ReadU32LE(ptr));
        ptr += 4;
        sampling.sampler.magFilter = static_cast<TextureFilter>(ReadU32LE(ptr));
        ptr += 4;
        sampling.sampler.minFilter = static_cast<TextureMinFilter>(ReadU32LE(ptr));
        ptr += 4;
        sampling.texCoord = ReadU32LE(ptr);
        ptr += 4;
        sampling.transform.offset.x = ReadFloatLE(ptr);
        ptr += 4;
        sampling.transform.offset.y = ReadFloatLE(ptr);
        ptr += 4;
        sampling.transform.rotation = ReadFloatLE(ptr);
        ptr += 4;
        sampling.transform.scale.x = ReadFloatLE(ptr);
        ptr += 4;
        sampling.transform.scale.y = ReadFloatLE(ptr);
        ptr += 4;
    }

    MaterialResource material(baseColorFactor, metallicFactor, roughnessFactor, normalScale,
                              emissiveFactor, std::move(slots), alphaMode, alphaCutoff, doubleSided,
                              occlusionStrength);
    DUCT_TRY(ValidateMaterial(material));

    return duct::Result<MaterialResource>::Ok(std::move(material));
}
