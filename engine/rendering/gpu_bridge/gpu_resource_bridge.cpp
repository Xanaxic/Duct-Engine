#include "gpu_resource_bridge.h"

#include "engine/core/log/log.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/rhi/rhi_resource_desc.h"

#include <cstdint>
#include <limits>
#include <string>

namespace {

[[nodiscard]] auto BytesPerPixelForUpload(duct::rhi::Format format) -> duct::Result<std::uint32_t> {
    switch (format) {
    case duct::rhi::Format::B8G8R8A8_UNorm:
    case duct::rhi::Format::R8G8B8A8_UNorm:
    case duct::rhi::Format::B8G8R8A8_SRGB:
    case duct::rhi::Format::R8G8B8A8_SRGB:
    case duct::rhi::Format::R16G16_SFloat:
        return duct::Result<std::uint32_t>::Ok(4);
    case duct::rhi::Format::R16G16B16A16_SFloat:
        return duct::Result<std::uint32_t>::Ok(8);
    case duct::rhi::Format::Undefined:
    case duct::rhi::Format::D32_SFloat:
    case duct::rhi::Format::D16_UNorm:
        break;
    }
    return duct::Result<std::uint32_t>::Err(duct::ErrorCode::InvalidData,
                                            "UploadTexture2D: unsupported format for upload");
}

} // namespace

namespace duct::gpu {

// ---------------------------------------------------------------------------
// Factory
// ---------------------------------------------------------------------------

auto GPUResourceBridge::Create(rhi::RHIDevice& device)
    -> Result<std::unique_ptr<GPUResourceBridge>> {
    return Result<std::unique_ptr<GPUResourceBridge>>::Ok(
        std::make_unique<GPUResourceBridge>(device));
}

// ---------------------------------------------------------------------------
// Construction
// ---------------------------------------------------------------------------

GPUResourceBridge::GPUResourceBridge(rhi::RHIDevice& device) : device_(&device) {}

// ---------------------------------------------------------------------------
// Upload
// ---------------------------------------------------------------------------

auto GPUResourceBridge::UploadBuffer(const UploadRequest& request) -> Result<void> {
    // --- Null device guard ---
    if (!device_) {
        return Result<void>::Err(ErrorCode::Unknown, "GPUResourceBridge: device is null");
    }

    // --- Handle validity ---
    if (!request.dst.IsValid()) {
        return Result<void>::Err(ErrorCode::InvalidData, "UploadBuffer: invalid buffer handle");
    }

    // --- Empty data ---
    if (request.data.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData, "UploadBuffer: empty data span");
    }

    // --- Offset + size overflow ---
    if (request.dstOffset + request.data.size() < request.dstOffset) {
        return Result<void>::Err(ErrorCode::InvalidData, "UploadBuffer: offset + size overflow");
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
        rhi::BufferDesc stagingDesc{};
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
        auto copyResult = device_->CopyBuffer(stagingHandle, request.dst, 0, request.dstOffset,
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
// UploadTexture2D
// ---------------------------------------------------------------------------

auto GPUResourceBridge::UploadTexture2D(const TextureUploadRequest& request) -> Result<void> {
    if (!device_) {
        return Result<void>::Err(ErrorCode::Unknown, "GPUResourceBridge: device is null");
    }

    // --- Handle validity ---
    if (!request.dst.IsValid()) {
        return Result<void>::Err(ErrorCode::InvalidData, "UploadTexture2D: invalid texture handle");
    }

    // --- Empty data ---
    if (request.data.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData, "UploadTexture2D: empty data span");
    }

    // --- Width/height ---
    if (request.width == 0 || request.height == 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "UploadTexture2D: width and height must be > 0");
    }

    // --- Row pitch validation (format-derived, tightly packed only this batch) ---
    if (request.format == rhi::Format::Undefined) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "UploadTexture2D: format must not be Undefined");
    }
    auto bppResult = BytesPerPixelForUpload(request.format);
    if (bppResult.IsErr()) {
        return Result<void>::Err(bppResult.GetError(), std::string(bppResult.GetMessage()));
    }
    const std::uint32_t bytesPerPixel = bppResult.Unwrap();
    if (request.width > std::numeric_limits<std::uint32_t>::max() / bytesPerPixel) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "UploadTexture2D: width * bytesPerPixel overflows rowPitch");
    }
    const std::uint32_t expectedRowPitch = request.width * bytesPerPixel;
    if (request.rowPitch != 0 && request.rowPitch != expectedRowPitch) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "UploadTexture2D: padded rowPitch not supported this batch (got " +
                                     std::to_string(request.rowPitch) + ", expected 0 or " +
                                     std::to_string(expectedRowPitch) +
                                     "); bufferRowLength plumbing is future-line");
    }
    const std::uint32_t rowPitch = expectedRowPitch;

    // --- Data size check ---
    const std::uint64_t expectedSize = static_cast<std::uint64_t>(rowPitch) * request.height;
    if (request.data.size() < expectedSize) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "UploadTexture2D: data too small for specified dimensions");
    }

    // --- Create CPU-visible staging buffer ---
    rhi::BufferDesc stagingDesc{};
    stagingDesc.size = expectedSize;
    stagingDesc.usage = rhi::BufferUsage::TransferSrc;
    stagingDesc.memoryUsage = rhi::MemoryUsage::CpuToGpu;
    stagingDesc.debugName = "TextureUploadStaging";

    auto stagingResult = device_->CreateBuffer(stagingDesc);
    if (stagingResult.IsErr()) {
        return Result<void>::Err(stagingResult.GetError(),
                                 "UploadTexture2D: failed to create staging buffer: " +
                                     std::string(stagingResult.GetMessage()));
    }
    auto stagingHandle = std::move(stagingResult).Unwrap();

    // --- Write data to staging buffer ---
    auto writeResult = device_->WriteBuffer(stagingHandle, 0, request.data.first(expectedSize));
    if (writeResult.IsErr()) {
        device_->DestroyBuffer(stagingHandle);
        return Result<void>::Err(writeResult.GetError(),
                                 "UploadTexture2D: failed to write staging buffer: " +
                                     std::string(writeResult.GetMessage()));
    }

    // --- Copy staging buffer to texture ---
    rhi::BufferTextureCopyRegion region{};
    region.bufferOffset = 0;
    region.subresource.mipLevel = request.mipLevel;
    region.subresource.arrayLayer = request.arrayLayer;
    region.offsetX = request.offsetX;
    region.offsetY = request.offsetY;
    region.offsetZ = 0;
    region.width = request.width;
    region.height = request.height;
    region.depth = 1;

    auto copyResult = device_->CopyBufferToTexture(stagingHandle, request.dst, region);
    device_->DestroyBuffer(stagingHandle);

    if (copyResult.IsErr()) {
        return Result<void>::Err(copyResult.GetError(),
                                 "UploadTexture2D: " + std::string(copyResult.GetMessage()));
    }

    uploadedBytesThisFrame_ += expectedSize;
    ++uploadCountThisFrame_;

    return Result<void>::Ok();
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
    DUCT_LOG_DEBUG(duct::log::Category{"GPUBridge"}, "EndFrame: %llu bytes in %llu uploads",
                   static_cast<unsigned long long>(uploadedBytesThisFrame_),
                   static_cast<unsigned long long>(uploadCountThisFrame_));
}

} // namespace duct::gpu
