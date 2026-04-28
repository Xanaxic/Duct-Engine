#include "gpu_resource_bridge.h"

#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/rhi/rhi_resource_desc.h"
#include "engine/core/log/log.h"

#include <cstdint>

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

GPUResourceBridge::GPUResourceBridge(rhi::RHIDevice& device)
    : device_(&device) {}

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

    // --- Query buffer info ---
    auto infoResult = device_->GetBufferInfo(request.dst);
    if (infoResult.IsErr()) {
        return Result<void>::Err(infoResult.GetError(),
                                 "UploadBuffer: invalid or stale buffer handle");
    }
    auto info = infoResult.Unwrap();

    // --- Range check ---
    if (request.dstOffset + request.data.size() > info.size) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "UploadBuffer: upload exceeds buffer size");
    }

    // --- Dispatch by memory type ---
    if (info.memoryUsage == rhi::MemoryUsage::CpuToGpu) {
        // Direct write for CPU-visible buffers.
        auto writeResult = device_->WriteBuffer(request.dst, request.dstOffset, request.data);
        if (writeResult.IsOk()) {
            uploadCountThisFrame_++;
            uploadedBytesThisFrame_ += request.data.size();
        }
        return writeResult;
    }

    if (info.memoryUsage == rhi::MemoryUsage::GpuOnly) {
        // Staging upload: create CPU-visible staging buffer, write, copy to GPU-only.
        rhi::BufferDesc stagingDesc;
        stagingDesc.size = request.data.size();
        stagingDesc.usage = rhi::BufferUsage::TransferSrc;
        stagingDesc.memoryUsage = rhi::MemoryUsage::CpuToGpu;
        stagingDesc.debugName = "bridge_staging";

        auto stagingResult = device_->CreateBuffer(stagingDesc);
        if (stagingResult.IsErr()) {
            return Result<void>::Err(stagingResult.GetError(),
                                     "UploadBuffer: failed to create staging buffer");
        }
        auto stagingHandle = stagingResult.Unwrap();

        // Write data to staging.
        auto writeResult = device_->WriteBuffer(stagingHandle, 0, request.data);
        if (writeResult.IsErr()) {
            device_->DestroyBuffer(stagingHandle);
            return Result<void>::Err(writeResult.GetError(),
                                     "UploadBuffer: failed to write staging buffer");
        }

        // Copy staging → GPU-only buffer.
        auto copyResult = device_->CopyBuffer(stagingHandle, request.dst,
                                              0, request.dstOffset,
                                              request.data.size());
        device_->DestroyBuffer(stagingHandle);
        if (copyResult.IsOk()) {
            uploadCountThisFrame_++;
            uploadedBytesThisFrame_ += request.data.size();
        }
        return copyResult;
    }

    return Result<void>::Err(ErrorCode::InvalidData,
                             "UploadBuffer: unsupported memory usage for upload");
}

// ---------------------------------------------------------------------------
// Frame lifecycle
// ---------------------------------------------------------------------------

void GPUResourceBridge::BeginFrame() {
    DUCT_LOG_DEBUG(duct::log::Category{"GPUBridge"},
                   "BeginFrame (prev uploads: %llu bytes in %llu ops)",
                   static_cast<unsigned long long>(uploadedBytesThisFrame_),
                   static_cast<unsigned long long>(uploadCountThisFrame_));
    uploadedBytesThisFrame_ = 0;
    uploadCountThisFrame_ = 0;
}

void GPUResourceBridge::EndFrame() {
    DUCT_LOG_DEBUG(duct::log::Category{"GPUBridge"},
                   "EndFrame: %llu bytes in %llu uploads",
                   static_cast<unsigned long long>(uploadedBytesThisFrame_),
                   static_cast<unsigned long long>(uploadCountThisFrame_));
}

} // namespace gpu
} // namespace duct
