#include "gpu_texture_cache.h"

#include "engine/core/log/log.h"
#include "engine/rendering/gpu_bridge/gpu_resource_bridge.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/rhi/rhi_resource_desc.h"
#include "engine/rendering/rhi/rhi_types.h"
#include "engine/resource/resource_types/texture_resource.h"

#include <array>
#include <functional>
#include <string>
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

    // Map format.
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
    uploadReq.format = rhiFormat;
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

    const std::size_t entryBytes = CalculateResidentBytes(texture);
    const std::size_t previousBytes = residentBytes_;
    auto [emplacedIt, emplaced] = cache_.emplace(handle, std::move(entry));
    if (emplaced) {
        ++residentCount_;
        residentBytes_ += entryBytes;
        WarnIfBudgetExceeded(previousBytes, residentBytes_, residentCount_);
    }
    return Result<std::reference_wrapper<const GpuTextureEntry>>::Ok(std::cref(emplacedIt->second));
}

namespace {

[[nodiscard]] auto FallbackPixel(MaterialFallbackTexture kind) -> std::array<std::byte, 4> {
    switch (kind) {
    case MaterialFallbackTexture::Albedo:
        return {std::byte{255}, std::byte{255}, std::byte{255}, std::byte{255}};
    case MaterialFallbackTexture::Normal:
        return {std::byte{128}, std::byte{128}, std::byte{255}, std::byte{255}};
    case MaterialFallbackTexture::MetallicRoughness:
        // glTF-style packing: (R=Occlusion), G=Roughness, B=Metallic. Default to O=1, R=1, M=0.
        return {std::byte{255}, std::byte{255}, std::byte{0}, std::byte{255}};
    case MaterialFallbackTexture::Emissive:
        return {std::byte{0}, std::byte{0}, std::byte{0}, std::byte{255}};
    case MaterialFallbackTexture::Count:
        break;
    }
    return {std::byte{255}, std::byte{255}, std::byte{255}, std::byte{255}};
}

[[nodiscard]] auto FallbackDebugName(MaterialFallbackTexture kind) -> const char* {
    switch (kind) {
    case MaterialFallbackTexture::Albedo:
        return "gpu_texture_cache_fallback_albedo";
    case MaterialFallbackTexture::Normal:
        return "gpu_texture_cache_fallback_normal";
    case MaterialFallbackTexture::MetallicRoughness:
        return "gpu_texture_cache_fallback_metallic_roughness";
    case MaterialFallbackTexture::Emissive:
        return "gpu_texture_cache_fallback_emissive";
    case MaterialFallbackTexture::Count:
        break;
    }
    return "gpu_texture_cache_fallback";
}

[[nodiscard]] auto FallbackIndex(MaterialFallbackTexture kind) -> std::size_t {
    return static_cast<std::size_t>(kind);
}

[[nodiscard]] auto IsValidFallbackKind(MaterialFallbackTexture kind) -> bool {
    return FallbackIndex(kind) < FallbackIndex(MaterialFallbackTexture::Count);
}

} // namespace

auto GpuTextureCache::GetFallbackEntry() -> Result<std::reference_wrapper<const GpuTextureEntry>> {
    return GetFallbackEntry(MaterialFallbackTexture::Albedo);
}

auto GpuTextureCache::GetFallbackEntry(MaterialFallbackTexture kind)
    -> Result<std::reference_wrapper<const GpuTextureEntry>> {
    auto ensureResult = EnsureFallbackEntry(kind);
    if (ensureResult.IsErr()) {
        return Result<std::reference_wrapper<const GpuTextureEntry>>::Err(
            ensureResult.GetError(), std::string(ensureResult.GetMessage()));
    }
    return Result<std::reference_wrapper<const GpuTextureEntry>>::Ok(
        std::cref(fallbackEntries_[FallbackIndex(kind)]));
}

auto GpuTextureCache::EnsureFallbackEntry(MaterialFallbackTexture kind) -> Result<void> {
    if (!IsValidFallbackKind(kind)) {
        return Result<void>::Err(ErrorCode::InvalidData, "GpuTextureCache: invalid fallback kind");
    }

    const std::size_t index = FallbackIndex(kind);
    auto& fallbackCreated = fallbackCreated_[index];
    auto& fallbackEntry = fallbackEntries_[index];

    if (fallbackCreated) {
        return Result<void>::Ok();
    }

    const auto fallbackPixel = FallbackPixel(kind);
    std::vector<std::byte> pixel(fallbackPixel.begin(), fallbackPixel.end());

    resource::TextureResource fallbackTex(1, 1, resource::TextureFormat::R8G8B8A8_UNorm,
                                          std::move(pixel));

    // Create GPU texture.
    rhi::TextureDesc texDesc;
    texDesc.width = fallbackTex.GetWidth();
    texDesc.height = fallbackTex.GetHeight();
    texDesc.format = rhi::Format::R8G8B8A8_UNorm;
    texDesc.usage = rhi::TextureUsage::Sampled | rhi::TextureUsage::TransferDst;
    texDesc.debugName = FallbackDebugName(kind);

    auto texResult = device_->CreateTexture(texDesc);
    if (texResult.IsErr()) {
        return Result<void>::Err(texResult.GetError(), std::string(texResult.GetMessage()));
    }
    fallbackEntry.texture = std::move(texResult).Unwrap();

    // Upload.
    gpu::TextureUploadRequest uploadReq;
    uploadReq.dst = fallbackEntry.texture;
    uploadReq.width = fallbackTex.GetWidth();
    uploadReq.height = fallbackTex.GetHeight();
    uploadReq.format = rhi::Format::R8G8B8A8_UNorm;
    uploadReq.data = fallbackTex.GetData();

    auto uploadResult = bridge_->UploadTexture2D(uploadReq);
    if (uploadResult.IsErr()) {
        device_->DestroyTexture(fallbackEntry.texture);
        fallbackEntry.texture.Reset();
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
        device_->DestroyTexture(fallbackEntry.texture);
        fallbackEntry.texture.Reset();
        return Result<void>::Err(samplerResult.GetError(), std::string(samplerResult.GetMessage()));
    }
    fallbackEntry.sampler = std::move(samplerResult).Unwrap();
    fallbackCreated = true;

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
    residentCount_ = 0;
    residentBytes_ = 0;

    for (std::size_t i = 0; i < fallbackEntries_.size(); ++i) {
        auto& entry = fallbackEntries_[i];
        if (entry.texture.IsValid()) {
            device_->DestroyTexture(entry.texture);
        }
        if (entry.sampler.IsValid()) {
            device_->DestroySampler(entry.sampler);
        }
        entry = {};
        fallbackCreated_[i] = false;
    }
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
