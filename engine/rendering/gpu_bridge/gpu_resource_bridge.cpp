#include "gpu_resource_bridge.h"

#include "engine/rendering/rhi/rhi_device.h"
#include "engine/core/log/log.h"

namespace duct {
namespace gpu {

// ---------------------------------------------------------------------------
// Factory
// ---------------------------------------------------------------------------

auto GPUResourceBridge::Create(rhi::RHIDevice& device)
    -> Result<std::unique_ptr<GPUResourceBridge>> {
    return Result<std::unique_ptr<GPUResourceBridge>>::Ok(
        std::unique_ptr<GPUResourceBridge>(new GPUResourceBridge(device)));
}

// ---------------------------------------------------------------------------
// Construction / destruction
// ---------------------------------------------------------------------------

GPUResourceBridge::GPUResourceBridge(rhi::RHIDevice& device) : device_(&device) {}

GPUResourceBridge::~GPUResourceBridge() = default;

// ---------------------------------------------------------------------------
// Upload
// ---------------------------------------------------------------------------

auto GPUResourceBridge::UploadBuffer(const UploadRequest& request) -> Result<void> {
    // --- Null device guard ---
    if (!device_) {
        return Result<void>::Err(ErrorCode::Unknown,
                                 "GPUResourceBridge: device is null");
    }

    // --- Handle validity ---
    if (!request.dst.IsValid()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "UploadBuffer: invalid buffer handle");
    }

    // --- Empty data ---
    if (request.data.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "UploadBuffer: empty data span");
    }

    // --- Offset + size overflow ---
    if (request.dstOffset + request.data.size() < request.dstOffset) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "UploadBuffer: offset + size overflow");
    }

    DUCT_LOG_DEBUG(duct::log::Category{"GPUBridge"},
                   "UploadBuffer: %zu bytes at offset %llu",
                   request.data.size(),
                   static_cast<unsigned long long>(request.dstOffset));

    // The bridge cannot truthfully upload until RHIDevice exposes map/copy
    // primitives. Returning Err keeps callers from treating validation as a
    // completed GPU transfer.
    return Result<void>::Err(ErrorCode::Unknown,
                             "UploadBuffer: RHI buffer upload is not implemented yet");
}

// ---------------------------------------------------------------------------
// Frame lifecycle (no-op in v0)
// ---------------------------------------------------------------------------

void GPUResourceBridge::BeginFrame() {
    DUCT_LOG_DEBUG(duct::log::Category{"GPUBridge"}, "BeginFrame");
}

void GPUResourceBridge::EndFrame() {
    DUCT_LOG_DEBUG(duct::log::Category{"GPUBridge"}, "EndFrame");
}

} // namespace gpu
} // namespace duct