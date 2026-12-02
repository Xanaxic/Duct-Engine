#pragma once

#include "engine/rendering/d3d12/d3d12_device.h"

#include <directx/d3d12.h>

#include <algorithm>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace duct::rhi::d3d12::device_detail {

[[nodiscard]] inline auto CopyBytesPerBlock(Format format) -> Result<std::uint32_t> {
    const auto block = FormatBlockLayout(format);
    if (block.bytesPerBlock != 0 && !IsDepthFormat(format)) {
        return Result<std::uint32_t>::Ok(block.bytesPerBlock);
    }
    return Result<std::uint32_t>::Err(ErrorCode::InvalidData,
                                      "Texture copy requires a supported color format",
                                      duct::ErrorSubsystem::Rendering);
}

[[nodiscard]] inline auto MipExtent(std::uint32_t baseExtent, std::uint32_t mipLevel) noexcept
    -> std::uint32_t {
    return std::max(1u, baseExtent >> mipLevel);
}

[[nodiscard]] inline auto ValidateTextureCopyRegion(const TextureDesc& texture,
                                                    const BufferTextureCopyRegion& region,
                                                    const char* operation, bool readback = false)
    -> Result<std::uint32_t> {
    auto regionValidation = Validate(region);
    if (regionValidation.IsErr()) {
        return duct::PropagateError(std::move(regionValidation).TakeError(),
                                    std::string(operation));
    }
    if (texture.dimension == TextureDimension::Texture3D || region.depth != 1 ||
        region.offsetZ != 0) {
        return Result<std::uint32_t>::Err(ErrorCode::InvalidData,
                                          std::string(operation) + ": requires a 2D copy region",
                                          ErrorSubsystem::Rendering);
    }
    if (region.bufferOffset % D3D12_TEXTURE_DATA_PLACEMENT_ALIGNMENT != 0) {
        return Result<std::uint32_t>::Err(ErrorCode::InvalidData,
                                          std::string(operation) +
                                              ": bufferOffset must be 512-byte aligned for D3D12",
                                          duct::ErrorSubsystem::Rendering);
    }
    if (region.bufferImageHeight != 0 && region.bufferImageHeight != region.height) {
        return Result<std::uint32_t>::Err(
            ErrorCode::InvalidData,
            std::string(operation) +
                ": padded buffer image height is unsupported for 2D D3D12 copies; "
                "bufferImageHeight must be 0 or == height",
            duct::ErrorSubsystem::Rendering);
    }
    if (region.subresource.mipLevel >= texture.mipLevels) {
        return Result<std::uint32_t>::Err(
            ErrorCode::InvalidData, std::string(operation) + ": mipLevel exceeds texture mipLevels",
            duct::ErrorSubsystem::Rendering);
    }
    if (region.subresource.arrayLayer >= texture.arrayLayers) {
        return Result<std::uint32_t>::Err(ErrorCode::InvalidData,
                                          std::string(operation) +
                                              ": arrayLayer exceeds texture arrayLayers",
                                          duct::ErrorSubsystem::Rendering);
    }
    const std::uint32_t mipWidth = MipExtent(texture.width, region.subresource.mipLevel);
    const std::uint32_t mipHeight = MipExtent(texture.height, region.subresource.mipLevel);
    if (region.offsetX >= mipWidth || region.width > mipWidth - region.offsetX) {
        return Result<std::uint32_t>::Err(ErrorCode::InvalidData,
                                          std::string(operation) +
                                              ": region width exceeds texture bounds",
                                          duct::ErrorSubsystem::Rendering);
    }
    if (region.offsetY >= mipHeight || region.height > mipHeight - region.offsetY) {
        return Result<std::uint32_t>::Err(ErrorCode::InvalidData,
                                          std::string(operation) +
                                              ": region height exceeds texture bounds",
                                          duct::ErrorSubsystem::Rendering);
    }
    const auto block = FormatBlockLayout(texture.format);
    // D3D12 checks logical image height above; its native footprint rounds tail mips to blocks
    // rather than accepting a caller-provided image stride as Vulkan does.
    if (!block.IsRegionAligned(region.offsetX, region.offsetY, region.width, region.height,
                               mipWidth, mipHeight) ||
        !block.IsBufferLayoutAligned(region.bufferRowLength, 0, region.bufferOffset)) {
        return Result<std::uint32_t>::Err(
            ErrorCode::InvalidData, std::string(operation) + ": copy region is not block aligned",
            duct::ErrorSubsystem::Rendering);
    }
    if (readback && IsDepthFormat(texture.format)) {
        if (texture.dimension != TextureDimension::Texture2D || texture.samples != 1 ||
            region.width != mipWidth || region.height != mipHeight)
            return Result<std::uint32_t>::Err(
                ErrorCode::InvalidData,
                "Depth readback requires a complete single-sample 2D subresource",
                ErrorSubsystem::Rendering);
        return Result<std::uint32_t>::Ok(block.bytesPerBlock);
    }
    return CopyBytesPerBlock(texture.format);
}

[[nodiscard]] inline auto SubresourceIndex(const TextureDesc& texture,
                                           TextureSubresource subresource) noexcept -> UINT {
    return static_cast<UINT>(subresource.mipLevel + subresource.arrayLayer * texture.mipLevels);
}

inline auto DepthReadbackFootprint(ID3D12Device& device, ID3D12Resource& source, UINT subresource,
                                   std::uint64_t offset, UINT rowPitch)
    -> D3D12_PLACED_SUBRESOURCE_FOOTPRINT {
    auto desc = source.GetDesc();
    // GetDesc reports the placed alignment; tight-alignment creation descriptors require zero.
    desc.Alignment = 0;
    D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint{};
    device.GetCopyableFootprints(&desc, subresource, 1, offset, &footprint, nullptr, nullptr,
                                 nullptr);
    footprint.Footprint.RowPitch = rowPitch;
    return footprint;
}

inline void AddTransitionBarrier(std::vector<D3D12_RESOURCE_BARRIER>& barriers,
                                 ID3D12Resource* resource, D3D12_RESOURCE_STATES before,
                                 D3D12_RESOURCE_STATES after) noexcept {
    if (before == after) {
        return;
    }
    D3D12_RESOURCE_BARRIER barrier{};
    barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Transition.pResource = resource;
    barrier.Transition.StateBefore = before;
    barrier.Transition.StateAfter = after;
    barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    barriers.push_back(barrier);
}

} // namespace duct::rhi::d3d12::device_detail
