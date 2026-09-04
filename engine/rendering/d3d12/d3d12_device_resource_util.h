#pragma once

#include "d3d12_device_internal.h"
#include "d3d12_device_util.h"
#include "d3d12_pipeline.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <string>
#include <utility>
#include <vector>

namespace duct::rhi::d3d12::device_detail {

using Microsoft::WRL::ComPtr;

[[nodiscard]] inline auto ToD3D12CopyFormat(Format format) noexcept -> DXGI_FORMAT {
    switch (format) {
    case Format::B8G8R8A8_UNorm:
        return DXGI_FORMAT_B8G8R8A8_UNORM;
    case Format::R8G8B8A8_UNorm:
        return DXGI_FORMAT_R8G8B8A8_UNORM;
    case Format::B8G8R8A8_SRGB:
        return DXGI_FORMAT_B8G8R8A8_UNORM_SRGB;
    case Format::R8G8B8A8_SRGB:
        return DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
    case Format::R16G16B16A16_SFloat:
        return DXGI_FORMAT_R16G16B16A16_FLOAT;
    case Format::R16G16_SFloat:
        return DXGI_FORMAT_R16G16_FLOAT;
    case Format::D32_SFloat:
        return DXGI_FORMAT_D32_FLOAT;
    case Format::D16_UNorm:
        return DXGI_FORMAT_D16_UNORM;
    case Format::Undefined:
        break;
    }
    return DXGI_FORMAT_UNKNOWN;
}

[[nodiscard]] inline auto ToD3D12ShaderResourceFormat(Format format) noexcept -> DXGI_FORMAT {
    switch (format) {
    case Format::D32_SFloat:
        return DXGI_FORMAT_R32_FLOAT;
    case Format::D16_UNorm:
        return DXGI_FORMAT_R16_UNORM;
    default:
        return ToD3D12CopyFormat(format);
    }
}

[[nodiscard]] inline auto
ValidateD3D12ResourceAllocationInfo(const D3D12_RESOURCE_ALLOCATION_INFO& info,
                                    const char* operation) -> Result<void> {
    if (info.SizeInBytes == 0 || info.Alignment == 0 ||
        info.SizeInBytes == (std::numeric_limits<UINT64>::max)() ||
        info.Alignment == (std::numeric_limits<UINT64>::max)()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 std::string(operation) +
                                     ": D3D12 returned invalid resource allocation info",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (!IsPowerOfTwo(static_cast<std::uint64_t>(info.Alignment))) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 std::string(operation) +
                                     ": D3D12 resource allocation alignment is not a power of two",
                                 duct::ErrorSubsystem::Rendering);
    }
    return Result<void>::Ok();
}

[[nodiscard]] inline auto MakeD3D12PlacedRequirements(const D3D12_RESOURCE_ALLOCATION_INFO& info,
                                                      RhiPlacedResourceKind resourceKind,
                                                      GpuMemoryDomain domain,
                                                      std::uint32_t memoryCompatibilityMask,
                                                      std::uint64_t backingBlockAlignment)
    -> Result<RhiPlacedResourceRequirements> {
    RhiPlacedResourceRequirements requirements{
        .resourceKind = resourceKind,
        .requiredAllocationSize = static_cast<std::uint64_t>(info.SizeInBytes),
        .requiredAllocationAlignment = static_cast<std::uint64_t>(info.Alignment),
        .memoryCompatibilityMask = memoryCompatibilityMask,
        .backingBlockAlignment =
            (std::max)(static_cast<std::uint64_t>(info.Alignment), backingBlockAlignment),
        .domain = domain,
        .mappingCoherency = GpuMappingCoherencyForMemoryDomain(domain),
        .budgetClass = GpuMemoryBudgetClassForMemoryDomain(domain),
    };
    auto validation = Validate(requirements);
    if (validation.IsErr()) {
        return Result<RhiPlacedResourceRequirements>::Err(std::move(validation).TakeError());
    }
    return Result<RhiPlacedResourceRequirements>::Ok(requirements);
}

[[nodiscard]] inline auto IsKnownFilterMode(FilterMode mode) noexcept -> bool {
    return mode == FilterMode::Nearest || mode == FilterMode::Linear;
}

[[nodiscard]] inline auto IsKnownAddressMode(AddressMode mode) noexcept -> bool {
    switch (mode) {
    case AddressMode::Repeat:
    case AddressMode::MirroredRepeat:
    case AddressMode::ClampToEdge:
    case AddressMode::ClampToBorder:
        return true;
    }
    return false;
}

[[nodiscard]] inline auto IsKnownCompareOp(CompareOp op) noexcept -> bool {
    switch (op) {
    case CompareOp::Never:
    case CompareOp::Less:
    case CompareOp::Equal:
    case CompareOp::LessOrEqual:
    case CompareOp::Greater:
    case CompareOp::NotEqual:
    case CompareOp::GreaterOrEqual:
    case CompareOp::Always:
        return true;
    }
    return false;
}

[[nodiscard]] inline auto ToD3D12FilterType(FilterMode mode) noexcept -> D3D12_FILTER_TYPE {
    return mode == FilterMode::Linear ? D3D12_FILTER_TYPE_LINEAR : D3D12_FILTER_TYPE_POINT;
}

[[nodiscard]] inline auto ToD3D12AddressMode(AddressMode mode) noexcept
    -> D3D12_TEXTURE_ADDRESS_MODE {
    switch (mode) {
    case AddressMode::Repeat:
        return D3D12_TEXTURE_ADDRESS_MODE_WRAP;
    case AddressMode::MirroredRepeat:
        return D3D12_TEXTURE_ADDRESS_MODE_MIRROR;
    case AddressMode::ClampToEdge:
        return D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
    case AddressMode::ClampToBorder:
        return D3D12_TEXTURE_ADDRESS_MODE_BORDER;
    }
    return D3D12_TEXTURE_ADDRESS_MODE_WRAP;
}

[[nodiscard]] inline auto ToD3D12ComparisonFunc(CompareOp op) noexcept -> D3D12_COMPARISON_FUNC {
    switch (op) {
    case CompareOp::Never:
        return D3D12_COMPARISON_FUNC_NEVER;
    case CompareOp::Less:
        return D3D12_COMPARISON_FUNC_LESS;
    case CompareOp::Equal:
        return D3D12_COMPARISON_FUNC_EQUAL;
    case CompareOp::LessOrEqual:
        return D3D12_COMPARISON_FUNC_LESS_EQUAL;
    case CompareOp::Greater:
        return D3D12_COMPARISON_FUNC_GREATER;
    case CompareOp::NotEqual:
        return D3D12_COMPARISON_FUNC_NOT_EQUAL;
    case CompareOp::GreaterOrEqual:
        return D3D12_COMPARISON_FUNC_GREATER_EQUAL;
    case CompareOp::Always:
        return D3D12_COMPARISON_FUNC_ALWAYS;
    }
    return D3D12_COMPARISON_FUNC_NEVER;
}

[[nodiscard]] inline auto ToD3D12SamplerFilter(const SamplerDesc& desc) -> Result<D3D12_FILTER> {
    if (desc.maxAnisotropy > 16.0f) {
        return Result<D3D12_FILTER>::Err(
            ErrorCode::InvalidData,
            "D3D12 sampler maxAnisotropy must be <= 16 for native sampler descriptors",
            duct::ErrorSubsystem::Rendering);
    }
    if (desc.maxAnisotropy > 1.0f) {
        return Result<D3D12_FILTER>::Ok(desc.enableCompare ? D3D12_FILTER_COMPARISON_ANISOTROPIC
                                                           : D3D12_FILTER_ANISOTROPIC);
    }

    const D3D12_FILTER_REDUCTION_TYPE reduction = desc.enableCompare
                                                      ? D3D12_FILTER_REDUCTION_TYPE_COMPARISON
                                                      : D3D12_FILTER_REDUCTION_TYPE_STANDARD;
    return Result<D3D12_FILTER>::Ok(static_cast<D3D12_FILTER>(D3D12_ENCODE_BASIC_FILTER(
        ToD3D12FilterType(desc.minFilter), ToD3D12FilterType(desc.magFilter),
        ToD3D12FilterType(desc.mipFilter), reduction)));
}

[[nodiscard]] inline auto BuildD3D12SamplerDesc(const SamplerDesc& desc)
    -> Result<D3D12_SAMPLER_DESC> {
    auto validation = Validate(desc);
    if (validation.IsErr()) {
        return Result<D3D12_SAMPLER_DESC>::Err(std::move(validation).TakeError());
    }
    if (!IsKnownFilterMode(desc.minFilter) || !IsKnownFilterMode(desc.magFilter) ||
        !IsKnownFilterMode(desc.mipFilter)) {
        return Result<D3D12_SAMPLER_DESC>::Err(
            ErrorCode::InvalidData, "D3D12 sampler filter mode must be Nearest or Linear",
            duct::ErrorSubsystem::Rendering);
    }
    if (!IsKnownAddressMode(desc.addressU) || !IsKnownAddressMode(desc.addressV) ||
        !IsKnownAddressMode(desc.addressW)) {
        return Result<D3D12_SAMPLER_DESC>::Err(
            ErrorCode::InvalidData,
            "D3D12 sampler address mode must be a supported RHI AddressMode",
            duct::ErrorSubsystem::Rendering);
    }
    if (!IsKnownCompareOp(desc.compareOp)) {
        return Result<D3D12_SAMPLER_DESC>::Err(
            ErrorCode::InvalidData, "D3D12 sampler compareOp must be a supported RHI CompareOp",
            duct::ErrorSubsystem::Rendering);
    }

    auto filter = ToD3D12SamplerFilter(desc);
    if (filter.IsErr()) {
        return Result<D3D12_SAMPLER_DESC>::Err(std::move(filter).TakeError());
    }

    D3D12_SAMPLER_DESC sampler{};
    sampler.Filter = filter.Unwrap();
    sampler.AddressU = ToD3D12AddressMode(desc.addressU);
    sampler.AddressV = ToD3D12AddressMode(desc.addressV);
    sampler.AddressW = ToD3D12AddressMode(desc.addressW);
    sampler.MipLODBias = desc.mipLodBias;
    sampler.MaxAnisotropy = static_cast<UINT>((std::max)(1.0f, std::ceil(desc.maxAnisotropy)));
    sampler.ComparisonFunc =
        desc.enableCompare ? ToD3D12ComparisonFunc(desc.compareOp) : D3D12_COMPARISON_FUNC_NEVER;
    sampler.MinLOD = desc.minLod;
    sampler.MaxLOD = desc.maxLod;
    return Result<D3D12_SAMPLER_DESC>::Ok(sampler);
}

[[nodiscard]] inline auto FindBindingEntry(const std::vector<BindGroupLayoutEntry>& bindings,
                                           std::uint32_t binding) noexcept
    -> const BindGroupLayoutEntry* {
    for (const auto& entry : bindings) {
        if (entry.binding == binding) {
            return &entry;
        }
    }
    return nullptr;
}

[[nodiscard]] inline auto
FindDescriptorSlot(std::vector<D3D12BindGroupRecord::DescriptorSlot>& slots,
                   std::uint32_t binding) noexcept -> D3D12BindGroupRecord::DescriptorSlot* {
    for (auto& slot : slots) {
        if (slot.binding == binding) {
            return &slot;
        }
    }
    return nullptr;
}

[[nodiscard]] inline auto CheckedRange(std::uint64_t offset, std::uint64_t size,
                                       std::uint64_t capacity, const char* operation,
                                       const char* rangeName) -> Result<void> {
    if (size == 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 std::string(operation) + ": size must be > 0",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (offset > (std::numeric_limits<std::uint64_t>::max)() - size) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 std::string(operation) + ": " + rangeName +
                                     " offset + size overflow",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (offset > capacity || size > capacity - offset) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 std::string(operation) + ": " + rangeName +
                                     " range exceeds buffer size",
                                 duct::ErrorSubsystem::Rendering);
    }
    return Result<void>::Ok();
}

[[nodiscard]] inline auto RequireNoActiveFrame(bool frameInProgress, const char* operation)
    -> Result<void> {
    if (!frameInProgress) {
        return Result<void>::Ok();
    }
    return Result<void>::Err(
        ErrorCode::InvalidState,
        std::string(operation) +
            ": synchronous RHI helper cannot run inside an active frame; record product copy work "
            "through the command list/FrameGraph path",
        duct::ErrorSubsystem::Rendering);
}

struct D3D12CopyFootprint {
    D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint{};
    std::uint64_t requiredBytes = 0;
};

[[nodiscard]] inline auto
BuildD3D12CopyFootprint(Format format, std::uint32_t width, std::uint32_t height,
                        std::uint32_t bufferRowLength, std::uint64_t bufferOffset,
                        std::uint32_t bytesPerPixel, const char* operation)
    -> Result<D3D12CopyFootprint> {
    const DXGI_FORMAT nativeFormat = ToD3D12CopyFormat(format);
    if (nativeFormat == DXGI_FORMAT_UNKNOWN) {
        return Result<D3D12CopyFootprint>::Err(
            ErrorCode::InvalidData, std::string(operation) + ": D3D12 copy format is unsupported",
            duct::ErrorSubsystem::Rendering);
    }
    const std::uint64_t rowTexels = bufferRowLength == 0 ? width : bufferRowLength;
    if (rowTexels > (std::numeric_limits<std::uint64_t>::max)() / bytesPerPixel) {
        return Result<D3D12CopyFootprint>::Err(ErrorCode::InvalidData,
                                               std::string(operation) + ": row pitch overflow",
                                               duct::ErrorSubsystem::Rendering);
    }
    const std::uint64_t rowPitch = rowTexels * bytesPerPixel;
    if (rowPitch > (std::numeric_limits<UINT>::max)()) {
        return Result<D3D12CopyFootprint>::Err(
            ErrorCode::InvalidData, std::string(operation) + ": row pitch exceeds D3D12 UINT range",
            duct::ErrorSubsystem::Rendering);
    }
    if (rowPitch % D3D12_TEXTURE_DATA_PITCH_ALIGNMENT != 0) {
        return Result<D3D12CopyFootprint>::Err(
            ErrorCode::InvalidData,
            std::string(operation) +
                ": row pitch must be 256-byte aligned for D3D12; provide bufferRowLength "
                "matching the RHI bufferCopyRowPitchAlignment limit",
            duct::ErrorSubsystem::Rendering);
    }
    if (rowPitch > (std::numeric_limits<std::uint64_t>::max)() / height) {
        return Result<D3D12CopyFootprint>::Err(
            ErrorCode::InvalidData, std::string(operation) + ": copy footprint byte size overflow",
            duct::ErrorSubsystem::Rendering);
    }

    D3D12CopyFootprint result{};
    result.footprint.Offset = bufferOffset;
    result.footprint.Footprint.Format = nativeFormat;
    result.footprint.Footprint.Width = width;
    result.footprint.Footprint.Height = height;
    result.footprint.Footprint.Depth = 1;
    result.footprint.Footprint.RowPitch = static_cast<UINT>(rowPitch);
    result.requiredBytes = rowPitch * height;
    return Result<D3D12CopyFootprint>::Ok(result);
}

[[nodiscard]] inline auto InitialBufferState(const BufferDesc& desc) noexcept
    -> D3D12_RESOURCE_STATES {
    switch (desc.memoryUsage) {
    case MemoryUsage::CpuToGpu:
        return D3D12_RESOURCE_STATE_GENERIC_READ;
    case MemoryUsage::GpuToCpu:
        return D3D12_RESOURCE_STATE_COPY_DEST;
    case MemoryUsage::GpuOnly:
        break;
    }
    return D3D12_RESOURCE_STATE_COMMON;
}

[[nodiscard]] inline auto MakeBufferInfo(const BufferDesc& desc) noexcept -> BufferInfo {
    return BufferInfo{
        .size = desc.size,
        .usage = desc.usage,
        .memoryUsage = desc.memoryUsage,
    };
}

[[nodiscard]] inline auto MakeTextureInfo(const TextureDesc& desc) noexcept -> TextureInfo {
    return TextureInfo{
        .width = desc.width,
        .height = desc.height,
        .depth = desc.depth,
        .mipLevels = desc.mipLevels,
        .arrayLayers = desc.arrayLayers,
        .format = desc.format,
        .dimension = desc.dimension,
        .usage = desc.usage,
        .samples = desc.samples,
    };
}

[[nodiscard]] inline auto D3D12DebugName(const char* debugName) -> std::string {
    return debugName != nullptr ? std::string(debugName) : std::string{};
}

} // namespace duct::rhi::d3d12::device_detail
