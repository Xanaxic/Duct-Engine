#include "engine/resource/resource_types/environment_resource.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/resource/resource_types/resource_binary_io.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <limits>
#include <optional>
#include <string>
#include <utility>

namespace {

using duct::resource::detail::ReadU32LE;
using duct::resource::detail::WriteU32LE;

constexpr std::uint32_t kMagicDENV = 0x564E4544; // "DENV" in little-endian
constexpr std::uint32_t kFormatVersion = 2;
constexpr std::size_t kHeaderSize = 64;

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

[[nodiscard]] auto ExpectedCubeByteSize(std::uint32_t size, std::uint32_t mipLevels,
                                        duct::resource::TextureFormat format) noexcept
    -> std::optional<std::size_t> {
    const auto block = duct::resource::TextureFormatBlockLayout(format);
    std::size_t faceBytes = 0;
    for (std::uint32_t mip = 0; mip < mipLevels; ++mip) {
        const auto extent = std::max(1U, size >> mip);
        const auto bytes = CheckedMul(block.RowBytes(extent), block.Rows(extent));
        if (!bytes || *bytes > std::numeric_limits<std::size_t>::max() - faceBytes)
            return std::nullopt;
        faceBytes += *bytes;
    }
    return CheckedMul(6U, faceBytes);
}

[[nodiscard]] auto ToU32Size(std::size_t size, const char* label) -> duct::Result<std::uint32_t> {
    if (size > std::numeric_limits<std::uint32_t>::max()) {
        return duct::Result<std::uint32_t>::Err(duct::ErrorCode::InvalidData,
                                                std::string(label) + " exceeds u32 range",
                                                duct::ErrorSubsystem::Resource);
    }
    return duct::Result<std::uint32_t>::Ok(static_cast<std::uint32_t>(size));
}

} // namespace

namespace duct::resource {

[[nodiscard]] auto ValidateEnvironmentCubeBlob(std::string_view label, std::uint32_t size,
                                               std::uint32_t mipLevels, std::size_t byteSize,
                                               TextureFormat format) -> duct::Result<void> {
    if (format != TextureFormat::R16G16B16A16_SFloat && format != TextureFormat::BC6H_UFloat) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 std::string(label) + " requires RGBA16F or BC6H UF16",
                                 ErrorSubsystem::Resource);
    }
    if (size == 0U) {
        return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                       std::string(label) + " size must be non-zero",
                                       duct::ErrorSubsystem::Resource);
    }
    if (mipLevels == 0U) {
        return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                       std::string(label) + " mipLevels must be non-zero",
                                       duct::ErrorSubsystem::Resource);
    }
    if (mipLevels > MaxMipLevels(size)) {
        return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                       std::string(label) + " mipLevels exceed texture size",
                                       duct::ErrorSubsystem::Resource);
    }
    const auto expectedBytes = ExpectedCubeByteSize(size, mipLevels, format);
    if (!expectedBytes.has_value()) {
        return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                       std::string(label) + " byte size overflow",
                                       duct::ErrorSubsystem::Resource);
    }
    if (byteSize != *expectedBytes) {
        return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                       std::string(label) + " pixel byte size mismatch: have " +
                                           std::to_string(byteSize) + ", expected " +
                                           std::to_string(*expectedBytes),
                                       duct::ErrorSubsystem::Resource);
    }
    return duct::Result<void>::Ok();
}

EnvironmentResource::EnvironmentResource()
    : Resource(TypeHash("duct.resource.EnvironmentResource")) {}

EnvironmentResource::EnvironmentResource(EnvironmentResourceDesc desc)
    : Resource(TypeHash("duct.resource.EnvironmentResource")), envCubemapSize_(desc.envCubemapSize),
      envCubemapMipLevels_(desc.envCubemapMipLevels), irradianceSize_(desc.irradianceSize),
      prefilterSize_(desc.prefilterSize), prefilterMipLevels_(desc.prefilterMipLevels),
      maxPrefilterLod_(desc.maxPrefilterLod), envCubemapFormat_(desc.envCubemapFormat),
      irradianceFormat_(desc.irradianceFormat), prefilterFormat_(desc.prefilterFormat),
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

auto EnvironmentResource::GetEnvCubemapFormat() const noexcept -> TextureFormat {
    return envCubemapFormat_;
}
auto EnvironmentResource::GetIrradianceFormat() const noexcept -> TextureFormat {
    return irradianceFormat_;
}
auto EnvironmentResource::GetPrefilterFormat() const noexcept -> TextureFormat {
    return prefilterFormat_;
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
    auto envResult =
        ValidateEnvironmentCubeBlob("envCubemap", desc.envCubemapSize, desc.envCubemapMipLevels,
                                    desc.envCubemapPixels.size(), desc.envCubemapFormat);
    if (envResult.IsErr()) {
        return envResult;
    }

    auto irradianceResult = ValidateEnvironmentCubeBlob(
        "irradiance", desc.irradianceSize, 1, desc.irradiancePixels.size(), desc.irradianceFormat);
    if (irradianceResult.IsErr()) {
        return irradianceResult;
    }

    auto prefilterResult =
        ValidateEnvironmentCubeBlob("prefilter", desc.prefilterSize, desc.prefilterMipLevels,
                                    desc.prefilterPixels.size(), desc.prefilterFormat);
    if (prefilterResult.IsErr()) {
        return prefilterResult;
    }

    if (desc.irradianceFormat != TextureFormat::R16G16B16A16_SFloat) {
        return Result<void>::Err(ErrorCode::InvalidData, "irradiance requires RGBA16F",
                                 ErrorSubsystem::Resource);
    }
    if (!std::isfinite(desc.maxPrefilterLod) || desc.maxPrefilterLod < 0.0F ||
        desc.maxPrefilterLod > static_cast<float>(desc.prefilterMipLevels - 1U)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "maxPrefilterLod must be finite and within prefilter mip range",
                                 duct::ErrorSubsystem::Resource);
    }

    return Result<void>::Ok();
}

auto CreateEnvironmentResource(EnvironmentResourceDesc desc) -> Result<EnvironmentResource> {
    DUCT_TRY(ValidateEnvironmentResourceDesc(desc));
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
    desc.envCubemapFormat = environment.GetEnvCubemapFormat();
    desc.irradianceFormat = environment.GetIrradianceFormat();
    desc.prefilterFormat = environment.GetPrefilterFormat();
    desc.envCubemapPixels.assign(environment.GetEnvCubemapData().begin(),
                                 environment.GetEnvCubemapData().end());
    desc.irradiancePixels.assign(environment.GetIrradianceData().begin(),
                                 environment.GetIrradianceData().end());
    desc.prefilterPixels.assign(environment.GetPrefilterData().begin(),
                                environment.GetPrefilterData().end());

    DUCT_TRY(ValidateEnvironmentResourceDesc(desc));

    auto envBytes = ToU32Size(environment.GetEnvCubemapData().size(), "envCubemap");
    if (envBytes.IsErr()) {
        return Result<std::vector<std::byte>>::Err(std::move(envBytes).TakeError());
    }
    auto irradianceBytes = ToU32Size(environment.GetIrradianceData().size(), "irradiance");
    if (irradianceBytes.IsErr()) {
        return Result<std::vector<std::byte>>::Err(std::move(irradianceBytes).TakeError());
    }
    auto prefilterBytes = ToU32Size(environment.GetPrefilterData().size(), "prefilter");
    if (prefilterBytes.IsErr()) {
        return Result<std::vector<std::byte>>::Err(std::move(prefilterBytes).TakeError());
    }

    std::vector<std::byte> out;
    out.reserve(kHeaderSize + environment.GetEnvCubemapData().size() +
                environment.GetIrradianceData().size() + environment.GetPrefilterData().size());
    WriteU32LE(out, kMagicDENV);
    WriteU32LE(out, kFormatVersion);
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
    WriteU32LE(out, TextureFormatStorageId(environment.GetEnvCubemapFormat()));
    WriteU32LE(out, TextureFormatStorageId(environment.GetIrradianceFormat()));
    WriteU32LE(out, TextureFormatStorageId(environment.GetPrefilterFormat()));
    out.insert(out.end(), environment.GetEnvCubemapData().begin(),
               environment.GetEnvCubemapData().end());
    out.insert(out.end(), environment.GetIrradianceData().begin(),
               environment.GetIrradianceData().end());
    out.insert(out.end(), environment.GetPrefilterData().begin(),
               environment.GetPrefilterData().end());
    return Result<std::vector<std::byte>>::Ok(std::move(out));
}

} // namespace duct::resource

auto duct::resource::Traits<duct::resource::EnvironmentResource>::LoadFromBytes(
    std::span<const std::byte> data) -> duct::Result<duct::resource::EnvironmentResource> {
    using namespace duct::resource;

    if (data.size() < 8) {
        return duct::Result<EnvironmentResource>::Err(
            duct::ErrorCode::InvalidData,
            "Data too small for .ductenv header (got " + std::to_string(data.size()) +
                " bytes, need >= " + std::to_string(kHeaderSize) + ")",
            duct::ErrorSubsystem::Resource);
    }

    const std::byte* ptr = data.data();
    const std::uint32_t magic = ReadU32LE(ptr);
    if (magic != kMagicDENV) {
        return duct::Result<EnvironmentResource>::Err(
            duct::ErrorCode::InvalidData, "Bad .ductenv magic", duct::ErrorSubsystem::Resource);
    }
    ptr += 4;

    const std::uint32_t version = ReadU32LE(ptr);
    if (version != kFormatVersion) {
        return duct::Result<EnvironmentResource>::Err(
            duct::ErrorCode::SchemaVersionMismatch,
            "Unsupported .ductenv version; needs regeneration (requires DENV v2)",
            duct::ErrorSubsystem::Resource);
    }
    ptr += 4;

    if (data.size() < kHeaderSize) {
        return Result<EnvironmentResource>::Err(
            ErrorCode::InvalidData, "Data too small for DENV v2 header", ErrorSubsystem::Resource);
    }

    const std::uint32_t flags = ReadU32LE(ptr);
    if (flags != 0U) {
        return duct::Result<EnvironmentResource>::Err(duct::ErrorCode::InvalidData,
                                                      "Non-zero .ductenv flags",
                                                      duct::ErrorSubsystem::Resource);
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
                                                      "Non-zero .ductenv reserved field",
                                                      duct::ErrorSubsystem::Resource);
    }
    ptr += 4;

    desc.envCubemapFormat = TextureFormatFromStorageId(ReadU32LE(ptr));
    ptr += 4;
    desc.irradianceFormat = TextureFormatFromStorageId(ReadU32LE(ptr));
    ptr += 4;
    desc.prefilterFormat = TextureFormatFromStorageId(ReadU32LE(ptr));
    ptr += 4;

    const std::size_t payloadBytes = static_cast<std::size_t>(envBytes) +
                                     static_cast<std::size_t>(irradianceBytes) +
                                     static_cast<std::size_t>(prefilterBytes);
    if (data.size() != kHeaderSize + payloadBytes) {
        return duct::Result<EnvironmentResource>::Err(
            duct::ErrorCode::InvalidData,
            ".ductenv size mismatch: have " + std::to_string(data.size()) + ", expected " +
                std::to_string(kHeaderSize + payloadBytes),
            duct::ErrorSubsystem::Resource);
    }

    desc.envCubemapPixels.assign(ptr, ptr + envBytes);
    ptr += envBytes;
    desc.irradiancePixels.assign(ptr, ptr + irradianceBytes);
    ptr += irradianceBytes;
    desc.prefilterPixels.assign(ptr, ptr + prefilterBytes);

    auto resource = CreateEnvironmentResource(std::move(desc));
    if (resource.IsErr()) {
        return duct::Result<EnvironmentResource>::Err(std::move(resource).TakeError());
    }
    return resource;
}
