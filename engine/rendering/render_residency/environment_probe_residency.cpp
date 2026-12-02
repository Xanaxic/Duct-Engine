#include "engine/rendering/render_residency/render_residency_internal.h"

#include "engine/core/error/assert.h"
#include "engine/core/error/result_macros.h"
#include "engine/rendering/rhi/rhi_bind_group.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/rhi/rhi_resource_desc.h"
#include "engine/resource/resource_types/environment_resource.h"
#include "engine/resource/resource_types/irradiance_volume_resource.h"
#include "engine/resource/resource_types/reflection_probe_resource.h"
#include "engine/resource/resource_types/texture_resource.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <functional>
#include <limits>
#include <span>
#include <utility>
#include <vector>

namespace duct::render_residency {

using detail::AlignUniformBindingRange;
using detail::AttachCleanupFailure;
using detail::PackEnvironmentLut;
using detail::ReadyVector;
using detail::RetireOrFatal;
using detail::TextureFormatToRhi;

namespace {

constexpr std::size_t kRgba16fBytesPerTexel = 8;
constexpr std::uint32_t kLtcLutSize = 64;
#include "engine/rendering/render_residency/ltc_lut.inc"

} // namespace

namespace detail {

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

} // namespace detail

namespace {

struct alignas(16) EnvironmentUniforms {
    float params[4]{};
};
static_assert(sizeof(EnvironmentUniforms) == 16);
static_assert(alignof(EnvironmentUniforms) == 16);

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
        return Result<EnvironmentRecord>::Err(
            std::move(env).TakeError().WithContext("environment cubemap upload"));
    }
    record.envCubemap = std::move(env).Unwrap();

    auto irradiance =
        UploadCube(*gpuRuntime_, *device_, environment.GetIrradianceSize(), 1,
                   environment.GetIrradianceData(), "render_residency_environment_irradiance",
                   transaction == nullptr ? nullptr : &transaction->impl_->batch,
                   environment.GetIrradianceFormat());
    if (irradiance.IsErr()) {
        DestroyEnvironmentRecord(record);
        return Result<EnvironmentRecord>::Err(
            std::move(irradiance).TakeError().WithContext("environment irradiance texture upload"));
    }
    record.irradianceCubemap = std::move(irradiance).Unwrap();

    auto prefilter = UploadCube(*gpuRuntime_, *device_, environment.GetPrefilterSize(),
                                environment.GetPrefilterMipLevels(), environment.GetPrefilterData(),
                                "render_residency_environment_prefilter",
                                transaction == nullptr ? nullptr : &transaction->impl_->batch,
                                environment.GetPrefilterFormat());
    if (prefilter.IsErr()) {
        DestroyEnvironmentRecord(record);
        return Result<EnvironmentRecord>::Err(
            std::move(prefilter).TakeError().WithContext("environment prefilter texture upload"));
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
        return Result<EnvironmentRecord>::Err(
            std::move(bind).TakeError().WithContext("environment bind group allocation/write"));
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

auto Manager::RetireEnvironmentRecord(const EnvironmentRecord& record,
                                      rhi::GpuRetirementToken token) -> Result<void> {
    const std::array textures{record.envCubemap.texture, record.irradianceCubemap.texture,
                              record.prefilterCubemap.texture, record.ownedBrdfLut};
    const std::array samplers{record.envCubemap.sampler, record.irradianceCubemap.sampler,
                              record.prefilterCubemap.sampler, record.ownedBrdfLutSampler};
    return gpuRuntime_->RetireResidency({.buffers = std::span{&record.paramsUBO, 1},
                                         .textures = textures,
                                         .groups = std::span{&record.bindGroup, 1},
                                         .samplers = samplers},
                                        token);
}

auto Manager::RetireReflectionProbeRecord(const ReflectionProbeRecord& record,
                                          rhi::GpuRetirementToken token) -> Result<void> {
    return gpuRuntime_->RetireResidency({.textures = std::span{&record.cubemap.texture, 1},
                                         .samplers = std::span{&record.cubemap.sampler, 1}},
                                        token);
}

auto Manager::RetireIrradianceVolumeRecord(const IrradianceVolumeRecord& record,
                                           rhi::GpuRetirementToken token) -> Result<void> {
    const std::array textures{record.irradiance.texture, record.geometry.texture,
                              record.probeData.texture};
    const std::array samplers{record.irradiance.sampler, record.geometry.sampler,
                              record.probeData.sampler};
    return gpuRuntime_->RetireResidency({.textures = textures, .samplers = samplers}, token);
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

} // namespace duct::render_residency
