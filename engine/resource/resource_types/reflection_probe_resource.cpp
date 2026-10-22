#include "reflection_probe_resource.h"
#include "engine/resource/resource_file_extensions.h"

#include "engine/core/error/assert.h"
#include "engine/core/error/result_macros.h"
#include "engine/resource/resource_types/environment_resource.h"
#include "engine/resource/resource_types/resource_binary_io.h"

#include <bit>
#include <cmath>
#include <limits>

namespace duct::resource {

auto RegisterReflectionProbeAssetKind(AssetKindRegistry& registry) -> Result<void> {
    return registry.Register({asset_kind_ids::kReflectionProbe, "Baked Reflection",
                              std::string(kReflectionProbeFileExtension),
                              std::string(Traits<ReflectionProbeResource>::GetTypeName()),
                              Traits<ReflectionProbeResource>::GetTypeHash(), std::nullopt});
}

namespace {
constexpr std::uint32_t kMagic = 0x4c465244; // DRFL
constexpr std::uint32_t kFormatVersion = 2;
constexpr std::size_t kHeaderBytes = 108;
} // namespace

ReflectionProbeResource::ReflectionProbeResource(ReflectionProbeResourceDesc desc)
    : ReflectionProbeResource(
          std::make_shared<const ReflectionProbeResourceDesc>(std::move(desc))) {}

ReflectionProbeResource::ReflectionProbeResource(ReflectionProbeData data)
    : Resource(Traits<ReflectionProbeResource>::GetTypeHash()), data_(std::move(data)) {
    DUCT_ASSERT(data_, "Reflection probe resource requires immutable data");
}

auto ValidateReflectionProbeVolume(const math::float3& capture, const math::float3& boxMin,
                                   const math::float3& boxMax, float blendDistance)
    -> Result<void> {
    const float c[]{capture.x, capture.y, capture.z};
    const float lo[]{boxMin.x, boxMin.y, boxMin.z};
    const float hi[]{boxMax.x, boxMax.y, boxMax.z};
    for (std::size_t axis = 0; axis < 3; ++axis) {
        if (!std::isfinite(c[axis]) || !std::isfinite(lo[axis]) || !std::isfinite(hi[axis]) ||
            hi[axis] <= lo[axis] || c[axis] < lo[axis] || c[axis] > hi[axis]) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "Reflection probe requires a finite positive world box containing capture",
                ErrorSubsystem::Resource);
        }
    }
    if (!std::isfinite(blendDistance) || blendDistance < 0.0F) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Reflection probe edge transition must be finite and nonnegative",
                                 ErrorSubsystem::Resource);
    }
    return Result<void>::Ok();
}

auto ValidateReflectionProbe(const ReflectionProbeResourceDesc& desc) -> Result<void> {
    DUCT_TRY(ValidateReflectionProbeVolume(desc.capturePosition, desc.boxMin, desc.boxMax,
                                           desc.blendDistance));
    if (desc.probeId.IsNull()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Reflection capture requires a stable probe SceneEntityId",
                                 ErrorSubsystem::Resource);
    }
    if (desc.format != TextureFormat::R16G16B16A16_SFloat &&
        desc.format != TextureFormat::BC6H_UFloat)
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Reflection cube format must be RGBA16F or BC6H UF16",
                                 ErrorSubsystem::Resource);
    DUCT_TRY(ValidateEnvironmentCubeBlob("reflection", desc.size, desc.mipLevels,
                                         desc.pixels.size(), desc.format));
    if (desc.mipLevels != static_cast<std::uint32_t>(std::bit_width(desc.size))) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Reflection cube requires a complete mip chain",
                                 ErrorSubsystem::Resource);
    }
    return Result<void>::Ok();
}

auto WriteReflectionProbeToBytes(const ReflectionProbeResource& probe)
    -> Result<std::vector<std::byte>> {
    using namespace detail;
    const auto& d = probe.GetDesc();
    DUCT_TRY(ValidateReflectionProbe(d));
    const auto max = std::numeric_limits<std::uint32_t>::max();
    if (d.sourceSceneRevision.size() > max || d.sourceAssets.size() > max ||
        d.pixels.size() > max) {
        return Result<std::vector<std::byte>>::Err(ErrorCode::InvalidData,
                                                   "Reflection payload exceeds format limits",
                                                   ErrorSubsystem::Resource);
    }
    std::vector<std::byte> bytes;
    WriteU32LE(bytes, kMagic);
    WriteU32LE(bytes, kFormatVersion);
    WriteU32LE(bytes, d.size);
    WriteU32LE(bytes, d.mipLevels);
    WriteU64LE(bytes, d.probeId.hi);
    WriteU64LE(bytes, d.probeId.lo);
    WriteFloat3LE(bytes, d.capturePosition);
    WriteFloat3LE(bytes, d.boxMin);
    WriteFloat3LE(bytes, d.boxMax);
    WriteU32LE(bytes, std::bit_cast<std::uint32_t>(d.priority));
    WriteFloatLE(bytes, d.blendDistance);
    WriteU64LE(bytes, d.sourceScene.hi);
    WriteU64LE(bytes, d.sourceScene.lo);
    WriteU32LE(bytes, static_cast<std::uint32_t>(d.sourceSceneRevision.size()));
    WriteU32LE(bytes, static_cast<std::uint32_t>(d.sourceAssets.size()));
    WriteU32LE(bytes, static_cast<std::uint32_t>(d.pixels.size()));
    WriteU32LE(bytes, TextureFormatStorageId(d.format));
    const auto revision =
        std::as_bytes(std::span{d.sourceSceneRevision.data(), d.sourceSceneRevision.size()});
    bytes.insert(bytes.end(), revision.begin(), revision.end());
    for (const auto id : d.sourceAssets) {
        WriteU64LE(bytes, id.hi);
        WriteU64LE(bytes, id.lo);
    }
    bytes.insert(bytes.end(), d.pixels.begin(), d.pixels.end());
    return Result<std::vector<std::byte>>::Ok(std::move(bytes));
}

auto Traits<ReflectionProbeResource>::LoadFromBytes(std::span<const std::byte> data)
    -> Result<ReflectionProbeResource> {
    using namespace detail;
    if (data.size() < 8 || ReadU32LE(data.data()) != kMagic) {
        return Result<ReflectionProbeResource>::Err(
            ErrorCode::InvalidData, "Invalid .ductreflection header", ErrorSubsystem::Resource);
    }
    if (ReadU32LE(data.data() + 4) != kFormatVersion) {
        return Result<ReflectionProbeResource>::Err(
            ErrorCode::SchemaVersionMismatch,
            "Unsupported .ductreflection version; regenerate baked lighting",
            ErrorSubsystem::Resource);
    }
    if (data.size() < kHeaderBytes)
        return Result<ReflectionProbeResource>::Err(
            ErrorCode::InvalidData, "Truncated .ductreflection header", ErrorSubsystem::Resource);
    ReflectionProbeResourceDesc d;
    const auto* p = data.data();
    d.size = ReadU32LE(p + 8);
    d.mipLevels = ReadU32LE(p + 12);
    d.probeId = {ReadU64LE(p + 16), ReadU64LE(p + 24)};
    d.capturePosition = ReadFloat3LE(p + 32);
    d.boxMin = ReadFloat3LE(p + 44);
    d.boxMax = ReadFloat3LE(p + 56);
    d.priority = std::bit_cast<std::int32_t>(ReadU32LE(p + 68));
    d.blendDistance = ReadFloatLE(p + 72);
    d.sourceScene = {ReadU64LE(p + 76), ReadU64LE(p + 84)};
    const std::uint64_t revisionBytes = ReadU32LE(p + 92);
    const std::uint64_t assets = ReadU32LE(p + 96);
    const std::uint64_t pixels = ReadU32LE(p + 100);
    if (kHeaderBytes + revisionBytes + assets * 16 + pixels != data.size()) {
        return Result<ReflectionProbeResource>::Err(
            ErrorCode::InvalidData, "Reflection payload length mismatch", ErrorSubsystem::Resource);
    }
    d.format = TextureFormatFromStorageId(ReadU32LE(p + 104));
    std::size_t offset = kHeaderBytes;
    d.sourceSceneRevision.assign(reinterpret_cast<const char*>(p + offset),
                                 static_cast<std::size_t>(revisionBytes));
    offset += static_cast<std::size_t>(revisionBytes);
    for (std::uint64_t i = 0; i < assets; ++i, offset += 16) {
        d.sourceAssets.push_back({ReadU64LE(p + offset), ReadU64LE(p + offset + 8)});
    }
    d.pixels.assign(data.begin() + static_cast<std::ptrdiff_t>(offset), data.end());
    DUCT_TRY(ValidateReflectionProbe(d));
    return Result<ReflectionProbeResource>::Ok(ReflectionProbeResource(std::move(d)));
}

} // namespace duct::resource
