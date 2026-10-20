#pragma once

#include "rhi_handles.h"
#include "rhi_resource_desc.h"

#include <algorithm>
#include <cstdint>
#include <limits>
#include <variant>

namespace duct::rhi {

[[nodiscard]] inline auto
ValidateTextureReadback(const TextureInfo& source, const BufferInfo& destination,
                        std::uint32_t rowPitch, std::uint64_t pitchAlignment)
    -> Result<std::uint32_t> {
    std::uint32_t texelBytes = 0;
    switch (source.format) {
    case Format::R8G8B8A8_UNorm:
    case Format::R8G8B8A8_SRGB:
    case Format::B8G8R8A8_UNorm:
    case Format::B8G8R8A8_SRGB:
    case Format::R16G16_SFloat:
        texelBytes = 4;
        break;
    case Format::R16G16B16A16_SFloat:
        texelBytes = 8;
        break;
    default:
        return Result<std::uint32_t>::Err(ErrorCode::InvalidData,
                                          "CopyTextureToBuffer: unsupported color format",
                                          ErrorSubsystem::Rendering);
    }
    if (source.dimension != TextureDimension::Texture2D || source.samples != 1 ||
        source.mipLevels != 1 || source.arrayLayers != 1 || source.width == 0 ||
        source.height == 0 || !HasAnyFlag(source.usage, TextureUsage::TransferSrc) ||
        !HasAnyFlag(destination.usage, BufferUsage::TransferDst) ||
        destination.memoryUsage != MemoryUsage::GpuToCpu || pitchAlignment == 0 ||
        rowPitch % pitchAlignment != 0 || rowPitch % texelBytes != 0 ||
        rowPitch < static_cast<std::uint64_t>(source.width) * texelBytes ||
        static_cast<std::uint64_t>(rowPitch) * source.height > destination.size) {
        return Result<std::uint32_t>::Err(
            ErrorCode::InvalidData,
            "CopyTextureToBuffer: invalid 2D source, readback buffer, usage, size or row pitch",
            ErrorSubsystem::Rendering);
    }
    return Result<std::uint32_t>::Ok(texelBytes);
}

// Shared preflight for the two frame-command backends. Returns the uncompressed texel size.
[[nodiscard]] inline auto
ValidateBufferTextureUpload(const BufferInfo& source, std::uint64_t offset, std::uint32_t rowPitch,
                            const TextureInfo& destination, const TextureCopyRegion& region,
                            std::uint64_t offsetAlignment, std::uint64_t pitchAlignment)
    -> Result<std::uint32_t> {
    const auto invalid = [](const char* message) {
        return Result<std::uint32_t>::Err(ErrorCode::InvalidData, message,
                                          ErrorSubsystem::Rendering);
    };
    std::uint32_t texelBytes = 0;
    switch (destination.format) {
    case Format::R8G8B8A8_UNorm:
    case Format::R8G8B8A8_SRGB:
    case Format::B8G8R8A8_UNorm:
    case Format::B8G8R8A8_SRGB:
    case Format::R16G16_SFloat:
        texelBytes = 4;
        break;
    case Format::R16G16B16A16_SFloat:
        texelBytes = 8;
        break;
    default:
        return invalid("CopyBufferToTexture: unsupported color format");
    }
    if (!HasAnyFlag(source.usage, BufferUsage::TransferSrc) ||
        !HasAnyFlag(destination.usage, TextureUsage::TransferDst) ||
        source.memoryUsage == MemoryUsage::GpuToCpu) {
        return invalid(
            "CopyBufferToTexture: invalid source memory or TransferSrc/TransferDst usage");
    }
    if (destination.dimension != TextureDimension::Texture2D || destination.samples != 1 ||
        region.sourceSubresource.mipLevel != 0 || region.sourceSubresource.arrayLayer != 0 ||
        region.sourceOffsetX != 0 || region.sourceOffsetY != 0 || region.sourceOffsetZ != 0 ||
        region.destinationOffsetZ != 0 || region.depth != 1 || region.width == 0 ||
        region.height == 0 || region.destinationSubresource.mipLevel >= destination.mipLevels ||
        region.destinationSubresource.arrayLayer >= destination.arrayLayers) {
        return invalid(
            "CopyBufferToTexture: invalid 2D destination region or nonzero source fields");
    }
    const auto mip = region.destinationSubresource.mipLevel;
    const auto width = std::max(1U, destination.width >> mip);
    const auto height = std::max(1U, destination.height >> mip);
    if (region.destinationOffsetX > width || region.width > width - region.destinationOffsetX ||
        region.destinationOffsetY > height || region.height > height - region.destinationOffsetY) {
        return invalid("CopyBufferToTexture: destination region exceeds texture bounds");
    }
    const auto rowBytes = static_cast<std::uint64_t>(region.width) * texelBytes;
    if (offsetAlignment == 0 || pitchAlignment == 0 || offset % offsetAlignment != 0 ||
        offset % texelBytes != 0 || rowPitch % pitchAlignment != 0 || rowPitch % texelBytes != 0 ||
        rowPitch < rowBytes ||
        rowPitch > static_cast<std::uint32_t>(std::numeric_limits<std::int32_t>::max())) {
        return invalid("CopyBufferToTexture: source offset or row pitch is misaligned or invalid");
    }
    const auto bytes = static_cast<std::uint64_t>(rowPitch) * (region.height - 1) + rowBytes;
    if (offset > source.size || bytes > source.size - offset) {
        return invalid("CopyBufferToTexture: source range exceeds buffer size");
    }
    return Result<std::uint32_t>::Ok(texelBytes);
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
};

} // namespace duct::rhi
