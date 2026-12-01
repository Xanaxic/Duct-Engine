#pragma once

#include "rhi_handles.h"
#include "rhi_resource_desc.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <limits>
#include <variant>

namespace duct::rhi {

// Tests the queue's image-transfer granularity on an otherwise legal upload. Compressed
// formats express the queue granularity in blocks, but copy regions still use texels.
[[nodiscard]] inline auto
FitsImageTransferGranularity(const TextureInfo& texture, const TextureCopyRegion& region,
                             const std::array<std::uint32_t, 3>& granularity) noexcept -> bool {
    const auto mip = region.destinationSubresource.mipLevel;
    if (mip >= texture.mipLevels || mip >= std::numeric_limits<std::uint32_t>::digits)
        return false;
    const std::array extent{std::max(1U, texture.width >> mip), std::max(1U, texture.height >> mip),
                            std::max(1U, texture.depth >> mip)};
    const std::array offsets{region.destinationOffsetX, region.destinationOffsetY,
                             region.destinationOffsetZ};
    const std::array sizes{region.width, region.height, region.depth};
    if (granularity == std::array<std::uint32_t, 3>{})
        return offsets == std::array<std::uint32_t, 3>{} && sizes == extent;

    const auto block = FormatBlockLayout(texture.format);
    const std::array<std::uint64_t, 3> blockExtent{block.blockWidth, block.blockHeight, 1U};
    for (std::size_t axis = 0; axis < extent.size(); ++axis) {
        const auto step = granularity[axis] * blockExtent[axis];
        const auto end = static_cast<std::uint64_t>(offsets[axis]) + sizes[axis];
        if (step == 0 || sizes[axis] == 0 || end > extent[axis] || offsets[axis] % step != 0 ||
            (sizes[axis] % step != 0 && end != extent[axis]))
            return false;
    }
    return true;
}

[[nodiscard]] inline auto ValidateBufferRegionCopy(BufferHandle src, const BufferInfo& source,
                                                   std::uint64_t srcOffset, BufferHandle dst,
                                                   const BufferInfo& destination,
                                                   std::uint64_t dstOffset, std::uint64_t size)
    -> Result<void> {
    if (!HasAnyFlag(source.usage, BufferUsage::TransferSrc) ||
        !HasAnyFlag(destination.usage, BufferUsage::TransferDst) || size == 0 ||
        srcOffset % 4 != 0 || dstOffset % 4 != 0 || size % 4 != 0 || srcOffset > source.size ||
        size > source.size - srcOffset || dstOffset > destination.size ||
        size > destination.size - dstOffset || source.memoryUsage == MemoryUsage::GpuToCpu ||
        destination.memoryUsage == MemoryUsage::CpuToGpu ||
        (src == dst && srcOffset < dstOffset + size && dstOffset < srcOffset + size)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "CopyBufferRegion: invalid usage, memory, alignment or range",
                                 ErrorSubsystem::Rendering);
    }
    return Result<void>::Ok();
}

[[nodiscard]] inline auto
ValidateTextureReadback(const TextureInfo& source, const BufferInfo& destination,
                        std::uint32_t rowPitch, std::uint64_t pitchAlignment)
    -> Result<std::uint32_t> {
    const auto block = FormatBlockLayout(source.format);
    const auto texelBytes = block.bytesPerBlock;
    if (texelBytes == 0 || (IsDepthFormat(source.format) && source.format != Format::D32_SFloat)) {
        return Result<std::uint32_t>::Err(
            ErrorCode::InvalidData,
            "Texture readback requires a supported color format or D32_SFloat",
            ErrorSubsystem::Rendering);
    }

    if (source.dimension != TextureDimension::Texture2D || source.samples != 1 ||
        source.mipLevels != 1 || source.arrayLayers != 1 || source.width == 0 ||
        source.height == 0 || !HasAnyFlag(source.usage, TextureUsage::TransferSrc) ||
        !HasAnyFlag(destination.usage, BufferUsage::TransferDst) ||
        destination.memoryUsage != MemoryUsage::GpuToCpu || pitchAlignment == 0 ||
        rowPitch % pitchAlignment != 0 || rowPitch % texelBytes != 0 ||
        rowPitch < block.RowBytes(source.width) ||
        static_cast<std::uint64_t>(rowPitch) * block.Rows(source.height) > destination.size) {
        return Result<std::uint32_t>::Err(
            ErrorCode::InvalidData,
            "CopyTextureToBuffer: invalid 2D source, readback buffer, usage, size or row pitch",
            ErrorSubsystem::Rendering);
    }
    return Result<std::uint32_t>::Ok(texelBytes);
}

// Shared frame-command preflight. Returns bytes per storage block (one texel when uncompressed).
[[nodiscard]] inline auto
ValidateBufferTextureUpload(const BufferInfo& source, std::uint64_t offset, std::uint32_t rowPitch,
                            const TextureInfo& destination, const TextureCopyRegion& region,
                            std::uint64_t offsetAlignment, std::uint64_t pitchAlignment)
    -> Result<std::uint32_t> {
    const auto invalid = [](const char* message) {
        return Result<std::uint32_t>::Err(ErrorCode::InvalidData, message,
                                          ErrorSubsystem::Rendering);
    };
    const auto block = FormatBlockLayout(destination.format);
    const auto texelBytes = block.bytesPerBlock;
    const bool volume = destination.dimension == TextureDimension::Texture3D;
    if (texelBytes == 0 || IsDepthFormat(destination.format)) {
        return Result<std::uint32_t>::Err(ErrorCode::InvalidData,
                                          "Texture copy requires a supported color format",
                                          ErrorSubsystem::Rendering);
    }

    if (!HasAnyFlag(source.usage, BufferUsage::TransferSrc) ||
        !HasAnyFlag(destination.usage, TextureUsage::TransferDst) ||
        source.memoryUsage == MemoryUsage::GpuToCpu) {
        return invalid(
            "CopyBufferToTexture: invalid source memory or TransferSrc/TransferDst usage");
    }
    if ((!volume && destination.dimension != TextureDimension::Texture2D &&
         destination.dimension != TextureDimension::TextureCube) ||
        destination.samples != 1 || region.sourceSubresource.mipLevel != 0 ||
        region.sourceSubresource.arrayLayer != 0 || region.sourceOffsetX != 0 ||
        region.sourceOffsetY != 0 || region.sourceOffsetZ != 0 ||
        (!volume &&
         (region.destinationOffsetZ != 0 || region.depth != 1 || region.slicePitch != 0)) ||
        (volume && (block.compressed || region.destinationSubresource.arrayLayer != 0)) ||
        region.depth == 0 || region.width == 0 || region.height == 0 ||
        region.destinationSubresource.mipLevel >= destination.mipLevels ||
        region.destinationSubresource.arrayLayer >= destination.arrayLayers) {
        return invalid("CopyBufferToTexture: invalid destination region or nonzero source fields");
    }
    const auto mip = region.destinationSubresource.mipLevel;
    const auto width = std::max(1U, destination.width >> mip);
    const auto height = std::max(1U, destination.height >> mip);
    const auto depth = std::max(1U, destination.depth >> mip);
    if (region.destinationOffsetX > width || region.width > width - region.destinationOffsetX ||
        region.destinationOffsetY > height || region.height > height - region.destinationOffsetY ||
        region.destinationOffsetZ > depth || region.depth > depth - region.destinationOffsetZ) {
        return invalid("CopyBufferToTexture: destination region exceeds texture bounds");
    }
    if (!block.IsRegionAligned(region.destinationOffsetX, region.destinationOffsetY, region.width,
                               region.height, width, height)) {
        return invalid("CopyBufferToTexture: region is not block aligned or at the mip edge");
    }
    const auto rowBytes = block.RowBytes(region.width);
    if (offsetAlignment == 0 || pitchAlignment == 0 || offset % offsetAlignment != 0 ||
        offset % texelBytes != 0 || rowPitch % pitchAlignment != 0 || rowPitch % texelBytes != 0 ||
        rowPitch < rowBytes ||
        rowPitch > static_cast<std::uint32_t>(std::numeric_limits<std::int32_t>::max())) {
        return invalid("CopyBufferToTexture: source offset or row pitch is misaligned or invalid");
    }
    const auto tail =
        static_cast<std::uint64_t>(rowPitch) * (block.Rows(region.height) - 1) + rowBytes;
    const auto tightSlice = static_cast<std::uint64_t>(rowPitch) * block.Rows(region.height);
    const auto slice = region.slicePitch != 0 ? region.slicePitch : tightSlice;
    if (slice < tightSlice || slice % rowPitch != 0 ||
        slice / rowPitch > (std::numeric_limits<std::uint32_t>::max)()) {
        return invalid("CopyBufferToTexture: invalid slice pitch");
    }
    if (offset > source.size || tail > source.size - offset ||
        region.depth - 1 > (source.size - offset - tail) / slice) {
        return invalid("CopyBufferToTexture: source range exceeds buffer size");
    }
    return Result<std::uint32_t>::Ok(texelBytes);
}

// Blocking upload describes pitches in texels/rows; normalize to the recorded volume contract.
[[nodiscard]] inline auto
ValidateVolumeUpload(const BufferInfo& source, const TextureInfo& destination,
                     const BufferTextureCopyRegion& region, std::uint64_t offsetAlignment,
                     std::uint64_t pitchAlignment) -> Result<std::uint32_t> {
    const auto block = FormatBlockLayout(destination.format);
    const auto pitch =
        block.RowBytes(region.bufferRowLength ? region.bufferRowLength : region.width);
    if (pitch > (std::numeric_limits<std::uint32_t>::max)()) {
        return Result<std::uint32_t>::Err(ErrorCode::InvalidData,
                                          "CopyBufferToTexture: row pitch is out of range",
                                          ErrorSubsystem::Rendering);
    }
    return ValidateBufferTextureUpload(source, region.bufferOffset,
                                       static_cast<std::uint32_t>(pitch), destination,
                                       {.destinationSubresource = region.subresource,
                                        .destinationOffsetX = region.offsetX,
                                        .destinationOffsetY = region.offsetY,
                                        .destinationOffsetZ = region.offsetZ,
                                        .width = region.width,
                                        .height = region.height,
                                        .depth = region.depth,
                                        .slicePitch = pitch * region.bufferImageHeight},
                                       offsetAlignment, pitchAlignment);
}

struct BlockingBufferCopy {
    BufferHandle src;
    BufferHandle dst;
    std::uint64_t srcOffset = 0;
    std::uint64_t dstOffset = 0;
    std::uint64_t size = 0;
};

struct BlockingBufferToTextureCopy {
    BufferHandle src;
    TextureHandle dst;
    BufferTextureCopyRegion region;
};

using BlockingCopyCommand = std::variant<BlockingBufferCopy, BlockingBufferToTextureCopy>;

struct BlockingCopyBatchCompletion {
    std::uint64_t copyOperationCount = 0;
    std::uint64_t blockingWaitNanoseconds = 0;
};

} // namespace duct::rhi
