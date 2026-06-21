#pragma once

#include "engine/core/error/result.h"
#include "engine/rendering/rhi/rhi_handles.h"
#include "engine/rendering/rhi/rhi_types.h"

#include <cstdint>
#include <memory>
#include <span>

namespace duct::rhi {
class RHIDevice;
} // namespace duct::rhi

namespace duct::gpu {

// ---------------------------------------------------------------------------
// Upload request — describes a CPU → GPU buffer data transfer.
// ---------------------------------------------------------------------------

struct UploadRequest {
    rhi::BufferHandle dst;           // Target buffer (must be valid)
    std::uint64_t dstOffset = 0;     // Byte offset into the buffer
    std::span<const std::byte> data; // Source data to upload
};

// ---------------------------------------------------------------------------
// Texture upload request — describes a CPU → GPU texture data transfer.
// ---------------------------------------------------------------------------

struct TextureUploadRequest {
    rhi::TextureHandle dst;
    std::uint32_t mipLevel = 0;
    std::uint32_t arrayLayer = 0;
    std::uint32_t offsetX = 0;
    std::uint32_t offsetY = 0;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::uint32_t rowPitch = 0; // 0 = tightly packed; padded rowPitch rejected this batch
    rhi::Format format = rhi::Format::Undefined; // Source pixel format
    std::span<const std::byte> data;
};

// ---------------------------------------------------------------------------
// GPUResourceBridge — mediates CPU → GPU data uploads.
//
// v0 defines the upload boundary and validates requests. CPU-visible buffers
// are written directly; GPU-only buffers use a synchronous staging buffer copy.
// ---------------------------------------------------------------------------

class GPUResourceBridge {
  public:
    static auto Create(rhi::RHIDevice& device) -> Result<std::unique_ptr<GPUResourceBridge>>;

    ~GPUResourceBridge() = default;

    GPUResourceBridge(const GPUResourceBridge&) = delete;
    auto operator=(const GPUResourceBridge&) -> GPUResourceBridge& = delete;

    GPUResourceBridge(GPUResourceBridge&&) noexcept = default;
    auto operator=(GPUResourceBridge&&) noexcept -> GPUResourceBridge& = default;

    // Upload data to a buffer through the current synchronous RHI path.
    auto UploadBuffer(const UploadRequest& request) -> Result<void>;

    // Upload one tightly packed CPU pixel subresource to a texture.
    // v0: padded rows are explicit unsupported until bufferRowLength plumbing exists.
    auto UploadTexture2D(const TextureUploadRequest& request) -> Result<void>;

    // Frame lifecycle markers (no-op in v0, reserved for future
    // staging-ring and deferred-upload support).
    void BeginFrame();
    void EndFrame();

    explicit GPUResourceBridge(rhi::RHIDevice& device);

  private:
    rhi::RHIDevice* device_ = nullptr;
    std::uint64_t uploadedBytesThisFrame_ = 0;
    std::uint64_t uploadCountThisFrame_ = 0;
};

} // namespace duct::gpu
