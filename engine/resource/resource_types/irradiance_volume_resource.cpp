#include "irradiance_volume_resource.h"

#include "engine/core/error/assert.h"
#include "engine/core/error/result_macros.h"
#include "engine/core/hash/sha256.h"
#include "engine/core/math/packing.h"
#include "engine/resource/resource_file_extensions.h"
#include "engine/resource/resource_types/resource_binary_io.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

namespace duct::resource {
namespace {
constexpr std::uint32_t kMagic = 0x56524944; // DIRV
constexpr std::size_t kHeaderBytes = 100;
auto ValidBounds(const math::AABB& bounds) -> bool {
    return math::IsFinite(bounds.min) && math::IsFinite(bounds.max) &&
           bounds.max.x > bounds.min.x && bounds.max.y > bounds.min.y &&
           bounds.max.z > bounds.min.z;
}
auto WriteMetadata(const IrradianceVolumeResourceDesc& d) -> std::vector<std::byte> {
    using namespace detail;
    std::vector<std::byte> bytes;
    WriteU32LE(bytes, kMagic);
    WriteU32LE(bytes, kIrradianceVolumeFormatVersion);
    WriteU64LE(bytes, d.volumeId.hi);
    WriteU64LE(bytes, d.volumeId.lo);
    WriteFloat3LE(bytes, d.grid.bounds.min);
    WriteFloat3LE(bytes, d.grid.bounds.max);
    for (auto n : d.grid.counts)
        WriteU32LE(bytes, n);
    WriteFloatLE(bytes, d.maxDistance);
    WriteU64LE(bytes, d.sourceScene.hi);
    WriteU64LE(bytes, d.sourceScene.lo);
    WriteU32LE(bytes, static_cast<std::uint32_t>(d.sourceSceneRevision.size()));
    WriteU32LE(bytes, static_cast<std::uint32_t>(d.sourceAssets.size()));
    WriteU32LE(bytes, static_cast<std::uint32_t>(d.irradiance.size()));
    WriteU32LE(bytes, static_cast<std::uint32_t>(d.geometry.size()));
    WriteU32LE(bytes, static_cast<std::uint32_t>(d.probeData.size()));
    const auto revision =
        std::as_bytes(std::span{d.sourceSceneRevision.data(), d.sourceSceneRevision.size()});
    bytes.insert(bytes.end(), revision.begin(), revision.end());
    for (auto id : d.sourceAssets) {
        WriteU64LE(bytes, id.hi);
        WriteU64LE(bytes, id.lo);
    }
    return bytes;
}
auto ContentIdentity(const IrradianceVolumeResourceDesc& d) -> std::string {
    const auto metadata = WriteMetadata(d);
    core::Sha256Hasher hash;
    hash.Update(metadata);
    hash.Update(d.irradiance);
    hash.Update(d.geometry);
    hash.Update(d.probeData);
    return core::FormatSha256Hex(hash.Digest());
}
} // namespace

auto IrradianceGrid::ProbeCount() const noexcept -> std::uint64_t {
    return static_cast<std::uint64_t>(counts[0]) * counts[1] * counts[2];
}
auto IrradianceGrid::Spacing() const noexcept -> math::float3 {
    const auto extent = bounds.max - bounds.min;
    return {extent.x / counts[0], extent.y / counts[1], extent.z / counts[2]};
}
auto IrradianceGrid::MaxDistance() const noexcept -> float {
    return 1.5F * math::Length(Spacing());
}
auto IrradianceGrid::SurfaceBias() const noexcept -> float {
    const auto s = Spacing();
    return .1F * std::min({s.x, s.y, s.z});
}
auto IrradianceGrid::Index(std::uint32_t x, std::uint32_t y, std::uint32_t z) const noexcept
    -> std::uint32_t {
    DUCT_ASSERT(x < counts[0] && y < counts[1] && z < counts[2],
                "Irradiance grid index out of range");
    return x + counts[0] * (y + counts[1] * z);
}
auto IrradianceGrid::Position(std::uint32_t index) const noexcept -> math::float3 {
    DUCT_ASSERT(index < ProbeCount(), "Irradiance probe index out of range");
    const auto x = index % counts[0], y = index / counts[0] % counts[1];
    const auto z = index / (counts[0] * counts[1]);
    const auto p = Spacing();
    return {bounds.min.x + p.x * (x + .5F), bounds.min.y + p.y * (y + .5F),
            bounds.min.z + p.z * (z + .5F)};
}

auto IrradianceGrid::SkyProbeCount() const noexcept -> std::uint32_t {
    return (counts[0] + 2) * (counts[1] + 2) * (counts[2] + 2);
}

auto IrradianceGrid::SkyIndex(std::uint32_t index) const noexcept -> std::uint32_t {
    DUCT_ASSERT(index < ProbeCount(), "Irradiance probe index out of range");
    const auto x = index % counts[0], y = index / counts[0] % counts[1];
    const auto z = index / (counts[0] * counts[1]);
    return x + 1 + (counts[0] + 2) * (y + 1 + (counts[1] + 2) * (z + 1));
}

auto IrradianceGrid::IrradianceIndex(std::uint32_t index) const noexcept
    -> std::optional<std::uint32_t> {
    DUCT_ASSERT(index < SkyProbeCount(), "Sky sample index out of range");
    const auto x = index % (counts[0] + 2), y = index / (counts[0] + 2) % (counts[1] + 2);
    const auto z = index / ((counts[0] + 2) * (counts[1] + 2));
    if (x == 0 || y == 0 || z == 0 || x > counts[0] || y > counts[1] || z > counts[2])
        return std::nullopt;
    return Index(x - 1, y - 1, z - 1);
}

auto IrradianceGrid::SkyPosition(std::uint32_t index) const noexcept -> math::float3 {
    DUCT_ASSERT(index < SkyProbeCount(), "Sky sample index out of range");
    const auto x = index % (counts[0] + 2), y = index / (counts[0] + 2) % (counts[1] + 2);
    const auto z = index / ((counts[0] + 2) * (counts[1] + 2));
    const auto p = Spacing();
    return {bounds.min.x + p.x * (float(x) - .5F), bounds.min.y + p.y * (float(y) - .5F),
            bounds.min.z + p.z * (float(z) - .5F)};
}
auto MakeIrradianceGrid(const math::AABB& bounds, float spacing) -> Result<IrradianceGrid> {
    if (!ValidBounds(bounds) || !std::isfinite(spacing) || spacing < kIrradianceSpacingMin ||
        spacing > kIrradianceSpacingMax)
        return Result<IrradianceGrid>::Err(
            ErrorCode::InvalidData,
            "Irradiance volume needs a finite positive box and spacing in [0.25, 8] m",
            ErrorSubsystem::Resource);
    return MakeIrradianceGrid(bounds, math::float3{spacing, spacing, spacing});
}
auto MakeIrradianceGrid(const math::AABB& bounds, math::float3 spacing) -> Result<IrradianceGrid> {
    const std::array steps{spacing.x, spacing.y, spacing.z};
    if (!ValidBounds(bounds) ||
        std::ranges::any_of(steps, [](float value) { return !std::isfinite(value) || value <= 0; }))
        return Result<IrradianceGrid>::Err(ErrorCode::InvalidData,
                                           "Irradiance axis spacing must be finite and positive",
                                           ErrorSubsystem::Resource);
    IrradianceGrid grid{.bounds = bounds};
    const double extent[]{double(bounds.max.x) - bounds.min.x, double(bounds.max.y) - bounds.min.y,
                          double(bounds.max.z) - bounds.min.z};
    for (std::size_t axis = 0; axis < 3; ++axis) {
        const double count = std::max(1.0, std::ceil(extent[axis] / steps[axis]));
        if (count > kIrradianceProbeLimit)
            return Result<IrradianceGrid>::Err(ErrorCode::InvalidData,
                                               "Irradiance probe count exceeds 32,768",
                                               ErrorSubsystem::Resource);
        grid.counts[axis] = static_cast<std::uint32_t>(count);
    }
    return Result<IrradianceGrid>::Ok(grid);
}
auto ValidateIrradianceGrid(const IrradianceGrid& grid) -> Result<void> {
    if (!ValidBounds(grid.bounds) ||
        std::ranges::any_of(grid.counts, [](auto n) { return n < 1 || n > kIrradianceProbeLimit; }))
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Invalid irradiance grid bounds or axis count",
                                 ErrorSubsystem::Resource);
    if (!std::isfinite(grid.MaxDistance()) || grid.MaxDistance() <= 0)
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Irradiance grid spacing must be finite and positive",
                                 ErrorSubsystem::Resource);
    if (grid.ProbeCount() > kIrradianceProbeLimit)
        return Result<void>::Err(ErrorCode::InvalidData, "Irradiance probe count exceeds 32,768",
                                 ErrorSubsystem::Resource);
    return Result<void>::Ok();
}
auto MakeIrradianceAtlasLayout(std::uint32_t probeCount) noexcept -> IrradianceAtlasLayout {
    DUCT_ASSERT(probeCount > 0, "Atlas requires samples");
    const auto columns = static_cast<std::uint32_t>(std::ceil(std::sqrt(double(probeCount))));
    return {columns, (probeCount + columns - 1) / columns};
}

auto MakeIrradianceGeometryLayout(const IrradianceGrid& grid) noexcept -> IrradianceAtlasLayout {
    const auto count = grid.SkyProbeCount();
    const auto columns = static_cast<std::uint32_t>(std::ceil(
        std::sqrt(double(count) * kIrradianceGeometryTileHeight / kIrradianceGeometryTileWidth)));
    return {columns, (count + columns - 1) / columns};
}
auto IrradianceBorderSource(std::uint32_t x, std::uint32_t y, std::uint32_t innerSize) noexcept
    -> std::array<std::uint32_t, 2> {
    const auto end = innerSize + 1;
    DUCT_ASSERT(x <= end && y <= end && innerSize > 0, "Octahedral tile coordinate out of range");
    const bool borderX = x == 0 || x == end, borderY = y == 0 || y == end;
    if (borderX && borderY)
        return {x == 0 ? innerSize : 1, y == 0 ? innerSize : 1};
    if (borderX)
        return {x == 0 ? 1 : innerSize, end - y};
    if (borderY)
        return {end - x, y == 0 ? 1 : innerSize};
    return {x, y};
}

IrradianceVolumeContent::IrradianceVolumeContent(IrradianceVolumeResourceDesc desc)
    : description(std::move(desc)), contentIdentity(ContentIdentity(description)) {}

IrradianceVolumeResource::IrradianceVolumeResource(IrradianceVolumeResourceDesc desc)
    : IrradianceVolumeResource(std::make_shared<const IrradianceVolumeContent>(std::move(desc))) {}
IrradianceVolumeResource::IrradianceVolumeResource(IrradianceVolumeData data)
    : Resource(Traits<IrradianceVolumeResource>::GetTypeHash()), data_(std::move(data)) {
    DUCT_ASSERT(data_, "Irradiance volume requires immutable data");
}
auto RegisterIrradianceVolumeAssetKind(AssetKindRegistry& registry) -> Result<void> {
    return registry.Register({asset_kind_ids::kIrradianceVolume, "Baked Irradiance",
                              std::string(kIrradianceVolumeFileExtension),
                              std::string(Traits<IrradianceVolumeResource>::GetTypeName()),
                              Traits<IrradianceVolumeResource>::GetTypeHash(), std::nullopt});
}
namespace {
auto ValidateMetadata(const IrradianceVolumeResourceDesc& d, std::uint64_t irradianceBytes,
                      std::uint64_t geometryBytes, std::uint64_t probeBytes) -> Result<void> {
    DUCT_TRY(ValidateIrradianceGrid(d.grid));
    if (d.volumeId.IsNull() || !std::isfinite(d.maxDistance) || d.maxDistance <= 0 ||
        std::abs(d.maxDistance - d.grid.MaxDistance()) > d.grid.MaxDistance() * 1e-5F)
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Invalid irradiance volume identity or Dmax",
                                 ErrorSubsystem::Resource);
    const auto layout = MakeIrradianceAtlasLayout(static_cast<std::uint32_t>(d.grid.ProbeCount()));
    const auto geometry = MakeIrradianceGeometryLayout(d.grid);
    if (irradianceBytes !=
            std::size_t(layout.SlotCount()) * kIrradianceTileSize * kIrradianceTileSize * 8 ||
        geometryBytes != std::size_t(geometry.SlotCount()) * kIrradianceGeometryTileWidth *
                             kIrradianceGeometryTileHeight * 4 ||
        probeBytes != std::size_t(geometry.SlotCount()) * 8)
        return Result<void>::Err(ErrorCode::InvalidData, "Irradiance atlas byte count mismatch",
                                 ErrorSubsystem::Resource);
    return Result<void>::Ok();
}
auto ValidatePixels(std::span<const std::byte> irradiance, std::span<const std::byte> geometry,
                    std::span<const std::byte> probes) -> Result<void> {
    enum class Pixels { Energy, Geometry, ProbeData };
    for (const auto& [bytes, kind] :
         {std::pair{irradiance, Pixels::Energy}, std::pair{geometry, Pixels::Geometry},
          std::pair{probes, Pixels::ProbeData}})
        for (std::size_t i = 0; i < bytes.size(); i += 2) {
            const auto bits = std::uint16_t(std::to_integer<unsigned>(bytes[i]) |
                                            (std::to_integer<unsigned>(bytes[i + 1]) << 8));
            const float value = math::HalfBitsToFloat(bits);
            if (!std::isfinite(value) || (kind == Pixels::Geometry && (value < 0 || value > 1)) ||
                (kind == Pixels::Energy && i % 8 == 6 && value != 1) ||
                (kind == Pixels::ProbeData && i % 8 == 6 && value != 0 && value != 1))
                return Result<void>::Err(ErrorCode::InvalidData,
                                         "Irradiance data has invalid FP16, energy alpha, validity "
                                         "or geometric visibility values",
                                         ErrorSubsystem::Resource);
        }
    return Result<void>::Ok();
}
} // namespace

auto ValidateIrradianceVolume(const IrradianceVolumeResourceDesc& d) -> Result<void> {
    DUCT_TRY(ValidateMetadata(d, d.irradiance.size(), d.geometry.size(), d.probeData.size()));
    return ValidatePixels(d.irradiance, d.geometry, d.probeData);
}

auto WriteIrradianceVolumeToBytes(const IrradianceVolumeResource& volume)
    -> Result<std::vector<std::byte>> {
    using namespace detail;
    const auto& d = volume.GetDesc();
    DUCT_TRY(ValidateIrradianceVolume(d));
    if (d.sourceSceneRevision.size() > std::numeric_limits<std::uint32_t>::max() ||
        d.sourceAssets.size() > std::numeric_limits<std::uint32_t>::max())
        return Result<std::vector<std::byte>>::Err(ErrorCode::InvalidData,
                                                   "Irradiance provenance exceeds format limits",
                                                   ErrorSubsystem::Resource);
    auto bytes = WriteMetadata(d);
    bytes.reserve(bytes.size() + d.irradiance.size() + d.geometry.size() + d.probeData.size());
    bytes.insert(bytes.end(), d.irradiance.begin(), d.irradiance.end());
    bytes.insert(bytes.end(), d.geometry.begin(), d.geometry.end());
    bytes.insert(bytes.end(), d.probeData.begin(), d.probeData.end());
    return Result<std::vector<std::byte>>::Ok(std::move(bytes));
}
auto Traits<IrradianceVolumeResource>::LoadFromBytes(std::span<const std::byte> data)
    -> Result<IrradianceVolumeResource> {
    using namespace detail;
    if (data.size() < 8 || ReadU32LE(data.data()) != kMagic)
        return Result<IrradianceVolumeResource>::Err(
            ErrorCode::InvalidData, "Invalid .ductirradiance header", ErrorSubsystem::Resource);
    if (ReadU32LE(data.data() + 4) != kIrradianceVolumeFormatVersion)
        return Result<IrradianceVolumeResource>::Err(
            ErrorCode::SchemaVersionMismatch,
            "Unsupported .ductirradiance version; regenerate baked lighting",
            ErrorSubsystem::Resource);
    if (data.size() < kHeaderBytes)
        return Result<IrradianceVolumeResource>::Err(
            ErrorCode::InvalidData, "Truncated .ductirradiance header", ErrorSubsystem::Resource);
    const auto* p = data.data();
    const std::uint64_t revision = ReadU32LE(p + 80), assets = ReadU32LE(p + 84);
    const std::uint64_t irradiance = ReadU32LE(p + 88), geometry = ReadU32LE(p + 92);
    const std::uint64_t probes = ReadU32LE(p + 96);
    if (kHeaderBytes + revision + assets * 16 + irradiance + geometry + probes != data.size())
        return Result<IrradianceVolumeResource>::Err(
            ErrorCode::InvalidData, "Irradiance payload length mismatch", ErrorSubsystem::Resource);
    IrradianceVolumeResourceDesc d;
    d.volumeId = {ReadU64LE(p + 8), ReadU64LE(p + 16)};
    d.grid.bounds = {ReadFloat3LE(p + 24), ReadFloat3LE(p + 36)};
    d.grid.counts = {ReadU32LE(p + 48), ReadU32LE(p + 52), ReadU32LE(p + 56)};
    d.maxDistance = ReadFloatLE(p + 60);
    d.sourceScene = {ReadU64LE(p + 64), ReadU64LE(p + 72)};
    DUCT_TRY(ValidateMetadata(d, irradiance, geometry, probes));
    std::size_t offset = kHeaderBytes;
    d.sourceSceneRevision.assign(reinterpret_cast<const char*>(p + offset),
                                 static_cast<std::size_t>(revision));
    offset += static_cast<std::size_t>(revision);
    for (std::uint64_t i = 0; i < assets; ++i, offset += 16)
        d.sourceAssets.push_back({ReadU64LE(p + offset), ReadU64LE(p + offset + 8)});
    d.irradiance.assign(data.begin() + offset, data.begin() + offset + irradiance);
    offset += static_cast<std::size_t>(irradiance);
    d.geometry.assign(data.begin() + offset, data.begin() + offset + geometry);
    offset += static_cast<std::size_t>(geometry);
    d.probeData.assign(data.begin() + offset, data.end());
    DUCT_TRY(ValidatePixels(d.irradiance, d.geometry, d.probeData));
    return Result<IrradianceVolumeResource>::Ok(IrradianceVolumeResource(std::move(d)));
}
} // namespace duct::resource
