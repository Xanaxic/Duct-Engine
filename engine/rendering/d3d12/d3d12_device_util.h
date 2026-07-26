#pragma once

#include "d3d12_device.h"

#include <d3d12.h>

#include <algorithm>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace duct::rhi::d3d12::device_detail {

[[nodiscard]] inline auto D3D12CopyBytesPerPixel(Format format) -> Result<std::uint32_t> {
    switch (format) {
    case Format::B8G8R8A8_UNorm:
    case Format::R8G8B8A8_UNorm:
    case Format::B8G8R8A8_SRGB:
    case Format::R8G8B8A8_SRGB:
    case Format::R16G16_SFloat:
        return Result<std::uint32_t>::Ok(4);
    case Format::R16G16B16A16_SFloat:
        return Result<std::uint32_t>::Ok(8);
    case Format::D32_SFloat:
    case Format::D16_UNorm:
        return Result<std::uint32_t>::Err(
            ErrorCode::InvalidData,
            "D3D12 texture copy supports color formats only; depth upload/readback requires a "
            "depth-specific copy contract",
            duct::ErrorSubsystem::Rendering);
    case Format::Undefined:
        break;
    }
    return Result<std::uint32_t>::Err(ErrorCode::InvalidData,
                                      "D3D12 texture copy format is unsupported",
                                      duct::ErrorSubsystem::Rendering);
}

[[nodiscard]] inline auto MipExtent(std::uint32_t baseExtent, std::uint32_t mipLevel) noexcept
    -> std::uint32_t {
    return std::max(1u, baseExtent >> mipLevel);
}

[[nodiscard]] inline auto ValidateTextureCopyRegion(const TextureDesc& texture,
                                                    const BufferTextureCopyRegion& region,
                                                    const char* operation)
    -> Result<std::uint32_t> {
    auto regionValidation = Validate(region);
    if (regionValidation.IsErr()) {
        return duct::PropagateError(std::move(regionValidation).TakeError(),
                                    std::string(operation));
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
    return D3D12CopyBytesPerPixel(texture.format);
}

[[nodiscard]] inline auto SubresourceIndex(const TextureDesc& texture,
                                           TextureSubresource subresource) noexcept -> UINT {
    return static_cast<UINT>(subresource.mipLevel + subresource.arrayLayer * texture.mipLevels);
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
