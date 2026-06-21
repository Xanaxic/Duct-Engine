#include "gpu_environment_cache.h"

#include "gpu_texture_cache.h"

#include "engine/rendering/gpu_bridge/gpu_resource_bridge.h"
#include "engine/rendering/rhi/rhi_bind_group.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/rhi/rhi_resource_desc.h"
#include "engine/resource/resource_types/environment_resource.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace duct::scene_renderer {

namespace {

constexpr std::size_t kRgba16fBytesPerTexel = 8;

struct alignas(16) EnvironmentUniforms {
    float params[4]{};
};

static_assert(sizeof(EnvironmentUniforms) == 16);
static_assert(alignof(EnvironmentUniforms) == 16);

[[nodiscard]] auto MipExtent(std::uint32_t size, std::uint32_t mip) noexcept -> std::uint32_t {
    return std::max(1U, size >> mip);
}

[[nodiscard]] auto FaceByteSize(std::uint32_t size, std::uint32_t mipLevels) noexcept
    -> std::size_t {
    std::size_t bytes = 0;
    for (std::uint32_t mip = 0; mip < mipLevels; ++mip) {
        const std::uint32_t extent = MipExtent(size, mip);
        bytes += static_cast<std::size_t>(extent) * static_cast<std::size_t>(extent) *
                 kRgba16fBytesPerTexel;
    }
    return bytes;
}

[[nodiscard]] auto MipByteOffset(std::uint32_t size, std::uint32_t mipLevel) noexcept
    -> std::size_t {
    std::size_t offset = 0;
    for (std::uint32_t mip = 0; mip < mipLevel; ++mip) {
        const std::uint32_t extent = MipExtent(size, mip);
        offset += static_cast<std::size_t>(extent) * static_cast<std::size_t>(extent) *
                  kRgba16fBytesPerTexel;
    }
    return offset;
}

[[nodiscard]] auto UploadCube(rhi::RHIDevice& device, gpu::GPUResourceBridge& bridge,
                              std::uint32_t size, std::uint32_t mipLevels,
                              std::span<const std::byte> pixels, const char* debugName)
    -> Result<rhi::TextureHandle> {
    rhi::TextureDesc desc;
    desc.width = size;
    desc.height = size;
    desc.depth = 1;
    desc.mipLevels = mipLevels;
    desc.arrayLayers = 6;
    desc.format = rhi::Format::R16G16B16A16_SFloat;
    desc.dimension = rhi::TextureDimension::TextureCube;
    desc.usage = rhi::TextureUsage::Sampled | rhi::TextureUsage::TransferDst;
    desc.debugName = debugName;

    auto textureResult = device.CreateTexture(desc);
    if (textureResult.IsErr()) {
        return Result<rhi::TextureHandle>::Err(textureResult.GetError(),
                                               std::string(textureResult.GetMessage()));
    }
    auto texture = std::move(textureResult).Unwrap();

    const std::size_t faceBytes = FaceByteSize(size, mipLevels);
    for (std::uint32_t face = 0; face < 6U; ++face) {
        for (std::uint32_t mip = 0; mip < mipLevels; ++mip) {
            const std::uint32_t extent = MipExtent(size, mip);
            const std::size_t mipBytes = static_cast<std::size_t>(extent) *
                                         static_cast<std::size_t>(extent) * kRgba16fBytesPerTexel;
            const std::size_t offset =
                static_cast<std::size_t>(face) * faceBytes + MipByteOffset(size, mip);

            gpu::TextureUploadRequest upload;
            upload.dst = texture;
            upload.mipLevel = mip;
            upload.arrayLayer = face;
            upload.width = extent;
            upload.height = extent;
            upload.format = rhi::Format::R16G16B16A16_SFloat;
            upload.data = pixels.subspan(offset, mipBytes);

            auto uploadResult = bridge.UploadTexture2D(upload);
            if (uploadResult.IsErr()) {
                device.DestroyTexture(texture);
                return Result<rhi::TextureHandle>::Err(uploadResult.GetError(),
                                                       std::string(uploadResult.GetMessage()));
            }
        }
    }

    return Result<rhi::TextureHandle>::Ok(texture);
}

[[nodiscard]] auto CreateCubeSampler(rhi::RHIDevice& device, const char* debugName, float maxLod)
    -> Result<rhi::SamplerHandle> {
    rhi::SamplerDesc sampler;
    sampler.minFilter = rhi::FilterMode::Linear;
    sampler.magFilter = rhi::FilterMode::Linear;
    sampler.mipFilter = rhi::FilterMode::Linear;
    sampler.addressU = rhi::AddressMode::ClampToEdge;
    sampler.addressV = rhi::AddressMode::ClampToEdge;
    sampler.addressW = rhi::AddressMode::ClampToEdge;
    sampler.minLod = 0.0F;
    sampler.maxLod = maxLod;
    sampler.maxAnisotropy = 1.0F;
    sampler.debugName = debugName;
    return device.CreateSampler(sampler);
}

[[nodiscard]] auto CreateParamsBuffer(rhi::RHIDevice& device, gpu::GPUResourceBridge& bridge,
                                      float maxPrefilterLod) -> Result<rhi::BufferHandle> {
    EnvironmentUniforms uniforms;
    uniforms.params[0] = maxPrefilterLod;

    rhi::BufferDesc desc;
    desc.size = sizeof(EnvironmentUniforms);
    desc.usage = rhi::BufferUsage::Uniform;
    desc.memoryUsage = rhi::MemoryUsage::CpuToGpu;
    desc.debugName = "gpu_environment_params";

    auto bufferResult = device.CreateBuffer(desc);
    if (bufferResult.IsErr()) {
        return Result<rhi::BufferHandle>::Err(bufferResult.GetError(),
                                              std::string(bufferResult.GetMessage()));
    }
    auto buffer = std::move(bufferResult).Unwrap();

    gpu::UploadRequest upload;
    upload.dst = buffer;
    upload.data = std::as_bytes(std::span{&uniforms, 1});
    auto uploadResult = bridge.UploadBuffer(upload);
    if (uploadResult.IsErr()) {
        device.DestroyBuffer(buffer);
        return Result<rhi::BufferHandle>::Err(uploadResult.GetError(),
                                              std::string(uploadResult.GetMessage()));
    }

    return Result<rhi::BufferHandle>::Ok(buffer);
}

[[nodiscard]] auto CreateEnvironmentBindGroup(rhi::RHIDevice& device,
                                              rhi::BindGroupLayoutHandle layout,
                                              GpuEnvironmentEntry& entry,
                                              const GpuTextureEntry& brdfLut) -> Result<void> {
    auto bindGroupResult = device.AllocateBindGroup(layout);
    if (bindGroupResult.IsErr()) {
        return Result<void>::Err(bindGroupResult.GetError(),
                                 std::string(bindGroupResult.GetMessage()));
    }
    entry.bindGroup = std::move(bindGroupResult).Unwrap();

    std::array<rhi::BindGroupWrite, 5> writes{{
        rhi::BindGroupWrite{
            .bindGroup = entry.bindGroup,
            .binding = 0,
            .type = rhi::BindingType::UniformBuffer,
            .buffer =
                rhi::BufferBinding{
                    .buffer = entry.paramsUBO,
                    .offset = 0,
                    .range = sizeof(EnvironmentUniforms),
                },
        },
        rhi::BindGroupWrite{
            .bindGroup = entry.bindGroup,
            .binding = 1,
            .type = rhi::BindingType::CombinedImageSampler,
            .image = rhi::CombinedImageSamplerBinding{.texture = entry.envCubemap,
                                                      .sampler = entry.envSampler},
        },
        rhi::BindGroupWrite{
            .bindGroup = entry.bindGroup,
            .binding = 2,
            .type = rhi::BindingType::CombinedImageSampler,
            .image = rhi::CombinedImageSamplerBinding{.texture = entry.irradianceCubemap,
                                                      .sampler = entry.irradianceSampler},
        },
        rhi::BindGroupWrite{
            .bindGroup = entry.bindGroup,
            .binding = 3,
            .type = rhi::BindingType::CombinedImageSampler,
            .image = rhi::CombinedImageSamplerBinding{.texture = entry.prefilterCubemap,
                                                      .sampler = entry.prefilterSampler},
        },
        rhi::BindGroupWrite{
            .bindGroup = entry.bindGroup,
            .binding = 4,
            .type = rhi::BindingType::CombinedImageSampler,
            .image = rhi::CombinedImageSamplerBinding{.texture = brdfLut.texture,
                                                      .sampler = brdfLut.sampler},
        },
    }};

    auto updateResult = device.UpdateBindGroup(writes);
    if (updateResult.IsErr()) {
        device.FreeBindGroup(entry.bindGroup);
        entry.bindGroup.Reset();
        return Result<void>::Err(updateResult.GetError(), std::string(updateResult.GetMessage()));
    }

    return Result<void>::Ok();
}

} // namespace

GpuEnvironmentCache::GpuEnvironmentCache(rhi::RHIDevice& device, gpu::GPUResourceBridge& bridge,
                                         rhi::BindGroupLayoutHandle environmentBindGroupLayout)
    : device_(&device), bridge_(&bridge), environmentBindGroupLayout_(environmentBindGroupLayout) {}

GpuEnvironmentCache::~GpuEnvironmentCache() {
    DestroyAll();
}

auto GpuEnvironmentCache::CreateInertEntry() -> Result<GpuEnvironmentEntry> {
    GpuEnvironmentEntry entry;

    std::vector<std::byte> blackCube(6U * kRgba16fBytesPerTexel, std::byte{0});
    std::vector<std::byte> blackBrdf(4U, std::byte{0});

    auto envResult = UploadCube(*device_, *bridge_, 1, 1, blackCube, "environment_inert_env");
    if (envResult.IsErr()) {
        return Result<GpuEnvironmentEntry>::Err(envResult.GetError(),
                                                std::string(envResult.GetMessage()));
    }
    entry.envCubemap = std::move(envResult).Unwrap();

    auto irradianceResult =
        UploadCube(*device_, *bridge_, 1, 1, blackCube, "environment_inert_irradiance");
    if (irradianceResult.IsErr()) {
        DestroyEntry(entry);
        return Result<GpuEnvironmentEntry>::Err(irradianceResult.GetError(),
                                                std::string(irradianceResult.GetMessage()));
    }
    entry.irradianceCubemap = std::move(irradianceResult).Unwrap();

    auto prefilterResult =
        UploadCube(*device_, *bridge_, 1, 1, blackCube, "environment_inert_prefilter");
    if (prefilterResult.IsErr()) {
        DestroyEntry(entry);
        return Result<GpuEnvironmentEntry>::Err(prefilterResult.GetError(),
                                                std::string(prefilterResult.GetMessage()));
    }
    entry.prefilterCubemap = std::move(prefilterResult).Unwrap();

    rhi::TextureDesc brdfDesc;
    brdfDesc.width = 1;
    brdfDesc.height = 1;
    brdfDesc.format = rhi::Format::R16G16_SFloat;
    brdfDesc.usage = rhi::TextureUsage::Sampled | rhi::TextureUsage::TransferDst;
    brdfDesc.debugName = "environment_inert_brdf";
    auto brdfTextureResult = device_->CreateTexture(brdfDesc);
    if (brdfTextureResult.IsErr()) {
        DestroyEntry(entry);
        return Result<GpuEnvironmentEntry>::Err(brdfTextureResult.GetError(),
                                                std::string(brdfTextureResult.GetMessage()));
    }
    GpuTextureEntry brdfEntry;
    entry.ownedBrdfLut = std::move(brdfTextureResult).Unwrap();
    brdfEntry.texture = entry.ownedBrdfLut;

    gpu::TextureUploadRequest brdfUpload;
    brdfUpload.dst = brdfEntry.texture;
    brdfUpload.width = 1;
    brdfUpload.height = 1;
    brdfUpload.format = rhi::Format::R16G16_SFloat;
    brdfUpload.data = blackBrdf;
    auto brdfUploadResult = bridge_->UploadTexture2D(brdfUpload);
    if (brdfUploadResult.IsErr()) {
        DestroyEntry(entry);
        return Result<GpuEnvironmentEntry>::Err(brdfUploadResult.GetError(),
                                                std::string(brdfUploadResult.GetMessage()));
    }

    auto envSamplerResult = CreateCubeSampler(*device_, "environment_inert_env_sampler", 0.0F);
    if (envSamplerResult.IsErr()) {
        DestroyEntry(entry);
        return Result<GpuEnvironmentEntry>::Err(envSamplerResult.GetError(),
                                                std::string(envSamplerResult.GetMessage()));
    }
    entry.envSampler = std::move(envSamplerResult).Unwrap();

    auto irradianceSamplerResult =
        CreateCubeSampler(*device_, "environment_inert_irradiance_sampler", 0.0F);
    if (irradianceSamplerResult.IsErr()) {
        DestroyEntry(entry);
        return Result<GpuEnvironmentEntry>::Err(irradianceSamplerResult.GetError(),
                                                std::string(irradianceSamplerResult.GetMessage()));
    }
    entry.irradianceSampler = std::move(irradianceSamplerResult).Unwrap();

    auto prefilterSamplerResult =
        CreateCubeSampler(*device_, "environment_inert_prefilter_sampler", 0.0F);
    if (prefilterSamplerResult.IsErr()) {
        DestroyEntry(entry);
        return Result<GpuEnvironmentEntry>::Err(prefilterSamplerResult.GetError(),
                                                std::string(prefilterSamplerResult.GetMessage()));
    }
    entry.prefilterSampler = std::move(prefilterSamplerResult).Unwrap();

    rhi::SamplerDesc brdfSamplerDesc;
    brdfSamplerDesc.minFilter = rhi::FilterMode::Linear;
    brdfSamplerDesc.magFilter = rhi::FilterMode::Linear;
    brdfSamplerDesc.mipFilter = rhi::FilterMode::Nearest;
    brdfSamplerDesc.addressU = rhi::AddressMode::ClampToEdge;
    brdfSamplerDesc.addressV = rhi::AddressMode::ClampToEdge;
    brdfSamplerDesc.addressW = rhi::AddressMode::ClampToEdge;
    brdfSamplerDesc.debugName = "environment_inert_brdf_sampler";
    auto brdfSamplerResult = device_->CreateSampler(brdfSamplerDesc);
    if (brdfSamplerResult.IsErr()) {
        DestroyEntry(entry);
        return Result<GpuEnvironmentEntry>::Err(brdfSamplerResult.GetError(),
                                                std::string(brdfSamplerResult.GetMessage()));
    }
    entry.ownedBrdfLutSampler = std::move(brdfSamplerResult).Unwrap();
    brdfEntry.sampler = entry.ownedBrdfLutSampler;

    auto paramsResult = CreateParamsBuffer(*device_, *bridge_, 0.0F);
    if (paramsResult.IsErr()) {
        DestroyEntry(entry);
        return Result<GpuEnvironmentEntry>::Err(paramsResult.GetError(),
                                                std::string(paramsResult.GetMessage()));
    }
    entry.paramsUBO = std::move(paramsResult).Unwrap();

    auto bindResult =
        CreateEnvironmentBindGroup(*device_, environmentBindGroupLayout_, entry, brdfEntry);
    if (bindResult.IsErr()) {
        DestroyEntry(entry);
        return Result<GpuEnvironmentEntry>::Err(bindResult.GetError(),
                                                std::string(bindResult.GetMessage()));
    }

    return Result<GpuEnvironmentEntry>::Ok(std::move(entry));
}

auto GpuEnvironmentCache::CreateEnvironmentEntry(const resource::EnvironmentResource& environment,
                                                 const GpuTextureEntry& brdfLut, KeyType handle)
    -> Result<GpuEnvironmentEntry> {
    GpuEnvironmentEntry entry;
    entry.resourceHandle = handle;
    entry.maxPrefilterLod = environment.GetMaxPrefilterLod();

    auto envResult = UploadCube(*device_, *bridge_, environment.GetEnvCubemapSize(),
                                environment.GetEnvCubemapMipLevels(),
                                environment.GetEnvCubemapData(), "environment_env_cubemap");
    if (envResult.IsErr()) {
        return Result<GpuEnvironmentEntry>::Err(envResult.GetError(),
                                                std::string(envResult.GetMessage()));
    }
    entry.envCubemap = std::move(envResult).Unwrap();

    auto irradianceResult =
        UploadCube(*device_, *bridge_, environment.GetIrradianceSize(), 1,
                   environment.GetIrradianceData(), "environment_irradiance_cubemap");
    if (irradianceResult.IsErr()) {
        DestroyEntry(entry);
        return Result<GpuEnvironmentEntry>::Err(irradianceResult.GetError(),
                                                std::string(irradianceResult.GetMessage()));
    }
    entry.irradianceCubemap = std::move(irradianceResult).Unwrap();

    auto prefilterResult = UploadCube(
        *device_, *bridge_, environment.GetPrefilterSize(), environment.GetPrefilterMipLevels(),
        environment.GetPrefilterData(), "environment_prefilter_cubemap");
    if (prefilterResult.IsErr()) {
        DestroyEntry(entry);
        return Result<GpuEnvironmentEntry>::Err(prefilterResult.GetError(),
                                                std::string(prefilterResult.GetMessage()));
    }
    entry.prefilterCubemap = std::move(prefilterResult).Unwrap();

    auto envSamplerResult = CreateCubeSampler(*device_, "environment_env_sampler", 0.0F);
    if (envSamplerResult.IsErr()) {
        DestroyEntry(entry);
        return Result<GpuEnvironmentEntry>::Err(envSamplerResult.GetError(),
                                                std::string(envSamplerResult.GetMessage()));
    }
    entry.envSampler = std::move(envSamplerResult).Unwrap();

    auto irradianceSamplerResult =
        CreateCubeSampler(*device_, "environment_irradiance_sampler", 0.0F);
    if (irradianceSamplerResult.IsErr()) {
        DestroyEntry(entry);
        return Result<GpuEnvironmentEntry>::Err(irradianceSamplerResult.GetError(),
                                                std::string(irradianceSamplerResult.GetMessage()));
    }
    entry.irradianceSampler = std::move(irradianceSamplerResult).Unwrap();

    auto prefilterSamplerResult = CreateCubeSampler(*device_, "environment_prefilter_sampler",
                                                    environment.GetMaxPrefilterLod());
    if (prefilterSamplerResult.IsErr()) {
        DestroyEntry(entry);
        return Result<GpuEnvironmentEntry>::Err(prefilterSamplerResult.GetError(),
                                                std::string(prefilterSamplerResult.GetMessage()));
    }
    entry.prefilterSampler = std::move(prefilterSamplerResult).Unwrap();

    auto paramsResult = CreateParamsBuffer(*device_, *bridge_, environment.GetMaxPrefilterLod());
    if (paramsResult.IsErr()) {
        DestroyEntry(entry);
        return Result<GpuEnvironmentEntry>::Err(paramsResult.GetError(),
                                                std::string(paramsResult.GetMessage()));
    }
    entry.paramsUBO = std::move(paramsResult).Unwrap();

    auto bindResult =
        CreateEnvironmentBindGroup(*device_, environmentBindGroupLayout_, entry, brdfLut);
    if (bindResult.IsErr()) {
        DestroyEntry(entry);
        return Result<GpuEnvironmentEntry>::Err(bindResult.GetError(),
                                                std::string(bindResult.GetMessage()));
    }

    return Result<GpuEnvironmentEntry>::Ok(std::move(entry));
}

auto GpuEnvironmentCache::GetOrUpload(
    resource::ResourceHandle<resource::EnvironmentResource> handle,
    const resource::EnvironmentResource& environment, const GpuTextureEntry& brdfLut)
    -> Result<std::reference_wrapper<const GpuEnvironmentEntry>> {
    auto it = cache_.find(handle);
    if (it != cache_.end()) {
        return Result<std::reference_wrapper<const GpuEnvironmentEntry>>::Ok(std::cref(it->second));
    }

    auto entryResult = CreateEnvironmentEntry(environment, brdfLut, handle);
    if (entryResult.IsErr()) {
        return Result<std::reference_wrapper<const GpuEnvironmentEntry>>::Err(
            entryResult.GetError(), std::string(entryResult.GetMessage()));
    }

    auto [emplacedIt, emplaced] = cache_.emplace(handle, std::move(entryResult).Unwrap());
    (void)emplaced;
    return Result<std::reference_wrapper<const GpuEnvironmentEntry>>::Ok(
        std::cref(emplacedIt->second));
}

auto GpuEnvironmentCache::GetInertEntry()
    -> Result<std::reference_wrapper<const GpuEnvironmentEntry>> {
    if (inertCreated_) {
        return Result<std::reference_wrapper<const GpuEnvironmentEntry>>::Ok(
            std::cref(inertEntry_));
    }

    auto entryResult = CreateInertEntry();
    if (entryResult.IsErr()) {
        return Result<std::reference_wrapper<const GpuEnvironmentEntry>>::Err(
            entryResult.GetError(), std::string(entryResult.GetMessage()));
    }
    inertEntry_ = std::move(entryResult).Unwrap();
    inertCreated_ = true;
    return Result<std::reference_wrapper<const GpuEnvironmentEntry>>::Ok(std::cref(inertEntry_));
}

void GpuEnvironmentCache::DestroyEntry(GpuEnvironmentEntry& entry) noexcept {
    if (!device_) {
        return;
    }
    if (entry.bindGroup.IsValid()) {
        device_->FreeBindGroup(entry.bindGroup);
    }
    if (entry.paramsUBO.IsValid()) {
        device_->DestroyBuffer(entry.paramsUBO);
    }
    if (entry.envCubemap.IsValid()) {
        device_->DestroyTexture(entry.envCubemap);
    }
    if (entry.irradianceCubemap.IsValid()) {
        device_->DestroyTexture(entry.irradianceCubemap);
    }
    if (entry.prefilterCubemap.IsValid()) {
        device_->DestroyTexture(entry.prefilterCubemap);
    }
    if (entry.envSampler.IsValid()) {
        device_->DestroySampler(entry.envSampler);
    }
    if (entry.irradianceSampler.IsValid()) {
        device_->DestroySampler(entry.irradianceSampler);
    }
    if (entry.prefilterSampler.IsValid()) {
        device_->DestroySampler(entry.prefilterSampler);
    }
    if (entry.ownedBrdfLut.IsValid()) {
        device_->DestroyTexture(entry.ownedBrdfLut);
    }
    if (entry.ownedBrdfLutSampler.IsValid()) {
        device_->DestroySampler(entry.ownedBrdfLutSampler);
    }
    entry = {};
}

void GpuEnvironmentCache::DestroyAll() noexcept {
    for (auto& [handle, entry] : cache_) {
        (void)handle;
        DestroyEntry(entry);
    }
    cache_.clear();

    if (inertCreated_) {
        DestroyEntry(inertEntry_);
        inertCreated_ = false;
    }
}

auto GpuEnvironmentCache::GetEntryCount() const noexcept -> std::size_t {
    return cache_.size();
}

auto CreateEnvironmentBindGroupLayout(rhi::RHIDevice& device)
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
    rhi::BindGroupLayoutDesc desc;
    desc.bindings = bindings;
    desc.debugName = "scene_environment_layout";
    return device.CreateBindGroupLayout(desc);
}

} // namespace duct::scene_renderer
