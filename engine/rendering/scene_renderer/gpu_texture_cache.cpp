#include "gpu_texture_cache.h"

#include "engine/rendering/gpu_bridge/gpu_resource_bridge.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/rhi/rhi_resource_desc.h"
#include "engine/rendering/rhi/rhi_types.h"
#include "engine/resource/resource_types/texture_resource.h"

#include <string>
#include <utility>
#include <vector>

namespace duct::scene_renderer {

GpuTextureCache::GpuTextureCache(rhi::RHIDevice& device, gpu::GPUResourceBridge& bridge)
    : device_(&device), bridge_(&bridge) {}

GpuTextureCache::~GpuTextureCache() {
    DestroyAll();
}

auto GpuTextureCache::GetOrUpload(resource::ResourceHandle<resource::TextureResource> handle,
                                  const resource::TextureResource& texture)
    -> Result<std::reference_wrapper<const GpuTextureEntry>> {

    // Check cache.
    auto it = cache_.find(handle);
    if (it != cache_.end()) {
        return Result<std::reference_wrapper<const GpuTextureEntry>>::Ok(std::cref(it->second));
    }

    // Map format.
    rhi::Format rhiFormat = rhi::Format::Undefined;
    switch (texture.GetFormat()) {
    case resource::TextureFormat::R8G8B8A8_UNorm:
        rhiFormat = rhi::Format::R8G8B8A8_UNorm;
        break;
    case resource::TextureFormat::R8G8B8A8_SRGB:
        rhiFormat = rhi::Format::R8G8B8A8_SRGB;
        break;
    case resource::TextureFormat::Unknown:
        return Result<std::reference_wrapper<const GpuTextureEntry>>::Err(
            ErrorCode::InvalidData, "GpuTextureCache: unsupported TextureFormat::Unknown");
    }
    if (rhiFormat == rhi::Format::Undefined) {
        return Result<std::reference_wrapper<const GpuTextureEntry>>::Err(
            ErrorCode::InvalidData, "GpuTextureCache: unsupported texture format");
    }

    // Create GPU texture.
    rhi::TextureDesc texDesc;
    texDesc.width = texture.GetWidth();
    texDesc.height = texture.GetHeight();
    texDesc.format = rhiFormat;
    texDesc.usage = rhi::TextureUsage::Sampled | rhi::TextureUsage::TransferDst;
    texDesc.debugName = "gpu_texture_cache";

    auto texResult = device_->CreateTexture(texDesc);
    if (texResult.IsErr()) {
        return Result<std::reference_wrapper<const GpuTextureEntry>>::Err(
            texResult.GetError(), std::string(texResult.GetMessage()));
    }
    auto texHandle = std::move(texResult).Unwrap();

    // Upload pixel data.
    gpu::TextureUploadRequest uploadReq;
    uploadReq.dst = texHandle;
    uploadReq.width = texture.GetWidth();
    uploadReq.height = texture.GetHeight();
    uploadReq.data = texture.GetData();

    auto uploadResult = bridge_->UploadTexture2D(uploadReq);
    if (uploadResult.IsErr()) {
        device_->DestroyTexture(texHandle);
        return Result<std::reference_wrapper<const GpuTextureEntry>>::Err(
            uploadResult.GetError(), std::string(uploadResult.GetMessage()));
    }

    // Create default sampler.
    rhi::SamplerDesc samplerDesc;
    samplerDesc.minFilter = rhi::FilterMode::Linear;
    samplerDesc.magFilter = rhi::FilterMode::Linear;
    samplerDesc.mipFilter = rhi::FilterMode::Linear;
    samplerDesc.addressU = rhi::AddressMode::Repeat;
    samplerDesc.addressV = rhi::AddressMode::Repeat;
    samplerDesc.addressW = rhi::AddressMode::Repeat;
    samplerDesc.maxAnisotropy = 1.0f;

    auto samplerResult = device_->CreateSampler(samplerDesc);
    if (samplerResult.IsErr()) {
        device_->DestroyTexture(texHandle);
        return Result<std::reference_wrapper<const GpuTextureEntry>>::Err(
            samplerResult.GetError(), std::string(samplerResult.GetMessage()));
    }
    auto samplerHandle = std::move(samplerResult).Unwrap();

    // Emplace into cache.
    GpuTextureEntry entry;
    entry.texture = texHandle;
    entry.sampler = samplerHandle;
    entry.resourceHandle = handle;

    auto [emplacedIt, emplaced] = cache_.emplace(handle, std::move(entry));
    return Result<std::reference_wrapper<const GpuTextureEntry>>::Ok(std::cref(emplacedIt->second));
}

auto GpuTextureCache::GetFallbackEntry() -> Result<std::reference_wrapper<const GpuTextureEntry>> {
    auto ensureResult = EnsureFallbackEntry();
    if (ensureResult.IsErr()) {
        return Result<std::reference_wrapper<const GpuTextureEntry>>::Err(
            ensureResult.GetError(), std::string(ensureResult.GetMessage()));
    }
    return Result<std::reference_wrapper<const GpuTextureEntry>>::Ok(std::cref(fallbackEntry_));
}

auto GpuTextureCache::EnsureFallbackEntry() -> Result<void> {
    if (fallbackCreated_) {
        return Result<void>::Ok();
    }

    // Create a 1x1 RGBA8 white pixel texture.
    std::vector<std::byte> whitePixel(4);
    whitePixel[0] = static_cast<std::byte>(255);
    whitePixel[1] = static_cast<std::byte>(255);
    whitePixel[2] = static_cast<std::byte>(255);
    whitePixel[3] = static_cast<std::byte>(255);

    resource::TextureResource fallbackTex(1, 1, resource::TextureFormat::R8G8B8A8_UNorm,
                                          std::move(whitePixel));

    // Create GPU texture.
    rhi::TextureDesc texDesc;
    texDesc.width = fallbackTex.GetWidth();
    texDesc.height = fallbackTex.GetHeight();
    texDesc.format = rhi::Format::R8G8B8A8_UNorm;
    texDesc.usage = rhi::TextureUsage::Sampled | rhi::TextureUsage::TransferDst;
    texDesc.debugName = "gpu_texture_cache_fallback";

    auto texResult = device_->CreateTexture(texDesc);
    if (texResult.IsErr()) {
        return Result<void>::Err(texResult.GetError(), std::string(texResult.GetMessage()));
    }
    fallbackEntry_.texture = std::move(texResult).Unwrap();

    // Upload.
    gpu::TextureUploadRequest uploadReq;
    uploadReq.dst = fallbackEntry_.texture;
    uploadReq.width = fallbackTex.GetWidth();
    uploadReq.height = fallbackTex.GetHeight();
    uploadReq.data = fallbackTex.GetData();

    auto uploadResult = bridge_->UploadTexture2D(uploadReq);
    if (uploadResult.IsErr()) {
        device_->DestroyTexture(fallbackEntry_.texture);
        fallbackEntry_.texture.Reset();
        return Result<void>::Err(uploadResult.GetError(), std::string(uploadResult.GetMessage()));
    }

    // Create default sampler.
    rhi::SamplerDesc samplerDesc;
    samplerDesc.minFilter = rhi::FilterMode::Linear;
    samplerDesc.magFilter = rhi::FilterMode::Linear;
    samplerDesc.mipFilter = rhi::FilterMode::Linear;
    samplerDesc.addressU = rhi::AddressMode::Repeat;
    samplerDesc.addressV = rhi::AddressMode::Repeat;
    samplerDesc.addressW = rhi::AddressMode::Repeat;
    samplerDesc.maxAnisotropy = 1.0f;

    auto samplerResult = device_->CreateSampler(samplerDesc);
    if (samplerResult.IsErr()) {
        device_->DestroyTexture(fallbackEntry_.texture);
        fallbackEntry_.texture.Reset();
        return Result<void>::Err(samplerResult.GetError(), std::string(samplerResult.GetMessage()));
    }
    fallbackEntry_.sampler = std::move(samplerResult).Unwrap();
    fallbackCreated_ = true;

    return Result<void>::Ok();
}

void GpuTextureCache::DestroyAll() noexcept {
    if (!device_)
        return;

    // Destroy cached entries.
    for (auto& [handle, entry] : cache_) {
        if (entry.texture.IsValid()) {
            device_->DestroyTexture(entry.texture);
        }
        if (entry.sampler.IsValid()) {
            device_->DestroySampler(entry.sampler);
        }
    }
    cache_.clear();

    // Destroy fallback entry.
    if (fallbackCreated_) {
        if (fallbackEntry_.texture.IsValid()) {
            device_->DestroyTexture(fallbackEntry_.texture);
        }
        if (fallbackEntry_.sampler.IsValid()) {
            device_->DestroySampler(fallbackEntry_.sampler);
        }
        fallbackEntry_ = {};
        fallbackCreated_ = false;
    }
}

auto GpuTextureCache::GetEntryCount() const noexcept -> std::size_t {
    return cache_.size();
}

} // namespace duct::scene_renderer
