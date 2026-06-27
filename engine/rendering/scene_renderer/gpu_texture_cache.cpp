#include "gpu_texture_cache.h"

#include "engine/core/log/log.h"
#include "engine/rendering/gpu_bridge/gpu_resource_bridge.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/rhi/rhi_resource_desc.h"
#include "engine/rendering/rhi/rhi_types.h"
#include "engine/resource/resource_types/texture_resource.h"

#include <functional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace duct::scene_renderer {

namespace {

static const duct::log::Category kLogCat{"GpuTextureCache", duct::log::Level::Verbose};
constexpr std::size_t kResidentBudgetBytes = 256U * 1024U * 1024U;

[[nodiscard]] auto CalculateResidentBytes(const resource::TextureResource& texture) -> std::size_t {
    return texture.GetData().size();
}

auto WarnIfBudgetExceeded(std::size_t previousBytes, std::size_t residentBytes,
                          std::size_t residentCount) -> void {
    if (previousBytes <= kResidentBudgetBytes && residentBytes > kResidentBudgetBytes) {
        DUCT_LOG_WARN(kLogCat,
                      "Resident texture cache budget exceeded: bytes=%zu budget=%zu count=%zu",
                      residentBytes, kResidentBudgetBytes, residentCount);
    }
}

} // namespace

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

    auto entryResult = CreateEntry(handle, texture, "gpu_texture_cache");
    if (entryResult.IsErr()) {
        return Result<std::reference_wrapper<const GpuTextureEntry>>::Err(
            entryResult.GetError(), std::string(entryResult.GetMessage()));
    }

    const std::size_t entryBytes = CalculateResidentBytes(texture);
    const std::size_t previousBytes = residentBytes_;
    auto [emplacedIt, emplaced] = cache_.emplace(handle, std::move(entryResult).Unwrap());
    if (emplaced) {
        ++residentCount_;
        residentBytes_ += entryBytes;
        WarnIfBudgetExceeded(previousBytes, residentBytes_, residentCount_);
    }
    return Result<std::reference_wrapper<const GpuTextureEntry>>::Ok(std::cref(emplacedIt->second));
}

auto GpuTextureCache::CreateEntry(resource::ResourceHandle<resource::TextureResource> handle,
                                  const resource::TextureResource& texture,
                                  std::string_view debugName) -> Result<GpuTextureEntry> {
    rhi::Format rhiFormat = rhi::Format::Undefined;
    switch (texture.GetFormat()) {
    case resource::TextureFormat::R8G8B8A8_UNorm:
        rhiFormat = rhi::Format::R8G8B8A8_UNorm;
        break;
    case resource::TextureFormat::R8G8B8A8_SRGB:
        rhiFormat = rhi::Format::R8G8B8A8_SRGB;
        break;
    case resource::TextureFormat::R16G16B16A16_SFloat:
        rhiFormat = rhi::Format::R16G16B16A16_SFloat;
        break;
    case resource::TextureFormat::R16G16_SFloat:
        rhiFormat = rhi::Format::R16G16_SFloat;
        break;
    case resource::TextureFormat::Unknown:
        return Result<GpuTextureEntry>::Err(ErrorCode::InvalidData,
                                            "GpuTextureCache: unsupported TextureFormat::Unknown");
    }
    if (rhiFormat == rhi::Format::Undefined) {
        return Result<GpuTextureEntry>::Err(ErrorCode::InvalidData,
                                            "GpuTextureCache: unsupported texture format");
    }

    // Create GPU texture.
    rhi::TextureDesc texDesc;
    texDesc.width = texture.GetWidth();
    texDesc.height = texture.GetHeight();
    texDesc.format = rhiFormat;
    texDesc.usage = rhi::TextureUsage::Sampled | rhi::TextureUsage::TransferDst;
    const std::string debugNameStorage{debugName};
    texDesc.debugName = debugNameStorage.c_str();

    auto texResult = device_->CreateTexture(texDesc);
    if (texResult.IsErr()) {
        return Result<GpuTextureEntry>::Err(texResult.GetError(),
                                            std::string(texResult.GetMessage()));
    }
    auto texHandle = std::move(texResult).Unwrap();

    // Upload pixel data.
    gpu::TextureUploadRequest uploadReq;
    uploadReq.dst = texHandle;
    uploadReq.width = texture.GetWidth();
    uploadReq.height = texture.GetHeight();
    uploadReq.format = rhiFormat;
    uploadReq.data = texture.GetData();

    auto uploadResult = bridge_->UploadTexture2D(uploadReq);
    if (uploadResult.IsErr()) {
        device_->DestroyTexture(texHandle);
        return Result<GpuTextureEntry>::Err(uploadResult.GetError(),
                                            std::string(uploadResult.GetMessage()));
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
        return Result<GpuTextureEntry>::Err(samplerResult.GetError(),
                                            std::string(samplerResult.GetMessage()));
    }
    auto samplerHandle = std::move(samplerResult).Unwrap();

    // Emplace into cache.
    GpuTextureEntry entry;
    entry.texture = texHandle;
    entry.sampler = samplerHandle;
    entry.resourceHandle = handle;

    return Result<GpuTextureEntry>::Ok(std::move(entry));
}

auto GpuTextureCache::CreateExplicitTextureEntry(const resource::TextureResource& texture,
                                                 std::string_view debugName)
    -> Result<std::reference_wrapper<const GpuTextureEntry>> {
    if (debugName.empty()) {
        return Result<std::reference_wrapper<const GpuTextureEntry>>::Err(
            ErrorCode::InvalidData,
            "GpuTextureCache: explicit texture policy key must not be empty");
    }
    const std::string key{debugName};
    auto existing = explicitEntries_.find(key);
    if (existing != explicitEntries_.end()) {
        return Result<std::reference_wrapper<const GpuTextureEntry>>::Ok(
            std::cref(existing->second));
    }

    auto entryResult = CreateEntry({}, texture, debugName);
    if (entryResult.IsErr()) {
        return Result<std::reference_wrapper<const GpuTextureEntry>>::Err(
            entryResult.GetError(), std::string(entryResult.GetMessage()));
    }
    auto [emplacedIt, emplaced] = explicitEntries_.emplace(key, std::move(entryResult).Unwrap());
    (void)emplaced;
    return Result<std::reference_wrapper<const GpuTextureEntry>>::Ok(std::cref(emplacedIt->second));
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
    residentCount_ = 0;
    residentBytes_ = 0;

    for (auto& [key, entry] : explicitEntries_) {
        if (entry.texture.IsValid()) {
            device_->DestroyTexture(entry.texture);
        }
        if (entry.sampler.IsValid()) {
            device_->DestroySampler(entry.sampler);
        }
    }
    explicitEntries_.clear();
}

auto GpuTextureCache::GetEntryCount() const noexcept -> std::size_t {
    return residentCount_;
}

auto GpuTextureCache::GetResidentCount() const noexcept -> std::size_t {
    return residentCount_;
}

auto GpuTextureCache::GetResidentBytes() const noexcept -> std::size_t {
    return residentBytes_;
}

} // namespace duct::scene_renderer
