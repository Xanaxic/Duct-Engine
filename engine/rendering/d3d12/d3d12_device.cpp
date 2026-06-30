#include "d3d12_device.h"

#include "d3d12_adapter.h"
#include "d3d12_debug.h"
#include "d3d12_descriptor_storage.h"
#include "d3d12_device_lost.h"
#include "d3d12_frame_fence.h"
#include "d3d12_gpu_allocator.h"
#include "d3d12_pipeline.h"
#include "d3d12_resource_registry.h"
#include "d3d12_resource_state.h"
#include "d3d12_window.h"
#include "engine/core/log/log.h"
#include "engine/rendering/rhi/rhi_swapchain.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>
#include <d3d12.h>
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
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace duct::rhi::d3d12 {

namespace {

using Microsoft::WRL::ComPtr;

constexpr DXGI_FORMAT kSwapchainFormat = DXGI_FORMAT_R8G8B8A8_UNORM;

[[nodiscard]] auto D3D12Unsupported(const char* operation) -> std::string {
    std::string message = "D3D12 RHIDevice ";
    message += operation;
    message += " is not implemented until RF-11 D3D12 resource/command parity";
    return message;
}

template <typename T> [[nodiscard]] auto UnsupportedResult(const char* operation) -> Result<T> {
    return Result<T>::Err(ErrorCode::InvalidData, D3D12Unsupported(operation));
}

[[nodiscard]] auto ResolveSwapchainBufferCount(std::uint32_t frameSlots) noexcept -> std::uint32_t {
    return std::clamp(frameSlots, 2u, kMaxD3D12FrameSlots);
}

[[nodiscard]] auto ResolvePresentMode(PresentMode preferred) noexcept -> PresentMode {
    return preferred == PresentMode::Immediate ? PresentMode::Immediate : PresentMode::Fifo;
}

[[nodiscard]] auto ToRhiFormat(DXGI_FORMAT format) noexcept -> Format {
    switch (format) {
    case DXGI_FORMAT_B8G8R8A8_UNORM:
        return Format::B8G8R8A8_UNorm;
    case DXGI_FORMAT_R8G8B8A8_UNORM:
        return Format::R8G8B8A8_UNorm;
    case DXGI_FORMAT_B8G8R8A8_UNORM_SRGB:
        return Format::B8G8R8A8_SRGB;
    case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB:
        return Format::R8G8B8A8_SRGB;
    case DXGI_FORMAT_R16G16B16A16_FLOAT:
        return Format::R16G16B16A16_SFloat;
    default:
        return Format::Undefined;
    }
}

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
            "D3D12 sampler maxAnisotropy must be <= 16 for native sampler descriptors");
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
        return Result<D3D12_SAMPLER_DESC>::Err(validation.GetError(),
                                               std::string(validation.GetMessage()));
    }
    if (!IsKnownFilterMode(desc.minFilter) || !IsKnownFilterMode(desc.magFilter) ||
        !IsKnownFilterMode(desc.mipFilter)) {
        return Result<D3D12_SAMPLER_DESC>::Err(
            ErrorCode::InvalidData, "D3D12 sampler filter mode must be Nearest or Linear");
    }
    if (!IsKnownAddressMode(desc.addressU) || !IsKnownAddressMode(desc.addressV) ||
        !IsKnownAddressMode(desc.addressW)) {
        return Result<D3D12_SAMPLER_DESC>::Err(
            ErrorCode::InvalidData,
            "D3D12 sampler address mode must be a supported RHI AddressMode");
    }
    if (!IsKnownCompareOp(desc.compareOp)) {
        return Result<D3D12_SAMPLER_DESC>::Err(
            ErrorCode::InvalidData, "D3D12 sampler compareOp must be a supported RHI CompareOp");
    }

    auto filter = ToD3D12SamplerFilter(desc);
    if (filter.IsErr()) {
        return Result<D3D12_SAMPLER_DESC>::Err(filter.GetError(), std::string(filter.GetMessage()));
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
            "depth-specific copy contract");
    case Format::Undefined:
        break;
    }
    return Result<std::uint32_t>::Err(ErrorCode::InvalidData,
                                      "D3D12 texture copy format is unsupported");
}

[[nodiscard]] auto MipExtent(std::uint32_t baseExtent, std::uint32_t mipLevel) noexcept
    -> std::uint32_t {
    return std::max(1u, baseExtent >> mipLevel);
}

[[nodiscard]] auto CheckedRange(std::uint64_t offset, std::uint64_t size, std::uint64_t capacity,
                                const char* operation, const char* rangeName) -> Result<void> {
    if (size == 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 std::string(operation) + ": size must be > 0");
    }
    if (offset > (std::numeric_limits<std::uint64_t>::max)() - size) {
        return Result<void>::Err(ErrorCode::InvalidData, std::string(operation) + ": " + rangeName +
                                                             " offset + size overflow");
    }
    if (offset > capacity || size > capacity - offset) {
        return Result<void>::Err(ErrorCode::InvalidData, std::string(operation) + ": " + rangeName +
                                                             " range exceeds buffer size");
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto RequireNoActiveFrame(bool frameInProgress, const char* operation)
    -> Result<void> {
    if (!frameInProgress) {
        return Result<void>::Ok();
    }
    return Result<void>::Err(
        ErrorCode::InvalidData,
        std::string(operation) +
            ": synchronous RHI helper cannot run inside an active frame; record product copy work "
            "through the command list/FrameGraph path");
}

[[nodiscard]] auto ValidateTextureCopyRegion(const TextureDesc& texture,
                                             const BufferTextureCopyRegion& region,
                                             const char* operation) -> Result<std::uint32_t> {
    auto regionValidation = Validate(region);
    if (regionValidation.IsErr()) {
        return Result<std::uint32_t>::Err(regionValidation.GetError(),
                                          std::string(operation) + ": " +
                                              std::string(regionValidation.GetMessage()));
    }
    if (region.bufferOffset % D3D12_TEXTURE_DATA_PLACEMENT_ALIGNMENT != 0) {
        return Result<std::uint32_t>::Err(ErrorCode::InvalidData,
                                          std::string(operation) +
                                              ": bufferOffset must be 512-byte aligned for D3D12");
    }
    if (region.bufferImageHeight != 0 && region.bufferImageHeight != region.height) {
        return Result<std::uint32_t>::Err(
            ErrorCode::InvalidData,
            std::string(operation) +
                ": padded buffer image height is unsupported for 2D D3D12 copies; "
                "bufferImageHeight must be 0 or == height");
    }
    if (region.subresource.mipLevel >= texture.mipLevels) {
        return Result<std::uint32_t>::Err(ErrorCode::InvalidData,
                                          std::string(operation) +
                                              ": mipLevel exceeds texture mipLevels");
    }
    if (region.subresource.arrayLayer >= texture.arrayLayers) {
        return Result<std::uint32_t>::Err(ErrorCode::InvalidData,
                                          std::string(operation) +
                                              ": arrayLayer exceeds texture arrayLayers");
    }
    const std::uint32_t mipWidth = MipExtent(texture.width, region.subresource.mipLevel);
    const std::uint32_t mipHeight = MipExtent(texture.height, region.subresource.mipLevel);
    if (region.offsetX >= mipWidth || region.width > mipWidth - region.offsetX) {
        return Result<std::uint32_t>::Err(ErrorCode::InvalidData,
                                          std::string(operation) +
                                              ": region width exceeds texture bounds");
    }
    if (region.offsetY >= mipHeight || region.height > mipHeight - region.offsetY) {
        return Result<std::uint32_t>::Err(ErrorCode::InvalidData,
                                          std::string(operation) +
                                              ": region height exceeds texture bounds");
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
            ErrorCode::InvalidData, std::string(operation) + ": D3D12 copy format is unsupported");
    }
    const std::uint64_t rowTexels = bufferRowLength == 0 ? width : bufferRowLength;
    if (rowTexels > (std::numeric_limits<std::uint64_t>::max)() / bytesPerPixel) {
        return Result<D3D12CopyFootprint>::Err(ErrorCode::InvalidData,
                                               std::string(operation) + ": row pitch overflow");
    }
    const std::uint64_t rowPitch = rowTexels * bytesPerPixel;
    if (rowPitch > (std::numeric_limits<UINT>::max)()) {
        return Result<D3D12CopyFootprint>::Err(ErrorCode::InvalidData,
                                               std::string(operation) +
                                                   ": row pitch exceeds D3D12 UINT range");
    }
    if (rowPitch % D3D12_TEXTURE_DATA_PITCH_ALIGNMENT != 0) {
        return Result<D3D12CopyFootprint>::Err(
            ErrorCode::InvalidData,
            std::string(operation) +
                ": row pitch must be 256-byte aligned for D3D12; provide bufferRowLength "
                "matching the RHI bufferCopyRowPitchAlignment limit");
    }
    if (rowPitch > (std::numeric_limits<std::uint64_t>::max)() / height) {
        return Result<D3D12CopyFootprint>::Err(
            ErrorCode::InvalidData, std::string(operation) + ": copy footprint byte size overflow");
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

class D3D12RHISwapchain final : public RHISwapchain {
  public:
    void Update(std::uint32_t imageCount, std::uint32_t width, std::uint32_t height,
                DXGI_FORMAT format, PresentMode presentMode) noexcept {
        imageCount_ = imageCount;
        width_ = width;
        height_ = height;
        format_ = format;
        presentMode_ = presentMode;
    }

    [[nodiscard]] std::uint32_t GetImageCount() const noexcept override { return imageCount_; }
    [[nodiscard]] std::uint32_t GetWidth() const noexcept override { return width_; }
    [[nodiscard]] std::uint32_t GetHeight() const noexcept override { return height_; }
    [[nodiscard]] Format GetFormat() const noexcept override { return ToRhiFormat(format_); }
    [[nodiscard]] PresentMode GetPresentMode() const noexcept override { return presentMode_; }

  private:
    std::uint32_t imageCount_ = 0;
    std::uint32_t width_ = 0;
    std::uint32_t height_ = 0;
    DXGI_FORMAT format_ = DXGI_FORMAT_UNKNOWN;
    PresentMode presentMode_ = PresentMode::Fifo;
};

} // namespace

struct D3D12Device::Impl {
    ~Impl() { Destroy(); }

    void Destroy() noexcept {
        if (device_ != nullptr && commandQueue_ != nullptr) {
            auto waitResult = WaitForGpu();
            if (waitResult.IsErr()) {
                DUCT_LOG_ERROR(log::Category{"D3D12"}, "WaitForGpu during shutdown failed: %.*s",
                               static_cast<int>(waitResult.GetMessage().size()),
                               waitResult.GetMessage().data());
            }
        }

        commandList_.Reset();
        commandAllocators_.clear();
        frameFences_.Clear();
        submittedFrameSerials_.clear();
        renderTargets_.clear();
        rtvHeap_.Reset();
        swapchain_.Reset();
        commandQueue_.Reset();
        fence_.Reset();
        ReleaseAllRegisteredResources();
        auto allocatorReset = gpuAllocator_.Reset();
        if (allocatorReset.IsErr()) {
            DUCT_LOG_ERROR(log::Category{"D3D12"},
                           "D3D12MA GPU allocator reset failed during shutdown: %.*s",
                           static_cast<int>(allocatorReset.GetMessage().size()),
                           allocatorReset.GetMessage().data());
        }
        device_.Reset();
        adapter_.Reset();
        factory_.Reset();
        frameInProgress_ = false;

        if (fenceEvent_ != nullptr) {
            CloseHandle(fenceEvent_);
            fenceEvent_ = nullptr;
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

    [[nodiscard]] auto SignalFence(const char* operation) -> Result<UINT64> {
        const UINT64 value = ++fenceValue_;
        HRESULT result = commandQueue_->Signal(fence_.Get(), value);
        if (FAILED(result)) {
            const ErrorCode error =
                ClassifyD3D12Failure(deviceLostTracker_, operation, result, device_.Get());
            return Result<UINT64>::Err(error, D3D12HResultMessage(operation, result));
        }
        return Result<UINT64>::Ok(value);
    }

    [[nodiscard]] auto WaitForFenceValue(UINT64 value, const char* operation) -> Result<void> {
        if (value == 0 || fence_ == nullptr || fenceEvent_ == nullptr) {
            return Result<void>::Ok();
        }
        if (fence_->GetCompletedValue() >= value) {
            return Result<void>::Ok();
        }

        HRESULT result = fence_->SetEventOnCompletion(value, fenceEvent_);
        if (FAILED(result)) {
            const ErrorCode error =
                ClassifyD3D12Failure(deviceLostTracker_, operation, result, device_.Get());
            return Result<void>::Err(error, D3D12HResultMessage(operation, result));
        }

        const DWORD waitResult = WaitForSingleObject(fenceEvent_, INFINITE);
        if (waitResult != WAIT_OBJECT_0) {
            return Result<void>::Err(ErrorCode::Unknown,
                                     "WaitForSingleObject failed while waiting for D3D12 fence");
        }
        return Result<void>::Ok();
    }

    [[nodiscard]] auto WaitForFrameSlot(std::uint32_t frameSlot) -> Result<void> {
        const UINT64 pendingFence = frameFences_.PendingFenceValue(frameSlot);
        auto waitResult =
            WaitForFenceValue(pendingFence, "ID3D12Fence::SetEventOnCompletion(frame slot)");
        if (waitResult.IsErr()) {
            return waitResult;
        }
        auto markResult = frameFences_.MarkRetired(frameSlot);
        if (markResult.IsErr()) {
            return markResult;
        }
        if (pendingFence > completedGpuProgress_.value) {
            completedGpuProgress_ = GpuProgressValue{pendingFence};
        }
        if (frameSlot < submittedFrameSerials_.size()) {
            submittedFrameSerials_[frameSlot] = 0;
        }
        ReleaseCompletedDescriptorRetirements();
        return Result<void>::Ok();
    }

    [[nodiscard]] auto WaitForGpu() -> Result<void> {
        if (commandQueue_ == nullptr || fence_ == nullptr || fenceEvent_ == nullptr) {
            return Result<void>::Ok();
        }

        auto signalResult = SignalFence("ID3D12CommandQueue::Signal");
        if (signalResult.IsErr()) {
            return Result<void>::Err(signalResult.GetError(),
                                     std::string(signalResult.GetMessage()));
        }

        auto waitResult =
            WaitForFenceValue(signalResult.Unwrap(), "ID3D12Fence::SetEventOnCompletion");
        if (waitResult.IsErr()) {
            return waitResult;
        }
        lastSubmittedGpuProgress_ = GpuProgressValue{signalResult.Unwrap()};
        completedGpuProgress_ = lastSubmittedGpuProgress_;
        frameFences_.Clear();
        std::fill(submittedFrameSerials_.begin(), submittedFrameSerials_.end(), 0);
        ReleaseCompletedDescriptorRetirements();
        return Result<void>::Ok();
    }

    void CompleteSubmittedFrame(bool refreshBackBufferIndex) noexcept {
        frameInProgress_ = false;
        currentFrameSlot_ = (currentFrameSlot_ + 1) % framesInFlight_;
        if (refreshBackBufferIndex && swapchain_ != nullptr) {
            currentImageIndex_ = swapchain_->GetCurrentBackBufferIndex();
        }
    }

    [[nodiscard]] auto RecreateClosedCommandList(ID3D12CommandAllocator& commandAllocator)
        -> Result<void> {
        commandList_.Reset();
        HRESULT result =
            device_->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, &commandAllocator,
                                       nullptr, IID_PPV_ARGS(commandList_.GetAddressOf()));
        if (FAILED(result)) {
            const bool deviceRemoved = deviceLostTracker_.RecordIfDeviceRemoved(
                "ID3D12Device::CreateCommandList", result, device_.Get());
            return Result<void>::Err(
                deviceRemoved ? ErrorCode::DeviceLost : ErrorCode::InvalidData,
                D3D12HResultMessage("ID3D12Device::CreateCommandList", result));
        }

        SetD3D12ObjectName(*commandList_.Get(), "Duct D3D12 clear command list",
                           enableDebugLabels_);

        result = commandList_->Close();
        if (FAILED(result)) {
            commandList_.Reset();
            const bool deviceRemoved = deviceLostTracker_.RecordIfDeviceRemoved(
                "ID3D12GraphicsCommandList::Close(recreate)", result, device_.Get());
            return Result<void>::Err(
                deviceRemoved ? ErrorCode::DeviceLost : ErrorCode::InvalidData,
                D3D12HResultMessage("ID3D12GraphicsCommandList::Close(recreate)", result));
        }

        return Result<void>::Ok();
    }

    struct InternalCopyCommandList {
        ComPtr<ID3D12CommandAllocator> allocator;
        ComPtr<ID3D12GraphicsCommandList> commandList;
    };

    [[nodiscard]] auto BeginInternalCopyCommandList(const char* operation)
        -> Result<InternalCopyCommandList> {
        InternalCopyCommandList command{};
        HRESULT result = device_->CreateCommandAllocator(
            D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(command.allocator.GetAddressOf()));
        if (FAILED(result)) {
            const ErrorCode error = ClassifyD3D12Failure(
                deviceLostTracker_, "ID3D12Device::CreateCommandAllocator(copy)", result,
                device_.Get());
            return Result<InternalCopyCommandList>::Err(
                error, D3D12HResultMessage("ID3D12Device::CreateCommandAllocator(copy)", result));
        }

        result =
            device_->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, command.allocator.Get(),
                                       nullptr, IID_PPV_ARGS(command.commandList.GetAddressOf()));
        if (FAILED(result)) {
            const ErrorCode error = ClassifyD3D12Failure(
                deviceLostTracker_, "ID3D12Device::CreateCommandList(copy)", result, device_.Get());
            return Result<InternalCopyCommandList>::Err(
                error, D3D12HResultMessage("ID3D12Device::CreateCommandList(copy)", result));
        }

        if (enableDebugLabels_) {
            std::string debugName = "Duct D3D12 internal copy command list: ";
            debugName += operation != nullptr ? operation : "unknown";
            SetD3D12ObjectName(*command.commandList.Get(), debugName.c_str(), true);
        }
        return Result<InternalCopyCommandList>::Ok(std::move(command));
    }

    [[nodiscard]] auto SubmitAndWaitInternalCopy(InternalCopyCommandList& command,
                                                 const char* operation) -> Result<void> {
        HRESULT result = command.commandList->Close();
        if (FAILED(result)) {
            const ErrorCode error =
                ClassifyD3D12Failure(deviceLostTracker_, "ID3D12GraphicsCommandList::Close(copy)",
                                     result, device_.Get());
            return Result<void>::Err(
                error, D3D12HResultMessage("ID3D12GraphicsCommandList::Close(copy)", result));
        }

        ID3D12CommandList* commandLists[] = {command.commandList.Get()};
        commandQueue_->ExecuteCommandLists(1, commandLists);

        auto signalResult = SignalFence("ID3D12CommandQueue::Signal(copy)");
        if (signalResult.IsErr()) {
            return RecordSubmittedFrameFenceSignalFailure(deviceLostTracker_,
                                                          signalResult.GetMessage());
        }
        const UINT64 submittedFence = signalResult.Unwrap();
        lastSubmittedGpuProgress_ = GpuProgressValue{submittedFence};

        std::string waitOperation = "ID3D12Fence::SetEventOnCompletion(";
        waitOperation += operation != nullptr ? operation : "copy";
        waitOperation += ")";
        auto waitResult = WaitForFenceValue(submittedFence, waitOperation.c_str());
        if (waitResult.IsErr()) {
            return waitResult;
        }
        completedGpuProgress_ = GpuProgressValue{submittedFence};
        ReleaseCompletedDescriptorRetirements();
        return Result<void>::Ok();
    }

    void ReleaseCompletedDescriptorRetirements() noexcept {
        GpuProgressValue completed = completedGpuProgress_;
        if (fence_ != nullptr) {
            const UINT64 fenceCompleted = fence_->GetCompletedValue();
            if (fenceCompleted > completed.value) {
                completed = GpuProgressValue{fenceCompleted};
                completedGpuProgress_ = completed;
            }
        }
        if (!completed.IsValid()) {
            return;
        }
        descriptorStorage_.ReleaseCompleted(completed.value);
        registries_.bindGroups.ReleaseRetired(completed);
    }

    [[nodiscard]] auto ReleaseDescriptor(D3D12DescriptorAllocation allocation,
                                         GpuProgressValue lastUseProgress, const char* operation)
        -> Result<void> {
        auto release = lastUseProgress.IsValid()
                           ? descriptorStorage_.Retire(allocation, lastUseProgress.value)
                           : descriptorStorage_.ReleaseUnreferenced(allocation);
        if (release.IsErr()) {
            return Result<void>::Err(
                release.GetError(),
                std::string(operation != nullptr ? operation : "D3D12 descriptor release") + ": " +
                    std::string(release.GetMessage()));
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
        }
        record.descriptors.clear();
        return Result<void>::Ok();
    }

    [[nodiscard]] auto CreateRenderTargetViews() -> Result<void> {
        renderTargets_.clear();
        renderTargets_.resize(bufferCount_);

        D3D12_CPU_DESCRIPTOR_HANDLE handle = rtvHeap_->GetCPUDescriptorHandleForHeapStart();
        for (std::uint32_t index = 0; index < bufferCount_; ++index) {
            HRESULT result =
                swapchain_->GetBuffer(index, IID_PPV_ARGS(renderTargets_[index].GetAddressOf()));
            if (FAILED(result)) {
                (void)deviceLostTracker_.RecordIfDeviceRemoved("IDXGISwapChain::GetBuffer", result,
                                                               device_.Get());
                return Result<void>::Err(ErrorCode::SwapchainCreationFailed,
                                         D3D12HResultMessage("IDXGISwapChain::GetBuffer", result));
            }

            device_->CreateRenderTargetView(renderTargets_[index].Get(), nullptr, handle);
            if (enableDebugLabels_) {
                std::array<char, 48> name{};
                std::snprintf(name.data(), name.size(), "D3D12 swapchain buffer %u", index);
                SetD3D12ObjectName(*renderTargets_[index].Get(), name.data(), true);
            }
            handle.ptr += rtvDescriptorSize_;
        }
        currentImageIndex_ = swapchain_->GetCurrentBackBufferIndex();
        rhiSwapchain_.Update(bufferCount_, width_, height_, format_, presentMode_);
        return Result<void>::Ok();
    }

    [[nodiscard]] auto CreateSwapchain(HWND hwnd, std::uint32_t width, std::uint32_t height)
        -> Result<void> {
        if (width == 0 || height == 0) {
            return Result<void>::Err(ErrorCode::SwapchainCreationFailed,
                                     "Cannot create D3D12 swapchain with zero-sized framebuffer");
        }

        DXGI_SWAP_CHAIN_DESC1 desc{};
        desc.Width = width;
        desc.Height = height;
        desc.Format = kSwapchainFormat;
        desc.SampleDesc.Count = 1;
        desc.SampleDesc.Quality = 0;
        desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
        desc.BufferCount = bufferCount_;
        desc.Scaling = DXGI_SCALING_STRETCH;
        desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
        desc.AlphaMode = DXGI_ALPHA_MODE_UNSPECIFIED;

        ComPtr<IDXGISwapChain1> swapchain1;
        HRESULT result = factory_->CreateSwapChainForHwnd(commandQueue_.Get(), hwnd, &desc, nullptr,
                                                          nullptr, swapchain1.GetAddressOf());
        if (FAILED(result)) {
            (void)deviceLostTracker_.RecordIfDeviceRemoved("IDXGIFactory::CreateSwapChainForHwnd",
                                                           result, device_.Get());
            return Result<void>::Err(
                ErrorCode::SwapchainCreationFailed,
                D3D12HResultMessage("IDXGIFactory::CreateSwapChainForHwnd", result));
        }

        result = swapchain1.As(&swapchain_);
        if (FAILED(result)) {
            return Result<void>::Err(ErrorCode::SwapchainCreationFailed,
                                     D3D12HResultMessage("IDXGISwapChain1::As", result));
        }

        (void)factory_->MakeWindowAssociation(hwnd, DXGI_MWA_NO_ALT_ENTER);
        width_ = width;
        height_ = height;
        format_ = kSwapchainFormat;
        return CreateRenderTargetViews();
    }

    [[nodiscard]] auto ResizeSwapchain(std::uint32_t width, std::uint32_t height) -> Result<void> {
        if (width == 0 || height == 0) {
            return Result<void>::Err(ErrorCode::SwapchainCreationFailed,
                                     "Cannot resize D3D12 swapchain to zero-sized framebuffer");
        }
        if (swapchain_ == nullptr) {
            return CreateSwapchain(hwnd_, width, height);
        }

        auto waitResult = WaitForGpu();
        if (waitResult.IsErr()) {
            return waitResult;
        }

        renderTargets_.clear();
        HRESULT result = swapchain_->ResizeBuffers(bufferCount_, width, height, format_, 0);
        if (FAILED(result)) {
            (void)deviceLostTracker_.RecordIfDeviceRemoved("IDXGISwapChain::ResizeBuffers", result,
                                                           device_.Get());
            return Result<void>::Err(ErrorCode::SwapchainCreationFailed,
                                     D3D12HResultMessage("IDXGISwapChain::ResizeBuffers", result));
        }

        width_ = width;
        height_ = height;
        return CreateRenderTargetViews();
    }

    [[nodiscard]] auto CurrentRtv() const noexcept -> D3D12_CPU_DESCRIPTOR_HANDLE {
        D3D12_CPU_DESCRIPTOR_HANDLE handle = rtvHeap_->GetCPUDescriptorHandleForHeapStart();
        handle.ptr += static_cast<SIZE_T>(currentImageIndex_) * rtvDescriptorSize_;
        return handle;
    }

    ComPtr<IDXGIFactory6> factory_;
    ComPtr<IDXGIAdapter1> adapter_;
    ComPtr<ID3D12Device> device_;
    ComPtr<ID3D12CommandQueue> commandQueue_;
    ComPtr<IDXGISwapChain3> swapchain_;
    ComPtr<ID3D12DescriptorHeap> rtvHeap_;
    std::vector<ComPtr<ID3D12Resource>> renderTargets_;
    std::vector<ComPtr<ID3D12CommandAllocator>> commandAllocators_;
    ComPtr<ID3D12GraphicsCommandList> commandList_;
    ComPtr<ID3D12Fence> fence_;
    D3D12FrameFenceTracker frameFences_;
    HANDLE fenceEvent_ = nullptr;
    UINT64 fenceValue_ = 0;

    HWND hwnd_ = nullptr;
    DXGI_FORMAT format_ = kSwapchainFormat;
    PresentMode presentMode_ = PresentMode::Fifo;
    std::uint32_t width_ = 0;
    std::uint32_t height_ = 0;
    std::uint32_t framesInFlight_ = 1;
    std::uint32_t bufferCount_ = 2;
    std::uint32_t currentFrameSlot_ = 0;
    std::uint32_t currentImageIndex_ = 0;
    std::uint64_t frameSerial_ = 0;
    std::vector<std::uint64_t> submittedFrameSerials_;
    GpuProgressValue lastSubmittedGpuProgress_{};
    GpuProgressValue completedGpuProgress_{};
    UINT rtvDescriptorSize_ = 0;
    D3D12GpuAllocator gpuAllocator_{};
    D3D12ResourceRegistries registries_{};
    D3D12DescriptorStorage descriptorStorage_{};

    bool enableDebugLabels_ = true;
    bool frameInProgress_ = false;
    bool framebufferResized_ = false;
    std::uint32_t pendingWidth_ = 0;
    std::uint32_t pendingHeight_ = 0;

    RHIFeatureProfile featureProfile_{};
    D3D12BackendCapabilitySnapshot capabilities_{};
    D3D12DeviceLostTracker deviceLostTracker_;
    D3D12RHISwapchain rhiSwapchain_;
};

namespace {

[[nodiscard]] auto CreateFactory(bool enableValidation) -> Result<ComPtr<IDXGIFactory6>> {
    ComPtr<IDXGIFactory6> factory;
    const UINT flags = enableValidation ? DXGI_CREATE_FACTORY_DEBUG : 0;
    const HRESULT result = CreateDXGIFactory2(flags, IID_PPV_ARGS(factory.GetAddressOf()));
    if (FAILED(result)) {
        return Result<ComPtr<IDXGIFactory6>>::Err(
            ErrorCode::InvalidData, D3D12HResultMessage("CreateDXGIFactory2", result));
    }
    return Result<ComPtr<IDXGIFactory6>>::Ok(std::move(factory));
}

} // namespace

D3D12Device::D3D12Device() noexcept = default;
D3D12Device::~D3D12Device() = default;
D3D12Device::D3D12Device(D3D12Device&& other) noexcept = default;
auto D3D12Device::operator=(D3D12Device&& other) noexcept -> D3D12Device& = default;

auto D3D12Device::Create(const RHIConfig& config, const AdapterInfo& adapter,
                         const platform::Window& window) -> Result<std::unique_ptr<D3D12Device>> {
    auto adapterResult = FindAdapter(adapter);
    if (adapterResult.IsErr()) {
        return Result<std::unique_ptr<D3D12Device>>::Err(adapterResult.GetError(),
                                                         std::string(adapterResult.GetMessage()));
    }

    auto hwndResult = GetWin32Hwnd(window);
    if (hwndResult.IsErr()) {
        return Result<std::unique_ptr<D3D12Device>>::Err(hwndResult.GetError(),
                                                         std::string(hwndResult.GetMessage()));
    }

    auto framebufferSize = window.GetFramebufferSize();
    if (framebufferSize.IsErr()) {
        return Result<std::unique_ptr<D3D12Device>>::Err(framebufferSize.GetError(),
                                                         std::string(framebufferSize.GetMessage()));
    }
    auto [fbWidth, fbHeight] = framebufferSize.Unwrap();

    auto debugResult = EnableD3D12DebugLayer(config);
    if (debugResult.IsErr()) {
        return Result<std::unique_ptr<D3D12Device>>::Err(debugResult.GetError(),
                                                         std::string(debugResult.GetMessage()));
    }

    auto factoryResult = CreateFactory(config.enableValidation);
    if (factoryResult.IsErr()) {
        return Result<std::unique_ptr<D3D12Device>>::Err(factoryResult.GetError(),
                                                         std::string(factoryResult.GetMessage()));
    }

    auto impl = std::make_unique<Impl>();
    impl->factory_ = std::move(factoryResult).Unwrap();
    impl->adapter_ = std::move(adapterResult).Unwrap();
    impl->hwnd_ = hwndResult.Unwrap();
    auto frameSlotCountResult = ResolveD3D12FrameSlotCount(config.maxFramesInFlight);
    if (frameSlotCountResult.IsErr()) {
        return Result<std::unique_ptr<D3D12Device>>::Err(
            frameSlotCountResult.GetError(), std::string(frameSlotCountResult.GetMessage()));
    }
    impl->framesInFlight_ = frameSlotCountResult.Unwrap();
    impl->bufferCount_ = ResolveSwapchainBufferCount(impl->framesInFlight_);
    impl->frameFences_.Reset(impl->framesInFlight_);
    impl->submittedFrameSerials_.assign(impl->framesInFlight_, 0);
    impl->presentMode_ = ResolvePresentMode(config.preferredPresentMode);
    impl->enableDebugLabels_ = config.enableDebugLabels;
    impl->featureProfile_ = MakeD3D12ClearPresentFeatureProfile();

    HRESULT result = D3D12CreateDevice(impl->adapter_.Get(), D3D_FEATURE_LEVEL_11_0,
                                       IID_PPV_ARGS(impl->device_.GetAddressOf()));
    if (FAILED(result)) {
        return Result<std::unique_ptr<D3D12Device>>::Err(
            ErrorCode::InvalidData, D3D12HResultMessage("D3D12CreateDevice", result));
    }

    auto infoQueueResult = ConfigureD3D12InfoQueue(*impl->device_.Get(), config);
    if (infoQueueResult.IsErr()) {
        return Result<std::unique_ptr<D3D12Device>>::Err(infoQueueResult.GetError(),
                                                         std::string(infoQueueResult.GetMessage()));
    }
    SetD3D12ObjectName(*impl->device_.Get(), "Duct D3D12 device", config.enableDebugLabels);

    auto descriptorStorageResult = D3D12DescriptorStorage::Create(*impl->device_.Get());
    if (descriptorStorageResult.IsErr()) {
        return Result<std::unique_ptr<D3D12Device>>::Err(
            descriptorStorageResult.GetError(), std::string(descriptorStorageResult.GetMessage()));
    }
    impl->descriptorStorage_ = std::move(descriptorStorageResult).Unwrap();

    auto allocatorInitResult = impl->gpuAllocator_.Init(D3D12GpuAllocatorInitInfo{
        .adapter = impl->adapter_.Get(),
        .device = impl->device_.Get(),
        .enableDebugLabels = config.enableDebugLabels,
        .enableGpuVirtualAddress = true,
    });
    if (allocatorInitResult.IsErr()) {
        return Result<std::unique_ptr<D3D12Device>>::Err(
            allocatorInitResult.GetError(), std::string(allocatorInitResult.GetMessage()));
    }
    impl->capabilities_ = QueryD3D12BackendCapabilities(*impl->device_.Get(), impl->gpuAllocator_);
    impl->featureProfile_ = MakeD3D12ClearPresentFeatureProfile(impl->capabilities_);

    D3D12_COMMAND_QUEUE_DESC queueDesc{};
    queueDesc.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
    queueDesc.Priority = D3D12_COMMAND_QUEUE_PRIORITY_NORMAL;
    result = impl->device_->CreateCommandQueue(&queueDesc,
                                               IID_PPV_ARGS(impl->commandQueue_.GetAddressOf()));
    if (FAILED(result)) {
        (void)impl->deviceLostTracker_.RecordIfDeviceRemoved("ID3D12Device::CreateCommandQueue",
                                                             result, impl->device_.Get());
        return Result<std::unique_ptr<D3D12Device>>::Err(
            ErrorCode::InvalidData,
            D3D12HResultMessage("ID3D12Device::CreateCommandQueue", result));
    }
    SetD3D12ObjectName(*impl->commandQueue_.Get(), "Duct D3D12 graphics queue",
                       config.enableDebugLabels);

    D3D12_DESCRIPTOR_HEAP_DESC rtvHeapDesc{};
    rtvHeapDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
    rtvHeapDesc.NumDescriptors = impl->bufferCount_;
    result = impl->device_->CreateDescriptorHeap(&rtvHeapDesc,
                                                 IID_PPV_ARGS(impl->rtvHeap_.GetAddressOf()));
    if (FAILED(result)) {
        (void)impl->deviceLostTracker_.RecordIfDeviceRemoved("ID3D12Device::CreateDescriptorHeap",
                                                             result, impl->device_.Get());
        return Result<std::unique_ptr<D3D12Device>>::Err(
            ErrorCode::InvalidData,
            D3D12HResultMessage("ID3D12Device::CreateDescriptorHeap", result));
    }
    impl->rtvDescriptorSize_ =
        impl->device_->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);

    impl->commandAllocators_.resize(impl->framesInFlight_);
    for (std::uint32_t index = 0; index < impl->framesInFlight_; ++index) {
        result = impl->device_->CreateCommandAllocator(
            D3D12_COMMAND_LIST_TYPE_DIRECT,
            IID_PPV_ARGS(impl->commandAllocators_[index].GetAddressOf()));
        if (FAILED(result)) {
            (void)impl->deviceLostTracker_.RecordIfDeviceRemoved(
                "ID3D12Device::CreateCommandAllocator", result, impl->device_.Get());
            return Result<std::unique_ptr<D3D12Device>>::Err(
                ErrorCode::InvalidData,
                D3D12HResultMessage("ID3D12Device::CreateCommandAllocator", result));
        }
        if (config.enableDebugLabels) {
            std::array<char, 56> name{};
            std::snprintf(name.data(), name.size(), "Duct D3D12 command allocator %u", index);
            SetD3D12ObjectName(*impl->commandAllocators_[index].Get(), name.data(), true);
        }
    }

    auto commandListResult = impl->RecreateClosedCommandList(*impl->commandAllocators_[0].Get());
    if (commandListResult.IsErr()) {
        return Result<std::unique_ptr<D3D12Device>>::Err(
            commandListResult.GetError(), std::string(commandListResult.GetMessage()));
    }

    result = impl->device_->CreateFence(0, D3D12_FENCE_FLAG_NONE,
                                        IID_PPV_ARGS(impl->fence_.GetAddressOf()));
    if (FAILED(result)) {
        (void)impl->deviceLostTracker_.RecordIfDeviceRemoved("ID3D12Device::CreateFence", result,
                                                             impl->device_.Get());
        return Result<std::unique_ptr<D3D12Device>>::Err(
            ErrorCode::InvalidData, D3D12HResultMessage("ID3D12Device::CreateFence", result));
    }
    impl->fenceEvent_ = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (impl->fenceEvent_ == nullptr) {
        return Result<std::unique_ptr<D3D12Device>>::Err(
            ErrorCode::InvalidData, "CreateEventW failed for D3D12 frame fence");
    }

    auto swapchainResult = impl->CreateSwapchain(impl->hwnd_, fbWidth, fbHeight);
    if (swapchainResult.IsErr()) {
        return Result<std::unique_ptr<D3D12Device>>::Err(swapchainResult.GetError(),
                                                         std::string(swapchainResult.GetMessage()));
    }

    DUCT_LOG_INFO(log::Category{"D3D12"}, "D3D12Device initialized successfully");
    auto device = std::make_unique<D3D12Device>();
    device->impl_ = std::move(impl);
    return Result<std::unique_ptr<D3D12Device>>::Ok(std::move(device));
}

Backend D3D12Device::GetBackend() const noexcept {
    return Backend::D3D12;
}

auto D3D12Device::GetFeatureProfile() const noexcept -> const RHIFeatureProfile& {
    static const RHIFeatureProfile kFallback = MakeD3D12ClearPresentFeatureProfile();
    return impl_ ? impl_->featureProfile_ : kFallback;
}

bool D3D12Device::IsDeviceLost() const noexcept {
    return impl_ != nullptr && impl_->deviceLostTracker_.IsDeviceLost();
}

auto D3D12Device::RegisterDeviceLostObserver(DeviceLostObserverCallback callback)
    -> Result<DeviceLostObserverId> {
    if (!impl_) {
        return Result<DeviceLostObserverId>::Err(ErrorCode::InvalidData,
                                                 "D3D12 device is not initialized");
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

auto D3D12Device::BeginFrame() -> Result<void> {
    if (!impl_ || !impl_->swapchain_) {
        return Result<void>::Err(ErrorCode::Unknown, "D3D12 device not initialized");
    }
    if (impl_->deviceLostTracker_.IsDeviceLost()) {
        return Result<void>::Err(ErrorCode::DeviceLost, impl_->DeviceLostMessage("BeginFrame"));
    }
    if (impl_->frameInProgress_) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "D3D12 BeginFrame called while a frame is already active");
    }

    if (impl_->framebufferResized_) {
        auto resizeResult = impl_->ResizeSwapchain(impl_->pendingWidth_, impl_->pendingHeight_);
        if (resizeResult.IsErr()) {
            return resizeResult;
        }
        impl_->framebufferResized_ = false;
        impl_->pendingWidth_ = 0;
        impl_->pendingHeight_ = 0;
    }

    auto frameSlotWaitResult = impl_->WaitForFrameSlot(impl_->currentFrameSlot_);
    if (frameSlotWaitResult.IsErr()) {
        return frameSlotWaitResult;
    }

    impl_->currentImageIndex_ = impl_->swapchain_->GetCurrentBackBufferIndex();
    impl_->frameInProgress_ = true;
    ++impl_->frameSerial_;
    return Result<void>::Ok();
}

auto D3D12Device::ClearAndPresent(const ClearColor& color) -> Result<void> {
    if (!impl_ || !impl_->swapchain_) {
        return Result<void>::Err(ErrorCode::Unknown, "D3D12 device not initialized");
    }
    if (impl_->deviceLostTracker_.IsDeviceLost()) {
        return Result<void>::Err(ErrorCode::DeviceLost,
                                 impl_->DeviceLostMessage("ClearAndPresent"));
    }
    if (!impl_->frameInProgress_) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "D3D12 ClearAndPresent requires a successful BeginFrame");
    }

    ID3D12CommandAllocator* commandAllocator =
        impl_->commandAllocators_[impl_->currentFrameSlot_].Get();
    HRESULT result = commandAllocator->Reset();
    if (FAILED(result)) {
        const ErrorCode error =
            ClassifyD3D12Failure(impl_->deviceLostTracker_, "ID3D12CommandAllocator::Reset", result,
                                 impl_->device_.Get());
        impl_->frameInProgress_ = false;
        return Result<void>::Err(error,
                                 D3D12HResultMessage("ID3D12CommandAllocator::Reset", result));
    }

    result = impl_->commandList_->Reset(commandAllocator, nullptr);
    if (FAILED(result)) {
        const ErrorCode error =
            ClassifyD3D12Failure(impl_->deviceLostTracker_, "ID3D12GraphicsCommandList::Reset",
                                 result, impl_->device_.Get());
        impl_->frameInProgress_ = false;
        return Result<void>::Err(error,
                                 D3D12HResultMessage("ID3D12GraphicsCommandList::Reset", result));
    }

    ID3D12Resource* backBuffer = impl_->renderTargets_[impl_->currentImageIndex_].Get();
    D3D12_RESOURCE_BARRIER toRenderTarget{};
    toRenderTarget.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    toRenderTarget.Transition.pResource = backBuffer;
    toRenderTarget.Transition.StateBefore = D3D12_RESOURCE_STATE_PRESENT;
    toRenderTarget.Transition.StateAfter = D3D12_RESOURCE_STATE_RENDER_TARGET;
    toRenderTarget.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    impl_->commandList_->ResourceBarrier(1, &toRenderTarget);

    const std::array<float, 4> clearColor{color.r, color.g, color.b, color.a};
    const D3D12_CPU_DESCRIPTOR_HANDLE rtv = impl_->CurrentRtv();
    impl_->commandList_->ClearRenderTargetView(rtv, clearColor.data(), 0, nullptr);

    D3D12_RESOURCE_BARRIER toPresent = toRenderTarget;
    toPresent.Transition.StateBefore = D3D12_RESOURCE_STATE_RENDER_TARGET;
    toPresent.Transition.StateAfter = D3D12_RESOURCE_STATE_PRESENT;
    impl_->commandList_->ResourceBarrier(1, &toPresent);

    result = impl_->commandList_->Close();
    if (FAILED(result)) {
        auto closeFailure = HandleD3D12CommandListCloseFailure(
            impl_->deviceLostTracker_, result, impl_->device_.Get(), [this, commandAllocator]() {
                return impl_->RecreateClosedCommandList(*commandAllocator);
            });
        impl_->frameInProgress_ = false;
        return closeFailure;
    }

    ID3D12CommandList* commandLists[] = {impl_->commandList_.Get()};
    impl_->commandQueue_->ExecuteCommandLists(1, commandLists);

    auto signalResult = impl_->SignalFence("ID3D12CommandQueue::Signal(frame)");
    if (signalResult.IsErr()) {
        impl_->frameInProgress_ = false;
        return RecordSubmittedFrameFenceSignalFailure(impl_->deviceLostTracker_,
                                                      signalResult.GetMessage());
    }
    const UINT64 submittedFence = signalResult.Unwrap();
    impl_->lastSubmittedGpuProgress_ = GpuProgressValue{submittedFence};

    auto markResult = impl_->frameFences_.MarkSubmitted(impl_->currentFrameSlot_, submittedFence);
    if (markResult.IsErr()) {
        auto waitResult = impl_->WaitForFenceValue(
            submittedFence, "ID3D12Fence::SetEventOnCompletion(untracked submitted frame)");
        impl_->frameInProgress_ = false;
        if (waitResult.IsErr()) {
            return waitResult;
        }
        return markResult;
    }
    if (impl_->currentFrameSlot_ < impl_->submittedFrameSerials_.size()) {
        impl_->submittedFrameSerials_[impl_->currentFrameSlot_] = impl_->frameSerial_;
    }

    const UINT syncInterval = impl_->presentMode_ == PresentMode::Immediate ? 0u : 1u;
    result = impl_->swapchain_->Present(syncInterval, 0);
    if (FAILED(result)) {
        const bool deviceRemoved = impl_->deviceLostTracker_.RecordIfDeviceRemoved(
            "IDXGISwapChain::Present", result, impl_->device_.Get());
        impl_->CompleteSubmittedFrame(false);
        return Result<void>::Err(deviceRemoved ? ErrorCode::DeviceLost : ErrorCode::Unknown,
                                 D3D12HResultMessage("IDXGISwapChain::Present", result));
    }

    impl_->CompleteSubmittedFrame(true);
    return Result<void>::Ok();
}

void D3D12Device::AbortFrame() noexcept {
    if (impl_) {
        impl_->frameInProgress_ = false;
    }
}

void D3D12Device::WaitIdle() noexcept {
    if (!impl_) {
        return;
    }
    auto waitResult = impl_->WaitForGpu();
    if (waitResult.IsErr()) {
        DUCT_LOG_ERROR(log::Category{"D3D12"}, "WaitIdle failed: %.*s",
                       static_cast<int>(waitResult.GetMessage().size()),
                       waitResult.GetMessage().data());
    }
}

void D3D12Device::OnFramebufferResize(std::uint32_t width, std::uint32_t height) {
    if (!impl_) {
        return;
    }
    impl_->framebufferResized_ = true;
    impl_->pendingWidth_ = width;
    impl_->pendingHeight_ = height;
}

auto D3D12Device::WaitForFrameCompletion(FrameResourceContext context) -> Result<void> {
    if (!impl_ || !impl_->swapchain_) {
        return Result<void>::Err(ErrorCode::Unknown, "D3D12 device not initialized");
    }
    if (impl_->deviceLostTracker_.IsDeviceLost()) {
        return Result<void>::Err(ErrorCode::DeviceLost,
                                 impl_->DeviceLostMessage("WaitForFrameCompletion"));
    }
    if (context.framesInFlight != impl_->framesInFlight_) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "WaitForFrameCompletion: frame-resource context framesInFlight does not match device");
    }
    if (context.frameSlot >= impl_->framesInFlight_) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "WaitForFrameCompletion: frame slot is out of range");
    }
    if (context.frameSerial == 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "WaitForFrameCompletion: frame serial must be non-zero");
    }
    if (context.frameSlot >= impl_->submittedFrameSerials_.size()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "WaitForFrameCompletion: frame slot is not tracked");
    }

    const auto submittedSerial = impl_->submittedFrameSerials_[context.frameSlot];
    if (submittedSerial == 0 || submittedSerial > context.frameSerial) {
        return Result<void>::Ok();
    }
    if (submittedSerial < context.frameSerial) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "WaitForFrameCompletion: requested frame serial was never submitted for this slot");
    }

    const UINT64 pendingFence = impl_->frameFences_.PendingFenceValue(context.frameSlot);
    auto waitResult = impl_->WaitForFenceValue(
        pendingFence, "ID3D12Fence::SetEventOnCompletion(frame completion)");
    if (waitResult.IsErr()) {
        return waitResult;
    }
    auto markResult = impl_->frameFences_.MarkRetired(context.frameSlot);
    if (markResult.IsErr()) {
        return markResult;
    }
    if (pendingFence > impl_->completedGpuProgress_.value) {
        impl_->completedGpuProgress_ = GpuProgressValue{pendingFence};
    }
    impl_->submittedFrameSerials_[context.frameSlot] = 0;
    impl_->ReleaseCompletedDescriptorRetirements();
    return Result<void>::Ok();
}

auto D3D12Device::GetLastSubmittedGpuProgress() const noexcept -> GpuProgressValue {
    return impl_ ? impl_->lastSubmittedGpuProgress_ : GpuProgressValue{};
}

auto D3D12Device::GetCompletedGpuProgress() const noexcept -> GpuProgressValue {
    if (!impl_ || impl_->fence_ == nullptr) {
        return {};
    }
    const auto completed = impl_->fence_->GetCompletedValue();
    if (completed > impl_->completedGpuProgress_.value) {
        return GpuProgressValue{completed};
    }
    return impl_->completedGpuProgress_;
}

auto D3D12Device::IsGpuProgressRetired(GpuProgressValue value) const noexcept -> bool {
    return value.value <= GetCompletedGpuProgress().value;
}

auto D3D12Device::IssueAlreadyCompletedGpuRetirementTokenForIdleOrSynchronousWork(
    GpuQueueClass queue, const char* debugName) -> Result<GpuRetirementToken> {
    if (!impl_) {
        return Result<GpuRetirementToken>::Err(
            ErrorCode::InvalidData,
            D3D12Unsupported(debugName != nullptr ? debugName : "GpuRetirementToken"));
    }
    if (impl_->frameInProgress_) {
        return Result<GpuRetirementToken>::Err(
            ErrorCode::InvalidData,
            std::string(debugName != nullptr ? debugName : "GpuRetirementToken") +
                ": cannot issue an already-completed retirement token while a frame is in "
                "progress");
    }
    auto signalResult =
        impl_->SignalFence(debugName != nullptr ? debugName : "ID3D12CommandQueue::Signal");
    if (signalResult.IsErr()) {
        return Result<GpuRetirementToken>::Err(signalResult.GetError(),
                                               std::string(signalResult.GetMessage()));
    }
    const auto progress = GpuProgressValue{signalResult.Unwrap()};
    auto waitResult = impl_->WaitForFenceValue(
        progress.value, debugName != nullptr ? debugName : "ID3D12Fence::SetEventOnCompletion");
    if (waitResult.IsErr()) {
        return Result<GpuRetirementToken>::Err(waitResult.GetError(),
                                               std::string(waitResult.GetMessage()));
    }
    impl_->lastSubmittedGpuProgress_ = progress;
    impl_->completedGpuProgress_ = progress;
    return Result<GpuRetirementToken>::Ok(GpuRetirementToken{
        .queue = queue,
        .progress = progress,
        .frameSerial = impl_->frameSerial_,
    });
}

auto D3D12Device::GetSwapchain() const -> Result<std::reference_wrapper<const RHISwapchain>> {
    if (!impl_ || !impl_->swapchain_) {
        return Result<std::reference_wrapper<const RHISwapchain>>::Err(
            ErrorCode::Unknown, "D3D12 swapchain not available");
    }
    if (impl_->deviceLostTracker_.IsDeviceLost()) {
        return Result<std::reference_wrapper<const RHISwapchain>>::Err(
            ErrorCode::DeviceLost, impl_->DeviceLostMessage("GetSwapchain"));
    }
    return Result<std::reference_wrapper<const RHISwapchain>>::Ok(std::cref(impl_->rhiSwapchain_));
}

auto D3D12Device::GetFrameResourceContext() const -> Result<FrameResourceContext> {
    if (!impl_) {
        return Result<FrameResourceContext>::Err(ErrorCode::Unknown,
                                                 "D3D12 device not initialized");
    }
    if (impl_->deviceLostTracker_.IsDeviceLost()) {
        return Result<FrameResourceContext>::Err(
            ErrorCode::DeviceLost, impl_->DeviceLostMessage("GetFrameResourceContext"));
    }
    if (!impl_->frameInProgress_) {
        return Result<FrameResourceContext>::Err(
            ErrorCode::InvalidData,
            "GetFrameResourceContext: no frame in progress. Call BeginFrame() first.");
    }
    return Result<FrameResourceContext>::Ok(FrameResourceContext{
        .frameSlot = impl_->currentFrameSlot_,
        .framesInFlight = impl_->framesInFlight_,
        .frameSerial = impl_->frameSerial_,
    });
}

auto D3D12Device::BeginCommandList() -> Result<RHICommandList*> {
    return UnsupportedResult<RHICommandList*>("BeginCommandList");
}

auto D3D12Device::CreateBuffer(const BufferDesc& desc) -> Result<BufferHandle> {
    if (!impl_ || !impl_->device_) {
        return Result<BufferHandle>::Err(ErrorCode::InvalidData,
                                         "D3D12 CreateBuffer requires an initialized device");
    }
    if (impl_->deviceLostTracker_.IsDeviceLost()) {
        return Result<BufferHandle>::Err(ErrorCode::DeviceLost,
                                         impl_->DeviceLostMessage("CreateBuffer"));
    }
    auto validation = Validate(desc);
    if (validation.IsErr()) {
        return Result<BufferHandle>::Err(validation.GetError(),
                                         std::string(validation.GetMessage()));
    }

    auto createInfo = MakeD3D12BufferAllocationCreateInfo(desc);
    if (createInfo.IsErr()) {
        return Result<BufferHandle>::Err(createInfo.GetError(),
                                         std::string(createInfo.GetMessage()));
    }
    auto resourceDesc = MakeD3D12BufferResourceDesc(desc);
    if (resourceDesc.IsErr()) {
        return Result<BufferHandle>::Err(resourceDesc.GetError(),
                                         std::string(resourceDesc.GetMessage()));
    }

    const D3D12_RESOURCE_STATES nativeInitialState = InitialBufferState(desc);
    auto resource = impl_->gpuAllocator_.CreateCommittedResource(
        createInfo.Unwrap(), resourceDesc.Unwrap(), nativeInitialState, nullptr);
    if (resource.IsErr()) {
        return Result<BufferHandle>::Err(resource.GetError(), std::string(resource.GetMessage()));
    }
    D3D12GpuResourceAllocation allocation = std::move(resource).Unwrap();

    const BufferHandle handle = impl_->registries_.buffers.Allocate(desc.debugName);
    auto recordResult = impl_->registries_.buffers.Lookup(handle, "CreateBuffer");
    if (recordResult.IsErr()) {
        impl_->gpuAllocator_.Release(allocation);
        impl_->registries_.buffers.Destroy(handle);
        return Result<BufferHandle>::Err(recordResult.GetError(),
                                         std::string(recordResult.GetMessage()));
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
    if (impl_) {
        auto recordResult = impl_->registries_.buffers.Lookup(handle, "DestroyBuffer");
        if (recordResult.IsOk()) {
            D3D12BufferRecord& record = recordResult.Unwrap().get();
            record.resource.Reset();
            if (record.allocation.IsValid()) {
                impl_->gpuAllocator_.Release(record.allocation);
            }
            if (record.backingBlock.IsValid()) {
                auto backing = impl_->registries_.backingBlocks.Lookup(record.backingBlock,
                                                                       "DestroyBuffer backing");
                if (backing.IsOk()) {
                    D3D12BackingBlockRecord& backingRecord = backing.Unwrap().get();
                    if (backingRecord.livePlacedResourceCount > 0) {
                        --backingRecord.livePlacedResourceCount;
                    }
                }
            }
        }
        impl_->registries_.buffers.Destroy(handle);
    }
}

auto D3D12Device::AllocateBackingBlock(const RhiBackingBlockDesc& desc)
    -> Result<RhiBackingBlockHandle> {
    auto validation = Validate(desc);
    if (validation.IsErr()) {
        return Result<RhiBackingBlockHandle>::Err(validation.GetError(),
                                                  std::string(validation.GetMessage()));
    }
    if (!impl_ || !impl_->gpuAllocator_.IsInitialized()) {
        return Result<RhiBackingBlockHandle>::Err(
            ErrorCode::InvalidData,
            "D3D12 AllocateBackingBlock requires initialized backend-private D3D12MA allocator");
    }
    if (impl_->deviceLostTracker_.IsDeviceLost()) {
        return Result<RhiBackingBlockHandle>::Err(ErrorCode::DeviceLost,
                                                  impl_->DeviceLostMessage("AllocateBackingBlock"));
    }
    auto allocation = impl_->gpuAllocator_.AllocateBackingBlock(desc);
    if (allocation.IsErr()) {
        return Result<RhiBackingBlockHandle>::Err(allocation.GetError(),
                                                  std::string(allocation.GetMessage()));
    }
    D3D12GpuAllocation backingAllocation = std::move(allocation).Unwrap();

    const RhiBackingBlockHandle handle = impl_->registries_.backingBlocks.Allocate(desc.debugName);
    auto recordResult = impl_->registries_.backingBlocks.Lookup(handle, "AllocateBackingBlock");
    if (recordResult.IsErr()) {
        impl_->gpuAllocator_.Release(backingAllocation);
        impl_->registries_.backingBlocks.Destroy(handle);
        return Result<RhiBackingBlockHandle>::Err(recordResult.GetError(),
                                                  std::string(recordResult.GetMessage()));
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
        return Result<BufferHandle>::Err(ErrorCode::InvalidData,
                                         "D3D12 CreatePlacedBuffer requires an initialized device");
    }
    if (impl_->deviceLostTracker_.IsDeviceLost()) {
        return Result<BufferHandle>::Err(ErrorCode::DeviceLost,
                                         impl_->DeviceLostMessage("CreatePlacedBuffer"));
    }
    auto backingResult =
        impl_->registries_.backingBlocks.Lookup(desc.backingBlock, "CreatePlacedBuffer");
    if (backingResult.IsErr()) {
        return Result<BufferHandle>::Err(backingResult.GetError(),
                                         std::string(backingResult.GetMessage()));
    }
    D3D12BackingBlockRecord& backing = backingResult.Unwrap().get();
    auto validation = Validate(desc, backing.desc);
    if (validation.IsErr()) {
        return Result<BufferHandle>::Err(validation.GetError(),
                                         std::string(validation.GetMessage()));
    }
    auto resourceDesc = MakeD3D12BufferResourceDesc(desc.buffer);
    if (resourceDesc.IsErr()) {
        return Result<BufferHandle>::Err(resourceDesc.GetError(),
                                         std::string(resourceDesc.GetMessage()));
    }
    auto nativeInitialState = ToD3D12BufferState(desc.initialState);
    if (nativeInitialState.IsErr()) {
        return Result<BufferHandle>::Err(nativeInitialState.GetError(),
                                         std::string(nativeInitialState.GetMessage()));
    }
    const D3D12_RESOURCE_STATES nativeState = nativeInitialState.Unwrap();

    auto placed = impl_->gpuAllocator_.CreatePlacedResource(
        backing.allocation, desc.offset, resourceDesc.Unwrap(), nativeState, nullptr);
    if (placed.IsErr()) {
        return Result<BufferHandle>::Err(placed.GetError(), std::string(placed.GetMessage()));
    }

    const BufferHandle handle = impl_->registries_.buffers.Allocate(desc.buffer.debugName);
    auto recordResult = impl_->registries_.buffers.Lookup(handle, "CreatePlacedBuffer");
    if (recordResult.IsErr()) {
        impl_->registries_.buffers.Destroy(handle);
        return Result<BufferHandle>::Err(recordResult.GetError(),
                                         std::string(recordResult.GetMessage()));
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
            ErrorCode::InvalidData, "D3D12 CreatePlacedTexture requires an initialized device");
    }
    if (impl_->deviceLostTracker_.IsDeviceLost()) {
        return Result<TextureHandle>::Err(ErrorCode::DeviceLost,
                                          impl_->DeviceLostMessage("CreatePlacedTexture"));
    }
    auto backingResult =
        impl_->registries_.backingBlocks.Lookup(desc.backingBlock, "CreatePlacedTexture");
    if (backingResult.IsErr()) {
        return Result<TextureHandle>::Err(backingResult.GetError(),
                                          std::string(backingResult.GetMessage()));
    }
    D3D12BackingBlockRecord& backing = backingResult.Unwrap().get();
    auto validation = Validate(desc, backing.desc);
    if (validation.IsErr()) {
        return Result<TextureHandle>::Err(validation.GetError(),
                                          std::string(validation.GetMessage()));
    }
    auto resourceDesc = MakeD3D12TextureResourceDesc(desc.texture);
    if (resourceDesc.IsErr()) {
        return Result<TextureHandle>::Err(resourceDesc.GetError(),
                                          std::string(resourceDesc.GetMessage()));
    }
    auto nativeInitialState = ToD3D12TextureState(desc.initialState);
    if (nativeInitialState.IsErr()) {
        return Result<TextureHandle>::Err(nativeInitialState.GetError(),
                                          std::string(nativeInitialState.GetMessage()));
    }
    const D3D12_RESOURCE_STATES nativeState = nativeInitialState.Unwrap();

    auto placed = impl_->gpuAllocator_.CreatePlacedResource(
        backing.allocation, desc.offset, resourceDesc.Unwrap(), nativeState, nullptr);
    if (placed.IsErr()) {
        return Result<TextureHandle>::Err(placed.GetError(), std::string(placed.GetMessage()));
    }

    const TextureHandle handle = impl_->registries_.textures.Allocate(desc.texture.debugName);
    auto recordResult = impl_->registries_.textures.Lookup(handle, "CreatePlacedTexture");
    if (recordResult.IsErr()) {
        impl_->registries_.textures.Destroy(handle);
        return Result<TextureHandle>::Err(recordResult.GetError(),
                                          std::string(recordResult.GetMessage()));
    }
    D3D12TextureRecord& record = recordResult.Unwrap().get();
    record.resource = std::move(placed).Unwrap();
    record.desc = desc.texture;
    record.info = MakeTextureInfo(desc.texture);
    record.debugName = D3D12DebugName(desc.texture.debugName);
    record.backingBlock = desc.backingBlock;
    record.currentState = desc.initialState;
    record.nativeState = nativeState;
    ++backing.livePlacedResourceCount;
    return Result<TextureHandle>::Ok(handle);
}

auto D3D12Device::GetBufferInfo(BufferHandle handle) const -> Result<BufferInfo> {
    if (!impl_) {
        return Result<BufferInfo>::Err(ErrorCode::InvalidData,
                                       "D3D12 GetBufferInfo requires an initialized device");
    }
    auto record = impl_->registries_.buffers.Lookup(handle, "GetBufferInfo");
    if (record.IsErr()) {
        return Result<BufferInfo>::Err(record.GetError(), std::string(record.GetMessage()));
    }
    return Result<BufferInfo>::Ok(record.Unwrap().get().info);
}

auto D3D12Device::WriteBuffer(BufferHandle handle, std::uint64_t offset,
                              std::span<const std::byte> data) -> Result<void> {
    if (!impl_ || !impl_->device_) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "D3D12 WriteBuffer requires an initialized device");
    }
    if (impl_->deviceLostTracker_.IsDeviceLost()) {
        return Result<void>::Err(ErrorCode::DeviceLost, impl_->DeviceLostMessage("WriteBuffer"));
    }
    auto frameGuard = RequireNoActiveFrame(impl_->frameInProgress_, "WriteBuffer");
    if (frameGuard.IsErr()) {
        return frameGuard;
    }
    if (data.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData, "WriteBuffer: empty data span");
    }

    auto recordResult = impl_->registries_.buffers.Lookup(handle, "WriteBuffer");
    if (recordResult.IsErr()) {
        return Result<void>::Err(recordResult.GetError(), std::string(recordResult.GetMessage()));
    }
    D3D12BufferRecord& record = recordResult.Unwrap().get();
    if (record.desc.memoryUsage != MemoryUsage::CpuToGpu &&
        record.desc.memoryUsage != MemoryUsage::GpuToCpu) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "WriteBuffer: buffer must use CPU-visible memory");
    }
    auto range = CheckedRange(offset, data.size(), record.desc.size, "WriteBuffer", "write");
    if (range.IsErr()) {
        return range;
    }

    D3D12_RANGE readRange{0, 0};
    void* mapped = nullptr;
    HRESULT result = record.resource->Map(0, &readRange, &mapped);
    if (FAILED(result)) {
        const ErrorCode error =
            ClassifyD3D12Failure(impl_->deviceLostTracker_, "ID3D12Resource::Map(WriteBuffer)",
                                 result, impl_->device_.Get());
        return Result<void>::Err(error,
                                 D3D12HResultMessage("ID3D12Resource::Map(WriteBuffer)", result));
    }

    auto* mappedBytes = static_cast<std::byte*>(mapped) + offset;
    std::memcpy(mappedBytes, data.data(), data.size());
    const D3D12_RANGE writtenRange{
        static_cast<SIZE_T>(offset),
        static_cast<SIZE_T>(offset + static_cast<std::uint64_t>(data.size())),
    };
    record.resource->Unmap(0, &writtenRange);
    return Result<void>::Ok();
}

auto D3D12Device::CopyBuffer(BufferHandle src, BufferHandle dst, std::uint64_t srcOffset,
                             std::uint64_t dstOffset, std::uint64_t size) -> Result<void> {
    if (!impl_ || !impl_->device_) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "D3D12 CopyBuffer requires an initialized device");
    }
    if (impl_->deviceLostTracker_.IsDeviceLost()) {
        return Result<void>::Err(ErrorCode::DeviceLost, impl_->DeviceLostMessage("CopyBuffer"));
    }
    auto frameGuard = RequireNoActiveFrame(impl_->frameInProgress_, "CopyBuffer");
    if (frameGuard.IsErr()) {
        return frameGuard;
    }

    auto srcRecordResult = impl_->registries_.buffers.Lookup(src, "CopyBuffer src");
    if (srcRecordResult.IsErr()) {
        return Result<void>::Err(srcRecordResult.GetError(),
                                 "CopyBuffer: " + std::string(srcRecordResult.GetMessage()));
    }
    auto dstRecordResult = impl_->registries_.buffers.Lookup(dst, "CopyBuffer dst");
    if (dstRecordResult.IsErr()) {
        return Result<void>::Err(dstRecordResult.GetError(),
                                 "CopyBuffer: " + std::string(dstRecordResult.GetMessage()));
    }
    D3D12BufferRecord& srcRecord = srcRecordResult.Unwrap().get();
    D3D12BufferRecord& dstRecord = dstRecordResult.Unwrap().get();
    if (!HasAnyFlag(srcRecord.desc.usage, BufferUsage::TransferSrc)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "CopyBuffer: src buffer must have TransferSrc usage");
    }
    if (!HasAnyFlag(dstRecord.desc.usage, BufferUsage::TransferDst)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "CopyBuffer: dst buffer must have TransferDst usage");
    }
    if (srcRecord.desc.memoryUsage == MemoryUsage::GpuToCpu) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "CopyBuffer: readback buffers cannot be D3D12 copy sources");
    }
    if (dstRecord.desc.memoryUsage == MemoryUsage::CpuToGpu) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "CopyBuffer: upload buffers cannot be D3D12 copy destinations");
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
                                 "D3D12 helper");
    }

    auto commandResult = impl_->BeginInternalCopyCommandList("CopyBuffer");
    if (commandResult.IsErr()) {
        return Result<void>::Err(commandResult.GetError(), std::string(commandResult.GetMessage()));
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
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "D3D12 CopyBufferToTexture requires an initialized device");
    }
    if (impl_->deviceLostTracker_.IsDeviceLost()) {
        return Result<void>::Err(ErrorCode::DeviceLost,
                                 impl_->DeviceLostMessage("CopyBufferToTexture"));
    }
    auto frameGuard = RequireNoActiveFrame(impl_->frameInProgress_, "CopyBufferToTexture");
    if (frameGuard.IsErr()) {
        return frameGuard;
    }

    auto srcRecordResult = impl_->registries_.buffers.Lookup(src, "CopyBufferToTexture src");
    if (srcRecordResult.IsErr()) {
        return Result<void>::Err(srcRecordResult.GetError(),
                                 "CopyBufferToTexture: " +
                                     std::string(srcRecordResult.GetMessage()));
    }
    auto dstRecordResult = impl_->registries_.textures.Lookup(dst, "CopyBufferToTexture dst");
    if (dstRecordResult.IsErr()) {
        return Result<void>::Err(dstRecordResult.GetError(),
                                 "CopyBufferToTexture: " +
                                     std::string(dstRecordResult.GetMessage()));
    }
    D3D12BufferRecord& srcRecord = srcRecordResult.Unwrap().get();
    D3D12TextureRecord& dstRecord = dstRecordResult.Unwrap().get();
    if (!HasAnyFlag(srcRecord.desc.usage, BufferUsage::TransferSrc)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "CopyBufferToTexture: src buffer must have TransferSrc usage");
    }
    if (srcRecord.desc.memoryUsage == MemoryUsage::GpuToCpu) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "CopyBufferToTexture: readback buffers cannot be D3D12 copy sources");
    }
    if (!HasAnyFlag(dstRecord.desc.usage, TextureUsage::TransferDst)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "CopyBufferToTexture: dst texture must have TransferDst usage");
    }

    auto bppResult = ValidateTextureCopyRegion(dstRecord.desc, region, "CopyBufferToTexture");
    if (bppResult.IsErr()) {
        return Result<void>::Err(bppResult.GetError(), std::string(bppResult.GetMessage()));
    }
    auto footprintResult = BuildD3D12CopyFootprint(
        dstRecord.desc.format, region.width, region.height, region.bufferRowLength,
        region.bufferOffset, bppResult.Unwrap(), "CopyBufferToTexture");
    if (footprintResult.IsErr()) {
        return Result<void>::Err(footprintResult.GetError(),
                                 std::string(footprintResult.GetMessage()));
    }
    const D3D12CopyFootprint footprint = footprintResult.Unwrap();
    auto srcRange = CheckedRange(region.bufferOffset, footprint.requiredBytes, srcRecord.desc.size,
                                 "CopyBufferToTexture", "source");
    if (srcRange.IsErr()) {
        return srcRange;
    }

    auto commandResult = impl_->BeginInternalCopyCommandList("CopyBufferToTexture");
    if (commandResult.IsErr()) {
        return Result<void>::Err(commandResult.GetError(), std::string(commandResult.GetMessage()));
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
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "D3D12 ReadBuffer requires an initialized device");
    }
    if (impl_->deviceLostTracker_.IsDeviceLost()) {
        return Result<void>::Err(ErrorCode::DeviceLost, impl_->DeviceLostMessage("ReadBuffer"));
    }
    auto frameGuard = RequireNoActiveFrame(impl_->frameInProgress_, "ReadBuffer");
    if (frameGuard.IsErr()) {
        return frameGuard;
    }
    if (dst.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData, "ReadBuffer: empty destination span");
    }

    auto recordResult = impl_->registries_.buffers.Lookup(handle, "ReadBuffer");
    if (recordResult.IsErr()) {
        return Result<void>::Err(recordResult.GetError(), std::string(recordResult.GetMessage()));
    }
    D3D12BufferRecord& record = recordResult.Unwrap().get();
    if (record.desc.memoryUsage != MemoryUsage::GpuToCpu) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ReadBuffer: buffer must be MemoryUsage::GpuToCpu");
    }
    auto range = CheckedRange(offset, dst.size(), record.desc.size, "ReadBuffer", "read");
    if (range.IsErr()) {
        return range;
    }

    if (impl_->lastSubmittedGpuProgress_.IsValid() &&
        impl_->completedGpuProgress_ < impl_->lastSubmittedGpuProgress_) {
        auto waitResult = impl_->WaitForFenceValue(impl_->lastSubmittedGpuProgress_.value,
                                                   "ID3D12Fence::SetEventOnCompletion(ReadBuffer)");
        if (waitResult.IsErr()) {
            return waitResult;
        }
        impl_->completedGpuProgress_ = impl_->lastSubmittedGpuProgress_;
    }

    const D3D12_RANGE readRange{
        static_cast<SIZE_T>(offset),
        static_cast<SIZE_T>(offset + static_cast<std::uint64_t>(dst.size())),
    };
    void* mapped = nullptr;
    HRESULT result = record.resource->Map(0, &readRange, &mapped);
    if (FAILED(result)) {
        const ErrorCode error =
            ClassifyD3D12Failure(impl_->deviceLostTracker_, "ID3D12Resource::Map(ReadBuffer)",
                                 result, impl_->device_.Get());
        return Result<void>::Err(error,
                                 D3D12HResultMessage("ID3D12Resource::Map(ReadBuffer)", result));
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
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "D3D12 CopyTextureToBuffer requires an initialized device");
    }
    if (impl_->deviceLostTracker_.IsDeviceLost()) {
        return Result<void>::Err(ErrorCode::DeviceLost,
                                 impl_->DeviceLostMessage("CopyTextureToBuffer"));
    }
    auto frameGuard = RequireNoActiveFrame(impl_->frameInProgress_, "CopyTextureToBuffer");
    if (frameGuard.IsErr()) {
        return frameGuard;
    }

    auto srcRecordResult = impl_->registries_.textures.Lookup(src, "CopyTextureToBuffer src");
    if (srcRecordResult.IsErr()) {
        return Result<void>::Err(srcRecordResult.GetError(),
                                 "CopyTextureToBuffer: " +
                                     std::string(srcRecordResult.GetMessage()));
    }
    auto dstRecordResult = impl_->registries_.buffers.Lookup(dst, "CopyTextureToBuffer dst");
    if (dstRecordResult.IsErr()) {
        return Result<void>::Err(dstRecordResult.GetError(),
                                 "CopyTextureToBuffer: " +
                                     std::string(dstRecordResult.GetMessage()));
    }
    D3D12TextureRecord& srcRecord = srcRecordResult.Unwrap().get();
    D3D12BufferRecord& dstRecord = dstRecordResult.Unwrap().get();
    if (!HasAnyFlag(srcRecord.desc.usage, TextureUsage::TransferSrc)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "CopyTextureToBuffer: src texture must have TransferSrc usage");
    }
    if (!HasAnyFlag(dstRecord.desc.usage, BufferUsage::TransferDst)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "CopyTextureToBuffer: dst buffer must have TransferDst usage");
    }
    if (dstRecord.desc.memoryUsage == MemoryUsage::CpuToGpu) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "CopyTextureToBuffer: upload buffers cannot be D3D12 copy destinations");
    }

    auto bppResult = ValidateTextureCopyRegion(srcRecord.desc, region, "CopyTextureToBuffer");
    if (bppResult.IsErr()) {
        return Result<void>::Err(bppResult.GetError(), std::string(bppResult.GetMessage()));
    }
    auto footprintResult = BuildD3D12CopyFootprint(
        srcRecord.desc.format, region.width, region.height, region.bufferRowLength,
        region.bufferOffset, bppResult.Unwrap(), "CopyTextureToBuffer");
    if (footprintResult.IsErr()) {
        return Result<void>::Err(footprintResult.GetError(),
                                 std::string(footprintResult.GetMessage()));
    }
    const D3D12CopyFootprint footprint = footprintResult.Unwrap();
    auto dstRange = CheckedRange(region.bufferOffset, footprint.requiredBytes, dstRecord.desc.size,
                                 "CopyTextureToBuffer", "destination");
    if (dstRange.IsErr()) {
        return dstRange;
    }

    auto commandResult = impl_->BeginInternalCopyCommandList("CopyTextureToBuffer");
    if (commandResult.IsErr()) {
        return Result<void>::Err(commandResult.GetError(), std::string(commandResult.GetMessage()));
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
        return Result<ShaderHandle>::Err(ErrorCode::InvalidData,
                                         "D3D12 CreateShaderModule requires an initialized device");
    }
    if (impl_->deviceLostTracker_.IsDeviceLost()) {
        return Result<ShaderHandle>::Err(ErrorCode::DeviceLost,
                                         impl_->DeviceLostMessage("CreateShaderModule"));
    }

    auto moduleResult = D3D12ShaderModule::Create(desc);
    if (moduleResult.IsErr()) {
        return Result<ShaderHandle>::Err(moduleResult.GetError(),
                                         "D3D12Device::CreateShaderModule: " +
                                             std::string(moduleResult.GetMessage()));
    }

    const ShaderHandle handle = impl_->registries_.shaderModules.Allocate(desc.debugName);
    auto recordResult = impl_->registries_.shaderModules.Lookup(handle, "CreateShaderModule");
    if (recordResult.IsErr()) {
        impl_->registries_.shaderModules.Destroy(handle);
        return Result<ShaderHandle>::Err(recordResult.GetError(),
                                         std::string(recordResult.GetMessage()));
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
            ErrorCode::InvalidData, "D3D12 CreatePipelineLayout requires an initialized device");
    }
    if (impl_->deviceLostTracker_.IsDeviceLost()) {
        return Result<PipelineHandle>::Err(ErrorCode::DeviceLost,
                                           impl_->DeviceLostMessage("CreatePipelineLayout"));
    }
    auto validation = Validate(desc);
    if (validation.IsErr()) {
        return Result<PipelineHandle>::Err(validation.GetError(),
                                           std::string(validation.GetMessage()));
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
            return Result<PipelineHandle>::Err(layoutRecord.GetError(),
                                               std::string(layoutRecord.GetMessage()));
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
        return Result<PipelineHandle>::Err(rootSignatureResult.GetError(),
                                           "D3D12Device::CreatePipelineLayout: " +
                                               std::string(rootSignatureResult.GetMessage()));
    }
    D3D12RootSignature rootSignature = std::move(rootSignatureResult).Unwrap();
    D3D12RootSignaturePlan rootSignaturePlan = rootSignature.Plan();

    const PipelineHandle handle = impl_->registries_.pipelineLayouts.Allocate(desc.debugName);
    auto recordResult = impl_->registries_.pipelineLayouts.Lookup(handle, "CreatePipelineLayout");
    if (recordResult.IsErr()) {
        impl_->registries_.pipelineLayouts.Destroy(handle);
        return Result<PipelineHandle>::Err(recordResult.GetError(),
                                           std::string(recordResult.GetMessage()));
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
    if (impl_) {
        auto recordResult =
            impl_->registries_.pipelineLayouts.Lookup(handle, "DestroyPipelineLayout");
        if (recordResult.IsOk()) {
            D3D12PipelineLayoutRecord& record = recordResult.Unwrap().get();
            record.bindGroupLayouts.clear();
            record.pushConstantRanges.clear();
            record.rootSignature = D3D12RootSignature{};
            record.rootSignaturePlan = D3D12RootSignaturePlan{};
        }
        impl_->registries_.pipelineLayouts.Destroy(handle);
    }
}

auto D3D12Device::CreateGraphicsPipeline(const GraphicsPipelineDesc& desc)
    -> Result<PipelineHandle> {
    if (!impl_ || !impl_->device_) {
        return Result<PipelineHandle>::Err(
            ErrorCode::InvalidData, "D3D12 CreateGraphicsPipeline requires an initialized device");
    }
    if (impl_->deviceLostTracker_.IsDeviceLost()) {
        return Result<PipelineHandle>::Err(ErrorCode::DeviceLost,
                                           impl_->DeviceLostMessage("CreateGraphicsPipeline"));
    }
    auto validation = Validate(desc);
    if (validation.IsErr()) {
        return Result<PipelineHandle>::Err(validation.GetError(),
                                           std::string(validation.GetMessage()));
    }

    auto layoutRecord =
        impl_->registries_.pipelineLayouts.Lookup(desc.pipelineLayout, "CreateGraphicsPipeline");
    if (layoutRecord.IsErr()) {
        return Result<PipelineHandle>::Err(layoutRecord.GetError(),
                                           std::string(layoutRecord.GetMessage()));
    }
    auto vertexShaderRecord =
        impl_->registries_.shaderModules.Lookup(desc.vertexShader, "CreateGraphicsPipeline");
    if (vertexShaderRecord.IsErr()) {
        return Result<PipelineHandle>::Err(vertexShaderRecord.GetError(),
                                           std::string(vertexShaderRecord.GetMessage()));
    }
    auto fragmentShaderRecord =
        impl_->registries_.shaderModules.Lookup(desc.fragmentShader, "CreateGraphicsPipeline");
    if (fragmentShaderRecord.IsErr()) {
        return Result<PipelineHandle>::Err(fragmentShaderRecord.GetError(),
                                           std::string(fragmentShaderRecord.GetMessage()));
    }

    const D3D12PipelineLayoutRecord& layoutData = layoutRecord.Unwrap().get();
    const D3D12ShaderModuleRecord& vertexShaderData = vertexShaderRecord.Unwrap().get();
    const D3D12ShaderModuleRecord& fragmentShaderData = fragmentShaderRecord.Unwrap().get();
    if (vertexShaderData.format != ShaderBytecodeFormat::Dxil ||
        !vertexShaderData.module.IsValid()) {
        return Result<PipelineHandle>::Err(
            ErrorCode::InvalidData,
            "D3D12 CreateGraphicsPipeline requires a live DXIL vertex shader module");
    }
    if (fragmentShaderData.format != ShaderBytecodeFormat::Dxil ||
        !fragmentShaderData.module.IsValid()) {
        return Result<PipelineHandle>::Err(
            ErrorCode::InvalidData,
            "D3D12 CreateGraphicsPipeline requires a live DXIL fragment shader module");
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
        return Result<PipelineHandle>::Err(pipelineResult.GetError(),
                                           "D3D12Device::CreateGraphicsPipeline: " +
                                               std::string(pipelineResult.GetMessage()));
    }

    const PipelineHandle handle = impl_->registries_.graphicsPipelines.Allocate(desc.debugName);
    auto recordResult =
        impl_->registries_.graphicsPipelines.Lookup(handle, "CreateGraphicsPipeline");
    if (recordResult.IsErr()) {
        impl_->registries_.graphicsPipelines.Destroy(handle);
        return Result<PipelineHandle>::Err(recordResult.GetError(),
                                           std::string(recordResult.GetMessage()));
    }

    D3D12GraphicsPipelineRecord& record = recordResult.Unwrap().get();
    record.debugName = D3D12DebugName(desc.debugName);
    record.vertexShader = desc.vertexShader;
    record.fragmentShader = desc.fragmentShader;
    record.pipelineLayout = desc.pipelineLayout;
    record.colorAttachmentFormat = desc.colorAttachmentFormat;
    record.topology = desc.topology;
    record.pipeline = std::move(pipelineResult).Unwrap();

    return Result<PipelineHandle>::Ok(handle);
}

void D3D12Device::DestroyGraphicsPipeline(PipelineHandle handle) noexcept {
    if (impl_) {
        auto recordResult =
            impl_->registries_.graphicsPipelines.Lookup(handle, "DestroyGraphicsPipeline");
        if (recordResult.IsOk()) {
            D3D12GraphicsPipelineRecord& record = recordResult.Unwrap().get();
            record.pipeline = D3D12GraphicsPipeline{};
        }
        impl_->registries_.graphicsPipelines.Destroy(handle);
    }
}

auto D3D12Device::CreateTexture(const TextureDesc& desc) -> Result<TextureHandle> {
    if (!impl_ || !impl_->device_) {
        return Result<TextureHandle>::Err(ErrorCode::InvalidData,
                                          "D3D12 CreateTexture requires an initialized device");
    }
    if (impl_->deviceLostTracker_.IsDeviceLost()) {
        return Result<TextureHandle>::Err(ErrorCode::DeviceLost,
                                          impl_->DeviceLostMessage("CreateTexture"));
    }
    auto validation = Validate(desc);
    if (validation.IsErr()) {
        return Result<TextureHandle>::Err(validation.GetError(),
                                          std::string(validation.GetMessage()));
    }
    auto createInfo = MakeD3D12TextureAllocationCreateInfo(desc);
    if (createInfo.IsErr()) {
        return Result<TextureHandle>::Err(createInfo.GetError(),
                                          std::string(createInfo.GetMessage()));
    }
    auto resourceDesc = MakeD3D12TextureResourceDesc(desc);
    if (resourceDesc.IsErr()) {
        return Result<TextureHandle>::Err(resourceDesc.GetError(),
                                          std::string(resourceDesc.GetMessage()));
    }

    constexpr D3D12_RESOURCE_STATES kNativeInitialState = D3D12_RESOURCE_STATE_COMMON;
    auto resource = impl_->gpuAllocator_.CreateCommittedResource(
        createInfo.Unwrap(), resourceDesc.Unwrap(), kNativeInitialState, nullptr);
    if (resource.IsErr()) {
        return Result<TextureHandle>::Err(resource.GetError(), std::string(resource.GetMessage()));
    }
    D3D12GpuResourceAllocation allocation = std::move(resource).Unwrap();

    const TextureHandle handle = impl_->registries_.textures.Allocate(desc.debugName);
    auto recordResult = impl_->registries_.textures.Lookup(handle, "CreateTexture");
    if (recordResult.IsErr()) {
        impl_->gpuAllocator_.Release(allocation);
        impl_->registries_.textures.Destroy(handle);
        return Result<TextureHandle>::Err(recordResult.GetError(),
                                          std::string(recordResult.GetMessage()));
    }
    D3D12TextureRecord& record = recordResult.Unwrap().get();
    record.resource = std::move(allocation.resource);
    record.allocation = std::move(allocation.allocation);
    record.desc = desc;
    record.info = MakeTextureInfo(desc);
    record.debugName = D3D12DebugName(desc.debugName);
    record.currentState = ResourceState::Common;
    record.nativeState = kNativeInitialState;
    return Result<TextureHandle>::Ok(handle);
}

void D3D12Device::DestroyTexture(TextureHandle handle) noexcept {
    if (impl_) {
        auto recordResult = impl_->registries_.textures.Lookup(handle, "DestroyTexture");
        if (recordResult.IsOk()) {
            D3D12TextureRecord& record = recordResult.Unwrap().get();
            record.resource.Reset();
            if (record.allocation.IsValid()) {
                impl_->gpuAllocator_.Release(record.allocation);
            }
            if (record.backingBlock.IsValid()) {
                auto backing = impl_->registries_.backingBlocks.Lookup(record.backingBlock,
                                                                       "DestroyTexture backing");
                if (backing.IsOk()) {
                    D3D12BackingBlockRecord& backingRecord = backing.Unwrap().get();
                    if (backingRecord.livePlacedResourceCount > 0) {
                        --backingRecord.livePlacedResourceCount;
                    }
                }
            }
        }
        impl_->registries_.textures.Destroy(handle);
    }
}

auto D3D12Device::GetTextureInfo(TextureHandle handle) const -> Result<TextureInfo> {
    if (!impl_) {
        return Result<TextureInfo>::Err(ErrorCode::InvalidData,
                                        "D3D12 GetTextureInfo requires an initialized device");
    }
    auto record = impl_->registries_.textures.Lookup(handle, "GetTextureInfo");
    if (record.IsErr()) {
        return Result<TextureInfo>::Err(record.GetError(), std::string(record.GetMessage()));
    }
    return Result<TextureInfo>::Ok(record.Unwrap().get().info);
}

auto D3D12Device::CreateAccelerationStructure(const AccelerationStructureDesc& desc)
    -> Result<AccelerationStructureHandle> {
    auto validation = Validate(desc);
    if (validation.IsErr()) {
        return Result<AccelerationStructureHandle>::Err(validation.GetError(),
                                                        std::string(validation.GetMessage()));
    }
    return Result<AccelerationStructureHandle>::Err(
        ErrorCode::InvalidData,
        "D3D12 CreateAccelerationStructure storage is intentionally unsupported until RF-11 "
        "resource allocation and DXR readiness phases; backend-private AS registry is initialized");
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
            ErrorCode::InvalidData,
            "D3D12 GetAccelerationStructureInfo requires an initialized device");
    }
    auto record =
        impl_->registries_.accelerationStructures.Lookup(handle, "GetAccelerationStructureInfo");
    if (record.IsErr()) {
        return Result<AccelerationStructureInfo>::Err(record.GetError(),
                                                      std::string(record.GetMessage()));
    }
    return Result<AccelerationStructureInfo>::Ok(record.Unwrap().get().info);
}

auto D3D12Device::CreateSampler(const SamplerDesc& desc) -> Result<SamplerHandle> {
    if (!impl_) {
        return Result<SamplerHandle>::Err(ErrorCode::InvalidData,
                                          "D3D12 CreateSampler requires an initialized device");
    }
    auto validation = Validate(desc);
    if (validation.IsErr()) {
        return Result<SamplerHandle>::Err(validation.GetError(),
                                          std::string(validation.GetMessage()));
    }
    auto nativeDesc = BuildD3D12SamplerDesc(desc);
    if (nativeDesc.IsErr()) {
        return Result<SamplerHandle>::Err(nativeDesc.GetError(),
                                          std::string(nativeDesc.GetMessage()));
    }

    const SamplerHandle handle = impl_->registries_.samplers.Allocate(desc.debugName);
    auto recordResult = impl_->registries_.samplers.Lookup(handle, "CreateSampler");
    if (recordResult.IsErr()) {
        return Result<SamplerHandle>::Err(recordResult.GetError(),
                                          std::string(recordResult.GetMessage()));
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
            ErrorCode::InvalidData, "D3D12 CreateBindGroupLayout requires an initialized device");
    }
    auto validation = Validate(desc);
    if (validation.IsErr()) {
        return Result<BindGroupLayoutHandle>::Err(validation.GetError(),
                                                  std::string(validation.GetMessage()));
    }

    const BindGroupLayoutHandle handle =
        impl_->registries_.bindGroupLayouts.Allocate(desc.debugName);
    auto recordResult = impl_->registries_.bindGroupLayouts.Lookup(handle, "CreateBindGroupLayout");
    if (recordResult.IsErr()) {
        impl_->registries_.bindGroupLayouts.Destroy(handle);
        return Result<BindGroupLayoutHandle>::Err(recordResult.GetError(),
                                                  std::string(recordResult.GetMessage()));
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
            ErrorCode::InvalidData, "D3D12 AllocateBindGroup requires an initialized device");
    }
    if (impl_->deviceLostTracker_.IsDeviceLost()) {
        return Result<BindGroupHandle>::Err(ErrorCode::DeviceLost,
                                            impl_->DeviceLostMessage("AllocateBindGroup"));
    }
    auto layoutRecord = impl_->registries_.bindGroupLayouts.Lookup(layout, "AllocateBindGroup");
    if (layoutRecord.IsErr()) {
        return Result<BindGroupHandle>::Err(layoutRecord.GetError(),
                                            std::string(layoutRecord.GetMessage()));
    }
    const D3D12BindGroupLayoutRecord& layoutData = layoutRecord.Unwrap().get();
    const BindGroupHandle handle =
        impl_->registries_.bindGroups.Allocate(layoutData.debugName.c_str());
    auto bindGroupRecord = impl_->registries_.bindGroups.Lookup(handle, "AllocateBindGroup");
    if (bindGroupRecord.IsErr()) {
        impl_->registries_.bindGroups.Destroy(handle);
        return Result<BindGroupHandle>::Err(bindGroupRecord.GetError(),
                                            std::string(bindGroupRecord.GetMessage()));
    }

    D3D12BindGroupRecord& record = bindGroupRecord.Unwrap().get();
    record.layout = layout;
    record.descriptors.reserve(layoutData.bindings.size());

    auto failAllocation = [&](ErrorCode error, std::string message) -> Result<BindGroupHandle> {
        auto release = impl_->ReleaseBindGroupDescriptors(record, "AllocateBindGroup rollback");
        impl_->registries_.bindGroups.Destroy(handle);
        if (release.IsErr()) {
            return Result<BindGroupHandle>::Err(
                release.GetError(),
                message + "; rollback failed: " + std::string(release.GetMessage()));
        }
        return Result<BindGroupHandle>::Err(error, std::move(message));
    };

    for (const BindGroupLayoutEntry& binding : layoutData.bindings) {
        D3D12BindGroupRecord::DescriptorSlot slot;
        slot.binding = binding.binding;
        slot.type = binding.type;

        auto allocateView = [&]() -> Result<void> {
            auto allocation = impl_->descriptorStorage_.Allocate(D3D12DescriptorHeapKind::View);
            if (allocation.IsErr()) {
                return Result<void>::Err(
                    allocation.GetError(),
                    "D3D12 AllocateBindGroup binding=" + std::to_string(binding.binding) +
                        " view descriptor: " + std::string(allocation.GetMessage()));
            }
            slot.view = allocation.Unwrap();
            slot.hasView = true;
            return Result<void>::Ok();
        };

        auto allocateSampler = [&]() -> Result<void> {
            auto allocation = impl_->descriptorStorage_.Allocate(D3D12DescriptorHeapKind::Sampler);
            if (allocation.IsErr()) {
                return Result<void>::Err(
                    allocation.GetError(),
                    "D3D12 AllocateBindGroup binding=" + std::to_string(binding.binding) +
                        " sampler descriptor: " + std::string(allocation.GetMessage()));
            }
            slot.sampler = allocation.Unwrap();
            slot.hasSampler = true;
            return Result<void>::Ok();
        };

        switch (binding.type) {
        case BindingType::UniformBuffer: {
            auto allocation = allocateView();
            if (allocation.IsErr()) {
                return failAllocation(allocation.GetError(), std::string(allocation.GetMessage()));
            }
            break;
        }
        case BindingType::CombinedImageSampler: {
            auto viewAllocation = allocateView();
            if (viewAllocation.IsErr()) {
                return failAllocation(viewAllocation.GetError(),
                                      std::string(viewAllocation.GetMessage()));
            }
            auto samplerAllocation = allocateSampler();
            if (samplerAllocation.IsErr()) {
                if (slot.hasView) {
                    auto release = impl_->ReleaseDescriptor(
                        slot.view, {}, "AllocateBindGroup partial combined image sampler rollback");
                    if (release.IsErr()) {
                        return failAllocation(
                            release.GetError(),
                            std::string(samplerAllocation.GetMessage()) +
                                "; partial rollback failed: " + std::string(release.GetMessage()));
                    }
                    slot.hasView = false;
                }
                return failAllocation(samplerAllocation.GetError(),
                                      std::string(samplerAllocation.GetMessage()));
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
    if (impl_->frameInProgress_) {
        DUCT_LOG_ERROR(log::Category{"D3D12"},
                       "FreeBindGroup rejected while a D3D12 frame is active; retire bind groups "
                       "after submitted GPU progress is known");
        return;
    }

    auto release = impl_->ReleaseBindGroupDescriptors(record, "FreeBindGroup");
    if (release.IsErr()) {
        DUCT_LOG_ERROR(log::Category{"D3D12"}, "FreeBindGroup descriptor release failed: %.*s",
                       static_cast<int>(release.GetMessage().size()), release.GetMessage().data());
        return;
    }

    if (record.lastUseProgress.IsValid()) {
        auto retire =
            impl_->registries_.bindGroups.Retire(set, record.lastUseProgress, "FreeBindGroup");
        if (retire.IsErr()) {
            DUCT_LOG_ERROR(log::Category{"D3D12"}, "FreeBindGroup retire failed: %.*s",
                           static_cast<int>(retire.GetMessage().size()),
                           retire.GetMessage().data());
            return;
        }
        impl_->ReleaseCompletedDescriptorRetirements();
        return;
    }
    impl_->registries_.bindGroups.Destroy(set);
}

auto D3D12Device::UpdateBindGroup(std::span<const BindGroupWrite> writes) -> Result<void> {
    if (!impl_ || !impl_->device_) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "D3D12 UpdateBindGroup requires an initialized device");
    }
    if (impl_->deviceLostTracker_.IsDeviceLost()) {
        return Result<void>::Err(ErrorCode::DeviceLost,
                                 impl_->DeviceLostMessage("UpdateBindGroup"));
    }
    if (writes.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "D3D12 UpdateBindGroup requires at least one write");
    }

    for (const BindGroupWrite& write : writes) {
        auto bindGroupRecord =
            impl_->registries_.bindGroups.Lookup(write.bindGroup, "UpdateBindGroup");
        if (bindGroupRecord.IsErr()) {
            return Result<void>::Err(bindGroupRecord.GetError(),
                                     std::string(bindGroupRecord.GetMessage()));
        }
        D3D12BindGroupRecord& bindGroup = bindGroupRecord.Unwrap().get();

        auto layoutRecord =
            impl_->registries_.bindGroupLayouts.Lookup(bindGroup.layout, "UpdateBindGroup layout");
        if (layoutRecord.IsErr()) {
            return Result<void>::Err(layoutRecord.GetError(),
                                     std::string(layoutRecord.GetMessage()));
        }
        const D3D12BindGroupLayoutRecord& layout = layoutRecord.Unwrap().get();
        const BindGroupLayoutEntry* binding = FindBindingEntry(layout.bindings, write.binding);
        if (binding == nullptr) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "D3D12 UpdateBindGroup: binding is not declared by layout");
        }
        if (binding->type != write.type) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "D3D12 UpdateBindGroup: write type does not match layout binding");
        }
        if (binding->count != 1) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "D3D12 UpdateBindGroup: descriptor array writes require an "
                                     "explicit array contract");
        }

        D3D12BindGroupRecord::DescriptorSlot* descriptor =
            FindDescriptorSlot(bindGroup.descriptors, write.binding);
        if (descriptor == nullptr) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "D3D12 UpdateBindGroup: bind group descriptor slot is missing for layout binding");
        }

        switch (binding->type) {
        case BindingType::UniformBuffer: {
            if (!descriptor->hasView) {
                return Result<void>::Err(
                    ErrorCode::InvalidData,
                    "D3D12 UpdateBindGroup: uniform buffer binding has no CBV descriptor");
            }
            auto bufferRecord =
                impl_->registries_.buffers.Lookup(write.buffer.buffer, "UpdateBindGroup buffer");
            if (bufferRecord.IsErr()) {
                return Result<void>::Err(bufferRecord.GetError(),
                                         std::string(bufferRecord.GetMessage()));
            }
            const D3D12BufferRecord& buffer = bufferRecord.Unwrap().get();
            if (!HasAnyFlag(buffer.info.usage, BufferUsage::Uniform)) {
                return Result<void>::Err(
                    ErrorCode::InvalidData,
                    "D3D12 UpdateBindGroup: uniform buffer write requires Uniform usage");
            }
            if (buffer.info.memoryUsage == MemoryUsage::GpuToCpu) {
                return Result<void>::Err(
                    ErrorCode::InvalidData,
                    "D3D12 UpdateBindGroup: readback buffers cannot be bound as uniform buffers");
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
                    "aligned");
            }
            if (write.buffer.range > (std::numeric_limits<UINT>::max)()) {
                return Result<void>::Err(
                    ErrorCode::InvalidData,
                    "D3D12 UpdateBindGroup: uniform buffer range exceeds D3D12 CBV size limit");
            }

            D3D12_CONSTANT_BUFFER_VIEW_DESC cbv{};
            cbv.BufferLocation = buffer.resource->GetGPUVirtualAddress() + write.buffer.offset;
            cbv.SizeInBytes = static_cast<UINT>(write.buffer.range);
            impl_->device_->CreateConstantBufferView(&cbv, descriptor->view.cpu);
            break;
        }
        case BindingType::CombinedImageSampler: {
            if (!descriptor->hasView || !descriptor->hasSampler) {
                return Result<void>::Err(
                    ErrorCode::InvalidData,
                    "D3D12 UpdateBindGroup: combined image sampler binding is missing SRV or "
                    "SAMPLER descriptor");
            }
            auto textureRecord =
                impl_->registries_.textures.Lookup(write.image.texture, "UpdateBindGroup texture");
            if (textureRecord.IsErr()) {
                return Result<void>::Err(textureRecord.GetError(),
                                         std::string(textureRecord.GetMessage()));
            }
            const D3D12TextureRecord& texture = textureRecord.Unwrap().get();
            if (!HasAnyFlag(texture.info.usage, TextureUsage::Sampled)) {
                return Result<void>::Err(
                    ErrorCode::InvalidData,
                    "D3D12 UpdateBindGroup: sampled image write requires Sampled texture usage");
            }
            if (IsDepthFormat(texture.info.format)) {
                return Result<void>::Err(
                    ErrorCode::InvalidData,
                    "D3D12 UpdateBindGroup: sampled depth textures require a typeless depth SRV "
                    "contract");
            }
            if (texture.info.dimension != TextureDimension::Texture2D) {
                return Result<void>::Err(
                    ErrorCode::InvalidData,
                    "D3D12 UpdateBindGroup: sampled image writes require Texture2D resources");
            }
            const DXGI_FORMAT srvFormat = ToD3D12ShaderResourceFormat(texture.info.format);
            if (srvFormat == DXGI_FORMAT_UNKNOWN) {
                return Result<void>::Err(
                    ErrorCode::InvalidData,
                    "D3D12 UpdateBindGroup: sampled image format is unsupported");
            }

            auto samplerRecord =
                impl_->registries_.samplers.Lookup(write.image.sampler, "UpdateBindGroup sampler");
            if (samplerRecord.IsErr()) {
                return Result<void>::Err(samplerRecord.GetError(),
                                         std::string(samplerRecord.GetMessage()));
            }
            auto samplerDesc = BuildD3D12SamplerDesc(samplerRecord.Unwrap().get().desc);
            if (samplerDesc.IsErr()) {
                return Result<void>::Err(samplerDesc.GetError(),
                                         std::string(samplerDesc.GetMessage()));
            }

            D3D12_SHADER_RESOURCE_VIEW_DESC srv{};
            srv.Format = srvFormat;
            srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            if (texture.info.arrayLayers > 1) {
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
            break;
        }
        }
    }

    return Result<void>::Ok();
}

auto D3D12Device::SubmitAndPresent(RHICommandList& /*cmdList*/) -> Result<void> {
    if (impl_) {
        impl_->frameInProgress_ = false;
    }
    return Result<void>::Err(ErrorCode::InvalidData, D3D12Unsupported("SubmitAndPresent"));
}

} // namespace duct::rhi::d3d12
