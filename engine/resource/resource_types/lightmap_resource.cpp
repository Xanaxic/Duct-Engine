#include "lightmap_resource.h"

#include "engine/core/error/result_macros.h"
#include "engine/resource/resource_file_extensions.h"
#include "engine/resource/resource_types/resource_binary_io.h"

#include <cmath>
#include <limits>
#include <span>
#include <unordered_set>
#include <utility>

namespace duct::resource {
namespace {

constexpr std::uint32_t kMagic = 0x304D4C44U; // DLM0
constexpr std::size_t kHeaderBytes = 48;
constexpr std::uint64_t kIdBytes = 16;
constexpr std::uint64_t kSurfaceBytes = 64;

auto ValidateLayout(std::uint32_t width, std::uint32_t height, std::uint64_t surfaces,
                    std::uint64_t pixels) -> Result<void> {
    if (width == 0 || height == 0 || width > kMaxLightmapDimension ||
        height > kMaxLightmapDimension || pixels != 16ULL * width * height || surfaces == 0 ||
        surfaces > kMaxLightmapSurfaces)
        return Result<void>::Err(ErrorCode::InvalidData, "Invalid DLM0 atlas or surface count",
                                 ErrorSubsystem::Resource);
    return Result<void>::Ok();
}

auto ValidateSurfaces(std::span<const LightmapSurfaceDesc> surfaces) -> Result<void> {
    std::unordered_set<core::SceneEntityId, core::SceneEntityIdHash> entities;
    for (const auto& s : surfaces) {
        if (s.entity.IsNull() || s.mesh.IsNull() || s.artifact.IsNull() ||
            !IsValidLightmapUvScaleBias(s.uvScaleBias) || !entities.insert(s.entity).second)
            return Result<void>::Err(ErrorCode::InvalidData, "Invalid or duplicate DLM0 surface",
                                     ErrorSubsystem::Resource);
    }
    return Result<void>::Ok();
}

auto ValidatePixels(std::span<const std::byte> pixels) -> Result<void> {
    // Pixels are little-endian half words; the exponent is in the high byte.
    const auto* data = pixels.data();
    for (std::size_t i = 1; i < pixels.size(); i += 2) {
        if ((std::to_integer<unsigned>(data[i]) & 0x7cU) == 0x7cU)
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "Non-finite DLM0 atlas channel at byte " +
                                         std::to_string(i - 1),
                                     ErrorSubsystem::Resource);
    }
    return Result<void>::Ok();
}

template <typename Id> auto ReadId(const std::byte* data) -> Id {
    return {detail::ReadU64LE(data), detail::ReadU64LE(data + 8)};
}

void WriteId(std::vector<std::byte>& bytes, core::Guid id) {
    detail::WriteU64LE(bytes, id.hi);
    detail::WriteU64LE(bytes, id.lo);
}

} // namespace

LightmapResource::LightmapResource(LightmapResourceDesc desc)
    : Resource(Traits<LightmapResource>::GetTypeHash()), desc_(std::move(desc)) {}

auto RegisterLightmapAssetKind(AssetKindRegistry& registry) -> Result<void> {
    return registry.Register({asset_kind_ids::kSurfaceLightmap, "Surface Lightmap",
                              std::string(kLightmapFileExtension),
                              std::string(Traits<LightmapResource>::GetTypeName()),
                              Traits<LightmapResource>::GetTypeHash(), std::nullopt});
}

auto IsValidLightmapUvScaleBias(math::float4 r) noexcept -> bool {
    return std::isfinite(r.x) && std::isfinite(r.y) && std::isfinite(r.z) && std::isfinite(r.w) &&
           r.x > 0 && r.y > 0 && r.z >= 0 && r.w >= 0 && r.x + r.z <= 1 && r.y + r.w <= 1;
}

auto ValidateLightmap(const LightmapResourceDesc& d) -> Result<void> {
    DUCT_TRY(ValidateLayout(d.width, d.height, d.surfaces.size(), d.pixels.size()));
    if (d.inputRevision.size() > std::numeric_limits<std::uint32_t>::max() ||
        d.dependencies.size() > std::numeric_limits<std::uint32_t>::max())
        return Result<void>::Err(ErrorCode::InvalidData, "DLM0 provenance exceeds format limits",
                                 ErrorSubsystem::Resource);
    DUCT_TRY(ValidateSurfaces(d.surfaces));
    return ValidatePixels(d.pixels);
}

auto WriteLightmapToBytes(const LightmapResourceDesc& d) -> Result<std::vector<std::byte>> {
    using namespace detail;
    DUCT_TRY(ValidateLightmap(d));
    std::vector<std::byte> bytes;
    WriteU32LE(bytes, kMagic);
    WriteU32LE(bytes, kLightmapFormatVersion);
    WriteId(bytes, d.sourceScene.ToGuid());
    WriteU32LE(bytes, d.width);
    WriteU32LE(bytes, d.height);
    WriteU32LE(bytes, static_cast<std::uint32_t>(d.surfaces.size()));
    WriteU32LE(bytes, static_cast<std::uint32_t>(d.inputRevision.size()));
    WriteU32LE(bytes, static_cast<std::uint32_t>(d.dependencies.size()));
    WriteU32LE(bytes, static_cast<std::uint32_t>(d.pixels.size()));
    const auto revision = std::as_bytes(std::span{d.inputRevision});
    bytes.insert(bytes.end(), revision.begin(), revision.end());
    for (auto id : d.dependencies)
        WriteId(bytes, id.ToGuid());
    for (const auto& s : d.surfaces) {
        WriteId(bytes, s.entity.ToGuid());
        WriteId(bytes, s.mesh.ToGuid());
        WriteId(bytes, s.artifact.ToGuid());
        WriteFloat4LE(bytes, s.uvScaleBias);
    }
    bytes.insert(bytes.end(), d.pixels.begin(), d.pixels.end());
    return Result<std::vector<std::byte>>::Ok(std::move(bytes));
}

auto Traits<LightmapResource>::LoadFromBytes(std::span<const std::byte> bytes)
    -> Result<LightmapResource> {
    using namespace detail;
    using R = Result<LightmapResource>;
    const auto* p = bytes.data();
    if (bytes.size() < kHeaderBytes || ReadU32LE(p) != kMagic)
        return R::Err(ErrorCode::InvalidData, "Invalid .ductlightmap header",
                      ErrorSubsystem::Resource);
    if (ReadU32LE(p + 4) != kLightmapFormatVersion)
        return R::Err(ErrorCode::SchemaVersionMismatch, "Unsupported .ductlightmap version",
                      ErrorSubsystem::Resource);
    LightmapResourceDesc d{.sourceScene = ReadId<core::AssetId>(p + 8),
                           .width = ReadU32LE(p + 24),
                           .height = ReadU32LE(p + 28)};
    const auto surfaces = ReadU32LE(p + 32);
    const auto revision = ReadU32LE(p + 36);
    const auto dependencies = ReadU32LE(p + 40);
    const auto pixels = ReadU32LE(p + 44);
    DUCT_TRY(ValidateLayout(d.width, d.height, surfaces, pixels));
    if (kHeaderBytes + std::uint64_t{revision} + dependencies * kIdBytes +
            surfaces * kSurfaceBytes + pixels !=
        bytes.size())
        return R::Err(ErrorCode::InvalidData, "DLM0 payload length mismatch",
                      ErrorSubsystem::Resource);

    p += kHeaderBytes;
    d.inputRevision.assign(reinterpret_cast<const char*>(p), revision);
    p += revision;
    d.dependencies.reserve(dependencies);
    for (std::uint32_t i = 0; i < dependencies; ++i, p += kIdBytes)
        d.dependencies.push_back(ReadId<core::AssetId>(p));
    d.surfaces.reserve(surfaces);
    for (std::uint32_t i = 0; i < surfaces; ++i, p += kSurfaceBytes)
        d.surfaces.push_back({ReadId<core::SceneEntityId>(p), ReadId<core::AssetId>(p + 16),
                              ReadId<core::ArtifactId>(p + 32), ReadFloat4LE(p + 48)});
    DUCT_TRY(ValidateSurfaces(d.surfaces));
    DUCT_TRY(ValidatePixels({p, pixels}));
    d.pixels.assign(p, p + pixels);
    return R::Ok(LightmapResource(std::move(d)));
}

} // namespace duct::resource
