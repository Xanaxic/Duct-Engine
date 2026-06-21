#include "engine/resource/resource_types/environment_resource.h"

#include "engine/core/error/error_code.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>
#include <limits>
#include <optional>
#include <string>
#include <utility>

namespace {

static_assert(std::endian::native == std::endian::little,
              "ductenv v1 requires little-endian platform");

constexpr std::uint32_t kMagicDENV = 0x564E4544; // "DENV" in little-endian
constexpr std::uint32_t kVersionV1 = 1;
constexpr std::size_t kHeaderSize = 52;
constexpr std::size_t kRgba16fBytesPerTexel = 8;

void WriteU32LE(std::vector<std::byte>& out, std::uint32_t value) {
    out.push_back(static_cast<std::byte>(value & 0xFFU));
    out.push_back(static_cast<std::byte>((value >> 8U) & 0xFFU));
    out.push_back(static_cast<std::byte>((value >> 16U) & 0xFFU));
    out.push_back(static_cast<std::byte>((value >> 24U) & 0xFFU));
}

[[nodiscard]] auto ReadU32LE(const std::byte* data) noexcept -> std::uint32_t {
    return static_cast<std::uint32_t>(data[0]) | (static_cast<std::uint32_t>(data[1]) << 8U) |
           (static_cast<std::uint32_t>(data[2]) << 16U) |
           (static_cast<std::uint32_t>(data[3]) << 24U);
}

[[nodiscard]] auto CheckedMul(std::size_t lhs, std::size_t rhs) noexcept
    -> std::optional<std::size_t> {
    if (lhs != 0U && rhs > std::numeric_limits<std::size_t>::max() / lhs) {
        return std::nullopt;
    }
    return lhs * rhs;
}

[[nodiscard]] auto MaxMipLevels(std::uint32_t size) noexcept -> std::uint32_t {
    std::uint32_t levels = 0;
    do {
        ++levels;
        size >>= 1U;
    } while (size > 0U);
    return levels;
}

[[nodiscard]] auto MipChainTexelCount(std::uint32_t size, std::uint32_t mipLevels) noexcept
    -> std::optional<std::size_t> {
    std::size_t total = 0;
    for (std::uint32_t mip = 0; mip < mipLevels; ++mip) {
        const std::uint32_t extent = std::max(1U, size >> mip);
        const auto rowTexels =
            CheckedMul(static_cast<std::size_t>(extent), static_cast<std::size_t>(extent));
        if (!rowTexels.has_value() ||
            *rowTexels > std::numeric_limits<std::size_t>::max() - total) {
            return std::nullopt;
        }
        total += *rowTexels;
    }
    return total;
}

[[nodiscard]] auto ExpectedCubeByteSize(std::uint32_t size, std::uint32_t mipLevels) noexcept
    -> std::optional<std::size_t> {
    const auto texels = MipChainTexelCount(size, mipLevels);
    if (!texels.has_value()) {
        return std::nullopt;
    }
    const auto faceBytes = CheckedMul(*texels, kRgba16fBytesPerTexel);
    if (!faceBytes.has_value()) {
        return std::nullopt;
    }
    return CheckedMul(6U, *faceBytes);
}

[[nodiscard]] auto ToU32Size(std::size_t size, const char* label) -> duct::Result<std::uint32_t> {
    if (size > std::numeric_limits<std::uint32_t>::max()) {
        return duct::Result<std::uint32_t>::Err(duct::ErrorCode::InvalidData,
                                                std::string(label) + " exceeds u32 range");
    }
    return duct::Result<std::uint32_t>::Ok(static_cast<std::uint32_t>(size));
}

[[nodiscard]] auto ValidateCubeBlob(const char* label, std::uint32_t size, std::uint32_t mipLevels,
                                    std::size_t byteSize) -> duct::Result<void> {
    if (size == 0U) {
        return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                       std::string(label) + " size must be non-zero");
    }
    if (mipLevels == 0U) {
        return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                       std::string(label) + " mipLevels must be non-zero");
    }
    if (mipLevels > MaxMipLevels(size)) {
        return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                       std::string(label) + " mipLevels exceed texture size");
    }
    const auto expectedBytes = ExpectedCubeByteSize(size, mipLevels);
    if (!expectedBytes.has_value()) {
        return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                       std::string(label) + " byte size overflow");
    }
    if (byteSize != *expectedBytes) {
        return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                       std::string(label) + " pixel byte size mismatch: have " +
                                           std::to_string(byteSize) + ", expected " +
                                           std::to_string(*expectedBytes));
    }
    return duct::Result<void>::Ok();
}

} // namespace

namespace duct::resource {

EnvironmentResource::EnvironmentResource()
    : ResourceBase(ResourceTypeHash("duct.resource.EnvironmentResource")) {}

EnvironmentResource::EnvironmentResource(EnvironmentResourceDesc desc)
    : ResourceBase(ResourceTypeHash("duct.resource.EnvironmentResource")),
      envCubemapSize_(desc.envCubemapSize), envCubemapMipLevels_(desc.envCubemapMipLevels),
      irradianceSize_(desc.irradianceSize), prefilterSize_(desc.prefilterSize),
      prefilterMipLevels_(desc.prefilterMipLevels), maxPrefilterLod_(desc.maxPrefilterLod),
      envCubemapPixels_(std::move(desc.envCubemapPixels)),
      irradiancePixels_(std::move(desc.irradiancePixels)),
      prefilterPixels_(std::move(desc.prefilterPixels)) {}

auto EnvironmentResource::GetEnvCubemapSize() const noexcept -> std::uint32_t {
    return envCubemapSize_;
}

auto EnvironmentResource::GetEnvCubemapMipLevels() const noexcept -> std::uint32_t {
    return envCubemapMipLevels_;
}

auto EnvironmentResource::GetIrradianceSize() const noexcept -> std::uint32_t {
    return irradianceSize_;
}

auto EnvironmentResource::GetPrefilterSize() const noexcept -> std::uint32_t {
    return prefilterSize_;
}

auto EnvironmentResource::GetPrefilterMipLevels() const noexcept -> std::uint32_t {
    return prefilterMipLevels_;
}

auto EnvironmentResource::GetMaxPrefilterLod() const noexcept -> float {
    return maxPrefilterLod_;
}

auto EnvironmentResource::GetEnvCubemapData() const noexcept -> std::span<const std::byte> {
    return envCubemapPixels_;
}

auto EnvironmentResource::GetIrradianceData() const noexcept -> std::span<const std::byte> {
    return irradiancePixels_;
}

auto EnvironmentResource::GetPrefilterData() const noexcept -> std::span<const std::byte> {
    return prefilterPixels_;
}

auto ValidateEnvironmentResourceDesc(const EnvironmentResourceDesc& desc) -> Result<void> {
    auto envResult = ValidateCubeBlob("envCubemap", desc.envCubemapSize, desc.envCubemapMipLevels,
                                      desc.envCubemapPixels.size());
    if (envResult.IsErr()) {
        return envResult;
    }

    auto irradianceResult =
        ValidateCubeBlob("irradiance", desc.irradianceSize, 1, desc.irradiancePixels.size());
    if (irradianceResult.IsErr()) {
        return irradianceResult;
    }

    auto prefilterResult = ValidateCubeBlob("prefilter", desc.prefilterSize,
                                            desc.prefilterMipLevels, desc.prefilterPixels.size());
    if (prefilterResult.IsErr()) {
        return prefilterResult;
    }

    if (!std::isfinite(desc.maxPrefilterLod) || desc.maxPrefilterLod < 0.0F ||
        desc.maxPrefilterLod > static_cast<float>(desc.prefilterMipLevels - 1U)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "maxPrefilterLod must be finite and within prefilter mip range");
    }

    return Result<void>::Ok();
}

auto CreateEnvironmentResource(EnvironmentResourceDesc desc) -> Result<EnvironmentResource> {
    auto validation = ValidateEnvironmentResourceDesc(desc);
    if (validation.IsErr()) {
        return Result<EnvironmentResource>::Err(validation.GetError(),
                                                std::string(validation.GetMessage()));
    }
    return Result<EnvironmentResource>::Ok(EnvironmentResource(std::move(desc)));
}

auto WriteEnvironmentToBytes(const EnvironmentResource& environment)
    -> Result<std::vector<std::byte>> {
    EnvironmentResourceDesc desc;
    desc.envCubemapSize = environment.GetEnvCubemapSize();
    desc.envCubemapMipLevels = environment.GetEnvCubemapMipLevels();
    desc.irradianceSize = environment.GetIrradianceSize();
    desc.prefilterSize = environment.GetPrefilterSize();
    desc.prefilterMipLevels = environment.GetPrefilterMipLevels();
    desc.maxPrefilterLod = environment.GetMaxPrefilterLod();
    desc.envCubemapPixels.assign(environment.GetEnvCubemapData().begin(),
                                 environment.GetEnvCubemapData().end());
    desc.irradiancePixels.assign(environment.GetIrradianceData().begin(),
                                 environment.GetIrradianceData().end());
    desc.prefilterPixels.assign(environment.GetPrefilterData().begin(),
                                environment.GetPrefilterData().end());

    auto validation = ValidateEnvironmentResourceDesc(desc);
    if (validation.IsErr()) {
        return Result<std::vector<std::byte>>::Err(validation.GetError(),
                                                   std::string(validation.GetMessage()));
    }

    auto envBytes = ToU32Size(environment.GetEnvCubemapData().size(), "envCubemap");
    if (envBytes.IsErr()) {
        return Result<std::vector<std::byte>>::Err(envBytes.GetError(),
                                                   std::string(envBytes.GetMessage()));
    }
    auto irradianceBytes = ToU32Size(environment.GetIrradianceData().size(), "irradiance");
    if (irradianceBytes.IsErr()) {
        return Result<std::vector<std::byte>>::Err(irradianceBytes.GetError(),
                                                   std::string(irradianceBytes.GetMessage()));
    }
    auto prefilterBytes = ToU32Size(environment.GetPrefilterData().size(), "prefilter");
    if (prefilterBytes.IsErr()) {
        return Result<std::vector<std::byte>>::Err(prefilterBytes.GetError(),
                                                   std::string(prefilterBytes.GetMessage()));
    }

    std::vector<std::byte> out;
    out.reserve(kHeaderSize + environment.GetEnvCubemapData().size() +
                environment.GetIrradianceData().size() + environment.GetPrefilterData().size());
    WriteU32LE(out, kMagicDENV);
    WriteU32LE(out, kVersionV1);
    WriteU32LE(out, 0); // flags
    WriteU32LE(out, environment.GetEnvCubemapSize());
    WriteU32LE(out, environment.GetEnvCubemapMipLevels());
    WriteU32LE(out, environment.GetIrradianceSize());
    WriteU32LE(out, environment.GetPrefilterSize());
    WriteU32LE(out, environment.GetPrefilterMipLevels());
    WriteU32LE(out, std::bit_cast<std::uint32_t>(environment.GetMaxPrefilterLod()));
    WriteU32LE(out, envBytes.Unwrap());
    WriteU32LE(out, irradianceBytes.Unwrap());
    WriteU32LE(out, prefilterBytes.Unwrap());
    WriteU32LE(out, 0); // reserved
    out.insert(out.end(), environment.GetEnvCubemapData().begin(),
               environment.GetEnvCubemapData().end());
    out.insert(out.end(), environment.GetIrradianceData().begin(),
               environment.GetIrradianceData().end());
    out.insert(out.end(), environment.GetPrefilterData().begin(),
               environment.GetPrefilterData().end());
    return Result<std::vector<std::byte>>::Ok(std::move(out));
}

} // namespace duct::resource

auto duct::resource::ResourceTraits<duct::resource::EnvironmentResource>::LoadFromBytes(
    std::span<const std::byte> data) -> duct::Result<duct::resource::EnvironmentResource> {
    using namespace duct::resource;

    if (data.size() < kHeaderSize) {
        return duct::Result<EnvironmentResource>::Err(
            duct::ErrorCode::InvalidData,
            "Data too small for .ductenv header (got " + std::to_string(data.size()) +
                " bytes, need >= " + std::to_string(kHeaderSize) + ")");
    }

    const std::byte* ptr = data.data();
    const std::uint32_t magic = ReadU32LE(ptr);
    if (magic != kMagicDENV) {
        return duct::Result<EnvironmentResource>::Err(duct::ErrorCode::InvalidData,
                                                      "Bad .ductenv magic");
    }
    ptr += 4;

    const std::uint32_t version = ReadU32LE(ptr);
    if (version != kVersionV1) {
        return duct::Result<EnvironmentResource>::Err(duct::ErrorCode::SchemaVersionMismatch,
                                                      "Unsupported .ductenv version");
    }
    ptr += 4;

    const std::uint32_t flags = ReadU32LE(ptr);
    if (flags != 0U) {
        return duct::Result<EnvironmentResource>::Err(duct::ErrorCode::InvalidData,
                                                      "Non-zero .ductenv flags");
    }
    ptr += 4;

    EnvironmentResourceDesc desc;
    desc.envCubemapSize = ReadU32LE(ptr);
    ptr += 4;
    desc.envCubemapMipLevels = ReadU32LE(ptr);
    ptr += 4;
    desc.irradianceSize = ReadU32LE(ptr);
    ptr += 4;
    desc.prefilterSize = ReadU32LE(ptr);
    ptr += 4;
    desc.prefilterMipLevels = ReadU32LE(ptr);
    ptr += 4;
    const auto maxPrefilterBits = ReadU32LE(ptr);
    desc.maxPrefilterLod = std::bit_cast<float>(maxPrefilterBits);
    ptr += 4;
    const std::uint32_t envBytes = ReadU32LE(ptr);
    ptr += 4;
    const std::uint32_t irradianceBytes = ReadU32LE(ptr);
    ptr += 4;
    const std::uint32_t prefilterBytes = ReadU32LE(ptr);
    ptr += 4;
    const std::uint32_t reserved = ReadU32LE(ptr);
    if (reserved != 0U) {
        return duct::Result<EnvironmentResource>::Err(duct::ErrorCode::InvalidData,
                                                      "Non-zero .ductenv reserved field");
    }
    ptr += 4;

    const std::size_t payloadBytes = static_cast<std::size_t>(envBytes) +
                                     static_cast<std::size_t>(irradianceBytes) +
                                     static_cast<std::size_t>(prefilterBytes);
    if (data.size() != kHeaderSize + payloadBytes) {
        return duct::Result<EnvironmentResource>::Err(
            duct::ErrorCode::InvalidData, ".ductenv size mismatch: have " +
                                              std::to_string(data.size()) + ", expected " +
                                              std::to_string(kHeaderSize + payloadBytes));
    }

    desc.envCubemapPixels.assign(ptr, ptr + envBytes);
    ptr += envBytes;
    desc.irradiancePixels.assign(ptr, ptr + irradianceBytes);
    ptr += irradianceBytes;
    desc.prefilterPixels.assign(ptr, ptr + prefilterBytes);

    auto resource = CreateEnvironmentResource(std::move(desc));
    if (resource.IsErr()) {
        return duct::Result<EnvironmentResource>::Err(resource.GetError(),
                                                      std::string(resource.GetMessage()));
    }
    return resource;
}
