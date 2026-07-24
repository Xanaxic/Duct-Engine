#include "d3d12_device.h"

#include "d3d12_adapter.h"
#include "d3d12_debug.h"
#include "d3d12_descriptor_storage.h"
#include "d3d12_device_lost.h"
#include "d3d12_frame_executor.h"
#include "d3d12_gpu_allocator.h"
#include "d3d12_pipeline.h"
#include "d3d12_present_status.h"
#include "d3d12_presentation_target.h"
#include "d3d12_resource_registry.h"
#include "d3d12_resource_state.h"
#include "d3d12_validation_diagnostics.h"
#include "d3d12_window.h"
#include "engine/core/error/assert.h"
#include "engine/core/log/log.h"
#include "engine/rendering/rhi/presentation_target_registry_internal.h"
#include "engine/rendering/rhi/presentation_target_retirement_internal.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>
#include <d3d12.h>
#include <dwmapi.h>
#include <dxgi1_6.h>
#include <wrl/client.h>

#ifdef GetMessage
#undef GetMessage
#endif

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <functional>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace duct::rhi::d3d12 {

namespace {

using Microsoft::WRL::ComPtr;

[[nodiscard]] auto ToD3D12CopyFormat(Format format) noexcept -> DXGI_FORMAT {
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

[[nodiscard]] auto ToD3D12ShaderResourceFormat(Format format) noexcept -> DXGI_FORMAT {
    return ToD3D12CopyFormat(format);
}

[[nodiscard]] auto ValidateD3D12ResourceAllocationInfo(const D3D12_RESOURCE_ALLOCATION_INFO& info,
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

[[nodiscard]] auto MakeD3D12PlacedRequirements(const D3D12_RESOURCE_ALLOCATION_INFO& info,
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

[[nodiscard]] auto ToD3D12PrimitiveTopology(PrimitiveTopology topology) noexcept
    -> D3D_PRIMITIVE_TOPOLOGY {
    switch (topology) {
    case PrimitiveTopology::TriangleList:
        return D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST;
    case PrimitiveTopology::LineList:
        return D3D_PRIMITIVE_TOPOLOGY_LINELIST;
    }
    return D3D_PRIMITIVE_TOPOLOGY_UNDEFINED;
}

[[nodiscard]] auto IsKnownFilterMode(FilterMode mode) noexcept -> bool {
    return mode == FilterMode::Nearest || mode == FilterMode::Linear;
}

[[nodiscard]] auto IsKnownAddressMode(AddressMode mode) noexcept -> bool {
    switch (mode) {
    case AddressMode::Repeat:
    case AddressMode::MirroredRepeat:
    case AddressMode::ClampToEdge:
    case AddressMode::ClampToBorder:
        return true;
    }
    return false;
}

[[nodiscard]] auto IsKnownCompareOp(CompareOp op) noexcept -> bool {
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

[[nodiscard]] auto ToD3D12FilterType(FilterMode mode) noexcept -> D3D12_FILTER_TYPE {
    return mode == FilterMode::Linear ? D3D12_FILTER_TYPE_LINEAR : D3D12_FILTER_TYPE_POINT;
}

[[nodiscard]] auto ToD3D12AddressMode(AddressMode mode) noexcept -> D3D12_TEXTURE_ADDRESS_MODE {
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

[[nodiscard]] auto ToD3D12ComparisonFunc(CompareOp op) noexcept -> D3D12_COMPARISON_FUNC {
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

[[nodiscard]] auto ToD3D12SamplerFilter(const SamplerDesc& desc) -> Result<D3D12_FILTER> {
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

[[nodiscard]] auto BuildD3D12SamplerDesc(const SamplerDesc& desc) -> Result<D3D12_SAMPLER_DESC> {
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

[[nodiscard]] auto FindBindingEntry(const std::vector<BindGroupLayoutEntry>& bindings,
                                    std::uint32_t binding) noexcept -> const BindGroupLayoutEntry* {
    for (const auto& entry : bindings) {
        if (entry.binding == binding) {
            return &entry;
        }
    }
    return nullptr;
}

[[nodiscard]] auto FindDescriptorSlot(std::vector<D3D12BindGroupRecord::DescriptorSlot>& slots,
                                      std::uint32_t binding) noexcept
    -> D3D12BindGroupRecord::DescriptorSlot* {
    for (auto& slot : slots) {
        if (slot.binding == binding) {
            return &slot;
        }
    }
    return nullptr;
}

[[nodiscard]] auto D3D12CopyBytesPerPixel(Format format) -> Result<std::uint32_t> {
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

[[nodiscard]] auto MipExtent(std::uint32_t baseExtent, std::uint32_t mipLevel) noexcept
    -> std::uint32_t {
    return std::max(1u, baseExtent >> mipLevel);
}

[[nodiscard]] auto CheckedRange(std::uint64_t offset, std::uint64_t size, std::uint64_t capacity,
                                const char* operation, const char* rangeName) -> Result<void> {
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

[[nodiscard]] auto RequireNoActiveFrame(bool frameInProgress, const char* operation)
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

[[nodiscard]] auto StagesCoveredByRange(ShaderStageMask requested,
                                        ShaderStageMask available) noexcept -> bool {
    const auto requestedBits = static_cast<std::uint32_t>(requested);
    const auto availableBits = static_cast<std::uint32_t>(available);
    return (requestedBits & ~availableBits) == 0;
}

[[nodiscard]] auto ValidateD3D12RenderingInfo(const RenderingInfo& info) -> Result<void> {
    if (info.colorAttachment.format == Format::Undefined) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "BeginRendering: color attachment format is undefined",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (IsDepthFormat(info.colorAttachment.format)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "BeginRendering: color attachment format must be a color format",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (info.renderWidth == 0 || info.renderHeight == 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "BeginRendering: render extent must be non-zero",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (info.colorAttachment.target.kind == RenderingAttachmentTargetKind::PresentationTarget &&
        (!info.colorAttachment.target.presentationTarget.IsValid() ||
         info.colorAttachment.target.texture.IsValid())) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "BeginRendering: presentation attachment requires only a valid target handle",
            ErrorSubsystem::Rendering);
    }
    if (info.colorAttachment.target.kind == RenderingAttachmentTargetKind::Texture &&
        (!info.colorAttachment.target.texture.IsValid() ||
         info.colorAttachment.target.presentationTarget.IsValid())) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "BeginRendering: texture attachment requires only a valid texture handle",
            ErrorSubsystem::Rendering);
    }
    if (info.colorAttachment.target.kind == RenderingAttachmentTargetKind::Texture &&
        info.colorAttachment.finalState == ResourceState::Present) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "BeginRendering: texture target finalState must not be Present",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (info.colorAttachment.finalState == ResourceState::DepthWrite ||
        info.colorAttachment.finalState == ResourceState::DepthRead) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "BeginRendering: color attachment finalState must not be a depth "
                                 "state",
                                 duct::ErrorSubsystem::Rendering);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto ValidateD3D12DepthAttachment(const RenderingInfo& info,
                                                const TextureInfo& depthTextureInfo)
    -> Result<void> {
    if (info.depthAttachment.target.kind != RenderingAttachmentTargetKind::Texture) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "BeginRendering: depth attachment target must be Texture",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (!IsDepthFormat(info.depthAttachment.format)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "BeginRendering: depth attachment format must be a depth format",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (depthTextureInfo.usage != TextureUsage::DepthStencilAttachment) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "BeginRendering: depth texture usage must be exactly DepthStencilAttachment",
            duct::ErrorSubsystem::Rendering);
    }
    if (depthTextureInfo.format != info.depthAttachment.format) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "BeginRendering: depth texture format does not match depth attachment format",
            duct::ErrorSubsystem::Rendering);
    }
    if (info.renderWidth > depthTextureInfo.width || info.renderHeight > depthTextureInfo.height) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "BeginRendering: render extent exceeds depth texture extent",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (!std::isfinite(info.depthAttachment.clearDepth)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "BeginRendering: clearDepth must be finite",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (info.depthAttachment.clearDepth < 0.0f || info.depthAttachment.clearDepth > 1.0f) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "BeginRendering: clearDepth must be in [0.0, 1.0]",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (info.depthAttachment.finalState != ResourceState::DepthWrite &&
        info.depthAttachment.finalState != ResourceState::DepthRead) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "BeginRendering: depth attachment finalState must be DepthWrite or DepthRead",
            duct::ErrorSubsystem::Rendering);
    }
    if (info.depthAttachment.finalState == ResourceState::DepthRead &&
        info.depthAttachment.loadOp == LoadOp::Clear) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "BeginRendering: read-only depth attachment cannot clear depth",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (info.depthAttachment.finalState == ResourceState::DepthRead &&
        info.depthAttachment.storeOp == StoreOp::Store) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "BeginRendering: read-only depth attachment cannot store depth",
                                 duct::ErrorSubsystem::Rendering);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto
ValidateD3D12RenderingPipelineCompatibility(Format renderingColorFormat, bool renderingHasDepth,
                                            Format renderingDepthFormat, Format pipelineColorFormat,
                                            Format pipelineDepthFormat) -> Result<void> {
    if (renderingColorFormat != pipelineColorFormat) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "SetPipeline: pipeline color attachment format does not match active rendering",
            duct::ErrorSubsystem::Rendering);
    }
    if (renderingHasDepth) {
        if (pipelineDepthFormat == Format::Undefined) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "SetPipeline: active rendering has depth but pipeline has no depth format",
                duct::ErrorSubsystem::Rendering);
        }
        if (renderingDepthFormat != pipelineDepthFormat) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "SetPipeline: pipeline depth attachment format does not match active rendering",
                duct::ErrorSubsystem::Rendering);
        }
    } else if (pipelineDepthFormat != Format::Undefined) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "SetPipeline: pipeline declares depth but active rendering has no depth attachment",
            duct::ErrorSubsystem::Rendering);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto ValidateTextureBarrierRange(const TextureSubresourceRange& range,
                                               const TextureInfo& texture, const char* operation)
    -> Result<void> {
    const bool defaultAll = range.baseMipLevel == 0 && range.mipLevelCount == 0 &&
                            range.baseArrayLayer == 0 && range.arrayLayerCount == 0;
    if (defaultAll) {
        return Result<void>::Ok();
    }
    const bool explicitAll = range.baseMipLevel == 0 && range.mipLevelCount == texture.mipLevels &&
                             range.baseArrayLayer == 0 &&
                             range.arrayLayerCount == texture.arrayLayers;
    if (explicitAll) {
        return Result<void>::Ok();
    }
    return Result<void>::Err(
        ErrorCode::InvalidData,
        std::string(operation) +
            ": D3D12 texture barriers currently require all subresources; partial ranges need an "
            "explicit subresource state contract",
        duct::ErrorSubsystem::Rendering);
}

[[nodiscard]] auto ValidatePushConstantRangeCoverage(const D3D12RootSignaturePlan& plan,
                                                     ShaderStageMask stages, std::uint32_t offset,
                                                     std::span<const std::byte> data)
    -> Result<const D3D12RootConstantRange*> {
    const auto end = static_cast<std::uint64_t>(offset) + static_cast<std::uint64_t>(data.size());
    for (const D3D12RootConstantRange& range : plan.rootConstants) {
        const auto rangeEnd = static_cast<std::uint64_t>(range.offsetBytes) + range.sizeBytes;
        if (offset >= range.offsetBytes && end <= rangeEnd &&
            StagesCoveredByRange(stages, range.stages)) {
            return Result<const D3D12RootConstantRange*>::Ok(&range);
        }
    }
    return Result<const D3D12RootConstantRange*>::Err(
        ErrorCode::InvalidData,
        "PushConstants: stages/offset/size are not covered by pipeline layout ranges",
        duct::ErrorSubsystem::Rendering);
}

[[nodiscard]] auto ValidateD3D12DescriptorTableSlot(D3D12RootDescriptorTableKind tableKind,
                                                    BindingType slotType) -> Result<void> {
    switch (tableKind) {
    case D3D12RootDescriptorTableKind::Cbv:
        if (slotType == BindingType::UniformBuffer) {
            return Result<void>::Ok();
        }
        break;
    case D3D12RootDescriptorTableKind::Srv:
    case D3D12RootDescriptorTableKind::Sampler:
        if (slotType == BindingType::CombinedImageSampler) {
            return Result<void>::Ok();
        }
        break;
    }
    return Result<void>::Err(ErrorCode::InvalidData,
                             "SetBindGroup: descriptor type does not match root table kind",
                             duct::ErrorSubsystem::Rendering);
}

[[nodiscard]] auto ValidateTextureCopyRegion(const TextureDesc& texture,
                                             const BufferTextureCopyRegion& region,
                                             const char* operation) -> Result<std::uint32_t> {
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

[[nodiscard]] auto SubresourceIndex(const TextureDesc& texture,
                                    TextureSubresource subresource) noexcept -> UINT {
    return static_cast<UINT>(subresource.mipLevel + subresource.arrayLayer * texture.mipLevels);
}

struct D3D12CopyFootprint {
    D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint{};
    std::uint64_t requiredBytes = 0;
};

void AddTransitionBarrier(std::vector<D3D12_RESOURCE_BARRIER>& barriers, ID3D12Resource* resource,
                          D3D12_RESOURCE_STATES before, D3D12_RESOURCE_STATES after) noexcept {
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

[[nodiscard]] auto BuildD3D12CopyFootprint(Format format, std::uint32_t width, std::uint32_t height,
                                           std::uint32_t bufferRowLength,
                                           std::uint64_t bufferOffset, std::uint32_t bytesPerPixel,
                                           const char* operation) -> Result<D3D12CopyFootprint> {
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

[[nodiscard]] auto InitialBufferState(const BufferDesc& desc) noexcept -> D3D12_RESOURCE_STATES {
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

[[nodiscard]] auto MakeBufferInfo(const BufferDesc& desc) noexcept -> BufferInfo {
    return BufferInfo{
        .size = desc.size,
        .usage = desc.usage,
        .memoryUsage = desc.memoryUsage,
    };
}

[[nodiscard]] auto MakeTextureInfo(const TextureDesc& desc) noexcept -> TextureInfo {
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

[[nodiscard]] auto D3D12DebugName(const char* debugName) -> std::string {
    return debugName != nullptr ? std::string(debugName) : std::string{};
}

constexpr std::uint32_t kMaxOutstandingPresentationRetirements = 64;

[[nodiscard]] constexpr auto ToBackendTarget(PresentationTargetHandle handle) noexcept
    -> ::duct::rhi::detail::BackendPresentationTargetHandle {
    return {.index = handle.index, .generation = handle.generation};
}

[[nodiscard]] auto
ToPublicTarget(::duct::rhi::detail::BackendPresentationTargetHandle handle) noexcept
    -> PresentationTargetHandle {
    return {handle.index, handle.generation};
}

[[nodiscard]] constexpr auto ToBackendPacingRole(PresentationPacingRole role) noexcept
    -> ::duct::rhi::detail::BackendPresentationTargetPacingRole {
    return role == PresentationPacingRole::PrimaryFramePacer
               ? ::duct::rhi::detail::BackendPresentationTargetPacingRole::PrimaryFramePacer
               : ::duct::rhi::detail::BackendPresentationTargetPacingRole::Follower;
}

[[nodiscard]] constexpr auto
ToPublicPacingRole(::duct::rhi::detail::BackendPresentationTargetPacingRole role) noexcept
    -> PresentationPacingRole {
    return role == ::duct::rhi::detail::BackendPresentationTargetPacingRole::PrimaryFramePacer
               ? PresentationPacingRole::PrimaryFramePacer
               : PresentationPacingRole::Follower;
}

struct PresentationTargetHandleHasher {
    [[nodiscard]] auto operator()(PresentationTargetHandle handle) const noexcept -> std::size_t {
        return Hash(handle);
    }
};

struct D3D12PresentationRecord {
    std::unique_ptr<D3D12PresentationTarget> target;
    GpuProgressValue lastGpuProgress{};
    detail::D3D12PresentationRetirementState retirementState;
    bool transferSource = false;
};

struct D3D12PresentationRetirementRecord {
    ::duct::rhi::detail::BackendPresentationTargetRetirementKey key{};
    ::duct::rhi::detail::BackendPresentationRetirementId retirementId{};
    bool retired = false;
};

} // namespace

struct D3D12Device::Impl {
    class D3D12CommandList final : public RHICommandList {
      public:
        D3D12CommandList(Impl& owner, ID3D12GraphicsCommandList& commandList,
                         std::uint64_t frameSerial) noexcept
            : owner_(owner), commandList_(commandList), frameSerial_(frameSerial) {}

        auto Begin() -> Result<void> override;
        auto End() -> Result<void> override;
        auto BeginRendering(const RenderingInfo& info) -> Result<void> override;
        auto EndRendering() -> Result<void> override;
        auto TransitionResources(std::span<const ResourceBarrierDesc> barriers)
            -> Result<void> override;
        auto CopyTextureRegion(const RenderingAttachmentTarget& source, TextureHandle destination,
                               const TextureCopyRegion& region) -> Result<void> override;
        auto SetPipeline(PipelineHandle pipeline) -> Result<void> override;
        auto SetViewport(const Viewport& viewport) -> Result<void> override;
        auto SetScissor(const ScissorRect& rect) -> Result<void> override;
        auto SetVertexBuffer(BufferHandle buffer, std::uint64_t offset = 0)
            -> Result<void> override;
        auto SetIndexBuffer(BufferHandle buffer, std::uint64_t offset = 0) -> Result<void> override;
        auto SetBindGroup(std::uint32_t groupIndex, PipelineHandle pipelineLayout,
                          BindGroupHandle bindGroup) -> Result<void> override;
        auto Draw(std::uint32_t vertexCount, std::uint32_t instanceCount = 1,
                  std::uint32_t firstVertex = 0, std::uint32_t firstInstance = 0)
            -> Result<void> override;
        auto DrawIndexed(std::uint32_t indexCount, std::uint32_t instanceCount = 1,
                         std::uint32_t firstIndex = 0, std::int32_t vertexOffset = 0,
                         std::uint32_t firstInstance = 0) -> Result<void> override;
        auto PushConstants(PipelineHandle pipelineLayout, ShaderStageMask stages,
                           std::uint32_t offset, std::span<const std::byte> data)
            -> Result<void> override;

        [[nodiscard]] auto IsExecutable() const noexcept -> bool {
            return state_ == State::Executable;
        }

        [[nodiscard]] auto FrameSerial() const noexcept -> std::uint64_t { return frameSerial_; }
        void MarkSubmitted() noexcept { state_ = State::Submitted; }

        [[nodiscard]] auto UsedBindGroups() const noexcept -> std::span<const BindGroupHandle> {
            return usedBindGroups_;
        }
        [[nodiscard]] auto UsedBuffers() const noexcept -> std::span<const BufferHandle> {
            return usedBuffers_;
        }
        [[nodiscard]] auto UsedTextures() const noexcept -> std::span<const TextureHandle> {
            return usedTextures_;
        }
        [[nodiscard]] auto UsedPipelineLayouts() const noexcept -> std::span<const PipelineHandle> {
            return usedPipelineLayouts_;
        }
        [[nodiscard]] auto UsedGraphicsPipelines() const noexcept
            -> std::span<const PipelineHandle> {
            return usedGraphicsPipelines_;
        }

      private:
        enum class State : std::uint8_t {
            Initial,
            Recording,
            InRendering,
            Executable,
            Submitted,
        };

        [[nodiscard]] auto RequireRecording(const char* operation) const -> Result<void>;
        [[nodiscard]] auto RequireRendering(const char* operation) const -> Result<void>;
        [[nodiscard]] auto ValidateBoundPipelineForActiveRendering(const char* operation) const
            -> Result<void>;
        void TrackBindGroupUse(BindGroupHandle bindGroup);
        void TrackBufferUse(BufferHandle buffer);
        void TrackTextureUse(TextureHandle texture);
        void TrackPipelineLayoutUse(PipelineHandle pipelineLayout);
        void TrackGraphicsPipelineUse(PipelineHandle pipeline);

        Impl& owner_;
        ID3D12GraphicsCommandList& commandList_;
        std::uint64_t frameSerial_ = 0;
        State state_ = State::Initial;
        Format activeColorAttachmentFormat_ = Format::Undefined;
        Format activeDepthAttachmentFormat_ = Format::Undefined;
        bool activeHasDepth_ = false;
        bool activeExternalTransitions_ = false;
        RenderingAttachmentTarget activeColorTarget_{};
        RenderingAttachmentTarget activeDepthTarget_{};
        ResourceState activeColorFinalState_ = ResourceState::Present;
        ResourceState activeDepthFinalState_ = ResourceState::DepthWrite;
        bool hasBoundGraphicsPipeline_ = false;
        PipelineHandle boundPipeline_{};
        PipelineHandle boundPipelineLayout_{};
        Format boundPipelineColorAttachmentFormat_ = Format::Undefined;
        Format boundPipelineDepthAttachmentFormat_ = Format::Undefined;
        std::uint32_t boundVertexStride_ = 0;
        bool hasBoundVertexBuffer_ = false;
        bool hasBoundIndexBuffer_ = false;
        std::vector<BindGroupHandle> usedBindGroups_;
        std::vector<BufferHandle> usedBuffers_;
        std::vector<TextureHandle> usedTextures_;
        std::vector<PipelineHandle> usedPipelineLayouts_;
        std::vector<PipelineHandle> usedGraphicsPipelines_;
    };

    ~Impl() { Destroy(); }

    [[nodiscard]] auto CreatePresentationTargetRecord(const platform::Window& window,
                                                      const PresentationTargetDesc& desc,
                                                      bool allowPrimary)
        -> Result<PresentationTargetHandle>;
    [[nodiscard]] auto ResolvePresentationRecord(PresentationTargetHandle handle,
                                                 const char* operation)
        -> Result<std::reference_wrapper<D3D12PresentationRecord>>;
    [[nodiscard]] auto ResolvePresentationRecord(PresentationTargetHandle handle,
                                                 const char* operation) const
        -> Result<std::reference_wrapper<const D3D12PresentationRecord>>;
    [[nodiscard]] auto ResolveActivePresentationRecord(PresentationTargetHandle handle,
                                                       const char* operation)
        -> Result<std::reference_wrapper<D3D12PresentationRecord>>;
    [[nodiscard]] auto IsAcquiredInActiveBatch(PresentationTargetHandle handle) const noexcept
        -> bool;
    void ClearActivePresentationBatch() noexcept;

    void Destroy() noexcept {
        if (device_ != nullptr && commandQueue_ != nullptr) {
            auto waitResult = WaitForGpu();
            if (waitResult.IsErr()) {
                DUCT_LOG_ERROR_OBJECT(log::Category{"D3D12"}, waitResult.GetError());
                if (validationDiagnostics_.has_value()) {
                    validationDiagnostics_->RecordInfrastructureFailure(
                        waitResult.GetError().Message());
                }
            }
        }

        currentCommandList_.reset();
        frameExecutor_.Shutdown();
        presentationTargets_.clear();
        commandQueue_.Reset();
        ReleaseAllRegisteredResources();
        auto allocatorReset = gpuAllocator_.Reset();
        if (allocatorReset.IsErr()) {
            DUCT_LOG_ERROR_OBJECT(log::Category{"D3D12"}, allocatorReset.GetError());
            if (validationDiagnostics_.has_value()) {
                validationDiagnostics_->RecordInfrastructureFailure(
                    allocatorReset.GetError().Message());
            }
        }
        descriptorStorage_ = D3D12DescriptorStorage{};
        if (validationDiagnostics_.has_value()) {
            validationDiagnostics_->DrainAndReleaseDeviceMessages();
        }
        device_.Reset();
        adapter_.Reset();
        factory_.Reset();
        if (validationDiagnostics_.has_value()) {
            validationDiagnostics_->FinalizeAfterDeviceTeardown();
        }
    }

    void ReleaseAllRegisteredResources() noexcept {
        registries_.graphicsPipelines.ForEachRecord(
            [](std::uint32_t, D3D12GraphicsPipelineRecord& record) {
                record.pipeline = D3D12GraphicsPipeline{};
            });
        registries_.pipelineLayouts.ForEachRecord(
            [](std::uint32_t, D3D12PipelineLayoutRecord& record) {
                record.rootSignature = D3D12RootSignature{};
                record.rootSignaturePlan = D3D12RootSignaturePlan{};
                record.bindGroupLayouts.clear();
                record.pushConstantRanges.clear();
            });
        registries_.shaderModules.ForEachRecord([](std::uint32_t, D3D12ShaderModuleRecord& record) {
            record.module = D3D12ShaderModule{};
        });
        registries_.buffers.ForEachRecord([this](std::uint32_t, D3D12BufferRecord& record) {
            record.resource.Reset();
            if (record.allocation.IsValid()) {
                gpuAllocator_.Release(record.allocation);
            }
        });
        registries_.textures.ForEachRecord([this](std::uint32_t, D3D12TextureRecord& record) {
            record.resource.Reset();
            record.rtvHeap.Reset();
            record.dsvHeap.Reset();
            record.hasRtv = false;
            record.hasDsv = false;
            if (record.allocation.IsValid()) {
                gpuAllocator_.Release(record.allocation);
            }
        });
        registries_.backingBlocks.ForEachRecord(
            [this](std::uint32_t, D3D12BackingBlockRecord& record) {
                if (record.allocation.IsValid()) {
                    gpuAllocator_.Release(record.allocation);
                }
            });
    }

    [[nodiscard]] auto DeviceLostMessage(const char* operation) const -> std::string {
        std::string message = operation;
        message += ": D3D12 device is lost";
        const auto& lostInfo = deviceLostTracker_.LostInfo();
        if (!lostInfo.message.empty()) {
            message += " (";
            message += lostInfo.message;
            message += ")";
        }
        return message;
    }

    [[nodiscard]] auto SignalFence(const char* operation) -> Result<std::uint64_t> {
        return frameExecutor_.SignalFence(operation);
    }

    [[nodiscard]] auto WaitForFenceValue(std::uint64_t value, const char* operation)
        -> Result<void> {
        return frameExecutor_.WaitForFenceValue(value, operation);
    }

    [[nodiscard]] auto BeginFrameExecution() -> Result<void> {
        auto beginResult = frameExecutor_.BeginFrame();
        if (beginResult.IsOk()) {
            ReleaseCompletedRetirements();
        }
        return beginResult;
    }

    [[nodiscard]] auto WaitForGpu() -> Result<void> {
        auto waitResult = frameExecutor_.WaitForGpu();
        if (waitResult.IsOk()) {
            ReleaseCompletedRetirements();
        }
        return waitResult;
    }

    [[nodiscard]] auto WaitForFrameCompletion(FrameResourceContext context) -> Result<void> {
        auto waitResult = frameExecutor_.WaitForFrameCompletion(context);
        if (waitResult.IsOk()) {
            ReleaseCompletedRetirements();
        }
        return waitResult;
    }

    [[nodiscard]] auto IsFrameInProgress() const noexcept -> bool {
        return frameExecutor_.IsFrameInProgress();
    }

    [[nodiscard]] auto FrameSerial() const noexcept -> std::uint64_t {
        return frameExecutor_.FrameSerial();
    }

    void EndFrameAfterFailure() noexcept {
        currentCommandList_.reset();
        frameExecutor_.EndFrameAfterFailure();
    }

    void AbortCurrentFrame() noexcept {
        currentCommandList_.reset();
        frameExecutor_.AbortFrame();
    }

    void CompleteSubmittedFrame() noexcept {
        currentCommandList_.reset();
        frameExecutor_.CompleteSubmittedFrame();
        ClearActivePresentationBatch();
    }

    [[nodiscard]] auto BeginInternalCopyCommandList(const char* operation)
        -> Result<D3D12InternalCopyCommandList> {
        return frameExecutor_.BeginInternalCopyCommandList(operation);
    }

    [[nodiscard]] auto SubmitAndWaitInternalCopy(D3D12InternalCopyCommandList& command,
                                                 const char* operation) -> Result<void> {
        auto submitResult = frameExecutor_.SubmitAndWaitInternalCopy(command, operation);
        if (submitResult.IsOk()) {
            ReleaseCompletedRetirements();
        }
        return submitResult;
    }

    [[nodiscard]] auto RefreshCompletedGpuProgress() noexcept -> GpuProgressValue {
        return frameExecutor_.RefreshCompletedGpuProgress();
    }

    void ReleaseBufferResources(D3D12BufferRecord& record) noexcept {
        record.resource.Reset();
        if (record.allocation.IsValid()) {
            gpuAllocator_.Release(record.allocation);
        }
        if (record.backingBlock.IsValid()) {
            auto backing =
                registries_.backingBlocks.Lookup(record.backingBlock, "ReleaseBuffer backing");
            if (backing.IsOk()) {
                D3D12BackingBlockRecord& backingRecord = backing.Unwrap().get();
                auto release = ReleaseD3D12PlacedResourceBackingReference(backingRecord,
                                                                          "ReleaseBuffer backing");
                if (release.IsErr()) {
                    DUCT_LOG_ERROR_OBJECT(log::Category{"D3D12"}, release.GetError());
                    DUCT_ASSERT(false,
                                "D3D12 placed resource backing live count invariant violated");
                }
            } else {
                DUCT_LOG_ERROR_OBJECT(log::Category{"D3D12"}, backing.GetError());
                DUCT_ASSERT(false, "D3D12 placed resource backing lookup invariant violated");
            }
            record.backingBlock.Reset();
        }
    }

    void ReleaseTextureResources(D3D12TextureRecord& record) noexcept {
        record.rtvHeap.Reset();
        record.dsvHeap.Reset();
        record.hasRtv = false;
        record.hasDsv = false;
        record.resource.Reset();
        if (record.allocation.IsValid()) {
            gpuAllocator_.Release(record.allocation);
        }
        if (record.backingBlock.IsValid()) {
            auto backing =
                registries_.backingBlocks.Lookup(record.backingBlock, "ReleaseTexture backing");
            if (backing.IsOk()) {
                D3D12BackingBlockRecord& backingRecord = backing.Unwrap().get();
                auto release = ReleaseD3D12PlacedResourceBackingReference(backingRecord,
                                                                          "ReleaseTexture backing");
                if (release.IsErr()) {
                    DUCT_LOG_ERROR_OBJECT(log::Category{"D3D12"}, release.GetError());
                    DUCT_ASSERT(false,
                                "D3D12 placed resource backing live count invariant violated");
                }
            } else {
                DUCT_LOG_ERROR_OBJECT(log::Category{"D3D12"}, backing.GetError());
                DUCT_ASSERT(false, "D3D12 placed resource backing lookup invariant violated");
            }
            record.backingBlock.Reset();
        }
    }

    void ReleaseCompletedResourceRetirements() noexcept {
        const GpuProgressValue completed = RefreshCompletedGpuProgress();
        if (!completed.IsValid()) {
            return;
        }
        registries_.buffers.ForEachRecord(
            [this, completed](std::uint32_t, D3D12BufferRecord& record) {
                if (record.state == D3D12RegistryRecordState::Retired &&
                    !(record.retireProgress > completed)) {
                    ReleaseBufferResources(record);
                }
            });
        registries_.textures.ForEachRecord(
            [this, completed](std::uint32_t, D3D12TextureRecord& record) {
                if (record.state == D3D12RegistryRecordState::Retired &&
                    !(record.retireProgress > completed)) {
                    ReleaseTextureResources(record);
                }
            });
        registries_.pipelineLayouts.ForEachRecord(
            [completed](std::uint32_t, D3D12PipelineLayoutRecord& record) {
                if (record.state == D3D12RegistryRecordState::Retired &&
                    !(record.retireProgress > completed)) {
                    record.bindGroupLayouts.clear();
                    record.pushConstantRanges.clear();
                    record.rootSignature = D3D12RootSignature{};
                    record.rootSignaturePlan = D3D12RootSignaturePlan{};
                }
            });
        registries_.graphicsPipelines.ForEachRecord(
            [completed](std::uint32_t, D3D12GraphicsPipelineRecord& record) {
                if (record.state == D3D12RegistryRecordState::Retired &&
                    !(record.retireProgress > completed)) {
                    record.pipeline = D3D12GraphicsPipeline{};
                    record.vertexShader.Reset();
                    record.fragmentShader.Reset();
                    record.pipelineLayout.Reset();
                }
            });
        registries_.buffers.ReleaseRetired(completed);
        registries_.textures.ReleaseRetired(completed);
        registries_.pipelineLayouts.ReleaseRetired(completed);
        registries_.graphicsPipelines.ReleaseRetired(completed);
    }

    void ReleaseCompletedDescriptorRetirements() noexcept {
        const GpuProgressValue completed = RefreshCompletedGpuProgress();
        if (!completed.IsValid()) {
            return;
        }
        descriptorStorage_.ReleaseCompleted(completed.value);
        registries_.bindGroups.ReleaseRetired(completed);
    }

    void ReleaseCompletedRetirements() noexcept {
        ReleaseCompletedResourceRetirements();
        ReleaseCompletedDescriptorRetirements();
    }

    [[nodiscard]] auto ReleaseDescriptor(D3D12DescriptorAllocation allocation,
                                         GpuProgressValue lastUseProgress, const char* operation)
        -> Result<void> {
        auto release = lastUseProgress.IsValid()
                           ? descriptorStorage_.Retire(allocation, lastUseProgress.value)
                           : descriptorStorage_.ReleaseUnreferenced(allocation);
        if (release.IsErr()) {
            return duct::PropagateError(
                std::move(release).TakeError(),
                std::string(operation != nullptr ? operation : "D3D12 descriptor release"));
        }
        return Result<void>::Ok();
    }

    [[nodiscard]] auto ReleaseBindGroupDescriptors(D3D12BindGroupRecord& record,
                                                   const char* operation) -> Result<void> {
        for (auto& descriptor : record.descriptors) {
            if (descriptor.hasView) {
                auto release =
                    ReleaseDescriptor(descriptor.view, record.lastUseProgress, operation);
                if (release.IsErr()) {
                    return release;
                }
                descriptor.hasView = false;
            }
            if (descriptor.hasSampler) {
                auto release =
                    ReleaseDescriptor(descriptor.sampler, record.lastUseProgress, operation);
                if (release.IsErr()) {
                    return release;
                }
                descriptor.hasSampler = false;
            }
            descriptor.bufferHandle.Reset();
            descriptor.textureHandle.Reset();
            descriptor.samplerHandle.Reset();
        }
        record.descriptors.clear();
        return Result<void>::Ok();
    }

    [[nodiscard]] auto CreateTextureAttachmentViews(D3D12TextureRecord& record) -> Result<void> {
        if (HasAnyFlag(record.info.usage, TextureUsage::ColorAttachment)) {
            D3D12_DESCRIPTOR_HEAP_DESC heapDesc{};
            heapDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
            heapDesc.NumDescriptors = 1;
            HRESULT result = device_->CreateDescriptorHeap(
                &heapDesc, IID_PPV_ARGS(record.rtvHeap.GetAddressOf()));
            if (FAILED(result)) {
                return Result<void>::Err(MakeD3D12Error(deviceLostTracker_,
                                                        "ID3D12Device::CreateDescriptorHeap(RTV)",
                                                        result, device_.Get()));
            }
            record.rtv = record.rtvHeap->GetCPUDescriptorHandleForHeapStart();
            device_->CreateRenderTargetView(record.resource.Get(), nullptr, record.rtv);
            record.hasRtv = true;
        }

        if (HasAnyFlag(record.info.usage, TextureUsage::DepthStencilAttachment)) {
            D3D12_DESCRIPTOR_HEAP_DESC heapDesc{};
            heapDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_DSV;
            heapDesc.NumDescriptors = 2;
            HRESULT result = device_->CreateDescriptorHeap(
                &heapDesc, IID_PPV_ARGS(record.dsvHeap.GetAddressOf()));
            if (FAILED(result)) {
                return Result<void>::Err(MakeD3D12Error(deviceLostTracker_,
                                                        "ID3D12Device::CreateDescriptorHeap(DSV)",
                                                        result, device_.Get()));
            }
            record.dsv = record.dsvHeap->GetCPUDescriptorHandleForHeapStart();
            record.readOnlyDsv = record.dsv;
            record.readOnlyDsv.ptr +=
                device_->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_DSV);

            D3D12_DEPTH_STENCIL_VIEW_DESC dsv{};
            dsv.Format = ToD3D12CopyFormat(record.info.format);
            dsv.ViewDimension = D3D12_DSV_DIMENSION_TEXTURE2D;
            dsv.Flags = D3D12_DSV_FLAG_NONE;
            dsv.Texture2D.MipSlice = 0;
            device_->CreateDepthStencilView(record.resource.Get(), &dsv, record.dsv);

            D3D12_DEPTH_STENCIL_VIEW_DESC readOnlyDsv = dsv;
            readOnlyDsv.Flags = D3D12_DSV_FLAG_READ_ONLY_DEPTH;
            device_->CreateDepthStencilView(record.resource.Get(), &readOnlyDsv,
                                            record.readOnlyDsv);
            record.hasDsv = true;
        }

        return Result<void>::Ok();
    }

    ComPtr<IDXGIFactory6> factory_;
    ComPtr<IDXGIAdapter1> adapter_;
    ComPtr<ID3D12Device> device_;
    ComPtr<ID3D12CommandQueue> commandQueue_;
    std::vector<D3D12PresentationRecord> presentationTargets_;
    ::duct::rhi::detail::BackendPresentationTargetRegistry presentationTargetRegistry_;
    std::optional<::duct::rhi::detail::BackendPresentationResourceRetirementTracker>
        presentationRetirementTracker_;
    std::vector<D3D12PresentationRetirementRecord> presentationRetirementRecords_;
    PresentationTargetHandle primaryPresentationTarget_{};
    std::vector<PresentationTargetHandle> activePresentationTargets_;
    std::uint64_t activePresentationBatchSerial_ = 0;
    std::uint64_t nextPresentationBatchSerial_ = 1;
    std::uint32_t presentationBufferCount_ = 0;
    D3D12FrameExecutor frameExecutor_;
    std::unique_ptr<D3D12CommandList> currentCommandList_;

    D3D12GpuAllocator gpuAllocator_{};
    D3D12ResourceRegistries registries_{};
    D3D12DescriptorStorage descriptorStorage_{};
    std::optional<D3D12ValidationDiagnosticsSession> validationDiagnostics_{};

    bool enableDebugLabels_ = true;

    RHIFeatureProfile featureProfile_{};
    D3D12BackendCapabilitySnapshot capabilities_{};
    D3D12DeviceLostTracker deviceLostTracker_;
};

auto D3D12Device::Impl::CreatePresentationTargetRecord(const platform::Window& window,
                                                       const PresentationTargetDesc& desc,
                                                       bool allowPrimary)
    -> Result<PresentationTargetHandle> {
    if (desc.pacingRole == PresentationPacingRole::PrimaryFramePacer && !allowPrimary) {
        return Result<PresentationTargetHandle>::Err(
            ErrorCode::InvalidData,
            "CreatePresentationTarget accepts only Follower; the primary is factory-owned",
            ErrorSubsystem::Rendering);
    }

    auto reserved = presentationTargetRegistry_.ReserveCreation(
        window.Id(), ToBackendPacingRole(desc.pacingRole), desc.debugName);
    if (reserved.IsErr()) {
        return Result<PresentationTargetHandle>::Err(std::move(reserved).TakeError());
    }
    const auto backendHandle = reserved.Unwrap();
    const auto publicHandle = ToPublicTarget(backendHandle);

    auto rollback = [&](Error root) -> Result<PresentationTargetHandle> {
        auto rolledBack = presentationTargetRegistry_.RollbackCreation(backendHandle);
        if (rolledBack.IsErr()) {
            root = std::move(root).WithRelated(
                std::move(rolledBack).TakeError().WithContext("rolling back target identity"));
        }
        return Result<PresentationTargetHandle>::Err(std::move(root));
    };

    auto hwnd = GetWin32Hwnd(window);
    if (hwnd.IsErr()) {
        return rollback(std::move(hwnd).TakeError());
    }
    auto framebufferSize = window.GetFramebufferSize();
    if (framebufferSize.IsErr()) {
        return rollback(std::move(framebufferSize).TakeError());
    }
    const auto [width, height] = framebufferSize.Unwrap();
    if (width == 0 || height == 0) {
        return rollback(Error(ErrorCode::SwapchainCreationFailed,
                              "Cannot create a D3D12 presentation target at zero extent",
                              ErrorSubsystem::Rendering));
    }

    auto nativeTarget = D3D12PresentationTarget::Create({
        .factory = factory_.Get(),
        .device = device_.Get(),
        .commandQueue = commandQueue_.Get(),
        .deviceLostTracker = &deviceLostTracker_,
        .hwnd = hwnd.Unwrap(),
        .width = width,
        .height = height,
        .bufferCount = presentationBufferCount_,
        .preferredPresentMode = desc.preferredPresentMode,
        .enableDebugLabels = enableDebugLabels_,
    });
    if (nativeTarget.IsErr()) {
        return rollback(std::move(nativeTarget).TakeError());
    }

    if (presentationTargets_.size() <= publicHandle.index) {
        presentationTargets_.resize(static_cast<std::size_t>(publicHandle.index) + 1U);
    }
    presentationTargets_[publicHandle.index] = D3D12PresentationRecord{
        .target = std::move(nativeTarget).Unwrap(),
        .transferSource = desc.transferSource,
    };

    auto committed = presentationTargetRegistry_.CommitCreation(backendHandle);
    if (committed.IsErr()) {
        presentationTargets_[publicHandle.index] = {};
        return rollback(std::move(committed).TakeError());
    }
    if (desc.pacingRole == PresentationPacingRole::PrimaryFramePacer) {
        primaryPresentationTarget_ = publicHandle;
    }
    return Result<PresentationTargetHandle>::Ok(publicHandle);
}

auto D3D12Device::Impl::ResolvePresentationRecord(PresentationTargetHandle handle,
                                                  const char* operation)
    -> Result<std::reference_wrapper<D3D12PresentationRecord>> {
    auto identity = presentationTargetRegistry_.ResolveLive(ToBackendTarget(handle), operation);
    if (identity.IsErr()) {
        return Result<std::reference_wrapper<D3D12PresentationRecord>>::Err(
            std::move(identity).TakeError());
    }
    if (handle.index >= presentationTargets_.size() ||
        presentationTargets_[handle.index].target == nullptr) {
        return Result<std::reference_wrapper<D3D12PresentationRecord>>::Err(
            ErrorCode::InvalidState,
            std::string(operation) + ": presentation identity has no native D3D12 target",
            ErrorSubsystem::Rendering);
    }
    return Result<std::reference_wrapper<D3D12PresentationRecord>>::Ok(
        std::ref(presentationTargets_[handle.index]));
}

auto D3D12Device::Impl::ResolvePresentationRecord(PresentationTargetHandle handle,
                                                  const char* operation) const
    -> Result<std::reference_wrapper<const D3D12PresentationRecord>> {
    auto identity = presentationTargetRegistry_.ResolveLive(ToBackendTarget(handle), operation);
    if (identity.IsErr()) {
        return Result<std::reference_wrapper<const D3D12PresentationRecord>>::Err(
            std::move(identity).TakeError());
    }
    if (handle.index >= presentationTargets_.size() ||
        presentationTargets_[handle.index].target == nullptr) {
        return Result<std::reference_wrapper<const D3D12PresentationRecord>>::Err(
            ErrorCode::InvalidState,
            std::string(operation) + ": presentation identity has no native D3D12 target",
            ErrorSubsystem::Rendering);
    }
    return Result<std::reference_wrapper<const D3D12PresentationRecord>>::Ok(
        std::cref(presentationTargets_[handle.index]));
}

auto D3D12Device::Impl::ResolveActivePresentationRecord(PresentationTargetHandle handle,
                                                        const char* operation)
    -> Result<std::reference_wrapper<D3D12PresentationRecord>> {
    if (!IsAcquiredInActiveBatch(handle)) {
        return Result<std::reference_wrapper<D3D12PresentationRecord>>::Err(
            ErrorCode::InvalidState,
            std::string(operation) + ": target was not acquired by the active batch",
            ErrorSubsystem::Rendering);
    }
    return ResolvePresentationRecord(handle, operation);
}

auto D3D12Device::Impl::IsAcquiredInActiveBatch(PresentationTargetHandle handle) const noexcept
    -> bool {
    return activePresentationBatchSerial_ != 0 &&
           std::find(activePresentationTargets_.begin(), activePresentationTargets_.end(),
                     handle) != activePresentationTargets_.end();
}

void D3D12Device::Impl::ClearActivePresentationBatch() noexcept {
    activePresentationTargets_.clear();
    activePresentationBatchSerial_ = 0;
}

auto D3D12Device::Impl::D3D12CommandList::RequireRecording(const char* operation) const
    -> Result<void> {
    if (state_ == State::Recording || state_ == State::InRendering) {
        return Result<void>::Ok();
    }
    return Result<void>::Err(ErrorCode::InvalidState,
                             std::string(operation) + ": command list not recording",
                             duct::ErrorSubsystem::Rendering);
}

auto D3D12Device::Impl::D3D12CommandList::RequireRendering(const char* operation) const
    -> Result<void> {
    if (state_ == State::InRendering) {
        return Result<void>::Ok();
    }
    if (state_ != State::Recording) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 std::string(operation) + ": command list not recording",
                                 duct::ErrorSubsystem::Rendering);
    }
    return Result<void>::Err(ErrorCode::InvalidData,
                             std::string(operation) + " requires an active rendering pass",
                             duct::ErrorSubsystem::Rendering);
}

auto D3D12Device::Impl::D3D12CommandList::ValidateBoundPipelineForActiveRendering(
    const char* operation) const -> Result<void> {
    if (!hasBoundGraphicsPipeline_) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 std::string(operation) + " requires a graphics pipeline bound",
                                 duct::ErrorSubsystem::Rendering);
    }
    return ValidateD3D12RenderingPipelineCompatibility(
        activeColorAttachmentFormat_, activeHasDepth_, activeDepthAttachmentFormat_,
        boundPipelineColorAttachmentFormat_, boundPipelineDepthAttachmentFormat_);
}

void D3D12Device::Impl::D3D12CommandList::TrackBindGroupUse(BindGroupHandle bindGroup) {
    if (std::find(usedBindGroups_.begin(), usedBindGroups_.end(), bindGroup) ==
        usedBindGroups_.end()) {
        usedBindGroups_.push_back(bindGroup);
    }
}

void D3D12Device::Impl::D3D12CommandList::TrackBufferUse(BufferHandle buffer) {
    if (std::find(usedBuffers_.begin(), usedBuffers_.end(), buffer) == usedBuffers_.end()) {
        usedBuffers_.push_back(buffer);
    }
}

void D3D12Device::Impl::D3D12CommandList::TrackTextureUse(TextureHandle texture) {
    if (std::find(usedTextures_.begin(), usedTextures_.end(), texture) == usedTextures_.end()) {
        usedTextures_.push_back(texture);
    }
}

void D3D12Device::Impl::D3D12CommandList::TrackPipelineLayoutUse(PipelineHandle pipelineLayout) {
    if (std::find(usedPipelineLayouts_.begin(), usedPipelineLayouts_.end(), pipelineLayout) ==
        usedPipelineLayouts_.end()) {
        usedPipelineLayouts_.push_back(pipelineLayout);
    }
}

void D3D12Device::Impl::D3D12CommandList::TrackGraphicsPipelineUse(PipelineHandle pipeline) {
    if (std::find(usedGraphicsPipelines_.begin(), usedGraphicsPipelines_.end(), pipeline) ==
        usedGraphicsPipelines_.end()) {
        usedGraphicsPipelines_.push_back(pipeline);
    }
}

auto D3D12Device::Impl::D3D12CommandList::Begin() -> Result<void> {
    if (state_ != State::Initial) {
        return Result<void>::Err(ErrorCode::InvalidState, "Command list already begun",
                                 duct::ErrorSubsystem::Rendering);
    }

    activeColorAttachmentFormat_ = Format::Undefined;
    activeDepthAttachmentFormat_ = Format::Undefined;
    activeHasDepth_ = false;
    activeExternalTransitions_ = false;
    activeColorTarget_ = {};
    activeDepthTarget_ = {};
    activeColorFinalState_ = ResourceState::Present;
    activeDepthFinalState_ = ResourceState::DepthWrite;
    hasBoundGraphicsPipeline_ = false;
    boundPipeline_.Reset();
    boundPipelineLayout_.Reset();
    boundPipelineColorAttachmentFormat_ = Format::Undefined;
    boundPipelineDepthAttachmentFormat_ = Format::Undefined;
    boundVertexStride_ = 0;
    hasBoundVertexBuffer_ = false;
    hasBoundIndexBuffer_ = false;
    usedBindGroups_.clear();
    usedBuffers_.clear();
    usedTextures_.clear();
    usedPipelineLayouts_.clear();
    usedGraphicsPipelines_.clear();
    state_ = State::Recording;
    return Result<void>::Ok();
}

auto D3D12Device::Impl::D3D12CommandList::End() -> Result<void> {
    if (state_ == State::InRendering) {
        return Result<void>::Err(ErrorCode::InvalidState, "Must call EndRendering before End",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (state_ != State::Recording) {
        return Result<void>::Err(ErrorCode::InvalidState, "Command list not recording",
                                 duct::ErrorSubsystem::Rendering);
    }
    state_ = State::Executable;
    return Result<void>::Ok();
}

auto D3D12Device::Impl::D3D12CommandList::BeginRendering(const RenderingInfo& info)
    -> Result<void> {
    if (state_ != State::Recording) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 state_ == State::InRendering ? "Already in rendering pass"
                                                              : "Command list not recording",
                                 duct::ErrorSubsystem::Rendering);
    }
    auto validation = ValidateD3D12RenderingInfo(info);
    if (validation.IsErr()) {
        return validation;
    }

    ID3D12Resource* colorResource = nullptr;
    D3D12_CPU_DESCRIPTOR_HANDLE rtv{};
    D3D12_RESOURCE_STATES colorFinalNative = D3D12_RESOURCE_STATE_PRESENT;
    D3D12TextureRecord* colorTextureRecord = nullptr;

    if (info.colorAttachment.target.kind == RenderingAttachmentTargetKind::PresentationTarget) {
        auto targetRecord = owner_.ResolveActivePresentationRecord(
            info.colorAttachment.target.presentationTarget, "BeginRendering");
        if (targetRecord.IsErr()) {
            return Result<void>::Err(std::move(targetRecord).TakeError());
        }
        const D3D12PresentationTarget* target = targetRecord.Unwrap().get().target.get();
        if (info.colorAttachment.finalState != ResourceState::Present) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "BeginRendering: presentation target must end in Present",
                                     duct::ErrorSubsystem::Rendering);
        }
        if (info.colorAttachment.format != target->GetFormat()) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "BeginRendering: presentation target format does not match attachment format",
                ErrorSubsystem::Rendering);
        }
        if (info.renderWidth > target->GetWidth() || info.renderHeight > target->GetHeight()) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "BeginRendering: render extent exceeds presentation extent",
                                     duct::ErrorSubsystem::Rendering);
        }
        colorResource = target->GetCurrentBackBuffer();
        if (colorResource == nullptr) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "BeginRendering: presentation back buffer is not available",
                                     duct::ErrorSubsystem::Rendering);
        }
        rtv = target->GetCurrentRtv();
        if (rtv.ptr == 0) {
            return Result<void>::Err(ErrorCode::InvalidState,
                                     "BeginRendering: presentation target RTV is unavailable",
                                     duct::ErrorSubsystem::Rendering);
        }
    } else {
        auto textureResult = owner_.registries_.textures.Lookup(info.colorAttachment.target.texture,
                                                                "BeginRendering color texture");
        if (textureResult.IsErr()) {
            return duct::PropagateError(std::move(textureResult).TakeError(), "BeginRendering");
        }
        D3D12TextureRecord& texture = textureResult.Unwrap().get();
        if (!HasAnyFlag(texture.info.usage, TextureUsage::ColorAttachment)) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "BeginRendering: texture target must have ColorAttachment usage",
                duct::ErrorSubsystem::Rendering);
        }
        if (texture.info.format != info.colorAttachment.format) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "BeginRendering: texture target format does not match attachment format",
                duct::ErrorSubsystem::Rendering);
        }
        if (info.renderWidth > texture.info.width || info.renderHeight > texture.info.height) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "BeginRendering: render extent exceeds texture extent",
                                     duct::ErrorSubsystem::Rendering);
        }
        if (!texture.hasRtv) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "BeginRendering: texture target has no D3D12 RTV owner",
                                     duct::ErrorSubsystem::Rendering);
        }
        auto finalNative = ToD3D12TextureState(info.colorAttachment.finalState);
        if (finalNative.IsErr()) {
            return duct::PropagateError(std::move(finalNative).TakeError(), "BeginRendering");
        }
        colorFinalNative = finalNative.Unwrap();
        colorResource = texture.resource.Get();
        rtv = texture.rtv;
        colorTextureRecord = &texture;
        TrackTextureUse(info.colorAttachment.target.texture);
    }

    D3D12_CPU_DESCRIPTOR_HANDLE dsv{};
    D3D12_CPU_DESCRIPTOR_HANDLE* dsvPtr = nullptr;
    D3D12TextureRecord* depthTextureRecord = nullptr;
    D3D12_RESOURCE_STATES depthRenderingNative = D3D12_RESOURCE_STATE_DEPTH_WRITE;
    D3D12_RESOURCE_STATES depthFinalNative = D3D12_RESOURCE_STATE_DEPTH_WRITE;
    if (info.hasDepth) {
        auto depthResult = owner_.registries_.textures.Lookup(info.depthAttachment.target.texture,
                                                              "BeginRendering depth texture");
        if (depthResult.IsErr()) {
            return duct::PropagateError(std::move(depthResult).TakeError(), "BeginRendering");
        }
        D3D12TextureRecord& depthTexture = depthResult.Unwrap().get();
        auto depthValidation = ValidateD3D12DepthAttachment(info, depthTexture.info);
        if (depthValidation.IsErr()) {
            return depthValidation;
        }
        if (!depthTexture.hasDsv) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "BeginRendering: depth texture has no D3D12 DSV owner",
                                     duct::ErrorSubsystem::Rendering);
        }
        auto finalNative = ToD3D12TextureState(info.depthAttachment.finalState);
        if (finalNative.IsErr()) {
            return duct::PropagateError(std::move(finalNative).TakeError(), "BeginRendering");
        }
        depthFinalNative = finalNative.Unwrap();
        depthRenderingNative = info.depthAttachment.finalState == ResourceState::DepthRead
                                   ? D3D12_RESOURCE_STATE_DEPTH_READ
                                   : D3D12_RESOURCE_STATE_DEPTH_WRITE;
        dsv = info.depthAttachment.finalState == ResourceState::DepthRead ? depthTexture.readOnlyDsv
                                                                          : depthTexture.dsv;
        dsvPtr = &dsv;
        depthTextureRecord = &depthTexture;
        TrackTextureUse(info.depthAttachment.target.texture);
    }

    std::vector<D3D12_RESOURCE_BARRIER> barriers;
    if (info.transitionPolicy == RenderingTransitionPolicy::Automatic) {
        if (info.colorAttachment.target.kind == RenderingAttachmentTargetKind::PresentationTarget) {
            AddTransitionBarrier(barriers, colorResource, D3D12_RESOURCE_STATE_PRESENT,
                                 D3D12_RESOURCE_STATE_RENDER_TARGET);
        } else {
            AddTransitionBarrier(barriers, colorResource, colorTextureRecord->nativeState,
                                 D3D12_RESOURCE_STATE_RENDER_TARGET);
        }
        if (depthTextureRecord != nullptr) {
            AddTransitionBarrier(barriers, depthTextureRecord->resource.Get(),
                                 depthTextureRecord->nativeState, depthRenderingNative);
        }
    }
    if (!barriers.empty()) {
        commandList_.ResourceBarrier(static_cast<UINT>(barriers.size()), barriers.data());
    }

    // D3D12's legacy render-target API has no load-op parameter. Explicitly discard attachment
    // contents after entering the renderable state so LoadOp::DontCare has the same observable
    // contract as Vulkan dynamic rendering and so CREATE_NOT_ZEROED resources become valid inputs
    // to a subsequent full render-pass overwrite.
    if (info.colorAttachment.loadOp == LoadOp::DontCare) {
        commandList_.DiscardResource(colorResource, nullptr);
    }
    if (depthTextureRecord != nullptr && info.depthAttachment.loadOp == LoadOp::DontCare) {
        commandList_.DiscardResource(depthTextureRecord->resource.Get(), nullptr);
    }

    if (info.transitionPolicy == RenderingTransitionPolicy::Automatic) {
        if (colorTextureRecord != nullptr) {
            colorTextureRecord->currentState = ResourceState::ColorAttachment;
            colorTextureRecord->nativeState = D3D12_RESOURCE_STATE_RENDER_TARGET;
        }
        if (depthTextureRecord != nullptr) {
            depthTextureRecord->currentState = info.depthAttachment.finalState;
            depthTextureRecord->nativeState = depthRenderingNative;
        }
    }

    commandList_.OMSetRenderTargets(1, &rtv, FALSE, dsvPtr);
    if (info.colorAttachment.loadOp == LoadOp::Clear) {
        const std::array<float, 4> clearColor{
            info.colorAttachment.clearColor.r,
            info.colorAttachment.clearColor.g,
            info.colorAttachment.clearColor.b,
            info.colorAttachment.clearColor.a,
        };
        commandList_.ClearRenderTargetView(rtv, clearColor.data(), 0, nullptr);
    }
    if (info.hasDepth && info.depthAttachment.loadOp == LoadOp::Clear) {
        commandList_.ClearDepthStencilView(dsv, D3D12_CLEAR_FLAG_DEPTH,
                                           info.depthAttachment.clearDepth, 0, 0, nullptr);
    }

    activeColorAttachmentFormat_ = info.colorAttachment.format;
    activeDepthAttachmentFormat_ = info.hasDepth ? info.depthAttachment.format : Format::Undefined;
    activeHasDepth_ = info.hasDepth;
    activeExternalTransitions_ = info.transitionPolicy == RenderingTransitionPolicy::External;
    activeColorTarget_ = info.colorAttachment.target;
    activeDepthTarget_ = info.depthAttachment.target;
    activeColorFinalState_ = info.colorAttachment.finalState;
    activeDepthFinalState_ = info.depthAttachment.finalState;
    state_ = State::InRendering;
    (void)colorFinalNative;
    (void)depthFinalNative;
    return Result<void>::Ok();
}

auto D3D12Device::Impl::D3D12CommandList::EndRendering() -> Result<void> {
    if (state_ != State::InRendering) {
        return Result<void>::Err(ErrorCode::InvalidState, "Not in rendering pass",
                                 duct::ErrorSubsystem::Rendering);
    }

    std::vector<D3D12_RESOURCE_BARRIER> barriers;
    if (!activeExternalTransitions_) {
        if (activeColorTarget_.kind == RenderingAttachmentTargetKind::PresentationTarget) {
            auto targetRecord = owner_.ResolveActivePresentationRecord(
                activeColorTarget_.presentationTarget, "EndRendering");
            if (targetRecord.IsErr()) {
                return Result<void>::Err(std::move(targetRecord).TakeError());
            }
            ID3D12Resource* backBuffer = targetRecord.Unwrap().get().target->GetCurrentBackBuffer();
            DUCT_ASSERT(backBuffer != nullptr,
                        "Active D3D12 presentation target must retain its back buffer");
            AddTransitionBarrier(barriers, backBuffer, D3D12_RESOURCE_STATE_RENDER_TARGET,
                                 D3D12_RESOURCE_STATE_PRESENT);
        } else {
            auto colorRecordResult = owner_.registries_.textures.Lookup(
                activeColorTarget_.texture, "EndRendering color texture");
            if (colorRecordResult.IsErr()) {
                return duct::PropagateError(std::move(colorRecordResult).TakeError(),
                                            "EndRendering");
            }
            D3D12TextureRecord& colorRecord = colorRecordResult.Unwrap().get();
            auto finalNative = ToD3D12TextureState(activeColorFinalState_);
            if (finalNative.IsErr()) {
                return duct::PropagateError(std::move(finalNative).TakeError(), "EndRendering");
            }
            AddTransitionBarrier(barriers, colorRecord.resource.Get(), colorRecord.nativeState,
                                 finalNative.Unwrap());
            colorRecord.currentState = activeColorFinalState_;
            colorRecord.nativeState = finalNative.Unwrap();
        }
        if (activeHasDepth_) {
            auto depthRecordResult = owner_.registries_.textures.Lookup(
                activeDepthTarget_.texture, "EndRendering depth texture");
            if (depthRecordResult.IsErr()) {
                return duct::PropagateError(std::move(depthRecordResult).TakeError(),
                                            "EndRendering");
            }
            D3D12TextureRecord& depthRecord = depthRecordResult.Unwrap().get();
            auto finalNative = ToD3D12TextureState(activeDepthFinalState_);
            if (finalNative.IsErr()) {
                return duct::PropagateError(std::move(finalNative).TakeError(), "EndRendering");
            }
            AddTransitionBarrier(barriers, depthRecord.resource.Get(), depthRecord.nativeState,
                                 finalNative.Unwrap());
            depthRecord.currentState = activeDepthFinalState_;
            depthRecord.nativeState = finalNative.Unwrap();
        }
    }
    if (!barriers.empty()) {
        commandList_.ResourceBarrier(static_cast<UINT>(barriers.size()), barriers.data());
    }

    activeColorAttachmentFormat_ = Format::Undefined;
    activeDepthAttachmentFormat_ = Format::Undefined;
    activeHasDepth_ = false;
    activeExternalTransitions_ = false;
    activeColorTarget_ = {};
    activeDepthTarget_ = {};
    activeColorFinalState_ = ResourceState::Present;
    activeDepthFinalState_ = ResourceState::DepthWrite;
    state_ = State::Recording;
    return Result<void>::Ok();
}

auto D3D12Device::Impl::D3D12CommandList::TransitionResources(
    std::span<const ResourceBarrierDesc> barriers) -> Result<void> {
    auto recording = RequireRecording("TransitionResources");
    if (recording.IsErr()) {
        return recording;
    }
    if (state_ == State::InRendering) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "TransitionResources: cannot transition inside rendering pass",
                                 duct::ErrorSubsystem::Rendering);
    }
    auto validation = ValidateResourceBarrierBatch(barriers);
    if (validation.IsErr()) {
        return validation;
    }

    struct TextureUpdate {
        D3D12TextureRecord* record = nullptr;
        TextureHandle handle{};
        ResourceState state = ResourceState::Undefined;
        D3D12_RESOURCE_STATES nativeState = D3D12_RESOURCE_STATE_COMMON;
    };
    struct BufferUpdate {
        D3D12BufferRecord* record = nullptr;
        BufferHandle handle{};
        ResourceState state = ResourceState::Undefined;
        D3D12_RESOURCE_STATES nativeState = D3D12_RESOURCE_STATE_COMMON;
    };

    std::vector<D3D12_RESOURCE_BARRIER> nativeBarriers;
    nativeBarriers.reserve(barriers.size());
    std::vector<TextureUpdate> textureUpdates;
    std::vector<BufferUpdate> bufferUpdates;

    auto latestTextureState = [&](TextureHandle handle, const D3D12TextureRecord& record) {
        for (auto it = textureUpdates.rbegin(); it != textureUpdates.rend(); ++it) {
            if (it->handle == handle) {
                return std::pair<ResourceState, D3D12_RESOURCE_STATES>{it->state, it->nativeState};
            }
        }
        return std::pair<ResourceState, D3D12_RESOURCE_STATES>{record.currentState,
                                                               record.nativeState};
    };
    auto latestBufferState = [&](BufferHandle handle, const D3D12BufferRecord& record) {
        for (auto it = bufferUpdates.rbegin(); it != bufferUpdates.rend(); ++it) {
            if (it->handle == handle) {
                return std::pair<ResourceState, D3D12_RESOURCE_STATES>{it->state, it->nativeState};
            }
        }
        return std::pair<ResourceState, D3D12_RESOURCE_STATES>{record.currentState,
                                                               record.nativeState};
    };

    for (const ResourceBarrierDesc& barrier : barriers) {
        switch (barrier.kind) {
        case ResourceBarrierKind::Texture: {
            auto beforeNative = ToD3D12TextureState(barrier.before);
            if (beforeNative.IsErr()) {
                return duct::PropagateError(std::move(beforeNative).TakeError(),
                                            "TransitionResources");
            }
            auto afterNative = ToD3D12TextureState(barrier.after);
            if (afterNative.IsErr()) {
                return duct::PropagateError(std::move(afterNative).TakeError(),
                                            "TransitionResources");
            }
            ID3D12Resource* resource = nullptr;
            if (barrier.texture.kind == RenderingAttachmentTargetKind::PresentationTarget) {
                if (barrier.textureRange.baseMipLevel != 0 ||
                    barrier.textureRange.mipLevelCount != 0 ||
                    barrier.textureRange.baseArrayLayer != 0 ||
                    barrier.textureRange.arrayLayerCount != 0) {
                    return Result<void>::Err(
                        ErrorCode::InvalidData,
                        "TransitionResources: presentation barrier must not specify a texture "
                        "range",
                        duct::ErrorSubsystem::Rendering);
                }
                auto targetRecord = owner_.ResolveActivePresentationRecord(
                    barrier.texture.presentationTarget, "TransitionResources");
                if (targetRecord.IsErr()) {
                    return Result<void>::Err(std::move(targetRecord).TakeError());
                }
                resource = targetRecord.Unwrap().get().target->GetCurrentBackBuffer();
                if (resource == nullptr) {
                    return Result<void>::Err(
                        ErrorCode::InvalidData,
                        "TransitionResources: presentation back buffer is not available",
                        duct::ErrorSubsystem::Rendering);
                }
            } else {
                auto textureResult = owner_.registries_.textures.Lookup(
                    barrier.texture.texture, "TransitionResources texture");
                if (textureResult.IsErr()) {
                    return duct::PropagateError(std::move(textureResult).TakeError(),
                                                "TransitionResources");
                }
                D3D12TextureRecord& texture = textureResult.Unwrap().get();
                auto rangeValidation = ValidateTextureBarrierRange(
                    barrier.textureRange, texture.info, "TransitionResources");
                if (rangeValidation.IsErr()) {
                    return rangeValidation;
                }
                const auto [trackedState, trackedNative] =
                    latestTextureState(barrier.texture.texture, texture);
                if (trackedState != barrier.before || trackedNative != beforeNative.Unwrap()) {
                    return Result<void>::Err(
                        ErrorCode::InvalidData,
                        "TransitionResources: texture before state does not match tracked state",
                        duct::ErrorSubsystem::Rendering);
                }
                resource = texture.resource.Get();
                TrackTextureUse(barrier.texture.texture);
                textureUpdates.push_back(TextureUpdate{
                    .record = &texture,
                    .handle = barrier.texture.texture,
                    .state = barrier.after,
                    .nativeState = afterNative.Unwrap(),
                });
            }
            if (barrier.before == barrier.after && barrier.after == ResourceState::ShaderWrite) {
                D3D12_RESOURCE_BARRIER uav{};
                uav.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
                uav.UAV.pResource = resource;
                nativeBarriers.push_back(uav);
            } else {
                AddTransitionBarrier(nativeBarriers, resource, beforeNative.Unwrap(),
                                     afterNative.Unwrap());
            }
            break;
        }
        case ResourceBarrierKind::Buffer: {
            auto beforeNative = ToD3D12BufferState(barrier.before);
            if (beforeNative.IsErr()) {
                return duct::PropagateError(std::move(beforeNative).TakeError(),
                                            "TransitionResources");
            }
            auto afterNative = ToD3D12BufferState(barrier.after);
            if (afterNative.IsErr()) {
                return duct::PropagateError(std::move(afterNative).TakeError(),
                                            "TransitionResources");
            }
            auto bufferResult =
                owner_.registries_.buffers.Lookup(barrier.buffer, "TransitionResources buffer");
            if (bufferResult.IsErr()) {
                return duct::PropagateError(std::move(bufferResult).TakeError(),
                                            "TransitionResources");
            }
            D3D12BufferRecord& buffer = bufferResult.Unwrap().get();
            TrackBufferUse(barrier.buffer);
            const auto [trackedState, trackedNative] = latestBufferState(barrier.buffer, buffer);
            if (trackedState != barrier.before || trackedNative != beforeNative.Unwrap()) {
                return Result<void>::Err(
                    ErrorCode::InvalidData,
                    "TransitionResources: buffer before state does not match tracked state",
                    duct::ErrorSubsystem::Rendering);
            }
            if ((barrier.before == barrier.after && barrier.after == ResourceState::ShaderWrite) ||
                (barrier.before == barrier.after &&
                 barrier.after == ResourceState::AccelerationStructureScratch)) {
                D3D12_RESOURCE_BARRIER uav{};
                uav.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
                uav.UAV.pResource = buffer.resource.Get();
                nativeBarriers.push_back(uav);
            } else {
                AddTransitionBarrier(nativeBarriers, buffer.resource.Get(), beforeNative.Unwrap(),
                                     afterNative.Unwrap());
            }
            bufferUpdates.push_back(BufferUpdate{
                .record = &buffer,
                .handle = barrier.buffer,
                .state = barrier.after,
                .nativeState = afterNative.Unwrap(),
            });
            break;
        }
        case ResourceBarrierKind::AccelerationStructure:
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "TransitionResources: D3D12 acceleration structure barriers require native AS "
                "resource ownership, which is not available",
                duct::ErrorSubsystem::Rendering);
        case ResourceBarrierKind::Aliasing: {
            // D3D12_RESOURCE_BARRIER_TYPE_ALIASING declares a memory-reuse hazard between two
            // placed resources sharing one heap range. pResourceBefore may be nullptr when the
            // slot is fresh. This barrier does NOT update tracked resource state — the
            // after-resource's state is established by a subsequent TransitionResources call or
            // by the initialization policy (Discard/Clear/FullOverwrite).
            const auto& a = barrier.aliasing;
            ID3D12Resource* resourceBefore = nullptr;
            if (a.before.IsValid()) {
                if (a.before.kind == RhiAliasedResourceKind::Texture) {
                    auto beforeResult = owner_.registries_.textures.Lookup(
                        a.before.texture, "TransitionResources aliasing before texture");
                    if (beforeResult.IsErr()) {
                        return duct::PropagateError(std::move(beforeResult).TakeError(),
                                                    "TransitionResources");
                    }
                    resourceBefore = beforeResult.Unwrap().get().resource.Get();
                } else if (a.before.kind == RhiAliasedResourceKind::Buffer) {
                    auto beforeResult = owner_.registries_.buffers.Lookup(
                        a.before.buffer, "TransitionResources aliasing before buffer");
                    if (beforeResult.IsErr()) {
                        return duct::PropagateError(std::move(beforeResult).TakeError(),
                                                    "TransitionResources");
                    }
                    resourceBefore = beforeResult.Unwrap().get().resource.Get();
                }
            }

            ID3D12Resource* resourceAfter = nullptr;
            if (a.after.kind == RhiAliasedResourceKind::Texture) {
                auto afterResult = owner_.registries_.textures.Lookup(
                    a.after.texture, "TransitionResources aliasing after texture");
                if (afterResult.IsErr()) {
                    return duct::PropagateError(std::move(afterResult).TakeError(),
                                                "TransitionResources");
                }
                resourceAfter = afterResult.Unwrap().get().resource.Get();
            } else if (a.after.kind == RhiAliasedResourceKind::Buffer) {
                auto afterResult = owner_.registries_.buffers.Lookup(
                    a.after.buffer, "TransitionResources aliasing after buffer");
                if (afterResult.IsErr()) {
                    return duct::PropagateError(std::move(afterResult).TakeError(),
                                                "TransitionResources");
                }
                resourceAfter = afterResult.Unwrap().get().resource.Get();
            }

            D3D12_RESOURCE_BARRIER aliasingBarrier{};
            aliasingBarrier.Type = D3D12_RESOURCE_BARRIER_TYPE_ALIASING;
            aliasingBarrier.Aliasing.pResourceBefore = resourceBefore;
            aliasingBarrier.Aliasing.pResourceAfter = resourceAfter;
            nativeBarriers.push_back(aliasingBarrier);
            break;
        }
        }
    }

    if (!nativeBarriers.empty()) {
        commandList_.ResourceBarrier(static_cast<UINT>(nativeBarriers.size()),
                                     nativeBarriers.data());
    }
    for (const TextureUpdate& update : textureUpdates) {
        update.record->currentState = update.state;
        update.record->nativeState = update.nativeState;
    }
    for (const BufferUpdate& update : bufferUpdates) {
        update.record->currentState = update.state;
        update.record->nativeState = update.nativeState;
    }
    return Result<void>::Ok();
}

auto D3D12Device::Impl::D3D12CommandList::CopyTextureRegion(const RenderingAttachmentTarget& source,
                                                            TextureHandle destination,
                                                            const TextureCopyRegion& region)
    -> Result<void> {
    auto recording = RequireRecording("CopyTextureRegion");
    if (recording.IsErr()) {
        return recording;
    }
    auto validation = ValidateTextureCopyRegion(source, destination, region);
    if (validation.IsErr()) {
        return validation;
    }

    auto destinationResult =
        owner_.registries_.textures.Lookup(destination, "CopyTextureRegion destination");
    if (destinationResult.IsErr()) {
        return Result<void>::Err(std::move(destinationResult).TakeError());
    }
    D3D12TextureRecord& destinationRecord = destinationResult.Unwrap().get();
    if (!HasAnyFlag(destinationRecord.info.usage, TextureUsage::TransferDst) ||
        destinationRecord.currentState != ResourceState::CopyDst) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "CopyTextureRegion: destination requires TransferDst usage and CopyDst state",
            duct::ErrorSubsystem::Rendering);
    }

    ID3D12Resource* sourceResource = nullptr;
    TextureInfo sourceInfo{};
    D3D12TextureRecord* sourceRecord = nullptr;
    if (source.kind == RenderingAttachmentTargetKind::PresentationTarget) {
        auto targetRecord =
            owner_.ResolveActivePresentationRecord(source.presentationTarget, "CopyTextureRegion");
        if (targetRecord.IsErr()) {
            return Result<void>::Err(std::move(targetRecord).TakeError());
        }
        auto& presentationRecord = targetRecord.Unwrap().get();
        const D3D12PresentationTarget* target = presentationRecord.target.get();
        sourceResource = target->GetCurrentBackBuffer();
        if (!target->IsInitialized() || sourceResource == nullptr) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "CopyTextureRegion: presentation image is unavailable",
                                     duct::ErrorSubsystem::Rendering);
        }
        if (!presentationRecord.transferSource) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "CopyTextureRegion: presentation target was not created for transfer source use",
                ErrorSubsystem::Rendering);
        }
        sourceInfo = TextureInfo{
            .width = target->GetWidth(),
            .height = target->GetHeight(),
            .depth = 1,
            .mipLevels = 1,
            .arrayLayers = 1,
            .format = target->GetFormat(),
            .dimension = TextureDimension::Texture2D,
            .usage = TextureUsage::TransferSrc,
            .samples = 1,
        };
    } else {
        auto sourceResult =
            owner_.registries_.textures.Lookup(source.texture, "CopyTextureRegion source");
        if (sourceResult.IsErr()) {
            return Result<void>::Err(std::move(sourceResult).TakeError());
        }
        sourceRecord = &sourceResult.Unwrap().get();
        sourceResource = sourceRecord->resource.Get();
        sourceInfo = sourceRecord->info;
        if (!HasAnyFlag(sourceInfo.usage, TextureUsage::TransferSrc) ||
            sourceRecord->currentState != ResourceState::CopySrc) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "CopyTextureRegion: source requires TransferSrc usage and CopySrc state",
                duct::ErrorSubsystem::Rendering);
        }
    }

    if (sourceInfo.format != destinationRecord.info.format || sourceInfo.samples != 1 ||
        destinationRecord.info.samples != 1 ||
        sourceInfo.dimension != TextureDimension::Texture2D ||
        destinationRecord.info.dimension != TextureDimension::Texture2D) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "CopyTextureRegion: textures must be matching single-sample 2D formats",
            duct::ErrorSubsystem::Rendering);
    }
    const bool invalidSubresource =
        region.sourceSubresource.mipLevel >= sourceInfo.mipLevels ||
        region.sourceSubresource.arrayLayer >= sourceInfo.arrayLayers ||
        region.destinationSubresource.mipLevel >= destinationRecord.info.mipLevels ||
        region.destinationSubresource.arrayLayer >= destinationRecord.info.arrayLayers;
    if (invalidSubresource) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "CopyTextureRegion: subresource is out of range",
                                 duct::ErrorSubsystem::Rendering);
    }
    const auto sourceWidth = MipExtent(sourceInfo.width, region.sourceSubresource.mipLevel);
    const auto sourceHeight = MipExtent(sourceInfo.height, region.sourceSubresource.mipLevel);
    const auto destinationWidth =
        MipExtent(destinationRecord.info.width, region.destinationSubresource.mipLevel);
    const auto destinationHeight =
        MipExtent(destinationRecord.info.height, region.destinationSubresource.mipLevel);
    const bool outOfBounds = region.sourceOffsetX > sourceWidth ||
                             region.width > sourceWidth - region.sourceOffsetX ||
                             region.sourceOffsetY > sourceHeight ||
                             region.height > sourceHeight - region.sourceOffsetY ||
                             region.destinationOffsetX > destinationWidth ||
                             region.width > destinationWidth - region.destinationOffsetX ||
                             region.destinationOffsetY > destinationHeight ||
                             region.height > destinationHeight - region.destinationOffsetY;
    if (outOfBounds || region.depth != 1 || region.sourceOffsetZ != 0 ||
        region.destinationOffsetZ != 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "CopyTextureRegion: region exceeds a 2D texture subresource",
                                 duct::ErrorSubsystem::Rendering);
    }

    D3D12_TEXTURE_COPY_LOCATION sourceLocation{};
    sourceLocation.pResource = sourceResource;
    sourceLocation.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    sourceLocation.SubresourceIndex =
        source.kind == RenderingAttachmentTargetKind::PresentationTarget
            ? 0
            : SubresourceIndex(sourceRecord->desc, region.sourceSubresource);
    D3D12_TEXTURE_COPY_LOCATION destinationLocation{};
    destinationLocation.pResource = destinationRecord.resource.Get();
    destinationLocation.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    destinationLocation.SubresourceIndex =
        SubresourceIndex(destinationRecord.desc, region.destinationSubresource);
    const D3D12_BOX sourceBox{
        .left = region.sourceOffsetX,
        .top = region.sourceOffsetY,
        .front = 0,
        .right = region.sourceOffsetX + region.width,
        .bottom = region.sourceOffsetY + region.height,
        .back = 1,
    };
    commandList_.CopyTextureRegion(&destinationLocation, region.destinationOffsetX,
                                   region.destinationOffsetY, 0, &sourceLocation, &sourceBox);
    TrackTextureUse(destination);
    if (source.kind == RenderingAttachmentTargetKind::Texture) {
        TrackTextureUse(source.texture);
    }
    return Result<void>::Ok();
}

auto D3D12Device::Impl::D3D12CommandList::SetPipeline(PipelineHandle pipeline) -> Result<void> {
    auto recording = RequireRecording("SetPipeline");
    if (recording.IsErr()) {
        return recording;
    }

    auto pipelineResult =
        owner_.registries_.graphicsPipelines.Lookup(pipeline, "SetPipeline graphics pipeline");
    if (pipelineResult.IsErr()) {
        return Result<void>::Err(std::move(pipelineResult).TakeError());
    }
    D3D12GraphicsPipelineRecord& pipelineRecord = pipelineResult.Unwrap().get();
    auto layoutResult = owner_.registries_.pipelineLayouts.Lookup(pipelineRecord.pipelineLayout,
                                                                  "SetPipeline pipeline layout");
    if (layoutResult.IsErr()) {
        return Result<void>::Err(std::move(layoutResult).TakeError());
    }
    D3D12PipelineLayoutRecord& layoutRecord = layoutResult.Unwrap().get();
    if (!pipelineRecord.pipeline.IsValid() || !layoutRecord.rootSignature.IsValid()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "SetPipeline: D3D12 pipeline or root signature is not live",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (state_ == State::InRendering) {
        auto compatibility = ValidateD3D12RenderingPipelineCompatibility(
            activeColorAttachmentFormat_, activeHasDepth_, activeDepthAttachmentFormat_,
            pipelineRecord.colorAttachmentFormat, pipelineRecord.depthAttachmentFormat);
        if (compatibility.IsErr()) {
            return compatibility;
        }
    }
    const D3D_PRIMITIVE_TOPOLOGY topology = ToD3D12PrimitiveTopology(pipelineRecord.topology);
    if (topology == D3D_PRIMITIVE_TOPOLOGY_UNDEFINED) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "SetPipeline: primitive topology is unsupported",
                                 duct::ErrorSubsystem::Rendering);
    }

    commandList_.SetGraphicsRootSignature(layoutRecord.rootSignature.Native());
    commandList_.SetPipelineState(pipelineRecord.pipeline.Native());
    commandList_.IASetPrimitiveTopology(topology);
    TrackGraphicsPipelineUse(pipeline);
    TrackPipelineLayoutUse(pipelineRecord.pipelineLayout);
    hasBoundGraphicsPipeline_ = true;
    boundPipeline_ = pipeline;
    boundPipelineLayout_ = pipelineRecord.pipelineLayout;
    boundPipelineColorAttachmentFormat_ = pipelineRecord.colorAttachmentFormat;
    boundPipelineDepthAttachmentFormat_ = pipelineRecord.depthAttachmentFormat;
    boundVertexStride_ = pipelineRecord.vertexStride;
    hasBoundVertexBuffer_ = false;
    hasBoundIndexBuffer_ = false;
    return Result<void>::Ok();
}

auto D3D12Device::Impl::D3D12CommandList::SetViewport(const Viewport& viewport) -> Result<void> {
    auto recording = RequireRecording("SetViewport");
    if (recording.IsErr()) {
        return recording;
    }
    if (!std::isfinite(viewport.x) || !std::isfinite(viewport.y) ||
        !std::isfinite(viewport.width) || !std::isfinite(viewport.height) ||
        !std::isfinite(viewport.minDepth) || !std::isfinite(viewport.maxDepth) ||
        viewport.width <= 0.0f || viewport.height <= 0.0f) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "SetViewport: viewport values must be finite and non-zero",
                                 duct::ErrorSubsystem::Rendering);
    }

    D3D12_VIEWPORT native{};
    native.TopLeftX = viewport.x;
    native.TopLeftY = viewport.y;
    native.Width = viewport.width;
    native.Height = viewport.height;
    native.MinDepth = viewport.minDepth;
    native.MaxDepth = viewport.maxDepth;
    commandList_.RSSetViewports(1, &native);
    return Result<void>::Ok();
}

auto D3D12Device::Impl::D3D12CommandList::SetScissor(const ScissorRect& rect) -> Result<void> {
    auto recording = RequireRecording("SetScissor");
    if (recording.IsErr()) {
        return recording;
    }
    const auto right = static_cast<std::int64_t>(rect.x) + rect.width;
    const auto bottom = static_cast<std::int64_t>(rect.y) + rect.height;
    if (right > (std::numeric_limits<LONG>::max)() || bottom > (std::numeric_limits<LONG>::max)()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "SetScissor: rectangle exceeds D3D12 LONG range",
                                 duct::ErrorSubsystem::Rendering);
    }
    D3D12_RECT native{};
    native.left = static_cast<LONG>(rect.x);
    native.top = static_cast<LONG>(rect.y);
    native.right = static_cast<LONG>(right);
    native.bottom = static_cast<LONG>(bottom);
    commandList_.RSSetScissorRects(1, &native);
    return Result<void>::Ok();
}

auto D3D12Device::Impl::D3D12CommandList::SetVertexBuffer(BufferHandle buffer, std::uint64_t offset)
    -> Result<void> {
    auto recording = RequireRecording("SetVertexBuffer");
    if (recording.IsErr()) {
        return recording;
    }
    if (!hasBoundGraphicsPipeline_) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "SetVertexBuffer requires a graphics pipeline bound",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (boundVertexStride_ == 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "SetVertexBuffer: bound pipeline has no vertex buffer layout",
                                 duct::ErrorSubsystem::Rendering);
    }
    auto bufferResult = owner_.registries_.buffers.Lookup(buffer, "SetVertexBuffer");
    if (bufferResult.IsErr()) {
        return Result<void>::Err(std::move(bufferResult).TakeError());
    }
    D3D12BufferRecord& record = bufferResult.Unwrap().get();
    if (!HasAnyFlag(record.info.usage, BufferUsage::Vertex)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "SetVertexBuffer: buffer must have Vertex usage",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (record.info.memoryUsage == MemoryUsage::GpuToCpu) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "SetVertexBuffer: readback buffers cannot be vertex buffers",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (offset >= record.info.size) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "SetVertexBuffer: offset exceeds buffer size",
                                 duct::ErrorSubsystem::Rendering);
    }
    const std::uint64_t byteSize = record.info.size - offset;
    if (byteSize > (std::numeric_limits<UINT>::max)()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "SetVertexBuffer: D3D12 view size exceeds UINT range",
                                 duct::ErrorSubsystem::Rendering);
    }
    D3D12_VERTEX_BUFFER_VIEW view{};
    view.BufferLocation = record.resource->GetGPUVirtualAddress() + offset;
    view.SizeInBytes = static_cast<UINT>(byteSize);
    view.StrideInBytes = boundVertexStride_;
    commandList_.IASetVertexBuffers(0, 1, &view);
    TrackBufferUse(buffer);
    hasBoundVertexBuffer_ = true;
    return Result<void>::Ok();
}

auto D3D12Device::Impl::D3D12CommandList::SetIndexBuffer(BufferHandle buffer, std::uint64_t offset)
    -> Result<void> {
    auto recording = RequireRecording("SetIndexBuffer");
    if (recording.IsErr()) {
        return recording;
    }
    auto indexValidation = ValidateIndexBufferBinding(buffer, offset);
    if (indexValidation.IsErr()) {
        return indexValidation;
    }
    auto bufferResult = owner_.registries_.buffers.Lookup(buffer, "SetIndexBuffer");
    if (bufferResult.IsErr()) {
        return Result<void>::Err(std::move(bufferResult).TakeError());
    }
    D3D12BufferRecord& record = bufferResult.Unwrap().get();
    if (!HasAnyFlag(record.info.usage, BufferUsage::Index)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "SetIndexBuffer: buffer must have Index usage",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (record.info.memoryUsage == MemoryUsage::GpuToCpu) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "SetIndexBuffer: readback buffers cannot be index buffers",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (offset >= record.info.size) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "SetIndexBuffer: offset exceeds buffer size",
                                 duct::ErrorSubsystem::Rendering);
    }
    const std::uint64_t byteSize = record.info.size - offset;
    if (byteSize > (std::numeric_limits<UINT>::max)()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "SetIndexBuffer: D3D12 view size exceeds UINT range",
                                 duct::ErrorSubsystem::Rendering);
    }
    D3D12_INDEX_BUFFER_VIEW view{};
    view.BufferLocation = record.resource->GetGPUVirtualAddress() + offset;
    view.SizeInBytes = static_cast<UINT>(byteSize);
    view.Format = DXGI_FORMAT_R32_UINT;
    commandList_.IASetIndexBuffer(&view);
    TrackBufferUse(buffer);
    hasBoundIndexBuffer_ = true;
    return Result<void>::Ok();
}

auto D3D12Device::Impl::D3D12CommandList::SetBindGroup(std::uint32_t groupIndex,
                                                       PipelineHandle pipelineLayout,
                                                       BindGroupHandle bindGroup) -> Result<void> {
    auto recording = RequireRecording("SetBindGroup");
    if (recording.IsErr()) {
        return recording;
    }
    auto layoutResult =
        owner_.registries_.pipelineLayouts.Lookup(pipelineLayout, "SetBindGroup pipeline layout");
    if (layoutResult.IsErr()) {
        return Result<void>::Err(std::move(layoutResult).TakeError());
    }
    D3D12PipelineLayoutRecord& layout = layoutResult.Unwrap().get();
    if (groupIndex >= layout.bindGroupLayouts.size()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "SetBindGroup: group index is outside pipeline layout",
                                 duct::ErrorSubsystem::Rendering);
    }
    auto bindGroupResult = owner_.registries_.bindGroups.Lookup(bindGroup, "SetBindGroup");
    if (bindGroupResult.IsErr()) {
        return Result<void>::Err(std::move(bindGroupResult).TakeError());
    }
    D3D12BindGroupRecord& group = bindGroupResult.Unwrap().get();
    if (group.layout != layout.bindGroupLayouts[groupIndex]) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "SetBindGroup: bind group layout does not match pipeline slot",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (!layout.rootSignature.IsValid()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "SetBindGroup: pipeline layout root signature is not live",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (hasBoundGraphicsPipeline_ && pipelineLayout != boundPipelineLayout_) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "SetBindGroup: pipeline layout does not match the bound graphics pipeline",
            duct::ErrorSubsystem::Rendering);
    }

    ID3D12DescriptorHeap* heaps[] = {
        owner_.descriptorStorage_.ViewHeap(),
        owner_.descriptorStorage_.SamplerHeap(),
    };
    commandList_.SetDescriptorHeaps(2, heaps);
    commandList_.SetGraphicsRootSignature(layout.rootSignature.Native());
    TrackPipelineLayoutUse(pipelineLayout);

    for (const D3D12RootDescriptorTable& table : layout.rootSignaturePlan.tables) {
        if (table.groupIndex != groupIndex) {
            continue;
        }
        const D3D12BindGroupRecord::DescriptorSlot* slot = nullptr;
        for (const auto& candidate : group.descriptors) {
            if (candidate.binding == table.binding) {
                slot = &candidate;
                break;
            }
        }
        if (slot == nullptr) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "SetBindGroup: bind group descriptor slot is missing for root table",
                duct::ErrorSubsystem::Rendering);
        }
        auto slotValidation = ValidateD3D12DescriptorTableSlot(table.kind, slot->type);
        if (slotValidation.IsErr()) {
            return slotValidation;
        }
        switch (table.kind) {
        case D3D12RootDescriptorTableKind::Cbv:
            if (!slot->hasView) {
                return Result<void>::Err(ErrorCode::InvalidData,
                                         "SetBindGroup: root table requires a live CBV descriptor",
                                         duct::ErrorSubsystem::Rendering);
            }
            if (!slot->bufferHandle.IsValid()) {
                return Result<void>::Err(
                    ErrorCode::InvalidData,
                    "SetBindGroup: CBV descriptor has not been written with a buffer",
                    duct::ErrorSubsystem::Rendering);
            }
            TrackBufferUse(slot->bufferHandle);
            commandList_.SetGraphicsRootDescriptorTable(table.rootParameterIndex, slot->view.gpu);
            break;
        case D3D12RootDescriptorTableKind::Srv:
            if (!slot->hasView) {
                return Result<void>::Err(ErrorCode::InvalidData,
                                         "SetBindGroup: root table requires a live SRV descriptor",
                                         duct::ErrorSubsystem::Rendering);
            }
            if (!slot->textureHandle.IsValid()) {
                return Result<void>::Err(
                    ErrorCode::InvalidData,
                    "SetBindGroup: SRV descriptor has not been written with a texture",
                    duct::ErrorSubsystem::Rendering);
            }
            TrackTextureUse(slot->textureHandle);
            commandList_.SetGraphicsRootDescriptorTable(table.rootParameterIndex, slot->view.gpu);
            break;
        case D3D12RootDescriptorTableKind::Sampler:
            if (!slot->hasSampler) {
                return Result<void>::Err(
                    ErrorCode::InvalidData,
                    "SetBindGroup: root table requires a live sampler descriptor",
                    duct::ErrorSubsystem::Rendering);
            }
            if (!slot->samplerHandle.IsValid()) {
                return Result<void>::Err(
                    ErrorCode::InvalidData,
                    "SetBindGroup: sampler descriptor has not been written with a sampler",
                    duct::ErrorSubsystem::Rendering);
            }
            commandList_.SetGraphicsRootDescriptorTable(table.rootParameterIndex,
                                                        slot->sampler.gpu);
            break;
        }
    }
    TrackBindGroupUse(bindGroup);
    return Result<void>::Ok();
}

auto D3D12Device::Impl::D3D12CommandList::Draw(std::uint32_t vertexCount,
                                               std::uint32_t instanceCount,
                                               std::uint32_t firstVertex,
                                               std::uint32_t firstInstance) -> Result<void> {
    auto rendering = RequireRendering("Draw");
    if (rendering.IsErr()) {
        return rendering;
    }
    if (vertexCount == 0 || instanceCount == 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Draw: vertexCount and instanceCount must be > 0",
                                 duct::ErrorSubsystem::Rendering);
    }
    auto pipelineValidation = ValidateBoundPipelineForActiveRendering("Draw");
    if (pipelineValidation.IsErr()) {
        return pipelineValidation;
    }
    if (boundVertexStride_ != 0 && !hasBoundVertexBuffer_) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Draw: vertex buffer must be bound for this pipeline",
                                 duct::ErrorSubsystem::Rendering);
    }
    commandList_.DrawInstanced(vertexCount, instanceCount, firstVertex, firstInstance);
    return Result<void>::Ok();
}

auto D3D12Device::Impl::D3D12CommandList::DrawIndexed(std::uint32_t indexCount,
                                                      std::uint32_t instanceCount,
                                                      std::uint32_t firstIndex,
                                                      std::int32_t vertexOffset,
                                                      std::uint32_t firstInstance) -> Result<void> {
    auto rendering = RequireRendering("DrawIndexed");
    if (rendering.IsErr()) {
        return rendering;
    }
    auto validation = ValidateDrawIndexedArgs(indexCount, instanceCount);
    if (validation.IsErr()) {
        return validation;
    }
    auto pipelineValidation = ValidateBoundPipelineForActiveRendering("DrawIndexed");
    if (pipelineValidation.IsErr()) {
        return pipelineValidation;
    }
    if (boundVertexStride_ != 0 && !hasBoundVertexBuffer_) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DrawIndexed: vertex buffer must be bound for this pipeline",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (!hasBoundIndexBuffer_) {
        return Result<void>::Err(ErrorCode::InvalidData, "DrawIndexed: index buffer must be bound",
                                 duct::ErrorSubsystem::Rendering);
    }
    commandList_.DrawIndexedInstanced(indexCount, instanceCount, firstIndex, vertexOffset,
                                      firstInstance);
    return Result<void>::Ok();
}

auto D3D12Device::Impl::D3D12CommandList::PushConstants(PipelineHandle pipelineLayout,
                                                        ShaderStageMask stages,
                                                        std::uint32_t offset,
                                                        std::span<const std::byte> data)
    -> Result<void> {
    auto recording = RequireRecording("PushConstants");
    if (recording.IsErr()) {
        return recording;
    }
    auto validation = ValidatePushConstantsArgs(pipelineLayout, stages, offset, data,
                                                owner_.featureProfile_.maxPushConstantBytes);
    if (validation.IsErr()) {
        return validation;
    }
    auto layoutResult =
        owner_.registries_.pipelineLayouts.Lookup(pipelineLayout, "PushConstants pipeline layout");
    if (layoutResult.IsErr()) {
        return Result<void>::Err(std::move(layoutResult).TakeError());
    }
    D3D12PipelineLayoutRecord& layout = layoutResult.Unwrap().get();
    if (hasBoundGraphicsPipeline_ && pipelineLayout != boundPipelineLayout_) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "PushConstants: pipeline layout does not match the bound graphics pipeline",
            duct::ErrorSubsystem::Rendering);
    }
    auto coverage =
        ValidatePushConstantRangeCoverage(layout.rootSignaturePlan, stages, offset, data);
    if (coverage.IsErr()) {
        return Result<void>::Err(std::move(coverage).TakeError());
    }
    const D3D12RootConstantRange* range = coverage.Unwrap();
    const std::uint32_t dwordOffset = (offset - range->offsetBytes) / 4;
    const std::uint32_t dwordCount = static_cast<std::uint32_t>(data.size() / 4);
    commandList_.SetGraphicsRootSignature(layout.rootSignature.Native());
    commandList_.SetGraphicsRoot32BitConstants(range->rootParameterIndex, dwordCount, data.data(),
                                               dwordOffset);
    TrackPipelineLayoutUse(pipelineLayout);
    return Result<void>::Ok();
}

namespace {

[[nodiscard]] auto ToD3D12DescriptorStorageBudget(const RHIDescriptorHeapBudget& budget) noexcept
    -> D3D12DescriptorStorageBudget {
    return D3D12DescriptorStorageBudget{
        .viewDescriptors = budget.viewDescriptors,
        .samplerDescriptors = budget.samplerDescriptors,
    };
}

} // namespace

D3D12Device::D3D12Device() noexcept = default;
D3D12Device::~D3D12Device() = default;
D3D12Device::D3D12Device(D3D12Device&& other) noexcept = default;
auto D3D12Device::operator=(D3D12Device&& other) noexcept -> D3D12Device& = default;

auto D3D12Device::Create(const RHIConfig& config, const AdapterInfo& adapter,
                         const platform::Window& window) -> Result<RHIDeviceCreateResult> {
    // The adapter resolver probes a native device. Process-global diagnostics must therefore be
    // fixed before FindAdapter, even for the adapter-explicit factory path.
    auto diagnostics = ConfigureD3D12PreDeviceDiagnostics(config);
    if (diagnostics.IsErr()) {
        return Result<RHIDeviceCreateResult>::Err(std::move(diagnostics).TakeError());
    }

    auto validationSessionResult = D3D12ValidationDiagnosticsSession::Create(config);
    if (validationSessionResult.IsErr()) {
        return Result<RHIDeviceCreateResult>::Err(std::move(validationSessionResult).TakeError());
    }
    auto validationSession = std::move(validationSessionResult).Unwrap();

    auto adapterResult = FindAdapter(adapter);
    if (adapterResult.IsErr()) {
        return Result<RHIDeviceCreateResult>::Err(std::move(adapterResult).TakeError());
    }

    auto factoryResult = CreateD3D12DxgiFactory();
    if (factoryResult.IsErr()) {
        return Result<RHIDeviceCreateResult>::Err(std::move(factoryResult).TakeError());
    }
    auto dxgiDiagnostics = validationSession.ActivateDxgiMessageCollection();
    if (dxgiDiagnostics.IsErr()) {
        return Result<RHIDeviceCreateResult>::Err(std::move(dxgiDiagnostics).TakeError());
    }

    auto impl = std::make_unique<Impl>();
    impl->validationDiagnostics_.emplace(std::move(validationSession));
    impl->factory_ = std::move(factoryResult).Unwrap();
    impl->adapter_ = std::move(adapterResult).Unwrap();
    auto frameSlotCountResult = ResolveD3D12FrameSlotCount(config.maxFramesInFlight);
    if (frameSlotCountResult.IsErr()) {
        return Result<RHIDeviceCreateResult>::Err(std::move(frameSlotCountResult).TakeError());
    }
    const std::uint32_t framesInFlight = frameSlotCountResult.Unwrap();
    impl->enableDebugLabels_ = config.enableDebugLabels;
    impl->featureProfile_ = MakeD3D12FeatureProfile();

    HRESULT result = D3D12CreateDevice(impl->adapter_.Get(), D3D_FEATURE_LEVEL_11_0,
                                       IID_PPV_ARGS(impl->device_.GetAddressOf()));
    if (FAILED(result)) {
        return Result<RHIDeviceCreateResult>::Err(MakeD3D12Error("D3D12CreateDevice", result));
    }

    auto infoQueueResult = impl->validationDiagnostics_->AttachDevice(*impl->device_.Get());
    if (infoQueueResult.IsErr()) {
        return Result<RHIDeviceCreateResult>::Err(std::move(infoQueueResult).TakeError());
    }
    SetD3D12ObjectName(*impl->device_.Get(), "Duct D3D12 device", config.enableDebugLabels);

    auto descriptorStorageResult = D3D12DescriptorStorage::Create(
        *impl->device_.Get(), ToD3D12DescriptorStorageBudget(config.descriptorHeapBudget));
    if (descriptorStorageResult.IsErr()) {
        return Result<RHIDeviceCreateResult>::Err(std::move(descriptorStorageResult).TakeError());
    }
    impl->descriptorStorage_ = std::move(descriptorStorageResult).Unwrap();

    auto allocatorInitResult = impl->gpuAllocator_.Init(D3D12GpuAllocatorInitInfo{
        .adapter = impl->adapter_.Get(),
        .device = impl->device_.Get(),
        .enableDebugLabels = config.enableDebugLabels,
        .enableGpuVirtualAddress = true,
    });
    if (allocatorInitResult.IsErr()) {
        return Result<RHIDeviceCreateResult>::Err(std::move(allocatorInitResult).TakeError());
    }
    impl->capabilities_ = QueryD3D12BackendCapabilities(*impl->device_.Get(), impl->gpuAllocator_);
    auto createCapabilities = ValidateD3D12DeviceCreateRequiredCapabilities(impl->capabilities_);
    if (createCapabilities.IsErr()) {
        return Result<RHIDeviceCreateResult>::Err(std::move(createCapabilities).TakeError());
    }
    impl->featureProfile_ = MakeD3D12FeatureProfile(impl->capabilities_);

    D3D12_COMMAND_QUEUE_DESC queueDesc{};
    queueDesc.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
    queueDesc.Priority = D3D12_COMMAND_QUEUE_PRIORITY_NORMAL;
    result = impl->device_->CreateCommandQueue(&queueDesc,
                                               IID_PPV_ARGS(impl->commandQueue_.GetAddressOf()));
    if (FAILED(result)) {
        return Result<RHIDeviceCreateResult>::Err(MakeD3D12Error(impl->deviceLostTracker_,
                                                                 "ID3D12Device::CreateCommandQueue",
                                                                 result, impl->device_.Get()));
    }
    SetD3D12ObjectName(*impl->commandQueue_.Get(), "Duct D3D12 graphics queue",
                       config.enableDebugLabels);

    auto frameExecutorInit = impl->frameExecutor_.Init(D3D12FrameExecutorInitInfo{
        .device = *impl->device_.Get(),
        .commandQueue = *impl->commandQueue_.Get(),
        .deviceLostTracker = impl->deviceLostTracker_,
        .framesInFlight = framesInFlight,
        .enableDebugLabels = config.enableDebugLabels,
    });
    if (frameExecutorInit.IsErr()) {
        return Result<RHIDeviceCreateResult>::Err(std::move(frameExecutorInit).TakeError());
    }
    impl->presentationBufferCount_ = ResolveD3D12PresentationBufferCount(framesInFlight);
    auto retirementTracker =
        ::duct::rhi::detail::BackendPresentationResourceRetirementTracker::Create(
            kMaxOutstandingPresentationRetirements);
    if (retirementTracker.IsErr()) {
        return Result<RHIDeviceCreateResult>::Err(std::move(retirementTracker).TakeError());
    }
    try {
        impl->presentationRetirementRecords_.reserve(kMaxOutstandingPresentationRetirements);
    } catch (const std::bad_alloc&) {
        return Result<RHIDeviceCreateResult>::Err(
            ErrorCode::PoolExhausted, "D3D12 retirement payload storage allocation failed",
            ErrorSubsystem::Rendering);
    }
    impl->presentationRetirementTracker_.emplace(std::move(retirementTracker).Unwrap());

    auto primaryTarget = impl->CreatePresentationTargetRecord(
        window,
        PresentationTargetDesc{
            .preferredPresentMode = config.preferredPresentMode,
            .pacingRole = PresentationPacingRole::PrimaryFramePacer,
            .transferSource = config.requireSwapchainTransferSrc,
            .debugName = "primary",
        },
        true);
    if (primaryTarget.IsErr()) {
        return Result<RHIDeviceCreateResult>::Err(std::move(primaryTarget).TakeError());
    }

    DUCT_LOG_INFO(log::Category{"D3D12"}, "D3D12Device initialized successfully");
    auto device = std::make_unique<D3D12Device>();
    device->impl_ = std::move(impl);
    return Result<RHIDeviceCreateResult>::Ok(
        RHIDeviceCreateResult(std::move(device), primaryTarget.Unwrap()));
}

Backend D3D12Device::GetBackend() const noexcept {
    return Backend::D3D12;
}

auto D3D12Device::GetFeatureProfile() const noexcept -> const RHIFeatureProfile& {
    if (!impl_) {
        Fatal("D3D12Device", "D3D12Device::GetFeatureProfile called before initialization");
    }
    return impl_->featureProfile_;
}

auto D3D12Device::GetValidationDiagnostics() const noexcept -> RhiValidationDiagnosticsHandle {
    return impl_ != nullptr && impl_->validationDiagnostics_.has_value()
               ? impl_->validationDiagnostics_->GetHandle()
               : RhiValidationDiagnosticsHandle{};
}

bool D3D12Device::IsDeviceLost() const noexcept {
    return impl_ != nullptr && impl_->deviceLostTracker_.IsDeviceLost();
}

auto D3D12Device::RegisterDeviceLostObserver(DeviceLostObserverCallback callback)
    -> Result<DeviceLostObserverId> {
    if (!impl_) {
        return Result<DeviceLostObserverId>::Err(ErrorCode::NotInitialized,
                                                 "D3D12 device is not initialized",
                                                 duct::ErrorSubsystem::Rendering);
    }
    return impl_->deviceLostTracker_.Register(std::move(callback));
}

void D3D12Device::UnregisterDeviceLostObserver(DeviceLostObserverId id) noexcept {
    if (impl_) {
        impl_->deviceLostTracker_.Unregister(id);
    }
}

auto D3D12Device::GetPreferredDepthFormat() const noexcept -> Format {
    return Format::D32_SFloat;
}

auto D3D12Device::IsDepthFormatSupported(Format format) const noexcept -> bool {
    return format == Format::D32_SFloat || format == Format::D16_UNorm;
}

auto D3D12Device::CaptureResourceLeakReport() const -> RhiResourceLeakReport {
    RhiResourceLeakReport report;
    if (!impl_) {
        return report;
    }

    impl_->registries_.buffers.ForEachRecord(
        [&](std::uint32_t index, const D3D12BufferRecord& record) {
            if (record.state != D3D12RegistryRecordState::Live || record.backingBlock.IsValid()) {
                return;
            }
            report.committedResources.push_back(RhiLiveResourceRecord{
                .owner = "RHI/D3D12",
                .handleKind = "Buffer",
                .debugName = record.debugName,
                .bytes = record.info.size,
                .handleIndex = index,
                .handleGeneration = record.generation,
                .lateDestroy = false,
            });
        });
    impl_->registries_.textures.ForEachRecord(
        [&](std::uint32_t index, const D3D12TextureRecord& record) {
            if (record.state != D3D12RegistryRecordState::Live || record.backingBlock.IsValid()) {
                return;
            }
            report.committedResources.push_back(RhiLiveResourceRecord{
                .owner = "RHI/D3D12",
                .handleKind = "Texture",
                .debugName = record.debugName,
                .bytes = record.allocation.GetSize(),
                .handleIndex = index,
                .handleGeneration = record.generation,
                .lateDestroy = false,
            });
        });
    impl_->registries_.backingBlocks.ForEachRecord(
        [&](std::uint32_t index, const D3D12BackingBlockRecord& record) {
            if (record.state != D3D12RegistryRecordState::Live) {
                return;
            }
            report.backingResources.push_back(RhiLiveResourceRecord{
                .owner = "RHI/D3D12",
                .handleKind = "BackingBlock",
                .debugName = record.debugName,
                .bytes = record.desc.size,
                .handleIndex = index,
                .handleGeneration = record.generation,
                .lateDestroy = record.livePlacedResourceCount != 0,
            });
        });
    return report;
}

auto D3D12Device::CaptureDescriptorHeapDiagnostics() const -> RhiDescriptorHeapDiagnostics {
    RhiDescriptorHeapDiagnostics diagnostics;
    if (!impl_) {
        diagnostics.diagnostic = "D3D12 descriptor heap diagnostics require an initialized device";
        return diagnostics;
    }
    return impl_->descriptorStorage_.CaptureDescriptorHeapDiagnostics();
}

auto D3D12Device::CreatePresentationTarget(const platform::Window& window,
                                           const PresentationTargetDesc& desc)
    -> Result<PresentationTargetHandle> {
    if (!impl_) {
        return Result<PresentationTargetHandle>::Err(ErrorCode::NotInitialized,
                                                     "D3D12 device is not initialized",
                                                     ErrorSubsystem::Rendering);
    }
    if (impl_->deviceLostTracker_.IsDeviceLost()) {
        return Result<PresentationTargetHandle>::Err(
            ErrorCode::DeviceLost, impl_->DeviceLostMessage("CreatePresentationTarget"),
            ErrorSubsystem::Rendering);
    }
    if (impl_->IsFrameInProgress() || impl_->activePresentationBatchSerial_ != 0) {
        return Result<PresentationTargetHandle>::Err(
            ErrorCode::InvalidState,
            "CreatePresentationTarget requires no active presentation batch",
            ErrorSubsystem::Rendering);
    }
    return impl_->CreatePresentationTargetRecord(window, desc, false);
}

auto D3D12Device::GetPresentationTargetInfo(PresentationTargetHandle target) const
    -> Result<PresentationTargetInfo> {
    if (!impl_) {
        return Result<PresentationTargetInfo>::Err(ErrorCode::NotInitialized,
                                                   "D3D12 device is not initialized",
                                                   ErrorSubsystem::Rendering);
    }
    auto identity = impl_->presentationTargetRegistry_.ResolveLive(ToBackendTarget(target),
                                                                   "GetPresentationTargetInfo");
    if (identity.IsErr()) {
        return Result<PresentationTargetInfo>::Err(std::move(identity).TakeError());
    }
    auto record = impl_->ResolvePresentationRecord(target, "GetPresentationTargetInfo");
    if (record.IsErr()) {
        return Result<PresentationTargetInfo>::Err(std::move(record).TakeError());
    }
    const auto& native = *record.Unwrap().get().target;
    const auto& registry = identity.Unwrap().get();
    return Result<PresentationTargetInfo>::Ok(PresentationTargetInfo{
        .windowId = registry.windowId,
        .colorFormat = native.GetFormat(),
        .width = native.GetWidth(),
        .height = native.GetHeight(),
        .actualPresentMode = native.GetPresentMode(),
        .pacingRole = ToPublicPacingRole(registry.pacingRole),
    });
}

auto D3D12Device::NotifyPresentationTargetExtentChanged(PresentationTargetHandle target,
                                                        std::uint32_t width, std::uint32_t height)
    -> Result<void> {
    if (!impl_) {
        return Result<void>::Err(ErrorCode::NotInitialized, "D3D12 device is not initialized",
                                 ErrorSubsystem::Rendering);
    }
    if (impl_->IsFrameInProgress() || impl_->activePresentationBatchSerial_ != 0) {
        return Result<void>::Err(
            ErrorCode::InvalidState,
            "NotifyPresentationTargetExtentChanged requires no active presentation batch",
            ErrorSubsystem::Rendering);
    }
    auto record = impl_->ResolvePresentationRecord(target, "NotifyPresentationTargetExtentChanged");
    if (record.IsErr()) {
        return Result<void>::Err(std::move(record).TakeError());
    }
    record.Unwrap().get().target->RequestResize(width, height);
    return Result<void>::Ok();
}

auto D3D12Device::BeginPresentationBatch(std::span<const PresentationTargetRequest> requests)
    -> Result<BeginPresentationBatchOutcome> {
    if (!impl_ || !impl_->presentationRetirementTracker_.has_value()) {
        return Result<BeginPresentationBatchOutcome>::Err(ErrorCode::NotInitialized,
                                                          "D3D12 device is not initialized",
                                                          ErrorSubsystem::Rendering);
    }
    if (impl_->deviceLostTracker_.IsDeviceLost()) {
        return Result<BeginPresentationBatchOutcome>::Err(
            ErrorCode::DeviceLost, impl_->DeviceLostMessage("BeginPresentationBatch"),
            ErrorSubsystem::Rendering);
    }
    if (requests.empty()) {
        return Result<BeginPresentationBatchOutcome>::Err(
            ErrorCode::InvalidData, "BeginPresentationBatch requires at least one target",
            ErrorSubsystem::Rendering);
    }
    if (impl_->IsFrameInProgress() || impl_->activePresentationBatchSerial_ != 0) {
        return Result<BeginPresentationBatchOutcome>::Err(
            ErrorCode::InvalidState, "D3D12 device already owns an active presentation batch",
            ErrorSubsystem::Rendering);
    }

    std::unordered_set<PresentationTargetHandle, PresentationTargetHandleHasher> uniqueTargets;
    uniqueTargets.reserve(requests.size());
    bool includesPrimary = false;
    for (const PresentationTargetRequest& request : requests) {
        if (!request.target.IsValid() || !uniqueTargets.insert(request.target).second) {
            return Result<BeginPresentationBatchOutcome>::Err(
                ErrorCode::InvalidData,
                "BeginPresentationBatch target requests are invalid or duplicated",
                ErrorSubsystem::Rendering);
        }
        auto record = impl_->ResolvePresentationRecord(request.target,
                                                       "BeginPresentationBatch prevalidation");
        if (record.IsErr()) {
            return Result<BeginPresentationBatchOutcome>::Err(std::move(record).TakeError());
        }
        includesPrimary = includesPrimary || request.target == impl_->primaryPresentationTarget_;
    }
    if (!includesPrimary) {
        return Result<BeginPresentationBatchOutcome>::Err(
            ErrorCode::InvalidData,
            "BeginPresentationBatch normal-running request set must include the primary target",
            ErrorSubsystem::Rendering);
    }

    const GpuProgressValue completedGpuProgress = impl_->RefreshCompletedGpuProgress();

    std::vector<AcquiredPresentationTarget> acquired;
    std::vector<UnavailablePresentationTarget> unavailable;
    std::vector<FailedPresentationTargetAcquire> failed;
    std::vector<PresentationTargetHandle> acquiredHandles;
    acquired.reserve(requests.size());
    unavailable.reserve(requests.size());
    failed.reserve(requests.size());
    acquiredHandles.reserve(requests.size());

    for (const PresentationTargetRequest& request : requests) {
        auto record =
            impl_->ResolvePresentationRecord(request.target, "BeginPresentationBatch acquire");
        DUCT_ASSERT(record.IsOk(), "Prevalidated D3D12 presentation target must remain live");
        auto& native = record.Unwrap().get();
        auto& target = *native.target;
        if (target.HasZeroPendingExtent()) {
            unavailable.push_back(UnavailablePresentationTarget{
                .target = request.target,
                .reason = PresentationUnavailableReason::ZeroExtent,
            });
            continue;
        }
        if (target.HasPendingResize()) {
            if (native.lastGpuProgress.IsValid() && native.lastGpuProgress > completedGpuProgress) {
                unavailable.push_back(UnavailablePresentationTarget{
                    .target = request.target,
                    .reason = PresentationUnavailableReason::NotReady,
                });
                continue;
            }
            auto resize = target.ApplyPendingResizeAfterGpuCompletion();
            if (resize.IsErr()) {
                if (resize.GetError().Code() == ErrorCode::DeviceLost) {
                    return Result<BeginPresentationBatchOutcome>::Err(
                        std::move(resize).TakeError());
                }
                failed.push_back(FailedPresentationTargetAcquire{
                    .target = request.target,
                    .failure = std::move(resize).TakeError(),
                });
                continue;
            }
        }
        target.RefreshCurrentBackBufferIndex();
        auto info = GetPresentationTargetInfo(request.target);
        DUCT_ASSERT(info.IsOk(), "Acquired D3D12 target info must remain queryable");
        acquired.push_back(AcquiredPresentationTarget{
            .target = request.target,
            .info = info.Unwrap(),
        });
        acquiredHandles.push_back(request.target);
    }

    if (acquired.empty()) {
        return Result<BeginPresentationBatchOutcome>::Ok(PresentationBatchInactive{
            .unavailable = std::move(unavailable),
            .failed = std::move(failed),
        });
    }

    auto beginFrame = impl_->BeginFrameExecution();
    if (beginFrame.IsErr()) {
        return Result<BeginPresentationBatchOutcome>::Err(std::move(beginFrame).TakeError());
    }
    auto frame = impl_->frameExecutor_.GetFrameResourceContext();
    if (frame.IsErr()) {
        impl_->AbortCurrentFrame();
        return Result<BeginPresentationBatchOutcome>::Err(std::move(frame).TakeError());
    }
    if (impl_->nextPresentationBatchSerial_ == 0) {
        impl_->AbortCurrentFrame();
        return Result<BeginPresentationBatchOutcome>::Err(
            ErrorCode::PoolExhausted, "D3D12 presentation batch serial space exhausted",
            ErrorSubsystem::Rendering);
    }
    const std::uint64_t batchSerial = impl_->nextPresentationBatchSerial_++;
    impl_->activePresentationBatchSerial_ = batchSerial;
    impl_->activePresentationTargets_ = std::move(acquiredHandles);
    return Result<BeginPresentationBatchOutcome>::Ok(PresentationBatchActive{
        .batch = CreatePresentationBatchToken(batchSerial),
        .frame = frame.Unwrap(),
        .acquired = std::move(acquired),
        .unavailable = std::move(unavailable),
        .failed = std::move(failed),
    });
}

auto D3D12Device::AbortPresentationBatch(PresentationBatch&& batch) -> Result<void> {
    if (!impl_ || impl_->activePresentationBatchSerial_ == 0) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "D3D12 device has no active presentation batch",
                                 ErrorSubsystem::Rendering);
    }
    auto consumed =
        ConsumePresentationBatchToken(std::move(batch), impl_->activePresentationBatchSerial_);
    if (consumed.IsErr()) {
        return consumed;
    }
    impl_->AbortCurrentFrame();
    impl_->ClearActivePresentationBatch();
    return Result<void>::Ok();
}

void D3D12Device::WaitIdle() noexcept {
    if (!impl_) {
        return;
    }
    auto waitResult = impl_->WaitForGpu();
    if (waitResult.IsErr()) {
        DUCT_LOG_ERROR_OBJECT(log::Category{"D3D12"}, waitResult.GetError());
    }
}

auto D3D12Device::WaitForFrameCompletion(FrameResourceContext context) -> Result<void> {
    if (!impl_) {
        return Result<void>::Err(ErrorCode::NotInitialized, "D3D12 device not initialized",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (impl_->deviceLostTracker_.IsDeviceLost()) {
        return Result<void>::Err(ErrorCode::DeviceLost,
                                 impl_->DeviceLostMessage("WaitForFrameCompletion"),
                                 duct::ErrorSubsystem::Rendering);
    }
    return impl_->WaitForFrameCompletion(context);
}

auto D3D12Device::GetLastSubmittedGpuProgress() const noexcept -> GpuProgressValue {
    return impl_ ? impl_->frameExecutor_.GetLastSubmittedGpuProgress() : GpuProgressValue{};
}

auto D3D12Device::GetCompletedGpuProgress() const noexcept -> GpuProgressValue {
    return impl_ ? impl_->frameExecutor_.GetCompletedGpuProgress() : GpuProgressValue{};
}

auto D3D12Device::IsGpuProgressRetired(GpuProgressValue value) const noexcept -> bool {
    return impl_ ? impl_->frameExecutor_.IsGpuProgressRetired(value) : value.value == 0;
}

auto D3D12Device::IssueAlreadyCompletedGpuRetirementTokenForIdleOrSynchronousWork(
    GpuQueueClass queue, const char* debugName) -> Result<GpuRetirementToken> {
    if (!impl_) {
        return Result<GpuRetirementToken>::Err(
            ErrorCode::NotInitialized,
            "D3D12 IssueAlreadyCompletedGpuRetirementTokenForIdleOrSynchronousWork requires an "
            "initialized device",
            duct::ErrorSubsystem::Rendering);
    }
    auto token =
        impl_->frameExecutor_.IssueAlreadyCompletedGpuRetirementTokenForIdleOrSynchronousWork(
            queue, debugName);
    if (token.IsOk()) {
        impl_->ReleaseCompletedRetirements();
    }
    return token;
}

auto D3D12Device::GetFrameResourceContext() const -> Result<FrameResourceContext> {
    if (!impl_) {
        return Result<FrameResourceContext>::Err(ErrorCode::NotInitialized,
                                                 "D3D12 device not initialized",
                                                 duct::ErrorSubsystem::Rendering);
    }
    if (impl_->deviceLostTracker_.IsDeviceLost()) {
        return Result<FrameResourceContext>::Err(
            ErrorCode::DeviceLost, impl_->DeviceLostMessage("GetFrameResourceContext"),
            duct::ErrorSubsystem::Rendering);
    }
    return impl_->frameExecutor_.GetFrameResourceContext();
}

auto D3D12Device::BeginCommandList() -> Result<RHICommandList*> {
    if (!impl_ || !impl_->device_) {
        return Result<RHICommandList*>::Err(ErrorCode::NotInitialized,
                                            "D3D12 BeginCommandList requires an initialized device",
                                            duct::ErrorSubsystem::Rendering);
    }
    if (impl_->deviceLostTracker_.IsDeviceLost()) {
        return Result<RHICommandList*>::Err(ErrorCode::DeviceLost,
                                            impl_->DeviceLostMessage("BeginCommandList"),
                                            duct::ErrorSubsystem::Rendering);
    }
    if (!impl_->IsFrameInProgress() || impl_->activePresentationBatchSerial_ == 0) {
        return Result<RHICommandList*>::Err(
            ErrorCode::InvalidState, "D3D12 BeginCommandList requires an active presentation batch",
            duct::ErrorSubsystem::Rendering);
    }
    if (impl_->currentCommandList_ != nullptr) {
        return Result<RHICommandList*>::Err(
            ErrorCode::InvalidState,
            "D3D12 BeginCommandList called while the current frame command list is active",
            duct::ErrorSubsystem::Rendering);
    }
    auto nativeCommandList = impl_->frameExecutor_.ResetCurrentCommandListForRecording();
    if (nativeCommandList.IsErr()) {
        return Result<RHICommandList*>::Err(std::move(nativeCommandList).TakeError());
    }

    impl_->currentCommandList_ = std::make_unique<D3D12Device::Impl::D3D12CommandList>(
        *impl_, *nativeCommandList.Unwrap(), impl_->FrameSerial());
    return Result<RHICommandList*>::Ok(impl_->currentCommandList_.get());
}

auto D3D12Device::CreateBuffer(const BufferDesc& desc) -> Result<BufferHandle> {
    if (!impl_ || !impl_->device_) {
        return Result<BufferHandle>::Err(ErrorCode::NotInitialized,
                                         "D3D12 CreateBuffer requires an initialized device",
                                         duct::ErrorSubsystem::Rendering);
    }
    if (impl_->deviceLostTracker_.IsDeviceLost()) {
        return Result<BufferHandle>::Err(ErrorCode::DeviceLost,
                                         impl_->DeviceLostMessage("CreateBuffer"),
                                         duct::ErrorSubsystem::Rendering);
    }
    auto validation = Validate(desc);
    if (validation.IsErr()) {
        return Result<BufferHandle>::Err(std::move(validation).TakeError());
    }

    auto createInfo = MakeD3D12BufferAllocationCreateInfo(desc);
    if (createInfo.IsErr()) {
        return Result<BufferHandle>::Err(std::move(createInfo).TakeError());
    }
    auto resourceDesc = MakeD3D12BufferResourceDesc(desc);
    if (resourceDesc.IsErr()) {
        return Result<BufferHandle>::Err(std::move(resourceDesc).TakeError());
    }

    const D3D12_RESOURCE_STATES nativeInitialState = InitialBufferState(desc);
    auto resource = impl_->gpuAllocator_.CreateCommittedResource(
        createInfo.Unwrap(), resourceDesc.Unwrap(), nativeInitialState, nullptr);
    if (resource.IsErr()) {
        return Result<BufferHandle>::Err(std::move(resource).TakeError());
    }
    D3D12GpuResourceAllocation allocation = std::move(resource).Unwrap();

    const BufferHandle handle = impl_->registries_.buffers.Allocate(desc.debugName);
    auto recordResult = impl_->registries_.buffers.Lookup(handle, "CreateBuffer");
    if (recordResult.IsErr()) {
        impl_->gpuAllocator_.Release(allocation);
        impl_->registries_.buffers.Destroy(handle);
        return Result<BufferHandle>::Err(std::move(recordResult).TakeError());
    }
    D3D12BufferRecord& record = recordResult.Unwrap().get();
    record.resource = std::move(allocation.resource);
    record.allocation = std::move(allocation.allocation);
    record.desc = desc;
    record.info = MakeBufferInfo(desc);
    record.debugName = D3D12DebugName(desc.debugName);
    record.currentState = ResourceState::Common;
    record.nativeState = nativeInitialState;
    return Result<BufferHandle>::Ok(handle);
}

void D3D12Device::DestroyBuffer(BufferHandle handle) noexcept {
    if (!impl_) {
        return;
    }
    if (impl_->IsFrameInProgress()) {
        DUCT_LOG_ERROR(log::Category{"D3D12"},
                       "DestroyBuffer rejected while a D3D12 frame is active");
        return;
    }
    auto recordResult = impl_->registries_.buffers.Lookup(handle, "DestroyBuffer");
    if (recordResult.IsErr()) {
        return;
    }
    D3D12BufferRecord& record = recordResult.Unwrap().get();
    if (record.lastUseProgress.IsValid()) {
        auto retire =
            impl_->registries_.buffers.Retire(handle, record.lastUseProgress, "DestroyBuffer");
        if (retire.IsErr()) {
            DUCT_LOG_ERROR_OBJECT(log::Category{"D3D12"}, retire.GetError());
        }
        impl_->ReleaseCompletedRetirements();
        return;
    }
    impl_->ReleaseBufferResources(record);
    impl_->registries_.buffers.Destroy(handle);
}

auto D3D12Device::GetPlacedBufferRequirements(const BufferDesc& desc, GpuMemoryDomain domain) const
    -> Result<RhiPlacedResourceRequirements> {
    if (!impl_ || !impl_->device_) {
        return Result<RhiPlacedResourceRequirements>::Err(
            ErrorCode::NotInitialized,
            "D3D12 GetPlacedBufferRequirements requires an initialized device",
            duct::ErrorSubsystem::Rendering);
    }
    if (impl_->deviceLostTracker_.IsDeviceLost()) {
        return Result<RhiPlacedResourceRequirements>::Err(
            ErrorCode::DeviceLost, impl_->DeviceLostMessage("GetPlacedBufferRequirements"),
            duct::ErrorSubsystem::Rendering);
    }
    if (HasAnyFlag(desc.usage, BufferUsage::DeviceAddressable) &&
        !impl_->featureProfile_.supportsBufferDeviceAddress) {
        return Result<RhiPlacedResourceRequirements>::Err(
            ErrorCode::InvalidData,
            "D3D12 GetPlacedBufferRequirements: DeviceAddressable usage requires buffer device "
            "address support",
            duct::ErrorSubsystem::Rendering);
    }

    auto resourceDesc = MakeD3D12BufferResourceDesc(desc);
    if (resourceDesc.IsErr()) {
        return Result<RhiPlacedResourceRequirements>::Err(std::move(resourceDesc).TakeError());
    }
    const D3D12_RESOURCE_DESC nativeDesc = std::move(resourceDesc).Unwrap();
    const D3D12_RESOURCE_ALLOCATION_INFO allocationInfo =
        impl_->device_->GetResourceAllocationInfo(0, 1, &nativeDesc);
    auto allocationValidation =
        ValidateD3D12ResourceAllocationInfo(allocationInfo, "GetPlacedBufferRequirements");
    if (allocationValidation.IsErr()) {
        return Result<RhiPlacedResourceRequirements>::Err(
            std::move(allocationValidation).TakeError());
    }
    auto compatibilityMask =
        D3D12PlacedResourceCompatibilityMask(RhiPlacedResourceKind::Buffer, domain, nativeDesc);
    if (compatibilityMask.IsErr()) {
        return Result<RhiPlacedResourceRequirements>::Err(std::move(compatibilityMask).TakeError());
    }
    return MakeD3D12PlacedRequirements(allocationInfo, RhiPlacedResourceKind::Buffer, domain,
                                       compatibilityMask.Unwrap(),
                                       impl_->featureProfile_.limits.backingBlockAlignment);
}

auto D3D12Device::GetPlacedTextureRequirements(const TextureDesc& desc,
                                               GpuMemoryDomain domain) const
    -> Result<RhiPlacedResourceRequirements> {
    if (!impl_ || !impl_->device_) {
        return Result<RhiPlacedResourceRequirements>::Err(
            ErrorCode::NotInitialized,
            "D3D12 GetPlacedTextureRequirements requires an initialized device",
            duct::ErrorSubsystem::Rendering);
    }
    if (impl_->deviceLostTracker_.IsDeviceLost()) {
        return Result<RhiPlacedResourceRequirements>::Err(
            ErrorCode::DeviceLost, impl_->DeviceLostMessage("GetPlacedTextureRequirements"),
            duct::ErrorSubsystem::Rendering);
    }

    auto resourceDesc = MakeD3D12TextureResourceDesc(desc);
    if (resourceDesc.IsErr()) {
        return Result<RhiPlacedResourceRequirements>::Err(std::move(resourceDesc).TakeError());
    }
    const D3D12_RESOURCE_DESC nativeDesc = std::move(resourceDesc).Unwrap();
    const D3D12_RESOURCE_ALLOCATION_INFO allocationInfo =
        impl_->device_->GetResourceAllocationInfo(0, 1, &nativeDesc);
    auto allocationValidation =
        ValidateD3D12ResourceAllocationInfo(allocationInfo, "GetPlacedTextureRequirements");
    if (allocationValidation.IsErr()) {
        return Result<RhiPlacedResourceRequirements>::Err(
            std::move(allocationValidation).TakeError());
    }
    auto compatibilityMask =
        D3D12PlacedResourceCompatibilityMask(RhiPlacedResourceKind::Texture, domain, nativeDesc);
    if (compatibilityMask.IsErr()) {
        return Result<RhiPlacedResourceRequirements>::Err(std::move(compatibilityMask).TakeError());
    }
    return MakeD3D12PlacedRequirements(allocationInfo, RhiPlacedResourceKind::Texture, domain,
                                       compatibilityMask.Unwrap(),
                                       impl_->featureProfile_.limits.backingBlockAlignment);
}

auto D3D12Device::MergePlacedRequirements(
    std::span<const RhiPlacedResourceRequirements> requirements) const
    -> Result<RhiMergedBackingRequirement> {
    if (!impl_ || !impl_->device_) {
        return Result<RhiMergedBackingRequirement>::Err(
            ErrorCode::NotInitialized,
            "D3D12 MergePlacedRequirements requires an initialized device",
            duct::ErrorSubsystem::Rendering);
    }
    if (impl_->deviceLostTracker_.IsDeviceLost()) {
        return Result<RhiMergedBackingRequirement>::Err(
            ErrorCode::DeviceLost, impl_->DeviceLostMessage("MergePlacedRequirements"),
            duct::ErrorSubsystem::Rendering);
    }
    if (requirements.empty()) {
        return Result<RhiMergedBackingRequirement>::Err(
            ErrorCode::InvalidData, "MergePlacedRequirements: requirements must not be empty",
            duct::ErrorSubsystem::Rendering);
    }

    // Common-field compatibility: every member must share resource kind, domain, coherency and
    // budget class.
    const auto& first = requirements.front();
    auto firstValidation = Validate(first);
    if (firstValidation.IsErr()) {
        return duct::PropagateError(std::move(firstValidation).TakeError(),
                                    "MergePlacedRequirements: member[0] is invalid");
    }
    const RhiPlacedResourceKind kind = first.resourceKind;
    const GpuMemoryDomain domain = first.domain;
    const GpuMappingCoherency coherency = first.mappingCoherency;
    const GpuMemoryBudgetClass budgetClass = first.budgetClass;

    // D3D12 mask is a synthetic single-bit domain/family key
    // (1u << (domain * kD3D12PlacedResourceFamilyCount + family)). All members must report the
    // exact same key — a pairwise `& != 0` check is meaningless for single-bit keys and must not
    // be used. Mismatched keys means different domain or family (Tier-1 forbids cross-family
    // heap sharing), so the group is rejected and the planner must split it.
    const std::uint32_t mergedMask = first.memoryCompatibilityMask;
    std::uint64_t mergedSize = first.requiredAllocationSize;
    std::uint64_t mergedAlignment = first.requiredAllocationAlignment;
    std::uint64_t mergedBackingAlignment = first.backingBlockAlignment;

    for (std::size_t i = 1; i < requirements.size(); ++i) {
        const auto& member = requirements[i];
        auto memberValidation = Validate(member);
        if (memberValidation.IsErr()) {
            return duct::PropagateError(std::move(memberValidation).TakeError(),
                                        "MergePlacedRequirements: member[" + std::to_string(i) +
                                            "] is invalid");
        }
        if (member.resourceKind != kind) {
            return Result<RhiMergedBackingRequirement>::Ok(RhiMergedBackingRequirement{
                .compatible = false,
                .rejectionReason = "MergePlacedRequirements: mixed resource kinds cannot share a "
                                   "backing block",
            });
        }
        if (member.domain != domain || member.mappingCoherency != coherency ||
            member.budgetClass != budgetClass) {
            return Result<RhiMergedBackingRequirement>::Ok(RhiMergedBackingRequirement{
                .compatible = false,
                .rejectionReason = "MergePlacedRequirements: domain/coherency/budget class "
                                   "mismatch",
            });
        }
        if (member.memoryCompatibilityMask != mergedMask) {
            return Result<RhiMergedBackingRequirement>::Ok(RhiMergedBackingRequirement{
                .compatible = false,
                .rejectionReason = "MergePlacedRequirements: D3D12 domain/family key mismatch",
            });
        }
        mergedSize = (std::max)(mergedSize, member.requiredAllocationSize);
        mergedAlignment = (std::max)(mergedAlignment, member.requiredAllocationAlignment);
        mergedBackingAlignment = (std::max)(mergedBackingAlignment, member.backingBlockAlignment);
    }

    RhiMergedBackingRequirement merged{
        .compatible = true,
        .resourceKind = kind,
        .requiredAllocationSize = mergedSize,
        .requiredAllocationAlignment = mergedAlignment,
        .memoryCompatibilityMask = mergedMask,
        .backingBlockAlignment = mergedBackingAlignment,
        .domain = domain,
        .mappingCoherency = coherency,
        .budgetClass = budgetClass,
        .memberCount = requirements.size(),
    };
    auto mergedValidation = Validate(merged);
    if (mergedValidation.IsErr()) {
        return Result<RhiMergedBackingRequirement>::Err(std::move(mergedValidation).TakeError());
    }
    return Result<RhiMergedBackingRequirement>::Ok(merged);
}

auto D3D12Device::AllocateBackingBlock(const RhiBackingBlockDesc& desc)
    -> Result<RhiBackingBlockHandle> {
    auto validation = Validate(desc);
    if (validation.IsErr()) {
        return Result<RhiBackingBlockHandle>::Err(std::move(validation).TakeError());
    }
    if (!impl_ || !impl_->gpuAllocator_.IsInitialized()) {
        return Result<RhiBackingBlockHandle>::Err(
            ErrorCode::InvalidData,
            "D3D12 AllocateBackingBlock requires initialized backend-private D3D12MA allocator",
            duct::ErrorSubsystem::Rendering);
    }
    if (impl_->deviceLostTracker_.IsDeviceLost()) {
        return Result<RhiBackingBlockHandle>::Err(ErrorCode::DeviceLost,
                                                  impl_->DeviceLostMessage("AllocateBackingBlock"),
                                                  duct::ErrorSubsystem::Rendering);
    }
    auto allocation = impl_->gpuAllocator_.AllocateBackingBlock(desc);
    if (allocation.IsErr()) {
        return Result<RhiBackingBlockHandle>::Err(std::move(allocation).TakeError());
    }
    D3D12GpuAllocation backingAllocation = std::move(allocation).Unwrap();

    const RhiBackingBlockHandle handle = impl_->registries_.backingBlocks.Allocate(desc.debugName);
    auto recordResult = impl_->registries_.backingBlocks.Lookup(handle, "AllocateBackingBlock");
    if (recordResult.IsErr()) {
        impl_->gpuAllocator_.Release(backingAllocation);
        impl_->registries_.backingBlocks.Destroy(handle);
        return Result<RhiBackingBlockHandle>::Err(std::move(recordResult).TakeError());
    }
    D3D12BackingBlockRecord& record = recordResult.Unwrap().get();
    record.allocation = std::move(backingAllocation);
    record.desc = desc;
    record.debugName = D3D12DebugName(desc.debugName);
    return Result<RhiBackingBlockHandle>::Ok(handle);
}

void D3D12Device::ReleaseBackingBlock(RhiBackingBlockHandle handle) noexcept {
    if (!impl_) {
        return;
    }
    auto recordResult = impl_->registries_.backingBlocks.Lookup(handle, "ReleaseBackingBlock");
    if (recordResult.IsErr()) {
        return;
    }
    D3D12BackingBlockRecord& record = recordResult.Unwrap().get();
    if (record.livePlacedResourceCount != 0) {
        DUCT_LOG_ERROR(log::Category{"D3D12"},
                       "ReleaseBackingBlock rejected backing block with %u live placed resources: "
                       "name=%s",
                       record.livePlacedResourceCount,
                       record.debugName.empty() ? "(unnamed)" : record.debugName.c_str());
        return;
    }
    impl_->gpuAllocator_.Release(record.allocation);
    impl_->registries_.backingBlocks.Destroy(handle);
}

auto D3D12Device::CreatePlacedBuffer(const RhiPlacedBufferDesc& desc) -> Result<BufferHandle> {
    if (!impl_ || !impl_->device_) {
        return Result<BufferHandle>::Err(ErrorCode::NotInitialized,
                                         "D3D12 CreatePlacedBuffer requires an initialized device",
                                         duct::ErrorSubsystem::Rendering);
    }
    if (impl_->deviceLostTracker_.IsDeviceLost()) {
        return Result<BufferHandle>::Err(ErrorCode::DeviceLost,
                                         impl_->DeviceLostMessage("CreatePlacedBuffer"),
                                         duct::ErrorSubsystem::Rendering);
    }
    auto backingResult =
        impl_->registries_.backingBlocks.Lookup(desc.backingBlock, "CreatePlacedBuffer");
    if (backingResult.IsErr()) {
        return Result<BufferHandle>::Err(std::move(backingResult).TakeError());
    }
    D3D12BackingBlockRecord& backing = backingResult.Unwrap().get();
    auto validation = Validate(desc, backing.desc);
    if (validation.IsErr()) {
        return Result<BufferHandle>::Err(std::move(validation).TakeError());
    }
    auto requirements = GetPlacedBufferRequirements(desc.buffer, backing.desc.domain);
    if (requirements.IsErr()) {
        return Result<BufferHandle>::Err(std::move(requirements).TakeError());
    }
    auto requirementValidation = ValidatePlacedAllocationRequirements(
        desc.requiredAllocationSize, desc.requiredAllocationAlignment, desc.memoryTypeBits,
        requirements.Unwrap(), RhiPlacedResourceKind::Buffer, "D3D12 CreatePlacedBuffer");
    if (requirementValidation.IsErr()) {
        return Result<BufferHandle>::Err(std::move(requirementValidation).TakeError());
    }
    auto resourceDesc = MakeD3D12BufferResourceDesc(desc.buffer);
    if (resourceDesc.IsErr()) {
        return Result<BufferHandle>::Err(std::move(resourceDesc).TakeError());
    }
    auto nativeInitialState = ToD3D12BufferState(desc.initialState);
    if (nativeInitialState.IsErr()) {
        return Result<BufferHandle>::Err(std::move(nativeInitialState).TakeError());
    }
    const D3D12_RESOURCE_STATES nativeState = nativeInitialState.Unwrap();

    auto placed = impl_->gpuAllocator_.CreatePlacedResource(
        backing.allocation, desc.offset, resourceDesc.Unwrap(), nativeState, nullptr);
    if (placed.IsErr()) {
        return Result<BufferHandle>::Err(std::move(placed).TakeError());
    }

    const BufferHandle handle = impl_->registries_.buffers.Allocate(desc.buffer.debugName);
    auto recordResult = impl_->registries_.buffers.Lookup(handle, "CreatePlacedBuffer");
    if (recordResult.IsErr()) {
        impl_->registries_.buffers.Destroy(handle);
        return Result<BufferHandle>::Err(std::move(recordResult).TakeError());
    }
    D3D12BufferRecord& record = recordResult.Unwrap().get();
    record.resource = std::move(placed).Unwrap();
    record.desc = desc.buffer;
    record.info = MakeBufferInfo(desc.buffer);
    record.debugName = D3D12DebugName(desc.buffer.debugName);
    record.backingBlock = desc.backingBlock;
    record.currentState = desc.initialState;
    record.nativeState = nativeState;
    ++backing.livePlacedResourceCount;
    return Result<BufferHandle>::Ok(handle);
}

auto D3D12Device::CreatePlacedTexture(const RhiPlacedTextureDesc& desc) -> Result<TextureHandle> {
    if (!impl_ || !impl_->device_) {
        return Result<TextureHandle>::Err(
            ErrorCode::NotInitialized, "D3D12 CreatePlacedTexture requires an initialized device",
            duct::ErrorSubsystem::Rendering);
    }
    if (impl_->deviceLostTracker_.IsDeviceLost()) {
        return Result<TextureHandle>::Err(ErrorCode::DeviceLost,
                                          impl_->DeviceLostMessage("CreatePlacedTexture"),
                                          duct::ErrorSubsystem::Rendering);
    }
    auto backingResult =
        impl_->registries_.backingBlocks.Lookup(desc.backingBlock, "CreatePlacedTexture");
    if (backingResult.IsErr()) {
        return Result<TextureHandle>::Err(std::move(backingResult).TakeError());
    }
    D3D12BackingBlockRecord& backing = backingResult.Unwrap().get();
    auto validation = Validate(desc, backing.desc);
    if (validation.IsErr()) {
        return Result<TextureHandle>::Err(std::move(validation).TakeError());
    }
    auto requirements = GetPlacedTextureRequirements(desc.texture, backing.desc.domain);
    if (requirements.IsErr()) {
        return Result<TextureHandle>::Err(std::move(requirements).TakeError());
    }
    auto requirementValidation = ValidatePlacedAllocationRequirements(
        desc.requiredAllocationSize, desc.requiredAllocationAlignment, desc.memoryTypeBits,
        requirements.Unwrap(), RhiPlacedResourceKind::Texture, "D3D12 CreatePlacedTexture");
    if (requirementValidation.IsErr()) {
        return Result<TextureHandle>::Err(std::move(requirementValidation).TakeError());
    }
    auto resourceDesc = MakeD3D12TextureResourceDesc(desc.texture);
    if (resourceDesc.IsErr()) {
        return Result<TextureHandle>::Err(std::move(resourceDesc).TakeError());
    }
    auto optimizedClearValue = MakeD3D12OptimizedClearValue(desc.texture);
    if (optimizedClearValue.IsErr()) {
        return Result<TextureHandle>::Err(std::move(optimizedClearValue).TakeError());
    }
    auto nativeInitialState = ToD3D12TextureState(desc.initialState);
    if (nativeInitialState.IsErr()) {
        return Result<TextureHandle>::Err(std::move(nativeInitialState).TakeError());
    }
    const D3D12_RESOURCE_STATES nativeState = nativeInitialState.Unwrap();

    const auto& clearValue = optimizedClearValue.Unwrap();
    auto placed = impl_->gpuAllocator_.CreatePlacedResource(
        backing.allocation, desc.offset, resourceDesc.Unwrap(), nativeState,
        clearValue.has_value() ? &*clearValue : nullptr);
    if (placed.IsErr()) {
        return Result<TextureHandle>::Err(std::move(placed).TakeError());
    }

    const TextureHandle handle = impl_->registries_.textures.Allocate(desc.texture.debugName);
    auto recordResult = impl_->registries_.textures.Lookup(handle, "CreatePlacedTexture");
    if (recordResult.IsErr()) {
        impl_->registries_.textures.Destroy(handle);
        return Result<TextureHandle>::Err(std::move(recordResult).TakeError());
    }
    D3D12TextureRecord& record = recordResult.Unwrap().get();
    record.resource = std::move(placed).Unwrap();
    record.desc = desc.texture;
    record.info = MakeTextureInfo(desc.texture);
    record.debugName = D3D12DebugName(desc.texture.debugName);
    record.backingBlock = desc.backingBlock;
    record.currentState = desc.initialState;
    record.nativeState = nativeState;
    auto views = impl_->CreateTextureAttachmentViews(record);
    if (views.IsErr()) {
        record.resource.Reset();
        impl_->registries_.textures.Destroy(handle);
        return Result<TextureHandle>::Err(std::move(views).TakeError());
    }
    ++backing.livePlacedResourceCount;
    return Result<TextureHandle>::Ok(handle);
}

auto D3D12Device::GetBufferInfo(BufferHandle handle) const -> Result<BufferInfo> {
    if (!impl_) {
        return Result<BufferInfo>::Err(ErrorCode::NotInitialized,
                                       "D3D12 GetBufferInfo requires an initialized device",
                                       duct::ErrorSubsystem::Rendering);
    }
    auto record = impl_->registries_.buffers.Lookup(handle, "GetBufferInfo");
    if (record.IsErr()) {
        return Result<BufferInfo>::Err(std::move(record).TakeError());
    }
    return Result<BufferInfo>::Ok(record.Unwrap().get().info);
}

auto D3D12Device::WriteBuffer(BufferHandle handle, std::uint64_t offset,
                              std::span<const std::byte> data) -> Result<void> {
    if (!impl_ || !impl_->device_) {
        return Result<void>::Err(ErrorCode::NotInitialized,
                                 "D3D12 WriteBuffer requires an initialized device",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (impl_->deviceLostTracker_.IsDeviceLost()) {
        return Result<void>::Err(ErrorCode::DeviceLost, impl_->DeviceLostMessage("WriteBuffer"),
                                 duct::ErrorSubsystem::Rendering);
    }
    if (data.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData, "WriteBuffer: empty data span",
                                 duct::ErrorSubsystem::Rendering);
    }

    auto recordResult = impl_->registries_.buffers.Lookup(handle, "WriteBuffer");
    if (recordResult.IsErr()) {
        return Result<void>::Err(std::move(recordResult).TakeError());
    }
    D3D12BufferRecord& record = recordResult.Unwrap().get();
    if (record.desc.memoryUsage != MemoryUsage::CpuToGpu &&
        record.desc.memoryUsage != MemoryUsage::GpuToCpu) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "WriteBuffer: buffer must use CPU-visible memory",
                                 duct::ErrorSubsystem::Rendering);
    }
    auto range = CheckedRange(offset, data.size(), record.desc.size, "WriteBuffer", "write");
    if (range.IsErr()) {
        return range;
    }

    D3D12_RANGE readRange{0, 0};
    void* mapped = nullptr;
    HRESULT result = record.resource->Map(0, &readRange, &mapped);
    if (FAILED(result)) {
        return Result<void>::Err(MakeD3D12Error(impl_->deviceLostTracker_,
                                                "ID3D12Resource::Map(WriteBuffer)", result,
                                                impl_->device_.Get()));
    }

    auto* mappedBytes = static_cast<std::byte*>(mapped) + offset;
    std::memcpy(mappedBytes, data.data(), data.size());
    D3D12_RANGE writtenRange{0, 0};
    if (record.desc.memoryUsage == MemoryUsage::CpuToGpu) {
        writtenRange = D3D12_RANGE{
            static_cast<SIZE_T>(offset),
            static_cast<SIZE_T>(offset + static_cast<std::uint64_t>(data.size())),
        };
    }
    record.resource->Unmap(0, &writtenRange);
    return Result<void>::Ok();
}

auto D3D12Device::CopyBuffer(BufferHandle src, BufferHandle dst, std::uint64_t srcOffset,
                             std::uint64_t dstOffset, std::uint64_t size) -> Result<void> {
    if (!impl_ || !impl_->device_) {
        return Result<void>::Err(ErrorCode::NotInitialized,
                                 "D3D12 CopyBuffer requires an initialized device",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (impl_->deviceLostTracker_.IsDeviceLost()) {
        return Result<void>::Err(ErrorCode::DeviceLost, impl_->DeviceLostMessage("CopyBuffer"),
                                 duct::ErrorSubsystem::Rendering);
    }
    auto frameGuard = RequireNoActiveFrame(impl_->IsFrameInProgress(), "CopyBuffer");
    if (frameGuard.IsErr()) {
        return frameGuard;
    }

    auto srcRecordResult = impl_->registries_.buffers.Lookup(src, "CopyBuffer src");
    if (srcRecordResult.IsErr()) {
        return duct::PropagateError(std::move(srcRecordResult).TakeError(), "CopyBuffer");
    }
    auto dstRecordResult = impl_->registries_.buffers.Lookup(dst, "CopyBuffer dst");
    if (dstRecordResult.IsErr()) {
        return duct::PropagateError(std::move(dstRecordResult).TakeError(), "CopyBuffer");
    }
    D3D12BufferRecord& srcRecord = srcRecordResult.Unwrap().get();
    D3D12BufferRecord& dstRecord = dstRecordResult.Unwrap().get();
    if (!HasAnyFlag(srcRecord.desc.usage, BufferUsage::TransferSrc)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "CopyBuffer: src buffer must have TransferSrc usage",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (!HasAnyFlag(dstRecord.desc.usage, BufferUsage::TransferDst)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "CopyBuffer: dst buffer must have TransferDst usage",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (srcRecord.desc.memoryUsage == MemoryUsage::GpuToCpu) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "CopyBuffer: readback buffers cannot be D3D12 copy sources",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (dstRecord.desc.memoryUsage == MemoryUsage::CpuToGpu) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "CopyBuffer: upload buffers cannot be D3D12 copy destinations",
                                 duct::ErrorSubsystem::Rendering);
    }
    auto srcRange = CheckedRange(srcOffset, size, srcRecord.desc.size, "CopyBuffer", "src");
    if (srcRange.IsErr()) {
        return srcRange;
    }
    auto dstRange = CheckedRange(dstOffset, size, dstRecord.desc.size, "CopyBuffer", "dst");
    if (dstRange.IsErr()) {
        return dstRange;
    }
    if (src.index == dst.index && src.generation == dst.generation) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "CopyBuffer: same-buffer copies are unsupported by the blocking "
                                 "D3D12 helper",
                                 duct::ErrorSubsystem::Rendering);
    }

    auto commandResult = impl_->BeginInternalCopyCommandList("CopyBuffer");
    if (commandResult.IsErr()) {
        return Result<void>::Err(std::move(commandResult).TakeError());
    }
    auto command = std::move(commandResult).Unwrap();
    std::vector<D3D12_RESOURCE_BARRIER> beforeBarriers;
    std::vector<D3D12_RESOURCE_BARRIER> afterBarriers;
    if (srcRecord.desc.memoryUsage == MemoryUsage::GpuOnly) {
        AddTransitionBarrier(beforeBarriers, srcRecord.resource.Get(), srcRecord.nativeState,
                             D3D12_RESOURCE_STATE_COPY_SOURCE);
        AddTransitionBarrier(afterBarriers, srcRecord.resource.Get(),
                             D3D12_RESOURCE_STATE_COPY_SOURCE, srcRecord.nativeState);
    }
    if (dstRecord.desc.memoryUsage == MemoryUsage::GpuOnly) {
        AddTransitionBarrier(beforeBarriers, dstRecord.resource.Get(), dstRecord.nativeState,
                             D3D12_RESOURCE_STATE_COPY_DEST);
        AddTransitionBarrier(afterBarriers, dstRecord.resource.Get(),
                             D3D12_RESOURCE_STATE_COPY_DEST, dstRecord.nativeState);
    }
    if (!beforeBarriers.empty()) {
        command.commandList->ResourceBarrier(static_cast<UINT>(beforeBarriers.size()),
                                             beforeBarriers.data());
    }
    command.commandList->CopyBufferRegion(dstRecord.resource.Get(), dstOffset,
                                          srcRecord.resource.Get(), srcOffset, size);
    if (!afterBarriers.empty()) {
        command.commandList->ResourceBarrier(static_cast<UINT>(afterBarriers.size()),
                                             afterBarriers.data());
    }
    return impl_->SubmitAndWaitInternalCopy(command, "CopyBuffer");
}

auto D3D12Device::CopyBufferToTexture(BufferHandle src, TextureHandle dst,
                                      const BufferTextureCopyRegion& region) -> Result<void> {
    if (!impl_ || !impl_->device_) {
        return Result<void>::Err(ErrorCode::NotInitialized,
                                 "D3D12 CopyBufferToTexture requires an initialized device",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (impl_->deviceLostTracker_.IsDeviceLost()) {
        return Result<void>::Err(ErrorCode::DeviceLost,
                                 impl_->DeviceLostMessage("CopyBufferToTexture"),
                                 duct::ErrorSubsystem::Rendering);
    }
    auto frameGuard = RequireNoActiveFrame(impl_->IsFrameInProgress(), "CopyBufferToTexture");
    if (frameGuard.IsErr()) {
        return frameGuard;
    }

    auto srcRecordResult = impl_->registries_.buffers.Lookup(src, "CopyBufferToTexture src");
    if (srcRecordResult.IsErr()) {
        return duct::PropagateError(std::move(srcRecordResult).TakeError(), "CopyBufferToTexture");
    }
    auto dstRecordResult = impl_->registries_.textures.Lookup(dst, "CopyBufferToTexture dst");
    if (dstRecordResult.IsErr()) {
        return duct::PropagateError(std::move(dstRecordResult).TakeError(), "CopyBufferToTexture");
    }
    D3D12BufferRecord& srcRecord = srcRecordResult.Unwrap().get();
    D3D12TextureRecord& dstRecord = dstRecordResult.Unwrap().get();
    if (!HasAnyFlag(srcRecord.desc.usage, BufferUsage::TransferSrc)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "CopyBufferToTexture: src buffer must have TransferSrc usage",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (srcRecord.desc.memoryUsage == MemoryUsage::GpuToCpu) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "CopyBufferToTexture: readback buffers cannot be D3D12 copy sources",
            duct::ErrorSubsystem::Rendering);
    }
    if (!HasAnyFlag(dstRecord.desc.usage, TextureUsage::TransferDst)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "CopyBufferToTexture: dst texture must have TransferDst usage",
                                 duct::ErrorSubsystem::Rendering);
    }

    auto bppResult = ValidateTextureCopyRegion(dstRecord.desc, region, "CopyBufferToTexture");
    if (bppResult.IsErr()) {
        return Result<void>::Err(std::move(bppResult).TakeError());
    }
    auto footprintResult = BuildD3D12CopyFootprint(
        dstRecord.desc.format, region.width, region.height, region.bufferRowLength,
        region.bufferOffset, bppResult.Unwrap(), "CopyBufferToTexture");
    if (footprintResult.IsErr()) {
        return Result<void>::Err(std::move(footprintResult).TakeError());
    }
    const D3D12CopyFootprint footprint = footprintResult.Unwrap();
    auto srcRange = CheckedRange(region.bufferOffset, footprint.requiredBytes, srcRecord.desc.size,
                                 "CopyBufferToTexture", "source");
    if (srcRange.IsErr()) {
        return srcRange;
    }

    auto commandResult = impl_->BeginInternalCopyCommandList("CopyBufferToTexture");
    if (commandResult.IsErr()) {
        return Result<void>::Err(std::move(commandResult).TakeError());
    }
    auto command = std::move(commandResult).Unwrap();
    std::vector<D3D12_RESOURCE_BARRIER> beforeBarriers;
    std::vector<D3D12_RESOURCE_BARRIER> afterBarriers;
    if (srcRecord.desc.memoryUsage == MemoryUsage::GpuOnly) {
        AddTransitionBarrier(beforeBarriers, srcRecord.resource.Get(), srcRecord.nativeState,
                             D3D12_RESOURCE_STATE_COPY_SOURCE);
        AddTransitionBarrier(afterBarriers, srcRecord.resource.Get(),
                             D3D12_RESOURCE_STATE_COPY_SOURCE, srcRecord.nativeState);
    }
    AddTransitionBarrier(beforeBarriers, dstRecord.resource.Get(), dstRecord.nativeState,
                         D3D12_RESOURCE_STATE_COPY_DEST);
    AddTransitionBarrier(afterBarriers, dstRecord.resource.Get(), D3D12_RESOURCE_STATE_COPY_DEST,
                         dstRecord.nativeState);
    if (!beforeBarriers.empty()) {
        command.commandList->ResourceBarrier(static_cast<UINT>(beforeBarriers.size()),
                                             beforeBarriers.data());
    }

    D3D12_TEXTURE_COPY_LOCATION srcLocation{};
    srcLocation.pResource = srcRecord.resource.Get();
    srcLocation.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
    srcLocation.PlacedFootprint = footprint.footprint;

    D3D12_TEXTURE_COPY_LOCATION dstLocation{};
    dstLocation.pResource = dstRecord.resource.Get();
    dstLocation.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    dstLocation.SubresourceIndex = SubresourceIndex(dstRecord.desc, region.subresource);

    command.commandList->CopyTextureRegion(&dstLocation, region.offsetX, region.offsetY,
                                           region.offsetZ, &srcLocation, nullptr);
    if (!afterBarriers.empty()) {
        command.commandList->ResourceBarrier(static_cast<UINT>(afterBarriers.size()),
                                             afterBarriers.data());
    }
    return impl_->SubmitAndWaitInternalCopy(command, "CopyBufferToTexture");
}

auto D3D12Device::ReadBuffer(BufferHandle handle, std::uint64_t offset, std::span<std::byte> dst)
    -> Result<void> {
    if (!impl_ || !impl_->device_) {
        return Result<void>::Err(ErrorCode::NotInitialized,
                                 "D3D12 ReadBuffer requires an initialized device",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (impl_->deviceLostTracker_.IsDeviceLost()) {
        return Result<void>::Err(ErrorCode::DeviceLost, impl_->DeviceLostMessage("ReadBuffer"),
                                 duct::ErrorSubsystem::Rendering);
    }
    auto frameGuard = RequireNoActiveFrame(impl_->IsFrameInProgress(), "ReadBuffer");
    if (frameGuard.IsErr()) {
        return frameGuard;
    }
    if (dst.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData, "ReadBuffer: empty destination span",
                                 duct::ErrorSubsystem::Rendering);
    }

    auto recordResult = impl_->registries_.buffers.Lookup(handle, "ReadBuffer");
    if (recordResult.IsErr()) {
        return Result<void>::Err(std::move(recordResult).TakeError());
    }
    D3D12BufferRecord& record = recordResult.Unwrap().get();
    if (record.desc.memoryUsage != MemoryUsage::GpuToCpu) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ReadBuffer: buffer must be MemoryUsage::GpuToCpu",
                                 duct::ErrorSubsystem::Rendering);
    }
    auto range = CheckedRange(offset, dst.size(), record.desc.size, "ReadBuffer", "read");
    if (range.IsErr()) {
        return range;
    }

    auto waitResult = impl_->frameExecutor_.WaitForLastSubmittedGpuProgress(
        "ID3D12Fence::SetEventOnCompletion(ReadBuffer)");
    if (waitResult.IsErr()) {
        return waitResult;
    }
    if (impl_->frameExecutor_.GetLastSubmittedGpuProgress().IsValid()) {
        impl_->ReleaseCompletedRetirements();
    }

    const D3D12_RANGE readRange{
        static_cast<SIZE_T>(offset),
        static_cast<SIZE_T>(offset + static_cast<std::uint64_t>(dst.size())),
    };
    void* mapped = nullptr;
    HRESULT result = record.resource->Map(0, &readRange, &mapped);
    if (FAILED(result)) {
        return Result<void>::Err(MakeD3D12Error(impl_->deviceLostTracker_,
                                                "ID3D12Resource::Map(ReadBuffer)", result,
                                                impl_->device_.Get()));
    }
    const auto* mappedBytes = static_cast<const std::byte*>(mapped) + offset;
    std::memcpy(dst.data(), mappedBytes, dst.size());
    const D3D12_RANGE writtenRange{0, 0};
    record.resource->Unmap(0, &writtenRange);
    return Result<void>::Ok();
}

auto D3D12Device::CopyTextureToBuffer(TextureHandle src, BufferHandle dst,
                                      const BufferTextureCopyRegion& region) -> Result<void> {
    if (!impl_ || !impl_->device_) {
        return Result<void>::Err(ErrorCode::NotInitialized,
                                 "D3D12 CopyTextureToBuffer requires an initialized device",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (impl_->deviceLostTracker_.IsDeviceLost()) {
        return Result<void>::Err(ErrorCode::DeviceLost,
                                 impl_->DeviceLostMessage("CopyTextureToBuffer"),
                                 duct::ErrorSubsystem::Rendering);
    }
    auto frameGuard = RequireNoActiveFrame(impl_->IsFrameInProgress(), "CopyTextureToBuffer");
    if (frameGuard.IsErr()) {
        return frameGuard;
    }

    auto srcRecordResult = impl_->registries_.textures.Lookup(src, "CopyTextureToBuffer src");
    if (srcRecordResult.IsErr()) {
        return duct::PropagateError(std::move(srcRecordResult).TakeError(), "CopyTextureToBuffer");
    }
    auto dstRecordResult = impl_->registries_.buffers.Lookup(dst, "CopyTextureToBuffer dst");
    if (dstRecordResult.IsErr()) {
        return duct::PropagateError(std::move(dstRecordResult).TakeError(), "CopyTextureToBuffer");
    }
    D3D12TextureRecord& srcRecord = srcRecordResult.Unwrap().get();
    D3D12BufferRecord& dstRecord = dstRecordResult.Unwrap().get();
    if (!HasAnyFlag(srcRecord.desc.usage, TextureUsage::TransferSrc)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "CopyTextureToBuffer: src texture must have TransferSrc usage",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (!HasAnyFlag(dstRecord.desc.usage, BufferUsage::TransferDst)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "CopyTextureToBuffer: dst buffer must have TransferDst usage",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (dstRecord.desc.memoryUsage == MemoryUsage::CpuToGpu) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "CopyTextureToBuffer: upload buffers cannot be D3D12 copy destinations",
            duct::ErrorSubsystem::Rendering);
    }

    auto bppResult = ValidateTextureCopyRegion(srcRecord.desc, region, "CopyTextureToBuffer");
    if (bppResult.IsErr()) {
        return Result<void>::Err(std::move(bppResult).TakeError());
    }
    auto footprintResult = BuildD3D12CopyFootprint(
        srcRecord.desc.format, region.width, region.height, region.bufferRowLength,
        region.bufferOffset, bppResult.Unwrap(), "CopyTextureToBuffer");
    if (footprintResult.IsErr()) {
        return Result<void>::Err(std::move(footprintResult).TakeError());
    }
    const D3D12CopyFootprint footprint = footprintResult.Unwrap();
    auto dstRange = CheckedRange(region.bufferOffset, footprint.requiredBytes, dstRecord.desc.size,
                                 "CopyTextureToBuffer", "destination");
    if (dstRange.IsErr()) {
        return dstRange;
    }

    auto commandResult = impl_->BeginInternalCopyCommandList("CopyTextureToBuffer");
    if (commandResult.IsErr()) {
        return Result<void>::Err(std::move(commandResult).TakeError());
    }
    auto command = std::move(commandResult).Unwrap();
    std::vector<D3D12_RESOURCE_BARRIER> beforeBarriers;
    std::vector<D3D12_RESOURCE_BARRIER> afterBarriers;
    AddTransitionBarrier(beforeBarriers, srcRecord.resource.Get(), srcRecord.nativeState,
                         D3D12_RESOURCE_STATE_COPY_SOURCE);
    AddTransitionBarrier(afterBarriers, srcRecord.resource.Get(), D3D12_RESOURCE_STATE_COPY_SOURCE,
                         srcRecord.nativeState);
    if (dstRecord.desc.memoryUsage == MemoryUsage::GpuOnly) {
        AddTransitionBarrier(beforeBarriers, dstRecord.resource.Get(), dstRecord.nativeState,
                             D3D12_RESOURCE_STATE_COPY_DEST);
        AddTransitionBarrier(afterBarriers, dstRecord.resource.Get(),
                             D3D12_RESOURCE_STATE_COPY_DEST, dstRecord.nativeState);
    }
    if (!beforeBarriers.empty()) {
        command.commandList->ResourceBarrier(static_cast<UINT>(beforeBarriers.size()),
                                             beforeBarriers.data());
    }

    D3D12_TEXTURE_COPY_LOCATION srcLocation{};
    srcLocation.pResource = srcRecord.resource.Get();
    srcLocation.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    srcLocation.SubresourceIndex = SubresourceIndex(srcRecord.desc, region.subresource);

    D3D12_TEXTURE_COPY_LOCATION dstLocation{};
    dstLocation.pResource = dstRecord.resource.Get();
    dstLocation.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
    dstLocation.PlacedFootprint = footprint.footprint;

    const D3D12_BOX srcBox{
        region.offsetX,
        region.offsetY,
        region.offsetZ,
        region.offsetX + region.width,
        region.offsetY + region.height,
        region.offsetZ + region.depth,
    };
    command.commandList->CopyTextureRegion(&dstLocation, 0, 0, 0, &srcLocation, &srcBox);
    if (!afterBarriers.empty()) {
        command.commandList->ResourceBarrier(static_cast<UINT>(afterBarriers.size()),
                                             afterBarriers.data());
    }
    return impl_->SubmitAndWaitInternalCopy(command, "CopyTextureToBuffer");
}

auto D3D12Device::CreateShaderModule(const ShaderModuleDesc& desc) -> Result<ShaderHandle> {
    if (!impl_ || !impl_->device_) {
        return Result<ShaderHandle>::Err(ErrorCode::NotInitialized,
                                         "D3D12 CreateShaderModule requires an initialized device",
                                         duct::ErrorSubsystem::Rendering);
    }
    if (impl_->deviceLostTracker_.IsDeviceLost()) {
        return Result<ShaderHandle>::Err(ErrorCode::DeviceLost,
                                         impl_->DeviceLostMessage("CreateShaderModule"),
                                         duct::ErrorSubsystem::Rendering);
    }

    auto moduleResult = D3D12ShaderModule::Create(desc);
    if (moduleResult.IsErr()) {
        return duct::PropagateError(std::move(moduleResult).TakeError(),
                                    "D3D12Device::CreateShaderModule");
    }

    const ShaderHandle handle = impl_->registries_.shaderModules.Allocate(desc.debugName);
    auto recordResult = impl_->registries_.shaderModules.Lookup(handle, "CreateShaderModule");
    if (recordResult.IsErr()) {
        impl_->registries_.shaderModules.Destroy(handle);
        return Result<ShaderHandle>::Err(std::move(recordResult).TakeError());
    }

    D3D12ShaderModuleRecord& record = recordResult.Unwrap().get();
    record.debugName = D3D12DebugName(desc.debugName);
    record.stage = desc.stage;
    record.format = desc.format;
    record.module = std::move(moduleResult).Unwrap();

    return Result<ShaderHandle>::Ok(handle);
}

void D3D12Device::DestroyShaderModule(ShaderHandle handle) noexcept {
    if (!impl_) {
        return;
    }
    auto recordResult = impl_->registries_.shaderModules.Lookup(handle, "DestroyShaderModule");
    if (recordResult.IsOk()) {
        D3D12ShaderModuleRecord& record = recordResult.Unwrap().get();
        record.module = D3D12ShaderModule{};
    }
    impl_->registries_.shaderModules.Destroy(handle);
}

auto D3D12Device::CreatePipelineLayout(const PipelineLayoutDesc& desc) -> Result<PipelineHandle> {
    if (!impl_ || !impl_->device_) {
        return Result<PipelineHandle>::Err(
            ErrorCode::NotInitialized, "D3D12 CreatePipelineLayout requires an initialized device",
            duct::ErrorSubsystem::Rendering);
    }
    if (impl_->deviceLostTracker_.IsDeviceLost()) {
        return Result<PipelineHandle>::Err(ErrorCode::DeviceLost,
                                           impl_->DeviceLostMessage("CreatePipelineLayout"),
                                           duct::ErrorSubsystem::Rendering);
    }
    auto validation = Validate(desc);
    if (validation.IsErr()) {
        return Result<PipelineHandle>::Err(std::move(validation).TakeError());
    }

    std::vector<BindGroupLayoutHandle> bindGroupLayoutHandles;
    bindGroupLayoutHandles.reserve(desc.bindGroupLayouts.size());
    std::vector<std::vector<BindGroupLayoutEntry>> layoutBindingCopies;
    layoutBindingCopies.reserve(desc.bindGroupLayouts.size());
    std::vector<BindGroupLayoutDesc> bindGroupLayoutDescs;
    bindGroupLayoutDescs.reserve(desc.bindGroupLayouts.size());

    for (BindGroupLayoutHandle layout : desc.bindGroupLayouts) {
        auto layoutRecord =
            impl_->registries_.bindGroupLayouts.Lookup(layout, "CreatePipelineLayout");
        if (layoutRecord.IsErr()) {
            return Result<PipelineHandle>::Err(std::move(layoutRecord).TakeError());
        }
        const D3D12BindGroupLayoutRecord& layoutData = layoutRecord.Unwrap().get();
        bindGroupLayoutHandles.push_back(layout);
        std::vector<BindGroupLayoutEntry>& bindingCopy =
            layoutBindingCopies.emplace_back(layoutData.bindings);
        bindGroupLayoutDescs.push_back(BindGroupLayoutDesc{
            .bindings = std::span<const BindGroupLayoutEntry>(bindingCopy),
            .debugName = layoutData.debugName.c_str(),
        });
    }

    std::vector<PushConstantRange> pushConstantRanges(desc.pushConstantRanges.begin(),
                                                      desc.pushConstantRanges.end());

    D3D12RootSignatureDesc rootSignatureDesc;
    rootSignatureDesc.bindGroupLayouts = std::span<const BindGroupLayoutDesc>(bindGroupLayoutDescs);
    rootSignatureDesc.pushConstantRanges = std::span<const PushConstantRange>(pushConstantRanges);
    rootSignatureDesc.debugName = desc.debugName;
    rootSignatureDesc.enableDebugLabels = impl_->enableDebugLabels_;

    auto rootSignatureResult = D3D12RootSignature::Create(*impl_->device_.Get(), rootSignatureDesc);
    if (rootSignatureResult.IsErr()) {
        return duct::PropagateError(std::move(rootSignatureResult).TakeError(),
                                    "D3D12Device::CreatePipelineLayout");
    }
    D3D12RootSignature rootSignature = std::move(rootSignatureResult).Unwrap();
    D3D12RootSignaturePlan rootSignaturePlan = rootSignature.Plan();

    const PipelineHandle handle = impl_->registries_.pipelineLayouts.Allocate(desc.debugName);
    auto recordResult = impl_->registries_.pipelineLayouts.Lookup(handle, "CreatePipelineLayout");
    if (recordResult.IsErr()) {
        impl_->registries_.pipelineLayouts.Destroy(handle);
        return Result<PipelineHandle>::Err(std::move(recordResult).TakeError());
    }

    D3D12PipelineLayoutRecord& record = recordResult.Unwrap().get();
    record.debugName = D3D12DebugName(desc.debugName);
    record.bindGroupLayouts = std::move(bindGroupLayoutHandles);
    record.pushConstantRanges = std::move(pushConstantRanges);
    record.rootSignature = std::move(rootSignature);
    record.rootSignaturePlan = std::move(rootSignaturePlan);

    return Result<PipelineHandle>::Ok(handle);
}

void D3D12Device::DestroyPipelineLayout(PipelineHandle handle) noexcept {
    if (!impl_) {
        return;
    }
    if (impl_->IsFrameInProgress()) {
        DUCT_LOG_ERROR(log::Category{"D3D12"},
                       "DestroyPipelineLayout rejected while a D3D12 frame is active");
        return;
    }
    auto recordResult = impl_->registries_.pipelineLayouts.Lookup(handle, "DestroyPipelineLayout");
    if (recordResult.IsErr()) {
        return;
    }
    D3D12PipelineLayoutRecord& record = recordResult.Unwrap().get();
    if (record.lastUseProgress.IsValid()) {
        auto retire = impl_->registries_.pipelineLayouts.Retire(handle, record.lastUseProgress,
                                                                "DestroyPipelineLayout");
        if (retire.IsErr()) {
            DUCT_LOG_ERROR_OBJECT(log::Category{"D3D12"}, retire.GetError());
        }
        impl_->ReleaseCompletedRetirements();
        return;
    }
    record.bindGroupLayouts.clear();
    record.pushConstantRanges.clear();
    record.rootSignature = D3D12RootSignature{};
    record.rootSignaturePlan = D3D12RootSignaturePlan{};
    impl_->registries_.pipelineLayouts.Destroy(handle);
}

auto D3D12Device::CreateGraphicsPipeline(const GraphicsPipelineDesc& desc)
    -> Result<PipelineHandle> {
    if (!impl_ || !impl_->device_) {
        return Result<PipelineHandle>::Err(
            ErrorCode::NotInitialized,
            "D3D12 CreateGraphicsPipeline requires an initialized device",
            duct::ErrorSubsystem::Rendering);
    }
    if (impl_->deviceLostTracker_.IsDeviceLost()) {
        return Result<PipelineHandle>::Err(ErrorCode::DeviceLost,
                                           impl_->DeviceLostMessage("CreateGraphicsPipeline"),
                                           duct::ErrorSubsystem::Rendering);
    }
    auto validation = Validate(desc);
    if (validation.IsErr()) {
        return Result<PipelineHandle>::Err(std::move(validation).TakeError());
    }
    if (desc.vertexBuffers.size() > 1) {
        return Result<PipelineHandle>::Err(
            ErrorCode::InvalidData,
            "D3D12 CreateGraphicsPipeline currently supports one vertex buffer binding",
            duct::ErrorSubsystem::Rendering);
    }
    if (!desc.vertexBuffers.empty() && desc.vertexBuffers[0].binding != 0) {
        return Result<PipelineHandle>::Err(
            ErrorCode::InvalidData, "D3D12 CreateGraphicsPipeline vertex buffer binding must be 0",
            duct::ErrorSubsystem::Rendering);
    }

    auto layoutRecord =
        impl_->registries_.pipelineLayouts.Lookup(desc.pipelineLayout, "CreateGraphicsPipeline");
    if (layoutRecord.IsErr()) {
        return Result<PipelineHandle>::Err(std::move(layoutRecord).TakeError());
    }
    auto vertexShaderRecord =
        impl_->registries_.shaderModules.Lookup(desc.vertexShader, "CreateGraphicsPipeline");
    if (vertexShaderRecord.IsErr()) {
        return Result<PipelineHandle>::Err(std::move(vertexShaderRecord).TakeError());
    }
    auto fragmentShaderRecord =
        impl_->registries_.shaderModules.Lookup(desc.fragmentShader, "CreateGraphicsPipeline");
    if (fragmentShaderRecord.IsErr()) {
        return Result<PipelineHandle>::Err(std::move(fragmentShaderRecord).TakeError());
    }

    const D3D12PipelineLayoutRecord& layoutData = layoutRecord.Unwrap().get();
    const D3D12ShaderModuleRecord& vertexShaderData = vertexShaderRecord.Unwrap().get();
    const D3D12ShaderModuleRecord& fragmentShaderData = fragmentShaderRecord.Unwrap().get();
    if (vertexShaderData.format != ShaderBytecodeFormat::Dxil ||
        !vertexShaderData.module.IsValid()) {
        return Result<PipelineHandle>::Err(
            ErrorCode::InvalidData,
            "D3D12 CreateGraphicsPipeline requires a live DXIL vertex shader module",
            duct::ErrorSubsystem::Rendering);
    }
    if (fragmentShaderData.format != ShaderBytecodeFormat::Dxil ||
        !fragmentShaderData.module.IsValid()) {
        return Result<PipelineHandle>::Err(
            ErrorCode::InvalidData,
            "D3D12 CreateGraphicsPipeline requires a live DXIL fragment shader module",
            duct::ErrorSubsystem::Rendering);
    }

    D3D12GraphicsPipelineDesc pipelineDesc;
    pipelineDesc.vertexShader = &vertexShaderData.module;
    pipelineDesc.fragmentShader = &fragmentShaderData.module;
    pipelineDesc.rootSignature = &layoutData.rootSignature;
    pipelineDesc.colorAttachmentFormat = desc.colorAttachmentFormat;
    pipelineDesc.topology = desc.topology;
    pipelineDesc.vertexBuffers = desc.vertexBuffers;
    pipelineDesc.depthStencil = desc.depthStencil;
    pipelineDesc.colorBlend = desc.colorBlend;
    pipelineDesc.debugName = desc.debugName;
    pipelineDesc.enableDebugLabels = impl_->enableDebugLabels_;

    auto pipelineResult = D3D12GraphicsPipeline::Create(*impl_->device_.Get(), pipelineDesc);
    if (pipelineResult.IsErr()) {
        return duct::PropagateError(std::move(pipelineResult).TakeError(),
                                    "D3D12Device::CreateGraphicsPipeline");
    }

    const PipelineHandle handle = impl_->registries_.graphicsPipelines.Allocate(desc.debugName);
    auto recordResult =
        impl_->registries_.graphicsPipelines.Lookup(handle, "CreateGraphicsPipeline");
    if (recordResult.IsErr()) {
        impl_->registries_.graphicsPipelines.Destroy(handle);
        return Result<PipelineHandle>::Err(std::move(recordResult).TakeError());
    }

    D3D12GraphicsPipelineRecord& record = recordResult.Unwrap().get();
    record.debugName = D3D12DebugName(desc.debugName);
    record.vertexShader = desc.vertexShader;
    record.fragmentShader = desc.fragmentShader;
    record.pipelineLayout = desc.pipelineLayout;
    record.colorAttachmentFormat = desc.colorAttachmentFormat;
    record.depthAttachmentFormat = desc.depthStencil.depthAttachmentFormat;
    record.topology = desc.topology;
    record.vertexStride = desc.vertexBuffers.empty() ? 0u : desc.vertexBuffers[0].stride;
    record.pipeline = std::move(pipelineResult).Unwrap();

    return Result<PipelineHandle>::Ok(handle);
}

void D3D12Device::DestroyGraphicsPipeline(PipelineHandle handle) noexcept {
    if (!impl_) {
        return;
    }
    if (impl_->IsFrameInProgress()) {
        DUCT_LOG_ERROR(log::Category{"D3D12"},
                       "DestroyGraphicsPipeline rejected while a D3D12 frame is active");
        return;
    }
    auto recordResult =
        impl_->registries_.graphicsPipelines.Lookup(handle, "DestroyGraphicsPipeline");
    if (recordResult.IsErr()) {
        return;
    }
    D3D12GraphicsPipelineRecord& record = recordResult.Unwrap().get();
    if (record.lastUseProgress.IsValid()) {
        auto retire = impl_->registries_.graphicsPipelines.Retire(handle, record.lastUseProgress,
                                                                  "DestroyGraphicsPipeline");
        if (retire.IsErr()) {
            DUCT_LOG_ERROR_OBJECT(log::Category{"D3D12"}, retire.GetError());
        }
        impl_->ReleaseCompletedRetirements();
        return;
    }
    record.pipeline = D3D12GraphicsPipeline{};
    impl_->registries_.graphicsPipelines.Destroy(handle);
}

auto D3D12Device::CreateTexture(const TextureDesc& desc) -> Result<TextureHandle> {
    if (!impl_ || !impl_->device_) {
        return Result<TextureHandle>::Err(ErrorCode::NotInitialized,
                                          "D3D12 CreateTexture requires an initialized device",
                                          duct::ErrorSubsystem::Rendering);
    }
    if (impl_->deviceLostTracker_.IsDeviceLost()) {
        return Result<TextureHandle>::Err(ErrorCode::DeviceLost,
                                          impl_->DeviceLostMessage("CreateTexture"),
                                          duct::ErrorSubsystem::Rendering);
    }
    auto validation = Validate(desc);
    if (validation.IsErr()) {
        return Result<TextureHandle>::Err(std::move(validation).TakeError());
    }
    auto createInfo = MakeD3D12TextureAllocationCreateInfo(desc);
    if (createInfo.IsErr()) {
        return Result<TextureHandle>::Err(std::move(createInfo).TakeError());
    }
    auto resourceDesc = MakeD3D12TextureResourceDesc(desc);
    if (resourceDesc.IsErr()) {
        return Result<TextureHandle>::Err(std::move(resourceDesc).TakeError());
    }
    auto optimizedClearValue = MakeD3D12OptimizedClearValue(desc);
    if (optimizedClearValue.IsErr()) {
        return Result<TextureHandle>::Err(std::move(optimizedClearValue).TakeError());
    }

    constexpr D3D12_RESOURCE_STATES kNativeInitialState = D3D12_RESOURCE_STATE_COMMON;
    const auto& clearValue = optimizedClearValue.Unwrap();
    auto resource = impl_->gpuAllocator_.CreateCommittedResource(
        createInfo.Unwrap(), resourceDesc.Unwrap(), kNativeInitialState,
        clearValue.has_value() ? &*clearValue : nullptr);
    if (resource.IsErr()) {
        return Result<TextureHandle>::Err(std::move(resource).TakeError());
    }
    D3D12GpuResourceAllocation allocation = std::move(resource).Unwrap();

    const TextureHandle handle = impl_->registries_.textures.Allocate(desc.debugName);
    auto recordResult = impl_->registries_.textures.Lookup(handle, "CreateTexture");
    if (recordResult.IsErr()) {
        impl_->gpuAllocator_.Release(allocation);
        impl_->registries_.textures.Destroy(handle);
        return Result<TextureHandle>::Err(std::move(recordResult).TakeError());
    }
    D3D12TextureRecord& record = recordResult.Unwrap().get();
    record.resource = std::move(allocation.resource);
    record.allocation = std::move(allocation.allocation);
    record.desc = desc;
    record.info = MakeTextureInfo(desc);
    record.debugName = D3D12DebugName(desc.debugName);
    record.currentState = ResourceState::Common;
    record.nativeState = kNativeInitialState;
    auto views = impl_->CreateTextureAttachmentViews(record);
    if (views.IsErr()) {
        impl_->gpuAllocator_.Release(record.allocation);
        record.resource.Reset();
        impl_->registries_.textures.Destroy(handle);
        return Result<TextureHandle>::Err(std::move(views).TakeError());
    }
    return Result<TextureHandle>::Ok(handle);
}

void D3D12Device::DestroyTexture(TextureHandle handle) noexcept {
    if (!impl_) {
        return;
    }
    if (impl_->IsFrameInProgress()) {
        DUCT_LOG_ERROR(log::Category{"D3D12"},
                       "DestroyTexture rejected while a D3D12 frame is active");
        return;
    }
    auto recordResult = impl_->registries_.textures.Lookup(handle, "DestroyTexture");
    if (recordResult.IsErr()) {
        return;
    }
    D3D12TextureRecord& record = recordResult.Unwrap().get();
    if (record.lastUseProgress.IsValid()) {
        auto retire =
            impl_->registries_.textures.Retire(handle, record.lastUseProgress, "DestroyTexture");
        if (retire.IsErr()) {
            DUCT_LOG_ERROR_OBJECT(log::Category{"D3D12"}, retire.GetError());
        }
        impl_->ReleaseCompletedRetirements();
        return;
    }
    impl_->ReleaseTextureResources(record);
    impl_->registries_.textures.Destroy(handle);
}

auto D3D12Device::GetTextureInfo(TextureHandle handle) const -> Result<TextureInfo> {
    if (!impl_) {
        return Result<TextureInfo>::Err(ErrorCode::NotInitialized,
                                        "D3D12 GetTextureInfo requires an initialized device",
                                        duct::ErrorSubsystem::Rendering);
    }
    auto record = impl_->registries_.textures.Lookup(handle, "GetTextureInfo");
    if (record.IsErr()) {
        return Result<TextureInfo>::Err(std::move(record).TakeError());
    }
    return Result<TextureInfo>::Ok(record.Unwrap().get().info);
}

auto D3D12Device::CreateAccelerationStructure(const AccelerationStructureDesc& desc)
    -> Result<AccelerationStructureHandle> {
    auto validation = Validate(desc);
    if (validation.IsErr()) {
        return Result<AccelerationStructureHandle>::Err(std::move(validation).TakeError());
    }
    return Result<AccelerationStructureHandle>::Err(
        ErrorCode::InvalidData,
        "D3D12 CreateAccelerationStructure requires native acceleration-structure allocation and "
        "DXR build ownership before storage can be created",
        duct::ErrorSubsystem::Rendering);
}

void D3D12Device::DestroyAccelerationStructure(AccelerationStructureHandle handle) noexcept {
    if (impl_) {
        impl_->registries_.accelerationStructures.Destroy(handle);
    }
}

auto D3D12Device::GetAccelerationStructureInfo(AccelerationStructureHandle handle) const
    -> Result<AccelerationStructureInfo> {
    if (!impl_) {
        return Result<AccelerationStructureInfo>::Err(
            ErrorCode::NotInitialized,
            "D3D12 GetAccelerationStructureInfo requires an initialized device",
            duct::ErrorSubsystem::Rendering);
    }
    auto record =
        impl_->registries_.accelerationStructures.Lookup(handle, "GetAccelerationStructureInfo");
    if (record.IsErr()) {
        return Result<AccelerationStructureInfo>::Err(std::move(record).TakeError());
    }
    return Result<AccelerationStructureInfo>::Ok(record.Unwrap().get().info);
}

auto D3D12Device::CreateSampler(const SamplerDesc& desc) -> Result<SamplerHandle> {
    if (!impl_) {
        return Result<SamplerHandle>::Err(ErrorCode::NotInitialized,
                                          "D3D12 CreateSampler requires an initialized device",
                                          duct::ErrorSubsystem::Rendering);
    }
    auto validation = Validate(desc);
    if (validation.IsErr()) {
        return Result<SamplerHandle>::Err(std::move(validation).TakeError());
    }
    auto nativeDesc = BuildD3D12SamplerDesc(desc);
    if (nativeDesc.IsErr()) {
        return Result<SamplerHandle>::Err(std::move(nativeDesc).TakeError());
    }

    const SamplerHandle handle = impl_->registries_.samplers.Allocate(desc.debugName);
    auto recordResult = impl_->registries_.samplers.Lookup(handle, "CreateSampler");
    if (recordResult.IsErr()) {
        return Result<SamplerHandle>::Err(std::move(recordResult).TakeError());
    }
    D3D12SamplerRecord& record = recordResult.Unwrap().get();
    record.desc = desc;
    record.debugName = D3D12DebugName(desc.debugName);
    return Result<SamplerHandle>::Ok(handle);
}

void D3D12Device::DestroySampler(SamplerHandle handle) noexcept {
    if (impl_) {
        impl_->registries_.samplers.Destroy(handle);
    }
}

auto D3D12Device::CreateBindGroupLayout(const BindGroupLayoutDesc& desc)
    -> Result<BindGroupLayoutHandle> {
    if (!impl_ || !impl_->device_) {
        return Result<BindGroupLayoutHandle>::Err(
            ErrorCode::NotInitialized, "D3D12 CreateBindGroupLayout requires an initialized device",
            duct::ErrorSubsystem::Rendering);
    }
    auto validation = Validate(desc);
    if (validation.IsErr()) {
        return Result<BindGroupLayoutHandle>::Err(std::move(validation).TakeError());
    }

    const BindGroupLayoutHandle handle =
        impl_->registries_.bindGroupLayouts.Allocate(desc.debugName);
    auto recordResult = impl_->registries_.bindGroupLayouts.Lookup(handle, "CreateBindGroupLayout");
    if (recordResult.IsErr()) {
        impl_->registries_.bindGroupLayouts.Destroy(handle);
        return Result<BindGroupLayoutHandle>::Err(std::move(recordResult).TakeError());
    }

    D3D12BindGroupLayoutRecord& record = recordResult.Unwrap().get();
    record.bindings.assign(desc.bindings.begin(), desc.bindings.end());
    return Result<BindGroupLayoutHandle>::Ok(handle);
}

void D3D12Device::DestroyBindGroupLayout(BindGroupLayoutHandle handle) noexcept {
    if (impl_) {
        impl_->registries_.bindGroupLayouts.Destroy(handle);
    }
}

auto D3D12Device::AllocateBindGroup(BindGroupLayoutHandle layout) -> Result<BindGroupHandle> {
    if (!impl_) {
        return Result<BindGroupHandle>::Err(
            ErrorCode::NotInitialized, "D3D12 AllocateBindGroup requires an initialized device",
            duct::ErrorSubsystem::Rendering);
    }
    if (impl_->deviceLostTracker_.IsDeviceLost()) {
        return Result<BindGroupHandle>::Err(ErrorCode::DeviceLost,
                                            impl_->DeviceLostMessage("AllocateBindGroup"),
                                            duct::ErrorSubsystem::Rendering);
    }
    auto layoutRecord = impl_->registries_.bindGroupLayouts.Lookup(layout, "AllocateBindGroup");
    if (layoutRecord.IsErr()) {
        return Result<BindGroupHandle>::Err(std::move(layoutRecord).TakeError());
    }
    const D3D12BindGroupLayoutRecord& layoutData = layoutRecord.Unwrap().get();
    const BindGroupHandle handle =
        impl_->registries_.bindGroups.Allocate(layoutData.debugName.c_str());
    auto bindGroupRecord = impl_->registries_.bindGroups.Lookup(handle, "AllocateBindGroup");
    if (bindGroupRecord.IsErr()) {
        impl_->registries_.bindGroups.Destroy(handle);
        return Result<BindGroupHandle>::Err(std::move(bindGroupRecord).TakeError());
    }

    D3D12BindGroupRecord& record = bindGroupRecord.Unwrap().get();
    record.layout = layout;
    record.descriptors.reserve(layoutData.bindings.size());

    auto failAllocation = [&](Error error) -> Result<BindGroupHandle> {
        auto release = impl_->ReleaseBindGroupDescriptors(record, "AllocateBindGroup rollback");
        impl_->registries_.bindGroups.Destroy(handle);
        if (release.IsErr()) {
            error = std::move(error).WithRelated(
                std::move(release).TakeError().WithContext("AllocateBindGroup rollback failed"));
        }
        return Result<BindGroupHandle>::Err(std::move(error));
    };

    for (const BindGroupLayoutEntry& binding : layoutData.bindings) {
        D3D12BindGroupRecord::DescriptorSlot slot;
        slot.binding = binding.binding;
        slot.type = binding.type;

        auto allocateView = [&]() -> Result<void> {
            auto allocation = impl_->descriptorStorage_.Allocate(D3D12DescriptorHeapKind::View);
            if (allocation.IsErr()) {
                return Result<void>::Err(std::move(allocation)
                                             .TakeError()
                                             .WithContext("D3D12 AllocateBindGroup binding=" +
                                                          std::to_string(binding.binding) +
                                                          " view descriptor allocation failed"));
            }
            slot.view = allocation.Unwrap();
            slot.hasView = true;
            return Result<void>::Ok();
        };

        auto allocateSampler = [&]() -> Result<void> {
            auto allocation = impl_->descriptorStorage_.Allocate(D3D12DescriptorHeapKind::Sampler);
            if (allocation.IsErr()) {
                return Result<void>::Err(std::move(allocation)
                                             .TakeError()
                                             .WithContext("D3D12 AllocateBindGroup binding=" +
                                                          std::to_string(binding.binding) +
                                                          " sampler descriptor allocation failed"));
            }
            slot.sampler = allocation.Unwrap();
            slot.hasSampler = true;
            return Result<void>::Ok();
        };

        switch (binding.type) {
        case BindingType::UniformBuffer: {
            auto allocation = allocateView();
            if (allocation.IsErr()) {
                return failAllocation(std::move(allocation).TakeError());
            }
            break;
        }
        case BindingType::CombinedImageSampler: {
            auto viewAllocation = allocateView();
            if (viewAllocation.IsErr()) {
                return failAllocation(std::move(viewAllocation).TakeError());
            }
            auto samplerAllocation = allocateSampler();
            if (samplerAllocation.IsErr()) {
                if (slot.hasView) {
                    auto release = impl_->ReleaseDescriptor(
                        slot.view, {}, "AllocateBindGroup partial combined image sampler rollback");
                    if (release.IsErr()) {
                        auto error = std::move(samplerAllocation).TakeError();
                        error =
                            std::move(error).WithRelated(std::move(release).TakeError().WithContext(
                                "Partial combined image sampler rollback failed"));
                        return failAllocation(std::move(error));
                    }
                    slot.hasView = false;
                }
                return failAllocation(std::move(samplerAllocation).TakeError());
            }
            break;
        }
        }

        record.descriptors.push_back(slot);
    }

    return Result<BindGroupHandle>::Ok(handle);
}

void D3D12Device::FreeBindGroup(BindGroupHandle set) noexcept {
    if (!impl_) {
        return;
    }
    auto recordResult = impl_->registries_.bindGroups.Lookup(set, "FreeBindGroup");
    if (recordResult.IsErr()) {
        return;
    }

    D3D12BindGroupRecord& record = recordResult.Unwrap().get();
    if (impl_->IsFrameInProgress()) {
        DUCT_LOG_ERROR(log::Category{"D3D12"},
                       "FreeBindGroup rejected while a D3D12 frame is active; retire bind groups "
                       "after submitted GPU progress is known");
        return;
    }

    auto release = impl_->ReleaseBindGroupDescriptors(record, "FreeBindGroup");
    if (release.IsErr()) {
        DUCT_LOG_ERROR_OBJECT(log::Category{"D3D12"}, release.GetError());
        return;
    }

    if (record.lastUseProgress.IsValid()) {
        auto retire =
            impl_->registries_.bindGroups.Retire(set, record.lastUseProgress, "FreeBindGroup");
        if (retire.IsErr()) {
            DUCT_LOG_ERROR_OBJECT(log::Category{"D3D12"}, retire.GetError());
            return;
        }
        impl_->ReleaseCompletedRetirements();
        return;
    }
    impl_->registries_.bindGroups.Destroy(set);
}

auto D3D12Device::UpdateBindGroup(std::span<const BindGroupWrite> writes) -> Result<void> {
    if (!impl_ || !impl_->device_) {
        return Result<void>::Err(ErrorCode::NotInitialized,
                                 "D3D12 UpdateBindGroup requires an initialized device",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (impl_->deviceLostTracker_.IsDeviceLost()) {
        return Result<void>::Err(ErrorCode::DeviceLost, impl_->DeviceLostMessage("UpdateBindGroup"),
                                 duct::ErrorSubsystem::Rendering);
    }
    if (writes.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "D3D12 UpdateBindGroup requires at least one write",
                                 duct::ErrorSubsystem::Rendering);
    }

    for (const BindGroupWrite& write : writes) {
        auto bindGroupRecord =
            impl_->registries_.bindGroups.Lookup(write.bindGroup, "UpdateBindGroup");
        if (bindGroupRecord.IsErr()) {
            return Result<void>::Err(std::move(bindGroupRecord).TakeError());
        }
        D3D12BindGroupRecord& bindGroup = bindGroupRecord.Unwrap().get();
        if (impl_->currentCommandList_ != nullptr) {
            const auto usedBindGroups = impl_->currentCommandList_->UsedBindGroups();
            if (std::find(usedBindGroups.begin(), usedBindGroups.end(), write.bindGroup) !=
                usedBindGroups.end()) {
                return Result<void>::Err(
                    ErrorCode::InvalidData,
                    "D3D12 UpdateBindGroup: bind group is already referenced by the active "
                    "command list",
                    duct::ErrorSubsystem::Rendering);
            }
        }
        if (bindGroup.lastUseProgress.IsValid()) {
            const GpuProgressValue completed = impl_->RefreshCompletedGpuProgress();
            if (!completed.IsValid() || bindGroup.lastUseProgress > completed) {
                return Result<void>::Err(
                    ErrorCode::InvalidData,
                    "D3D12 UpdateBindGroup: bind group descriptor allocation is still referenced "
                    "by submitted GPU work",
                    duct::ErrorSubsystem::Rendering);
            }
            bindGroup.lastUseProgress = {};
        }

        auto layoutRecord =
            impl_->registries_.bindGroupLayouts.Lookup(bindGroup.layout, "UpdateBindGroup layout");
        if (layoutRecord.IsErr()) {
            return Result<void>::Err(std::move(layoutRecord).TakeError());
        }
        const D3D12BindGroupLayoutRecord& layout = layoutRecord.Unwrap().get();
        const BindGroupLayoutEntry* binding = FindBindingEntry(layout.bindings, write.binding);
        if (binding == nullptr) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "D3D12 UpdateBindGroup: binding is not declared by layout",
                                     duct::ErrorSubsystem::Rendering);
        }
        if (binding->type != write.type) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "D3D12 UpdateBindGroup: write type does not match layout binding",
                duct::ErrorSubsystem::Rendering);
        }
        if (binding->count != 1) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "D3D12 UpdateBindGroup: descriptor array writes require an "
                                     "explicit array contract",
                                     duct::ErrorSubsystem::Rendering);
        }

        D3D12BindGroupRecord::DescriptorSlot* descriptor =
            FindDescriptorSlot(bindGroup.descriptors, write.binding);
        if (descriptor == nullptr) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "D3D12 UpdateBindGroup: bind group descriptor slot is missing for layout binding",
                duct::ErrorSubsystem::Rendering);
        }

        switch (binding->type) {
        case BindingType::UniformBuffer: {
            if (!descriptor->hasView) {
                return Result<void>::Err(
                    ErrorCode::InvalidData,
                    "D3D12 UpdateBindGroup: uniform buffer binding has no CBV descriptor",
                    duct::ErrorSubsystem::Rendering);
            }
            auto bufferRecord =
                impl_->registries_.buffers.Lookup(write.buffer.buffer, "UpdateBindGroup buffer");
            if (bufferRecord.IsErr()) {
                return Result<void>::Err(std::move(bufferRecord).TakeError());
            }
            const D3D12BufferRecord& buffer = bufferRecord.Unwrap().get();
            if (!HasAnyFlag(buffer.info.usage, BufferUsage::Uniform)) {
                return Result<void>::Err(
                    ErrorCode::InvalidData,
                    "D3D12 UpdateBindGroup: uniform buffer write requires Uniform usage",
                    duct::ErrorSubsystem::Rendering);
            }
            if (buffer.info.memoryUsage == MemoryUsage::GpuToCpu) {
                return Result<void>::Err(
                    ErrorCode::InvalidData,
                    "D3D12 UpdateBindGroup: readback buffers cannot be bound as uniform buffers",
                    duct::ErrorSubsystem::Rendering);
            }
            auto range = CheckedRange(write.buffer.offset, write.buffer.range, buffer.info.size,
                                      "D3D12 UpdateBindGroup", "uniform buffer");
            if (range.IsErr()) {
                return range;
            }
            if (write.buffer.offset % D3D12_CONSTANT_BUFFER_DATA_PLACEMENT_ALIGNMENT != 0 ||
                write.buffer.range % D3D12_CONSTANT_BUFFER_DATA_PLACEMENT_ALIGNMENT != 0) {
                return Result<void>::Err(
                    ErrorCode::InvalidData,
                    "D3D12 UpdateBindGroup: uniform buffer offset and range must be 256-byte "
                    "aligned",
                    duct::ErrorSubsystem::Rendering);
            }
            if (write.buffer.range > (std::numeric_limits<UINT>::max)()) {
                return Result<void>::Err(
                    ErrorCode::InvalidData,
                    "D3D12 UpdateBindGroup: uniform buffer range exceeds D3D12 CBV size limit",
                    duct::ErrorSubsystem::Rendering);
            }

            D3D12_CONSTANT_BUFFER_VIEW_DESC cbv{};
            cbv.BufferLocation = buffer.resource->GetGPUVirtualAddress() + write.buffer.offset;
            cbv.SizeInBytes = static_cast<UINT>(write.buffer.range);
            impl_->device_->CreateConstantBufferView(&cbv, descriptor->view.cpu);
            descriptor->bufferHandle = write.buffer.buffer;
            descriptor->textureHandle.Reset();
            descriptor->samplerHandle.Reset();
            break;
        }
        case BindingType::CombinedImageSampler: {
            if (!descriptor->hasView || !descriptor->hasSampler) {
                return Result<void>::Err(
                    ErrorCode::InvalidData,
                    "D3D12 UpdateBindGroup: combined image sampler binding is missing SRV or "
                    "SAMPLER descriptor",
                    duct::ErrorSubsystem::Rendering);
            }
            auto textureRecord =
                impl_->registries_.textures.Lookup(write.image.texture, "UpdateBindGroup texture");
            if (textureRecord.IsErr()) {
                return Result<void>::Err(std::move(textureRecord).TakeError());
            }
            const D3D12TextureRecord& texture = textureRecord.Unwrap().get();
            if (!HasAnyFlag(texture.info.usage, TextureUsage::Sampled)) {
                return Result<void>::Err(
                    ErrorCode::InvalidData,
                    "D3D12 UpdateBindGroup: sampled image write requires Sampled texture usage",
                    duct::ErrorSubsystem::Rendering);
            }
            if (IsDepthFormat(texture.info.format)) {
                return Result<void>::Err(
                    ErrorCode::InvalidData,
                    "D3D12 UpdateBindGroup: sampled depth textures require a typeless depth SRV "
                    "contract",
                    duct::ErrorSubsystem::Rendering);
            }
            if (texture.info.dimension != TextureDimension::Texture2D &&
                texture.info.dimension != TextureDimension::TextureCube) {
                return Result<void>::Err(
                    ErrorCode::InvalidData,
                    "D3D12 UpdateBindGroup: sampled image writes require Texture2D or "
                    "TextureCube resources",
                    duct::ErrorSubsystem::Rendering);
            }
            const DXGI_FORMAT srvFormat = ToD3D12ShaderResourceFormat(texture.info.format);
            if (srvFormat == DXGI_FORMAT_UNKNOWN) {
                return Result<void>::Err(
                    ErrorCode::InvalidData,
                    "D3D12 UpdateBindGroup: sampled image format is unsupported",
                    duct::ErrorSubsystem::Rendering);
            }

            auto samplerRecord =
                impl_->registries_.samplers.Lookup(write.image.sampler, "UpdateBindGroup sampler");
            if (samplerRecord.IsErr()) {
                return Result<void>::Err(std::move(samplerRecord).TakeError());
            }
            auto samplerDesc = BuildD3D12SamplerDesc(samplerRecord.Unwrap().get().desc);
            if (samplerDesc.IsErr()) {
                return Result<void>::Err(std::move(samplerDesc).TakeError());
            }

            D3D12_SHADER_RESOURCE_VIEW_DESC srv{};
            srv.Format = srvFormat;
            srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            if (texture.info.dimension == TextureDimension::TextureCube) {
                srv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURECUBE;
                srv.TextureCube.MostDetailedMip = 0;
                srv.TextureCube.MipLevels = texture.info.mipLevels;
                srv.TextureCube.ResourceMinLODClamp = 0.0f;
            } else if (texture.info.arrayLayers > 1) {
                srv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2DARRAY;
                srv.Texture2DArray.MostDetailedMip = 0;
                srv.Texture2DArray.MipLevels = texture.info.mipLevels;
                srv.Texture2DArray.FirstArraySlice = 0;
                srv.Texture2DArray.ArraySize = texture.info.arrayLayers;
                srv.Texture2DArray.PlaneSlice = 0;
                srv.Texture2DArray.ResourceMinLODClamp = 0.0f;
            } else {
                srv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
                srv.Texture2D.MostDetailedMip = 0;
                srv.Texture2D.MipLevels = texture.info.mipLevels;
                srv.Texture2D.PlaneSlice = 0;
                srv.Texture2D.ResourceMinLODClamp = 0.0f;
            }

            impl_->device_->CreateShaderResourceView(texture.resource.Get(), &srv,
                                                     descriptor->view.cpu);
            const D3D12_SAMPLER_DESC nativeSamplerDesc = samplerDesc.Unwrap();
            impl_->device_->CreateSampler(&nativeSamplerDesc, descriptor->sampler.cpu);
            descriptor->bufferHandle.Reset();
            descriptor->textureHandle = write.image.texture;
            descriptor->samplerHandle = write.image.sampler;
            break;
        }
        }
    }

    return Result<void>::Ok();
}

auto D3D12Device::SubmitAndPresent(PresentationBatch&& batch, RHICommandList& cmdList)
    -> Result<SubmitPresentationBatchOutcome> {
    if (!impl_ || !impl_->device_) {
        return Result<SubmitPresentationBatchOutcome>::Err(
            ErrorCode::NotInitialized, "D3D12 SubmitAndPresent requires an initialized device",
            duct::ErrorSubsystem::Rendering);
    }
    if (!impl_->IsFrameInProgress() || impl_->activePresentationBatchSerial_ == 0) {
        return Result<SubmitPresentationBatchOutcome>::Err(
            ErrorCode::InvalidState, "D3D12 SubmitAndPresent requires an active batch",
            duct::ErrorSubsystem::Rendering);
    }

    auto consumed =
        ConsumePresentationBatchToken(std::move(batch), impl_->activePresentationBatchSerial_);
    if (consumed.IsErr()) {
        return Result<SubmitPresentationBatchOutcome>::Err(std::move(consumed).TakeError());
    }
    auto failBeforeSubmission = [this](Error error) -> Result<SubmitPresentationBatchOutcome> {
        impl_->AbortCurrentFrame();
        impl_->ClearActivePresentationBatch();
        return Result<SubmitPresentationBatchOutcome>::Err(std::move(error));
    };

    if (impl_->deviceLostTracker_.IsDeviceLost()) {
        return failBeforeSubmission(Error(ErrorCode::DeviceLost,
                                          impl_->DeviceLostMessage("SubmitAndPresent"),
                                          ErrorSubsystem::Rendering));
    }
    if (impl_->currentCommandList_ == nullptr) {
        return failBeforeSubmission(Error(ErrorCode::InvalidState,
                                          "SubmitAndPresent requires the current command list",
                                          ErrorSubsystem::Rendering));
    }
    if (&cmdList != impl_->currentCommandList_.get()) {
        return failBeforeSubmission(Error(
            ErrorCode::InvalidState, "SubmitAndPresent: command list not from the active frame",
            ErrorSubsystem::Rendering));
    }

    auto* d3d12CommandList = impl_->currentCommandList_.get();
    if (!d3d12CommandList->IsExecutable()) {
        return failBeforeSubmission(Error(ErrorCode::InvalidState,
                                          "SubmitAndPresent: command list is not executable",
                                          ErrorSubsystem::Rendering));
    }
    if (d3d12CommandList->FrameSerial() != impl_->FrameSerial()) {
        return failBeforeSubmission(Error(ErrorCode::InvalidState,
                                          "SubmitAndPresent: command list frame serial is stale",
                                          ErrorSubsystem::Rendering));
    }

    auto finishUntrackable = [this](std::string message,
                                    Error&& cause) -> Result<SubmitPresentationBatchOutcome> {
        impl_->EndFrameAfterFailure();
        impl_->ClearActivePresentationBatch();
        return Result<SubmitPresentationBatchOutcome>::Ok(
            RhiUntrackableSubmission(MakeSubmittedFrameUntrackableError(
                impl_->deviceLostTracker_, std::move(message), std::move(cause))));
    };

    auto closeResult = impl_->frameExecutor_.CloseCurrentCommandList();
    if (closeResult.IsErr()) {
        return failBeforeSubmission(std::move(closeResult).TakeError());
    }

    auto executeResult = impl_->frameExecutor_.ExecuteCurrentCommandList();
    if (executeResult.IsErr()) {
        return failBeforeSubmission(std::move(executeResult).TakeError());
    }

    const std::vector<PresentationTargetHandle> acquiredTargets = impl_->activePresentationTargets_;
    std::vector<PresentationTargetSubmitOutcome> targetOutcomes;
    targetOutcomes.reserve(acquiredTargets.size());
    for (PresentationTargetHandle handle : acquiredTargets) {
        auto recordResult = impl_->ResolveActivePresentationRecord(handle, "SubmitAndPresent");
        if (recordResult.IsErr()) {
            return finishUntrackable("D3D12 submitted batch lost an acquired presentation target",
                                     std::move(recordResult).TakeError());
        }
        auto& record = recordResult.Unwrap().get();
        auto identity = impl_->presentationTargetRegistry_.ResolveLive(
            ToBackendTarget(handle), "SubmitAndPresent pacing role");
        if (identity.IsErr()) {
            return finishUntrackable("D3D12 submitted batch lost target identity",
                                     std::move(identity).TakeError());
        }
        const auto pacingRole = ToPublicPacingRole(identity.Unwrap().get().pacingRole);
        const HRESULT nativeResult = record.target->Present(pacingRole);
        const auto status = detail::ClassifyD3D12PresentResult(nativeResult);
        if (status.RequiresWsiRetirement()) {
            record.retirementState.RequireWsiRetirement();
        }
        switch (status.disposition) {
        case detail::D3D12PresentDisposition::Presented:
            record.target->RefreshCurrentBackBufferIndex();
            targetOutcomes.emplace_back(PresentedTarget{
                .target = handle,
                .width = record.target->GetWidth(),
                .height = record.target->GetHeight(),
                .suboptimal = false,
            });
            break;
        case detail::D3D12PresentDisposition::Occluded:
            targetOutcomes.emplace_back(NotPresentedTarget{
                .target = handle,
                .reason = NotPresentedReason::Occluded,
            });
            break;
        case detail::D3D12PresentDisposition::StillDrawing:
            targetOutcomes.emplace_back(NotPresentedTarget{
                .target = handle,
                .reason = NotPresentedReason::StillDrawing,
            });
            break;
        case detail::D3D12PresentDisposition::UnknownSuccess:
            targetOutcomes.emplace_back(FailedPresentationTarget{
                .target = handle,
                .failure = Error(ErrorCode::BackendFailure,
                                 "IDXGISwapChain::Present returned an unrecognized success status",
                                 ErrorSubsystem::Rendering,
                                 NativeErrorCode{NativeErrorDomain::HResult, nativeResult}),
            });
            break;
        case detail::D3D12PresentDisposition::Failed: {
            auto presentError = MakeD3D12Error(impl_->deviceLostTracker_, "IDXGISwapChain::Present",
                                               nativeResult, impl_->device_.Get());
            if (presentError.Code() == ErrorCode::DeviceLost) {
                return finishUntrackable("D3D12 present failed after command submission",
                                         std::move(presentError));
            }
            targetOutcomes.emplace_back(FailedPresentationTarget{
                .target = handle,
                .failure = std::move(presentError),
            });
            break;
        }
        }
    }

    auto signalResult =
        impl_->SignalFence("ID3D12CommandQueue::Signal(frame and presentation completion)");
    if (signalResult.IsErr()) {
        impl_->EndFrameAfterFailure();
        impl_->ClearActivePresentationBatch();
        return Result<SubmitPresentationBatchOutcome>::Ok(
            RhiUntrackableSubmission(RecordSubmittedFrameFenceSignalFailure(
                impl_->deviceLostTracker_, std::move(signalResult).TakeError())));
    }
    const std::uint64_t submittedFence = signalResult.Unwrap();
    const GpuProgressValue submittedProgress{submittedFence};
    impl_->frameExecutor_.MarkSubmittedProgress(submittedProgress);

    for (BufferHandle buffer : d3d12CommandList->UsedBuffers()) {
        auto recordResult = impl_->registries_.buffers.Lookup(buffer, "SubmitAndPresent buffer");
        if (recordResult.IsErr()) {
            return finishUntrackable("D3D12 submitted command list buffer lifetime tracking failed",
                                     std::move(recordResult)
                                         .TakeError()
                                         .WithContext("tracking submitted D3D12 buffer lifetime"));
        }
        recordResult.Unwrap().get().lastUseProgress = submittedProgress;
    }
    for (TextureHandle texture : d3d12CommandList->UsedTextures()) {
        auto recordResult = impl_->registries_.textures.Lookup(texture, "SubmitAndPresent texture");
        if (recordResult.IsErr()) {
            return finishUntrackable(
                "D3D12 submitted command list texture lifetime tracking failed",
                std::move(recordResult)
                    .TakeError()
                    .WithContext("tracking submitted D3D12 texture lifetime"));
        }
        recordResult.Unwrap().get().lastUseProgress = submittedProgress;
    }
    for (PipelineHandle pipelineLayout : d3d12CommandList->UsedPipelineLayouts()) {
        auto recordResult = impl_->registries_.pipelineLayouts.Lookup(
            pipelineLayout, "SubmitAndPresent pipeline layout");
        if (recordResult.IsErr()) {
            return finishUntrackable(
                "D3D12 submitted command list pipeline layout lifetime tracking failed",
                std::move(recordResult)
                    .TakeError()
                    .WithContext("tracking submitted D3D12 pipeline layout lifetime"));
        }
        recordResult.Unwrap().get().lastUseProgress = submittedProgress;
    }
    for (PipelineHandle pipeline : d3d12CommandList->UsedGraphicsPipelines()) {
        auto recordResult =
            impl_->registries_.graphicsPipelines.Lookup(pipeline, "SubmitAndPresent pipeline");
        if (recordResult.IsErr()) {
            return finishUntrackable(
                "D3D12 submitted command list graphics pipeline lifetime tracking failed",
                std::move(recordResult)
                    .TakeError()
                    .WithContext("tracking submitted D3D12 graphics pipeline lifetime"));
        }
        recordResult.Unwrap().get().lastUseProgress = submittedProgress;
    }
    for (BindGroupHandle bindGroup : d3d12CommandList->UsedBindGroups()) {
        auto recordResult = impl_->registries_.bindGroups.Lookup(bindGroup, "SubmitAndPresent");
        if (recordResult.IsErr()) {
            return finishUntrackable(
                "D3D12 submitted command list bind group lifetime tracking failed",
                std::move(recordResult)
                    .TakeError()
                    .WithContext("tracking submitted D3D12 bind group lifetime"));
        }
        recordResult.Unwrap().get().lastUseProgress = submittedProgress;
    }
    for (PresentationTargetHandle handle : acquiredTargets) {
        auto recordResult =
            impl_->ResolveActivePresentationRecord(handle, "SubmitAndPresent completion tracking");
        if (recordResult.IsErr()) {
            return finishUntrackable("D3D12 submitted batch lost a presentation completion owner",
                                     std::move(recordResult).TakeError());
        }
        recordResult.Unwrap().get().lastGpuProgress = submittedProgress;
    }

    auto markResult = impl_->frameExecutor_.MarkCurrentFrameSubmitted(submittedFence);
    if (markResult.IsErr()) {
        auto error = std::move(markResult)
                         .TakeError()
                         .WithContext("tracking the submitted D3D12 frame slot");
        auto waitResult = impl_->WaitForFenceValue(
            submittedFence, "ID3D12Fence::SetEventOnCompletion(untracked submitted frame)");
        if (waitResult.IsErr()) {
            error = std::move(error).WithRelated(
                std::move(waitResult)
                    .TakeError()
                    .WithContext("waiting for the untracked submitted D3D12 frame"));
        } else {
            impl_->frameExecutor_.MarkCompletedProgress(submittedProgress);
            impl_->ReleaseCompletedRetirements();
        }
        return finishUntrackable("D3D12 submitted frame slot tracking failed", std::move(error));
    }
    d3d12CommandList->MarkSubmitted();

    impl_->CompleteSubmittedFrame();
    auto submitted = SubmittedPresentationBatch::Create(submittedProgress, acquiredTargets,
                                                        std::move(targetOutcomes));
    if (submitted.IsErr()) {
        return Result<SubmitPresentationBatchOutcome>::Ok(
            RhiUntrackableSubmission(MakeSubmittedFrameUntrackableError(
                impl_->deviceLostTracker_,
                "D3D12 submitted batch produced an invalid target outcome set",
                std::move(submitted).TakeError())));
    }
    return Result<SubmitPresentationBatchOutcome>::Ok(std::move(submitted).Unwrap());
}

auto D3D12Device::ReleasePresentationTarget(PresentationTargetHandle target)
    -> Result<PresentationTargetRetirementTicket> {
    if (!impl_ || !impl_->presentationRetirementTracker_.has_value()) {
        return Result<PresentationTargetRetirementTicket>::Err(ErrorCode::NotInitialized,
                                                               "D3D12 device is not initialized",
                                                               ErrorSubsystem::Rendering);
    }
    if (impl_->IsFrameInProgress() || impl_->activePresentationBatchSerial_ != 0) {
        return Result<PresentationTargetRetirementTicket>::Err(
            ErrorCode::InvalidState,
            "ReleasePresentationTarget requires no active presentation batch",
            ErrorSubsystem::Rendering);
    }
    if (impl_->presentationRetirementTracker_->OutstandingRetirementCount() >=
        kMaxOutstandingPresentationRetirements) {
        return Result<PresentationTargetRetirementTicket>::Err(
            ErrorCode::PoolExhausted, "D3D12 presentation retirement queue budget is exhausted",
            ErrorSubsystem::Rendering);
    }
    auto record = impl_->ResolvePresentationRecord(target, "ReleasePresentationTarget");
    if (record.IsErr()) {
        return Result<PresentationTargetRetirementTicket>::Err(std::move(record).TakeError());
    }
    const auto lastGpuProgress = record.Unwrap().get().lastGpuProgress;
    const bool requiresWsiRetirement =
        record.Unwrap().get().retirementState.RequiresSharedPresentQueueDrain();
    auto reservation = impl_->presentationRetirementTracker_->Reserve(
        ::duct::rhi::detail::BackendPresentationResourceRetirementRequest{
            .lastGpuProgress = lastGpuProgress,
            .wsiMode =
                requiresWsiRetirement
                    ? ::duct::rhi::detail::BackendPresentationWsiRetirementMode::
                          SharedPresentQueueDrain
                    : ::duct::rhi::detail::BackendPresentationWsiRetirementMode::AlreadyComplete,
        });
    if (reservation.IsErr()) {
        return Result<PresentationTargetRetirementTicket>::Err(std::move(reservation).TakeError());
    }
    const auto retirementId = reservation.Unwrap();
    auto retirement = impl_->presentationTargetRegistry_.BeginRetirement(ToBackendTarget(target));
    if (retirement.IsErr()) {
        Error error = std::move(retirement).TakeError();
        auto cancel = impl_->presentationRetirementTracker_->CancelReservation(retirementId);
        if (cancel.IsErr()) {
            error = std::move(error).WithRelated(
                std::move(cancel).TakeError().WithContext("while cancelling D3D12 retirement"));
        }
        return Result<PresentationTargetRetirementTicket>::Err(std::move(error));
    }
    const auto key = retirement.Unwrap();
    auto commit = impl_->presentationRetirementTracker_->CommitReservation(retirementId);
    if (commit.IsErr()) {
        return Result<PresentationTargetRetirementTicket>::Err(
            std::move(commit).TakeError().WithContext(
                "after D3D12 presentation registry entered Retiring"));
    }
    impl_->presentationRetirementRecords_.push_back(
        D3D12PresentationRetirementRecord{.key = key, .retirementId = retirementId});
    return Result<PresentationTargetRetirementTicket>::Ok(
        PresentationTargetRetirementTicket{.serial = key.serial});
}

auto D3D12Device::ServicePresentationTargetRetirements(PresentationRetirementServiceMode mode)
    -> Result<PresentationRetirementServiceResult> {
    if (!impl_ || !impl_->presentationRetirementTracker_.has_value()) {
        return Result<PresentationRetirementServiceResult>::Err(ErrorCode::NotInitialized,
                                                                "D3D12 device is not initialized",
                                                                ErrorSubsystem::Rendering);
    }
    if (impl_->IsFrameInProgress() || impl_->activePresentationBatchSerial_ != 0) {
        return Result<PresentationRetirementServiceResult>::Err(
            ErrorCode::InvalidState,
            "ServicePresentationTargetRetirements requires no active presentation batch",
            ErrorSubsystem::Rendering);
    }

    auto service = impl_->presentationRetirementTracker_->Service(
        ::duct::rhi::detail::BackendPresentationRetirementServiceMode::PollOnly,
        ::duct::rhi::detail::BackendPresentationRetirementServiceEvidence{
            .completedGpuProgress = impl_->RefreshCompletedGpuProgress(),
        });
    if (service.IsErr()) {
        return Result<PresentationRetirementServiceResult>::Err(std::move(service).TakeError());
    }
    auto backendResult = std::move(service).Unwrap();
    if (backendResult.presentQueueDrainRequired &&
        mode == PresentationRetirementServiceMode::AllowPresentQueueDrain) {
        bool frameLatencyCompletionsObserved = true;
        for (auto& retirement : impl_->presentationRetirementRecords_) {
            if (retirement.retired) {
                continue;
            }
            if (retirement.key.index >= impl_->presentationTargets_.size()) {
                return Result<PresentationRetirementServiceResult>::Err(
                    ErrorCode::InvalidState,
                    "D3D12 retirement readiness references a target slot outside native storage",
                    ErrorSubsystem::Rendering);
            }
            auto& record = impl_->presentationTargets_[retirement.key.index];
            if (!record.retirementState.RequiresSharedPresentQueueDrain()) {
                continue;
            }
            if (record.target == nullptr) {
                return Result<PresentationRetirementServiceResult>::Err(
                    ErrorCode::InvalidState,
                    "D3D12 retirement readiness requires a live native presentation target",
                    ErrorSubsystem::Rendering);
            }
            record.retirementState.ObserveFrameLatencyCompletion(
                record.target->IsFrameLatencyCompletionReady());
            frameLatencyCompletionsObserved = frameLatencyCompletionsObserved &&
                                              record.retirementState.CanDrainSharedPresentQueue();
        }
        if (frameLatencyCompletionsObserved) {
            auto wait = impl_->WaitForGpu();
            if (wait.IsErr()) {
                return Result<PresentationRetirementServiceResult>::Err(
                    std::move(wait).TakeError());
            }
            const HRESULT flushResult = DwmFlush();
            if (FAILED(flushResult)) {
                return Result<PresentationRetirementServiceResult>::Err(Error(
                    ErrorCode::BackendFailure, "DwmFlush presentation retirement drain failed",
                    ErrorSubsystem::Rendering,
                    NativeErrorCode{NativeErrorDomain::HResult, flushResult}));
            }
            auto drained = impl_->presentationRetirementTracker_->Service(
                ::duct::rhi::detail::BackendPresentationRetirementServiceMode::
                    AllowPresentQueueDrain,
                ::duct::rhi::detail::BackendPresentationRetirementServiceEvidence{
                    .completedGpuProgress = impl_->RefreshCompletedGpuProgress(),
                    .sharedPresentQueueDrainCompleted = true,
                });
            if (drained.IsErr()) {
                return Result<PresentationRetirementServiceResult>::Err(
                    std::move(drained).TakeError());
            }
            backendResult = std::move(drained).Unwrap();
        }
    }

    std::uint32_t retiredCount = 0;
    for (const auto retirementId : backendResult.readyForDestruction) {
        const auto ticket = std::find_if(
            impl_->presentationRetirementRecords_.begin(),
            impl_->presentationRetirementRecords_.end(), [retirementId](const auto& entry) {
                return !entry.retired && entry.retirementId == retirementId;
            });
        if (ticket == impl_->presentationRetirementRecords_.end()) {
            return Result<PresentationRetirementServiceResult>::Err(
                ErrorCode::InvalidState,
                "D3D12 retirement readiness has no matching native payload",
                ErrorSubsystem::Rendering);
        }
        const auto key = ticket->key;
        if (key.index >= impl_->presentationTargets_.size()) {
            return Result<PresentationRetirementServiceResult>::Err(
                ErrorCode::InvalidState,
                "D3D12 retirement references a target slot outside native storage",
                ErrorSubsystem::Rendering);
        }
        impl_->presentationTargets_[key.index] = {};
        auto registryCompletion = impl_->presentationTargetRegistry_.CompleteRetirement(key);
        if (registryCompletion.IsErr()) {
            return Result<PresentationRetirementServiceResult>::Err(
                std::move(registryCompletion).TakeError());
        }
        auto acknowledged =
            impl_->presentationRetirementTracker_->AcknowledgeDestruction(retirementId);
        if (acknowledged.IsErr()) {
            return Result<PresentationRetirementServiceResult>::Err(
                std::move(acknowledged).TakeError());
        }
        ticket->retired = true;
        ++retiredCount;
    }
    return Result<PresentationRetirementServiceResult>::Ok(PresentationRetirementServiceResult{
        .retiredTicketCount = retiredCount,
        .presentQueueDrainRequired = backendResult.presentQueueDrainRequired,
    });
}

auto D3D12Device::IsPresentationTargetRetired(PresentationTargetRetirementTicket ticket) const
    -> Result<bool> {
    if (!impl_ || !ticket.IsValid()) {
        return Result<bool>::Err(ErrorCode::InvalidData,
                                 "IsPresentationTargetRetired requires a valid ticket",
                                 ErrorSubsystem::Rendering);
    }
    const auto found = std::find_if(impl_->presentationRetirementRecords_.begin(),
                                    impl_->presentationRetirementRecords_.end(),
                                    [ticket](const D3D12PresentationRetirementRecord& entry) {
                                        return entry.key.serial == ticket.serial;
                                    });
    if (found == impl_->presentationRetirementRecords_.end()) {
        return Result<bool>::Err(ErrorCode::InvalidData,
                                 "IsPresentationTargetRetired received a stale ticket",
                                 ErrorSubsystem::Rendering);
    }
    return Result<bool>::Ok(found->retired);
}

} // namespace duct::rhi::d3d12
