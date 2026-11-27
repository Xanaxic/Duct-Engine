#include "engine/rendering/render_residency/render_residency_manager.h"

#include "engine/core/error/assert.h"
#include "engine/core/error/result_macros.h"
#include "engine/core/log/log.h"
#include "engine/rendering/gpu_runtime/gpu_runtime.h"
#include "engine/rendering/render_assets/geometry/geometry_asset.h"
#include "engine/rendering/render_assets/material/standard_pbr_material.h"
#include "engine/rendering/rhi/rhi_bind_group.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/rhi/rhi_resource_desc.h"
#include "engine/resource/resource_types/environment_resource.h"
#include "engine/resource/resource_types/irradiance_volume_resource.h"
#include "engine/resource/resource_types/lightmap_resource.h"
#include "engine/resource/resource_types/material_resource.h"
#include "engine/resource/resource_types/mesh_resource.h"
#include "engine/resource/resource_types/reflection_probe_resource.h"
#include "engine/resource/resource_types/texture_resource.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <optional>
#include <span>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

namespace duct::render_residency {

namespace {

constexpr std::size_t kMaterialUniformBytes = 224;
constexpr std::size_t kRgba16fBytesPerTexel = 8;
constexpr std::uint32_t kLtcLutSize = 64;
#include "engine/rendering/render_residency/ltc_lut.inc"
constexpr std::uint32_t kWarningEvictionBatchLimit = 1;
constexpr std::uint32_t kCriticalEvictionBatchLimit = 4;
constexpr log::Category kLogCategory{"RenderResidency"};

auto PackEnvironmentLut(const resource::TextureResource* brdf, std::uint32_t maxDimension)
    -> Result<resource::TextureResource> {
    using Return = Result<resource::TextureResource>;
    constexpr auto format = resource::TextureFormat::R16G16B16A16_SFloat;
    const auto w = brdf ? brdf->GetWidth() : 1U;
    const auto h = brdf ? brdf->GetHeight() : 1U;
    const std::uint64_t width = std::uint64_t{w} + 2 * kLtcLutSize;
    const std::uint64_t height = std::uint64_t{h} + kLtcLutSize;
    const auto limit = maxDimension == 0 ? std::numeric_limits<std::uint32_t>::max() : maxDimension;
    if (w == 0 || h == 0 || width > limit || height > limit ||
        width > (std::numeric_limits<std::size_t>::max() / kRgba16fBytesPerTexel) / height)
        return Return::Err(ErrorCode::InvalidData, "Environment LUT extent exceeds texture limits",
                           ErrorSubsystem::Rendering);
    if (brdf && brdf->GetFormat() != format &&
        brdf->GetFormat() != resource::TextureFormat::R16G16_SFloat)
        return Return::Err(ErrorCode::InvalidData, "Environment BRDF LUT must use RG16F or RGBA16F",
                           ErrorSubsystem::Rendering);

    const auto pitch = static_cast<std::size_t>(width) * kRgba16fBytesPerTexel;
    std::vector<std::byte> data(pitch * static_cast<std::size_t>(height));
    if (brdf) {
        const auto base = brdf->GetMipData(0);
        const auto stride = static_cast<std::size_t>(brdf->GetBytesPerPixel());
        if (base.size() != std::size_t{w} * h * stride)
            return Return::Err(ErrorCode::InvalidData, "Environment BRDF LUT mip 0 size is invalid",
                               ErrorSubsystem::Rendering);
        for (std::size_t y = 0; y < h; ++y)
            for (std::size_t x = 0; x < w; ++x)
                std::memcpy(data.data() + y * pitch + x * kRgba16fBytesPerTexel,
                            base.data() + (y * w + x) * stride, 4);
    }
    static_assert(sizeof(kEnvironmentLtcMatrix) == 64 * 64 * kRgba16fBytesPerTexel);
    static_assert(sizeof(kEnvironmentLtcEnergy) == sizeof(kEnvironmentLtcMatrix));
    for (std::size_t y = 0; y < kLtcLutSize; ++y) {
        auto* dst = data.data() + (h + y) * pitch + std::size_t{w} * kRgba16fBytesPerTexel;
        constexpr auto rowBytes = kLtcLutSize * kRgba16fBytesPerTexel;
        std::memcpy(dst, kEnvironmentLtcMatrix + y * kLtcLutSize * 4, rowBytes);
        std::memcpy(dst + rowBytes, kEnvironmentLtcEnergy + y * kLtcLutSize * 4, rowBytes);
    }
    return Return::Ok(resource::TextureResource(static_cast<std::uint32_t>(width),
                                                static_cast<std::uint32_t>(height), format,
                                                std::move(data)));
}

struct MaterialUniforms {
    math::float4 baseColorFactor{1.0f, 1.0f, 1.0f, 1.0f};
    math::float4 emissiveAndNormalScale{0.0f, 0.0f, 0.0f, 1.0f};
    math::float4 metallicRoughnessPadding{0.0f, 0.5f, 0.0f, 0.0f};
    math::float4 alphaParams{0.5f, 0.0f, 0.0f, 0.0f};
    std::array<math::float4, 10> uvRows{};
};

struct alignas(16) EnvironmentUniforms {
    float params[4]{};
};

[[nodiscard]] auto EvictionBatchLimit(rhi::GpuMemoryPressureLevel level) noexcept -> std::uint32_t {
    if (level == rhi::GpuMemoryPressureLevel::Warning) {
        return kWarningEvictionBatchLimit;
    }
    if (static_cast<std::uint8_t>(level) >=
        static_cast<std::uint8_t>(rhi::GpuMemoryPressureLevel::Critical)) {
        return kCriticalEvictionBatchLimit;
    }
    return 0;
}

[[nodiscard]] auto EvictionEligible(State state, std::uint64_t lastUseFrame,
                                    std::uint64_t frameIndex) noexcept -> bool {
    return state == State::Resident && lastUseFrame < frameIndex &&
           frameIndex - lastUseFrame >= kMinimumEvictionAgeFrames;
}

static_assert(sizeof(MaterialUniforms) == kMaterialUniformBytes);
static_assert(alignof(MaterialUniforms) == 16);
static_assert(sizeof(EnvironmentUniforms) == 16);
static_assert(alignof(EnvironmentUniforms) == 16);

[[nodiscard]] auto AttachCleanupFailure(Error error, Result<void>&& cleanup,
                                        std::string_view cleanupContext) -> Error {
    if (cleanup.IsErr()) {
        error = std::move(error).WithRelated(std::move(cleanup).TakeError().WithContext(
            std::string(cleanupContext) + " cleanup failed"));
    }
    return error;
}

[[nodiscard]] auto AlignUniformBindingRange(const gpu_runtime::Runtime& gpuRuntime,
                                            std::uint64_t byteSize) noexcept -> std::uint64_t {
    const std::uint64_t alignment =
        gpuRuntime.GetDevice().GetFeatureProfile().limits.dynamicUniformBufferOffsetAlignment;
    if (alignment <= 1 || byteSize == 0) {
        return byteSize;
    }
    const std::uint64_t remainder = byteSize % alignment;
    return remainder == 0 ? byteSize : byteSize + (alignment - remainder);
}

[[nodiscard]] auto CombineHash(std::size_t seed, std::size_t value) noexcept -> std::size_t {
    return seed ^ (value + 0x9e3779b97f4a7c15ULL + (seed << 6U) + (seed >> 2U));
}

[[nodiscard]] auto ValidateStandardPBRTextureBindings(const TextureRecord& albedoTexture,
                                                      const TextureRecord& normalTexture,
                                                      const TextureRecord& metallicRoughnessTexture,
                                                      const TextureRecord& emissiveTexture,
                                                      const TextureRecord& occlusionTexture)
    -> Result<void> {
    struct SlotBinding {
        const TextureRecord* record = nullptr;
        resource::MaterialTextureSlot slot = resource::MaterialTextureSlot::BaseColor;
        const char* name = nullptr;
    };
    const SlotBinding bindings[] = {
        {&albedoTexture, resource::MaterialTextureSlot::BaseColor, "albedo"},
        {&normalTexture, resource::MaterialTextureSlot::Normal, "normal"},
        {&metallicRoughnessTexture, resource::MaterialTextureSlot::MetallicRoughness,
         "metallic-roughness"},
        {&emissiveTexture, resource::MaterialTextureSlot::Emissive, "emissive"},
        {&occlusionTexture, resource::MaterialTextureSlot::Occlusion, "occlusion"},
    };
    for (const auto& binding : bindings) {
        if (!binding.record->texture.IsValid()) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     std::string("RenderResidency: StandardPBR ") + binding.name +
                                         " GPU texture handle must be valid",
                                     duct::ErrorSubsystem::Rendering);
        }
        auto expectedColorSpace =
            render_assets::material::ExpectedStandardPBRTextureColorSpace(binding.slot);
        if (expectedColorSpace.IsErr()) {
            return Result<void>::Err(std::move(expectedColorSpace).TakeError());
        }
        if (binding.record->colorSpace != expectedColorSpace.Unwrap()) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     std::string("RenderResidency: StandardPBR ") + binding.name +
                                         " GPU color space does not match the material layout",
                                     duct::ErrorSubsystem::Rendering);
        }
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto TextureFormatToRhi(resource::TextureFormat format) -> Result<rhi::Format> {
    switch (format) {
    case resource::TextureFormat::R8G8B8A8_UNorm:
        return Result<rhi::Format>::Ok(rhi::Format::R8G8B8A8_UNorm);
    case resource::TextureFormat::R8G8B8A8_SRGB:
        return Result<rhi::Format>::Ok(rhi::Format::R8G8B8A8_SRGB);
    case resource::TextureFormat::R16G16B16A16_SFloat:
        return Result<rhi::Format>::Ok(rhi::Format::R16G16B16A16_SFloat);
    case resource::TextureFormat::R16G16_SFloat:
        return Result<rhi::Format>::Ok(rhi::Format::R16G16_SFloat);
    case resource::TextureFormat::BC1_UNorm:
        return Result<rhi::Format>::Ok(rhi::Format::BC1_UNorm);
    case resource::TextureFormat::BC1_SRGB:
        return Result<rhi::Format>::Ok(rhi::Format::BC1_SRGB);
    case resource::TextureFormat::BC3_UNorm:
        return Result<rhi::Format>::Ok(rhi::Format::BC3_UNorm);
    case resource::TextureFormat::BC3_SRGB:
        return Result<rhi::Format>::Ok(rhi::Format::BC3_SRGB);
    case resource::TextureFormat::BC5_UNorm:
        return Result<rhi::Format>::Ok(rhi::Format::BC5_UNorm);
    case resource::TextureFormat::BC7_UNorm:
        return Result<rhi::Format>::Ok(rhi::Format::BC7_UNorm);
    case resource::TextureFormat::BC7_SRGB:
        return Result<rhi::Format>::Ok(rhi::Format::BC7_SRGB);
    case resource::TextureFormat::BC6H_UFloat:
        return Result<rhi::Format>::Ok(rhi::Format::BC6H_UFloat);
    case resource::TextureFormat::Unknown:
        break;
    }
    return Result<rhi::Format>::Err(ErrorCode::InvalidData,
                                    "RenderResidency: unsupported texture format",
                                    duct::ErrorSubsystem::Rendering);
}

[[nodiscard]] auto ReadyVector(std::uint32_t count) -> std::vector<TextureSubresourceReadiness> {
    std::vector<TextureSubresourceReadiness> readiness;
    readiness.resize(count);
    for (auto& item : readiness) {
        item.requested = true;
        item.resident = true;
    }
    return readiness;
}

[[nodiscard]] auto MipExtent(std::uint32_t size, std::uint32_t mip) noexcept -> std::uint32_t {
    return std::max(1U, size >> mip);
}

[[nodiscard]] auto FaceByteSize(std::uint32_t size, std::uint32_t mipLevels,
                                resource::TextureFormat format) noexcept -> std::size_t {
    std::size_t bytes = 0;
    for (std::uint32_t mip = 0; mip < mipLevels; ++mip) {
        const std::uint32_t extent = MipExtent(size, mip);
        const auto block = resource::TextureFormatBlockLayout(format);
        bytes += block.RowBytes(extent) * block.Rows(extent);
    }
    return bytes;
}

[[nodiscard]] auto ValidateEnvironmentForResidency(const resource::EnvironmentResource& environment)
    -> Result<void> {
    auto envResult = resource::ValidateEnvironmentCubeBlob(
        "envCubemap", environment.GetEnvCubemapSize(), environment.GetEnvCubemapMipLevels(),
        environment.GetEnvCubemapData().size(), environment.GetEnvCubemapFormat());
    if (envResult.IsErr()) {
        return envResult;
    }
    auto irradianceResult = resource::ValidateEnvironmentCubeBlob(
        "irradiance", environment.GetIrradianceSize(), 1, environment.GetIrradianceData().size(),
        environment.GetIrradianceFormat());
    if (irradianceResult.IsErr()) {
        return irradianceResult;
    }
    auto prefilterResult = resource::ValidateEnvironmentCubeBlob(
        "prefilter", environment.GetPrefilterSize(), environment.GetPrefilterMipLevels(),
        environment.GetPrefilterData().size(), environment.GetPrefilterFormat());
    if (prefilterResult.IsErr()) {
        return prefilterResult;
    }
    const float maxPrefilterLod = environment.GetMaxPrefilterLod();
    const std::uint32_t prefilterMipLevels = environment.GetPrefilterMipLevels();
    if (!std::isfinite(maxPrefilterLod) || maxPrefilterLod < 0.0F ||
        maxPrefilterLod > static_cast<float>(prefilterMipLevels - 1U)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "RenderResidency: maxPrefilterLod must be finite and within the "
                                 "prefilter mip range",
                                 duct::ErrorSubsystem::Rendering);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto
UploadCube(gpu_runtime::Runtime& gpuRuntime, rhi::Device& device, std::uint32_t size,
           std::uint32_t mipLevels, std::span<const std::byte> pixels, const char* debugName,
           gpu_runtime::UploadBatch* batch,
           resource::TextureFormat format = resource::TextureFormat::R16G16B16A16_SFloat)
    -> Result<EnvironmentTexture> {
    DUCT_TRY(
        resource::ValidateEnvironmentCubeBlob(debugName, size, mipLevels, pixels.size(), format));
    const std::size_t faceBytes = FaceByteSize(size, mipLevels, format);

    rhi::TextureDesc desc{};
    desc.width = size;
    desc.height = size;
    desc.depth = 1;
    desc.mipLevels = mipLevels;
    desc.arrayLayers = 6;
    DUCT_TRY_ASSIGN(desc.format, TextureFormatToRhi(format));
    desc.dimension = rhi::TextureDimension::TextureCube;
    desc.usage = rhi::TextureUsage::Sampled | rhi::TextureUsage::TransferDst;
    desc.debugName = debugName;

    DUCT_TRY(rhi::ValidateTextureFormatSupport(desc, device.QueryTextureFormatSupport(desc.format),
                                               true));
    auto textureResult = gpuRuntime.CreateTexture(desc);
    if (textureResult.IsErr()) {
        return Result<EnvironmentTexture>::Err(std::move(textureResult).TakeError());
    }
    EnvironmentTexture residency;
    residency.texture = std::move(textureResult).Unwrap();

    for (std::uint32_t face = 0; face < 6U; ++face) {
        for (std::uint32_t mip = 0; mip < mipLevels; ++mip) {
            const std::uint32_t extent = MipExtent(size, mip);
            const std::size_t mipBytes =
                resource::TextureFormatBlockLayout(format).RowBytes(extent) *
                resource::TextureFormatBlockLayout(format).Rows(extent);
            const std::size_t offset =
                static_cast<std::size_t>(face) * faceBytes + FaceByteSize(size, mip, format);

            gpu_runtime::TextureUploadRequest upload;
            upload.dst = residency.texture;
            upload.mipLevel = mip;
            upload.arrayLayer = face;
            upload.width = extent;
            upload.height = extent;
            upload.format = desc.format;
            upload.data = pixels.subspan(offset, mipBytes);

            auto uploadResult = batch != nullptr
                                    ? gpuRuntime.QueueUpload(*batch, upload)
                                    : gpuRuntime.UploadTexture2D(upload).AndThen([&](auto token) {
                                          return gpuRuntime.ConsumeUpload(std::move(token));
                                      });
            if (uploadResult.IsErr()) {
                auto retireResult = gpu_runtime::RetireAfterCompletedWork(
                    gpuRuntime, residency.texture, "render_residency_cube_error");
                return Result<EnvironmentTexture>::Err(
                    AttachCleanupFailure(std::move(uploadResult).TakeError(),
                                         std::move(retireResult), "render_residency_cube_error"));
            }
        }
    }

    residency.mipReadiness = ReadyVector(mipLevels);
    residency.layerReadiness = ReadyVector(6);
    return Result<EnvironmentTexture>::Ok(std::move(residency));
}

[[nodiscard]] auto CreateSampler(gpu_runtime::Runtime& gpuRuntime, const char* debugName,
                                 rhi::AddressMode addressMode, float maxLod)
    -> Result<rhi::SamplerHandle> {
    rhi::SamplerDesc sampler{};
    sampler.minFilter = rhi::FilterMode::Linear;
    sampler.magFilter = rhi::FilterMode::Linear;
    sampler.mipFilter = rhi::FilterMode::Linear;
    sampler.addressU = addressMode;
    sampler.addressV = addressMode;
    sampler.addressW = addressMode;
    sampler.minLod = 0.0F;
    sampler.maxLod = maxLod;
    sampler.maxAnisotropy = 1.0F;
    sampler.debugName = debugName;
    return gpuRuntime.AcquireSampler(sampler);
}

auto UsesMaterialMips(resource::TextureMinFilter filter) noexcept -> bool {
    return filter != resource::TextureMinFilter::Nearest &&
           filter != resource::TextureMinFilter::Linear;
}

auto MaterialSampler(const resource::TextureSampler& settings, std::uint32_t mipLevels,
                     float maxAnisotropy, float mipLodBias) -> rhi::SamplerDesc {
    const auto wrap = [](resource::TextureWrap mode) {
        switch (mode) {
        case resource::TextureWrap::Repeat:
            return rhi::AddressMode::Repeat;
        case resource::TextureWrap::Clamp:
            return rhi::AddressMode::ClampToEdge;
        case resource::TextureWrap::Mirror:
            return rhi::AddressMode::MirroredRepeat;
        }
        Fatal("RenderResidency", "Unknown material texture wrap mode");
    };
    const auto minFilter = settings.minFilter;
    const bool useMip = UsesMaterialMips(minFilter);
    const bool linearMip = minFilter == resource::TextureMinFilter::NearestMipmapLinear ||
                           minFilter == resource::TextureMinFilter::LinearMipmapLinear;
    const bool nearest = minFilter == resource::TextureMinFilter::Nearest ||
                         minFilter == resource::TextureMinFilter::NearestMipmapNearest ||
                         minFilter == resource::TextureMinFilter::NearestMipmapLinear;
    rhi::SamplerDesc desc;
    desc.minFilter = nearest ? rhi::FilterMode::Nearest : rhi::FilterMode::Linear;
    desc.magFilter = settings.magFilter == resource::TextureFilter::Nearest
                         ? rhi::FilterMode::Nearest
                         : rhi::FilterMode::Linear;
    desc.mipFilter = linearMip ? rhi::FilterMode::Linear : rhi::FilterMode::Nearest;
    desc.addressU = wrap(settings.wrapU);
    desc.addressV = wrap(settings.wrapV);
    desc.maxLod = useMip ? static_cast<float>(mipLevels) : 0.0F;
    desc.mipLodBias = useMip && mipLevels > 1 ? mipLodBias : 0.F;
    desc.maxAnisotropy = linearMip && desc.minFilter == rhi::FilterMode::Linear &&
                                 desc.magFilter == rhi::FilterMode::Linear
                             ? (std::min)(16.0F, maxAnisotropy)
                             : 1.0F;
    desc.debugName = "material_texture_sampler";
    return desc;
}

void RetireOrFatal(gpu_runtime::Runtime& gpuRuntime, rhi::BufferHandle handle,
                   const char* debugName) noexcept {
    auto result = gpu_runtime::RetireAfterCompletedWork(gpuRuntime, handle, debugName);
    if (result.IsErr()) {
        Fatal("RenderResidency", result.GetError().Message());
    }
}

void RetireOrFatal(gpu_runtime::Runtime& gpuRuntime, rhi::TextureHandle handle,
                   const char* debugName) noexcept {
    auto result = gpu_runtime::RetireAfterCompletedWork(gpuRuntime, handle, debugName);
    if (result.IsErr()) {
        Fatal("RenderResidency", result.GetError().Message());
    }
}

void RetireOrFatal(gpu_runtime::Runtime& gpuRuntime, rhi::SamplerHandle handle,
                   const char* debugName) noexcept {
    auto result = gpu_runtime::RetireAfterCompletedWork(gpuRuntime, handle, debugName);
    if (result.IsErr()) {
        Fatal("RenderResidency", result.GetError().Message());
    }
}

void RetireOrFatal(gpu_runtime::Runtime& gpuRuntime, rhi::BindGroupHandle handle,
                   const char* debugName) noexcept {
    auto result = gpu_runtime::RetireAfterCompletedWork(gpuRuntime, handle, debugName);
    if (result.IsErr()) {
        Fatal("RenderResidency", result.GetError().Message());
    }
}

[[nodiscard]] auto CreateEnvironmentParams(gpu_runtime::Runtime& gpuRuntime, float maxPrefilterLod)
    -> Result<rhi::BufferHandle> {
    EnvironmentUniforms uniforms;
    uniforms.params[0] = maxPrefilterLod;
    const std::uint64_t uniformRange =
        AlignUniformBindingRange(gpuRuntime, sizeof(EnvironmentUniforms));

    rhi::BufferDesc desc{};
    desc.size = uniformRange;
    desc.usage = rhi::BufferUsage::Uniform;
    desc.memoryUsage = rhi::MemoryUsage::CpuToGpu;
    desc.debugName = "render_residency_environment_params";

    DUCT_TRY_ASSIGN(auto buffer, gpuRuntime.CreateBuffer(desc));

    gpu_runtime::BufferUploadRequest upload;
    upload.dst = buffer;
    upload.data = std::as_bytes(std::span{&uniforms, 1});
    auto uploadResult = gpuRuntime.UploadBuffer(upload);
    if (uploadResult.IsErr()) {
        auto retireResult = gpu_runtime::RetireAfterCompletedWork(
            gpuRuntime, buffer, "render_residency_environment_params_error");
        return Result<rhi::BufferHandle>::Err(
            AttachCleanupFailure(std::move(uploadResult).TakeError(), std::move(retireResult),
                                 "render_residency_environment_params_error"));
    }
    auto consumeResult = gpuRuntime.ConsumeUpload(uploadResult.Unwrap());
    if (consumeResult.IsErr()) {
        auto retireResult = gpu_runtime::RetireAfterCompletedWork(
            gpuRuntime, buffer, "render_residency_environment_params_error");
        return Result<rhi::BufferHandle>::Err(
            AttachCleanupFailure(std::move(consumeResult).TakeError(), std::move(retireResult),
                                 "render_residency_environment_params_error"));
    }
    return Result<rhi::BufferHandle>::Ok(buffer);
}

[[nodiscard]] auto CreateEnvironmentBindGroup(gpu_runtime::Runtime& gpuRuntime,
                                              rhi::BindGroupLayoutHandle layout,
                                              EnvironmentRecord& record) -> Result<void> {
    auto bindGroupResult = gpuRuntime.AllocateBindGroup(gpu_runtime::BindGroupDesc{
        .layout = layout,
        .scope = gpu_runtime::DescriptorScope::Global,
        .kind = gpu_runtime::DescriptorKind::SampledTexture,
        .debugName = "render_residency_environment_bind_group",
    });
    if (bindGroupResult.IsErr()) {
        return Result<void>::Err(std::move(bindGroupResult).TakeError());
    }
    record.bindGroup = std::move(bindGroupResult).Unwrap();

    std::array<rhi::BindGroupWrite, 5> writes{{
        rhi::BindGroupWrite{
            .bindGroup = record.bindGroup,
            .binding = 0,
            .type = rhi::BindingType::UniformBuffer,
            .buffer =
                rhi::BufferBinding{
                    .buffer = record.paramsUBO,
                    .offset = 0,
                    .range = AlignUniformBindingRange(gpuRuntime, sizeof(EnvironmentUniforms)),
                },
        },
        rhi::BindGroupWrite{
            .bindGroup = record.bindGroup,
            .binding = 1,
            .type = rhi::BindingType::CombinedImageSampler,
            .image = rhi::CombinedImageSamplerBinding{.texture = record.envCubemap.texture,
                                                      .sampler = record.envCubemap.sampler},
        },
        rhi::BindGroupWrite{
            .bindGroup = record.bindGroup,
            .binding = 2,
            .type = rhi::BindingType::CombinedImageSampler,
            .image = rhi::CombinedImageSamplerBinding{.texture = record.irradianceCubemap.texture,
                                                      .sampler = record.irradianceCubemap.sampler},
        },
        rhi::BindGroupWrite{
            .bindGroup = record.bindGroup,
            .binding = 3,
            .type = rhi::BindingType::CombinedImageSampler,
            .image = rhi::CombinedImageSamplerBinding{.texture = record.prefilterCubemap.texture,
                                                      .sampler = record.prefilterCubemap.sampler},
        },
        rhi::BindGroupWrite{
            .bindGroup = record.bindGroup,
            .binding = 4,
            .type = rhi::BindingType::CombinedImageSampler,
            .image = rhi::CombinedImageSamplerBinding{.texture = record.brdfLut.texture,
                                                      .sampler = record.brdfLut.sampler},
        },
    }};

    auto updateResult = gpuRuntime.UpdateBindGroup(writes);
    if (updateResult.IsErr()) {
        auto retireResult = gpu_runtime::RetireAfterCompletedWork(
            gpuRuntime, record.bindGroup, "render_residency_environment_bind_group_error");
        record.bindGroup.Reset();
        return Result<void>::Err(
            AttachCleanupFailure(std::move(updateResult).TakeError(), std::move(retireResult),
                                 "render_residency_environment_bind_group_error"));
    }
    return Result<void>::Ok();
}

} // namespace

struct UploadTransaction::Impl {
    Manager* owner = nullptr;
    gpu_runtime::UploadBatch batch;
    UploadTransactionState state = UploadTransactionState::Open;
    std::vector<std::function<void()>> commitActions{};
    std::vector<std::function<void()>> rollbackActions{};

    Impl(Manager& manager, gpu_runtime::UploadBatch&& uploadBatch)
        : owner(&manager), batch(std::move(uploadBatch)) {}
};

UploadTransaction::UploadTransaction(std::unique_ptr<Impl> impl) noexcept
    : impl_(std::move(impl)) {}

UploadTransaction::~UploadTransaction() {
    if (impl_ && impl_->owner != nullptr && impl_->state == UploadTransactionState::Open) {
        const std::size_t pendingEntryCount = impl_->rollbackActions.size();
        auto abort = impl_->owner->AbortUploadTransaction(*this);
        if (abort.IsErr()) {
            DUCT_LOG_ERROR(kLogCategory,
                           "UploadTransaction abort failed (owner=%s, pending entries=%zu): %s",
                           "RenderResidency.UploadTransaction", pendingEntryCount,
                           std::string(abort.GetError().Message()).c_str());
        }
    }
}

UploadTransaction::UploadTransaction(UploadTransaction&&) noexcept = default;

auto UploadTransaction::operator=(UploadTransaction&& other) noexcept -> UploadTransaction& {
    if (this != &other) {
        if (impl_ && impl_->owner != nullptr && impl_->state == UploadTransactionState::Open) {
            const std::size_t pendingEntryCount = impl_->rollbackActions.size();
            auto abort = impl_->owner->AbortUploadTransaction(*this);
            if (abort.IsErr()) {
                DUCT_LOG_ERROR(kLogCategory,
                               "UploadTransaction abort failed (owner=%s, pending entries=%zu): %s",
                               "RenderResidency.UploadTransaction", pendingEntryCount,
                               std::string(abort.GetError().Message()).c_str());
            }
        }
        impl_ = std::move(other.impl_);
    }
    return *this;
}

auto UploadTransaction::GetState() const noexcept -> UploadTransactionState {
    return impl_ ? impl_->state : UploadTransactionState::Invalid;
}

template <typename Map, typename Key>
void Manager::RegisterTransactionEntryActions(
    UploadTransaction& transaction, Map& map, Key key,
    void (Manager::*destroy)(typename Map::mapped_type&) noexcept) {
    transaction.impl_->commitActions.emplace_back([&map, key]() {
        if (auto entry = map.find(key); entry != map.end()) {
            entry->second.state = State::Resident;
        }
    });
    transaction.impl_->rollbackActions.emplace_back([this, &map, key, destroy]() {
        if (auto entry = map.find(key); entry != map.end()) {
            (this->*destroy)(entry->second);
            map.erase(entry);
        }
    });
}

auto Manager::MaterialKeyHash::operator()(const MaterialKey& key) const noexcept -> std::size_t {
    std::size_t hash = resource::Handle<resource::MaterialResource>::Hash{}(key.material);
    hash = CombineHash(hash, (static_cast<std::size_t>(key.albedoTexture.generation) << 32U) |
                                 key.albedoTexture.index);
    hash = CombineHash(hash, (static_cast<std::size_t>(key.normalTexture.generation) << 32U) |
                                 key.normalTexture.index);
    hash = CombineHash(hash,
                       (static_cast<std::size_t>(key.metallicRoughnessTexture.generation) << 32U) |
                           key.metallicRoughnessTexture.index);
    hash = CombineHash(hash, (static_cast<std::size_t>(key.emissiveTexture.generation) << 32U) |
                                 key.emissiveTexture.index);
    hash = CombineHash(hash, (static_cast<std::size_t>(key.occlusionTexture.generation) << 32U) |
                                 key.occlusionTexture.index);
    return CombineHash(hash, std::hash<float>{}(key.mipLodBias));
}

auto Manager::TextureKeyHash::operator()(const TextureKey& key) const noexcept -> std::size_t {
    std::size_t hash = resource::Handle<resource::TextureResource>::Hash{}(key.resource);
    hash = CombineHash(hash, static_cast<std::size_t>(key.policy.colorSpace));
    return CombineHash(hash, key.policy.packEnvironmentLut);
}

Manager::Manager(rhi::Device& device, gpu_runtime::Runtime& gpuRuntime,
                 rhi::BindGroupLayoutHandle materialBindGroupLayout,
                 rhi::BindGroupLayoutHandle environmentBindGroupLayout)
    : device_(&device), gpuRuntime_(&gpuRuntime), materialBindGroupLayout_(materialBindGroupLayout),
      environmentBindGroupLayout_(environmentBindGroupLayout) {}

Manager::~Manager() {
    Shutdown();
}

auto Manager::BeginUploadTransaction() -> Result<UploadTransaction> {
    if (!DeviceAvailable()) {
        return Result<UploadTransaction>::Err(
            ErrorCode::DeviceLost,
            "RenderResidency: device is not available for an upload transaction",
            duct::ErrorSubsystem::Rendering);
    }
    if (activeUploadTransactionIdentity_ != nullptr) {
        return Result<UploadTransaction>::Err(
            ErrorCode::InvalidData,
            "RenderResidency: only one upload transaction may be open at a time",
            duct::ErrorSubsystem::Rendering);
    }
    auto batch = gpuRuntime_->BeginUploadBatch("render_residency_frame_uploads");
    if (batch.IsErr()) {
        return Result<UploadTransaction>::Err(std::move(batch).TakeError());
    }
    auto impl = std::make_unique<UploadTransaction::Impl>(*this, std::move(batch).Unwrap());
    activeUploadTransactionIdentity_ = impl.get();
    return Result<UploadTransaction>::Ok(UploadTransaction(std::move(impl)));
}

auto Manager::SubmitUploadTransaction(UploadTransaction& transaction)
    -> Result<gpu_runtime::UploadBatchCompletion> {
    if (!transaction.impl_ || transaction.impl_.get() != activeUploadTransactionIdentity_ ||
        transaction.impl_->owner != this ||
        transaction.impl_->state != UploadTransactionState::Open) {
        return Result<gpu_runtime::UploadBatchCompletion>::Err(
            ErrorCode::InvalidData,
            "RenderResidency: upload transaction is not open or belongs to another manager",
            duct::ErrorSubsystem::Rendering);
    }
    auto rollback = [&]() {
        AbandonGenerationIfDeviceLost();
        for (auto it = transaction.impl_->rollbackActions.rbegin();
             it != transaction.impl_->rollbackActions.rend(); ++it) {
            (*it)();
        }
        transaction.impl_->commitActions.clear();
        transaction.impl_->rollbackActions.clear();
        RecomputeMetrics();
    };

    auto submit = gpuRuntime_->SubmitUploadBatch(transaction.impl_->batch);
    if (submit.IsErr()) {
        rollback();
        transaction.impl_->state = UploadTransactionState::Failed;
        activeUploadTransactionIdentity_ = nullptr;
        return Result<gpu_runtime::UploadBatchCompletion>::Err(std::move(submit).TakeError());
    }
    auto consume = gpuRuntime_->ConsumeUploadBatch(transaction.impl_->batch);
    if (consume.IsErr()) {
        rollback();
        transaction.impl_->state = UploadTransactionState::Failed;
        activeUploadTransactionIdentity_ = nullptr;
        return Result<gpu_runtime::UploadBatchCompletion>::Err(std::move(consume).TakeError());
    }
    for (auto& action : transaction.impl_->commitActions) {
        action();
    }
    transaction.impl_->commitActions.clear();
    transaction.impl_->rollbackActions.clear();
    transaction.impl_->state = UploadTransactionState::Submitted;
    activeUploadTransactionIdentity_ = nullptr;
    RecomputeMetrics();
    return submit;
}

auto Manager::AbortUploadTransaction(UploadTransaction& transaction) -> Result<void> {
    if (!transaction.impl_ || transaction.impl_.get() != activeUploadTransactionIdentity_ ||
        transaction.impl_->owner != this ||
        transaction.impl_->state != UploadTransactionState::Open) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "RenderResidency: upload transaction is not open or belongs to another manager",
            duct::ErrorSubsystem::Rendering);
    }
    auto abort = gpuRuntime_->AbortUploadBatch(transaction.impl_->batch);
    AbandonGenerationIfDeviceLost();
    for (auto it = transaction.impl_->rollbackActions.rbegin();
         it != transaction.impl_->rollbackActions.rend(); ++it) {
        (*it)();
    }
    transaction.impl_->commitActions.clear();
    transaction.impl_->rollbackActions.clear();
    transaction.impl_->state = UploadTransactionState::Aborted;
    activeUploadTransactionIdentity_ = nullptr;
    RecomputeMetrics();
    return abort;
}

auto Manager::CreateEnvironmentBindGroupLayout(rhi::Device& device)
    -> Result<rhi::BindGroupLayoutHandle> {
    std::array<rhi::BindGroupLayoutEntry, 5> bindings{{
        {.binding = 0,
         .type = rhi::BindingType::UniformBuffer,
         .stages = rhi::ShaderStageMask::Fragment},
        {.binding = 1,
         .type = rhi::BindingType::CombinedImageSampler,
         .stages = rhi::ShaderStageMask::Fragment},
        {.binding = 2,
         .type = rhi::BindingType::CombinedImageSampler,
         .stages = rhi::ShaderStageMask::Fragment},
        {.binding = 3,
         .type = rhi::BindingType::CombinedImageSampler,
         .stages = rhi::ShaderStageMask::Fragment},
        {.binding = 4,
         .type = rhi::BindingType::CombinedImageSampler,
         .stages = rhi::ShaderStageMask::Fragment},
    }};
    rhi::BindGroupLayoutDesc desc{};
    desc.bindings = bindings;
    desc.debugName = "render_residency_environment_layout";
    return device.CreateBindGroupLayout(desc);
}

auto Manager::DeviceAvailable() const noexcept -> bool {
    return device_ != nullptr && gpuRuntime_ != nullptr && !deviceLost_ && !shutdown_;
}

void Manager::AbandonGenerationIfDeviceLost() noexcept {
    if (deviceLost_) {
        return;
    }
    if (device_ != nullptr && device_->IsDeviceLost()) {
        InvalidateForDeviceLost();
    }
}

auto Manager::ValidateUploadTransaction(const UploadTransaction* transaction) const
    -> Result<void> {
    if (transaction == nullptr) {
        if (activeUploadTransactionIdentity_ != nullptr) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "RenderResidency: residency requests must join the active upload transaction",
                duct::ErrorSubsystem::Rendering);
        }
        return Result<void>::Ok();
    }
    if (!transaction->impl_ || transaction->impl_.get() != activeUploadTransactionIdentity_ ||
        transaction->impl_->owner != this ||
        transaction->impl_->state != UploadTransactionState::Open) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "RenderResidency: upload transaction is not open or belongs to another manager",
            duct::ErrorSubsystem::Rendering);
    }
    return Result<void>::Ok();
}

auto Manager::NextTextureHandle() noexcept -> TextureHandle {
    return TextureHandle{.index = nextTextureHandleIndex_++, .generation = 1};
}

auto Manager::GetOrUploadMesh(resource::Handle<resource::MeshResource> handle,
                              const resource::MeshResource& mesh, UploadTransaction* transaction)
    -> Result<std::reference_wrapper<const MeshRecord>> {
    if (!DeviceAvailable()) {
        return Result<std::reference_wrapper<const MeshRecord>>::Err(
            ErrorCode::DeviceLost, "RenderResidency: device is not available for mesh residency",
            duct::ErrorSubsystem::Rendering);
    }
    auto transactionValidation = ValidateUploadTransaction(transaction);
    if (transactionValidation.IsErr()) {
        return Result<std::reference_wrapper<const MeshRecord>>::Err(
            std::move(transactionValidation).TakeError());
    }
    auto it = meshes_.find(handle);
    if (it != meshes_.end()) {
        it->second.lastUseFrame = frameIndex_;
        return Result<std::reference_wrapper<const MeshRecord>>::Ok(std::cref(it->second));
    }

    auto validation = render_assets::geometry::ValidateGeometryBackendCompatibility(mesh);
    if (validation.IsErr()) {
        ++metrics_.cumulative.failedRequests;
        return Result<std::reference_wrapper<const MeshRecord>>::Err(
            std::move(validation).TakeError());
    }
    auto upload = gpu_upload::UploadMeshBuffers(
        *gpuRuntime_, mesh, transaction == nullptr ? nullptr : &transaction->impl_->batch);
    if (upload.IsErr()) {
        ++metrics_.cumulative.failedRequests;
        return Result<std::reference_wrapper<const MeshRecord>>::Err(std::move(upload).TakeError());
    }

    auto buffers = std::move(upload).Unwrap();
    MeshRecord record;
    record.state = transaction == nullptr ? State::Resident : State::Uploading;
    record.lastUseFrame = frameIndex_;
    record.resourceHandle = handle;
    record.vertexBuffer = buffers.vertexBuffer;
    record.indexBuffer = buffers.indexBuffer;
    record.vertexCount = buffers.vertexCount;
    record.indexCount = buffers.indexCount;
    record.residentByteSize = buffers.residentByteSize;
    record.subMeshes = std::move(buffers.subMeshes);
    record.bounds = buffers.boundingBox;
    buffers.vertexBuffer.Reset();
    buffers.indexBuffer.Reset();

    auto [emplacedIt, emplaced] = meshes_.emplace(handle, std::move(record));
    (void)emplaced;
    if (transaction != nullptr) {
        RegisterTransactionEntryActions(*transaction, meshes_, handle, &Manager::DestroyMeshRecord);
    }
    RecomputeMetrics();
    return Result<std::reference_wrapper<const MeshRecord>>::Ok(std::cref(emplacedIt->second));
}

auto Manager::AcquireRayBuildMesh(resource::Handle<resource::MeshResource> handle,
                                  const resource::MeshResource& mesh)
    -> Result<render::RayBuildMeshLease> {
    DUCT_TRY_ASSIGN(const auto resident, GetOrUploadMesh(handle, mesh));
    auto& record = meshes_.at(handle);
    if (resident.get().state != State::Resident) {
        return Result<render::RayBuildMeshLease>::Err(ErrorCode::InvalidState,
                                                      "Ray build mesh upload has not committed",
                                                      ErrorSubsystem::Rendering);
    }
    if (!record.rayBuildMesh) {
        record.rayBuildMesh = std::make_shared<const render::RayBuildMesh>(
            render::RayBuildMesh{.vertices = record.vertexBuffer,
                                 .indices = record.indexBuffer,
                                 .vertexCount = record.vertexCount,
                                 .vertexStride = sizeof(resource::StaticMeshVertex),
                                 .positionOffset = offsetof(resource::StaticMeshVertex, position)});
    }
    return Result<render::RayBuildMeshLease>::Ok(record.rayBuildMesh);
}

auto Manager::GetLightmapFallback(UploadTransaction* transaction)
    -> Result<std::reference_wrapper<const LightmapAtlasRecord>> {
    if (!DeviceAvailable())
        return Result<std::reference_wrapper<const LightmapAtlasRecord>>::Err(
            ErrorCode::DeviceLost, "Cannot prepare lightmap fallback without a live device",
            ErrorSubsystem::Rendering);
    DUCT_TRY(ValidateUploadTransaction(transaction));
    if (!lightmapFallback_) {
        DUCT_TRY_ASSIGN(lightmapFallback_,
                        UploadLightmapAtlas(*device_, *gpuRuntime_,
                                            {.pageWidth = 1,
                                             .pageHeight = 1,
                                             .planes = resource::LightmapPlaneSource::FromMemory(
                                                 std::vector<std::byte>(16))},
                                            transaction ? &transaction->impl_->batch : nullptr));
        // Only the owning transaction can see the queued fallback before it commits.
        if (transaction != nullptr) {
            transaction->impl_->rollbackActions.emplace_back([this] {
                if (lightmapFallback_) {
                    DestroyLightmapRecord(*lightmapFallback_);
                    lightmapFallback_.reset();
                }
            });
        }
    }
    return Result<std::reference_wrapper<const LightmapAtlasRecord>>::Ok(
        std::cref(*lightmapFallback_));
}

auto Manager::GetOrUploadLightmap(LightmapHandle handle, const resource::LightmapResource& lightmap)
    -> Result<std::reference_wrapper<const LightmapAtlasRecord>> {
    if (!DeviceAvailable())
        return Result<std::reference_wrapper<const LightmapAtlasRecord>>::Err(
            ErrorCode::DeviceLost, "Cannot prepare lightmap atlas without a live device",
            ErrorSubsystem::Rendering);
    const auto existing = lightmaps_.find(handle);
    if (existing != lightmaps_.end())
        return Result<std::reference_wrapper<const LightmapAtlasRecord>>::Ok(
            std::cref(existing->second));
    DUCT_TRY_ASSIGN(auto uploaded, UploadLightmapAtlas(*device_, *gpuRuntime_, lightmap.GetDesc()));
    const auto inserted = lightmaps_.emplace(handle, std::move(uploaded)).first;
    RecomputeMetrics();
    return Result<std::reference_wrapper<const LightmapAtlasRecord>>::Ok(
        std::cref(inserted->second));
}

auto Manager::CreateTextureRecord(resource::Handle<resource::TextureResource> handle,
                                  const resource::TextureResource& texture,
                                  std::string_view debugName, TexturePolicy policy,
                                  UploadTransaction* transaction) -> Result<TextureRecord> {
    auto rhiFormat = TextureFormatToRhi(texture.GetFormat());
    if (rhiFormat.IsErr()) {
        return Result<TextureRecord>::Err(std::move(rhiFormat).TakeError());
    }

    rhi::TextureDesc desc{};
    desc.width = texture.GetWidth();
    desc.height = texture.GetHeight();
    desc.format = rhiFormat.Unwrap();
    if (texture.GetFormat() == resource::TextureFormat::R8G8B8A8_UNorm ||
        texture.GetFormat() == resource::TextureFormat::R8G8B8A8_SRGB) {
        desc.format = policy.colorSpace == resource::MaterialColorSpace::SRGB
                          ? rhi::Format::R8G8B8A8_SRGB
                          : rhi::Format::R8G8B8A8_UNorm;
    }
    desc.mipLevels = texture.GetMipLevels();
    desc.usage = rhi::TextureUsage::Sampled | rhi::TextureUsage::TransferDst;
    const std::string debugNameStorage{debugName};
    desc.debugName = debugNameStorage.c_str();

    const auto block = rhi::FormatBlockLayout(desc.format);
    if (block.compressed) {
        DUCT_TRY(rhi::ValidateTextureFormatSupport(
            desc, device_->QueryTextureFormatSupport(desc.format), true));
    }
    auto textureResult = gpuRuntime_->CreateTexture(desc);
    if (textureResult.IsErr()) {
        return Result<TextureRecord>::Err(std::move(textureResult).TakeError());
    }

    TextureRecord record;
    record.handle = NextTextureHandle();
    record.state = transaction == nullptr ? State::Resident : State::Uploading;
    record.resourceHandle = handle;
    record.colorSpace = policy.colorSpace;
    record.texture = std::move(textureResult).Unwrap();
    record.format = desc.format;
    record.width = texture.GetWidth();
    record.height = texture.GetHeight();
    record.mipLevels = desc.mipLevels;
    record.arrayLayers = desc.arrayLayers;
    record.residentByteSize = texture.GetData().size();
    record.compression = {.profile = block.compressed
                                         ? rhi::TextureCompressionProfile::BC
                                         : rhi::TextureCompressionProfile::Uncompressed,
                          .blockLayout = block};

    for (std::uint32_t level = 0; level < record.mipLevels; ++level) {
        gpu_runtime::TextureUploadRequest upload;
        upload.dst = record.texture;
        upload.mipLevel = level;
        upload.width = (std::max)(texture.GetWidth() >> level, 1U);
        upload.height = (std::max)(texture.GetHeight() >> level, 1U);
        upload.format = desc.format;
        upload.data = texture.GetMipData(level);
        auto uploaded = transaction != nullptr
                            ? gpuRuntime_->QueueUpload(transaction->impl_->batch, upload)
                            : gpuRuntime_->UploadTexture2D(upload).AndThen([&](auto token) {
                                  return gpuRuntime_->ConsumeUpload(std::move(token));
                              });
        if (uploaded.IsErr()) {
            auto retired = gpu_runtime::RetireAfterCompletedWork(*gpuRuntime_, record.texture,
                                                                 "render_residency_texture_error");
            return Result<TextureRecord>::Err(
                AttachCleanupFailure(std::move(uploaded).TakeError(), std::move(retired),
                                     "render_residency_texture_error"));
        }
    }
    record.mipReadiness = ReadyVector(record.mipLevels);
    record.layerReadiness = ReadyVector(record.arrayLayers);
    return Result<TextureRecord>::Ok(std::move(record));
}

auto Manager::GetOrUploadTexture(resource::Handle<resource::TextureResource> handle,
                                 const resource::TextureResource& texture, TexturePolicy policy,
                                 UploadTransaction* transaction)
    -> Result<std::reference_wrapper<const TextureRecord>> {
    if (!DeviceAvailable()) {
        return Result<std::reference_wrapper<const TextureRecord>>::Err(
            ErrorCode::DeviceLost, "RenderResidency: device is not available for texture residency",
            duct::ErrorSubsystem::Rendering);
    }
    auto transactionValidation = ValidateUploadTransaction(transaction);
    if (transactionValidation.IsErr()) {
        return Result<std::reference_wrapper<const TextureRecord>>::Err(
            std::move(transactionValidation).TakeError());
    }
    const TextureKey key{.resource = handle, .policy = policy};
    auto it = textures_.find(key);
    if (it != textures_.end()) {
        it->second.lastUseFrame = frameIndex_;
        return Result<std::reference_wrapper<const TextureRecord>>::Ok(std::cref(it->second));
    }

    auto record = [&]() -> Result<TextureRecord> {
        if (!policy.packEnvironmentLut)
            return CreateTextureRecord(handle, texture, "render_residency_texture", policy,
                                       transaction);
        DUCT_TRY_ASSIGN(auto atlas,
                        PackEnvironmentLut(
                            &texture, device_->GetFeatureProfile().limits.maxTexture2DDimension));
        return CreateTextureRecord(handle, atlas, "render_residency_environment_lut", policy,
                                   transaction);
    }();
    if (record.IsErr()) {
        ++metrics_.cumulative.failedRequests;
        return Result<std::reference_wrapper<const TextureRecord>>::Err(
            std::move(record).TakeError());
    }
    auto value = std::move(record).Unwrap();
    value.lastUseFrame = frameIndex_;
    auto [emplacedIt, emplaced] = textures_.emplace(key, std::move(value));
    (void)emplaced;
    if (transaction != nullptr) {
        RegisterTransactionEntryActions(*transaction, textures_, key,
                                        &Manager::DestroyTextureRecord);
    }
    RecomputeMetrics();
    return Result<std::reference_wrapper<const TextureRecord>>::Ok(std::cref(emplacedIt->second));
}

auto Manager::CreateExplicitTextureEntry(const resource::TextureResource& texture,
                                         std::string_view policyKey, TexturePolicy policy,
                                         UploadTransaction* transaction)
    -> Result<std::reference_wrapper<const TextureRecord>> {
    if (!DeviceAvailable()) {
        return Result<std::reference_wrapper<const TextureRecord>>::Err(
            ErrorCode::DeviceLost,
            "RenderResidency: device is not available for explicit texture residency",
            duct::ErrorSubsystem::Rendering);
    }
    auto transactionValidation = ValidateUploadTransaction(transaction);
    if (transactionValidation.IsErr()) {
        return Result<std::reference_wrapper<const TextureRecord>>::Err(
            std::move(transactionValidation).TakeError());
    }
    if (policyKey.empty()) {
        return Result<std::reference_wrapper<const TextureRecord>>::Err(
            ErrorCode::InvalidData,
            "RenderResidency: explicit texture policy key must not be empty",
            duct::ErrorSubsystem::Rendering);
    }
    const std::string key{policyKey};
    auto existing = explicitTextures_.find(key);
    if (existing != explicitTextures_.end()) {
        existing->second.lastUseFrame = frameIndex_;
        return Result<std::reference_wrapper<const TextureRecord>>::Ok(std::cref(existing->second));
    }

    auto record = CreateTextureRecord({}, texture, policyKey, policy, transaction);
    if (record.IsErr()) {
        ++metrics_.cumulative.failedRequests;
        return Result<std::reference_wrapper<const TextureRecord>>::Err(
            std::move(record).TakeError());
    }
    auto value = std::move(record).Unwrap();
    value.explicitPolicyKey = key;
    value.lastUseFrame = frameIndex_;
    auto [emplacedIt, emplaced] = explicitTextures_.emplace(key, std::move(value));
    (void)emplaced;
    if (transaction != nullptr) {
        RegisterTransactionEntryActions(*transaction, explicitTextures_, key,
                                        &Manager::DestroyTextureRecord);
    }
    RecomputeMetrics();
    return Result<std::reference_wrapper<const TextureRecord>>::Ok(std::cref(emplacedIt->second));
}

auto Manager::CreateMaterialRecord(const resource::MaterialResource& material,
                                   const TextureRecord& albedoTexture,
                                   const TextureRecord& normalTexture,
                                   const TextureRecord& metallicRoughnessTexture,
                                   const TextureRecord& emissiveTexture,
                                   const TextureRecord& occlusionTexture, float mipLodBias)
    -> Result<MaterialRecord> {
    MaterialRecord record;
    record.state = State::Resident;
    record.albedoTexture = albedoTexture.handle;
    record.normalTexture = normalTexture.handle;
    record.metallicRoughnessTexture = metallicRoughnessTexture.handle;
    record.emissiveTexture = emissiveTexture.handle;
    record.occlusionTexture = occlusionTexture.handle;
    record.baseColorFactor = material.GetBaseColorFactor();
    record.emissiveFactor = material.GetEmissiveFactor();
    record.normalScale = material.GetNormalScale();
    record.metallicFactor = material.GetMetallicFactor();
    record.roughnessFactor = material.GetRoughnessFactor();
    record.alphaMode = material.GetAlphaMode();
    record.alphaCutoff = material.GetAlphaCutoff();
    record.doubleSided = material.IsDoubleSided();
    const std::uint64_t materialUniformRange =
        AlignUniformBindingRange(*gpuRuntime_, sizeof(MaterialUniforms));
    record.residentByteSize = static_cast<std::size_t>(materialUniformRange);

    MaterialUniforms uniforms{
        .baseColorFactor = material.GetBaseColorFactor(),
        .emissiveAndNormalScale = {material.GetEmissiveFactor().x, material.GetEmissiveFactor().y,
                                   material.GetEmissiveFactor().z, material.GetNormalScale()},
        .metallicRoughnessPadding = {material.GetMetallicFactor(), material.GetRoughnessFactor(),
                                     material.GetOcclusionStrength(),
                                     normalTexture.format == rhi::Format::BC5_UNorm ? 1.F : 0.F},
        .alphaParams = {material.GetAlphaCutoff(), static_cast<float>(material.GetAlphaMode()),
                        material.IsDoubleSided() ? 1.0f : 0.0f, 0.0f},
    };

    for (const auto& entry : material.TextureRefs()) {
        const auto& transform = entry.binding->sampling.transform;
        const float cosine = std::cos(transform.rotation);
        const float sine = std::sin(transform.rotation);
        const auto row = static_cast<std::size_t>(entry.slot) * 2;
        uniforms.uvRows[row] = {cosine * transform.scale.x, -sine * transform.scale.y,
                                transform.offset.x,
                                entry.binding->sampling.texCoord == 1 ? 1.0F : 0.0F};
        uniforms.uvRows[row + 1] = {sine * transform.scale.x, cosine * transform.scale.y,
                                    transform.offset.y, 0};
    }

    rhi::BufferDesc uboDesc{};
    uboDesc.size = materialUniformRange;
    uboDesc.usage = rhi::BufferUsage::Uniform;
    uboDesc.memoryUsage = rhi::MemoryUsage::CpuToGpu;
    uboDesc.debugName = "render_residency_material_ubo";
    auto uboResult = gpuRuntime_->CreateBuffer(uboDesc);
    if (uboResult.IsErr()) {
        return Result<MaterialRecord>::Err(std::move(uboResult).TakeError());
    }
    record.materialUBO = std::move(uboResult).Unwrap();

    gpu_runtime::BufferUploadRequest upload;
    upload.dst = record.materialUBO;
    upload.data = std::as_bytes(std::span{&uniforms, 1});
    auto uploadResult = gpuRuntime_->UploadBuffer(upload);
    if (uploadResult.IsErr()) {
        auto retireResult = gpu_runtime::RetireAfterCompletedWork(
            *gpuRuntime_, record.materialUBO, "render_residency_material_error");
        return Result<MaterialRecord>::Err(AttachCleanupFailure(std::move(uploadResult).TakeError(),
                                                                std::move(retireResult),
                                                                "render_residency_material_error"));
    }
    auto consumeResult = gpuRuntime_->ConsumeUpload(uploadResult.Unwrap());
    if (consumeResult.IsErr()) {
        auto retireResult = gpu_runtime::RetireAfterCompletedWork(
            *gpuRuntime_, record.materialUBO, "render_residency_material_error");
        return Result<MaterialRecord>::Err(
            AttachCleanupFailure(std::move(consumeResult).TakeError(), std::move(retireResult),
                                 "render_residency_material_error"));
    }

    auto bindGroupResult = gpuRuntime_->AllocateBindGroup(gpu_runtime::BindGroupDesc{
        .layout = materialBindGroupLayout_,
        .scope = gpu_runtime::DescriptorScope::Global,
        .kind = gpu_runtime::DescriptorKind::SampledTexture,
        .debugName = "render_residency_material_bind_group",
    });
    if (bindGroupResult.IsErr()) {
        auto retireResult = gpu_runtime::RetireAfterCompletedWork(
            *gpuRuntime_, record.materialUBO, "render_residency_material_error");
        return Result<MaterialRecord>::Err(
            AttachCleanupFailure(std::move(bindGroupResult).TakeError(), std::move(retireResult),
                                 "render_residency_material_error"));
    }
    record.bindGroup = std::move(bindGroupResult).Unwrap();
    const auto fail = [&](Error error) -> Result<MaterialRecord> {
        error = AttachCleanupFailure(
            std::move(error),
            gpu_runtime::RetireAfterCompletedWork(*gpuRuntime_, record.bindGroup,
                                                  "render_residency_material_bind_group_error"),
            "render_residency_material_bind_group_error");
        error = AttachCleanupFailure(
            std::move(error),
            gpu_runtime::RetireAfterCompletedWork(*gpuRuntime_, record.materialUBO,
                                                  "render_residency_material_error"),
            "render_residency_material_error");
        for (const auto sampler : record.samplers) {
            if (sampler.IsValid()) {
                error = AttachCleanupFailure(
                    std::move(error),
                    gpu_runtime::RetireAfterCompletedWork(
                        *gpuRuntime_, sampler, "render_residency_material_sampler_error"),
                    "render_residency_material_sampler_error");
            }
        }
        return Result<MaterialRecord>::Err(std::move(error));
    };

    const std::array textures{&albedoTexture, &normalTexture, &metallicRoughnessTexture,
                              &emissiveTexture, &occlusionTexture};
    for (const auto& entry : material.TextureRefs()) {
        const auto slot = static_cast<std::size_t>(entry.slot);
        const auto desc = MaterialSampler(
            entry.binding->sampling.sampler, textures[slot]->mipLevels,
            gpuRuntime_->GetDevice().GetFeatureProfile().limits.maxSamplerAnisotropy, mipLodBias);
        auto sampler = gpuRuntime_->AcquireSampler(desc);
        if (sampler.IsErr()) {
            return fail(std::move(sampler).TakeError());
        }
        record.samplers[slot] = sampler.Unwrap();
    }

    std::array<rhi::BindGroupWrite, 6> writes{{
        rhi::BindGroupWrite{
            .bindGroup = record.bindGroup,
            .binding = 0,
            .type = rhi::BindingType::UniformBuffer,
            .buffer =
                rhi::BufferBinding{
                    .buffer = record.materialUBO,
                    .offset = 0,
                    .range = materialUniformRange,
                },
        },
        rhi::BindGroupWrite{
            .bindGroup = record.bindGroup,
            .binding = 1,
            .type = rhi::BindingType::CombinedImageSampler,
            .image = rhi::CombinedImageSamplerBinding{.texture = albedoTexture.texture,
                                                      .sampler = record.samplers[0]},
        },
        rhi::BindGroupWrite{
            .bindGroup = record.bindGroup,
            .binding = 2,
            .type = rhi::BindingType::CombinedImageSampler,
            .image = rhi::CombinedImageSamplerBinding{.texture = normalTexture.texture,
                                                      .sampler = record.samplers[1]},
        },
        rhi::BindGroupWrite{
            .bindGroup = record.bindGroup,
            .binding = 3,
            .type = rhi::BindingType::CombinedImageSampler,
            .image = rhi::CombinedImageSamplerBinding{.texture = metallicRoughnessTexture.texture,
                                                      .sampler = record.samplers[2]},
        },
        rhi::BindGroupWrite{
            .bindGroup = record.bindGroup,
            .binding = 4,
            .type = rhi::BindingType::CombinedImageSampler,
            .image = rhi::CombinedImageSamplerBinding{.texture = emissiveTexture.texture,
                                                      .sampler = record.samplers[3]},
        },
        rhi::BindGroupWrite{
            .bindGroup = record.bindGroup,
            .binding = 5,
            .type = rhi::BindingType::CombinedImageSampler,
            .image = rhi::CombinedImageSamplerBinding{.texture = occlusionTexture.texture,
                                                      .sampler = record.samplers[4]},
        },
    }};
    auto updateResult = gpuRuntime_->UpdateBindGroup(writes);
    if (updateResult.IsErr()) {
        return fail(std::move(updateResult).TakeError());
    }
    return Result<MaterialRecord>::Ok(std::move(record));
}

auto Manager::SetMaterialTextureMipLodBias(float bias) -> Result<void> {
    if (!DeviceAvailable())
        return Result<void>::Err(ErrorCode::DeviceLost, "Material residency has no active device",
                                 ErrorSubsystem::Rendering);
    auto& device = gpuRuntime_->GetDevice();
    const float limit = device.GetFeatureProfile().limits.maxSamplerLodBias;
    const float next = std::clamp(bias, -limit, limit);
    if (std::abs(next - materialMipLodBias_) <= 1e-4F)
        return Result<void>::Ok();
    rhi::GpuRetirementToken token{.progress = device.GetLastSubmittedGpuProgress()};
    bool released = false;
    for (auto it = materials_.begin(); it != materials_.end();) {
        if (it->first.mipLodBias == 0.F) {
            ++it;
            continue;
        }
        if (!token.IsValid()) {
            DUCT_TRY_ASSIGN(token, device.IssueCompletedRetirementToken(
                                       rhi::GpuQueueClass::Graphics, "material_mip_bias"));
        }
        DUCT_TRY(RetireMaterialRecord(it->second, token));
        it = materials_.erase(it);
        released = true;
    }
    materialMipLodBias_ = next;
    if (released)
        RecomputeMetrics();
    return Result<void>::Ok();
}

auto Manager::GetOrUploadMaterial(
    resource::Handle<resource::MaterialResource> handle, const resource::MaterialResource& material,
    const TextureRecord& albedoTexture, const TextureRecord& normalTexture,
    const TextureRecord& metallicRoughnessTexture, const TextureRecord& emissiveTexture,
    const TextureRecord& occlusionTexture, UploadTransaction* transaction, bool useMipBias)
    -> Result<std::reference_wrapper<const MaterialRecord>> {
    if (!DeviceAvailable()) {
        return Result<std::reference_wrapper<const MaterialRecord>>::Err(
            ErrorCode::DeviceLost,
            "RenderResidency: device is not available for material residency",
            duct::ErrorSubsystem::Rendering);
    }
    auto transactionValidation = ValidateUploadTransaction(transaction);
    if (transactionValidation.IsErr()) {
        return Result<std::reference_wrapper<const MaterialRecord>>::Err(
            std::move(transactionValidation).TakeError());
    }

    auto layoutValidation = ValidateStandardPBRTextureBindings(
        albedoTexture, normalTexture, metallicRoughnessTexture, emissiveTexture, occlusionTexture);
    if (layoutValidation.IsErr()) {
        ++metrics_.cumulative.failedRequests;
        return Result<std::reference_wrapper<const MaterialRecord>>::Err(
            std::move(layoutValidation).TakeError());
    }

    float bias = 0.F;
    if (useMipBias && materialMipLodBias_ != 0.F) {
        const std::array textures{&albedoTexture, &normalTexture, &metallicRoughnessTexture,
                                  &emissiveTexture, &occlusionTexture};
        if (std::ranges::any_of(material.TextureRefs(), [&](const auto& entry) {
                return textures[static_cast<std::size_t>(entry.slot)]->mipLevels > 1 &&
                       UsesMaterialMips(entry.binding->sampling.sampler.minFilter);
            })) {
            bias = materialMipLodBias_;
        }
    }
    MaterialKey key{.material = handle,
                    .albedoTexture = albedoTexture.handle,
                    .normalTexture = normalTexture.handle,
                    .metallicRoughnessTexture = metallicRoughnessTexture.handle,
                    .emissiveTexture = emissiveTexture.handle,
                    .occlusionTexture = occlusionTexture.handle,
                    .mipLodBias = bias};
    auto it = materials_.find(key);
    if (it != materials_.end()) {
        it->second.lastUseFrame = frameIndex_;
        return Result<std::reference_wrapper<const MaterialRecord>>::Ok(std::cref(it->second));
    }
    auto record =
        CreateMaterialRecord(material, albedoTexture, normalTexture, metallicRoughnessTexture,
                             emissiveTexture, occlusionTexture, key.mipLodBias);
    if (record.IsErr()) {
        ++metrics_.cumulative.failedRequests;
        return Result<std::reference_wrapper<const MaterialRecord>>::Err(
            std::move(record).TakeError());
    }
    auto value = std::move(record).Unwrap();
    value.resourceHandle = handle;
    value.lastUseFrame = frameIndex_;
    if (transaction != nullptr) {
        value.state = State::Uploading;
    }
    auto [emplacedIt, emplaced] = materials_.emplace(key, std::move(value));
    (void)emplaced;
    if (transaction != nullptr) {
        RegisterTransactionEntryActions(*transaction, materials_, key,
                                        &Manager::DestroyMaterialRecord);
    }
    RecomputeMetrics();
    return Result<std::reference_wrapper<const MaterialRecord>>::Ok(std::cref(emplacedIt->second));
}

auto Manager::CreateExplicitMaterialEntry(
    std::string_view policyKey, const resource::MaterialResource& material,
    const TextureRecord& albedoTexture, const TextureRecord& normalTexture,
    const TextureRecord& metallicRoughnessTexture, const TextureRecord& emissiveTexture,
    const TextureRecord& occlusionTexture, UploadTransaction* transaction)
    -> Result<std::reference_wrapper<const MaterialRecord>> {
    if (!DeviceAvailable()) {
        return Result<std::reference_wrapper<const MaterialRecord>>::Err(
            ErrorCode::DeviceLost,
            "RenderResidency: device is not available for explicit material residency",
            duct::ErrorSubsystem::Rendering);
    }
    auto transactionValidation = ValidateUploadTransaction(transaction);
    if (transactionValidation.IsErr()) {
        return Result<std::reference_wrapper<const MaterialRecord>>::Err(
            std::move(transactionValidation).TakeError());
    }
    if (policyKey.empty()) {
        return Result<std::reference_wrapper<const MaterialRecord>>::Err(
            ErrorCode::InvalidData,
            "RenderResidency: explicit material policy key must not be empty",
            duct::ErrorSubsystem::Rendering);
    }
    auto layoutValidation = ValidateStandardPBRTextureBindings(
        albedoTexture, normalTexture, metallicRoughnessTexture, emissiveTexture, occlusionTexture);
    if (layoutValidation.IsErr()) {
        ++metrics_.cumulative.failedRequests;
        return Result<std::reference_wrapper<const MaterialRecord>>::Err(
            std::move(layoutValidation).TakeError());
    }
    const std::string key{policyKey};
    auto existing = explicitMaterials_.find(key);
    if (existing != explicitMaterials_.end()) {
        existing->second.lastUseFrame = frameIndex_;
        return Result<std::reference_wrapper<const MaterialRecord>>::Ok(
            std::cref(existing->second));
    }
    auto record = CreateMaterialRecord(material, albedoTexture, normalTexture,
                                       metallicRoughnessTexture, emissiveTexture, occlusionTexture);
    if (record.IsErr()) {
        ++metrics_.cumulative.failedRequests;
        return Result<std::reference_wrapper<const MaterialRecord>>::Err(
            std::move(record).TakeError());
    }
    auto value = std::move(record).Unwrap();
    value.lastUseFrame = frameIndex_;
    if (transaction != nullptr) {
        value.state = State::Uploading;
    }
    auto [emplacedIt, emplaced] = explicitMaterials_.emplace(key, std::move(value));
    (void)emplaced;
    if (transaction != nullptr) {
        RegisterTransactionEntryActions(*transaction, explicitMaterials_, key,
                                        &Manager::DestroyMaterialRecord);
    }
    RecomputeMetrics();
    return Result<std::reference_wrapper<const MaterialRecord>>::Ok(std::cref(emplacedIt->second));
}

auto Manager::CreateEnvironmentRecord(const resource::EnvironmentResource& environment,
                                      const TextureRecord& brdfLut, EnvironmentKey handle,
                                      UploadTransaction* transaction) -> Result<EnvironmentRecord> {
    auto validation = ValidateEnvironmentForResidency(environment);
    if (validation.IsErr()) {
        return Result<EnvironmentRecord>::Err(std::move(validation).TakeError());
    }

    EnvironmentRecord record;
    record.state = transaction == nullptr ? State::Resident : State::Uploading;
    record.resourceHandle = handle;
    record.maxPrefilterLod = environment.GetMaxPrefilterLod();

    auto env = UploadCube(*gpuRuntime_, *device_, environment.GetEnvCubemapSize(),
                          environment.GetEnvCubemapMipLevels(), environment.GetEnvCubemapData(),
                          "render_residency_environment_env",
                          transaction == nullptr ? nullptr : &transaction->impl_->batch,
                          environment.GetEnvCubemapFormat());
    if (env.IsErr()) {
        return Result<EnvironmentRecord>::Err(std::move(env).TakeError());
    }
    record.envCubemap = std::move(env).Unwrap();

    auto irradiance =
        UploadCube(*gpuRuntime_, *device_, environment.GetIrradianceSize(), 1,
                   environment.GetIrradianceData(), "render_residency_environment_irradiance",
                   transaction == nullptr ? nullptr : &transaction->impl_->batch,
                   environment.GetIrradianceFormat());
    if (irradiance.IsErr()) {
        DestroyEnvironmentRecord(record);
        return Result<EnvironmentRecord>::Err(std::move(irradiance).TakeError());
    }
    record.irradianceCubemap = std::move(irradiance).Unwrap();

    auto prefilter = UploadCube(*gpuRuntime_, *device_, environment.GetPrefilterSize(),
                                environment.GetPrefilterMipLevels(), environment.GetPrefilterData(),
                                "render_residency_environment_prefilter",
                                transaction == nullptr ? nullptr : &transaction->impl_->batch,
                                environment.GetPrefilterFormat());
    if (prefilter.IsErr()) {
        DestroyEnvironmentRecord(record);
        return Result<EnvironmentRecord>::Err(std::move(prefilter).TakeError());
    }
    record.prefilterCubemap = std::move(prefilter).Unwrap();

    auto envSampler = CreateSampler(*gpuRuntime_, "render_residency_environment_env_sampler",
                                    rhi::AddressMode::ClampToEdge, 0.0F);
    if (envSampler.IsErr()) {
        DestroyEnvironmentRecord(record);
        return Result<EnvironmentRecord>::Err(std::move(envSampler).TakeError());
    }
    record.envCubemap.sampler = std::move(envSampler).Unwrap();
    auto irradianceSampler =
        CreateSampler(*gpuRuntime_, "render_residency_environment_irradiance_sampler",
                      rhi::AddressMode::ClampToEdge, 0.0F);
    if (irradianceSampler.IsErr()) {
        DestroyEnvironmentRecord(record);
        return Result<EnvironmentRecord>::Err(std::move(irradianceSampler).TakeError());
    }
    record.irradianceCubemap.sampler = std::move(irradianceSampler).Unwrap();
    auto prefilterSampler =
        CreateSampler(*gpuRuntime_, "render_residency_environment_prefilter_sampler",
                      rhi::AddressMode::ClampToEdge, environment.GetMaxPrefilterLod());
    if (prefilterSampler.IsErr()) {
        DestroyEnvironmentRecord(record);
        return Result<EnvironmentRecord>::Err(std::move(prefilterSampler).TakeError());
    }
    record.prefilterCubemap.sampler = std::move(prefilterSampler).Unwrap();

    record.brdfLut.texture = brdfLut.texture;
    auto brdfSampler = CreateSampler(*gpuRuntime_, "render_residency_environment_brdf_sampler",
                                     rhi::AddressMode::ClampToEdge, 0.0F);
    if (brdfSampler.IsErr()) {
        DestroyEnvironmentRecord(record);
        return Result<EnvironmentRecord>::Err(std::move(brdfSampler).TakeError());
    }
    record.ownedBrdfLutSampler = brdfSampler.Unwrap();
    record.brdfLut.sampler = record.ownedBrdfLutSampler;
    record.brdfLut.mipReadiness = brdfLut.mipReadiness;
    record.brdfLut.layerReadiness = brdfLut.layerReadiness;

    auto params = CreateEnvironmentParams(*gpuRuntime_, environment.GetMaxPrefilterLod());
    if (params.IsErr()) {
        DestroyEnvironmentRecord(record);
        return Result<EnvironmentRecord>::Err(std::move(params).TakeError());
    }
    record.paramsUBO = std::move(params).Unwrap();

    auto bind = CreateEnvironmentBindGroup(*gpuRuntime_, environmentBindGroupLayout_, record);
    if (bind.IsErr()) {
        DestroyEnvironmentRecord(record);
        return Result<EnvironmentRecord>::Err(std::move(bind).TakeError());
    }
    record.residentByteSize =
        environment.GetEnvCubemapData().size() + environment.GetIrradianceData().size() +
        environment.GetPrefilterData().size() +
        static_cast<std::size_t>(
            AlignUniformBindingRange(*gpuRuntime_, sizeof(EnvironmentUniforms)));
    return Result<EnvironmentRecord>::Ok(std::move(record));
}

auto Manager::GetOrUploadEnvironment(resource::Handle<resource::EnvironmentResource> handle,
                                     const resource::EnvironmentResource& environment,
                                     const TextureRecord& brdfLut, UploadTransaction* transaction)
    -> Result<std::reference_wrapper<const EnvironmentRecord>> {
    if (!DeviceAvailable()) {
        return Result<std::reference_wrapper<const EnvironmentRecord>>::Err(
            ErrorCode::DeviceLost,
            "RenderResidency: device is not available for environment residency",
            duct::ErrorSubsystem::Rendering);
    }
    auto transactionValidation = ValidateUploadTransaction(transaction);
    if (transactionValidation.IsErr()) {
        return Result<std::reference_wrapper<const EnvironmentRecord>>::Err(
            std::move(transactionValidation).TakeError());
    }
    auto it = environments_.find(handle);
    if (it != environments_.end()) {
        it->second.lastUseFrame = frameIndex_;
        return Result<std::reference_wrapper<const EnvironmentRecord>>::Ok(std::cref(it->second));
    }
    auto record = CreateEnvironmentRecord(environment, brdfLut, handle, transaction);
    if (record.IsErr()) {
        ++metrics_.cumulative.failedRequests;
        return Result<std::reference_wrapper<const EnvironmentRecord>>::Err(
            std::move(record).TakeError());
    }
    auto value = std::move(record).Unwrap();
    value.lastUseFrame = frameIndex_;
    auto [emplacedIt, emplaced] = environments_.emplace(handle, std::move(value));
    (void)emplaced;
    if (transaction != nullptr) {
        RegisterTransactionEntryActions(*transaction, environments_, handle,
                                        &Manager::DestroyEnvironmentRecord);
    }
    RecomputeMetrics();
    return Result<std::reference_wrapper<const EnvironmentRecord>>::Ok(
        std::cref(emplacedIt->second));
}

auto Manager::CreateInertEnvironmentRecord(UploadTransaction* transaction)
    -> Result<EnvironmentRecord> {
    EnvironmentRecord record;
    record.state = transaction == nullptr ? State::Resident : State::Uploading;
    record.inert = true;

    std::vector<std::byte> blackCube(6U * kRgba16fBytesPerTexel, std::byte{0});
    DUCT_TRY_ASSIGN(
        auto inertLut,
        PackEnvironmentLut(nullptr, device_->GetFeatureProfile().limits.maxTexture2DDimension));

    auto env = UploadCube(*gpuRuntime_, *device_, 1, 1, blackCube, "render_residency_inert_env",
                          transaction == nullptr ? nullptr : &transaction->impl_->batch);
    if (env.IsErr()) {
        return Result<EnvironmentRecord>::Err(std::move(env).TakeError());
    }
    record.envCubemap = std::move(env).Unwrap();
    auto irradiance =
        UploadCube(*gpuRuntime_, *device_, 1, 1, blackCube, "render_residency_inert_irradiance",
                   transaction == nullptr ? nullptr : &transaction->impl_->batch);
    if (irradiance.IsErr()) {
        DestroyEnvironmentRecord(record);
        return Result<EnvironmentRecord>::Err(std::move(irradiance).TakeError());
    }
    record.irradianceCubemap = std::move(irradiance).Unwrap();
    auto prefilter =
        UploadCube(*gpuRuntime_, *device_, 1, 1, blackCube, "render_residency_inert_prefilter",
                   transaction == nullptr ? nullptr : &transaction->impl_->batch);
    if (prefilter.IsErr()) {
        DestroyEnvironmentRecord(record);
        return Result<EnvironmentRecord>::Err(std::move(prefilter).TakeError());
    }
    record.prefilterCubemap = std::move(prefilter).Unwrap();

    rhi::TextureDesc brdfDesc{};
    brdfDesc.width = inertLut.GetWidth();
    brdfDesc.height = inertLut.GetHeight();
    brdfDesc.format = rhi::Format::R16G16B16A16_SFloat;
    brdfDesc.usage = rhi::TextureUsage::Sampled | rhi::TextureUsage::TransferDst;
    brdfDesc.debugName = "render_residency_inert_brdf";
    auto brdfTexture = gpuRuntime_->CreateTexture(brdfDesc);
    if (brdfTexture.IsErr()) {
        DestroyEnvironmentRecord(record);
        return Result<EnvironmentRecord>::Err(std::move(brdfTexture).TakeError());
    }
    record.ownedBrdfLut = std::move(brdfTexture).Unwrap();
    record.brdfLut.texture = record.ownedBrdfLut;

    gpu_runtime::TextureUploadRequest brdfUpload;
    brdfUpload.dst = record.ownedBrdfLut;
    brdfUpload.width = brdfDesc.width;
    brdfUpload.height = brdfDesc.height;
    brdfUpload.format = brdfDesc.format;
    brdfUpload.data = inertLut.GetMipData(0);
    auto brdfUploadResult = transaction != nullptr
                                ? gpuRuntime_->QueueUpload(transaction->impl_->batch, brdfUpload)
                                : gpuRuntime_->UploadTexture2D(brdfUpload).AndThen([&](auto token) {
                                      return gpuRuntime_->ConsumeUpload(std::move(token));
                                  });
    if (brdfUploadResult.IsErr()) {
        DestroyEnvironmentRecord(record);
        return Result<EnvironmentRecord>::Err(std::move(brdfUploadResult).TakeError());
    }
    auto envSampler = CreateSampler(*gpuRuntime_, "render_residency_inert_env_sampler",
                                    rhi::AddressMode::ClampToEdge, 0.0F);
    if (envSampler.IsErr()) {
        DestroyEnvironmentRecord(record);
        return Result<EnvironmentRecord>::Err(std::move(envSampler).TakeError());
    }
    record.envCubemap.sampler = std::move(envSampler).Unwrap();
    auto irradianceSampler =
        CreateSampler(*gpuRuntime_, "render_residency_inert_irradiance_sampler",
                      rhi::AddressMode::ClampToEdge, 0.0F);
    if (irradianceSampler.IsErr()) {
        DestroyEnvironmentRecord(record);
        return Result<EnvironmentRecord>::Err(std::move(irradianceSampler).TakeError());
    }
    record.irradianceCubemap.sampler = std::move(irradianceSampler).Unwrap();
    auto prefilterSampler = CreateSampler(*gpuRuntime_, "render_residency_inert_prefilter_sampler",
                                          rhi::AddressMode::ClampToEdge, 0.0F);
    if (prefilterSampler.IsErr()) {
        DestroyEnvironmentRecord(record);
        return Result<EnvironmentRecord>::Err(std::move(prefilterSampler).TakeError());
    }
    record.prefilterCubemap.sampler = std::move(prefilterSampler).Unwrap();
    auto brdfSampler = CreateSampler(*gpuRuntime_, "render_residency_inert_brdf_sampler",
                                     rhi::AddressMode::ClampToEdge, 0.0F);
    if (brdfSampler.IsErr()) {
        DestroyEnvironmentRecord(record);
        return Result<EnvironmentRecord>::Err(std::move(brdfSampler).TakeError());
    }
    record.ownedBrdfLutSampler = std::move(brdfSampler).Unwrap();
    record.brdfLut.sampler = record.ownedBrdfLutSampler;
    record.brdfLut.mipReadiness = ReadyVector(1);
    record.brdfLut.layerReadiness = ReadyVector(1);

    auto params = CreateEnvironmentParams(*gpuRuntime_, 0.0F);
    if (params.IsErr()) {
        DestroyEnvironmentRecord(record);
        return Result<EnvironmentRecord>::Err(std::move(params).TakeError());
    }
    record.paramsUBO = std::move(params).Unwrap();
    auto bind = CreateEnvironmentBindGroup(*gpuRuntime_, environmentBindGroupLayout_, record);
    if (bind.IsErr()) {
        DestroyEnvironmentRecord(record);
        return Result<EnvironmentRecord>::Err(std::move(bind).TakeError());
    }
    record.residentByteSize = blackCube.size() * 3U + inertLut.GetByteSize() +
                              static_cast<std::size_t>(AlignUniformBindingRange(
                                  *gpuRuntime_, sizeof(EnvironmentUniforms)));
    return Result<EnvironmentRecord>::Ok(std::move(record));
}

auto Manager::GetOrUploadReflectionProbe(resource::Handle<resource::ReflectionProbeResource> handle,
                                         const resource::ReflectionProbeResource& probe,
                                         UploadTransaction* transaction)
    -> Result<std::reference_wrapper<const ReflectionProbeRecord>> {
    using Return = Result<std::reference_wrapper<const ReflectionProbeRecord>>;
    if (!DeviceAvailable())
        return Return::Err(ErrorCode::DeviceLost, "Reflection residency device unavailable",
                           ErrorSubsystem::Rendering);
    DUCT_TRY(ValidateUploadTransaction(transaction));
    if (auto it = reflectionProbes_.find(handle); it != reflectionProbes_.end()) {
        it->second.lastUseFrame = frameIndex_;
        return Return::Ok(std::cref(it->second));
    }
    const auto& desc = probe.GetDesc();
    DUCT_TRY(resource::ValidateReflectionProbe(desc));
    ReflectionProbeRecord record;
    record.resourceHandle = handle;
    record.lastUseFrame = frameIndex_;
    record.state = transaction ? State::Uploading : State::Resident;
    record.residentByteSize = desc.pixels.size();
    DUCT_TRY_ASSIGN(record.cubemap,
                    UploadCube(*gpuRuntime_, *device_, desc.size, desc.mipLevels, desc.pixels,
                               "reflection_probe",
                               transaction ? &transaction->impl_->batch : nullptr, desc.format));
    auto sampler =
        CreateSampler(*gpuRuntime_, "reflection_probe_sampler", rhi::AddressMode::ClampToEdge,
                      static_cast<float>(desc.mipLevels - 1));
    if (sampler.IsErr()) {
        DestroyReflectionProbeRecord(record);
        return Return::Err(std::move(sampler).TakeError());
    }
    record.cubemap.sampler = sampler.Unwrap();
    auto it = reflectionProbes_.emplace(handle, std::move(record)).first;
    if (transaction)
        RegisterTransactionEntryActions(*transaction, reflectionProbes_, handle,
                                        &Manager::DestroyReflectionProbeRecord);
    RecomputeMetrics();
    return Return::Ok(std::cref(it->second));
}

void Manager::DestroyReflectionProbeRecord(ReflectionProbeRecord& record) noexcept {
    if (DeviceAvailable()) {
        if (record.cubemap.texture.IsValid())
            RetireOrFatal(*gpuRuntime_, record.cubemap.texture, "reflection_probe_texture");
        if (record.cubemap.sampler.IsValid())
            RetireOrFatal(*gpuRuntime_, record.cubemap.sampler, "reflection_probe_sampler");
    }
    record = {};
}

auto Manager::GetIrradianceFallbackTexture(bool distance, UploadTransaction* transaction)
    -> Result<std::reference_wrapper<const TextureRecord>> {
    const auto format = distance ? resource::TextureFormat::R16G16_SFloat
                                 : resource::TextureFormat::R16G16B16A16_SFloat;
    const resource::TextureResource texture(1, 1, format, std::vector<std::byte>(distance ? 4 : 8));
    return CreateExplicitTextureEntry(
        texture, distance ? "irradiance_fallback_distance" : "irradiance_fallback_energy",
        {.colorSpace = resource::MaterialColorSpace::Linear}, transaction);
}

auto Manager::GetOrUploadIrradianceVolume(
    resource::Handle<resource::IrradianceVolumeResource> handle,
    const resource::IrradianceVolumeResource& volume, UploadTransaction* transaction)
    -> Result<std::reference_wrapper<const IrradianceVolumeRecord>> {
    const std::array inputs{IrradianceVolumeInput{handle, volume}};
    return GetOrUploadIrradianceVolumes(inputs, transaction);
}
auto Manager::GetOrUploadIrradianceVolumes(std::span<const IrradianceVolumeInput> volumes,
                                           UploadTransaction* transaction)
    -> Result<std::reference_wrapper<const IrradianceVolumeRecord>> {
    using Return = Result<std::reference_wrapper<const IrradianceVolumeRecord>>;
    if (!DeviceAvailable())
        return Return::Err(ErrorCode::DeviceLost, "Irradiance residency device unavailable",
                           ErrorSubsystem::Rendering);
    DUCT_TRY(ValidateUploadTransaction(transaction));
    if (volumes.empty())
        return Return::Err(ErrorCode::InvalidData, "Irradiance residency requires a volume",
                           ErrorSubsystem::Rendering);
    IrradianceKey key;
    for (const auto& input : volumes)
        key.sources.push_back(input.handle);
    if (auto it = irradianceVolumes_.find(key); it != irradianceVolumes_.end()) {
        it->second.lastUseFrame = frameIndex_;
        return Return::Ok(std::cref(it->second));
    }
    std::vector<resource::IrradianceVolumeResourceDesc> descriptions;
    for (const auto& input : volumes) {
        const auto& desc = input.volume.get().GetDesc();
        DUCT_TRY(resource::ValidateIrradianceVolume(desc));
        descriptions.push_back(
            {.volumeId = desc.volumeId, .grid = desc.grid, .maxDistance = desc.maxDistance});
    }
    IrradianceVolumeRecord record;
    record.resourceHandles = key.sources;
    record.layout = render_assets::MakeIrradianceSetLayout(descriptions);
    DUCT_TRY(render_assets::ValidateIrradianceSetLayout(
        record.layout, device_->GetFeatureProfile().limits.maxTexture2DDimension));
    record.lastUseFrame = frameIndex_;
    record.state = transaction ? State::Uploading : State::Resident;
    std::array<std::vector<std::byte>, 3> pixels;
    for (std::uint32_t i = 0; i < 3; ++i)
        pixels[i].resize(std::size_t(record.layout.dimensions[i][0]) *
                         record.layout.dimensions[i][1] * (i == 1 ? 4 : 8));
    for (std::size_t region = 0; region < volumes.size(); ++region) {
        const auto& desc = volumes[region].volume.get().GetDesc();
        const auto& part = record.layout.regions[region];
        const auto dimensions = part.Dimensions();
        const std::array<std::span<const std::byte>, 3> data{desc.irradiance, desc.geometry,
                                                             desc.probeData};
        for (std::uint32_t i = 0; i < 3; ++i) {
            const auto bpp = i == 1 ? 4U : 8U;
            const auto rowBytes = dimensions[i][0] * bpp;
            for (std::uint32_t y = 0; y < dimensions[i][1]; ++y)
                std::memcpy(pixels[i].data() + std::size_t(part.rowOffsets[i] + y) *
                                                   record.layout.dimensions[i][0] * bpp,
                            data[i].data() + std::size_t(y) * rowBytes, rowBytes);
        }
    }
    for (const auto& data : pixels)
        record.residentByteSize += data.size();
    struct Image {
        EnvironmentTexture* output;
        std::uint32_t width, height;
        rhi::Format format;
        std::span<const std::byte> data;
        const char* name;
    };
    const std::array images{
        Image{&record.irradiance, record.layout.dimensions[0][0], record.layout.dimensions[0][1],
              rhi::Format::R16G16B16A16_SFloat, pixels[0], "irradiance_energy_atlas"},
        Image{&record.geometry, record.layout.dimensions[1][0], record.layout.dimensions[1][1],
              rhi::Format::R16G16_SFloat, pixels[1], "irradiance_geometry_atlas"},
        Image{&record.probeData, record.layout.dimensions[2][0], record.layout.dimensions[2][1],
              rhi::Format::R16G16B16A16_SFloat, pixels[2], "irradiance_probe_data"}};
    auto prepare = [&]() -> Result<void> {
        for (const auto& input : images) {
            auto& atlas = *input.output;
            const rhi::TextureDesc image{.width = input.width,
                                         .height = input.height,
                                         .format = input.format,
                                         .usage = rhi::TextureUsage::Sampled |
                                                  rhi::TextureUsage::TransferDst,
                                         .debugName = input.name};
            DUCT_TRY(rhi::ValidateTextureFormatSupport(
                image, device_->QueryTextureFormatSupport(input.format), true));
            DUCT_TRY_ASSIGN(atlas.texture, gpuRuntime_->CreateTexture(image));
            const gpu_runtime::TextureUploadRequest upload{.dst = atlas.texture,
                                                           .width = image.width,
                                                           .height = image.height,
                                                           .format = input.format,
                                                           .data = input.data};
            if (transaction)
                DUCT_TRY(gpuRuntime_->QueueUpload(transaction->impl_->batch, upload));
            else
                DUCT_TRY(gpuRuntime_->UploadTexture2D(upload).AndThen(
                    [&](auto token) { return gpuRuntime_->ConsumeUpload(token); }));
            DUCT_TRY_ASSIGN(atlas.sampler, CreateSampler(*gpuRuntime_, "irradiance_atlas_sampler",
                                                         rhi::AddressMode::ClampToEdge, 0));
            atlas.mipReadiness = ReadyVector(1);
            atlas.layerReadiness = ReadyVector(1);
        }
        return Result<void>::Ok();
    }();
    if (prepare.IsErr()) {
        DestroyIrradianceVolumeRecord(record);
        return Return::Err(std::move(prepare).TakeError());
    }
    auto it = irradianceVolumes_.emplace(key, std::move(record)).first;
    if (transaction)
        RegisterTransactionEntryActions(*transaction, irradianceVolumes_, key,
                                        &Manager::DestroyIrradianceVolumeRecord);
    RecomputeMetrics();
    return Return::Ok(std::cref(it->second));
}

void Manager::DestroyIrradianceVolumeRecord(IrradianceVolumeRecord& record) noexcept {
    if (DeviceAvailable())
        for (auto* atlas : {&record.irradiance, &record.geometry, &record.probeData}) {
            if (atlas->texture.IsValid())
                RetireOrFatal(*gpuRuntime_, atlas->texture, "irradiance_atlas_texture");
            if (atlas->sampler.IsValid())
                RetireOrFatal(*gpuRuntime_, atlas->sampler, "irradiance_atlas_sampler");
        }
    record = {};
}

auto Manager::GetInertEnvironment(EnvironmentPolicy policy, UploadTransaction* transaction)
    -> Result<std::reference_wrapper<const EnvironmentRecord>> {
    if (policy != EnvironmentPolicy::AllowNoEnvironment) {
        return Result<std::reference_wrapper<const EnvironmentRecord>>::Err(
            ErrorCode::InvalidData,
            "RenderResidency: inert environment requires explicit AllowNoEnvironment policy",
            duct::ErrorSubsystem::Rendering);
    }
    if (!DeviceAvailable()) {
        return Result<std::reference_wrapper<const EnvironmentRecord>>::Err(
            ErrorCode::DeviceLost,
            "RenderResidency: device is not available for inert environment residency",
            duct::ErrorSubsystem::Rendering);
    }
    auto transactionValidation = ValidateUploadTransaction(transaction);
    if (transactionValidation.IsErr()) {
        return Result<std::reference_wrapper<const EnvironmentRecord>>::Err(
            std::move(transactionValidation).TakeError());
    }
    if (inertEnvironmentCreated_) {
        inertEnvironment_.lastUseFrame = frameIndex_;
        return Result<std::reference_wrapper<const EnvironmentRecord>>::Ok(
            std::cref(inertEnvironment_));
    }
    auto record = CreateInertEnvironmentRecord(transaction);
    if (record.IsErr()) {
        ++metrics_.cumulative.failedRequests;
        return Result<std::reference_wrapper<const EnvironmentRecord>>::Err(
            std::move(record).TakeError());
    }
    inertEnvironment_ = std::move(record).Unwrap();
    inertEnvironment_.lastUseFrame = frameIndex_;
    inertEnvironmentCreated_ = true;
    if (transaction != nullptr) {
        transaction->impl_->commitActions.emplace_back([this]() {
            if (inertEnvironmentCreated_) {
                inertEnvironment_.state = State::Resident;
            }
        });
        transaction->impl_->rollbackActions.emplace_back([this]() {
            if (inertEnvironmentCreated_) {
                DestroyEnvironmentRecord(inertEnvironment_);
                inertEnvironment_ = {};
                inertEnvironmentCreated_ = false;
            }
        });
    }
    RecomputeMetrics();
    return Result<std::reference_wrapper<const EnvironmentRecord>>::Ok(
        std::cref(inertEnvironment_));
}

auto Manager::GetMesh(resource::Handle<resource::MeshResource> handle) const -> const MeshRecord* {
    auto it = meshes_.find(handle);
    return it == meshes_.end() ? nullptr : &it->second;
}

auto Manager::GetTexture(resource::Handle<resource::TextureResource> handle,
                         TexturePolicy policy) const -> const TextureRecord* {
    auto it = textures_.find(TextureKey{.resource = handle, .policy = policy});
    return it == textures_.end() ? nullptr : &it->second;
}

void Manager::InvalidateForDeviceLost() noexcept {
    if (deviceLost_) {
        return;
    }
    deviceLost_ = true;
    ++metrics_.cumulative.deviceLostInvalidationCount;
    std::size_t abandonedRecordCount = meshes_.size() + textures_.size() +
                                       explicitTextures_.size() + materials_.size() +
                                       explicitMaterials_.size() + environments_.size() +
                                       reflectionProbes_.size() + irradianceVolumes_.size();
    if (inertEnvironmentCreated_) {
        ++abandonedRecordCount;
    }
    DUCT_LOG_ERROR(kLogCategory, "device lost: abandoning %zu residency records",
                   abandonedRecordCount);
    for (auto& [key, record] : meshes_) {
        (void)key;
        record.state = State::DeviceLost;
    }
    for (auto& [key, record] : textures_) {
        (void)key;
        record.state = State::DeviceLost;
    }
    for (auto& [key, record] : explicitTextures_) {
        (void)key;
        record.state = State::DeviceLost;
    }
    for (auto& [key, record] : materials_) {
        (void)key;
        record.state = State::DeviceLost;
    }
    for (auto& [key, record] : explicitMaterials_) {
        (void)key;
        record.state = State::DeviceLost;
    }
    for (auto& [key, record] : environments_) {
        (void)key;
        record.state = State::DeviceLost;
    }
    for (auto& [key, record] : reflectionProbes_)
        record.state = State::DeviceLost;
    for (auto& [key, record] : irradianceVolumes_)
        record.state = State::DeviceLost;
    if (inertEnvironmentCreated_) {
        inertEnvironment_.state = State::DeviceLost;
    }
}

void Manager::DestroyMeshRecord(MeshRecord& record) noexcept {
    AbandonGenerationIfDeviceLost();
    if (!deviceLost_ && gpuRuntime_ != nullptr) {
        if (record.vertexBuffer.IsValid()) {
            RetireOrFatal(*gpuRuntime_, record.vertexBuffer, "render_residency_mesh_vertex");
        }
        if (record.indexBuffer.IsValid() && record.indexBuffer != record.vertexBuffer) {
            RetireOrFatal(*gpuRuntime_, record.indexBuffer, "render_residency_mesh_index");
        }
    }
    record = {};
}

void Manager::DestroyLightmapRecord(LightmapAtlasRecord& record) noexcept {
    AbandonGenerationIfDeviceLost();
    if (!deviceLost_ && gpuRuntime_ != nullptr) {
        const rhi::GpuRetirementToken token{.progress = device_->GetLastSubmittedGpuProgress()};
        if (token.IsValid()) {
            const auto retireRectangles = gpuRuntime_->RetireBuffer(record.rectangles, token);
            if (retireRectangles.IsErr())
                Fatal("render_residency", retireRectangles.GetError());
            const auto retireAtlas = gpuRuntime_->RetireTexture(record.atlas, token);
            if (retireAtlas.IsErr())
                Fatal("render_residency", retireAtlas.GetError());
        } else {
            // All uploads to an atlas are blocking. With no submitted frame it has no GPU readers.
            RetireOrFatal(*gpuRuntime_, record.rectangles, "lightmap_surface_rectangles");
            RetireOrFatal(*gpuRuntime_, record.atlas, "lightmap_atlas_array");
        }
    }
    record = {};
}

void Manager::DestroyTextureRecord(TextureRecord& record) noexcept {
    AbandonGenerationIfDeviceLost();
    if (!deviceLost_ && gpuRuntime_ != nullptr) {
        if (record.texture.IsValid()) {
            RetireOrFatal(*gpuRuntime_, record.texture, "render_residency_texture");
        }
    }
    record = {};
}

auto Manager::RetireMaterialRecord(MaterialRecord& record, rhi::GpuRetirementToken token)
    -> Result<void> {
    if (record.bindGroup.IsValid()) {
        DUCT_TRY(gpuRuntime_->RetireBindGroup(record.bindGroup, token));
        record.bindGroup.Reset();
    }
    if (record.materialUBO.IsValid()) {
        DUCT_TRY(gpuRuntime_->RetireBuffer(record.materialUBO, token));
        record.materialUBO.Reset();
    }
    for (auto& sampler : record.samplers) {
        if (sampler.IsValid()) {
            DUCT_TRY(gpuRuntime_->ReleaseSampler(sampler, token));
            sampler.Reset();
        }
    }
    return Result<void>::Ok();
}

void Manager::DestroyMaterialRecord(MaterialRecord& record) noexcept {
    AbandonGenerationIfDeviceLost();
    if (!deviceLost_ && gpuRuntime_ != nullptr) {
        if (record.bindGroup.IsValid()) {
            RetireOrFatal(*gpuRuntime_, record.bindGroup, "render_residency_material_bind_group");
        }
        if (record.materialUBO.IsValid()) {
            RetireOrFatal(*gpuRuntime_, record.materialUBO, "render_residency_material_ubo");
        }
    }
    if (!deviceLost_ && gpuRuntime_ != nullptr) {
        for (const auto sampler : record.samplers) {
            if (sampler.IsValid()) {
                RetireOrFatal(*gpuRuntime_, sampler, "render_residency_material_sampler");
            }
        }
    }
    record = {};
}

void Manager::DestroyEnvironmentRecord(EnvironmentRecord& record) noexcept {
    AbandonGenerationIfDeviceLost();
    if (!deviceLost_ && gpuRuntime_ != nullptr) {
        if (record.bindGroup.IsValid()) {
            RetireOrFatal(*gpuRuntime_, record.bindGroup,
                          "render_residency_environment_bind_group");
        }
        if (record.paramsUBO.IsValid()) {
            RetireOrFatal(*gpuRuntime_, record.paramsUBO, "render_residency_environment_params");
        }
        if (record.envCubemap.texture.IsValid()) {
            RetireOrFatal(*gpuRuntime_, record.envCubemap.texture,
                          "render_residency_environment_env_texture");
        }
        if (record.irradianceCubemap.texture.IsValid()) {
            RetireOrFatal(*gpuRuntime_, record.irradianceCubemap.texture,
                          "render_residency_environment_irradiance_texture");
        }
        if (record.prefilterCubemap.texture.IsValid()) {
            RetireOrFatal(*gpuRuntime_, record.prefilterCubemap.texture,
                          "render_residency_environment_prefilter_texture");
        }
        if (record.envCubemap.sampler.IsValid()) {
            RetireOrFatal(*gpuRuntime_, record.envCubemap.sampler,
                          "render_residency_environment_env_sampler");
        }
        if (record.irradianceCubemap.sampler.IsValid()) {
            RetireOrFatal(*gpuRuntime_, record.irradianceCubemap.sampler,
                          "render_residency_environment_irradiance_sampler");
        }
        if (record.prefilterCubemap.sampler.IsValid()) {
            RetireOrFatal(*gpuRuntime_, record.prefilterCubemap.sampler,
                          "render_residency_environment_prefilter_sampler");
        }
        if (record.ownedBrdfLut.IsValid()) {
            RetireOrFatal(*gpuRuntime_, record.ownedBrdfLut,
                          "render_residency_environment_brdf_texture");
        }
        if (record.ownedBrdfLutSampler.IsValid()) {
            RetireOrFatal(*gpuRuntime_, record.ownedBrdfLutSampler,
                          "render_residency_environment_brdf_sampler");
        }
    }
    record = {};
}

void Manager::Shutdown() noexcept {
    if (shutdown_) {
        return;
    }
    AbandonGenerationIfDeviceLost();
    lastShutdownDestroyOrder_.clear();
    lastShutdownDestroyOrder_.push_back(DestroyKind::Environment);
    for (auto& [key, record] : environments_) {
        (void)key;
        DestroyEnvironmentRecord(record);
    }
    environments_.clear();
    for (auto& [key, record] : reflectionProbes_)
        DestroyReflectionProbeRecord(record);
    reflectionProbes_.clear();
    for (auto& [key, record] : irradianceVolumes_)
        DestroyIrradianceVolumeRecord(record);
    irradianceVolumes_.clear();
    if (inertEnvironmentCreated_) {
        DestroyEnvironmentRecord(inertEnvironment_);
        inertEnvironmentCreated_ = false;
    }

    lastShutdownDestroyOrder_.push_back(DestroyKind::Material);
    for (auto& [key, record] : materials_) {
        (void)key;
        DestroyMaterialRecord(record);
    }
    materials_.clear();
    for (auto& [key, record] : explicitMaterials_) {
        (void)key;
        DestroyMaterialRecord(record);
    }
    explicitMaterials_.clear();

    lastShutdownDestroyOrder_.push_back(DestroyKind::Mesh);
    for (auto& [key, record] : meshes_) {
        (void)key;
        DestroyMeshRecord(record);
    }
    meshes_.clear();

    lastShutdownDestroyOrder_.push_back(DestroyKind::Texture);
    for (auto& [key, record] : lightmaps_) {
        (void)key;
        DestroyLightmapRecord(record);
    }
    lightmaps_.clear();
    if (lightmapFallback_) {
        DestroyLightmapRecord(*lightmapFallback_);
        lightmapFallback_.reset();
    }
    for (auto& [key, record] : textures_) {
        (void)key;
        DestroyTextureRecord(record);
    }
    textures_.clear();
    for (auto& [key, record] : explicitTextures_) {
        (void)key;
        DestroyTextureRecord(record);
    }
    explicitTextures_.clear();

    RecomputeMetrics();
    shutdown_ = true;
}

void Manager::RecomputeMetrics() noexcept {
    metrics_.current = {};
    metrics_.appliedFrameIndex = frameIndex_;

    for (const auto& [key, record] : meshes_) {
        (void)key;
        if (record.state == State::Resident) {
            ++metrics_.current.meshCount;
            metrics_.current.meshBytes += record.residentByteSize;
        }
    }
    for (const auto& [key, record] : lightmaps_) {
        (void)key;
        ++metrics_.current.textureCount;
        metrics_.current.textureBytes += record.bytes;
    }
    for (const auto& [key, record] : textures_) {
        (void)key;
        if (record.state == State::Resident) {
            ++metrics_.current.textureCount;
            metrics_.current.textureBytes += record.residentByteSize;
        }
    }
    for (const auto& [key, record] : explicitTextures_) {
        (void)key;
        if (record.state == State::Resident) {
            ++metrics_.current.textureCount;
            metrics_.current.textureBytes += record.residentByteSize;
        }
    }
    for (const auto& [key, record] : materials_) {
        (void)key;
        if (record.state == State::Resident) {
            ++metrics_.current.materialCount;
            metrics_.current.materialBytes += record.residentByteSize;
        }
    }
    for (const auto& [key, record] : explicitMaterials_) {
        (void)key;
        if (record.state == State::Resident) {
            ++metrics_.current.materialCount;
            metrics_.current.materialBytes += record.residentByteSize;
        }
    }
    for (const auto& [key, record] : environments_) {
        (void)key;
        if (record.state == State::Resident) {
            ++metrics_.current.environmentCount;
            metrics_.current.environmentBytes += record.residentByteSize;
        }
    }
    for (const auto& [key, record] : reflectionProbes_) {
        if (record.state == State::Resident) {
            ++metrics_.current.environmentCount;
            metrics_.current.environmentBytes += record.residentByteSize;
        }
    }
    for (const auto& [key, record] : irradianceVolumes_)
        if (record.state == State::Resident) {
            ++metrics_.current.environmentCount;
            metrics_.current.environmentBytes += record.residentByteSize;
        }
    if (inertEnvironmentCreated_ && inertEnvironment_.state == State::Resident) {
        ++metrics_.current.environmentCount;
        metrics_.current.environmentBytes += inertEnvironment_.residentByteSize;
    }
    metrics_.current.residentBytes = metrics_.current.meshBytes + metrics_.current.textureBytes +
                                     metrics_.current.materialBytes +
                                     metrics_.current.environmentBytes;
    metrics_.current.uploadBytes = metrics_.current.residentBytes;
}

auto Manager::Metrics() const noexcept -> const render::ResidencyMetrics& {
    return metrics_;
}

auto Manager::ReleaseUnloadedResources(const resource::Registry& resources) -> std::uint32_t {
    AbandonGenerationIfDeviceLost();
    if (!DeviceAvailable() || activeUploadTransactionIdentity_ != nullptr) {
        return 0;
    }
    if (resources.GetUnloadedCount() == observedUnloadedCount_) {
        return 0;
    }
    observedUnloadedCount_ = resources.GetUnloadedCount();

    std::vector<TextureHandle> unloadedTextures;
    for (const auto& [key, record] : textures_) {
        (void)key;
        if (!resources.IsValid(record.resourceHandle)) {
            unloadedTextures.push_back(record.handle);
        }
    }
    const auto usesUnloadedTexture = [&](TextureHandle handle) {
        return std::find(unloadedTextures.begin(), unloadedTextures.end(), handle) !=
               unloadedTextures.end();
    };

    std::uint32_t released = 0;
    const auto eraseMatching = [&](auto& map, auto&& shouldRelease, auto destroy) {
        for (auto it = map.begin(); it != map.end();) {
            if (!shouldRelease(it->second)) {
                ++it;
                continue;
            }
            (this->*destroy)(it->second);
            it = map.erase(it);
            ++metrics_.cumulative.unloadedResourceReleases;
            ++released;
        }
    };
    eraseMatching(
        materials_,
        [&](const MaterialRecord& record) {
            return !resources.IsValid(record.resourceHandle) ||
                   usesUnloadedTexture(record.albedoTexture) ||
                   usesUnloadedTexture(record.normalTexture) ||
                   usesUnloadedTexture(record.metallicRoughnessTexture) ||
                   usesUnloadedTexture(record.emissiveTexture) ||
                   usesUnloadedTexture(record.occlusionTexture);
        },
        &Manager::DestroyMaterialRecord);
    eraseMatching(
        meshes_,
        [&](const MeshRecord& record) {
            return record.rayBuildMesh.use_count() <= 1 &&
                   !resources.IsValid(record.resourceHandle);
        },
        &Manager::DestroyMeshRecord);
    for (auto it = lightmaps_.begin(); it != lightmaps_.end();) {
        if (resources.IsValid(it->first)) {
            ++it;
            continue;
        }
        DestroyLightmapRecord(it->second);
        it = lightmaps_.erase(it);
        ++metrics_.cumulative.unloadedResourceReleases;
        ++released;
    }
    eraseMatching(
        textures_, [&](const TextureRecord& record) { return usesUnloadedTexture(record.handle); },
        &Manager::DestroyTextureRecord);
    eraseMatching(
        reflectionProbes_,
        [&](const ReflectionProbeRecord& record) {
            return !resources.IsValid(record.resourceHandle);
        },
        &Manager::DestroyReflectionProbeRecord);
    eraseMatching(
        irradianceVolumes_,
        [&](const IrradianceVolumeRecord& record) {
            return std::ranges::any_of(record.resourceHandles,
                                       [&](auto handle) { return !resources.IsValid(handle); });
        },
        &Manager::DestroyIrradianceVolumeRecord);
    if (released > 0) {
        RecomputeMetrics();
        DUCT_LOG_INFO(kLogCategory, "Released %u residency record(s) for unloaded CPU resources",
                      released);
    }
    return released;
}

auto Manager::ApplyMemoryPressure(const rhi::GpuMemoryBudgetSnapshot& snapshot,
                                  std::uint64_t frameIndex) -> EvictionOutcome {
    EvictionOutcome outcome;
    AbandonGenerationIfDeviceLost();
    if (!DeviceAvailable()) {
        return outcome;
    }
    if (frameIndex > frameIndex_) {
        frameIndex_ = frameIndex;
        metrics_.appliedFrameIndex = frameIndex_;
    }

    auto normalizedBudget = snapshot;
    rhi::FinalizeBudgetSnapshot(normalizedBudget);
    std::uint32_t remaining = EvictionBatchLimit(normalizedBudget.pressureLevel);
    if (remaining == 0) {
        return outcome;
    }

    auto evictOldest = [&](auto& map, auto destroy, auto&& additionallyEligible) {
        std::vector<typename std::decay_t<decltype(map)>::iterator> candidates;
        for (auto it = map.begin(); it != map.end(); ++it) {
            const auto& record = it->second;
            if (EvictionEligible(record.state, record.lastUseFrame, frameIndex_) &&
                additionallyEligible(record)) {
                candidates.push_back(it);
            }
        }
        std::sort(candidates.begin(), candidates.end(), [](const auto& lhs, const auto& rhs) {
            return lhs->second.lastUseFrame < rhs->second.lastUseFrame;
        });
        for (auto it : candidates) {
            if (remaining == 0 || !DeviceAvailable()) {
                break;
            }
            outcome.evictedBytes += it->second.residentByteSize;
            ++outcome.evictionsPerformed;
            --remaining;
            (this->*destroy)(it->second);
            map.erase(it);
        }
    };

    // Textures are evicted last, matching the Shutdown dependency chain: materials release their
    // texture references first, environments release shared BRDF LUT references, and the texture
    // phase judges eligibility against the materials and environments that survive this tick.
    // Explicit policy-keyed texture entries (the fallback textures in current product paths) and
    // the inert environment live outside these cache maps and are hard-pinned.
    evictOldest(materials_, &Manager::DestroyMaterialRecord,
                [](const MaterialRecord&) { return true; });
    evictOldest(explicitMaterials_, &Manager::DestroyMaterialRecord,
                [](const MaterialRecord&) { return true; });
    evictOldest(environments_, &Manager::DestroyEnvironmentRecord,
                [](const EnvironmentRecord& record) { return !record.inert; });
    evictOldest(irradianceVolumes_, &Manager::DestroyIrradianceVolumeRecord,
                [](const auto&) { return true; });
    evictOldest(reflectionProbes_, &Manager::DestroyReflectionProbeRecord,
                [](const ReflectionProbeRecord&) { return true; });
    evictOldest(meshes_, &Manager::DestroyMeshRecord,
                [](const MeshRecord& record) { return record.rayBuildMesh.use_count() <= 1; });

    std::vector<TextureHandle> referencedTextures;
    auto collectReferencedTextures = [&referencedTextures](const MaterialRecord& record) {
        referencedTextures.push_back(record.albedoTexture);
        referencedTextures.push_back(record.normalTexture);
        referencedTextures.push_back(record.metallicRoughnessTexture);
        referencedTextures.push_back(record.emissiveTexture);
        referencedTextures.push_back(record.occlusionTexture);
    };
    for (const auto& [key, record] : materials_) {
        (void)key;
        collectReferencedTextures(record);
    }
    for (const auto& [key, record] : explicitMaterials_) {
        (void)key;
        collectReferencedTextures(record);
    }

    std::vector<rhi::TextureHandle> sharedBrdfLuts;
    for (const auto& [key, record] : environments_) {
        (void)key;
        if (record.brdfLut.texture.IsValid()) {
            sharedBrdfLuts.push_back(record.brdfLut.texture);
        }
    }
    if (inertEnvironmentCreated_ && inertEnvironment_.brdfLut.texture.IsValid()) {
        sharedBrdfLuts.push_back(inertEnvironment_.brdfLut.texture);
    }

    evictOldest(textures_, &Manager::DestroyTextureRecord, [&](const TextureRecord& record) {
        if (std::find(referencedTextures.begin(), referencedTextures.end(), record.handle) !=
            referencedTextures.end()) {
            return false;
        }
        return std::find(sharedBrdfLuts.begin(), sharedBrdfLuts.end(), record.texture) ==
               sharedBrdfLuts.end();
    });

    if (outcome.evictionsPerformed > 0) {
        metrics_.cumulative.evictionsPerformed += outcome.evictionsPerformed;
        metrics_.cumulative.evictedBytes += outcome.evictedBytes;
        RecomputeMetrics();
        DUCT_LOG_INFO(kLogCategory,
                      "render residency evicted %u records (%llu bytes) under memory pressure at "
                      "frame %llu",
                      outcome.evictionsPerformed,
                      static_cast<unsigned long long>(outcome.evictedBytes),
                      static_cast<unsigned long long>(frameIndex_));
    }
    return outcome;
}

auto Manager::LastShutdownDestroyOrder() const noexcept -> const std::vector<DestroyKind>& {
    return lastShutdownDestroyOrder_;
}

} // namespace duct::render_residency
