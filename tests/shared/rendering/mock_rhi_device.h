#pragma once

#include "engine/core/error/error_code.h"
#include "engine/core/error/result.h"
#include "engine/platform/window.h"
#include "engine/rendering/rhi/rhi_bind_group.h"
#include "engine/rendering/rhi/rhi_command_list.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/rhi/rhi_handles.h"
#include "engine/rendering/rhi/rhi_pipeline.h"
#include "engine/rendering/rhi/rhi_resource_desc.h"
#include "engine/rendering/rhi/rhi_shader.h"
#include "engine/rendering/rhi/rhi_types.h"

#include <algorithm>
#include <array>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <functional>
#include <limits>
#include <optional>
#include <span>
#include <string>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

namespace duct::tests::rendering {

enum class MockSubmitAndPresentBehavior : std::uint8_t {
    NotSubmittedFailure,
    Presented,
    PresentationOutOfDate,
    PresentFailed,
    Untrackable,
};

enum class MockTargetPresentBehavior : std::uint8_t {
    Presented,
    PresentationOutOfDate,
    PresentFailed,
};

struct MockBuffer {
    duct::rhi::BufferDesc desc{};
    duct::rhi::BackingBlockHandle backingBlock{};
    std::uint64_t backingOffset = 0;
    std::vector<std::byte> storage{};
    bool destroyed = false;
    std::uint32_t destroyCount = 0;
};

struct MockTexture {
    duct::rhi::TextureDesc desc{};
    duct::rhi::BackingBlockHandle backingBlock{};
    std::uint64_t backingOffset = 0;
    std::string debugName{};
    std::vector<std::byte> storage{};
    bool destroyed = false;
    std::uint32_t destroyCount = 0;
};

struct MockAccelerationStructure {
    duct::rhi::AccelerationStructureDesc desc{};
    bool destroyed = false;
};

struct MockSampler {
    duct::rhi::SamplerDesc desc{};
    bool destroyed = false;
};

struct MockShader {
    bool destroyed = false;
};

struct MockPipeline {
    bool destroyed = false;
};

class MockCommandList final : public duct::rhi::CommandList {
  public:
    auto ResetTimestamps(duct::rhi::TimestampQueryPoolHandle, std::uint32_t, std::uint32_t)
        -> duct::Result<void> override {
        return duct::Result<void>::Ok();
    }
    auto WriteTimestamp(duct::rhi::TimestampQueryPoolHandle, std::uint32_t)
        -> duct::Result<void> override {
        return duct::Result<void>::Ok();
    }
    auto ResolveTimestamps(duct::rhi::TimestampQueryPoolHandle, std::uint32_t, std::uint32_t)
        -> duct::Result<void> override {
        return duct::Result<void>::Ok();
    }
    auto Begin() -> duct::Result<void> override {
        if (failNextBegin_) {
            failNextBegin_ = false;
            return duct::Result<void>::Err(duct::ErrorCode::BackendFailure,
                                           "mock command list begin failed",
                                           duct::ErrorSubsystem::Rendering);
        }
        return duct::Result<void>::Ok();
    }
    auto End() -> duct::Result<void> override {
        if (failNextEnd_) {
            failNextEnd_ = false;
            return duct::Result<void>::Err(duct::ErrorCode::BackendFailure,
                                           "mock command list end failed",
                                           duct::ErrorSubsystem::Rendering);
        }
        return duct::Result<void>::Ok();
    }
    void SetFailNextBegin(bool value) noexcept { failNextBegin_ = value; }
    void SetFailNextEnd(bool value) noexcept { failNextEnd_ = value; }
    auto BeginRendering(const duct::rhi::RenderingInfo&) -> duct::Result<void> override {
        ++beginRenderingCount;
        if (beginRenderingCount == failRenderingPass && failBeginRendering) {
            return duct::Result<void>::Err(duct::ErrorCode::BackendFailure,
                                           "mock BeginRendering failed",
                                           duct::ErrorSubsystem::Rendering);
        }
        return duct::Result<void>::Ok();
    }
    auto EndRendering() -> duct::Result<void> override {
        ++endRenderingCount;
        if (beginRenderingCount == failRenderingPass && failEndRendering) {
            return duct::Result<void>::Err(duct::ErrorCode::BackendFailure,
                                           "mock EndRendering failed",
                                           duct::ErrorSubsystem::Rendering);
        }
        return duct::Result<void>::Ok();
    }
    std::uint32_t beginRenderingCount = 0;
    std::uint32_t endRenderingCount = 0;
    std::uint32_t failRenderingPass = 0;
    bool failBeginRendering = false;
    bool failEndRendering = false;
    bool failSetViewport = false;
    bool failDrawIndexed = false;
    auto TransitionResources(std::span<const duct::rhi::ResourceBarrierDesc> barriers)
        -> duct::Result<void> override {
        auto validation = duct::rhi::ValidateResourceBarrierBatch(barriers);
        if (validation.IsErr()) {
            return validation;
        }
        // Record every barrier (Texture/Buffer/AccelerationStructure/Aliasing) in submission
        // order so tests can assert that an aliasing barrier precedes the after-resource's first
        // use without a GPU. Never silently no-op the aliasing barrier.
        recordedBarriers.insert(recordedBarriers.end(), barriers.begin(), barriers.end());
        return duct::Result<void>::Ok();
    }
    auto CopyBufferToTexture(duct::rhi::BufferHandle src, std::uint64_t srcOffset,
                             std::uint32_t rowPitch, duct::rhi::TextureHandle dst,
                             const duct::rhi::TextureCopyRegion& region)
        -> duct::Result<void> override {
        bufferTextureCopies.push_back({src, srcOffset, rowPitch, dst, region});
        return duct::Result<void>::Ok();
    }
    struct BufferTextureCopy {
        duct::rhi::BufferHandle src;
        std::uint64_t offset;
        std::uint32_t rowPitch;
        duct::rhi::TextureHandle dst;
        duct::rhi::TextureCopyRegion region;
    };
    std::vector<BufferTextureCopy> bufferTextureCopies;

    auto CopyTextureRegion(const duct::rhi::RenderingAttachmentTarget& source,
                           duct::rhi::TextureHandle destination,
                           const duct::rhi::TextureCopyRegion& region)
        -> duct::Result<void> override {
        auto validation = duct::rhi::ValidateTextureCopyRegion(source, destination, region);
        if (validation.IsOk()) {
            recordedTextureCopies.push_back({source, destination, region});
        }
        return validation;
    }
    auto CopyTextureToBuffer(duct::rhi::TextureHandle, duct::rhi::BufferHandle, std::uint32_t)
        -> duct::Result<void> override {
        return duct::Result<void>::Ok();
    }
    auto CopyBufferRegion(duct::rhi::BufferHandle src, std::uint64_t srcOffset,
                          duct::rhi::BufferHandle dst, std::uint64_t dstOffset, std::uint64_t size)
        -> duct::Result<void> override {
        recordedBufferCopies.push_back({src, srcOffset, dst, dstOffset, size});
        return duct::Result<void>::Ok();
    }
    auto SetComputePipeline(duct::rhi::PipelineHandle) -> duct::Result<void> override {
        return duct::Result<void>::Ok();
    }
    auto SetComputeBindGroup(std::uint32_t, duct::rhi::PipelineHandle, duct::rhi::BindGroupHandle)
        -> duct::Result<void> override {
        return duct::Result<void>::Ok();
    }
    auto Dispatch(std::uint32_t x, std::uint32_t y, std::uint32_t z)
        -> duct::Result<void> override {
        recordedDispatches.push_back({x, y, z});
        return duct::Result<void>::Ok();
    }
    struct RecordedBufferCopy {
        duct::rhi::BufferHandle src;
        std::uint64_t srcOffset;
        duct::rhi::BufferHandle dst;
        std::uint64_t dstOffset;
        std::uint64_t size;
    };
    std::vector<RecordedBufferCopy> recordedBufferCopies;
    std::vector<std::array<std::uint32_t, 3>> recordedDispatches;
    auto SetPipeline(duct::rhi::PipelineHandle) -> duct::Result<void> override {
        return duct::Result<void>::Ok();
    }
    auto SetViewport(const duct::rhi::Viewport&) -> duct::Result<void> override {
        if (beginRenderingCount == failRenderingPass && failSetViewport) {
            return duct::Result<void>::Err(duct::ErrorCode::BackendFailure,
                                           "mock SetViewport failed",
                                           duct::ErrorSubsystem::Rendering);
        }
        return duct::Result<void>::Ok();
    }
    auto SetScissor(const duct::rhi::ScissorRect&) -> duct::Result<void> override {
        return duct::Result<void>::Ok();
    }
    auto SetVertexBufferAt(std::uint32_t, duct::rhi::BufferHandle, std::uint64_t)
        -> duct::Result<void> override {
        return duct::Result<void>::Ok();
    }
    auto SetIndexBuffer(duct::rhi::BufferHandle buffer, std::uint64_t offset = 0)
        -> duct::Result<void> override {
        return duct::rhi::ValidateIndexBufferBinding(buffer, offset);
    }
    auto SetBindGroup(std::uint32_t slot, duct::rhi::PipelineHandle,
                      duct::rhi::BindGroupHandle group) -> duct::Result<void> override {
        recordedBindGroups.push_back(group);
        recordedBindGroupSlots.push_back(slot);
        return duct::Result<void>::Ok();
    }
    auto Draw(std::uint32_t vertexCount, std::uint32_t instanceCount = 1, std::uint32_t = 0,
              std::uint32_t = 0) -> duct::Result<void> override {
        if (vertexCount == 0 || instanceCount == 0) {
            return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                           "mock: draw count must be non-zero",
                                           duct::ErrorSubsystem::Rendering);
        }
        return duct::Result<void>::Ok();
    }
    auto DrawIndexed(std::uint32_t indexCount, std::uint32_t instanceCount = 1, std::uint32_t = 0,
                     std::int32_t = 0, std::uint32_t = 0) -> duct::Result<void> override {
        if (beginRenderingCount == failRenderingPass && failDrawIndexed) {
            return duct::Result<void>::Err(duct::ErrorCode::BackendFailure,
                                           "mock DrawIndexed failed",
                                           duct::ErrorSubsystem::Rendering);
        }
        return duct::rhi::ValidateDrawIndexedArgs(indexCount, instanceCount);
    }
    auto PushConstants(duct::rhi::PipelineHandle, duct::rhi::ShaderStageMask, std::uint32_t,
                       std::span<const std::byte> bytes) -> duct::Result<void> override {
        recordedPushConstants.emplace_back(bytes.begin(), bytes.end());
        return duct::Result<void>::Ok();
    }

    std::vector<duct::rhi::ResourceBarrierDesc> recordedBarriers;
    std::vector<duct::rhi::BindGroupHandle> recordedBindGroups;
    std::vector<std::uint32_t> recordedBindGroupSlots;
    std::vector<std::vector<std::byte>> recordedPushConstants;
    struct RecordedTextureCopy {
        duct::rhi::RenderingAttachmentTarget source{};
        duct::rhi::TextureHandle destination{};
        duct::rhi::TextureCopyRegion region{};
    };
    std::vector<RecordedTextureCopy> recordedTextureCopies;

  private:
    bool failNextBegin_ = false;
    bool failNextEnd_ = false;
};

[[nodiscard]] inline auto MockMipExtent(std::uint32_t baseExtent, std::uint32_t mipLevel) noexcept
    -> std::uint32_t {
    return (std::max)(1u, baseExtent >> mipLevel);
}

[[nodiscard]] inline auto MockMipByteSize(const duct::rhi::TextureDesc& desc,
                                          std::uint32_t mipLevel,
                                          duct::rhi::TextureBlockLayout block) noexcept
    -> std::size_t {
    return block.RowBytes(MockMipExtent(desc.width, mipLevel)) *
           block.Rows(MockMipExtent(desc.height, mipLevel)) * MockMipExtent(desc.depth, mipLevel);
}

[[nodiscard]] inline auto MockTextureAllocationBytes(const duct::rhi::TextureDesc& desc)
    -> duct::Result<std::uint64_t> {
    const auto block = duct::rhi::FormatBlockLayout(desc.format);
    if (block.bytesPerBlock == 0) {
        return duct::Result<std::uint64_t>::Err(duct::ErrorCode::InvalidData,
                                                "mock: unsupported texture format",
                                                duct::ErrorSubsystem::Rendering);
    }

    std::uint64_t total = 0;
    for (std::uint32_t mip = 0; mip < desc.mipLevels; ++mip) {
        const std::uint64_t mipBytes =
            static_cast<std::uint64_t>(MockMipByteSize(desc, mip, block));
        if (mipBytes > (std::numeric_limits<std::uint64_t>::max)() /
                           static_cast<std::uint64_t>(desc.arrayLayers)) {
            return duct::Result<std::uint64_t>::Err(duct::ErrorCode::InvalidData,
                                                    "mock: texture allocation size overflow",
                                                    duct::ErrorSubsystem::Rendering);
        }
        const std::uint64_t layerBytes = mipBytes * static_cast<std::uint64_t>(desc.arrayLayers);
        if (total > (std::numeric_limits<std::uint64_t>::max)() - layerBytes) {
            return duct::Result<std::uint64_t>::Err(duct::ErrorCode::InvalidData,
                                                    "mock: texture allocation size overflow",
                                                    duct::ErrorSubsystem::Rendering);
        }
        total += layerBytes;
    }
    return duct::Result<std::uint64_t>::Ok(total);
}

[[nodiscard]] inline auto MockTextureStorageOffset(const duct::rhi::TextureDesc& desc,
                                                   const duct::rhi::BufferTextureCopyRegion& region,
                                                   duct::rhi::TextureBlockLayout block)
    -> duct::Result<std::size_t> {
    if (region.subresource.mipLevel >= desc.mipLevels) {
        return duct::Result<std::size_t>::Err(duct::ErrorCode::InvalidData,
                                              "mock: mipLevel exceeds texture mipLevels",
                                              duct::ErrorSubsystem::Rendering);
    }
    if (region.subresource.arrayLayer >= desc.arrayLayers) {
        return duct::Result<std::size_t>::Err(duct::ErrorCode::InvalidData,
                                              "mock: arrayLayer exceeds texture arrayLayers",
                                              duct::ErrorSubsystem::Rendering);
    }

    const std::uint32_t mipWidth = MockMipExtent(desc.width, region.subresource.mipLevel);
    const std::uint32_t mipHeight = MockMipExtent(desc.height, region.subresource.mipLevel);
    if (region.offsetX >= mipWidth || region.width > mipWidth - region.offsetX) {
        return duct::Result<std::size_t>::Err(duct::ErrorCode::InvalidData,
                                              "mock: copy region width exceeds texture bounds",
                                              duct::ErrorSubsystem::Rendering);
    }
    if (region.offsetY >= mipHeight || region.height > mipHeight - region.offsetY) {
        return duct::Result<std::size_t>::Err(duct::ErrorCode::InvalidData,
                                              "mock: copy region height exceeds texture bounds",
                                              duct::ErrorSubsystem::Rendering);
    }

    const auto mipDepth = MockMipExtent(desc.depth, region.subresource.mipLevel);
    if (region.offsetZ >= mipDepth || region.depth > mipDepth - region.offsetZ) {
        return duct::Result<std::size_t>::Err(duct::ErrorCode::InvalidData,
                                              "mock: copy region depth exceeds texture bounds",
                                              duct::ErrorSubsystem::Rendering);
    }
    if (!block.IsRegionAligned(region.offsetX, region.offsetY, region.width, region.height,
                               mipWidth, mipHeight)) {
        return duct::Result<std::size_t>::Err(duct::ErrorCode::InvalidData,
                                              "mock: copy region is not block aligned",
                                              duct::ErrorSubsystem::Rendering);
    }
    std::size_t offset = 0;
    for (std::uint32_t mip = 0; mip < region.subresource.mipLevel; ++mip) {
        offset += MockMipByteSize(desc, mip, block) * static_cast<std::size_t>(desc.arrayLayers);
    }

    const std::size_t currentMipBytes = MockMipByteSize(desc, region.subresource.mipLevel, block);
    const std::size_t rowStride = block.RowBytes(mipWidth);
    offset += currentMipBytes * static_cast<std::size_t>(region.subresource.arrayLayer);
    offset += static_cast<std::size_t>(region.offsetZ) * block.Rows(mipHeight) * rowStride;
    offset += (region.offsetY / block.blockHeight) * rowStride;
    offset += (region.offsetX / block.blockWidth) * block.bytesPerBlock;
    return duct::Result<std::size_t>::Ok(offset);
}

[[nodiscard]] inline auto
MockBufferTextureRequiredSize(const duct::rhi::BufferTextureCopyRegion& region,
                              duct::rhi::TextureBlockLayout block) -> duct::Result<std::uint64_t> {
    const auto rowTexels = region.bufferRowLength == 0 ? region.width : region.bufferRowLength;
    const auto rowBytes = block.RowBytes(rowTexels);
    const auto rows = block.Rows(region.height);
    const auto lastRowBytes = block.RowBytes(region.width);
    if (rows - 1 > ((std::numeric_limits<std::uint64_t>::max)() - lastRowBytes) / rowBytes) {
        return duct::Result<std::uint64_t>::Err(duct::ErrorCode::InvalidData,
                                                "mock: buffer texture copy byte size overflow",
                                                duct::ErrorSubsystem::Rendering);
    }
    const auto tail = (rows - 1) * rowBytes + lastRowBytes;
    const auto sliceRows =
        block.Rows(region.bufferImageHeight == 0 ? region.height : region.bufferImageHeight);
    const auto max = (std::numeric_limits<std::uint64_t>::max)();
    if (region.depth > 1 &&
        (sliceRows > max / rowBytes || region.depth - 1 > (max - tail) / (sliceRows * rowBytes))) {
        return duct::Result<std::uint64_t>::Err(duct::ErrorCode::InvalidData,
                                                "mock: buffer texture copy depth size overflow",
                                                duct::ErrorSubsystem::Rendering);
    }
    return duct::Result<std::uint64_t>::Ok(
        region.depth == 1 ? tail : (region.depth - 1) * sliceRows * rowBytes + tail);
}

struct MockBindGroupLayout {
    std::vector<duct::rhi::BindGroupLayoutEntry> bindings{};
    bool destroyed = false;
};

struct MockBindGroup {
    duct::rhi::BindGroupLayoutHandle layout{};
    std::vector<duct::rhi::BindGroupWrite> writes{};
    bool freed = false;
};

struct MockBackingBlock {
    duct::rhi::BackingBlockDesc desc{};
    bool released = false;
};

struct MockPresentationTargetRecord {
    duct::rhi::PresentationTargetInfo info{};
    std::uint32_t generation = 1;
    bool live = true;
    std::optional<MockTargetPresentBehavior> submitBehavior{};
};

class MockDevice final : public duct::rhi::Device {
  public:
    // Scripted query readback; unsupported remains the default for existing callers.
    void EnableTimestamps(double periodNs = 1.0, std::uint32_t validBits = 64) {
        featureProfile_.limits.timestampQueries = true;
        featureProfile_.limits.timestampPeriodNs = periodNs;
        featureProfile_.limits.timestampValidBits = validBits;
    }
    std::optional<duct::rhi::TimestampClock> timestampClock;
    std::optional<duct::Error> timestampClockFailure;
    std::optional<duct::Error> timestampReadFailure;
    std::vector<std::uint64_t> timestampTicks;
    std::uint32_t timestampPoolQueryCount = 0;
    std::uint32_t timestampReadCount = 0;
    std::uint32_t timestampDestroyedPools = 0;

    auto ReadTimestampClock() -> duct::Result<duct::rhi::TimestampClock> override {
        if (timestampClockFailure)
            return duct::Result<duct::rhi::TimestampClock>::Err(
                duct::Error{*timestampClockFailure});
        if (timestampClock)
            return duct::Result<duct::rhi::TimestampClock>::Ok(*timestampClock);
        return duct::Result<duct::rhi::TimestampClock>::Err(
            duct::ErrorCode::InvalidData, "mock device has no calibrated GPU clock",
            duct::ErrorSubsystem::Rendering);
    }
    auto CreateTimestampQueryPool(const duct::rhi::TimestampQueryPoolDesc& desc)
        -> duct::Result<duct::rhi::TimestampQueryPoolHandle> override {
        if (featureProfile_.limits.timestampQueries) {
            timestampPoolQueryCount = desc.count;
            return duct::Result<duct::rhi::TimestampQueryPoolHandle>::Ok({0, 1});
        }
        return duct::Result<duct::rhi::TimestampQueryPoolHandle>::Err(
            duct::ErrorCode::InvalidData, "mock device does not support timestamp queries",
            duct::ErrorSubsystem::Rendering);
    }
    void DestroyTimestampQueryPool(duct::rhi::TimestampQueryPoolHandle) noexcept override {
        ++timestampDestroyedPools;
    }
    auto ReadTimestamps(duct::rhi::TimestampQueryPoolHandle, std::uint32_t, std::uint32_t count,
                        std::span<std::uint64_t> output) -> duct::Result<bool> override {
        ++timestampReadCount;
        if (timestampReadFailure)
            return duct::Result<bool>::Err(duct::Error{*timestampReadFailure});
        if (timestampTicks.size() < count)
            return duct::Result<bool>::Ok(false);
        std::copy_n(timestampTicks.begin(), count, output.begin());
        return duct::Result<bool>::Ok(true);
    }
    MockDevice() {
        featureProfile_.limits.maxTexture2DDimension = 16384;
        featureProfile_.limits.maxTexture2DArrayLayers = 2048;
        buffers_.emplace_back();
        textures_.emplace_back();
        accelerationStructures_.emplace_back();
        samplers_.emplace_back();
        layouts_.emplace_back();
        bindGroups_.emplace_back();
        presentationTargets_.push_back(MockPresentationTargetRecord{
            .info =
                duct::rhi::PresentationTargetInfo{
                    .windowId = duct::platform::WindowId{0, 1},
                    .colorFormat = duct::rhi::Format::B8G8R8A8_UNorm,
                    .width = 1280,
                    .height = 720,
                    .actualPresentMode = duct::rhi::PresentMode::Fifo,
                    .pacingRole = duct::rhi::PresentationPacingRole::PrimaryFramePacer,
                },
        });
    }

    [[nodiscard]] auto GetBackend() const noexcept -> duct::rhi::Backend override {
        return featureProfile_.backend;
    }

    [[nodiscard]] auto GetFeatureProfile() const noexcept
        -> const duct::rhi::FeatureProfile& override {
        return featureProfile_;
    }

    [[nodiscard]] auto GetValidationDiagnostics() const noexcept
        -> duct::rhi::ValidationDiagnosticsHandle override {
        return {};
    }

    [[nodiscard]] bool IsDeviceLost() const noexcept override {
        return deviceLostObservers_.HasDeviceLost();
    }

    // Test-only trigger: marks the mock device lost the same way a backend records a native
    // device-lost failure, so shutdown/abandon paths can be exercised without a real device.
    void NotifyDeviceLost() { deviceLostObservers_.NotifyOnce(duct::rhi::DeviceLostInfo{}); }

    [[nodiscard]] auto RegisterDeviceLostObserver(duct::rhi::DeviceLostObserverCallback callback)
        -> duct::Result<duct::rhi::DeviceLostObserverId> override {
        return deviceLostObservers_.Register(std::move(callback));
    }

    void UnregisterDeviceLostObserver(duct::rhi::DeviceLostObserverId id) noexcept override {
        deviceLostObservers_.Unregister(id);
    }

    [[nodiscard]] auto GetPreferredDepthFormat() const noexcept -> duct::rhi::Format override {
        return preferredDepthFormat_;
    }

    [[nodiscard]] auto QueryTextureFormatSupport(duct::rhi::Format format) const noexcept
        -> duct::rhi::TextureFormatSupport override {
        const bool supported = duct::rhi::FormatBlockLayout(format).bytesPerBlock != 0 &&
                               (!duct::rhi::FormatBlockLayout(format).compressed ||
                                featureProfile_.supportsTextureCompression);
        const bool storageWrite =
            format == duct::rhi::Format::R32_SFloat || format == duct::rhi::Format::R8_UNorm ||
            format == duct::rhi::Format::R16G16_SFloat || format == duct::rhi::Format::R32_UInt;
        return {.sampled = supported,
                .linearFilter = supported,
                .cube = supported,
                .storageWrite = storageWrite,
                .storageReadWrite = format == duct::rhi::Format::R32_UInt};
    }
    [[nodiscard]] auto IsDepthFormatSupported(duct::rhi::Format format) const noexcept
        -> bool override {
        if (!duct::rhi::IsDepthFormat(format)) {
            return false;
        }
        for (const auto supported : supportedDepthFormats_) {
            if (supported == format) {
                return true;
            }
        }
        return false;
    }

    // Test configuration: override the negotiated depth-format capability.
    void SetDepthFormatSupport(duct::rhi::Format preferred,
                               std::vector<duct::rhi::Format> supported) {
        preferredDepthFormat_ = preferred;
        supportedDepthFormats_ = std::move(supported);
    }

    void SetDeviceLimits(duct::rhi::DeviceLimits limits) noexcept {
        featureProfile_.limits = limits;
    }

    void SetBackend(duct::rhi::Backend backend) noexcept { featureProfile_.backend = backend; }

    void SetBufferDeviceAddressSupport(bool value) noexcept {
        featureProfile_.supportsBufferDeviceAddress = value;
    }

    void SetInlineRayQuerySupport(bool value) noexcept {
        featureProfile_.supportsInlineRayQuery = value;
    }

    void SetAccelerationStructureSupport(bool value) noexcept {
        featureProfile_.supportsAccelerationStructures = value;
    }

    void SetSparseTiledResourceSupport(bool value) noexcept {
        featureProfile_.supportsSparseTiledResources = value;
    }

    void SetTextureCompressionSupport(bool value) noexcept {
        featureProfile_.supportsTextureCompression = value;
    }

    void SetDefragRelocationSupport(bool value) noexcept {
        featureProfile_.supportsDefragRelocation = value;
    }

    void SetMemoryBudgetSupport(bool value) noexcept {
        featureProfile_.supportsMemoryBudget = value;
    }

    // Test configuration: inject a GPU memory budget sample. Injection declares
    // supportsMemoryBudget in the feature profile so the query maps the sample instead of
    // returning the default unsupported diagnostic.
    void SetMemoryBudgetSnapshot(duct::rhi::GpuMemoryBudgetSnapshot snapshot) {
        featureProfile_.supportsMemoryBudget = true;
        memoryBudgetSnapshot_ = std::move(snapshot);
    }

    void ClearMemoryBudgetSnapshot() noexcept {
        featureProfile_.supportsMemoryBudget = false;
        memoryBudgetSnapshot_.reset();
    }

    [[nodiscard]] auto CreatePresentationTarget(const duct::platform::Window& window,
                                                const duct::rhi::PresentationTargetDesc& desc)
        -> duct::Result<duct::rhi::PresentationTargetHandle> override {
        if (failNextCreatePresentationTarget_) {
            failNextCreatePresentationTarget_ = false;
            return duct::Result<duct::rhi::PresentationTargetHandle>::Err(
                duct::ErrorCode::BackendFailure,
                "mock: injected presentation target create failure",
                duct::ErrorSubsystem::Rendering);
        }
        if (desc.pacingRole == duct::rhi::PresentationPacingRole::PrimaryFramePacer) {
            return duct::Result<duct::rhi::PresentationTargetHandle>::Err(
                duct::ErrorCode::InvalidData,
                "mock: additional presentation target must be a follower",
                duct::ErrorSubsystem::Rendering);
        }
        const auto windowId = window.Id();
        if (!windowId.IsValid()) {
            return duct::Result<duct::rhi::PresentationTargetHandle>::Err(
                duct::ErrorCode::InvalidData, "mock: presentation target requires a valid WindowId",
                duct::ErrorSubsystem::Rendering);
        }
        for (const auto& target : presentationTargets_) {
            if (target.live && target.info.windowId == windowId) {
                return duct::Result<duct::rhi::PresentationTargetHandle>::Err(
                    duct::ErrorCode::AlreadyExists,
                    "mock: WindowId already owns a presentation target",
                    duct::ErrorSubsystem::Rendering);
            }
        }
        const auto index = static_cast<std::uint32_t>(presentationTargets_.size());
        presentationTargets_.push_back(MockPresentationTargetRecord{
            .info =
                duct::rhi::PresentationTargetInfo{
                    .windowId = windowId,
                    .colorFormat = duct::rhi::Format::B8G8R8A8_UNorm,
                    .width = 1280,
                    .height = 720,
                    .actualPresentMode = desc.preferredPresentMode,
                    .pacingRole = desc.pacingRole,
                },
        });
        return duct::Result<duct::rhi::PresentationTargetHandle>::Ok(
            duct::rhi::PresentationTargetHandle{index, 1});
    }

    [[nodiscard]] auto GetPresentationTargetInfo(duct::rhi::PresentationTargetHandle target) const
        -> duct::Result<duct::rhi::PresentationTargetInfo> override {
        const auto* record = ResolvePresentationTarget(target);
        if (record == nullptr) {
            return duct::Result<duct::rhi::PresentationTargetInfo>::Err(
                duct::ErrorCode::InvalidData, "mock: stale presentation target",
                duct::ErrorSubsystem::Rendering);
        }
        return duct::Result<duct::rhi::PresentationTargetInfo>::Ok(record->info);
    }

    [[nodiscard]] auto
    NotifyPresentationTargetExtentChanged(duct::rhi::PresentationTargetHandle target,
                                          std::uint32_t width, std::uint32_t height)
        -> duct::Result<void> override {
        if (failNextPresentationTargetResize_) {
            failNextPresentationTargetResize_ = false;
            return duct::Result<void>::Err(duct::ErrorCode::BackendFailure,
                                           "mock: injected presentation target resize failure",
                                           duct::ErrorSubsystem::Rendering);
        }
        auto* record = ResolvePresentationTarget(target);
        if (record == nullptr) {
            return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                           "mock: stale presentation target",
                                           duct::ErrorSubsystem::Rendering);
        }
        record->info.width = width;
        record->info.height = height;
        return duct::Result<void>::Ok();
    }

    [[nodiscard]] auto
    BeginPresentationBatch(std::span<const duct::rhi::PresentationTargetRequest> requests)
        -> duct::Result<duct::rhi::BeginPresentationBatchOutcome> override {
        if (frameInProgress_) {
            return duct::Result<duct::rhi::BeginPresentationBatchOutcome>::Err(
                duct::ErrorCode::InvalidState, "mock: presentation batch already active",
                duct::ErrorSubsystem::Rendering);
        }
        if (requests.empty()) {
            return duct::Result<duct::rhi::BeginPresentationBatchOutcome>::Err(
                duct::ErrorCode::InvalidData, "mock: presentation batch request is empty",
                duct::ErrorSubsystem::Rendering);
        }
        bool includesPrimary = false;
        for (std::size_t i = 0; i < requests.size(); ++i) {
            if (ResolvePresentationTarget(requests[i].target) == nullptr) {
                return duct::Result<duct::rhi::BeginPresentationBatchOutcome>::Err(
                    duct::ErrorCode::InvalidData, "mock: presentation batch contains stale target",
                    duct::ErrorSubsystem::Rendering);
            }
            includesPrimary = includesPrimary || requests[i].target == PrimaryPresentationTarget();
            for (std::size_t j = 0; j < i; ++j) {
                if (requests[j].target == requests[i].target) {
                    return duct::Result<duct::rhi::BeginPresentationBatchOutcome>::Err(
                        duct::ErrorCode::InvalidData,
                        "mock: presentation batch contains duplicate target",
                        duct::ErrorSubsystem::Rendering);
                }
            }
        }
        if (!includesPrimary) {
            return duct::Result<duct::rhi::BeginPresentationBatchOutcome>::Err(
                duct::ErrorCode::InvalidData,
                "mock: presentation batch must include the primary target",
                duct::ErrorSubsystem::Rendering);
        }
        if (failNextBeginPresentationBatch_) {
            failNextBeginPresentationBatch_ = false;
            return duct::Result<duct::rhi::BeginPresentationBatchOutcome>::Err(
                duct::ErrorCode::BackendFailure, "mock begin presentation batch failed",
                duct::ErrorSubsystem::Rendering);
        }
        if (forcedInactiveOutcome_.has_value()) {
            return duct::Result<duct::rhi::BeginPresentationBatchOutcome>::Ok(
                std::move(*forcedInactiveOutcome_));
        }

        if (primaryExtentOnNextAcquire_) {
            auto& info = presentationTargets_[0].info;
            info.width = (*primaryExtentOnNextAcquire_)[0];
            info.height = (*primaryExtentOnNextAcquire_)[1];
            primaryExtentOnNextAcquire_.reset();
        }

        std::vector<duct::rhi::AcquiredPresentationTarget> acquired;
        std::vector<duct::rhi::UnavailablePresentationTarget> unavailable;
        acquired.reserve(requests.size());
        for (const auto& request : requests) {
            const auto* record = ResolvePresentationTarget(request.target);
            if (record->info.width == 0 || record->info.height == 0) {
                unavailable.push_back(duct::rhi::UnavailablePresentationTarget{
                    .target = request.target,
                    .reason = duct::rhi::PresentationUnavailableReason::ZeroExtent,
                });
            } else {
                acquired.push_back(duct::rhi::AcquiredPresentationTarget{
                    .target = request.target,
                    .info = record->info,
                });
            }
        }
        if (acquired.empty()) {
            return duct::Result<duct::rhi::BeginPresentationBatchOutcome>::Ok(
                duct::rhi::PresentationBatchInactive{
                    .unavailable = std::move(unavailable),
                    .failed = {},
                });
        }

        frameInProgress_ = true;
        ++frameSerial_;
        activeBatchSerial_ = frameSerial_;
        activeAcquiredTargets_.clear();
        activeAcquiredTargets_.reserve(acquired.size());
        for (const auto& target : acquired) {
            activeAcquiredTargets_.push_back(target.target);
        }
        return duct::Result<duct::rhi::BeginPresentationBatchOutcome>::Ok(
            duct::rhi::PresentationBatchActive{
                .batch = CreatePresentationBatchToken(activeBatchSerial_),
                .frame =
                    duct::rhi::FrameResourceContext{
                        .frameSlot = currentFrameSlot_,
                        .framesInFlight = framesInFlight_,
                        .frameSerial = frameSerial_,
                    },
                .acquired = std::move(acquired),
                .unavailable = std::move(unavailable),
                .failed = {},
            });
    }

    [[nodiscard]] auto AbortPresentationBatch(duct::rhi::PresentationBatch&& batch)
        -> duct::Result<void> override {
        auto consumed = ConsumePresentationBatchToken(std::move(batch), activeBatchSerial_);
        if (consumed.IsErr()) {
            return consumed;
        }
        ++abortPresentationBatchCount_;
        frameInProgress_ = false;
        activeBatchSerial_ = 0;
        activeAcquiredTargets_.clear();
        if (presentationAbortHook_) {
            return presentationAbortHook_();
        }
        return duct::Result<void>::Ok();
    }
    void WaitIdle() noexcept override {
        ++waitIdleCount_;
        if (waitIdleReportsDeviceLost_) {
            waitIdleReportsDeviceLost_ = false;
            NotifyDeviceLost();
        }
    }
    [[nodiscard]] auto WaitForFrameCompletion(duct::rhi::FrameResourceContext context)
        -> duct::Result<void> override {
        ++waitForFrameCompletionCount_;
        lastWaitForFrameCompletionContext_ = context;
        if (failNextWaitForFrameCompletion_) {
            failNextWaitForFrameCompletion_ = false;
            return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                           "mock: wait for frame completion failure",
                                           duct::ErrorSubsystem::Rendering);
        }
        return duct::Result<void>::Ok();
    }

    [[nodiscard]] auto GetLastSubmittedGpuProgress() const noexcept
        -> duct::rhi::GpuProgressValue override {
        return lastSubmittedGpuProgress_;
    }

    [[nodiscard]] auto GetCompletedGpuProgress() const noexcept
        -> duct::rhi::GpuProgressValue override {
        return completedGpuProgress_;
    }

    [[nodiscard]] auto IssueCompletedRetirementToken(duct::rhi::GpuQueueClass queue,
                                                     const char* debugName)
        -> duct::Result<duct::rhi::GpuRetirementToken> override {
        if (failNextCompletedToken_) {
            failNextCompletedToken_ = false;
            return duct::Result<duct::rhi::GpuRetirementToken>::Err(
                duct::ErrorCode::BackendFailure, "mock completed token creation failed",
                duct::ErrorSubsystem::Rendering);
        }
        if (frameInProgress_) {
            return duct::Result<duct::rhi::GpuRetirementToken>::Err(
                duct::ErrorCode::InvalidData,
                std::string(debugName != nullptr ? debugName : "mock") +
                    ": cannot issue an already-completed retirement token while a frame is in "
                    "progress",
                duct::ErrorSubsystem::Rendering);
        }
        const auto progress = duct::rhi::GpuProgressValue{++gpuProgressCounter_};
        lastSubmittedGpuProgress_ = progress;
        completedGpuProgress_ = progress;
        return duct::Result<duct::rhi::GpuRetirementToken>::Ok(duct::rhi::GpuRetirementToken{
            .queue = queue,
            .progress = progress,
            .frameSerial = frameSerial_,
        });
    }

    [[nodiscard]] auto IsGpuProgressRetired(duct::rhi::GpuProgressValue value) const noexcept
        -> bool override {
        return value.value <= completedGpuProgress_.value;
    }

    [[nodiscard]] auto CaptureResourceLeakReport() const -> duct::rhi::ResourceLeakReport override {
        duct::rhi::ResourceLeakReport report;
        for (std::uint32_t index = 1; index < buffers_.size(); ++index) {
            const auto& buffer = buffers_[index];
            if (buffer.destroyed || buffer.backingBlock.IsValid()) {
                continue;
            }
            report.committedResources.push_back(duct::rhi::LiveResourceRecord{
                .owner = "RHI",
                .handleKind = "Buffer",
                .debugName = buffer.desc.debugName == nullptr ? std::string{}
                                                              : std::string(buffer.desc.debugName),
                .bytes = buffer.desc.size,
                .handleIndex = index,
                .handleGeneration = 1,
            });
        }
        for (std::uint32_t index = 1; index < textures_.size(); ++index) {
            const auto& texture = textures_[index];
            if (texture.destroyed || texture.backingBlock.IsValid()) {
                continue;
            }
            report.committedResources.push_back(duct::rhi::LiveResourceRecord{
                .owner = "RHI",
                .handleKind = "Texture",
                .debugName = texture.debugName,
                .bytes = static_cast<std::uint64_t>(texture.storage.size()),
                .handleIndex = index,
                .handleGeneration = 1,
            });
        }
        for (std::uint32_t index = 1; index < backingBlocks_.size(); ++index) {
            const auto& backing = backingBlocks_[index];
            if (backing.released) {
                continue;
            }
            report.backingResources.push_back(duct::rhi::LiveResourceRecord{
                .owner = "RHI",
                .handleKind = "BackingBlock",
                .debugName = backing.desc.debugName == nullptr
                                 ? std::string{}
                                 : std::string(backing.desc.debugName),
                .bytes = backing.desc.size,
                .handleIndex = index,
                .handleGeneration = 1,
            });
        }
        return report;
    }

    [[nodiscard]] auto CaptureDescriptorHeapDiagnostics() const
        -> duct::rhi::DescriptorHeapDiagnostics override {
        duct::rhi::DescriptorHeapDiagnostics diagnostics;
        diagnostics.diagnostic =
            "mock RHI device does not emulate fixed descriptor heap diagnostics";
        return diagnostics;
    }

    [[nodiscard]] auto CaptureMemoryBudget() const -> duct::rhi::GpuMemoryBudgetSnapshot override {
        if (!featureProfile_.supportsMemoryBudget || !memoryBudgetSnapshot_.has_value()) {
            return duct::rhi::MakeUnsupportedMemoryBudgetSnapshot(
                "MockDevice", featureProfile_.supportsMemoryBudget
                                  ? "mock RHI device has no injected GPU memory budget snapshot"
                                  : "mock RHI device does not declare GPU memory budget support");
        }
        auto snapshot = *memoryBudgetSnapshot_;
        duct::rhi::FinalizeBudgetSnapshot(snapshot);
        return snapshot;
    }

    [[nodiscard]] auto GetFrameResourceContext() const
        -> duct::Result<duct::rhi::FrameResourceContext> override {
        if (failNextFrameResourceContext_) {
            failNextFrameResourceContext_ = false;
            return duct::Result<duct::rhi::FrameResourceContext>::Err(
                duct::ErrorCode::BackendFailure, "mock frame resource context failed",
                duct::ErrorSubsystem::Rendering);
        }
        if (!frameInProgress_) {
            return duct::Result<duct::rhi::FrameResourceContext>::Err(
                duct::ErrorCode::InvalidData,
                "mock: GetFrameResourceContext called outside of active frame",
                duct::ErrorSubsystem::Rendering);
        }
        return duct::Result<duct::rhi::FrameResourceContext>::Ok(duct::rhi::FrameResourceContext{
            .frameSlot = currentFrameSlot_,
            .framesInFlight = framesInFlight_,
            .frameSerial = frameSerial_,
        });
    }

    [[nodiscard]] auto BeginCommandList() -> duct::Result<duct::rhi::CommandList*> override {
        if (failNextBeginCommandList_) {
            failNextBeginCommandList_ = false;
            return duct::Result<duct::rhi::CommandList*>::Err(duct::ErrorCode::BackendFailure,
                                                              "mock begin command list failed",
                                                              duct::ErrorSubsystem::Rendering);
        }
        if (!frameInProgress_) {
            return duct::Result<duct::rhi::CommandList*>::Err(
                duct::ErrorCode::InvalidData,
                "mock: BeginCommandList called outside of active frame",
                duct::ErrorSubsystem::Rendering);
        }
        return duct::Result<duct::rhi::CommandList*>::Ok(&commandList_);
    }

    [[nodiscard]] auto CreateBuffer(const duct::rhi::BufferDesc& desc)
        -> duct::Result<duct::rhi::BufferHandle> override {
        ++createCount_;
        if (failNextCreateBuffer_) {
            failNextCreateBuffer_ = false;
            return duct::Result<duct::rhi::BufferHandle>::Err(duct::ErrorCode::InvalidData,
                                                              "mock: create buffer failure",
                                                              duct::ErrorSubsystem::Rendering);
        }
        if (failCreateOnCall_ > 0 && createCount_ == failCreateOnCall_) {
            return duct::Result<duct::rhi::BufferHandle>::Err(duct::ErrorCode::InvalidData,
                                                              "mock: create buffer failure on call",
                                                              duct::ErrorSubsystem::Rendering);
        }
        const std::uint32_t index = nextBufferIndex_++;
        if (index >= buffers_.size()) {
            buffers_.resize(index + 1);
        }
        buffers_[index] =
            MockBuffer{.desc = desc,
                       .storage = std::vector<std::byte>(static_cast<std::size_t>(desc.size)),
                       .destroyed = false};
        return duct::Result<duct::rhi::BufferHandle>::Ok(duct::rhi::BufferHandle(index, 1));
    }

    void DestroyBuffer(duct::rhi::BufferHandle handle) noexcept override {
        if (handle.IsValid() && handle.index < buffers_.size()) {
            buffers_[handle.index].destroyed = true;
            ++buffers_[handle.index].destroyCount;
        }
    }

    [[nodiscard]] auto GetPlacedBufferRequirements(const duct::rhi::BufferDesc& desc,
                                                   duct::rhi::GpuMemoryDomain domain) const
        -> duct::Result<duct::rhi::PlacedResourceRequirements> override {
        auto validation = duct::rhi::Validate(desc);
        if (validation.IsErr()) {
            return duct::Result<duct::rhi::PlacedResourceRequirements>::Err(
                std::move(validation).TakeError());
        }
        if (duct::rhi::HasAnyFlag(desc.usage, duct::rhi::BufferUsage::DeviceAddressable) &&
            !featureProfile_.supportsBufferDeviceAddress) {
            return duct::Result<duct::rhi::PlacedResourceRequirements>::Err(
                duct::ErrorCode::InvalidData,
                "mock: DeviceAddressable usage requires bufferDeviceAddress support",
                duct::ErrorSubsystem::Rendering);
        }

        const std::uint64_t alignment =
            (std::max)(std::uint64_t{1}, featureProfile_.limits.placedBufferAlignment);
        const std::uint64_t backingAlignment =
            (std::max)(alignment, featureProfile_.limits.backingBlockAlignment);
        return duct::Result<duct::rhi::PlacedResourceRequirements>::Ok(
            duct::rhi::PlacedResourceRequirements{
                .resourceKind = duct::rhi::PlacedResourceKind::Buffer,
                .requiredAllocationSize = desc.size,
                .requiredAllocationAlignment = alignment,
                .memoryCompatibilityMask = bufferMaskProvider_(desc, domain),
                .backingBlockAlignment = backingAlignment,
                .domain = domain,
                .mappingCoherency = duct::rhi::GpuMappingCoherencyForMemoryDomain(domain),
                .budgetClass = duct::rhi::GpuMemoryBudgetClassForMemoryDomain(domain),
            });
    }

    [[nodiscard]] auto GetPlacedTextureRequirements(const duct::rhi::TextureDesc& desc,
                                                    duct::rhi::GpuMemoryDomain domain) const
        -> duct::Result<duct::rhi::PlacedResourceRequirements> override {
        auto validation = duct::rhi::Validate(desc);
        if (validation.IsErr()) {
            return duct::Result<duct::rhi::PlacedResourceRequirements>::Err(
                std::move(validation).TakeError());
        }
        if (desc.usage == duct::rhi::TextureUsage::None) {
            return duct::Result<duct::rhi::PlacedResourceRequirements>::Err(
                duct::ErrorCode::InvalidData,
                "mock: placed texture requirements require non-empty usage",
                duct::ErrorSubsystem::Rendering);
        }
        auto bytes = MockTextureAllocationBytes(desc);
        if (bytes.IsErr()) {
            return duct::Result<duct::rhi::PlacedResourceRequirements>::Err(
                std::move(bytes).TakeError());
        }

        const std::uint64_t alignment =
            (std::max)(std::uint64_t{1}, featureProfile_.limits.placedTextureAlignment);
        const std::uint64_t backingAlignment =
            (std::max)(alignment, featureProfile_.limits.backingBlockAlignment);
        return duct::Result<duct::rhi::PlacedResourceRequirements>::Ok(
            duct::rhi::PlacedResourceRequirements{
                .resourceKind = duct::rhi::PlacedResourceKind::Texture,
                .requiredAllocationSize = bytes.Unwrap(),
                .requiredAllocationAlignment = alignment,
                .memoryCompatibilityMask = textureMaskProvider_(desc, domain),
                .backingBlockAlignment = backingAlignment,
                .domain = domain,
                .mappingCoherency = duct::rhi::GpuMappingCoherencyForMemoryDomain(domain),
                .budgetClass = duct::rhi::GpuMemoryBudgetClassForMemoryDomain(domain),
            });
    }

    [[nodiscard]] auto MergePlacedRequirements(
        std::span<const duct::rhi::PlacedResourceRequirements> requirements) const
        -> duct::Result<duct::rhi::MergedBackingRequirement> override {
        if (requirements.empty()) {
            return duct::Result<duct::rhi::MergedBackingRequirement>::Err(
                duct::ErrorCode::InvalidData,
                "mock MergePlacedRequirements: requirements must not be empty",
                duct::ErrorSubsystem::Rendering);
        }
        const auto& first = requirements.front();
        auto firstValidation = duct::rhi::Validate(first);
        if (firstValidation.IsErr()) {
            return duct::PropagateError(std::move(firstValidation).TakeError(),
                                        "mock MergePlacedRequirements: member[0] is invalid");
        }
        const auto kind = first.resourceKind;
        const auto domain = first.domain;
        const auto coherency = first.mappingCoherency;
        const auto budgetClass = first.budgetClass;

        std::uint64_t mergedSize = first.requiredAllocationSize;
        std::uint64_t mergedAlignment = first.requiredAllocationAlignment;
        std::uint64_t mergedBackingAlignment = first.backingBlockAlignment;

        // Branch on the configured backend: Vulkan intersects hardware memoryTypeBits (AND),
        // D3D12 requires the synthetic domain/family key to match exactly. This lets a single
        // mock exercise both backend semantics in merge-query tests.
        const bool isVulkan = featureProfile_.backend == duct::rhi::Backend::Vulkan;
        std::uint32_t mergedMask = first.memoryCompatibilityMask;

        for (std::size_t i = 1; i < requirements.size(); ++i) {
            const auto& member = requirements[i];
            auto memberValidation = duct::rhi::Validate(member);
            if (memberValidation.IsErr()) {
                return duct::PropagateError(std::move(memberValidation).TakeError(),
                                            "mock MergePlacedRequirements: member[" +
                                                std::to_string(i) + "] is invalid");
            }
            if (member.resourceKind != kind) {
                return duct::Result<duct::rhi::MergedBackingRequirement>::Ok(
                    duct::rhi::MergedBackingRequirement{
                        .compatible = false,
                        .rejectionReason = "mock MergePlacedRequirements: mixed resource kinds "
                                           "cannot share a backing block",
                    });
            }
            if (member.domain != domain || member.mappingCoherency != coherency ||
                member.budgetClass != budgetClass) {
                return duct::Result<duct::rhi::MergedBackingRequirement>::Ok(
                    duct::rhi::MergedBackingRequirement{
                        .compatible = false,
                        .rejectionReason = "mock MergePlacedRequirements: domain/coherency/budget "
                                           "class mismatch",
                    });
            }
            if (isVulkan) {
                mergedMask &= member.memoryCompatibilityMask;
            } else {
                if (member.memoryCompatibilityMask != mergedMask) {
                    return duct::Result<duct::rhi::MergedBackingRequirement>::Ok(
                        duct::rhi::MergedBackingRequirement{
                            .compatible = false,
                            .rejectionReason = "mock MergePlacedRequirements: D3D12 domain/family "
                                               "key mismatch",
                        });
                }
            }
            mergedSize = (std::max)(mergedSize, member.requiredAllocationSize);
            mergedAlignment = (std::max)(mergedAlignment, member.requiredAllocationAlignment);
            mergedBackingAlignment =
                (std::max)(mergedBackingAlignment, member.backingBlockAlignment);
        }

        if (isVulkan && mergedMask == 0) {
            return duct::Result<duct::rhi::MergedBackingRequirement>::Ok(
                duct::rhi::MergedBackingRequirement{
                    .compatible = false,
                    .rejectionReason = "mock MergePlacedRequirements: Vulkan memoryTypeBits "
                                       "intersection is empty",
                });
        }

        duct::rhi::MergedBackingRequirement merged{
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
        auto mergedValidation = duct::rhi::Validate(merged);
        if (mergedValidation.IsErr()) {
            return duct::Result<duct::rhi::MergedBackingRequirement>::Err(
                std::move(mergedValidation).TakeError());
        }
        return duct::Result<duct::rhi::MergedBackingRequirement>::Ok(merged);
    }

    [[nodiscard]] auto AllocateBackingBlock(const duct::rhi::BackingBlockDesc& desc)
        -> duct::Result<duct::rhi::BackingBlockHandle> override {
        ++allocateBackingBlockCount_;
        if (failNextAllocateBackingBlock_) {
            failNextAllocateBackingBlock_ = false;
            return duct::Result<duct::rhi::BackingBlockHandle>::Err(
                duct::ErrorCode::InvalidData, "mock: allocate backing block failure",
                duct::ErrorSubsystem::Rendering);
        }
        if (failAllocateBackingBlockOnCall_ > 0 &&
            allocateBackingBlockCount_ == failAllocateBackingBlockOnCall_) {
            return duct::Result<duct::rhi::BackingBlockHandle>::Err(
                duct::ErrorCode::InvalidData, "mock: allocate backing block failure on call",
                duct::ErrorSubsystem::Rendering);
        }
        auto validation = duct::rhi::Validate(desc);
        if (validation.IsErr()) {
            return duct::Result<duct::rhi::BackingBlockHandle>::Err(
                std::move(validation).TakeError());
        }

        const std::uint32_t index = nextBackingBlockIndex_++;
        if (index >= backingBlocks_.size()) {
            backingBlocks_.resize(index + 1);
        }
        backingBlocks_[index] = MockBackingBlock{.desc = desc, .released = false};
        return duct::Result<duct::rhi::BackingBlockHandle>::Ok(
            duct::rhi::BackingBlockHandle(index, 1));
    }

    void ReleaseBackingBlock(duct::rhi::BackingBlockHandle handle) noexcept override {
        if (handle.IsValid() && handle.index < backingBlocks_.size()) {
            backingBlocks_[handle.index].released = true;
        }
    }

    [[nodiscard]] auto CreatePlacedBuffer(const duct::rhi::PlacedBufferDesc& desc)
        -> duct::Result<duct::rhi::BufferHandle> override {
        ++createPlacedBufferCount_;
        placedBufferDescs_.push_back(desc);
        lastPlacedBufferDesc_ = desc;
        if (failNextCreatePlacedBuffer_) {
            failNextCreatePlacedBuffer_ = false;
            return duct::Result<duct::rhi::BufferHandle>::Err(duct::ErrorCode::InvalidData,
                                                              "mock: create placed buffer failure",
                                                              duct::ErrorSubsystem::Rendering);
        }
        if (failCreatePlacedBufferOnCall_ > 0 &&
            createPlacedBufferCount_ == failCreatePlacedBufferOnCall_) {
            return duct::Result<duct::rhi::BufferHandle>::Err(
                duct::ErrorCode::InvalidData, "mock: create placed buffer failure on call",
                duct::ErrorSubsystem::Rendering);
        }
        if (!desc.backingBlock.IsValid() || desc.backingBlock.index >= backingBlocks_.size() ||
            backingBlocks_[desc.backingBlock.index].released) {
            return duct::Result<duct::rhi::BufferHandle>::Err(duct::ErrorCode::InvalidData,
                                                              "mock: invalid backing block",
                                                              duct::ErrorSubsystem::Rendering);
        }

        auto validation = duct::rhi::Validate(desc, backingBlocks_[desc.backingBlock.index].desc);
        if (validation.IsErr()) {
            return duct::Result<duct::rhi::BufferHandle>::Err(std::move(validation).TakeError());
        }
        auto requirements = GetPlacedBufferRequirements(
            desc.buffer, backingBlocks_[desc.backingBlock.index].desc.domain);
        if (requirements.IsErr()) {
            return duct::Result<duct::rhi::BufferHandle>::Err(std::move(requirements).TakeError());
        }
        auto requirementValidation = duct::rhi::ValidatePlacedAllocationRequirements(
            desc.requiredAllocationSize, desc.requiredAllocationAlignment, desc.memoryTypeBits,
            requirements.Unwrap(), duct::rhi::PlacedResourceKind::Buffer,
            "mock CreatePlacedBuffer");
        if (requirementValidation.IsErr()) {
            return duct::Result<duct::rhi::BufferHandle>::Err(
                std::move(requirementValidation).TakeError());
        }

        auto bufferResult = CreateBuffer(desc.buffer);
        if (bufferResult.IsErr()) {
            return bufferResult;
        }
        const auto handle = bufferResult.Unwrap();
        buffers_[handle.index].backingBlock = desc.backingBlock;
        buffers_[handle.index].backingOffset = desc.offset;
        return duct::Result<duct::rhi::BufferHandle>::Ok(handle);
    }

    [[nodiscard]] auto CreatePlacedTexture(const duct::rhi::PlacedTextureDesc& desc)
        -> duct::Result<duct::rhi::TextureHandle> override {
        ++createPlacedTextureCount_;
        placedTextureDescs_.push_back(desc);
        lastPlacedTextureDesc_ = desc;
        if (failNextCreatePlacedTexture_) {
            failNextCreatePlacedTexture_ = false;
            return duct::Result<duct::rhi::TextureHandle>::Err(
                duct::ErrorCode::InvalidData, "mock: create placed texture failure",
                duct::ErrorSubsystem::Rendering);
        }
        if (failCreatePlacedTextureOnCall_ > 0 &&
            createPlacedTextureCount_ == failCreatePlacedTextureOnCall_) {
            return duct::Result<duct::rhi::TextureHandle>::Err(
                duct::ErrorCode::InvalidData, "mock: create placed texture failure on call",
                duct::ErrorSubsystem::Rendering);
        }
        if (!desc.backingBlock.IsValid() || desc.backingBlock.index >= backingBlocks_.size() ||
            backingBlocks_[desc.backingBlock.index].released) {
            return duct::Result<duct::rhi::TextureHandle>::Err(duct::ErrorCode::InvalidData,
                                                               "mock: invalid backing block",
                                                               duct::ErrorSubsystem::Rendering);
        }

        auto validation = duct::rhi::Validate(desc, backingBlocks_[desc.backingBlock.index].desc);
        if (validation.IsErr()) {
            return duct::Result<duct::rhi::TextureHandle>::Err(std::move(validation).TakeError());
        }
        auto requirements = GetPlacedTextureRequirements(
            desc.texture, backingBlocks_[desc.backingBlock.index].desc.domain);
        if (requirements.IsErr()) {
            return duct::Result<duct::rhi::TextureHandle>::Err(std::move(requirements).TakeError());
        }
        auto requirementValidation = duct::rhi::ValidatePlacedAllocationRequirements(
            desc.requiredAllocationSize, desc.requiredAllocationAlignment, desc.memoryTypeBits,
            requirements.Unwrap(), duct::rhi::PlacedResourceKind::Texture,
            "mock CreatePlacedTexture");
        if (requirementValidation.IsErr()) {
            return duct::Result<duct::rhi::TextureHandle>::Err(
                std::move(requirementValidation).TakeError());
        }

        auto textureResult = CreateTexture(desc.texture);
        if (textureResult.IsErr()) {
            return textureResult;
        }
        const auto handle = textureResult.Unwrap();
        textures_[handle.index].backingBlock = desc.backingBlock;
        textures_[handle.index].backingOffset = desc.offset;
        return duct::Result<duct::rhi::TextureHandle>::Ok(handle);
    }

    [[nodiscard]] auto GetBufferInfo(duct::rhi::BufferHandle handle) const
        -> duct::Result<duct::rhi::BufferInfo> override {
        if (!handle.IsValid() || handle.index >= buffers_.size() ||
            buffers_[handle.index].destroyed) {
            return duct::Result<duct::rhi::BufferInfo>::Err(duct::ErrorCode::InvalidData,
                                                            "mock: invalid or destroyed buffer",
                                                            duct::ErrorSubsystem::Rendering);
        }
        const auto& buffer = buffers_[handle.index];
        return duct::Result<duct::rhi::BufferInfo>::Ok(
            duct::rhi::BufferInfo{buffer.desc.size, buffer.desc.usage, buffer.desc.memoryUsage});
    }

    [[nodiscard]] auto WriteBuffer(duct::rhi::BufferHandle handle, std::uint64_t offset,
                                   std::span<const std::byte> data) -> duct::Result<void> override {
        ++writeCount_;
        if (failNextWriteBuffer_) {
            failNextWriteBuffer_ = false;
            return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                           "mock: write buffer failure",
                                           duct::ErrorSubsystem::Rendering);
        }
        if (failWriteOnCall_ > 0 && writeCount_ == failWriteOnCall_) {
            return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                           "mock: write buffer failure on call",
                                           duct::ErrorSubsystem::Rendering);
        }
        if (!handle.IsValid() || handle.index >= buffers_.size() ||
            buffers_[handle.index].destroyed) {
            return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                           "mock: invalid or destroyed buffer",
                                           duct::ErrorSubsystem::Rendering);
        }
        auto& storage = buffers_[handle.index].storage;
        if (offset + data.size() > storage.size()) {
            return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                           "mock: write exceeds buffer size",
                                           duct::ErrorSubsystem::Rendering);
        }
        std::memcpy(storage.data() + offset, data.data(), data.size());
        return duct::Result<void>::Ok();
    }

    [[nodiscard]] auto CopyBuffer(duct::rhi::BufferHandle src, duct::rhi::BufferHandle dst,
                                  std::uint64_t srcOffset, std::uint64_t dstOffset,
                                  std::uint64_t size) -> duct::Result<void> override {
        ++copyCount_;
        if (failNextCopyBuffer_) {
            failNextCopyBuffer_ = false;
            return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                           "mock: copy buffer failure",
                                           duct::ErrorSubsystem::Rendering);
        }
        if (failCopyOnCall_ > 0 && copyCount_ == failCopyOnCall_) {
            return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                           "mock: copy buffer failure on call",
                                           duct::ErrorSubsystem::Rendering);
        }
        if (!src.IsValid() || src.index >= buffers_.size() || buffers_[src.index].destroyed) {
            return duct::Result<void>::Err(duct::ErrorCode::InvalidData, "mock: invalid src",
                                           duct::ErrorSubsystem::Rendering);
        }
        if (!dst.IsValid() || dst.index >= buffers_.size() || buffers_[dst.index].destroyed) {
            return duct::Result<void>::Err(duct::ErrorCode::InvalidData, "mock: invalid dst",
                                           duct::ErrorSubsystem::Rendering);
        }
        const auto& srcStorage = buffers_[src.index].storage;
        auto& dstStorage = buffers_[dst.index].storage;
        if (srcOffset + size > srcStorage.size() || dstOffset + size > dstStorage.size()) {
            return duct::Result<void>::Err(duct::ErrorCode::InvalidData, "mock: copy bounds",
                                           duct::ErrorSubsystem::Rendering);
        }
        std::memcpy(dstStorage.data() + dstOffset, srcStorage.data() + srcOffset, size);
        return duct::Result<void>::Ok();
    }

    [[nodiscard]] auto CopyBufferToTexture(duct::rhi::BufferHandle src,
                                           duct::rhi::TextureHandle dst,
                                           const duct::rhi::BufferTextureCopyRegion& region)
        -> duct::Result<void> override {
        ++copyToTextureCount_;
        if (failNextCopyBufferToTexture_) {
            failNextCopyBufferToTexture_ = false;
            return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                           "mock: copy buffer to texture failure",
                                           duct::ErrorSubsystem::Rendering);
        }
        auto regionValidation = duct::rhi::Validate(region);
        if (regionValidation.IsErr()) {
            return regionValidation;
        }
        if (!src.IsValid() || src.index >= buffers_.size() || buffers_[src.index].destroyed ||
            !dst.IsValid() || dst.index >= textures_.size() || textures_[dst.index].destroyed) {
            return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                           "mock: invalid copy buffer to texture handles",
                                           duct::ErrorSubsystem::Rendering);
        }
        const auto& srcBuffer = buffers_[src.index];
        if (!duct::rhi::HasAnyFlag(srcBuffer.desc.usage, duct::rhi::BufferUsage::TransferSrc)) {
            return duct::Result<void>::Err(
                duct::ErrorCode::InvalidData,
                "mock: CopyBufferToTexture src buffer must have TransferSrc usage",
                duct::ErrorSubsystem::Rendering);
        }
        auto& texture = textures_[dst.index];
        if (!duct::rhi::HasAnyFlag(texture.desc.usage, duct::rhi::TextureUsage::TransferDst)) {
            return duct::Result<void>::Err(
                duct::ErrorCode::InvalidData,
                "mock: CopyBufferToTexture dst texture must have TransferDst usage",
                duct::ErrorSubsystem::Rendering);
        }
        const auto block = duct::rhi::FormatBlockLayout(texture.desc.format);
        if (block.bytesPerBlock == 0) {
            return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                           "mock: unsupported texture format",
                                           duct::ErrorSubsystem::Rendering);
        }
        auto requiredSizeResult = MockBufferTextureRequiredSize(region, block);
        if (requiredSizeResult.IsErr()) {
            return duct::Result<void>::Err(std::move(requiredSizeResult).TakeError());
        }
        const std::uint64_t requiredSize = requiredSizeResult.Unwrap();
        const auto& srcStorage = srcBuffer.storage;
        if (region.bufferOffset > srcStorage.size() ||
            requiredSize > srcStorage.size() - static_cast<std::size_t>(region.bufferOffset)) {
            return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                           "mock: copy buffer to texture bounds",
                                           duct::ErrorSubsystem::Rendering);
        }
        auto dstOffsetResult = MockTextureStorageOffset(texture.desc, region, block);
        if (dstOffsetResult.IsErr()) {
            return duct::Result<void>::Err(std::move(dstOffsetResult).TakeError());
        }
        const auto dstOffset = dstOffsetResult.Unwrap();
        const auto dstRowStride =
            block.RowBytes(MockMipExtent(texture.desc.width, region.subresource.mipLevel));
        const auto rowCopyBytes = block.RowBytes(region.width);
        const auto rows = block.Rows(region.height);
        const auto dstSlice = dstRowStride * block.Rows(MockMipExtent(texture.desc.height,
                                                                      region.subresource.mipLevel));
        const auto dstEnd =
            dstOffset + (region.depth - 1) * dstSlice + (rows - 1) * dstRowStride + rowCopyBytes;
        if (texture.storage.size() < dstEnd)
            texture.storage.resize(dstEnd);
        const auto srcRowStride =
            block.RowBytes(region.bufferRowLength == 0 ? region.width : region.bufferRowLength);
        const auto srcSlice =
            srcRowStride *
            block.Rows(region.bufferImageHeight == 0 ? region.height : region.bufferImageHeight);
        for (std::uint32_t z = 0; z < region.depth; ++z) {
            for (std::uint64_t row = 0; row < rows; ++row) {
                std::memcpy(texture.storage.data() + dstOffset + z * dstSlice + row * dstRowStride,
                            srcStorage.data() + region.bufferOffset + z * srcSlice +
                                row * srcRowStride,
                            rowCopyBytes);
            }
        }
        return duct::Result<void>::Ok();
    }

    [[nodiscard]] auto
    ExecuteBlockingCopyBatch(std::span<const duct::rhi::BlockingCopyCommand> commands)
        -> duct::Result<duct::rhi::BlockingCopyBatchCompletion> override {
        if (commands.empty()) {
            return duct::Result<duct::rhi::BlockingCopyBatchCompletion>::Ok({});
        }

        ++copyBatchSubmissionCount_;
        if (copyBatchSubmissionCount_ == failingCopyBatch_) {
            failingCopyBatch_ = 0;
            return duct::Result<duct::rhi::BlockingCopyBatchCompletion>::Err(
                duct::ErrorCode::BackendFailure, "mock: blocking copy batch submission failure",
                duct::ErrorSubsystem::Rendering);
        }

        // Mock copy helpers mutate CPU storage directly. Snapshot only resource storage so the
        // public batch keeps the same validation-failure atomicity as native backends.
        const auto bufferSnapshot = buffers_;
        const auto textureSnapshot = textures_;
        for (const auto& command : commands) {
            auto copy = std::visit(
                [this](const auto& typed) -> duct::Result<void> {
                    using T = std::decay_t<decltype(typed)>;
                    if constexpr (std::is_same_v<T, duct::rhi::BlockingBufferCopy>) {
                        return CopyBuffer(typed.src, typed.dst, typed.srcOffset, typed.dstOffset,
                                          typed.size);
                    } else {
                        return CopyBufferToTexture(typed.src, typed.dst, typed.region);
                    }
                },
                command);
            if (copy.IsErr()) {
                buffers_ = bufferSnapshot;
                textures_ = textureSnapshot;
                return duct::Result<duct::rhi::BlockingCopyBatchCompletion>::Err(
                    std::move(copy).TakeError().WithContext("mock blocking copy batch preflight"));
            }
        }
        return duct::Result<duct::rhi::BlockingCopyBatchCompletion>::Ok(
            {.copyOperationCount = static_cast<std::uint64_t>(commands.size())});
    }

    [[nodiscard]] auto ReadBuffer(duct::rhi::BufferHandle handle, std::uint64_t offset,
                                  std::span<std::byte> dst) -> duct::Result<void> override {
        ++readCount_;
        if (failNextReadBuffer_) {
            failNextReadBuffer_ = false;
            return duct::Result<void>::Err(duct::ErrorCode::BackendFailure,
                                           "mock: read buffer failure",
                                           duct::ErrorSubsystem::Rendering);
        }
        if (deviceLostObservers_.HasDeviceLost()) {
            return duct::Result<void>::Err(duct::ErrorCode::DeviceLost,
                                           "mock: ReadBuffer device lost",
                                           duct::ErrorSubsystem::Rendering);
        }
        if (!handle.IsValid() || handle.index >= buffers_.size() ||
            buffers_[handle.index].destroyed) {
            return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                           "mock: invalid or destroyed buffer",
                                           duct::ErrorSubsystem::Rendering);
        }
        const auto& buffer = buffers_[handle.index];
        if (buffer.desc.memoryUsage != duct::rhi::MemoryUsage::GpuToCpu) {
            return duct::Result<void>::Err(
                duct::ErrorCode::InvalidData,
                "mock: ReadBuffer requires a MemoryUsage::GpuToCpu buffer",
                duct::ErrorSubsystem::Rendering);
        }
        if (dst.empty()) {
            return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                           "mock: ReadBuffer dst span must not be empty",
                                           duct::ErrorSubsystem::Rendering);
        }
        const auto& storage = buffer.storage;
        if (offset > storage.size() || dst.size() > storage.size() - offset) {
            return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                           "mock: read exceeds buffer size",
                                           duct::ErrorSubsystem::Rendering);
        }
        std::memcpy(dst.data(), storage.data() + static_cast<std::size_t>(offset), dst.size());
        return duct::Result<void>::Ok();
    }

    [[nodiscard]] auto ReadCompletedBuffer(duct::rhi::BufferHandle handle, std::uint64_t offset,
                                           std::span<std::byte> dst,
                                           const duct::rhi::GpuRetirementToken& token)
        -> duct::Result<void> override {
        if (!token.IsValid() || !IsGpuProgressRetired(token.progress))
            return duct::Result<void>::Err(duct::ErrorCode::InvalidState,
                                           "mock: readback submission is not retired",
                                           duct::ErrorSubsystem::Rendering);
        return ReadBuffer(handle, offset, dst);
    }

    [[nodiscard]] auto CopyTextureToBuffer(duct::rhi::TextureHandle src,
                                           duct::rhi::BufferHandle dst,
                                           const duct::rhi::BufferTextureCopyRegion& region)
        -> duct::Result<void> override {
        ++copyTextureToBufferCount_;
        if (failNextCopyTextureToBuffer_) {
            failNextCopyTextureToBuffer_ = false;
            return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                           "mock: copy texture to buffer failure",
                                           duct::ErrorSubsystem::Rendering);
        }
        if (deviceLostObservers_.HasDeviceLost()) {
            return duct::Result<void>::Err(duct::ErrorCode::DeviceLost,
                                           "mock: CopyTextureToBuffer device lost",
                                           duct::ErrorSubsystem::Rendering);
        }
        auto regionValidation = duct::rhi::Validate(region);
        if (regionValidation.IsErr()) {
            return regionValidation;
        }
        if (region.bufferRowLength != 0 && region.bufferRowLength != region.width) {
            return duct::Result<void>::Err(
                duct::ErrorCode::InvalidData,
                "mock: CopyTextureToBuffer v0 tightly-packed only; bufferRowLength must be 0 "
                "or equal width",
                duct::ErrorSubsystem::Rendering);
        }
        if (region.bufferImageHeight != 0 && region.bufferImageHeight != region.height) {
            return duct::Result<void>::Err(
                duct::ErrorCode::InvalidData,
                "mock: CopyTextureToBuffer v0 tightly-packed only; bufferImageHeight must be 0 "
                "or equal height",
                duct::ErrorSubsystem::Rendering);
        }
        if (!src.IsValid() || src.index >= textures_.size() || textures_[src.index].destroyed) {
            return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                           "mock: invalid or destroyed src texture",
                                           duct::ErrorSubsystem::Rendering);
        }
        if (!dst.IsValid() || dst.index >= buffers_.size() || buffers_[dst.index].destroyed) {
            return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                           "mock: invalid or destroyed dst buffer",
                                           duct::ErrorSubsystem::Rendering);
        }
        const auto& texture = textures_[src.index];
        if (!duct::rhi::HasAnyFlag(texture.desc.usage, duct::rhi::TextureUsage::TransferSrc)) {
            return duct::Result<void>::Err(
                duct::ErrorCode::InvalidData,
                "mock: CopyTextureToBuffer src texture must have TransferSrc usage",
                duct::ErrorSubsystem::Rendering);
        }
        auto& buffer = buffers_[dst.index];
        if (!duct::rhi::HasAnyFlag(buffer.desc.usage, duct::rhi::BufferUsage::TransferDst)) {
            return duct::Result<void>::Err(
                duct::ErrorCode::InvalidData,
                "mock: CopyTextureToBuffer dst buffer must have TransferDst usage",
                duct::ErrorSubsystem::Rendering);
        }
        const auto block = duct::rhi::FormatBlockLayout(texture.desc.format);
        if (block.bytesPerBlock == 0) {
            return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                           "mock: unsupported texture format",
                                           duct::ErrorSubsystem::Rendering);
        }
        // Tightly packed destination rows count storage blocks, including tail mips.
        const auto rowCopyBytes = block.RowBytes(region.width);
        const auto copySize = rowCopyBytes * block.Rows(region.height);
        auto srcOffsetResult = MockTextureStorageOffset(texture.desc, region, block);
        if (srcOffsetResult.IsErr()) {
            return duct::Result<void>::Err(std::move(srcOffsetResult).TakeError());
        }
        const auto srcOffset = srcOffsetResult.Unwrap();
        const auto srcRowStride =
            block.RowBytes(MockMipExtent(texture.desc.width, region.subresource.mipLevel));
        const auto requiredSourceBytes =
            (block.Rows(region.height) - 1U) * srcRowStride + rowCopyBytes;
        if (srcOffset > texture.storage.size() ||
            requiredSourceBytes > texture.storage.size() - srcOffset) {
            return duct::Result<void>::Err(
                duct::ErrorCode::InvalidData,
                "mock: src texture has no uploaded data covering the copy region",
                duct::ErrorSubsystem::Rendering);
        }
        if (region.bufferOffset > buffer.storage.size() ||
            copySize > buffer.storage.size() - static_cast<std::size_t>(region.bufferOffset)) {
            return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                           "mock: copy texture to buffer bounds",
                                           duct::ErrorSubsystem::Rendering);
        }
        const auto dstRowStride = rowCopyBytes;
        for (std::uint32_t row = 0; row < block.Rows(region.height); ++row) {
            std::memcpy(buffer.storage.data() + static_cast<std::size_t>(region.bufferOffset) +
                            row * dstRowStride,
                        texture.storage.data() + srcOffset + row * srcRowStride, dstRowStride);
        }
        return duct::Result<void>::Ok();
    }

    [[nodiscard]] auto CreateTexture(const duct::rhi::TextureDesc& desc)
        -> duct::Result<duct::rhi::TextureHandle> override {
        ++textureCreateCount_;
        if (failNextCreateTexture_) {
            failNextCreateTexture_ = false;
            return duct::Result<duct::rhi::TextureHandle>::Err(duct::ErrorCode::InvalidData, "mock",
                                                               duct::ErrorSubsystem::Rendering);
        }
        if (desc.width == 0 || desc.height == 0 || desc.depth == 0) {
            return duct::Result<duct::rhi::TextureHandle>::Err(
                duct::ErrorCode::InvalidData, "mock: texture dimensions must be non-zero",
                duct::ErrorSubsystem::Rendering);
        }
        const std::uint32_t index = nextTextureIndex_++;
        if (index >= textures_.size()) {
            textures_.resize(index + 1);
        }
        duct::rhi::TextureDesc storedDesc = desc;
        storedDesc.debugName = nullptr;
        MockTexture texture;
        texture.desc = storedDesc;
        texture.debugName = desc.debugName ? desc.debugName : "";
        textures_[index] = std::move(texture);
        return duct::Result<duct::rhi::TextureHandle>::Ok(duct::rhi::TextureHandle(index, 1));
    }

    void DestroyTexture(duct::rhi::TextureHandle handle) noexcept override {
        if (handle.IsValid() && handle.index < textures_.size()) {
            textures_[handle.index].destroyed = true;
            ++textures_[handle.index].destroyCount;
        }
    }

    [[nodiscard]] auto GetTextureInfo(duct::rhi::TextureHandle handle) const
        -> duct::Result<duct::rhi::TextureInfo> override {
        if (!handle.IsValid() || handle.index >= textures_.size() ||
            textures_[handle.index].destroyed) {
            return duct::Result<duct::rhi::TextureInfo>::Err(duct::ErrorCode::InvalidData,
                                                             "mock: invalid or destroyed texture",
                                                             duct::ErrorSubsystem::Rendering);
        }
        const auto& desc = textures_[handle.index].desc;
        return duct::Result<duct::rhi::TextureInfo>::Ok(duct::rhi::TextureInfo{
            desc.width,
            desc.height,
            desc.depth,
            desc.mipLevels,
            desc.arrayLayers,
            desc.format,
            desc.dimension,
            desc.usage,
            desc.samples,
        });
    }

    [[nodiscard]] auto CreateSampler(const duct::rhi::SamplerDesc& desc)
        -> duct::Result<duct::rhi::SamplerHandle> override {
        ++samplerCreateCount_;
        if (failNextCreateSampler_) {
            failNextCreateSampler_ = false;
            return duct::Result<duct::rhi::SamplerHandle>::Err(duct::ErrorCode::InvalidData, "mock",
                                                               duct::ErrorSubsystem::Rendering);
        }
        const std::uint32_t index = nextSamplerIndex_++;
        if (index >= samplers_.size()) {
            samplers_.resize(index + 1);
        }
        samplers_[index] = MockSampler{desc, false};
        return duct::Result<duct::rhi::SamplerHandle>::Ok(duct::rhi::SamplerHandle(index, 1));
    }

    void DestroySampler(duct::rhi::SamplerHandle handle) noexcept override {
        if (handle.IsValid() && handle.index < samplers_.size()) {
            samplers_[handle.index].destroyed = true;
        }
    }

    [[nodiscard]] auto CreateBindGroupLayout(const duct::rhi::BindGroupLayoutDesc& desc)
        -> duct::Result<duct::rhi::BindGroupLayoutHandle> override {
        auto validation = duct::rhi::Validate(desc);
        if (validation.IsErr()) {
            return duct::Result<duct::rhi::BindGroupLayoutHandle>::Err(
                std::move(validation).TakeError());
        }
        const std::uint32_t index = nextLayoutIndex_++;
        if (index >= layouts_.size()) {
            layouts_.resize(index + 1);
        }
        layouts_[index] = MockBindGroupLayout{std::vector<duct::rhi::BindGroupLayoutEntry>(
                                                  desc.bindings.begin(), desc.bindings.end()),
                                              false};
        return duct::Result<duct::rhi::BindGroupLayoutHandle>::Ok(
            duct::rhi::BindGroupLayoutHandle(index, 1));
    }

    void DestroyBindGroupLayout(duct::rhi::BindGroupLayoutHandle handle) noexcept override {
        if (handle.IsValid() && handle.index < layouts_.size()) {
            layouts_[handle.index].destroyed = true;
        }
    }

    [[nodiscard]] auto AllocateBindGroup(duct::rhi::BindGroupLayoutHandle layout)
        -> duct::Result<duct::rhi::BindGroupHandle> override {
        if (!layout.IsValid() || layout.index >= layouts_.size() ||
            layouts_[layout.index].destroyed) {
            return duct::Result<duct::rhi::BindGroupHandle>::Err(duct::ErrorCode::InvalidData,
                                                                 "mock: invalid bind group layout",
                                                                 duct::ErrorSubsystem::Rendering);
        }
        ++allocateBindGroupCount_;
        const std::uint32_t index = nextBindGroupIndex_++;
        if (index >= bindGroups_.size()) {
            bindGroups_.resize(index + 1);
        }
        bindGroups_[index] = MockBindGroup{layout, {}, false};
        return duct::Result<duct::rhi::BindGroupHandle>::Ok(duct::rhi::BindGroupHandle(index, 1));
    }

    void FreeBindGroup(duct::rhi::BindGroupHandle set) noexcept override {
        if (set.IsValid() && set.index < bindGroups_.size()) {
            bindGroups_[set.index].freed = true;
        }
    }

    [[nodiscard]] auto UpdateBindGroup(std::span<const duct::rhi::BindGroupWrite> writes)
        -> duct::Result<void> override {
        ++updateBindGroupCount_;
        if (updateBindGroupCallback_) {
            updateBindGroupCallback_();
        }
        if (writes.empty()) {
            return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                           "mock: bind group writes must not be empty",
                                           duct::ErrorSubsystem::Rendering);
        }
        for (const auto& write : writes) {
            if (!write.bindGroup.IsValid() || write.bindGroup.index >= bindGroups_.size() ||
                bindGroups_[write.bindGroup.index].freed) {
                return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                               "mock: invalid bind group",
                                               duct::ErrorSubsystem::Rendering);
            }
            const auto& bindGroup = bindGroups_[write.bindGroup.index];
            if (!bindGroup.layout.IsValid() || bindGroup.layout.index >= layouts_.size() ||
                layouts_[bindGroup.layout.index].destroyed) {
                return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                               "mock: invalid bind group layout",
                                               duct::ErrorSubsystem::Rendering);
            }
            const auto* binding =
                FindBindingEntry(layouts_[bindGroup.layout.index].bindings, write.binding);
            if (!binding) {
                return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                               "mock: layout binding not declared",
                                               duct::ErrorSubsystem::Rendering);
            }
            if (binding->type != write.type) {
                return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                               "mock: write type does not match layout binding",
                                               duct::ErrorSubsystem::Rendering);
            }
            if (write.arrayElement >= binding->count) {
                return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                               "mock: descriptor array element out of range",
                                               duct::ErrorSubsystem::Rendering);
            }

            switch (binding->type) {
            case duct::rhi::BindingType::UniformBuffer: {
                if (!write.buffer.buffer.IsValid() ||
                    write.buffer.buffer.index >= buffers_.size() ||
                    buffers_[write.buffer.buffer.index].destroyed) {
                    return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                                   "mock: invalid uniform buffer",
                                                   duct::ErrorSubsystem::Rendering);
                }
                const auto& buffer = buffers_[write.buffer.buffer.index];
                if (!duct::rhi::HasAnyFlag(buffer.desc.usage, duct::rhi::BufferUsage::Uniform)) {
                    return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                                   "mock: buffer missing Uniform usage",
                                                   duct::ErrorSubsystem::Rendering);
                }
                if (write.buffer.range == 0 || write.buffer.offset > buffer.desc.size ||
                    write.buffer.range > buffer.desc.size - write.buffer.offset) {
                    return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                                   "mock: uniform buffer range invalid",
                                                   duct::ErrorSubsystem::Rendering);
                }
                break;
            }
            case duct::rhi::BindingType::CombinedImageSampler: {
                if (!write.image.texture.IsValid() ||
                    write.image.texture.index >= textures_.size() ||
                    textures_[write.image.texture.index].destroyed) {
                    return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                                   "mock: invalid sampled texture",
                                                   duct::ErrorSubsystem::Rendering);
                }
                const auto& texture = textures_[write.image.texture.index];
                if (!duct::rhi::HasAnyFlag(texture.desc.usage, duct::rhi::TextureUsage::Sampled)) {
                    return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                                   "mock: texture missing Sampled usage",
                                                   duct::ErrorSubsystem::Rendering);
                }
                if (!write.image.sampler.IsValid() ||
                    write.image.sampler.index >= samplers_.size() ||
                    samplers_[write.image.sampler.index].destroyed) {
                    return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                                   "mock: invalid sampler",
                                                   duct::ErrorSubsystem::Rendering);
                }
                break;
            }
            }
        }
        for (const auto& write : writes) {
            bindGroups_[write.bindGroup.index].writes.push_back(write);
        }
        return duct::Result<void>::Ok();
    }

    [[nodiscard]] auto CreateShaderModule(const duct::rhi::ShaderModuleDesc& desc)
        -> duct::Result<duct::rhi::ShaderHandle> override {
        auto validation = duct::rhi::Validate(desc);
        if (validation.IsErr()) {
            return duct::Result<duct::rhi::ShaderHandle>::Err(std::move(validation).TakeError());
        }
        if (featureProfile_.backend == duct::rhi::Backend::Vulkan &&
            desc.format != duct::rhi::ShaderBytecodeFormat::Spirv) {
            return duct::Result<duct::rhi::ShaderHandle>::Err(
                duct::ErrorCode::InvalidData,
                "mock: Vulkan backend requires SPIR-V shader bytecode",
                duct::ErrorSubsystem::Rendering);
        }
        if (featureProfile_.backend == duct::rhi::Backend::D3D12 &&
            desc.format != duct::rhi::ShaderBytecodeFormat::Dxil) {
            return duct::Result<duct::rhi::ShaderHandle>::Err(
                duct::ErrorCode::InvalidData, "mock: D3D12 backend requires DXIL shader bytecode",
                duct::ErrorSubsystem::Rendering);
        }
        const std::uint32_t index = nextShaderIndex_++;
        if (index >= shaders_.size()) {
            shaders_.resize(index + 1);
        }
        shaders_[index] = MockShader{};
        return duct::Result<duct::rhi::ShaderHandle>::Ok(duct::rhi::ShaderHandle(index, 1));
    }

    void DestroyShaderModule(duct::rhi::ShaderHandle handle) noexcept override {
        if (handle.IsValid() && handle.index < shaders_.size()) {
            shaders_[handle.index].destroyed = true;
        }
    }

    [[nodiscard]] auto CreatePipelineLayout(const duct::rhi::PipelineLayoutDesc&)
        -> duct::Result<duct::rhi::PipelineHandle> override {
        const std::uint32_t index = nextPipelineIndex_++;
        if (index >= pipelines_.size()) {
            pipelines_.resize(index + 1);
        }
        pipelines_[index] = MockPipeline{};
        return duct::Result<duct::rhi::PipelineHandle>::Ok(duct::rhi::PipelineHandle(index, 1));
    }

    void DestroyPipelineLayout(duct::rhi::PipelineHandle handle) noexcept override {
        if (handle.IsValid() && handle.index < pipelines_.size()) {
            pipelines_[handle.index].destroyed = true;
        }
    }

    [[nodiscard]] auto CreateGraphicsPipeline(const duct::rhi::GraphicsPipelineDesc& desc)
        -> duct::Result<duct::rhi::PipelineHandle> override {
        graphicsPipelineFormats_.push_back(desc.colorAttachmentFormat);
        const std::uint32_t index = nextPipelineIndex_++;
        if (index >= pipelines_.size()) {
            pipelines_.resize(index + 1);
        }
        pipelines_[index] = MockPipeline{};
        return duct::Result<duct::rhi::PipelineHandle>::Ok(duct::rhi::PipelineHandle(index, 1));
    }

    void DestroyGraphicsPipeline(duct::rhi::PipelineHandle handle) noexcept override {
        if (handle.IsValid() && handle.index < pipelines_.size()) {
            pipelines_[handle.index].destroyed = true;
        }
    }

    [[nodiscard]] auto CreateComputePipeline(const duct::rhi::ComputePipelineDesc&)
        -> duct::Result<duct::rhi::PipelineHandle> override {
        // This mock tracks pipeline lifetime, not shader execution. Use its common handle pool.
        return CreatePipelineLayout({});
    }
    void DestroyComputePipeline(duct::rhi::PipelineHandle handle) noexcept override {
        DestroyPipelineLayout(handle);
    }

    [[nodiscard]] auto CreateAccelerationStructure(const duct::rhi::AccelerationStructureDesc& desc)
        -> duct::Result<duct::rhi::AccelerationStructureHandle> override {
        auto validation = duct::rhi::Validate(desc);
        if (validation.IsErr()) {
            return duct::Result<duct::rhi::AccelerationStructureHandle>::Err(
                std::move(validation).TakeError());
        }
        if (!featureProfile_.supportsAccelerationStructures) {
            return duct::Result<duct::rhi::AccelerationStructureHandle>::Err(
                duct::ErrorCode::InvalidData,
                "mock: acceleration structures are not supported by this device",
                duct::ErrorSubsystem::Rendering);
        }
        const std::uint32_t index = nextAccelerationStructureIndex_++;
        if (index >= accelerationStructures_.size()) {
            accelerationStructures_.resize(index + 1);
        }
        accelerationStructures_[index] = MockAccelerationStructure{.desc = desc};
        return duct::Result<duct::rhi::AccelerationStructureHandle>::Ok(
            duct::rhi::AccelerationStructureHandle(index, 1));
    }

    void
    DestroyAccelerationStructure(duct::rhi::AccelerationStructureHandle handle) noexcept override {
        if (handle.IsValid() && handle.index < accelerationStructures_.size()) {
            accelerationStructures_[handle.index].destroyed = true;
        }
    }

    [[nodiscard]] auto
    GetAccelerationStructureInfo(duct::rhi::AccelerationStructureHandle handle) const
        -> duct::Result<duct::rhi::AccelerationStructureInfo> override {
        if (!handle.IsValid() || handle.index >= accelerationStructures_.size() ||
            accelerationStructures_[handle.index].destroyed || handle.generation != 1) {
            return duct::Result<duct::rhi::AccelerationStructureInfo>::Err(
                duct::ErrorCode::InvalidData, "mock: invalid acceleration structure handle",
                duct::ErrorSubsystem::Rendering);
        }
        const auto& desc = accelerationStructures_[handle.index].desc;
        return duct::Result<duct::rhi::AccelerationStructureInfo>::Ok(
            duct::rhi::AccelerationStructureInfo{
                .kind = desc.kind,
                .sizeBytes = desc.sizeBytes,
                .buildFlags = desc.buildFlags,
                .memoryDomain = desc.memoryDomain,
            });
    }

    [[nodiscard]] auto SubmitAndPresent(duct::rhi::PresentationBatch&& batch,
                                        duct::rhi::CommandList&)
        -> duct::Result<duct::rhi::SubmitPresentationBatchOutcome> override {
        ++submitAndPresentCount_;
        auto consumed = ConsumePresentationBatchToken(std::move(batch), activeBatchSerial_);
        if (consumed.IsErr()) {
            return duct::Result<duct::rhi::SubmitPresentationBatchOutcome>::Err(
                std::move(consumed).TakeError());
        }
        auto acquiredTargets = std::move(activeAcquiredTargets_);
        activeAcquiredTargets_.clear();
        activeBatchSerial_ = 0;
        frameInProgress_ = false;
        if (submitAndPresentBehavior_ == MockSubmitAndPresentBehavior::NotSubmittedFailure) {
            return duct::Result<duct::rhi::SubmitPresentationBatchOutcome>::Err(
                duct::ErrorCode::BackendFailure, "mock submit failed before GPU submission",
                duct::ErrorSubsystem::Rendering);
        }
        if (submitAndPresentBehavior_ == MockSubmitAndPresentBehavior::Untrackable) {
            return duct::Result<duct::rhi::SubmitPresentationBatchOutcome>::Ok(
                duct::rhi::UntrackableSubmission(duct::Error(duct::ErrorCode::DeviceLost,
                                                             "mock submission became untrackable",
                                                             duct::ErrorSubsystem::Rendering)));
        }

        lastSubmittedGpuProgress_ = duct::rhi::GpuProgressValue{++gpuProgressCounter_};
        std::vector<duct::rhi::PresentationTargetSubmitOutcome> outcomes;
        outcomes.reserve(acquiredTargets.size());
        for (const auto target : acquiredTargets) {
            const auto* record = ResolvePresentationTarget(target);
            if (record == nullptr) {
                return duct::Result<duct::rhi::SubmitPresentationBatchOutcome>::Err(
                    duct::ErrorCode::InvalidState,
                    "mock: acquired presentation target became stale before submit",
                    duct::ErrorSubsystem::Rendering);
            }
            const auto targetBehavior = record->submitBehavior.value_or(
                submitAndPresentBehavior_ == MockSubmitAndPresentBehavior::PresentationOutOfDate
                    ? MockTargetPresentBehavior::PresentationOutOfDate
                : submitAndPresentBehavior_ == MockSubmitAndPresentBehavior::PresentFailed
                    ? MockTargetPresentBehavior::PresentFailed
                    : MockTargetPresentBehavior::Presented);
            if (targetBehavior == MockTargetPresentBehavior::PresentationOutOfDate) {
                outcomes.emplace_back(duct::rhi::NotPresentedTarget{
                    .target = target,
                    .reason = duct::rhi::NotPresentedReason::OutOfDate,
                });
            } else if (targetBehavior == MockTargetPresentBehavior::PresentFailed) {
                outcomes.emplace_back(duct::rhi::FailedPresentationTarget{
                    .target = target,
                    .failure = duct::Error(duct::ErrorCode::BackendFailure, "mock present failed",
                                           duct::ErrorSubsystem::Rendering),
                });
            } else {
                outcomes.emplace_back(duct::rhi::PresentedTarget{
                    .target = target,
                    .width = record->info.width,
                    .height = record->info.height,
                    .suboptimal = false,
                });
            }
        }
        auto submitted = duct::rhi::SubmittedPresentationBatch::Create(
            lastSubmittedGpuProgress_, acquiredTargets, std::move(outcomes));
        if (submitted.IsErr()) {
            return duct::Result<duct::rhi::SubmitPresentationBatchOutcome>::Err(
                std::move(submitted).TakeError());
        }
        return duct::Result<duct::rhi::SubmitPresentationBatchOutcome>::Ok(
            std::move(submitted).Unwrap());
    }

    [[nodiscard]] auto ReleasePresentationTarget(duct::rhi::PresentationTargetHandle target)
        -> duct::Result<duct::rhi::PresentationTargetRetirementTicket> override {
        if (failNextReleasePresentationTarget_) {
            failNextReleasePresentationTarget_ = false;
            return duct::Result<duct::rhi::PresentationTargetRetirementTicket>::Err(
                duct::ErrorCode::BackendFailure,
                "mock: injected presentation target release failure",
                duct::ErrorSubsystem::Rendering);
        }
        auto* record = ResolvePresentationTarget(target);
        if (record == nullptr) {
            return duct::Result<duct::rhi::PresentationTargetRetirementTicket>::Err(
                duct::ErrorCode::InvalidData, "mock: stale presentation target release",
                duct::ErrorSubsystem::Rendering);
        }
        if (frameInProgress_) {
            return duct::Result<duct::rhi::PresentationTargetRetirementTicket>::Err(
                duct::ErrorCode::InvalidState,
                "mock: cannot release presentation target during an active batch",
                duct::ErrorSubsystem::Rendering);
        }
        if (target == PrimaryPresentationTarget()) {
            for (std::size_t index = 1; index < presentationTargets_.size(); ++index) {
                if (presentationTargets_[index].live) {
                    return duct::Result<duct::rhi::PresentationTargetRetirementTicket>::Err(
                        duct::ErrorCode::InvalidState,
                        "mock: primary presentation target must retire after followers",
                        duct::ErrorSubsystem::Rendering);
                }
            }
        }
        record->live = false;
        const duct::rhi::PresentationTargetRetirementTicket ticket{nextRetirementTicket_++};
        pendingRetirementTickets_.push_back(ticket.serial);
        return duct::Result<duct::rhi::PresentationTargetRetirementTicket>::Ok(ticket);
    }

    [[nodiscard]] auto ServicePresentationRetirements(duct::rhi::PresentationRetirementServiceMode)
        -> duct::Result<duct::rhi::PresentationRetirementServiceResult> override {
        const auto count = static_cast<std::uint32_t>(pendingRetirementTickets_.size());
        retiredRetirementTickets_.insert(retiredRetirementTickets_.end(),
                                         pendingRetirementTickets_.begin(),
                                         pendingRetirementTickets_.end());
        pendingRetirementTickets_.clear();
        return duct::Result<duct::rhi::PresentationRetirementServiceResult>::Ok(
            duct::rhi::PresentationRetirementServiceResult{
                .retiredTicketCount = count,
                .presentQueueDrainRequired = false,
            });
    }

    [[nodiscard]] auto
    IsPresentationTargetRetired(duct::rhi::PresentationTargetRetirementTicket ticket) const
        -> duct::Result<bool> override {
        if (!ticket.IsValid()) {
            return duct::Result<bool>::Err(duct::ErrorCode::InvalidData,
                                           "mock: invalid retirement ticket",
                                           duct::ErrorSubsystem::Rendering);
        }
        if (std::find(retiredRetirementTickets_.begin(), retiredRetirementTickets_.end(),
                      ticket.serial) != retiredRetirementTickets_.end()) {
            return duct::Result<bool>::Ok(true);
        }
        if (std::find(pendingRetirementTickets_.begin(), pendingRetirementTickets_.end(),
                      ticket.serial) != pendingRetirementTickets_.end()) {
            return duct::Result<bool>::Ok(false);
        }
        return duct::Result<bool>::Err(duct::ErrorCode::InvalidData,
                                       "mock: unknown retirement ticket",
                                       duct::ErrorSubsystem::Rendering);
    }

    [[nodiscard]] auto GetMockBuffer(duct::rhi::BufferHandle handle) -> MockBuffer& {
        assert(handle.IsValid());
        return buffers_.at(handle.index);
    }

    [[nodiscard]] auto GetMockBufferCount() const -> std::size_t {
        return buffers_.empty() ? 0 : buffers_.size() - 1;
    }

    [[nodiscard]] auto GetDestroyedCount() const -> std::size_t {
        std::size_t count = 0;
        for (std::size_t i = 1; i < buffers_.size(); ++i) {
            if (buffers_[i].destroyed) {
                ++count;
            }
        }
        return count;
    }

    [[nodiscard]] auto GetBufferDestroyed(std::uint32_t index) const -> bool {
        return index < buffers_.size() && buffers_[index].destroyed;
    }

    [[nodiscard]] auto GetBufferDestroyCount(std::uint32_t index) const -> std::uint32_t {
        return index < buffers_.size() ? buffers_[index].destroyCount : 0U;
    }

    [[nodiscard]] auto GetTextureCreateCount() const -> std::size_t { return textureCreateCount_; }

    [[nodiscard]] auto GetSamplerCreateCount() const -> std::size_t { return samplerCreateCount_; }

    [[nodiscard]] auto GetCopyBufferToTextureCount() const -> std::size_t {
        return copyToTextureCount_;
    }

    [[nodiscard]] auto GetCopyBatchSubmissionCount() const noexcept -> std::size_t {
        return copyBatchSubmissionCount_;
    }

    [[nodiscard]] auto GetWriteBufferCount() const noexcept -> std::size_t { return writeCount_; }

    [[nodiscard]] auto GetGraphicsPipelineFormats() const noexcept
        -> const std::vector<duct::rhi::Format>& {
        return graphicsPipelineFormats_;
    }

    [[nodiscard]] auto GetReadBufferCount() const -> std::size_t { return readCount_; }

    [[nodiscard]] auto GetCopyTextureToBufferCount() const -> std::size_t {
        return copyTextureToBufferCount_;
    }

    [[nodiscard]] auto GetUpdateBindGroupCount() const -> std::size_t {
        return updateBindGroupCount_;
    }

    [[nodiscard]] auto GetAllocateBindGroupCount() const -> std::size_t {
        return allocateBindGroupCount_;
    }

    [[nodiscard]] auto GetWaitIdleCount() const -> std::size_t { return waitIdleCount_; }

    [[nodiscard]] auto GetWaitForFrameCompletionCount() const -> std::size_t {
        return waitForFrameCompletionCount_;
    }

    [[nodiscard]] auto GetLastWaitForFrameCompletionContext() const
        -> duct::rhi::FrameResourceContext {
        return lastWaitForFrameCompletionContext_;
    }

    [[nodiscard]] auto GetBindGroupFreed(std::uint32_t index) const -> bool {
        return index < bindGroups_.size() && bindGroups_[index].freed;
    }

    [[nodiscard]] auto GetLayoutDestroyed(std::uint32_t index) const -> bool {
        return index < layouts_.size() && layouts_[index].destroyed;
    }

    [[nodiscard]] auto GetLastAllocatedBindGroup() const -> duct::rhi::BindGroupHandle {
        if (nextBindGroupIndex_ <= 1U) {
            return {};
        }
        return duct::rhi::BindGroupHandle(nextBindGroupIndex_ - 1U, 1);
    }

    [[nodiscard]] auto GetBindGroupWrites(duct::rhi::BindGroupHandle set) const
        -> const std::vector<duct::rhi::BindGroupWrite>& {
        assert(set.IsValid());
        assert(set.index < bindGroups_.size());
        return bindGroups_[set.index].writes;
    }

    [[nodiscard]] auto GetTextureDestroyed(std::uint32_t index) const -> bool {
        return index < textures_.size() && textures_[index].destroyed;
    }

    [[nodiscard]] auto GetTextureDestroyCount(std::uint32_t index) const -> std::uint32_t {
        return index < textures_.size() ? textures_[index].destroyCount : 0U;
    }

    [[nodiscard]] auto GetTextureDesc(duct::rhi::TextureHandle handle) const
        -> const duct::rhi::TextureDesc& {
        assert(handle.IsValid());
        assert(handle.index < textures_.size());
        return textures_[handle.index].desc;
    }

    [[nodiscard]] auto GetTextureDebugName(duct::rhi::TextureHandle handle) const
        -> const std::string& {
        assert(handle.IsValid());
        assert(handle.index < textures_.size());
        return textures_[handle.index].debugName;
    }

    [[nodiscard]] auto GetSamplerDestroyed(std::uint32_t index) const -> bool {
        return index < samplers_.size() && samplers_[index].destroyed;
    }

    [[nodiscard]] auto GetShaderDestroyed(std::uint32_t index) const -> bool {
        return index < shaders_.size() && shaders_[index].destroyed;
    }

    [[nodiscard]] auto GetPipelineDestroyed(std::uint32_t index) const -> bool {
        return index < pipelines_.size() && pipelines_[index].destroyed;
    }

    // Created handles occupy slots [1, count]; slot 0 is the never-created default.
    [[nodiscard]] auto GetPipelineCount() const -> std::size_t { return nextPipelineIndex_ - 1U; }

    [[nodiscard]] auto GetShaderCount() const -> std::size_t { return nextShaderIndex_ - 1U; }

    [[nodiscard]] auto GetSamplerDesc(duct::rhi::SamplerHandle handle) const
        -> const duct::rhi::SamplerDesc& {
        assert(handle.IsValid());
        assert(handle.index < samplers_.size());
        return samplers_[handle.index].desc;
    }

    [[nodiscard]] auto GetTextureStorage(duct::rhi::TextureHandle handle) const
        -> const std::vector<std::byte>& {
        assert(handle.IsValid());
        assert(handle.index < textures_.size());
        return textures_[handle.index].storage;
    }

    void SetFailNextCreateBuffer(bool value) { failNextCreateBuffer_ = value; }
    void SetFailNextWriteBuffer(bool value) { failNextWriteBuffer_ = value; }
    void SetFailNextCopyBuffer(bool value) { failNextCopyBuffer_ = value; }
    void SetFailNextCreateTexture(bool value) { failNextCreateTexture_ = value; }
    void SetFailNextCreateSampler(bool value) { failNextCreateSampler_ = value; }
    void SetFailNextCopyBufferToTexture(bool value) { failNextCopyBufferToTexture_ = value; }
    void SetFailNextCopyBatch(bool value) noexcept {
        failingCopyBatch_ = value ? copyBatchSubmissionCount_ + 1 : 0;
    }
    void SetFailCopyBatchNumber(std::size_t number) noexcept { failingCopyBatch_ = number; }
    void SetFailNextReadBuffer(bool value) { failNextReadBuffer_ = value; }
    void SetFailNextCopyTextureToBuffer(bool value) { failNextCopyTextureToBuffer_ = value; }
    void SetFailNextWaitForFrameCompletion(bool value) { failNextWaitForFrameCompletion_ = value; }
    void SetFailNextBeginPresentationBatch(bool value) noexcept {
        failNextBeginPresentationBatch_ = value;
    }
    void ResizePrimaryOnNextAcquireForTest(std::uint32_t width, std::uint32_t height) noexcept {
        primaryExtentOnNextAcquire_ = std::array{width, height};
    }
    void SetPresentationAbortHookForTest(std::function<duct::Result<void>()> hook) {
        presentationAbortHook_ = std::move(hook);
    }
    void SetFailNextCreatePresentationTarget(bool value) noexcept {
        failNextCreatePresentationTarget_ = value;
    }
    void SetFailNextPresentationTargetResize(bool value) noexcept {
        failNextPresentationTargetResize_ = value;
    }
    void SetFailNextReleasePresentationTarget(bool value) noexcept {
        failNextReleasePresentationTarget_ = value;
    }
    void SetFailNextCompletedToken(bool value) noexcept { failNextCompletedToken_ = value; }
    void SetWaitIdleReportsDeviceLost(bool value) noexcept { waitIdleReportsDeviceLost_ = value; }
    void SetFailNextFrameResourceContext(bool value) noexcept {
        failNextFrameResourceContext_ = value;
    }
    void SetFailNextBeginCommandList(bool value) noexcept { failNextBeginCommandList_ = value; }
    void SetFailNextCommandListBegin(bool value) noexcept { commandList_.SetFailNextBegin(value); }
    void SetFailNextCommandListEnd(bool value) noexcept { commandList_.SetFailNextEnd(value); }
    void SetSubmitAndPresentBehavior(MockSubmitAndPresentBehavior behavior) noexcept {
        submitAndPresentBehavior_ = behavior;
    }
    // Test injection: force BeginPresentationBatch to return an inactive batch with exactly these
    // target facts. Lets tests exercise malformed inactive fact sets (e.g. omitting the primary
    // target fact) that the real backends never produce.
    void
    SetForcedInactiveBatchForTest(std::vector<duct::rhi::UnavailablePresentationTarget> unavailable,
                                  std::vector<duct::rhi::FailedPresentationTargetAcquire> failed) {
        forcedInactiveOutcome_ = duct::rhi::PresentationBatchInactive{
            .unavailable = std::move(unavailable),
            .failed = std::move(failed),
        };
    }
    void ClearForcedInactiveBatchForTest() noexcept { forcedInactiveOutcome_.reset(); }
    [[nodiscard]] auto AddSupplementalPresentationTargetForTest(
        duct::platform::WindowId windowId, std::uint32_t width = 1280, std::uint32_t height = 720,
        duct::rhi::Format format = duct::rhi::Format::B8G8R8A8_UNorm)
        -> duct::rhi::PresentationTargetHandle {
        const auto index = static_cast<std::uint32_t>(presentationTargets_.size());
        presentationTargets_.push_back(MockPresentationTargetRecord{
            .info =
                duct::rhi::PresentationTargetInfo{
                    .windowId = windowId,
                    .colorFormat = format,
                    .width = width,
                    .height = height,
                    .actualPresentMode = duct::rhi::PresentMode::Fifo,
                    .pacingRole = duct::rhi::PresentationPacingRole::Follower,
                },
        });
        return duct::rhi::PresentationTargetHandle{index, 1};
    }
    void SetTargetPresentBehaviorForTest(duct::rhi::PresentationTargetHandle target,
                                         MockTargetPresentBehavior behavior) {
        auto* record = ResolvePresentationTarget(target);
        assert(record != nullptr);
        record->submitBehavior = behavior;
    }
    [[nodiscard]] auto GetAbortPresentationBatchCount() const noexcept -> std::uint32_t {
        return abortPresentationBatchCount_;
    }
    [[nodiscard]] auto GetSubmitAndPresentCount() const noexcept -> std::uint32_t {
        return submitAndPresentCount_;
    }
    void SetUpdateBindGroupCallback(std::function<void()> callback) {
        updateBindGroupCallback_ = std::move(callback);
    }
    void SetFailCreateOnCall(std::size_t index) { failCreateOnCall_ = index; }
    void SetFailWriteOnCall(std::size_t index) { failWriteOnCall_ = index; }
    void SetFailCopyOnCall(std::size_t index) { failCopyOnCall_ = index; }

    // Test configuration: override the per-resource memoryCompatibilityMask returned by the
    // placed-requirement queries. Default returns 0x1 for every resource (the historical mock
    // behavior). Tests set a provider to return distinct per-resource masks so the Vulkan
    // mask-intersection-empty rejection and the D3D12 family-key-mismatch rejection are
    // exercised for real instead of being vacuously satisfied by identical masks.
    void SetBufferMaskProvider(
        std::function<std::uint32_t(const duct::rhi::BufferDesc&, duct::rhi::GpuMemoryDomain)>
            provider) {
        bufferMaskProvider_ = std::move(provider);
    }
    void SetTextureMaskProvider(
        std::function<std::uint32_t(const duct::rhi::TextureDesc&, duct::rhi::GpuMemoryDomain)>
            provider) {
        textureMaskProvider_ = std::move(provider);
    }
    // Convenience: set one constant mask for both buffers and textures.
    void SetPlacedResourceCompatibilityMask(std::uint32_t mask) {
        bufferMaskProvider_ = [mask](const duct::rhi::BufferDesc&, duct::rhi::GpuMemoryDomain) {
            return mask;
        };
        textureMaskProvider_ = [mask](const duct::rhi::TextureDesc&, duct::rhi::GpuMemoryDomain) {
            return mask;
        };
    }

    // Test configuration: failure injection for backing-block allocation and placed-resource
    // creation, mirroring the existing SetFailCreateOnCall pattern. Used by rollback and leak
    // tests that exercise allocation-failure paths.
    void SetFailNextAllocateBackingBlock(bool value) { failNextAllocateBackingBlock_ = value; }
    void SetFailAllocateBackingBlockOnCall(std::size_t index) {
        failAllocateBackingBlockOnCall_ = index;
    }
    void SetFailNextCreatePlacedBuffer(bool value) { failNextCreatePlacedBuffer_ = value; }
    void SetFailCreatePlacedBufferOnCall(std::size_t index) {
        failCreatePlacedBufferOnCall_ = index;
    }
    void SetFailNextCreatePlacedTexture(bool value) { failNextCreatePlacedTexture_ = value; }
    void SetFailCreatePlacedTextureOnCall(std::size_t index) {
        failCreatePlacedTextureOnCall_ = index;
    }

    [[nodiscard]] auto GetAllocateBackingBlockCount() const -> std::size_t {
        return allocateBackingBlockCount_;
    }
    [[nodiscard]] auto GetCreatePlacedBufferCount() const -> std::size_t {
        return createPlacedBufferCount_;
    }
    [[nodiscard]] auto GetCreatePlacedTextureCount() const -> std::size_t {
        return createPlacedTextureCount_;
    }
    [[nodiscard]] auto GetLastPlacedBufferDesc() const -> const duct::rhi::PlacedBufferDesc& {
        return lastPlacedBufferDesc_;
    }
    [[nodiscard]] auto GetLastPlacedTextureDesc() const -> const duct::rhi::PlacedTextureDesc& {
        return lastPlacedTextureDesc_;
    }
    [[nodiscard]] auto GetPlacedBufferDescs() const
        -> const std::vector<duct::rhi::PlacedBufferDesc>& {
        return placedBufferDescs_;
    }
    [[nodiscard]] auto GetPlacedTextureDescs() const
        -> const std::vector<duct::rhi::PlacedTextureDesc>& {
        return placedTextureDescs_;
    }

    // Test configuration: set frames-in-flight count and initial frame slot.
    void SetFrameConfig(std::uint32_t framesInFlight, std::uint32_t currentFrameSlot = 0) {
        framesInFlight_ = framesInFlight;
        currentFrameSlot_ = currentFrameSlot;
    }

    [[nodiscard]] auto BeginPrimaryPresentationBatchForTest()
        -> duct::Result<duct::rhi::PresentationBatchActive> {
        const duct::rhi::PresentationTargetRequest request{
            .target = PrimaryPresentationTarget(),
        };
        auto begin = BeginPresentationBatch(std::span{&request, 1U});
        if (begin.IsErr()) {
            return duct::Result<duct::rhi::PresentationBatchActive>::Err(
                std::move(begin).TakeError());
        }
        auto outcome = std::move(begin).Unwrap();
        if (auto* active = std::get_if<duct::rhi::PresentationBatchActive>(&outcome)) {
            return duct::Result<duct::rhi::PresentationBatchActive>::Ok(std::move(*active));
        }
        return duct::Result<duct::rhi::PresentationBatchActive>::Err(
            duct::ErrorCode::InvalidState,
            "mock: primary presentation target was unavailable in test batch",
            duct::ErrorSubsystem::Rendering);
    }

    void MarkSubmittedGpuProgressForTest(duct::rhi::GpuProgressValue value) noexcept {
        lastSubmittedGpuProgress_ = value;
        if (value.value > gpuProgressCounter_) {
            gpuProgressCounter_ = value.value;
        }
    }

    void MarkCompletedGpuProgressForTest(duct::rhi::GpuProgressValue value) noexcept {
        completedGpuProgress_ = value;
    }

    [[nodiscard]] auto PrimaryPresentationTarget() const noexcept
        -> duct::rhi::PresentationTargetHandle {
        return duct::rhi::PresentationTargetHandle{0, presentationTargets_[0].generation};
    }

    void SetPrimaryPresentationTarget(std::uint32_t width, std::uint32_t height,
                                      duct::rhi::Format format,
                                      duct::platform::WindowId windowId = duct::platform::WindowId{
                                          0, 1}) noexcept {
        auto& primary = presentationTargets_[0];
        primary.info = duct::rhi::PresentationTargetInfo{
            .windowId = windowId,
            .colorFormat = format,
            .width = width,
            .height = height,
            .actualPresentMode = duct::rhi::PresentMode::Fifo,
            .pacingRole = duct::rhi::PresentationPacingRole::PrimaryFramePacer,
        };
        primary.live = true;
    }

  private:
    std::vector<MockBuffer> buffers_{};
    std::vector<MockTexture> textures_{};
    std::vector<MockAccelerationStructure> accelerationStructures_{};
    std::vector<MockSampler> samplers_{};
    std::vector<MockShader> shaders_{};
    std::vector<MockPipeline> pipelines_{};
    std::vector<MockBindGroupLayout> layouts_{};
    std::vector<MockBindGroup> bindGroups_{};
    std::vector<MockBackingBlock> backingBlocks_{{}};
    MockCommandList commandList_{};

    std::uint32_t nextBufferIndex_ = 1;
    std::uint32_t nextTextureIndex_ = 1;
    std::uint32_t nextAccelerationStructureIndex_ = 1;
    std::uint32_t nextSamplerIndex_ = 1;
    std::uint32_t nextLayoutIndex_ = 1;
    std::uint32_t nextBindGroupIndex_ = 1;
    std::uint32_t nextShaderIndex_ = 1;
    std::uint32_t nextPipelineIndex_ = 1;
    std::uint32_t nextBackingBlockIndex_ = 1;

    bool failNextCreateBuffer_ = false;
    bool failNextWriteBuffer_ = false;
    bool failNextCopyBuffer_ = false;
    bool failNextCreateTexture_ = false;
    bool failNextCreateSampler_ = false;
    bool failNextCopyBufferToTexture_ = false;
    std::size_t failingCopyBatch_ = 0;
    bool failNextReadBuffer_ = false;
    bool failNextCopyTextureToBuffer_ = false;
    bool failNextWaitForFrameCompletion_ = false;
    bool failNextBeginPresentationBatch_ = false;
    bool failNextCreatePresentationTarget_ = false;
    bool failNextPresentationTargetResize_ = false;
    bool failNextReleasePresentationTarget_ = false;
    bool failNextCompletedToken_ = false;
    mutable bool failNextFrameResourceContext_ = false;
    bool failNextBeginCommandList_ = false;
    bool failNextAllocateBackingBlock_ = false;
    bool failNextCreatePlacedBuffer_ = false;
    bool failNextCreatePlacedTexture_ = false;
    MockSubmitAndPresentBehavior submitAndPresentBehavior_ =
        MockSubmitAndPresentBehavior::Presented;
    std::optional<duct::rhi::PresentationBatchInactive> forcedInactiveOutcome_;
    std::optional<std::array<std::uint32_t, 2>> primaryExtentOnNextAcquire_;
    std::function<duct::Result<void>()> presentationAbortHook_;

    std::size_t failAllocateBackingBlockOnCall_ = 0;
    std::size_t failCreatePlacedBufferOnCall_ = 0;
    std::size_t failCreatePlacedTextureOnCall_ = 0;
    std::size_t allocateBackingBlockCount_ = 0;
    std::size_t createPlacedBufferCount_ = 0;
    std::size_t createPlacedTextureCount_ = 0;
    duct::rhi::PlacedBufferDesc lastPlacedBufferDesc_{};
    duct::rhi::PlacedTextureDesc lastPlacedTextureDesc_{};
    std::vector<duct::rhi::PlacedBufferDesc> placedBufferDescs_{};
    std::vector<duct::rhi::PlacedTextureDesc> placedTextureDescs_{};

    // Per-resource memoryCompatibilityMask providers. Default returns 0x1 (historical mock
    // behavior). Tests override to return distinct per-resource masks.
    std::function<std::uint32_t(const duct::rhi::BufferDesc&, duct::rhi::GpuMemoryDomain)>
        bufferMaskProvider_ = [](const duct::rhi::BufferDesc&, duct::rhi::GpuMemoryDomain) {
            return std::uint32_t{0x1};
        };
    std::function<std::uint32_t(const duct::rhi::TextureDesc&, duct::rhi::GpuMemoryDomain)>
        textureMaskProvider_ = [](const duct::rhi::TextureDesc&, duct::rhi::GpuMemoryDomain) {
            return std::uint32_t{0x1};
        };

    // Depth-format capability — defaults match a typical desktop GPU (D32 preferred).
    duct::rhi::Format preferredDepthFormat_ = duct::rhi::Format::D32_SFloat;
    std::vector<duct::rhi::Format> supportedDepthFormats_ = {duct::rhi::Format::D32_SFloat,
                                                             duct::rhi::Format::D16_UNorm};
    std::optional<duct::rhi::GpuMemoryBudgetSnapshot> memoryBudgetSnapshot_{};
    duct::rhi::DeviceLostObserverRegistry deviceLostObservers_{};
    duct::rhi::FeatureProfile featureProfile_{
        .backend = duct::rhi::Backend::Vulkan,
        .maxPushConstantBytes = 128,
        .maxBindGroups = 4,
        .supportsSeparateTextureSampler = false,
        .supportsCombinedImageSampler = true,
        .supportsDedicatedCopyQueue = false,
        .supportsBindless = false,
    };

    std::size_t createCount_ = 0;
    std::size_t writeCount_ = 0;
    std::vector<duct::rhi::Format> graphicsPipelineFormats_{};
    std::size_t copyCount_ = 0;
    std::size_t failCreateOnCall_ = 0;
    std::size_t failWriteOnCall_ = 0;
    std::size_t failCopyOnCall_ = 0;
    std::size_t textureCreateCount_ = 0;
    std::size_t samplerCreateCount_ = 0;
    std::size_t copyToTextureCount_ = 0;
    std::size_t copyBatchSubmissionCount_ = 0;
    std::size_t readCount_ = 0;
    std::size_t copyTextureToBufferCount_ = 0;
    std::size_t updateBindGroupCount_ = 0;
    std::size_t allocateBindGroupCount_ = 0;
    std::size_t waitForFrameCompletionCount_ = 0;
    std::size_t waitIdleCount_ = 0;
    bool waitIdleReportsDeviceLost_ = false;
    std::function<void()> updateBindGroupCallback_{};
    duct::rhi::FrameResourceContext lastWaitForFrameCompletionContext_{};
    std::vector<MockPresentationTargetRecord> presentationTargets_{};
    std::vector<duct::rhi::PresentationTargetHandle> activeAcquiredTargets_{};
    std::vector<std::uint64_t> pendingRetirementTickets_{};
    std::vector<std::uint64_t> retiredRetirementTickets_{};
    std::uint64_t nextRetirementTicket_ = 1;

    // Frame-resource tracking — used by GetFrameResourceContext().
    bool frameInProgress_ = false;
    std::uint32_t currentFrameSlot_ = 0;
    std::uint32_t framesInFlight_ = 2;
    std::uint64_t frameSerial_ = 0;
    std::uint64_t activeBatchSerial_ = 0;
    std::uint32_t abortPresentationBatchCount_ = 0;
    std::uint32_t submitAndPresentCount_ = 0;
    std::uint64_t gpuProgressCounter_ = 0;
    duct::rhi::GpuProgressValue lastSubmittedGpuProgress_{};
    duct::rhi::GpuProgressValue completedGpuProgress_{};

    [[nodiscard]] auto
    ResolvePresentationTarget(duct::rhi::PresentationTargetHandle target) noexcept
        -> MockPresentationTargetRecord* {
        if (!target.IsValid() || target.index >= presentationTargets_.size()) {
            return nullptr;
        }
        auto& record = presentationTargets_[target.index];
        return record.live && record.generation == target.generation ? &record : nullptr;
    }

    [[nodiscard]] auto
    ResolvePresentationTarget(duct::rhi::PresentationTargetHandle target) const noexcept
        -> const MockPresentationTargetRecord* {
        if (!target.IsValid() || target.index >= presentationTargets_.size()) {
            return nullptr;
        }
        const auto& record = presentationTargets_[target.index];
        return record.live && record.generation == target.generation ? &record : nullptr;
    }

    [[nodiscard]] static auto
    FindBindingEntry(const std::vector<duct::rhi::BindGroupLayoutEntry>& bindings,
                     std::uint32_t binding) noexcept -> const duct::rhi::BindGroupLayoutEntry* {
        for (const auto& entry : bindings) {
            if (entry.binding == binding) {
                return &entry;
            }
        }
        return nullptr;
    }
};

[[nodiscard]] inline auto CreateMockMaterialBindGroupLayout(MockDevice& device)
    -> duct::rhi::BindGroupLayoutHandle {
    std::array<duct::rhi::BindGroupLayoutEntry, 6> bindings{{
        {.binding = 0,
         .type = duct::rhi::BindingType::UniformBuffer,
         .stages = duct::rhi::ShaderStageMask::Fragment},
        {.binding = 1,
         .type = duct::rhi::BindingType::CombinedImageSampler,
         .stages = duct::rhi::ShaderStageMask::Fragment},
        {.binding = 2,
         .type = duct::rhi::BindingType::CombinedImageSampler,
         .stages = duct::rhi::ShaderStageMask::Fragment},
        {.binding = 3,
         .type = duct::rhi::BindingType::CombinedImageSampler,
         .stages = duct::rhi::ShaderStageMask::Fragment},
        {.binding = 4,
         .type = duct::rhi::BindingType::CombinedImageSampler,
         .stages = duct::rhi::ShaderStageMask::Fragment},
        {.binding = 5,
         .type = duct::rhi::BindingType::CombinedImageSampler,
         .stages = duct::rhi::ShaderStageMask::Fragment},
    }};
    duct::rhi::BindGroupLayoutDesc desc{};
    desc.bindings = bindings;
    auto result = device.CreateBindGroupLayout(desc);
    assert(result.IsOk());
    return std::move(result).Unwrap();
}

[[nodiscard]] inline auto CreateMockSampledTexture(MockDevice& device) -> duct::rhi::TextureHandle {
    duct::rhi::TextureDesc desc{};
    desc.width = 1;
    desc.height = 1;
    desc.format = duct::rhi::Format::R8G8B8A8_UNorm;
    desc.usage = duct::rhi::TextureUsage::Sampled | duct::rhi::TextureUsage::TransferDst;
    auto result = device.CreateTexture(desc);
    assert(result.IsOk());
    return std::move(result).Unwrap();
}

} // namespace duct::tests::rendering
