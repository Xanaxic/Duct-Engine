#pragma once

#include "engine/rendering/rhi/rhi_handles.h"
#include "engine/core/error/result.h"

#include <cstdint>
#include <memory>
#include <span>

namespace duct {

namespace rhi {
class RHIDevice;
} // namespace rhi

namespace gpu {

// ---------------------------------------------------------------------------
// Upload request — describes a CPU → GPU buffer data transfer.
// ---------------------------------------------------------------------------

struct UploadRequest {
    rhi::BufferHandle dst;          // Target buffer (must be valid)
    std::uint64_t dstOffset = 0;    // Byte offset into the buffer
    std::span<const std::byte> data; // Source data to upload
};

// ---------------------------------------------------------------------------
// GPUResourceBridge — mediates CPU → GPU data uploads.
//
// v0 defines the upload boundary and validates requests. Actual buffer upload
// is intentionally blocked until RHI exposes map/copy operations; callers must
// not bypass this bridge by reaching into the Vulkan backend.
// ---------------------------------------------------------------------------

class GPUResourceBridge {
public:
    static auto Create(rhi::RHIDevice& device) -> Result<std::unique_ptr<GPUResourceBridge>>;

    ~GPUResourceBridge();

    GPUResourceBridge(const GPUResourceBridge&) = delete;
    auto operator=(const GPUResourceBridge&) -> GPUResourceBridge& = delete;

    GPUResourceBridge(GPUResourceBridge&&) noexcept = default;
    auto operator=(GPUResourceBridge&&) noexcept -> GPUResourceBridge& = default;

    // Upload data to a buffer. Returns an error until RHI map/copy support lands.
    auto UploadBuffer(const UploadRequest& request) -> Result<void>;

    // Frame lifecycle markers (no-op in v0, reserved for future
    // staging-ring and deferred-upload support).
    void BeginFrame();
    void EndFrame();

private:
    explicit GPUResourceBridge(rhi::RHIDevice& device);

    rhi::RHIDevice* device_ = nullptr;
    std::uint64_t uploadedBytesThisFrame_ = 0;
    std::uint64_t uploadCountThisFrame_ = 0;
};

} // namespace gpu
} // namespace duct
