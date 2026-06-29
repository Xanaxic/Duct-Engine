#include "engine/rendering/render_residency/render_residency_manager.h"

#include "engine/core/error/assert.h"
#include "engine/rendering/gpu_runtime/gpu_runtime.h"
#include "engine/rendering/render_assets/geometry/geometry_asset.h"
#include "engine/rendering/render_assets/material/standard_pbr_material.h"
#include "engine/rendering/rhi/rhi_bind_group.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/rhi/rhi_resource_desc.h"
#include "engine/resource/resource_types/environment_resource.h"
#include "engine/resource/resource_types/material_resource.h"
#include "engine/resource/resource_types/mesh_resource.h"
#include "engine/resource/resource_types/texture_resource.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace duct::render_residency {

namespace {

constexpr std::size_t kMaterialUniformBytes = 48;
constexpr std::size_t kRgba16fBytesPerTexel = 8;

struct MaterialUniforms {
    math::float4 baseColorFactor{1.0f, 1.0f, 1.0f, 1.0f};
    math::float4 emissiveAndNormalScale{0.0f, 0.0f, 0.0f, 1.0f};
    math::float4 metallicRoughnessPadding{0.0f, 0.5f, 0.0f, 0.0f};
};

struct alignas(16) EnvironmentUniforms {
    float params[4]{};
};

[[nodiscard]] auto RetireBufferAfterAlreadyCompletedWork(gpu_runtime::GpuRuntime& gpuRuntime,
                                                         rhi::BufferHandle handle,
                                                         const char* debugName) -> Result<void>;
[[nodiscard]] auto RetireTextureAfterAlreadyCompletedWork(gpu_runtime::GpuRuntime& gpuRuntime,
                                                          rhi::TextureHandle handle,
                                                          const char* debugName) -> Result<void>;
[[nodiscard]] auto RetireSamplerAfterAlreadyCompletedWork(gpu_runtime::GpuRuntime& gpuRuntime,
                                                          rhi::SamplerHandle handle,
                                                          const char* debugName) -> Result<void>;
[[nodiscard]] auto RetireBindGroupAfterAlreadyCompletedWork(
    gpu_runtime::GpuRuntime& gpuRuntime, rhi::BindGroupHandle handle,
    const char* debugName) -> Result<void>;

[[nodiscard]] auto PressureRequestsEviction(rhi::GpuMemoryPressureLevel level) noexcept -> bool {
    return static_cast<std::uint8_t>(level) >=
           static_cast<std::uint8_t>(rhi::GpuMemoryPressureLevel::Warning);
}

[[nodiscard]] auto ResourceDebugName(const char* prefix, std::uint32_t index) -> std::string {
    return std::string(prefix) + ":" + std::to_string(index);
}

static_assert(sizeof(MaterialUniforms) == kMaterialUniformBytes);
static_assert(alignof(MaterialUniforms) == 16);
static_assert(sizeof(EnvironmentUniforms) == 16);
static_assert(alignof(EnvironmentUniforms) == 16);

[[nodiscard]] auto CombineHash(std::size_t seed, std::size_t value) noexcept -> std::size_t {
    return seed ^ (value + 0x9e3779b97f4a7c15ULL + (seed << 6U) + (seed >> 2U));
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
    case resource::TextureFormat::Unknown:
        break;
    }
    return Result<rhi::Format>::Err(ErrorCode::InvalidData,
                                    "RenderResidency: unsupported texture format");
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

[[nodiscard]] auto FaceByteSize(std::uint32_t size, std::uint32_t mipLevels) noexcept
    -> std::size_t {
    std::size_t bytes = 0;
    for (std::uint32_t mip = 0; mip < mipLevels; ++mip) {
        const std::uint32_t extent = MipExtent(size, mip);
        bytes += static_cast<std::size_t>(extent) * extent * kRgba16fBytesPerTexel;
    }
    return bytes;
}

[[nodiscard]] auto MipByteOffset(std::uint32_t size, std::uint32_t mipLevel) noexcept
    -> std::size_t {
    std::size_t offset = 0;
    for (std::uint32_t mip = 0; mip < mipLevel; ++mip) {
        const std::uint32_t extent = MipExtent(size, mip);
        offset += static_cast<std::size_t>(extent) * extent * kRgba16fBytesPerTexel;
    }
    return offset;
}

[[nodiscard]] auto UploadCube(gpu_runtime::GpuRuntime& gpuRuntime, std::uint32_t size,
                              std::uint32_t mipLevels,
                              std::span<const std::byte> pixels, const char* debugName)
    -> Result<EnvironmentTextureResidency> {
    rhi::TextureDesc desc{};
    desc.width = size;
    desc.height = size;
    desc.depth = 1;
    desc.mipLevels = mipLevels;
    desc.arrayLayers = 6;
    desc.format = rhi::Format::R16G16B16A16_SFloat;
    desc.dimension = rhi::TextureDimension::TextureCube;
    desc.usage = rhi::TextureUsage::Sampled | rhi::TextureUsage::TransferDst;
    desc.debugName = debugName;

    auto textureResult = gpuRuntime.CreateTexture(desc);
    if (textureResult.IsErr()) {
        return Result<EnvironmentTextureResidency>::Err(textureResult.GetError(),
                                                        std::string(textureResult.GetMessage()));
    }
    EnvironmentTextureResidency residency;
    residency.texture = std::move(textureResult).Unwrap();

    const std::size_t faceBytes = FaceByteSize(size, mipLevels);
    for (std::uint32_t face = 0; face < 6U; ++face) {
        for (std::uint32_t mip = 0; mip < mipLevels; ++mip) {
            const std::uint32_t extent = MipExtent(size, mip);
            const std::size_t mipBytes =
                static_cast<std::size_t>(extent) * extent * kRgba16fBytesPerTexel;
            const std::size_t offset =
                static_cast<std::size_t>(face) * faceBytes + MipByteOffset(size, mip);

            gpu_runtime::GpuTextureUploadRequest upload;
            upload.dst = residency.texture;
            upload.mipLevel = mip;
            upload.arrayLayer = face;
            upload.width = extent;
            upload.height = extent;
            upload.format = rhi::Format::R16G16B16A16_SFloat;
            upload.data = pixels.subspan(offset, mipBytes);

            auto uploadResult = gpuRuntime.UploadTexture2D(upload);
            if (uploadResult.IsErr()) {
                auto retireResult =
                    RetireTextureAfterAlreadyCompletedWork(gpuRuntime, residency.texture,
                                                           "render_residency_cube_error");
                if (retireResult.IsErr()) {
                    return Result<EnvironmentTextureResidency>::Err(
                        retireResult.GetError(), std::string(retireResult.GetMessage()));
                }
                return Result<EnvironmentTextureResidency>::Err(
                    uploadResult.GetError(), std::string(uploadResult.GetMessage()));
            }
            auto consumeResult = gpuRuntime.ConsumeUpload(uploadResult.Unwrap());
            if (consumeResult.IsErr()) {
                auto retireResult =
                    RetireTextureAfterAlreadyCompletedWork(gpuRuntime, residency.texture,
                                                           "render_residency_cube_error");
                if (retireResult.IsErr()) {
                    return Result<EnvironmentTextureResidency>::Err(
                        retireResult.GetError(), std::string(retireResult.GetMessage()));
                }
                return Result<EnvironmentTextureResidency>::Err(
                    consumeResult.GetError(), std::string(consumeResult.GetMessage()));
            }
        }
    }

    residency.mipReadiness = ReadyVector(mipLevels);
    residency.layerReadiness = ReadyVector(6);
    return Result<EnvironmentTextureResidency>::Ok(std::move(residency));
}

[[nodiscard]] auto CreateSampler(gpu_runtime::GpuRuntime& gpuRuntime, const char* debugName,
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

[[nodiscard]] auto IssueAlreadyCompletedRuntimeTokenForIdleOrSynchronousWork(
    gpu_runtime::GpuRuntime& gpuRuntime, const char* debugName)
    -> Result<rhi::GpuRetirementToken> {
    return gpuRuntime.GetDevice().IssueAlreadyCompletedGpuRetirementTokenForIdleOrSynchronousWork(
        rhi::GpuQueueClass::Graphics, debugName);
}

[[nodiscard]] auto RetireBufferWithToken(gpu_runtime::GpuRuntime& gpuRuntime,
                                         rhi::BufferHandle handle,
                                         rhi::GpuRetirementToken token) -> Result<void> {
    if (!handle.IsValid()) {
        return Result<void>::Ok();
    }
    auto retireResult = gpuRuntime.RetireBuffer(handle, token);
    if (retireResult.IsErr()) {
        return retireResult;
    }
    gpuRuntime.CollectRetired();
    return Result<void>::Ok();
}

[[nodiscard]] auto RetireBufferAfterAlreadyCompletedWork(gpu_runtime::GpuRuntime& gpuRuntime,
                                                         rhi::BufferHandle handle,
                                                         const char* debugName) -> Result<void> {
    if (!handle.IsValid()) {
        return Result<void>::Ok();
    }
    auto tokenResult =
        IssueAlreadyCompletedRuntimeTokenForIdleOrSynchronousWork(gpuRuntime, debugName);
    if (tokenResult.IsErr()) {
        return Result<void>::Err(tokenResult.GetError(), std::string(tokenResult.GetMessage()));
    }
    return RetireBufferWithToken(gpuRuntime, handle, tokenResult.Unwrap());
}

[[nodiscard]] auto RetireTextureWithToken(gpu_runtime::GpuRuntime& gpuRuntime,
                                          rhi::TextureHandle handle,
                                          rhi::GpuRetirementToken token) -> Result<void> {
    if (!handle.IsValid()) {
        return Result<void>::Ok();
    }
    auto retireResult = gpuRuntime.RetireTexture(handle, token);
    if (retireResult.IsErr()) {
        return retireResult;
    }
    gpuRuntime.CollectRetired();
    return Result<void>::Ok();
}

[[nodiscard]] auto RetireTextureAfterAlreadyCompletedWork(gpu_runtime::GpuRuntime& gpuRuntime,
                                                          rhi::TextureHandle handle,
                                                          const char* debugName) -> Result<void> {
    if (!handle.IsValid()) {
        return Result<void>::Ok();
    }
    auto tokenResult =
        IssueAlreadyCompletedRuntimeTokenForIdleOrSynchronousWork(gpuRuntime, debugName);
    if (tokenResult.IsErr()) {
        return Result<void>::Err(tokenResult.GetError(), std::string(tokenResult.GetMessage()));
    }
    return RetireTextureWithToken(gpuRuntime, handle, tokenResult.Unwrap());
}

[[nodiscard]] auto RetireSamplerWithToken(gpu_runtime::GpuRuntime& gpuRuntime,
                                          rhi::SamplerHandle handle,
                                          rhi::GpuRetirementToken token) -> Result<void> {
    if (!handle.IsValid()) {
        return Result<void>::Ok();
    }
    auto retireResult = gpuRuntime.ReleaseSampler(handle, token);
    if (retireResult.IsErr()) {
        return retireResult;
    }
    gpuRuntime.CollectRetired();
    return Result<void>::Ok();
}

[[nodiscard]] auto RetireSamplerAfterAlreadyCompletedWork(gpu_runtime::GpuRuntime& gpuRuntime,
                                                          rhi::SamplerHandle handle,
                                                          const char* debugName) -> Result<void> {
    if (!handle.IsValid()) {
        return Result<void>::Ok();
    }
    auto tokenResult =
        IssueAlreadyCompletedRuntimeTokenForIdleOrSynchronousWork(gpuRuntime, debugName);
    if (tokenResult.IsErr()) {
        return Result<void>::Err(tokenResult.GetError(), std::string(tokenResult.GetMessage()));
    }
    return RetireSamplerWithToken(gpuRuntime, handle, tokenResult.Unwrap());
}

[[nodiscard]] auto RetireBindGroupWithToken(gpu_runtime::GpuRuntime& gpuRuntime,
                                            rhi::BindGroupHandle handle,
                                            rhi::GpuRetirementToken token) -> Result<void> {
    if (!handle.IsValid()) {
        return Result<void>::Ok();
    }
    auto retireResult = gpuRuntime.RetireBindGroup(handle, token);
    if (retireResult.IsErr()) {
        return retireResult;
    }
    gpuRuntime.CollectRetired();
    return Result<void>::Ok();
}

[[nodiscard]] auto RetireBindGroupAfterAlreadyCompletedWork(
    gpu_runtime::GpuRuntime& gpuRuntime, rhi::BindGroupHandle handle,
    const char* debugName) -> Result<void> {
    if (!handle.IsValid()) {
        return Result<void>::Ok();
    }
    auto tokenResult =
        IssueAlreadyCompletedRuntimeTokenForIdleOrSynchronousWork(gpuRuntime, debugName);
    if (tokenResult.IsErr()) {
        return Result<void>::Err(tokenResult.GetError(), std::string(tokenResult.GetMessage()));
    }
    return RetireBindGroupWithToken(gpuRuntime, handle, tokenResult.Unwrap());
}

void RetireOrFatal(gpu_runtime::GpuRuntime& gpuRuntime, rhi::BufferHandle handle,
                   const char* debugName) noexcept {
    auto result = RetireBufferAfterAlreadyCompletedWork(gpuRuntime, handle, debugName);
    if (result.IsErr()) {
        Fatal("RenderResidency", result.GetMessage());
    }
}

void RetireOrFatal(gpu_runtime::GpuRuntime& gpuRuntime, rhi::TextureHandle handle,
                   const char* debugName) noexcept {
    auto result = RetireTextureAfterAlreadyCompletedWork(gpuRuntime, handle, debugName);
    if (result.IsErr()) {
        Fatal("RenderResidency", result.GetMessage());
    }
}

void RetireOrFatal(gpu_runtime::GpuRuntime& gpuRuntime, rhi::SamplerHandle handle,
                   const char* debugName) noexcept {
    auto result = RetireSamplerAfterAlreadyCompletedWork(gpuRuntime, handle, debugName);
    if (result.IsErr()) {
        Fatal("RenderResidency", result.GetMessage());
    }
}

void RetireOrFatal(gpu_runtime::GpuRuntime& gpuRuntime, rhi::BindGroupHandle handle,
                   const char* debugName) noexcept {
    auto result = RetireBindGroupAfterAlreadyCompletedWork(gpuRuntime, handle, debugName);
    if (result.IsErr()) {
        Fatal("RenderResidency", result.GetMessage());
    }
}

[[nodiscard]] auto CreateEnvironmentParams(gpu_runtime::GpuRuntime& gpuRuntime,
                                           float maxPrefilterLod) -> Result<rhi::BufferHandle> {
    EnvironmentUniforms uniforms;
    uniforms.params[0] = maxPrefilterLod;

    rhi::BufferDesc desc{};
    desc.size = sizeof(EnvironmentUniforms);
    desc.usage = rhi::BufferUsage::Uniform;
    desc.memoryUsage = rhi::MemoryUsage::CpuToGpu;
    desc.debugName = "render_residency_environment_params";

    auto bufferResult = gpuRuntime.CreateBuffer(desc);
    if (bufferResult.IsErr()) {
        return Result<rhi::BufferHandle>::Err(bufferResult.GetError(),
                                              std::string(bufferResult.GetMessage()));
    }
    auto buffer = std::move(bufferResult).Unwrap();

    gpu_runtime::GpuBufferUploadRequest upload;
    upload.dst = buffer;
    upload.data = std::as_bytes(std::span{&uniforms, 1});
    auto uploadResult = gpuRuntime.UploadBuffer(upload);
    if (uploadResult.IsErr()) {
        auto retireResult =
            RetireBufferAfterAlreadyCompletedWork(gpuRuntime, buffer,
                                                  "render_residency_environment_params_error");
        if (retireResult.IsErr()) {
            return Result<rhi::BufferHandle>::Err(retireResult.GetError(),
                                                  std::string(retireResult.GetMessage()));
        }
        return Result<rhi::BufferHandle>::Err(uploadResult.GetError(),
                                              std::string(uploadResult.GetMessage()));
    }
    auto consumeResult = gpuRuntime.ConsumeUpload(uploadResult.Unwrap());
    if (consumeResult.IsErr()) {
        auto retireResult =
            RetireBufferAfterAlreadyCompletedWork(gpuRuntime, buffer,
                                                  "render_residency_environment_params_error");
        if (retireResult.IsErr()) {
            return Result<rhi::BufferHandle>::Err(retireResult.GetError(),
                                                  std::string(retireResult.GetMessage()));
        }
        return Result<rhi::BufferHandle>::Err(consumeResult.GetError(),
                                              std::string(consumeResult.GetMessage()));
    }
    return Result<rhi::BufferHandle>::Ok(buffer);
}

[[nodiscard]] auto CreateEnvironmentBindGroup(gpu_runtime::GpuRuntime& gpuRuntime,
                                              rhi::BindGroupLayoutHandle layout,
                                              EnvironmentResidencyRecord& record) -> Result<void> {
    auto bindGroupResult = gpuRuntime.AllocateBindGroup(gpu_runtime::RuntimeBindGroupDesc{
        .layout = layout,
        .scope = gpu_runtime::DescriptorScope::Global,
        .kind = gpu_runtime::DescriptorKind::SampledTexture,
        .debugName = "render_residency_environment_bind_group",
    });
    if (bindGroupResult.IsErr()) {
        return Result<void>::Err(bindGroupResult.GetError(),
                                 std::string(bindGroupResult.GetMessage()));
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
                    .range = sizeof(EnvironmentUniforms),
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
        auto retireResult =
            RetireBindGroupAfterAlreadyCompletedWork(
                gpuRuntime, record.bindGroup, "render_residency_environment_bind_group_error");
        if (retireResult.IsErr()) {
            return Result<void>::Err(retireResult.GetError(),
                                     std::string(retireResult.GetMessage()));
        }
        record.bindGroup.Reset();
        return Result<void>::Err(updateResult.GetError(), std::string(updateResult.GetMessage()));
    }
    return Result<void>::Ok();
}

} // namespace

auto RenderResidencyManager::MaterialKeyHash::operator()(const MaterialKey& key) const noexcept
    -> std::size_t {
    std::size_t hash = resource::ResourceHandle<resource::MaterialResource>::Hash{}(key.material);
    hash = CombineHash(hash, (static_cast<std::size_t>(key.albedoTexture.generation) << 32U) |
                                 key.albedoTexture.index);
    hash = CombineHash(hash, (static_cast<std::size_t>(key.normalTexture.generation) << 32U) |
                                 key.normalTexture.index);
    hash = CombineHash(hash,
                       (static_cast<std::size_t>(key.metallicRoughnessTexture.generation) << 32U) |
                           key.metallicRoughnessTexture.index);
    hash = CombineHash(hash, (static_cast<std::size_t>(key.emissiveTexture.generation) << 32U) |
                                 key.emissiveTexture.index);
    return hash;
}

auto RenderResidencyManager::TextureKeyHash::operator()(const TextureKey& key) const noexcept
    -> std::size_t {
    std::size_t hash = resource::ResourceHandle<resource::TextureResource>::Hash{}(key.resource);
    hash = CombineHash(hash, static_cast<std::size_t>(key.policy.slot));
    hash = CombineHash(hash, static_cast<std::size_t>(key.policy.colorSpace));
    return hash;
}

RenderResidencyManager::RenderResidencyManager(
    rhi::RHIDevice& device, gpu_runtime::GpuRuntime& gpuRuntime,
    rhi::BindGroupLayoutHandle materialBindGroupLayout,
    rhi::BindGroupLayoutHandle environmentBindGroupLayout)
    : device_(&device), gpuRuntime_(&gpuRuntime), materialBindGroupLayout_(materialBindGroupLayout),
      environmentBindGroupLayout_(environmentBindGroupLayout) {}

RenderResidencyManager::~RenderResidencyManager() {
    Shutdown();
}

auto RenderResidencyManager::CreateEnvironmentBindGroupLayout(rhi::RHIDevice& device)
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

auto RenderResidencyManager::DeviceAvailable() const noexcept -> bool {
    return device_ != nullptr && gpuRuntime_ != nullptr && !deviceLost_ && !shutdown_;
}

auto RenderResidencyManager::NextTextureHandle() noexcept -> TextureResidencyHandle {
    return TextureResidencyHandle{.index = nextTextureHandleIndex_++, .generation = 1};
}

auto RenderResidencyManager::GetOrUploadMesh(
    resource::ResourceHandle<resource::MeshResource> handle, const resource::MeshResource& mesh)
    -> Result<std::reference_wrapper<const MeshResidencyRecord>> {
    if (!DeviceAvailable()) {
        return Result<std::reference_wrapper<const MeshResidencyRecord>>::Err(
            ErrorCode::DeviceLost, "RenderResidency: device is not available for mesh residency");
    }
    auto it = meshes_.find(handle);
    if (it != meshes_.end()) {
        return Result<std::reference_wrapper<const MeshResidencyRecord>>::Ok(std::cref(it->second));
    }

    auto validation = render_assets::geometry::ValidateGeometryBackendCompatibility(mesh);
    if (validation.IsErr()) {
        ++metrics_.failedRequests;
        return Result<std::reference_wrapper<const MeshResidencyRecord>>::Err(
            validation.GetError(), std::string(validation.GetMessage()));
    }
    auto upload = gpu_upload::UploadMeshBuffers(*gpuRuntime_, mesh);
    if (upload.IsErr()) {
        ++metrics_.failedRequests;
        return Result<std::reference_wrapper<const MeshResidencyRecord>>::Err(
            upload.GetError(), std::string(upload.GetMessage()));
    }

    auto buffers = std::move(upload).Unwrap();
    MeshResidencyRecord record;
    record.state = RenderResidencyState::Resident;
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
    RecomputeMetrics();
    return Result<std::reference_wrapper<const MeshResidencyRecord>>::Ok(
        std::cref(emplacedIt->second));
}

auto RenderResidencyManager::CreateTextureRecord(
    resource::ResourceHandle<resource::TextureResource> handle,
    const resource::TextureResource& texture, std::string_view debugName,
    TextureResidencyPolicy policy) -> Result<TextureResidencyRecord> {
    auto rhiFormat = TextureFormatToRhi(texture.GetFormat());
    if (rhiFormat.IsErr()) {
        return Result<TextureResidencyRecord>::Err(rhiFormat.GetError(),
                                                   std::string(rhiFormat.GetMessage()));
    }

    rhi::TextureDesc desc{};
    desc.width = texture.GetWidth();
    desc.height = texture.GetHeight();
    desc.format = rhiFormat.Unwrap();
    desc.usage = rhi::TextureUsage::Sampled | rhi::TextureUsage::TransferDst;
    const std::string debugNameStorage{debugName};
    desc.debugName = debugNameStorage.c_str();

    auto textureResult = gpuRuntime_->CreateTexture(desc);
    if (textureResult.IsErr()) {
        return Result<TextureResidencyRecord>::Err(textureResult.GetError(),
                                                   std::string(textureResult.GetMessage()));
    }

    TextureResidencyRecord record;
    record.handle = NextTextureHandle();
    record.state = RenderResidencyState::Resident;
    record.resourceHandle = handle;
    record.slot = policy.slot;
    record.colorSpace = policy.colorSpace;
    record.texture = std::move(textureResult).Unwrap();
    record.width = texture.GetWidth();
    record.height = texture.GetHeight();
    record.mipLevels = desc.mipLevels;
    record.arrayLayers = desc.arrayLayers;
    record.residentByteSize = texture.GetData().size();

    gpu_runtime::GpuTextureUploadRequest upload;
    upload.dst = record.texture;
    upload.width = texture.GetWidth();
    upload.height = texture.GetHeight();
    upload.format = desc.format;
    upload.data = texture.GetData();
    auto uploadResult = gpuRuntime_->UploadTexture2D(upload);
    if (uploadResult.IsErr()) {
        auto retireResult =
            RetireTextureAfterAlreadyCompletedWork(*gpuRuntime_, record.texture,
                                                   "render_residency_texture_error");
        if (retireResult.IsErr()) {
            return Result<TextureResidencyRecord>::Err(retireResult.GetError(),
                                                       std::string(retireResult.GetMessage()));
        }
        return Result<TextureResidencyRecord>::Err(uploadResult.GetError(),
                                                   std::string(uploadResult.GetMessage()));
    }
    auto consumeResult = gpuRuntime_->ConsumeUpload(uploadResult.Unwrap());
    if (consumeResult.IsErr()) {
        auto retireResult =
            RetireTextureAfterAlreadyCompletedWork(*gpuRuntime_, record.texture,
                                                   "render_residency_texture_error");
        if (retireResult.IsErr()) {
            return Result<TextureResidencyRecord>::Err(retireResult.GetError(),
                                                       std::string(retireResult.GetMessage()));
        }
        return Result<TextureResidencyRecord>::Err(consumeResult.GetError(),
                                                   std::string(consumeResult.GetMessage()));
    }

    auto samplerResult = CreateSampler(*gpuRuntime_, "render_residency_texture_sampler",
                                       rhi::AddressMode::Repeat, 0.0F);
    if (samplerResult.IsErr()) {
        auto retireResult =
            RetireTextureAfterAlreadyCompletedWork(*gpuRuntime_, record.texture,
                                                   "render_residency_texture_error");
        if (retireResult.IsErr()) {
            return Result<TextureResidencyRecord>::Err(retireResult.GetError(),
                                                       std::string(retireResult.GetMessage()));
        }
        return Result<TextureResidencyRecord>::Err(samplerResult.GetError(),
                                                   std::string(samplerResult.GetMessage()));
    }
    record.sampler = std::move(samplerResult).Unwrap();
    record.mipReadiness = ReadyVector(record.mipLevels);
    record.layerReadiness = ReadyVector(record.arrayLayers);
    return Result<TextureResidencyRecord>::Ok(std::move(record));
}

auto RenderResidencyManager::GetOrUploadTexture(
    resource::ResourceHandle<resource::TextureResource> handle,
    const resource::TextureResource& texture, TextureResidencyPolicy policy)
    -> Result<std::reference_wrapper<const TextureResidencyRecord>> {
    if (!DeviceAvailable()) {
        return Result<std::reference_wrapper<const TextureResidencyRecord>>::Err(
            ErrorCode::DeviceLost,
            "RenderResidency: device is not available for texture residency");
    }
    const TextureKey key{.resource = handle, .policy = policy};
    auto it = textures_.find(key);
    if (it != textures_.end()) {
        return Result<std::reference_wrapper<const TextureResidencyRecord>>::Ok(
            std::cref(it->second));
    }

    auto record = CreateTextureRecord(handle, texture, "render_residency_texture", policy);
    if (record.IsErr()) {
        ++metrics_.failedRequests;
        return Result<std::reference_wrapper<const TextureResidencyRecord>>::Err(
            record.GetError(), std::string(record.GetMessage()));
    }
    auto [emplacedIt, emplaced] = textures_.emplace(key, std::move(record).Unwrap());
    (void)emplaced;
    RecomputeMetrics();
    return Result<std::reference_wrapper<const TextureResidencyRecord>>::Ok(
        std::cref(emplacedIt->second));
}

auto RenderResidencyManager::CreateExplicitTextureEntry(const resource::TextureResource& texture,
                                                        std::string_view policyKey,
                                                        resource::MaterialTextureSlot slot)
    -> Result<std::reference_wrapper<const TextureResidencyRecord>> {
    if (!DeviceAvailable()) {
        return Result<std::reference_wrapper<const TextureResidencyRecord>>::Err(
            ErrorCode::DeviceLost,
            "RenderResidency: device is not available for explicit texture residency");
    }
    if (policyKey.empty()) {
        return Result<std::reference_wrapper<const TextureResidencyRecord>>::Err(
            ErrorCode::InvalidData,
            "RenderResidency: explicit texture policy key must not be empty");
    }
    const std::string key{policyKey};
    auto existing = explicitTextures_.find(key);
    if (existing != explicitTextures_.end()) {
        return Result<std::reference_wrapper<const TextureResidencyRecord>>::Ok(
            std::cref(existing->second));
    }

    auto colorSpace = render_assets::material::ExpectedStandardPBRTextureColorSpace(slot);
    if (colorSpace.IsErr()) {
        ++metrics_.failedRequests;
        return Result<std::reference_wrapper<const TextureResidencyRecord>>::Err(
            colorSpace.GetError(), std::string(colorSpace.GetMessage()));
    }
    auto record = CreateTextureRecord(
        {}, texture, policyKey,
        TextureResidencyPolicy{.slot = slot, .colorSpace = colorSpace.Unwrap()});
    if (record.IsErr()) {
        ++metrics_.failedRequests;
        return Result<std::reference_wrapper<const TextureResidencyRecord>>::Err(
            record.GetError(), std::string(record.GetMessage()));
    }
    auto value = std::move(record).Unwrap();
    value.explicitPolicyKey = key;
    auto [emplacedIt, emplaced] = explicitTextures_.emplace(key, std::move(value));
    (void)emplaced;
    RecomputeMetrics();
    return Result<std::reference_wrapper<const TextureResidencyRecord>>::Ok(
        std::cref(emplacedIt->second));
}

auto RenderResidencyManager::CreateMaterialRecord(
    const resource::MaterialResource& material, const TextureResidencyRecord& albedoTexture,
    const TextureResidencyRecord& normalTexture,
    const TextureResidencyRecord& metallicRoughnessTexture,
    const TextureResidencyRecord& emissiveTexture) -> Result<MaterialResidencyRecord> {
    MaterialResidencyRecord record;
    record.state = RenderResidencyState::Resident;
    record.albedoTexture = albedoTexture.handle;
    record.normalTexture = normalTexture.handle;
    record.metallicRoughnessTexture = metallicRoughnessTexture.handle;
    record.emissiveTexture = emissiveTexture.handle;
    record.baseColorFactor = material.GetAlbedoFactor();
    record.emissiveFactor = material.GetEmissiveFactor();
    record.normalScale = material.GetNormalScale();
    record.metallicFactor = material.GetMetallicFactor();
    record.roughnessFactor = material.GetRoughnessFactor();
    record.residentByteSize = kMaterialUniformBytes;

    const MaterialUniforms uniforms{
        .baseColorFactor = material.GetAlbedoFactor(),
        .emissiveAndNormalScale = {material.GetEmissiveFactor().x, material.GetEmissiveFactor().y,
                                   material.GetEmissiveFactor().z, material.GetNormalScale()},
        .metallicRoughnessPadding = {material.GetMetallicFactor(), material.GetRoughnessFactor(),
                                     0.0f, 0.0f},
    };

    rhi::BufferDesc uboDesc{};
    uboDesc.size = sizeof(MaterialUniforms);
    uboDesc.usage = rhi::BufferUsage::Uniform;
    uboDesc.memoryUsage = rhi::MemoryUsage::CpuToGpu;
    uboDesc.debugName = "render_residency_material_ubo";
    auto uboResult = gpuRuntime_->CreateBuffer(uboDesc);
    if (uboResult.IsErr()) {
        return Result<MaterialResidencyRecord>::Err(uboResult.GetError(),
                                                    std::string(uboResult.GetMessage()));
    }
    record.materialUBO = std::move(uboResult).Unwrap();

    gpu_runtime::GpuBufferUploadRequest upload;
    upload.dst = record.materialUBO;
    upload.data = std::as_bytes(std::span{&uniforms, 1});
    auto uploadResult = gpuRuntime_->UploadBuffer(upload);
    if (uploadResult.IsErr()) {
        auto retireResult =
            RetireBufferAfterAlreadyCompletedWork(*gpuRuntime_, record.materialUBO,
                                                  "render_residency_material_error");
        if (retireResult.IsErr()) {
            return Result<MaterialResidencyRecord>::Err(retireResult.GetError(),
                                                        std::string(retireResult.GetMessage()));
        }
        return Result<MaterialResidencyRecord>::Err(uploadResult.GetError(),
                                                    std::string(uploadResult.GetMessage()));
    }
    auto consumeResult = gpuRuntime_->ConsumeUpload(uploadResult.Unwrap());
    if (consumeResult.IsErr()) {
        auto retireResult =
            RetireBufferAfterAlreadyCompletedWork(*gpuRuntime_, record.materialUBO,
                                                  "render_residency_material_error");
        if (retireResult.IsErr()) {
            return Result<MaterialResidencyRecord>::Err(retireResult.GetError(),
                                                        std::string(retireResult.GetMessage()));
        }
        return Result<MaterialResidencyRecord>::Err(consumeResult.GetError(),
                                                    std::string(consumeResult.GetMessage()));
    }

    auto bindGroupResult = gpuRuntime_->AllocateBindGroup(gpu_runtime::RuntimeBindGroupDesc{
        .layout = materialBindGroupLayout_,
        .scope = gpu_runtime::DescriptorScope::Global,
        .kind = gpu_runtime::DescriptorKind::SampledTexture,
        .debugName = "render_residency_material_bind_group",
    });
    if (bindGroupResult.IsErr()) {
        auto retireResult =
            RetireBufferAfterAlreadyCompletedWork(*gpuRuntime_, record.materialUBO,
                                                  "render_residency_material_error");
        if (retireResult.IsErr()) {
            return Result<MaterialResidencyRecord>::Err(retireResult.GetError(),
                                                        std::string(retireResult.GetMessage()));
        }
        return Result<MaterialResidencyRecord>::Err(bindGroupResult.GetError(),
                                                    std::string(bindGroupResult.GetMessage()));
    }
    record.bindGroup = std::move(bindGroupResult).Unwrap();

    std::array<rhi::BindGroupWrite, 5> writes{{
        rhi::BindGroupWrite{
            .bindGroup = record.bindGroup,
            .binding = 0,
            .type = rhi::BindingType::UniformBuffer,
            .buffer =
                rhi::BufferBinding{
                    .buffer = record.materialUBO,
                    .offset = 0,
                    .range = sizeof(MaterialUniforms),
                },
        },
        rhi::BindGroupWrite{
            .bindGroup = record.bindGroup,
            .binding = 1,
            .type = rhi::BindingType::CombinedImageSampler,
            .image = rhi::CombinedImageSamplerBinding{.texture = albedoTexture.texture,
                                                      .sampler = albedoTexture.sampler},
        },
        rhi::BindGroupWrite{
            .bindGroup = record.bindGroup,
            .binding = 2,
            .type = rhi::BindingType::CombinedImageSampler,
            .image = rhi::CombinedImageSamplerBinding{.texture = normalTexture.texture,
                                                      .sampler = normalTexture.sampler},
        },
        rhi::BindGroupWrite{
            .bindGroup = record.bindGroup,
            .binding = 3,
            .type = rhi::BindingType::CombinedImageSampler,
            .image = rhi::CombinedImageSamplerBinding{.texture = metallicRoughnessTexture.texture,
                                                      .sampler = metallicRoughnessTexture.sampler},
        },
        rhi::BindGroupWrite{
            .bindGroup = record.bindGroup,
            .binding = 4,
            .type = rhi::BindingType::CombinedImageSampler,
            .image = rhi::CombinedImageSamplerBinding{.texture = emissiveTexture.texture,
                                                      .sampler = emissiveTexture.sampler},
        },
    }};
    auto updateResult = gpuRuntime_->UpdateBindGroup(writes);
    if (updateResult.IsErr()) {
        auto retireBindGroupResult =
            RetireBindGroupAfterAlreadyCompletedWork(
                *gpuRuntime_, record.bindGroup, "render_residency_material_bind_group_error");
        if (retireBindGroupResult.IsErr()) {
            return Result<MaterialResidencyRecord>::Err(
                retireBindGroupResult.GetError(), std::string(retireBindGroupResult.GetMessage()));
        }
        auto retireBufferResult =
            RetireBufferAfterAlreadyCompletedWork(*gpuRuntime_, record.materialUBO,
                                                  "render_residency_material_error");
        if (retireBufferResult.IsErr()) {
            return Result<MaterialResidencyRecord>::Err(retireBufferResult.GetError(),
                                                        std::string(retireBufferResult.GetMessage()));
        }
        return Result<MaterialResidencyRecord>::Err(updateResult.GetError(),
                                                    std::string(updateResult.GetMessage()));
    }
    return Result<MaterialResidencyRecord>::Ok(std::move(record));
}

auto RenderResidencyManager::GetOrUploadMaterial(
    resource::ResourceHandle<resource::MaterialResource> handle,
    const resource::MaterialResource& material, const TextureResidencyRecord& albedoTexture,
    const TextureResidencyRecord& normalTexture,
    const TextureResidencyRecord& metallicRoughnessTexture,
    const TextureResidencyRecord& emissiveTexture)
    -> Result<std::reference_wrapper<const MaterialResidencyRecord>> {
    if (!DeviceAvailable()) {
        return Result<std::reference_wrapper<const MaterialResidencyRecord>>::Err(
            ErrorCode::DeviceLost,
            "RenderResidency: device is not available for material residency");
    }

    MaterialKey key{.material = handle,
                    .albedoTexture = albedoTexture.handle,
                    .normalTexture = normalTexture.handle,
                    .metallicRoughnessTexture = metallicRoughnessTexture.handle,
                    .emissiveTexture = emissiveTexture.handle};
    auto it = materials_.find(key);
    if (it != materials_.end()) {
        return Result<std::reference_wrapper<const MaterialResidencyRecord>>::Ok(
            std::cref(it->second));
    }

    auto validation = render_assets::material::ValidateForwardStandardPBRMaterial(material);
    if (validation.IsErr()) {
        ++metrics_.failedRequests;
        return Result<std::reference_wrapper<const MaterialResidencyRecord>>::Err(
            validation.GetError(), std::string(validation.GetMessage()));
    }
    auto record = CreateMaterialRecord(material, albedoTexture, normalTexture,
                                       metallicRoughnessTexture, emissiveTexture);
    if (record.IsErr()) {
        ++metrics_.failedRequests;
        return Result<std::reference_wrapper<const MaterialResidencyRecord>>::Err(
            record.GetError(), std::string(record.GetMessage()));
    }
    auto value = std::move(record).Unwrap();
    value.resourceHandle = handle;
    auto [emplacedIt, emplaced] = materials_.emplace(key, std::move(value));
    (void)emplaced;
    RecomputeMetrics();
    return Result<std::reference_wrapper<const MaterialResidencyRecord>>::Ok(
        std::cref(emplacedIt->second));
}

auto RenderResidencyManager::CreateExplicitMaterialEntry(
    std::string_view policyKey, const resource::MaterialResource& material,
    const TextureResidencyRecord& albedoTexture, const TextureResidencyRecord& normalTexture,
    const TextureResidencyRecord& metallicRoughnessTexture,
    const TextureResidencyRecord& emissiveTexture)
    -> Result<std::reference_wrapper<const MaterialResidencyRecord>> {
    if (!DeviceAvailable()) {
        return Result<std::reference_wrapper<const MaterialResidencyRecord>>::Err(
            ErrorCode::DeviceLost,
            "RenderResidency: device is not available for explicit material residency");
    }
    if (policyKey.empty()) {
        return Result<std::reference_wrapper<const MaterialResidencyRecord>>::Err(
            ErrorCode::InvalidData,
            "RenderResidency: explicit material policy key must not be empty");
    }
    const std::string key{policyKey};
    auto existing = explicitMaterials_.find(key);
    if (existing != explicitMaterials_.end()) {
        return Result<std::reference_wrapper<const MaterialResidencyRecord>>::Ok(
            std::cref(existing->second));
    }

    auto validation = render_assets::material::ValidateForwardStandardPBRMaterial(material);
    if (validation.IsErr()) {
        ++metrics_.failedRequests;
        return Result<std::reference_wrapper<const MaterialResidencyRecord>>::Err(
            validation.GetError(), std::string(validation.GetMessage()));
    }
    auto record = CreateMaterialRecord(material, albedoTexture, normalTexture,
                                       metallicRoughnessTexture, emissiveTexture);
    if (record.IsErr()) {
        ++metrics_.failedRequests;
        return Result<std::reference_wrapper<const MaterialResidencyRecord>>::Err(
            record.GetError(), std::string(record.GetMessage()));
    }
    auto [emplacedIt, emplaced] = explicitMaterials_.emplace(key, std::move(record).Unwrap());
    (void)emplaced;
    RecomputeMetrics();
    return Result<std::reference_wrapper<const MaterialResidencyRecord>>::Ok(
        std::cref(emplacedIt->second));
}

auto RenderResidencyManager::CreateEnvironmentRecord(
    const resource::EnvironmentResource& environment, const TextureResidencyRecord& brdfLut,
    EnvironmentKey handle) -> Result<EnvironmentResidencyRecord> {
    EnvironmentResidencyRecord record;
    record.state = RenderResidencyState::Resident;
    record.resourceHandle = handle;
    record.maxPrefilterLod = environment.GetMaxPrefilterLod();

    auto env = UploadCube(*gpuRuntime_, environment.GetEnvCubemapSize(),
                          environment.GetEnvCubemapMipLevels(), environment.GetEnvCubemapData(),
                          "render_residency_environment_env");
    if (env.IsErr()) {
        return Result<EnvironmentResidencyRecord>::Err(env.GetError(),
                                                       std::string(env.GetMessage()));
    }
    record.envCubemap = std::move(env).Unwrap();

    auto irradiance =
        UploadCube(*gpuRuntime_, environment.GetIrradianceSize(), 1,
                   environment.GetIrradianceData(), "render_residency_environment_irradiance");
    if (irradiance.IsErr()) {
        DestroyEnvironmentRecord(record);
        return Result<EnvironmentResidencyRecord>::Err(irradiance.GetError(),
                                                       std::string(irradiance.GetMessage()));
    }
    record.irradianceCubemap = std::move(irradiance).Unwrap();

    auto prefilter = UploadCube(*gpuRuntime_, environment.GetPrefilterSize(),
                                environment.GetPrefilterMipLevels(), environment.GetPrefilterData(),
                                "render_residency_environment_prefilter");
    if (prefilter.IsErr()) {
        DestroyEnvironmentRecord(record);
        return Result<EnvironmentResidencyRecord>::Err(prefilter.GetError(),
                                                       std::string(prefilter.GetMessage()));
    }
    record.prefilterCubemap = std::move(prefilter).Unwrap();

    auto envSampler = CreateSampler(*gpuRuntime_, "render_residency_environment_env_sampler",
                                    rhi::AddressMode::ClampToEdge, 0.0F);
    if (envSampler.IsErr()) {
        DestroyEnvironmentRecord(record);
        return Result<EnvironmentResidencyRecord>::Err(envSampler.GetError(),
                                                       std::string(envSampler.GetMessage()));
    }
    record.envCubemap.sampler = std::move(envSampler).Unwrap();
    auto irradianceSampler =
        CreateSampler(*gpuRuntime_, "render_residency_environment_irradiance_sampler",
                      rhi::AddressMode::ClampToEdge, 0.0F);
    if (irradianceSampler.IsErr()) {
        DestroyEnvironmentRecord(record);
        return Result<EnvironmentResidencyRecord>::Err(irradianceSampler.GetError(),
                                                       std::string(irradianceSampler.GetMessage()));
    }
    record.irradianceCubemap.sampler = std::move(irradianceSampler).Unwrap();
    auto prefilterSampler =
        CreateSampler(*gpuRuntime_, "render_residency_environment_prefilter_sampler",
                      rhi::AddressMode::ClampToEdge, environment.GetMaxPrefilterLod());
    if (prefilterSampler.IsErr()) {
        DestroyEnvironmentRecord(record);
        return Result<EnvironmentResidencyRecord>::Err(prefilterSampler.GetError(),
                                                       std::string(prefilterSampler.GetMessage()));
    }
    record.prefilterCubemap.sampler = std::move(prefilterSampler).Unwrap();

    record.brdfLut.texture = brdfLut.texture;
    record.brdfLut.sampler = brdfLut.sampler;
    record.brdfLut.mipReadiness = brdfLut.mipReadiness;
    record.brdfLut.layerReadiness = brdfLut.layerReadiness;

    auto params = CreateEnvironmentParams(*gpuRuntime_, environment.GetMaxPrefilterLod());
    if (params.IsErr()) {
        DestroyEnvironmentRecord(record);
        return Result<EnvironmentResidencyRecord>::Err(params.GetError(),
                                                       std::string(params.GetMessage()));
    }
    record.paramsUBO = std::move(params).Unwrap();

    auto bind = CreateEnvironmentBindGroup(*gpuRuntime_, environmentBindGroupLayout_, record);
    if (bind.IsErr()) {
        DestroyEnvironmentRecord(record);
        return Result<EnvironmentResidencyRecord>::Err(bind.GetError(),
                                                       std::string(bind.GetMessage()));
    }
    record.residentByteSize = environment.GetEnvCubemapData().size() +
                              environment.GetIrradianceData().size() +
                              environment.GetPrefilterData().size() + sizeof(EnvironmentUniforms);
    return Result<EnvironmentResidencyRecord>::Ok(std::move(record));
}

auto RenderResidencyManager::GetOrUploadEnvironment(
    resource::ResourceHandle<resource::EnvironmentResource> handle,
    const resource::EnvironmentResource& environment, const TextureResidencyRecord& brdfLut)
    -> Result<std::reference_wrapper<const EnvironmentResidencyRecord>> {
    if (!DeviceAvailable()) {
        return Result<std::reference_wrapper<const EnvironmentResidencyRecord>>::Err(
            ErrorCode::DeviceLost,
            "RenderResidency: device is not available for environment residency");
    }
    auto it = environments_.find(handle);
    if (it != environments_.end()) {
        return Result<std::reference_wrapper<const EnvironmentResidencyRecord>>::Ok(
            std::cref(it->second));
    }
    auto record = CreateEnvironmentRecord(environment, brdfLut, handle);
    if (record.IsErr()) {
        ++metrics_.failedRequests;
        return Result<std::reference_wrapper<const EnvironmentResidencyRecord>>::Err(
            record.GetError(), std::string(record.GetMessage()));
    }
    auto [emplacedIt, emplaced] = environments_.emplace(handle, std::move(record).Unwrap());
    (void)emplaced;
    RecomputeMetrics();
    return Result<std::reference_wrapper<const EnvironmentResidencyRecord>>::Ok(
        std::cref(emplacedIt->second));
}

auto RenderResidencyManager::CreateInertEnvironmentRecord() -> Result<EnvironmentResidencyRecord> {
    EnvironmentResidencyRecord record;
    record.state = RenderResidencyState::Resident;
    record.inert = true;

    std::vector<std::byte> blackCube(6U * kRgba16fBytesPerTexel, std::byte{0});
    std::vector<std::byte> blackBrdf(4U, std::byte{0});

    auto env = UploadCube(*gpuRuntime_, 1, 1, blackCube, "render_residency_inert_env");
    if (env.IsErr()) {
        return Result<EnvironmentResidencyRecord>::Err(env.GetError(),
                                                       std::string(env.GetMessage()));
    }
    record.envCubemap = std::move(env).Unwrap();
    auto irradiance =
        UploadCube(*gpuRuntime_, 1, 1, blackCube, "render_residency_inert_irradiance");
    if (irradiance.IsErr()) {
        DestroyEnvironmentRecord(record);
        return Result<EnvironmentResidencyRecord>::Err(irradiance.GetError(),
                                                       std::string(irradiance.GetMessage()));
    }
    record.irradianceCubemap = std::move(irradiance).Unwrap();
    auto prefilter =
        UploadCube(*gpuRuntime_, 1, 1, blackCube, "render_residency_inert_prefilter");
    if (prefilter.IsErr()) {
        DestroyEnvironmentRecord(record);
        return Result<EnvironmentResidencyRecord>::Err(prefilter.GetError(),
                                                       std::string(prefilter.GetMessage()));
    }
    record.prefilterCubemap = std::move(prefilter).Unwrap();

    rhi::TextureDesc brdfDesc{};
    brdfDesc.width = 1;
    brdfDesc.height = 1;
    brdfDesc.format = rhi::Format::R16G16_SFloat;
    brdfDesc.usage = rhi::TextureUsage::Sampled | rhi::TextureUsage::TransferDst;
    brdfDesc.debugName = "render_residency_inert_brdf";
    auto brdfTexture = gpuRuntime_->CreateTexture(brdfDesc);
    if (brdfTexture.IsErr()) {
        DestroyEnvironmentRecord(record);
        return Result<EnvironmentResidencyRecord>::Err(brdfTexture.GetError(),
                                                       std::string(brdfTexture.GetMessage()));
    }
    record.ownedBrdfLut = std::move(brdfTexture).Unwrap();
    record.brdfLut.texture = record.ownedBrdfLut;

    gpu_runtime::GpuTextureUploadRequest brdfUpload;
    brdfUpload.dst = record.ownedBrdfLut;
    brdfUpload.width = 1;
    brdfUpload.height = 1;
    brdfUpload.format = rhi::Format::R16G16_SFloat;
    brdfUpload.data = blackBrdf;
    auto brdfUploadResult = gpuRuntime_->UploadTexture2D(brdfUpload);
    if (brdfUploadResult.IsErr()) {
        DestroyEnvironmentRecord(record);
        return Result<EnvironmentResidencyRecord>::Err(brdfUploadResult.GetError(),
                                                       std::string(brdfUploadResult.GetMessage()));
    }
    auto brdfConsumeResult = gpuRuntime_->ConsumeUpload(brdfUploadResult.Unwrap());
    if (brdfConsumeResult.IsErr()) {
        DestroyEnvironmentRecord(record);
        return Result<EnvironmentResidencyRecord>::Err(brdfConsumeResult.GetError(),
                                                       std::string(brdfConsumeResult.GetMessage()));
    }

    auto envSampler = CreateSampler(*gpuRuntime_, "render_residency_inert_env_sampler",
                                    rhi::AddressMode::ClampToEdge, 0.0F);
    if (envSampler.IsErr()) {
        DestroyEnvironmentRecord(record);
        return Result<EnvironmentResidencyRecord>::Err(envSampler.GetError(),
                                                       std::string(envSampler.GetMessage()));
    }
    record.envCubemap.sampler = std::move(envSampler).Unwrap();
    auto irradianceSampler = CreateSampler(*gpuRuntime_, "render_residency_inert_irradiance_sampler",
                                           rhi::AddressMode::ClampToEdge, 0.0F);
    if (irradianceSampler.IsErr()) {
        DestroyEnvironmentRecord(record);
        return Result<EnvironmentResidencyRecord>::Err(irradianceSampler.GetError(),
                                                       std::string(irradianceSampler.GetMessage()));
    }
    record.irradianceCubemap.sampler = std::move(irradianceSampler).Unwrap();
    auto prefilterSampler = CreateSampler(*gpuRuntime_, "render_residency_inert_prefilter_sampler",
                                          rhi::AddressMode::ClampToEdge, 0.0F);
    if (prefilterSampler.IsErr()) {
        DestroyEnvironmentRecord(record);
        return Result<EnvironmentResidencyRecord>::Err(prefilterSampler.GetError(),
                                                       std::string(prefilterSampler.GetMessage()));
    }
    record.prefilterCubemap.sampler = std::move(prefilterSampler).Unwrap();
    auto brdfSampler = CreateSampler(*gpuRuntime_, "render_residency_inert_brdf_sampler",
                                     rhi::AddressMode::ClampToEdge, 0.0F);
    if (brdfSampler.IsErr()) {
        DestroyEnvironmentRecord(record);
        return Result<EnvironmentResidencyRecord>::Err(brdfSampler.GetError(),
                                                       std::string(brdfSampler.GetMessage()));
    }
    record.ownedBrdfLutSampler = std::move(brdfSampler).Unwrap();
    record.brdfLut.sampler = record.ownedBrdfLutSampler;
    record.brdfLut.mipReadiness = ReadyVector(1);
    record.brdfLut.layerReadiness = ReadyVector(1);

    auto params = CreateEnvironmentParams(*gpuRuntime_, 0.0F);
    if (params.IsErr()) {
        DestroyEnvironmentRecord(record);
        return Result<EnvironmentResidencyRecord>::Err(params.GetError(),
                                                       std::string(params.GetMessage()));
    }
    record.paramsUBO = std::move(params).Unwrap();
    auto bind = CreateEnvironmentBindGroup(*gpuRuntime_, environmentBindGroupLayout_, record);
    if (bind.IsErr()) {
        DestroyEnvironmentRecord(record);
        return Result<EnvironmentResidencyRecord>::Err(bind.GetError(),
                                                       std::string(bind.GetMessage()));
    }
    record.residentByteSize =
        blackCube.size() * 3U + blackBrdf.size() + sizeof(EnvironmentUniforms);
    return Result<EnvironmentResidencyRecord>::Ok(std::move(record));
}

auto RenderResidencyManager::GetInertEnvironment(EnvironmentResidencyPolicy policy)
    -> Result<std::reference_wrapper<const EnvironmentResidencyRecord>> {
    if (policy != EnvironmentResidencyPolicy::AllowNoEnvironment) {
        return Result<std::reference_wrapper<const EnvironmentResidencyRecord>>::Err(
            ErrorCode::InvalidData,
            "RenderResidency: inert environment requires explicit AllowNoEnvironment policy");
    }
    if (!DeviceAvailable()) {
        return Result<std::reference_wrapper<const EnvironmentResidencyRecord>>::Err(
            ErrorCode::DeviceLost,
            "RenderResidency: device is not available for inert environment residency");
    }
    if (inertEnvironmentCreated_) {
        return Result<std::reference_wrapper<const EnvironmentResidencyRecord>>::Ok(
            std::cref(inertEnvironment_));
    }
    auto record = CreateInertEnvironmentRecord();
    if (record.IsErr()) {
        ++metrics_.failedRequests;
        return Result<std::reference_wrapper<const EnvironmentResidencyRecord>>::Err(
            record.GetError(), std::string(record.GetMessage()));
    }
    inertEnvironment_ = std::move(record).Unwrap();
    inertEnvironmentCreated_ = true;
    RecomputeMetrics();
    return Result<std::reference_wrapper<const EnvironmentResidencyRecord>>::Ok(
        std::cref(inertEnvironment_));
}

auto RenderResidencyManager::GetMesh(resource::ResourceHandle<resource::MeshResource> handle) const
    -> const MeshResidencyRecord* {
    auto it = meshes_.find(handle);
    return it == meshes_.end() ? nullptr : &it->second;
}

auto RenderResidencyManager::GetTexture(resource::ResourceHandle<resource::TextureResource> handle,
                                        TextureResidencyPolicy policy) const
    -> const TextureResidencyRecord* {
    auto it = textures_.find(TextureKey{.resource = handle, .policy = policy});
    return it == textures_.end() ? nullptr : &it->second;
}

void RenderResidencyManager::InvalidateForDeviceLost() noexcept {
    if (deviceLost_) {
        return;
    }
    deviceLost_ = true;
    ++metrics_.deviceLostInvalidationCount;
    for (auto& [key, record] : meshes_) {
        (void)key;
        record.state = RenderResidencyState::DeviceLost;
    }
    for (auto& [key, record] : textures_) {
        (void)key;
        record.state = RenderResidencyState::DeviceLost;
    }
    for (auto& [key, record] : explicitTextures_) {
        (void)key;
        record.state = RenderResidencyState::DeviceLost;
    }
    for (auto& [key, record] : materials_) {
        (void)key;
        record.state = RenderResidencyState::DeviceLost;
    }
    for (auto& [key, record] : explicitMaterials_) {
        (void)key;
        record.state = RenderResidencyState::DeviceLost;
    }
    for (auto& [key, record] : environments_) {
        (void)key;
        record.state = RenderResidencyState::DeviceLost;
    }
    if (inertEnvironmentCreated_) {
        inertEnvironment_.state = RenderResidencyState::DeviceLost;
    }
}

void RenderResidencyManager::DestroyMeshRecord(MeshResidencyRecord& record) noexcept {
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

void RenderResidencyManager::DestroyTextureRecord(TextureResidencyRecord& record) noexcept {
    if (!deviceLost_ && gpuRuntime_ != nullptr) {
        if (record.texture.IsValid()) {
            RetireOrFatal(*gpuRuntime_, record.texture, "render_residency_texture");
        }
        if (record.sampler.IsValid()) {
            RetireOrFatal(*gpuRuntime_, record.sampler, "render_residency_texture_sampler");
        }
    }
    record = {};
}

void RenderResidencyManager::DestroyMaterialRecord(MaterialResidencyRecord& record) noexcept {
    if (!deviceLost_ && gpuRuntime_ != nullptr) {
        if (record.bindGroup.IsValid()) {
            RetireOrFatal(*gpuRuntime_, record.bindGroup,
                          "render_residency_material_bind_group");
        }
        if (record.materialUBO.IsValid()) {
            RetireOrFatal(*gpuRuntime_, record.materialUBO, "render_residency_material_ubo");
        }
    }
    record = {};
}

void RenderResidencyManager::DestroyEnvironmentRecord(EnvironmentResidencyRecord& record) noexcept {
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

void RenderResidencyManager::Shutdown() noexcept {
    if (shutdown_) {
        return;
    }
    lastShutdownDestroyOrder_.clear();
    lastShutdownDestroyOrder_.push_back(RenderResidencyDestroyKind::Environment);
    for (auto& [key, record] : environments_) {
        (void)key;
        DestroyEnvironmentRecord(record);
    }
    environments_.clear();
    if (inertEnvironmentCreated_) {
        DestroyEnvironmentRecord(inertEnvironment_);
        inertEnvironmentCreated_ = false;
    }

    lastShutdownDestroyOrder_.push_back(RenderResidencyDestroyKind::Material);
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

    lastShutdownDestroyOrder_.push_back(RenderResidencyDestroyKind::Mesh);
    for (auto& [key, record] : meshes_) {
        (void)key;
        DestroyMeshRecord(record);
    }
    meshes_.clear();

    lastShutdownDestroyOrder_.push_back(RenderResidencyDestroyKind::Texture);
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

void RenderResidencyManager::RecomputeMetrics() noexcept {
    const std::uint32_t failedRequests = metrics_.failedRequests;
    const std::uint32_t evictionRequests = metrics_.evictionRequests;
    const std::uint32_t deviceLostInvalidationCount = metrics_.deviceLostInvalidationCount;
    metrics_ = {};
    metrics_.failedRequests = failedRequests;
    metrics_.evictionRequests = evictionRequests;
    metrics_.deviceLostInvalidationCount = deviceLostInvalidationCount;

    for (const auto& [key, record] : meshes_) {
        (void)key;
        if (record.state == RenderResidencyState::Resident) {
            ++metrics_.residentMeshCount;
            metrics_.residentMeshBytes += record.residentByteSize;
        }
    }
    for (const auto& [key, record] : textures_) {
        (void)key;
        if (record.state == RenderResidencyState::Resident) {
            ++metrics_.residentTextureCount;
            metrics_.residentTextureBytes += record.residentByteSize;
        }
    }
    for (const auto& [key, record] : explicitTextures_) {
        (void)key;
        if (record.state == RenderResidencyState::Resident) {
            ++metrics_.residentTextureCount;
            metrics_.residentTextureBytes += record.residentByteSize;
        }
    }
    for (const auto& [key, record] : materials_) {
        (void)key;
        if (record.state == RenderResidencyState::Resident) {
            ++metrics_.residentMaterialCount;
            metrics_.residentMaterialBytes += record.residentByteSize;
        }
    }
    for (const auto& [key, record] : explicitMaterials_) {
        (void)key;
        if (record.state == RenderResidencyState::Resident) {
            ++metrics_.residentMaterialCount;
            metrics_.residentMaterialBytes += record.residentByteSize;
        }
    }
    for (const auto& [key, record] : environments_) {
        (void)key;
        if (record.state == RenderResidencyState::Resident) {
            ++metrics_.residentEnvironmentCount;
            metrics_.residentEnvironmentBytes += record.residentByteSize;
        }
    }
    if (inertEnvironmentCreated_ && inertEnvironment_.state == RenderResidencyState::Resident) {
        ++metrics_.residentEnvironmentCount;
        metrics_.residentEnvironmentBytes += inertEnvironment_.residentByteSize;
    }
    metrics_.residentBytes = metrics_.residentMeshBytes + metrics_.residentTextureBytes +
                             metrics_.residentMaterialBytes + metrics_.residentEnvironmentBytes;
    metrics_.uploadBytes = metrics_.residentBytes;
}

auto RenderResidencyManager::Metrics() const noexcept -> const RenderResidencyMetrics& {
    return metrics_;
}

auto RenderResidencyManager::CapturePressureSignal(const rhi::GpuMemoryBudgetSnapshot& budget)
    -> RenderResidencyPressureSignal {
    auto normalizedBudget = budget;
    rhi::FinalizeBudgetSnapshot(normalizedBudget);

    RenderResidencyPressureSignal signal;
    signal.pressureLevel = normalizedBudget.pressureLevel;
    signal.budgetSampleSerial = normalizedBudget.sampleSerial;
    signal.diagnostics = normalizedBudget.diagnostics;

    if (!PressureRequestsEviction(normalizedBudget.pressureLevel)) {
        return signal;
    }

    signal.evictionRequested = true;
    ++metrics_.evictionRequests;

    for (const auto& [key, record] : meshes_) {
        if (record.state == RenderResidencyState::Resident) {
            signal.candidates.push_back(RenderResidencyEvictionCandidate{
                .owner = "RenderResidency",
                .handleKind = "Mesh",
                .debugName = ResourceDebugName("mesh", key.index),
                .residentBytes = record.residentByteSize,
                .state = record.state,
            });
        }
    }
    for (const auto& [key, record] : textures_) {
        if (record.state == RenderResidencyState::Resident) {
            signal.candidates.push_back(RenderResidencyEvictionCandidate{
                .owner = "RenderResidency",
                .handleKind = "Texture",
                .debugName = ResourceDebugName("texture", key.resource.index),
                .residentBytes = record.residentByteSize,
                .state = record.state,
            });
        }
    }
    for (const auto& [key, record] : explicitTextures_) {
        (void)key;
        if (record.state == RenderResidencyState::Resident) {
            signal.candidates.push_back(RenderResidencyEvictionCandidate{
                .owner = "RenderResidency",
                .handleKind = "Texture",
                .debugName = record.explicitPolicyKey,
                .residentBytes = record.residentByteSize,
                .state = record.state,
            });
        }
    }
    for (const auto& [key, record] : materials_) {
        if (record.state == RenderResidencyState::Resident) {
            signal.candidates.push_back(RenderResidencyEvictionCandidate{
                .owner = "RenderResidency",
                .handleKind = "Material",
                .debugName = ResourceDebugName("material", key.material.index),
                .residentBytes = record.residentByteSize,
                .state = record.state,
            });
        }
    }
    for (const auto& [key, record] : explicitMaterials_) {
        if (record.state == RenderResidencyState::Resident) {
            signal.candidates.push_back(RenderResidencyEvictionCandidate{
                .owner = "RenderResidency",
                .handleKind = "Material",
                .debugName = key,
                .residentBytes = record.residentByteSize,
                .state = record.state,
            });
        }
    }
    for (const auto& [key, record] : environments_) {
        if (record.state == RenderResidencyState::Resident) {
            signal.candidates.push_back(RenderResidencyEvictionCandidate{
                .owner = "RenderResidency",
                .handleKind = "Environment",
                .debugName = ResourceDebugName("environment", key.index),
                .residentBytes = record.residentByteSize,
                .state = record.state,
            });
        }
    }
    if (inertEnvironmentCreated_ && inertEnvironment_.state == RenderResidencyState::Resident) {
        signal.candidates.push_back(RenderResidencyEvictionCandidate{
            .owner = "RenderResidency",
            .handleKind = "Environment",
            .debugName = "inert-environment",
            .residentBytes = inertEnvironment_.residentByteSize,
            .state = inertEnvironment_.state,
        });
    }
    signal.diagnostics.push_back(rhi::GpuPressureDiagnostic{
        .kind = rhi::GpuPressureDiagnosticKind::EvictionRequest,
        .severity = rhi::GpuDiagnosticSeverity::Warning,
        .pressureLevel = normalizedBudget.pressureLevel,
        .owner = "RenderResidency",
        .handleKind = "ResidencySet",
        .message = "render residency pressure signal requested upper-layer eviction review",
        .bytes = metrics_.residentBytes,
    });
    return signal;
}

auto RenderResidencyManager::LastShutdownDestroyOrder() const noexcept
    -> const std::vector<RenderResidencyDestroyKind>& {
    return lastShutdownDestroyOrder_;
}

} // namespace duct::render_residency
