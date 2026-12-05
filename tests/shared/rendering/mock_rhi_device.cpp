#include "mock_rhi_device.h"

#include <algorithm>
#include <cstring>
#include <limits>
#include <type_traits>
#include <variant>

namespace duct::tests::rendering {

auto MockCommandList::ResetTimestamps(duct::rhi::TimestampQueryPoolHandle, std::uint32_t,
                                      std::uint32_t) -> duct::Result<void> {
    return duct::Result<void>::Ok();
}

auto MockCommandList::WriteTimestamp(duct::rhi::TimestampQueryPoolHandle, std::uint32_t)
    -> duct::Result<void> {
    return duct::Result<void>::Ok();
}

auto MockCommandList::ResolveTimestamps(duct::rhi::TimestampQueryPoolHandle, std::uint32_t,
                                        std::uint32_t) -> duct::Result<void> {
    return duct::Result<void>::Ok();
}

auto MockCommandList::Begin() -> duct::Result<void> {
    if (failNextBegin_) {
        failNextBegin_ = false;
        return duct::Result<void>::Err(duct::ErrorCode::BackendFailure,
                                       "mock command list begin failed",
                                       duct::ErrorSubsystem::Rendering);
    }
    return duct::Result<void>::Ok();
}

auto MockCommandList::End() -> duct::Result<void> {
    if (failNextEnd_) {
        failNextEnd_ = false;
        return duct::Result<void>::Err(duct::ErrorCode::BackendFailure,
                                       "mock command list end failed",
                                       duct::ErrorSubsystem::Rendering);
    }
    return duct::Result<void>::Ok();
}

auto MockCommandList::BeginRendering(const duct::rhi::RenderingInfo&) -> duct::Result<void> {
    ++beginRenderingCount;
    if (beginRenderingCount == failRenderingPass && failBeginRendering) {
        return duct::Result<void>::Err(duct::ErrorCode::BackendFailure,
                                       "mock BeginRendering failed",
                                       duct::ErrorSubsystem::Rendering);
    }
    return duct::Result<void>::Ok();
}

auto MockCommandList::EndRendering() -> duct::Result<void> {
    ++endRenderingCount;
    if (beginRenderingCount == failRenderingPass && failEndRendering) {
        return duct::Result<void>::Err(duct::ErrorCode::BackendFailure, "mock EndRendering failed",
                                       duct::ErrorSubsystem::Rendering);
    }
    return duct::Result<void>::Ok();
}

auto MockCommandList::TransitionResources(std::span<const duct::rhi::ResourceBarrierDesc> barriers)
    -> duct::Result<void> {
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

auto MockCommandList::CopyBufferToTexture(duct::rhi::BufferHandle src, std::uint64_t srcOffset,
                                          std::uint32_t rowPitch, duct::rhi::TextureHandle dst,
                                          const duct::rhi::TextureCopyRegion& region)
    -> duct::Result<void> {
    bufferTextureCopies.push_back({src, srcOffset, rowPitch, dst, region});
    return duct::Result<void>::Ok();
}

auto MockCommandList::CopyTextureRegion(const duct::rhi::RenderingAttachmentTarget& source,
                                        duct::rhi::TextureHandle destination,
                                        const duct::rhi::TextureCopyRegion& region)
    -> duct::Result<void> {
    auto validation = duct::rhi::ValidateTextureCopyRegion(source, destination, region);
    if (validation.IsOk()) {
        recordedTextureCopies.push_back({source, destination, region});
    }
    return validation;
}

auto MockCommandList::CopyTextureToBuffer(duct::rhi::TextureHandle, duct::rhi::BufferHandle,
                                          std::uint32_t) -> duct::Result<void> {
    return duct::Result<void>::Ok();
}

auto MockCommandList::CopyBufferRegion(duct::rhi::BufferHandle src, std::uint64_t srcOffset,
                                       duct::rhi::BufferHandle dst, std::uint64_t dstOffset,
                                       std::uint64_t size) -> duct::Result<void> {
    recordedBufferCopies.push_back({src, srcOffset, dst, dstOffset, size});
    return duct::Result<void>::Ok();
}

auto MockCommandList::SetComputePipeline(duct::rhi::PipelineHandle) -> duct::Result<void> {
    return duct::Result<void>::Ok();
}

auto MockCommandList::SetComputeBindGroup(std::uint32_t, duct::rhi::PipelineHandle,
                                          duct::rhi::BindGroupHandle) -> duct::Result<void> {
    return duct::Result<void>::Ok();
}

auto MockCommandList::Dispatch(std::uint32_t x, std::uint32_t y, std::uint32_t z)
    -> duct::Result<void> {
    recordedDispatches.push_back({x, y, z});
    return duct::Result<void>::Ok();
}

auto MockCommandList::SetPipeline(duct::rhi::PipelineHandle) -> duct::Result<void> {
    return duct::Result<void>::Ok();
}

auto MockCommandList::SetViewport(const duct::rhi::Viewport&) -> duct::Result<void> {
    if (beginRenderingCount == failRenderingPass && failSetViewport) {
        return duct::Result<void>::Err(duct::ErrorCode::BackendFailure, "mock SetViewport failed",
                                       duct::ErrorSubsystem::Rendering);
    }
    return duct::Result<void>::Ok();
}

auto MockCommandList::SetScissor(const duct::rhi::ScissorRect&) -> duct::Result<void> {
    return duct::Result<void>::Ok();
}

auto MockCommandList::SetVertexBufferAt(std::uint32_t slot, duct::rhi::BufferHandle buffer,
                                        std::uint64_t offset) -> duct::Result<void> {
    recordedVertexStreams.push_back({slot, buffer, offset});
    return duct::Result<void>::Ok();
}

auto MockCommandList::SetIndexBuffer(duct::rhi::BufferHandle buffer, std::uint64_t offset)
    -> duct::Result<void> {
    return duct::rhi::ValidateIndexBufferBinding(buffer, offset);
}

auto MockCommandList::SetBindGroup(std::uint32_t slot, duct::rhi::PipelineHandle layout,
                                   duct::rhi::BindGroupHandle group) -> duct::Result<void> {
    recordedBindGroups.push_back(group);
    recordedBindGroupLayouts.push_back(layout);
    recordedBindGroupSlots.push_back(slot);
    return duct::Result<void>::Ok();
}

auto MockCommandList::Draw(std::uint32_t vertexCount, std::uint32_t instanceCount, std::uint32_t,
                           std::uint32_t) -> duct::Result<void> {
    if (vertexCount == 0 || instanceCount == 0) {
        return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                       "mock: draw count must be non-zero",
                                       duct::ErrorSubsystem::Rendering);
    }
    return duct::Result<void>::Ok();
}

auto MockCommandList::DrawIndexed(std::uint32_t indexCount, std::uint32_t instanceCount,
                                  std::uint32_t, std::int32_t, std::uint32_t)
    -> duct::Result<void> {
    if (beginRenderingCount == failRenderingPass && failDrawIndexed) {
        return duct::Result<void>::Err(duct::ErrorCode::BackendFailure, "mock DrawIndexed failed",
                                       duct::ErrorSubsystem::Rendering);
    }
    return duct::rhi::ValidateDrawIndexedArgs(indexCount, instanceCount);
}

auto MockCommandList::PushConstants(duct::rhi::PipelineHandle layout, duct::rhi::ShaderStageMask,
                                    std::uint32_t, std::span<const std::byte> bytes)
    -> duct::Result<void> {
    recordedPushConstantLayouts.push_back(layout);
    recordedPushConstants.emplace_back(bytes.begin(), bytes.end());
    return duct::Result<void>::Ok();
}

[[nodiscard]] auto MockMipExtent(std::uint32_t baseExtent, std::uint32_t mipLevel) noexcept
    -> std::uint32_t {
    return (std::max)(1u, baseExtent >> mipLevel);
}

[[nodiscard]] auto MockMipByteSize(const duct::rhi::TextureDesc& desc, std::uint32_t mipLevel,
                                   duct::rhi::TextureBlockLayout block) noexcept -> std::size_t {
    return block.RowBytes(MockMipExtent(desc.width, mipLevel)) *
           block.Rows(MockMipExtent(desc.height, mipLevel)) * MockMipExtent(desc.depth, mipLevel);
}

[[nodiscard]] auto MockTextureAllocationBytes(const duct::rhi::TextureDesc& desc)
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

[[nodiscard]] auto MockTextureStorageOffset(const duct::rhi::TextureDesc& desc,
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

[[nodiscard]] auto MockBufferTextureRequiredSize(const duct::rhi::BufferTextureCopyRegion& region,
                                                 duct::rhi::TextureBlockLayout block)
    -> duct::Result<std::uint64_t> {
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

void MockDevice::EnableTimestamps(double periodNs, std::uint32_t validBits) {
    featureProfile_.limits.timestampQueries = true;
    featureProfile_.limits.timestampPeriodNs = periodNs;
    featureProfile_.limits.timestampValidBits = validBits;
}

auto MockDevice::GetTimestampCapabilities(duct::rhi::GpuQueueClass queue) const noexcept
    -> duct::rhi::TimestampCapabilities {
    if (queue == duct::rhi::GpuQueueClass::Graphics) {
        auto caps = Device::GetTimestampCapabilities(queue);
        caps.calibrationAvailable = timestampClock.has_value();
        return caps;
    }
    return timestampCapabilities[duct::rhi::QueueIndex(queue)];
}

auto MockDevice::ReadTimestampClock(duct::rhi::GpuQueueClass queue)
    -> duct::Result<duct::rhi::TimestampClock> {
    if (timestampClockFailure)
        return duct::Result<duct::rhi::TimestampClock>::Err(duct::Error{*timestampClockFailure});
    const auto& clock = queue == duct::rhi::GpuQueueClass::Graphics
                            ? timestampClock
                            : queueClocks[duct::rhi::QueueIndex(queue)];
    if (clock)
        return duct::Result<duct::rhi::TimestampClock>::Ok(*clock);
    return duct::Result<duct::rhi::TimestampClock>::Err(duct::ErrorCode::InvalidData,
                                                        "mock device has no calibrated GPU clock",
                                                        duct::ErrorSubsystem::Rendering);
}

auto MockDevice::CreateTimestampQueryPool(const duct::rhi::TimestampQueryPoolDesc& desc)
    -> duct::Result<duct::rhi::TimestampQueryPoolHandle> {
    if (GetTimestampCapabilities(desc.queue).supported) {
        const auto lane = duct::rhi::QueueIndex(desc.queue);
        ++timestampPoolsCreated[lane];
        timestampPoolQueryCount = desc.count;
        return duct::Result<duct::rhi::TimestampQueryPoolHandle>::Ok(
            {static_cast<std::uint32_t>(lane), 1});
    }
    return duct::Result<duct::rhi::TimestampQueryPoolHandle>::Err(
        duct::ErrorCode::InvalidData, "mock device does not support timestamp queries",
        duct::ErrorSubsystem::Rendering);
}

void MockDevice::DestroyTimestampQueryPool(duct::rhi::TimestampQueryPoolHandle) noexcept {
    ++timestampDestroyedPools;
}

auto MockDevice::ReadTimestamps(duct::rhi::TimestampQueryPoolHandle pool, std::uint32_t,
                                std::uint32_t count, std::span<std::uint64_t> output)
    -> duct::Result<bool> {
    ++timestampReadCount;
    if (timestampReadFailure)
        return duct::Result<bool>::Err(duct::Error{*timestampReadFailure});
    const auto& ticks = pool.index == 0 ? timestampTicks : queueTicks[pool.index];
    if (ticks.size() < count)
        return duct::Result<bool>::Ok(false);
    std::copy_n(ticks.begin(), count, output.begin());
    return duct::Result<bool>::Ok(true);
}

MockDevice::MockDevice() {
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

[[nodiscard]] auto MockDevice::GetBackend() const noexcept -> duct::rhi::Backend {
    return featureProfile_.backend;
}

[[nodiscard]] auto MockDevice::GetFeatureProfile() const noexcept
    -> const duct::rhi::FeatureProfile& {
    return featureProfile_;
}

[[nodiscard]] auto MockDevice::GetValidationDiagnostics() const noexcept
    -> duct::rhi::ValidationDiagnosticsHandle {
    return {};
}

[[nodiscard]] bool MockDevice::IsDeviceLost() const noexcept {
    return deviceLostObservers_.HasDeviceLost();
}

void MockDevice::NotifyDeviceLost() {
    deviceLostObservers_.NotifyOnce(duct::rhi::DeviceLostInfo{});
}

[[nodiscard]] auto
MockDevice::RegisterDeviceLostObserver(duct::rhi::DeviceLostObserverCallback callback)
    -> duct::Result<duct::rhi::DeviceLostObserverId> {
    return deviceLostObservers_.Register(std::move(callback));
}

void MockDevice::UnregisterDeviceLostObserver(duct::rhi::DeviceLostObserverId id) noexcept {
    deviceLostObservers_.Unregister(id);
}

[[nodiscard]] auto MockDevice::GetPreferredDepthFormat() const noexcept -> duct::rhi::Format {
    return preferredDepthFormat_;
}

[[nodiscard]] auto MockDevice::QueryTextureFormatSupport(duct::rhi::Format format) const noexcept
    -> duct::rhi::TextureFormatSupport {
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

[[nodiscard]] auto MockDevice::IsDepthFormatSupported(duct::rhi::Format format) const noexcept
    -> bool {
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

void MockDevice::SetDepthFormatSupport(duct::rhi::Format preferred,
                                       std::vector<duct::rhi::Format> supported) {
    preferredDepthFormat_ = preferred;
    supportedDepthFormats_ = std::move(supported);
}

void MockDevice::SetDeviceLimits(duct::rhi::DeviceLimits limits) noexcept {
    featureProfile_.limits = limits;
}

void MockDevice::EnableIndexedMaterials() noexcept {
    const duct::rhi::IndexedTableReservation abi;
    featureProfile_.supportsIndexedMaterialTable = true;
    auto& limits = featureProfile_.limits;
    limits.indexedTableVersions = framesInFlight_;
    limits.maxIndexedFragmentSampledTextures = abi.sampledTextures;
    limits.maxIndexedFragmentSamplers = abi.samplers;
    limits.maxIndexedFragmentReadOnlyBuffers = 1;
    if (limits.maxStorageBufferRange == 0)
        limits.maxStorageBufferRange = abi.storageBufferBytes;
}

void MockDevice::SetBackend(duct::rhi::Backend backend) noexcept {
    featureProfile_.backend = backend;
}

void MockDevice::SetBufferDeviceAddressSupport(bool value) noexcept {
    featureProfile_.supportsBufferDeviceAddress = value;
}

void MockDevice::SetInlineRayQuerySupport(bool value) noexcept {
    featureProfile_.supportsInlineRayQuery = value;
}

void MockDevice::SetAccelerationStructureSupport(bool value) noexcept {
    featureProfile_.supportsAccelerationStructures = value;
}

void MockDevice::SetSparseTiledResourceSupport(bool value) noexcept {
    featureProfile_.supportsSparseTiledResources = value;
}

void MockDevice::SetTextureCompressionSupport(bool value) noexcept {
    featureProfile_.supportsTextureCompression = value;
}

void MockDevice::SetDefragRelocationSupport(bool value) noexcept {
    featureProfile_.supportsDefragRelocation = value;
}

void MockDevice::SetMemoryBudgetSupport(bool value) noexcept {
    featureProfile_.supportsMemoryBudget = value;
}

void MockDevice::SetMemoryBudgetSnapshot(duct::rhi::GpuMemoryBudgetSnapshot snapshot) {
    featureProfile_.supportsMemoryBudget = true;
    memoryBudgetSnapshot_ = std::move(snapshot);
}

void MockDevice::ClearMemoryBudgetSnapshot() noexcept {
    featureProfile_.supportsMemoryBudget = false;
    memoryBudgetSnapshot_.reset();
}

[[nodiscard]] auto
MockDevice::CreatePresentationTarget(const duct::platform::Window& window,
                                     const duct::rhi::PresentationTargetDesc& desc)
    -> duct::Result<duct::rhi::PresentationTargetHandle> {
    if (failNextCreatePresentationTarget_) {
        failNextCreatePresentationTarget_ = false;
        return duct::Result<duct::rhi::PresentationTargetHandle>::Err(
            duct::ErrorCode::BackendFailure, "mock: injected presentation target create failure",
            duct::ErrorSubsystem::Rendering);
    }
    if (desc.pacingRole == duct::rhi::PresentationPacingRole::PrimaryFramePacer) {
        return duct::Result<duct::rhi::PresentationTargetHandle>::Err(
            duct::ErrorCode::InvalidData, "mock: additional presentation target must be a follower",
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
                duct::ErrorCode::AlreadyExists, "mock: WindowId already owns a presentation target",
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

[[nodiscard]] auto
MockDevice::GetPresentationTargetInfo(duct::rhi::PresentationTargetHandle target) const
    -> duct::Result<duct::rhi::PresentationTargetInfo> {
    const auto* record = ResolvePresentationTarget(target);
    if (record == nullptr) {
        return duct::Result<duct::rhi::PresentationTargetInfo>::Err(
            duct::ErrorCode::InvalidData, "mock: stale presentation target",
            duct::ErrorSubsystem::Rendering);
    }
    return duct::Result<duct::rhi::PresentationTargetInfo>::Ok(record->info);
}

[[nodiscard]] auto
MockDevice::NotifyPresentationTargetExtentChanged(duct::rhi::PresentationTargetHandle target,
                                                  std::uint32_t width, std::uint32_t height)
    -> duct::Result<void> {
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
MockDevice::BeginPresentationBatch(std::span<const duct::rhi::PresentationTargetRequest> requests)
    -> duct::Result<duct::rhi::BeginPresentationBatchOutcome> {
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

[[nodiscard]] auto MockDevice::AbortPresentationBatch(duct::rhi::PresentationBatch&& batch)
    -> duct::Result<void> {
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

void MockDevice::WaitIdle() noexcept {
    ++waitIdleCount_;
    if (waitIdleReportsDeviceLost_) {
        waitIdleReportsDeviceLost_ = false;
        NotifyDeviceLost();
    }
}

[[nodiscard]] auto MockDevice::WaitForFrameCompletion(duct::rhi::FrameResourceContext context)
    -> duct::Result<void> {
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

[[nodiscard]] auto MockDevice::GetLastSubmittedGpuProgress() const noexcept
    -> duct::rhi::GpuProgressValue {
    return lastSubmittedGpuProgress_;
}

[[nodiscard]] auto MockDevice::GetCompletedGpuProgress() const noexcept
    -> duct::rhi::GpuProgressValue {
    return completedGpuProgress_;
}

[[nodiscard]] auto MockDevice::IssueCompletedRetirementToken(duct::rhi::GpuQueueClass,
                                                             const char* debugName)
    -> duct::Result<duct::rhi::GpuRetirementToken> {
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
    return duct::Result<duct::rhi::GpuRetirementToken>::Ok(
        GraphicsRetirementToken(progress, frameSerial_));
}

[[nodiscard]] auto
MockDevice::IsGpuProgressRetired(duct::rhi::GpuProgressValue value) const noexcept -> bool {
    return value.value <= completedGpuProgress_.value;
}

[[nodiscard]] auto MockDevice::CaptureResourceLeakReport() const -> duct::rhi::ResourceLeakReport {
    duct::rhi::ResourceLeakReport report;
    for (std::uint32_t index = 1; index < accelerationStructures_.size(); ++index) {
        const auto& record = accelerationStructures_[index];
        if (!record.destroyed) {
            report.committedResources.push_back({.owner = "RHI",
                                                 .handleKind = "AccelerationStructure",
                                                 .bytes = record.desc.sizeBytes,
                                                 .handleIndex = index,
                                                 .handleGeneration = 1});
        }
    }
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
            .debugName = backing.desc.debugName == nullptr ? std::string{}
                                                           : std::string(backing.desc.debugName),
            .bytes = backing.desc.size,
            .handleIndex = index,
            .handleGeneration = 1,
        });
    }
    return report;
}

[[nodiscard]] auto MockDevice::CaptureDescriptorHeapDiagnostics() const
    -> duct::rhi::DescriptorHeapDiagnostics {
    duct::rhi::DescriptorHeapDiagnostics diagnostics;
    diagnostics.diagnostic = "mock RHI device does not emulate fixed descriptor heap diagnostics";
    return diagnostics;
}

[[nodiscard]] auto MockDevice::CaptureMemoryBudget() const -> duct::rhi::GpuMemoryBudgetSnapshot {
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

[[nodiscard]] auto MockDevice::GetFrameResourceContext() const
    -> duct::Result<duct::rhi::FrameResourceContext> {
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

[[nodiscard]] auto MockDevice::BeginCommandList() -> duct::Result<duct::rhi::CommandList*> {
    if (failNextBeginCommandList_) {
        failNextBeginCommandList_ = false;
        return duct::Result<duct::rhi::CommandList*>::Err(duct::ErrorCode::BackendFailure,
                                                          "mock begin command list failed",
                                                          duct::ErrorSubsystem::Rendering);
    }
    if (!frameInProgress_) {
        return duct::Result<duct::rhi::CommandList*>::Err(
            duct::ErrorCode::InvalidData, "mock: BeginCommandList called outside of active frame",
            duct::ErrorSubsystem::Rendering);
    }
    return duct::Result<duct::rhi::CommandList*>::Ok(&commandList_);
}

[[nodiscard]] auto MockDevice::CreateBuffer(const duct::rhi::BufferDesc& desc)
    -> duct::Result<duct::rhi::BufferHandle> {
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

auto MockDevice::IsBufferReleased(duct::rhi::BufferHandle handle) const noexcept -> bool {
    return handle.IsValid() && handle.index < buffers_.size() && buffers_[handle.index].destroyed;
}

void MockDevice::DestroyBuffer(duct::rhi::BufferHandle handle) noexcept {
    if (handle.IsValid() && handle.index < buffers_.size()) {
        buffers_[handle.index].destroyed = true;
        ++buffers_[handle.index].destroyCount;
    }
}

[[nodiscard]] auto MockDevice::GetPlacedBufferRequirements(const duct::rhi::BufferDesc& desc,
                                                           duct::rhi::GpuMemoryDomain domain) const
    -> duct::Result<duct::rhi::PlacedResourceRequirements> {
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

[[nodiscard]] auto MockDevice::GetPlacedTextureRequirements(const duct::rhi::TextureDesc& desc,
                                                            duct::rhi::GpuMemoryDomain domain) const
    -> duct::Result<duct::rhi::PlacedResourceRequirements> {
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

[[nodiscard]] auto MockDevice::MergePlacedRequirements(
    std::span<const duct::rhi::PlacedResourceRequirements> requirements) const
    -> duct::Result<duct::rhi::MergedBackingRequirement> {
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
        mergedBackingAlignment = (std::max)(mergedBackingAlignment, member.backingBlockAlignment);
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
        .allowedKinds = kind,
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

[[nodiscard]] auto MockDevice::AllocateBackingBlock(const duct::rhi::BackingBlockDesc& desc)
    -> duct::Result<duct::rhi::BackingBlockHandle> {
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
        return duct::Result<duct::rhi::BackingBlockHandle>::Err(std::move(validation).TakeError());
    }

    const std::uint32_t index = nextBackingBlockIndex_++;
    if (index >= backingBlocks_.size()) {
        backingBlocks_.resize(index + 1);
    }
    backingBlocks_[index] = MockBackingBlock{.desc = desc, .released = false};
    return duct::Result<duct::rhi::BackingBlockHandle>::Ok(duct::rhi::BackingBlockHandle(index, 1));
}

void MockDevice::ReleaseBackingBlock(duct::rhi::BackingBlockHandle handle) noexcept {
    if (handle.IsValid() && handle.index < backingBlocks_.size()) {
        backingBlocks_[handle.index].released = true;
    }
}

auto MockDevice::IsBackingBlockReleased(duct::rhi::BackingBlockHandle handle) const noexcept
    -> bool {
    return handle.IsValid() && handle.index < backingBlocks_.size() &&
           backingBlocks_[handle.index].released;
}

[[nodiscard]] auto MockDevice::CreatePlacedBuffer(const duct::rhi::PlacedBufferDesc& desc)
    -> duct::Result<duct::rhi::BufferHandle> {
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
        requirements.Unwrap(), duct::rhi::PlacedResourceKind::Buffer, "mock CreatePlacedBuffer");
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

[[nodiscard]] auto MockDevice::CreatePlacedTexture(const duct::rhi::PlacedTextureDesc& desc)
    -> duct::Result<duct::rhi::TextureHandle> {
    ++createPlacedTextureCount_;
    placedTextureDescs_.push_back(desc);
    lastPlacedTextureDesc_ = desc;
    if (failNextCreatePlacedTexture_) {
        failNextCreatePlacedTexture_ = false;
        return duct::Result<duct::rhi::TextureHandle>::Err(duct::ErrorCode::InvalidData,
                                                           "mock: create placed texture failure",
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
        requirements.Unwrap(), duct::rhi::PlacedResourceKind::Texture, "mock CreatePlacedTexture");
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

[[nodiscard]] auto MockDevice::GetBufferInfo(duct::rhi::BufferHandle handle) const
    -> duct::Result<duct::rhi::BufferInfo> {
    if (!handle.IsValid() || handle.index >= buffers_.size() || buffers_[handle.index].destroyed) {
        return duct::Result<duct::rhi::BufferInfo>::Err(duct::ErrorCode::InvalidData,
                                                        "mock: invalid or destroyed buffer",
                                                        duct::ErrorSubsystem::Rendering);
    }
    const auto& buffer = buffers_[handle.index];
    return duct::Result<duct::rhi::BufferInfo>::Ok(
        duct::rhi::BufferInfo{buffer.desc.size, buffer.desc.usage, buffer.desc.memoryUsage});
}

[[nodiscard]] auto MockDevice::WriteBuffer(duct::rhi::BufferHandle handle, std::uint64_t offset,
                                           std::span<const std::byte> data) -> duct::Result<void> {
    ++writeCount_;
    if (failNextWriteBuffer_) {
        failNextWriteBuffer_ = false;
        return duct::Result<void>::Err(duct::ErrorCode::InvalidData, "mock: write buffer failure",
                                       duct::ErrorSubsystem::Rendering);
    }
    if (failWriteOnCall_ > 0 && writeCount_ == failWriteOnCall_) {
        return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                       "mock: write buffer failure on call",
                                       duct::ErrorSubsystem::Rendering);
    }
    if (!handle.IsValid() || handle.index >= buffers_.size() || buffers_[handle.index].destroyed) {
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

[[nodiscard]] auto MockDevice::CopyBuffer(duct::rhi::BufferHandle src, duct::rhi::BufferHandle dst,
                                          std::uint64_t srcOffset, std::uint64_t dstOffset,
                                          std::uint64_t size) -> duct::Result<void> {
    ++copyCount_;
    if (failNextCopyBuffer_) {
        failNextCopyBuffer_ = false;
        return duct::Result<void>::Err(duct::ErrorCode::InvalidData, "mock: copy buffer failure",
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

[[nodiscard]] auto MockDevice::CopyBufferToTexture(duct::rhi::BufferHandle src,
                                                   duct::rhi::TextureHandle dst,
                                                   const duct::rhi::BufferTextureCopyRegion& region)
    -> duct::Result<void> {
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
    if (block.bytesPerBlock == 0 || duct::rhi::IsDepthFormat(texture.desc.format)) {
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
    const auto dstSlice =
        dstRowStride * block.Rows(MockMipExtent(texture.desc.height, region.subresource.mipLevel));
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
                        srcStorage.data() + region.bufferOffset + z * srcSlice + row * srcRowStride,
                        rowCopyBytes);
        }
    }
    return duct::Result<void>::Ok();
}

[[nodiscard]] auto
MockDevice::ExecuteBlockingCopyBatch(std::span<const duct::rhi::BlockingCopyCommand> commands)
    -> duct::Result<duct::rhi::BlockingCopyBatchCompletion> {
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

[[nodiscard]] auto MockDevice::ReadBuffer(duct::rhi::BufferHandle handle, std::uint64_t offset,
                                          std::span<std::byte> dst) -> duct::Result<void> {
    ++readCount_;
    if (failNextReadBuffer_) {
        failNextReadBuffer_ = false;
        return duct::Result<void>::Err(duct::ErrorCode::BackendFailure, "mock: read buffer failure",
                                       duct::ErrorSubsystem::Rendering);
    }
    if (deviceLostObservers_.HasDeviceLost()) {
        return duct::Result<void>::Err(duct::ErrorCode::DeviceLost, "mock: ReadBuffer device lost",
                                       duct::ErrorSubsystem::Rendering);
    }
    if (!handle.IsValid() || handle.index >= buffers_.size() || buffers_[handle.index].destroyed) {
        return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                       "mock: invalid or destroyed buffer",
                                       duct::ErrorSubsystem::Rendering);
    }
    const auto& buffer = buffers_[handle.index];
    if (buffer.desc.memoryUsage != duct::rhi::MemoryUsage::GpuToCpu) {
        return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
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

[[nodiscard]] auto MockDevice::ReadCompletedBuffer(duct::rhi::BufferHandle handle,
                                                   std::uint64_t offset, std::span<std::byte> dst,
                                                   const duct::rhi::GpuRetirementToken& token)
    -> duct::Result<void> {
    if (!token.IsValid() || !IsFrontierRetired(token.frontier))
        return duct::Result<void>::Err(duct::ErrorCode::InvalidState,
                                       "mock: readback submission is not retired",
                                       duct::ErrorSubsystem::Rendering);
    return ReadBuffer(handle, offset, dst);
}

[[nodiscard]] auto MockDevice::CopyTextureToBuffer(duct::rhi::TextureHandle src,
                                                   duct::rhi::BufferHandle dst,
                                                   const duct::rhi::BufferTextureCopyRegion& region)
    -> duct::Result<void> {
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
    const bool depth = duct::rhi::IsDepthFormat(texture.desc.format);
    if (!depth && region.bufferRowLength != 0 && region.bufferRowLength != region.width) {
        return duct::Result<void>::Err(
            duct::ErrorCode::InvalidData,
            "mock: CopyTextureToBuffer v0 tightly-packed only; bufferRowLength must be 0 "
            "or equal width",
            duct::ErrorSubsystem::Rendering);
    }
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
    if (depth &&
        (texture.desc.dimension != duct::rhi::TextureDimension::Texture2D ||
         texture.desc.samples != 1 || buffer.desc.memoryUsage != duct::rhi::MemoryUsage::GpuToCpu ||
         region.subresource.mipLevel >= texture.desc.mipLevels ||
         region.width != MockMipExtent(texture.desc.width, region.subresource.mipLevel) ||
         region.height != MockMipExtent(texture.desc.height, region.subresource.mipLevel)))
        return duct::Result<void>::Err(
            duct::ErrorCode::InvalidData,
            "mock: depth readback requires a full subresource and readback buffer",
            duct::ErrorSubsystem::Rendering);
    const auto rowCopyBytes = block.RowBytes(region.width);
    const auto dstRowStride =
        block.RowBytes(region.bufferRowLength ? region.bufferRowLength : region.width);
    auto srcOffsetResult = MockTextureStorageOffset(texture.desc, region, block);
    if (srcOffsetResult.IsErr()) {
        return duct::Result<void>::Err(std::move(srcOffsetResult).TakeError());
    }
    const auto srcOffset = srcOffsetResult.Unwrap();
    const auto srcRowStride =
        block.RowBytes(MockMipExtent(texture.desc.width, region.subresource.mipLevel));
    const auto requiredSourceBytes = (block.Rows(region.height) - 1U) * srcRowStride + rowCopyBytes;
    if (srcOffset > texture.storage.size() ||
        requiredSourceBytes > texture.storage.size() - srcOffset) {
        return duct::Result<void>::Err(
            duct::ErrorCode::InvalidData,
            "mock: src texture has no uploaded data covering the copy region",
            duct::ErrorSubsystem::Rendering);
    }
    if (region.bufferOffset > buffer.storage.size() ||
        rowCopyBytes > buffer.storage.size() - region.bufferOffset ||
        block.Rows(region.height) - 1 >
            (buffer.storage.size() - region.bufferOffset - rowCopyBytes) / dstRowStride) {
        return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                       "mock: copy texture to buffer bounds",
                                       duct::ErrorSubsystem::Rendering);
    }

    for (std::uint32_t row = 0; row < block.Rows(region.height); ++row) {
        std::memcpy(buffer.storage.data() + static_cast<std::size_t>(region.bufferOffset) +
                        row * dstRowStride,
                    texture.storage.data() + srcOffset + row * srcRowStride, dstRowStride);
    }
    return duct::Result<void>::Ok();
}

[[nodiscard]] auto MockDevice::CreateTexture(const duct::rhi::TextureDesc& desc)
    -> duct::Result<duct::rhi::TextureHandle> {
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

void MockDevice::DestroyTexture(duct::rhi::TextureHandle handle) noexcept {
    if (handle.IsValid() && handle.index < textures_.size()) {
        textures_[handle.index].destroyed = true;
        ++textures_[handle.index].destroyCount;
    }
}

auto MockDevice::IsTextureReleased(duct::rhi::TextureHandle handle) const noexcept -> bool {
    return handle.IsValid() && handle.index < textures_.size() && textures_[handle.index].destroyed;
}

[[nodiscard]] auto MockDevice::GetTextureInfo(duct::rhi::TextureHandle handle) const
    -> duct::Result<duct::rhi::TextureInfo> {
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

[[nodiscard]] auto MockDevice::CreateSampler(const duct::rhi::SamplerDesc& desc)
    -> duct::Result<duct::rhi::SamplerHandle> {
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

void MockDevice::DestroySampler(duct::rhi::SamplerHandle handle) noexcept {
    if (handle.IsValid() && handle.index < samplers_.size()) {
        samplers_[handle.index].destroyed = true;
    }
}

[[nodiscard]] auto MockDevice::CreateBindGroupLayout(const duct::rhi::BindGroupLayoutDesc& desc)
    -> duct::Result<duct::rhi::BindGroupLayoutHandle> {
    auto validation = duct::rhi::Validate(desc);
    if (validation.IsErr()) {
        return duct::Result<duct::rhi::BindGroupLayoutHandle>::Err(
            std::move(validation).TakeError());
    }
    const std::uint32_t index = nextLayoutIndex_++;
    if (index >= layouts_.size()) {
        layouts_.resize(index + 1);
    }
    layouts_[index] = MockBindGroupLayout{
        std::vector<duct::rhi::BindGroupLayoutEntry>(desc.bindings.begin(), desc.bindings.end()),
        false, desc.mode};
    return duct::Result<duct::rhi::BindGroupLayoutHandle>::Ok(
        duct::rhi::BindGroupLayoutHandle(index, 1));
}

void MockDevice::DestroyBindGroupLayout(duct::rhi::BindGroupLayoutHandle handle) noexcept {
    if (handle.IsValid() && handle.index < layouts_.size()) {
        layouts_[handle.index].destroyed = true;
    }
}

[[nodiscard]] auto MockDevice::AllocateBindGroup(duct::rhi::BindGroupLayoutHandle layout)
    -> duct::Result<duct::rhi::BindGroupHandle> {
    if (!layout.IsValid() || layout.index >= layouts_.size() || layouts_[layout.index].destroyed ||
        layouts_[layout.index].mode != duct::rhi::DescriptorLayoutMode::Conventional) {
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

auto MockDevice::AllocateIndexedBindGroup(duct::rhi::BindGroupLayoutHandle layout,
                                          std::uint32_t version)
    -> duct::Result<duct::rhi::BindGroupHandle> {
    using namespace duct;
    using namespace rhi;
    if (!featureProfile_.supportsIndexedMaterialTable ||
        version >= featureProfile_.limits.indexedTableVersions || !layout.IsValid() ||
        layout.index >= layouts_.size() || layouts_[layout.index].destroyed ||
        layouts_[layout.index].mode != DescriptorLayoutMode::Indexed ||
        std::ranges::any_of(bindGroups_, [version](const auto& group) {
            return !group.freed && group.version == version;
        }))
        return Result<BindGroupHandle>::Err(ErrorCode::InvalidData,
                                            "mock: invalid or already allocated indexed version",
                                            ErrorSubsystem::Rendering);
    const auto index = nextBindGroupIndex_++;
    if (index >= bindGroups_.size())
        bindGroups_.resize(index + 1);
    bindGroups_[index] = {.layout = layout, .version = version};
    return Result<BindGroupHandle>::Ok(BindGroupHandle(index, 1));
}

auto MockDevice::SetIndexedBindGroupPublished(duct::rhi::BindGroupHandle group, bool published)
    -> duct::Result<void> {
    if (!group.IsValid() || group.index >= bindGroups_.size() || bindGroups_[group.index].freed ||
        !bindGroups_[group.index].version ||
        (published && std::ranges::none_of(bindGroups_[group.index].writes,
                                           [](const auto& write) { return write.binding == 0; })))
        return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                       "mock: indexed bind group is not initialized",
                                       duct::ErrorSubsystem::Rendering);
    bindGroups_[group.index].published = published;
    return duct::Result<void>::Ok();
}

void MockDevice::FreeBindGroup(duct::rhi::BindGroupHandle set) noexcept {
    if (set.IsValid() && set.index < bindGroups_.size()) {
        bindGroups_[set.index].freed = true;
    }
}

[[nodiscard]] auto MockDevice::UpdateBindGroup(std::span<const duct::rhi::BindGroupWrite> writes)
    -> duct::Result<void> {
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
            return duct::Result<void>::Err(duct::ErrorCode::InvalidData, "mock: invalid bind group",
                                           duct::ErrorSubsystem::Rendering);
        }
        const auto& bindGroup = bindGroups_[write.bindGroup.index];
        if (bindGroup.published)
            return duct::Result<void>::Err(duct::ErrorCode::InvalidState,
                                           "mock: cannot update published indexed bind group",
                                           duct::ErrorSubsystem::Rendering);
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
        auto payload = duct::rhi::ValidatePayload(write);
        if (payload.IsErr())
            return payload;

        switch (binding->type) {
        case duct::rhi::BindingType::SampledTexture: {
            auto info = GetTextureInfo(write.sampledTexture.texture);
            if (info.IsErr())
                return duct::Result<void>::Err(std::move(info).TakeError());
            auto view = duct::rhi::ValidateSampledView(info.Unwrap(), binding->sampledView);
            if (view.IsErr())
                return view;
            break;
        }
        case duct::rhi::BindingType::Sampler: {
            const auto s = write.sampler.sampler;
            if (!s.IsValid() || s.index >= samplers_.size() || samplers_[s.index].destroyed ||
                samplers_[s.index].desc.enableCompare)
                return duct::Result<void>::Err(
                    duct::ErrorCode::InvalidData,
                    "mock: indexed sampler must be live and non-comparison",
                    duct::ErrorSubsystem::Rendering);
            break;
        }
        case duct::rhi::BindingType::UniformBuffer: {
            if (!write.buffer.buffer.IsValid() || write.buffer.buffer.index >= buffers_.size() ||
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
            if (!write.image.texture.IsValid() || write.image.texture.index >= textures_.size() ||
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
            if (!write.image.sampler.IsValid() || write.image.sampler.index >= samplers_.size() ||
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

[[nodiscard]] auto MockDevice::CreateShaderModule(const duct::rhi::ShaderModuleDesc& desc)
    -> duct::Result<duct::rhi::ShaderHandle> {
    auto validation = duct::rhi::Validate(desc);
    if (validation.IsErr()) {
        return duct::Result<duct::rhi::ShaderHandle>::Err(std::move(validation).TakeError());
    }
    if (featureProfile_.backend == duct::rhi::Backend::Vulkan &&
        desc.format != duct::rhi::ShaderBytecodeFormat::Spirv) {
        return duct::Result<duct::rhi::ShaderHandle>::Err(
            duct::ErrorCode::InvalidData, "mock: Vulkan backend requires SPIR-V shader bytecode",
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

void MockDevice::DestroyShaderModule(duct::rhi::ShaderHandle handle) noexcept {
    if (handle.IsValid() && handle.index < shaders_.size()) {
        ++shaders_[handle.index].destroyCount;
    }
}

[[nodiscard]] auto MockDevice::CreatePipelineLayout(const duct::rhi::PipelineLayoutDesc& desc)
    -> duct::Result<duct::rhi::PipelineHandle> {
    const std::uint32_t index = nextPipelineIndex_++;
    if (index >= pipelines_.size()) {
        pipelines_.resize(index + 1);
    }
    pipelines_[index] =
        MockPipeline{.groupLayouts = {desc.bindGroupLayouts.begin(), desc.bindGroupLayouts.end()},
                     .name = desc.debugName ? desc.debugName : ""};
    return duct::Result<duct::rhi::PipelineHandle>::Ok(duct::rhi::PipelineHandle(index, 1));
}

void MockDevice::DestroyPipelineLayout(duct::rhi::PipelineHandle handle) noexcept {
    if (handle.IsValid() && handle.index < pipelines_.size()) {
        ++pipelines_[handle.index].destroyCount;
    }
}

[[nodiscard]] auto MockDevice::CreateGraphicsPipeline(const duct::rhi::GraphicsPipelineDesc& desc)
    -> duct::Result<duct::rhi::PipelineHandle> {
    if (graphicsPipelineFormats_.size() + 1 == failingGraphicsPipelineCreate_) {
        failingGraphicsPipelineCreate_ = 0;
        return duct::Result<duct::rhi::PipelineHandle>::Err(
            duct::ErrorCode::BackendFailure, "mock graphics pipeline creation failed",
            duct::ErrorSubsystem::Rendering);
    }
    graphicsPipelineFormats_.push_back(desc.colorAttachmentFormat);
    const std::uint32_t index = nextPipelineIndex_++;
    if (index >= pipelines_.size()) {
        pipelines_.resize(index + 1);
    }
    pipelines_[index] = MockPipeline{};
    return duct::Result<duct::rhi::PipelineHandle>::Ok(duct::rhi::PipelineHandle(index, 1));
}

void MockDevice::DestroyGraphicsPipeline(duct::rhi::PipelineHandle handle) noexcept {
    if (handle.IsValid() && handle.index < pipelines_.size()) {
        ++pipelines_[handle.index].destroyCount;
    }
}

[[nodiscard]] auto MockDevice::CreateComputePipeline(const duct::rhi::ComputePipelineDesc&)
    -> duct::Result<duct::rhi::PipelineHandle> {
    // This mock tracks pipeline lifetime, not shader execution. Use its common handle pool.
    return CreatePipelineLayout({});
}

void MockDevice::DestroyComputePipeline(duct::rhi::PipelineHandle handle) noexcept {
    DestroyPipelineLayout(handle);
}

auto MockDevice::QueryAccelerationStructureBuildSizes(
    const duct::rhi::AccelerationStructureBuildInputs& inputs) const
    -> duct::Result<duct::rhi::AccelerationStructureBuildSizes> {
    using namespace duct;
    using R = Result<rhi::AccelerationStructureBuildSizes>;
    if (!featureProfile_.supportsAccelerationStructures)
        return R::Err(ErrorCode::InvalidData, "Mock device has no acceleration structures",
                      ErrorSubsystem::Rendering);
    auto valid = rhi::ValidateAccelerationStructureBuildInputs(
        inputs, featureProfile_.limits, [this](auto buffer) { return GetBufferInfo(buffer); },
        true);
    if (valid.IsErr())
        return R::Err(std::move(valid).TakeError());
    return R::Ok({.resultBytes = 1024, .scratchBytes = 512});
}

auto MockDevice::WriteAccelerationStructureInstances(
    duct::rhi::BufferHandle buffer, std::uint64_t offset,
    std::span<const duct::rhi::AccelerationStructureInstance> instances) -> duct::Result<void> {
    using namespace duct;
    for (const auto& instance : instances) {
        auto info = GetAccelerationStructureInfo(instance.blas);
        if (info.IsErr())
            return Result<void>::Err(std::move(info).TakeError());
        if (info.Unwrap().kind != rhi::AccelerationStructureKind::BottomLevel)
            return Result<void>::Err(ErrorCode::InvalidData, "Instance must reference a BLAS",
                                     ErrorSubsystem::Rendering);
    }
    // Mock commands do not execute an AS build; exercise the native input buffer extent.
    return WriteBuffer(
        buffer, offset,
        std::vector<std::byte>(instances.size() * rhi::kAccelerationStructureInstanceBytes));
}

[[nodiscard]] auto
MockDevice::CreateAccelerationStructure(const duct::rhi::AccelerationStructureDesc& desc)
    -> duct::Result<duct::rhi::AccelerationStructureHandle> {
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

void MockDevice::DestroyAccelerationStructure(
    duct::rhi::AccelerationStructureHandle handle) noexcept {
    if (handle.IsValid() && handle.index < accelerationStructures_.size()) {
        accelerationStructures_[handle.index].destroyed = true;
    }
}

[[nodiscard]] auto
MockDevice::GetAccelerationStructureInfo(duct::rhi::AccelerationStructureHandle handle) const
    -> duct::Result<duct::rhi::AccelerationStructureInfo> {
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

[[nodiscard]] auto MockDevice::SubmitAndPresent(duct::rhi::PresentationBatch&& batch,
                                                duct::rhi::CommandList&)
    -> duct::Result<duct::rhi::SubmitPresentationBatchOutcome> {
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

[[nodiscard]] auto MockDevice::ReleasePresentationTarget(duct::rhi::PresentationTargetHandle target)
    -> duct::Result<duct::rhi::PresentationTargetRetirementTicket> {
    if (failNextReleasePresentationTarget_) {
        failNextReleasePresentationTarget_ = false;
        return duct::Result<duct::rhi::PresentationTargetRetirementTicket>::Err(
            duct::ErrorCode::BackendFailure, "mock: injected presentation target release failure",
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

[[nodiscard]] auto
MockDevice::ServicePresentationRetirements(duct::rhi::PresentationRetirementServiceMode)
    -> duct::Result<duct::rhi::PresentationRetirementServiceResult> {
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
MockDevice::IsPresentationTargetRetired(duct::rhi::PresentationTargetRetirementTicket ticket) const
    -> duct::Result<bool> {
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
    return duct::Result<bool>::Err(duct::ErrorCode::InvalidData, "mock: unknown retirement ticket",
                                   duct::ErrorSubsystem::Rendering);
}

[[nodiscard]] auto MockDevice::GetDestroyedCount() const -> std::size_t {
    std::size_t count = 0;
    for (std::size_t i = 1; i < buffers_.size(); ++i) {
        if (buffers_[i].destroyed) {
            ++count;
        }
    }
    return count;
}

[[nodiscard]] auto MockDevice::GetLastAllocatedBindGroup() const -> duct::rhi::BindGroupHandle {
    if (nextBindGroupIndex_ <= 1U) {
        return {};
    }
    return duct::rhi::BindGroupHandle(nextBindGroupIndex_ - 1U, 1);
}

void MockDevice::ResizePrimaryOnNextAcquireForTest(std::uint32_t width,
                                                   std::uint32_t height) noexcept {
    primaryExtentOnNextAcquire_ = std::array{width, height};
}

void MockDevice::SetForcedInactiveBatchForTest(
    std::vector<duct::rhi::UnavailablePresentationTarget> unavailable,
    std::vector<duct::rhi::FailedPresentationTargetAcquire> failed) {
    forcedInactiveOutcome_ = duct::rhi::PresentationBatchInactive{
        .unavailable = std::move(unavailable),
        .failed = std::move(failed),
    };
}

[[nodiscard]] auto MockDevice::AddSupplementalPresentationTargetForTest(
    duct::platform::WindowId windowId, std::uint32_t width, std::uint32_t height,
    duct::rhi::Format format) -> duct::rhi::PresentationTargetHandle {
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

void MockDevice::SetTargetPresentBehaviorForTest(duct::rhi::PresentationTargetHandle target,
                                                 MockTargetPresentBehavior behavior) {
    auto* record = ResolvePresentationTarget(target);
    assert(record != nullptr);
    record->submitBehavior = behavior;
}

void MockDevice::SetPlacedResourceCompatibilityMask(std::uint32_t mask) {
    bufferMaskProvider_ = [mask](const duct::rhi::BufferDesc&, duct::rhi::GpuMemoryDomain) {
        return mask;
    };
    textureMaskProvider_ = [mask](const duct::rhi::TextureDesc&, duct::rhi::GpuMemoryDomain) {
        return mask;
    };
}

void MockDevice::SetFrameConfig(std::uint32_t framesInFlight, std::uint32_t currentFrameSlot) {
    framesInFlight_ = framesInFlight;
    currentFrameSlot_ = currentFrameSlot;
}

[[nodiscard]] auto MockDevice::BeginPrimaryPresentationBatchForTest()
    -> duct::Result<duct::rhi::PresentationBatchActive> {
    const duct::rhi::PresentationTargetRequest request{
        .target = PrimaryPresentationTarget(),
    };
    auto begin = BeginPresentationBatch(std::span{&request, 1U});
    if (begin.IsErr()) {
        return duct::Result<duct::rhi::PresentationBatchActive>::Err(std::move(begin).TakeError());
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

void MockDevice::MarkSubmittedGpuProgressForTest(duct::rhi::GpuProgressValue value) noexcept {
    lastSubmittedGpuProgress_ = value;
    if (value.value > gpuProgressCounter_) {
        gpuProgressCounter_ = value.value;
    }
}

void MockDevice::SetPrimaryPresentationTarget(std::uint32_t width, std::uint32_t height,
                                              duct::rhi::Format format,
                                              duct::platform::WindowId windowId) noexcept {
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

[[nodiscard]] auto
MockDevice::ResolvePresentationTarget(duct::rhi::PresentationTargetHandle target) noexcept
    -> MockPresentationTargetRecord* {
    if (!target.IsValid() || target.index >= presentationTargets_.size()) {
        return nullptr;
    }
    auto& record = presentationTargets_[target.index];
    return record.live && record.generation == target.generation ? &record : nullptr;
}

[[nodiscard]] auto
MockDevice::ResolvePresentationTarget(duct::rhi::PresentationTargetHandle target) const noexcept
    -> const MockPresentationTargetRecord* {
    if (!target.IsValid() || target.index >= presentationTargets_.size()) {
        return nullptr;
    }
    const auto& record = presentationTargets_[target.index];
    return record.live && record.generation == target.generation ? &record : nullptr;
}

[[nodiscard]] auto
MockDevice::FindBindingEntry(const std::vector<duct::rhi::BindGroupLayoutEntry>& bindings,
                             std::uint32_t binding) noexcept
    -> const duct::rhi::BindGroupLayoutEntry* {
    for (const auto& entry : bindings) {
        if (entry.binding == binding) {
            return &entry;
        }
    }
    return nullptr;
}

[[nodiscard]] auto CreateMockMaterialBindGroupLayout(MockDevice& device)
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

[[nodiscard]] auto CreateMockSampledTexture(MockDevice& device) -> duct::rhi::TextureHandle {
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
