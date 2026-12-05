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

#include <array>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <utility>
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
    std::uint32_t destroyCount = 0;
};

struct MockPipeline {
    std::uint32_t destroyCount = 0;
    std::vector<duct::rhi::BindGroupLayoutHandle> groupLayouts;
    std::string name;
};

class MockCommandList final : public duct::rhi::CommandList {
  public:
    auto ResetTimestamps(duct::rhi::TimestampQueryPoolHandle, std::uint32_t, std::uint32_t)
        -> duct::Result<void> override;
    auto WriteTimestamp(duct::rhi::TimestampQueryPoolHandle, std::uint32_t)
        -> duct::Result<void> override;
    auto ResolveTimestamps(duct::rhi::TimestampQueryPoolHandle, std::uint32_t, std::uint32_t)
        -> duct::Result<void> override;
    auto Begin() -> duct::Result<void> override;
    auto End() -> duct::Result<void> override;
    void SetFailNextBegin(bool value) noexcept { failNextBegin_ = value; }
    void SetFailNextEnd(bool value) noexcept { failNextEnd_ = value; }
    auto BeginRendering(const duct::rhi::RenderingInfo&) -> duct::Result<void> override;
    auto EndRendering() -> duct::Result<void> override;
    std::uint32_t beginRenderingCount = 0;
    std::uint32_t endRenderingCount = 0;
    std::uint32_t failRenderingPass = 0;
    bool failBeginRendering = false;
    bool failEndRendering = false;
    bool failSetViewport = false;
    bool failDrawIndexed = false;
    auto TransitionResources(std::span<const duct::rhi::ResourceBarrierDesc> barriers)
        -> duct::Result<void> override;
    auto CopyBufferToTexture(duct::rhi::BufferHandle src, std::uint64_t srcOffset,
                             std::uint32_t rowPitch, duct::rhi::TextureHandle dst,
                             const duct::rhi::TextureCopyRegion& region)
        -> duct::Result<void> override;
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
        -> duct::Result<void> override;
    auto CopyTextureToBuffer(duct::rhi::TextureHandle, duct::rhi::BufferHandle, std::uint32_t)
        -> duct::Result<void> override;
    auto CopyBufferRegion(duct::rhi::BufferHandle src, std::uint64_t srcOffset,
                          duct::rhi::BufferHandle dst, std::uint64_t dstOffset, std::uint64_t size)
        -> duct::Result<void> override;
    auto SetComputePipeline(duct::rhi::PipelineHandle) -> duct::Result<void> override;
    auto SetComputeBindGroup(std::uint32_t, duct::rhi::PipelineHandle, duct::rhi::BindGroupHandle)
        -> duct::Result<void> override;
    auto Dispatch(std::uint32_t x, std::uint32_t y, std::uint32_t z) -> duct::Result<void> override;
    struct RecordedBufferCopy {
        duct::rhi::BufferHandle src;
        std::uint64_t srcOffset;
        duct::rhi::BufferHandle dst;
        std::uint64_t dstOffset;
        std::uint64_t size;
    };
    std::vector<RecordedBufferCopy> recordedBufferCopies;
    std::vector<std::array<std::uint32_t, 3>> recordedDispatches;
    auto SetPipeline(duct::rhi::PipelineHandle) -> duct::Result<void> override;
    auto SetViewport(const duct::rhi::Viewport&) -> duct::Result<void> override;
    auto SetScissor(const duct::rhi::ScissorRect&) -> duct::Result<void> override;
    struct RecordedVertexStream {
        std::uint32_t slot;
        duct::rhi::BufferHandle buffer;
        std::uint64_t offset;
    };
    std::vector<RecordedVertexStream> recordedVertexStreams;
    auto SetVertexBufferAt(std::uint32_t, duct::rhi::BufferHandle, std::uint64_t)
        -> duct::Result<void> override;
    auto SetIndexBuffer(duct::rhi::BufferHandle buffer, std::uint64_t offset = 0)
        -> duct::Result<void> override;
    auto SetBindGroup(std::uint32_t slot, duct::rhi::PipelineHandle,
                      duct::rhi::BindGroupHandle group) -> duct::Result<void> override;
    auto Draw(std::uint32_t vertexCount, std::uint32_t instanceCount = 1, std::uint32_t = 0,
              std::uint32_t = 0) -> duct::Result<void> override;
    auto DrawIndexed(std::uint32_t indexCount, std::uint32_t instanceCount = 1, std::uint32_t = 0,
                     std::int32_t = 0, std::uint32_t = 0) -> duct::Result<void> override;
    auto PushConstants(duct::rhi::PipelineHandle, duct::rhi::ShaderStageMask, std::uint32_t,
                       std::span<const std::byte> bytes) -> duct::Result<void> override;

    std::vector<duct::rhi::ResourceBarrierDesc> recordedBarriers;
    std::vector<duct::rhi::PipelineHandle> recordedBindGroupLayouts;
    std::vector<duct::rhi::BindGroupHandle> recordedBindGroups;
    std::vector<std::uint32_t> recordedBindGroupSlots;
    std::vector<duct::rhi::PipelineHandle> recordedPushConstantLayouts;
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

[[nodiscard]] auto MockMipExtent(std::uint32_t baseExtent, std::uint32_t mipLevel) noexcept
    -> std::uint32_t;

[[nodiscard]] auto MockMipByteSize(const duct::rhi::TextureDesc& desc, std::uint32_t mipLevel,
                                   duct::rhi::TextureBlockLayout block) noexcept -> std::size_t;

[[nodiscard]] auto MockTextureAllocationBytes(const duct::rhi::TextureDesc& desc)
    -> duct::Result<std::uint64_t>;

[[nodiscard]] auto MockTextureStorageOffset(const duct::rhi::TextureDesc& desc,
                                            const duct::rhi::BufferTextureCopyRegion& region,
                                            duct::rhi::TextureBlockLayout block)
    -> duct::Result<std::size_t>;

[[nodiscard]] auto MockBufferTextureRequiredSize(const duct::rhi::BufferTextureCopyRegion& region,
                                                 duct::rhi::TextureBlockLayout block)
    -> duct::Result<std::uint64_t>;

struct MockBindGroupLayout {
    std::vector<duct::rhi::BindGroupLayoutEntry> bindings{};
    bool destroyed = false;
    duct::rhi::DescriptorLayoutMode mode{};
};

struct MockBindGroup {
    duct::rhi::BindGroupLayoutHandle layout{};
    std::vector<duct::rhi::BindGroupWrite> writes{};
    bool freed = false;
    std::optional<std::uint32_t> version;
    bool published = false;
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
    void EnableTimestamps(double periodNs = 1.0, std::uint32_t validBits = 64);
    std::optional<duct::rhi::TimestampClock> timestampClock;
    std::array<duct::rhi::TimestampCapabilities, duct::rhi::kGpuQueueCount> timestampCapabilities{};
    std::array<std::optional<duct::rhi::TimestampClock>, duct::rhi::kGpuQueueCount> queueClocks{};
    std::array<std::vector<std::uint64_t>, duct::rhi::kGpuQueueCount> queueTicks{};
    std::array<unsigned, duct::rhi::kGpuQueueCount> timestampPoolsCreated{};
    auto GetTimestampCapabilities(duct::rhi::GpuQueueClass queue) const noexcept
        -> duct::rhi::TimestampCapabilities override;
    std::optional<duct::Error> timestampClockFailure;
    std::optional<duct::Error> timestampReadFailure;
    std::vector<std::uint64_t> timestampTicks;
    std::uint32_t timestampPoolQueryCount = 0;
    std::uint32_t timestampReadCount = 0;
    std::uint32_t timestampDestroyedPools = 0;

    auto ReadTimestampClock(duct::rhi::GpuQueueClass = duct::rhi::GpuQueueClass::Graphics)
        -> duct::Result<duct::rhi::TimestampClock> override;
    auto CreateTimestampQueryPool(const duct::rhi::TimestampQueryPoolDesc& desc)
        -> duct::Result<duct::rhi::TimestampQueryPoolHandle> override;
    void DestroyTimestampQueryPool(duct::rhi::TimestampQueryPoolHandle) noexcept override;
    auto ReadTimestamps(duct::rhi::TimestampQueryPoolHandle, std::uint32_t, std::uint32_t count,
                        std::span<std::uint64_t> output) -> duct::Result<bool> override;
    MockDevice();
    void EnableIndexedMaterials() noexcept;
    void SetMaxSamplerAnisotropyForTest(float level) noexcept {
        featureProfile_.limits.maxSamplerAnisotropy = level;
    }

    [[nodiscard]] auto GetBackend() const noexcept -> duct::rhi::Backend override;

    [[nodiscard]] auto GetFeatureProfile() const noexcept
        -> const duct::rhi::FeatureProfile& override;

    [[nodiscard]] auto GetValidationDiagnostics() const noexcept
        -> duct::rhi::ValidationDiagnosticsHandle override;

    [[nodiscard]] bool IsDeviceLost() const noexcept override;

    // Test-only trigger: marks the mock device lost the same way a backend records a native
    // device-lost failure, so shutdown/abandon paths can be exercised without a real device.
    void NotifyDeviceLost();

    [[nodiscard]] auto RegisterDeviceLostObserver(duct::rhi::DeviceLostObserverCallback callback)
        -> duct::Result<duct::rhi::DeviceLostObserverId> override;

    void UnregisterDeviceLostObserver(duct::rhi::DeviceLostObserverId id) noexcept override;

    [[nodiscard]] auto GetPreferredDepthFormat() const noexcept -> duct::rhi::Format override;

    [[nodiscard]] auto QueryTextureFormatSupport(duct::rhi::Format format) const noexcept
        -> duct::rhi::TextureFormatSupport override;
    [[nodiscard]] auto IsDepthFormatSupported(duct::rhi::Format format) const noexcept
        -> bool override;

    // Test configuration: override the negotiated depth-format capability.
    void SetDepthFormatSupport(duct::rhi::Format preferred,
                               std::vector<duct::rhi::Format> supported);

    void SetDeviceLimits(duct::rhi::DeviceLimits limits) noexcept;

    void SetBackend(duct::rhi::Backend backend) noexcept;

    void SetBufferDeviceAddressSupport(bool value) noexcept;

    void SetInlineRayQuerySupport(bool value) noexcept;

    void SetAccelerationStructureSupport(bool value) noexcept;

    void SetSparseTiledResourceSupport(bool value) noexcept;

    void SetTextureCompressionSupport(bool value) noexcept;

    void SetDefragRelocationSupport(bool value) noexcept;

    void SetMemoryBudgetSupport(bool value) noexcept;

    // Test configuration: inject a GPU memory budget sample. Injection declares
    // supportsMemoryBudget in the feature profile so the query maps the sample instead of
    // returning the default unsupported diagnostic.
    void SetMemoryBudgetSnapshot(duct::rhi::GpuMemoryBudgetSnapshot snapshot);

    void ClearMemoryBudgetSnapshot() noexcept;

    [[nodiscard]] auto CreatePresentationTarget(const duct::platform::Window& window,
                                                const duct::rhi::PresentationTargetDesc& desc)
        -> duct::Result<duct::rhi::PresentationTargetHandle> override;

    [[nodiscard]] auto GetPresentationTargetInfo(duct::rhi::PresentationTargetHandle target) const
        -> duct::Result<duct::rhi::PresentationTargetInfo> override;

    [[nodiscard]] auto
    NotifyPresentationTargetExtentChanged(duct::rhi::PresentationTargetHandle target,
                                          std::uint32_t width, std::uint32_t height)
        -> duct::Result<void> override;

    [[nodiscard]] auto
    BeginPresentationBatch(std::span<const duct::rhi::PresentationTargetRequest> requests)
        -> duct::Result<duct::rhi::BeginPresentationBatchOutcome> override;

    [[nodiscard]] auto AbortPresentationBatch(duct::rhi::PresentationBatch&& batch)
        -> duct::Result<void> override;
    void WaitIdle() noexcept override;
    [[nodiscard]] auto WaitForFrameCompletion(duct::rhi::FrameResourceContext context)
        -> duct::Result<void> override;

    [[nodiscard]] auto GetLastSubmittedGpuProgress() const noexcept
        -> duct::rhi::GpuProgressValue override;

    [[nodiscard]] auto GetCompletedGpuProgress() const noexcept
        -> duct::rhi::GpuProgressValue override;

    [[nodiscard]] auto IssueCompletedRetirementToken(duct::rhi::GpuQueueClass queue,
                                                     const char* debugName)
        -> duct::Result<duct::rhi::GpuRetirementToken> override;

    [[nodiscard]] auto IsGpuProgressRetired(duct::rhi::GpuProgressValue value) const noexcept
        -> bool override;

    [[nodiscard]] auto CaptureResourceLeakReport() const -> duct::rhi::ResourceLeakReport override;

    [[nodiscard]] auto CaptureDescriptorHeapDiagnostics() const
        -> duct::rhi::DescriptorHeapDiagnostics override;

    [[nodiscard]] auto CaptureMemoryBudget() const -> duct::rhi::GpuMemoryBudgetSnapshot override;

    [[nodiscard]] auto GetFrameResourceContext() const
        -> duct::Result<duct::rhi::FrameResourceContext> override;

    [[nodiscard]] auto BeginCommandList() -> duct::Result<duct::rhi::CommandList*> override;

    [[nodiscard]] auto CreateBuffer(const duct::rhi::BufferDesc& desc)
        -> duct::Result<duct::rhi::BufferHandle> override;

    void DestroyBuffer(duct::rhi::BufferHandle handle) noexcept override;
    auto IsBufferReleased(duct::rhi::BufferHandle handle) const noexcept -> bool override;

    [[nodiscard]] auto GetPlacedBufferRequirements(const duct::rhi::BufferDesc& desc,
                                                   duct::rhi::GpuMemoryDomain domain) const
        -> duct::Result<duct::rhi::PlacedResourceRequirements> override;

    [[nodiscard]] auto GetPlacedTextureRequirements(const duct::rhi::TextureDesc& desc,
                                                    duct::rhi::GpuMemoryDomain domain) const
        -> duct::Result<duct::rhi::PlacedResourceRequirements> override;

    [[nodiscard]] auto MergePlacedRequirements(
        std::span<const duct::rhi::PlacedResourceRequirements> requirements) const
        -> duct::Result<duct::rhi::MergedBackingRequirement> override;

    [[nodiscard]] auto AllocateBackingBlock(const duct::rhi::BackingBlockDesc& desc)
        -> duct::Result<duct::rhi::BackingBlockHandle> override;

    void ReleaseBackingBlock(duct::rhi::BackingBlockHandle handle) noexcept override;
    auto IsBackingBlockReleased(duct::rhi::BackingBlockHandle handle) const noexcept
        -> bool override;
    auto IsTextureReleased(duct::rhi::TextureHandle handle) const noexcept -> bool override;

    [[nodiscard]] auto CreatePlacedBuffer(const duct::rhi::PlacedBufferDesc& desc)
        -> duct::Result<duct::rhi::BufferHandle> override;

    [[nodiscard]] auto CreatePlacedTexture(const duct::rhi::PlacedTextureDesc& desc)
        -> duct::Result<duct::rhi::TextureHandle> override;

    [[nodiscard]] auto GetBufferInfo(duct::rhi::BufferHandle handle) const
        -> duct::Result<duct::rhi::BufferInfo> override;

    [[nodiscard]] auto WriteBuffer(duct::rhi::BufferHandle handle, std::uint64_t offset,
                                   std::span<const std::byte> data) -> duct::Result<void> override;

    [[nodiscard]] auto CopyBuffer(duct::rhi::BufferHandle src, duct::rhi::BufferHandle dst,
                                  std::uint64_t srcOffset, std::uint64_t dstOffset,
                                  std::uint64_t size) -> duct::Result<void> override;

    [[nodiscard]] auto CopyBufferToTexture(duct::rhi::BufferHandle src,
                                           duct::rhi::TextureHandle dst,
                                           const duct::rhi::BufferTextureCopyRegion& region)
        -> duct::Result<void> override;

    [[nodiscard]] auto
    ExecuteBlockingCopyBatch(std::span<const duct::rhi::BlockingCopyCommand> commands)
        -> duct::Result<duct::rhi::BlockingCopyBatchCompletion> override;

    [[nodiscard]] auto ReadBuffer(duct::rhi::BufferHandle handle, std::uint64_t offset,
                                  std::span<std::byte> dst) -> duct::Result<void> override;

    [[nodiscard]] auto ReadCompletedBuffer(duct::rhi::BufferHandle handle, std::uint64_t offset,
                                           std::span<std::byte> dst,
                                           const duct::rhi::GpuRetirementToken& token)
        -> duct::Result<void> override;

    [[nodiscard]] auto CopyTextureToBuffer(duct::rhi::TextureHandle src,
                                           duct::rhi::BufferHandle dst,
                                           const duct::rhi::BufferTextureCopyRegion& region)
        -> duct::Result<void> override;

    [[nodiscard]] auto CreateTexture(const duct::rhi::TextureDesc& desc)
        -> duct::Result<duct::rhi::TextureHandle> override;

    void DestroyTexture(duct::rhi::TextureHandle handle) noexcept override;

    [[nodiscard]] auto GetTextureInfo(duct::rhi::TextureHandle handle) const
        -> duct::Result<duct::rhi::TextureInfo> override;

    [[nodiscard]] auto CreateSampler(const duct::rhi::SamplerDesc& desc)
        -> duct::Result<duct::rhi::SamplerHandle> override;

    void DestroySampler(duct::rhi::SamplerHandle handle) noexcept override;

    [[nodiscard]] auto CreateBindGroupLayout(const duct::rhi::BindGroupLayoutDesc& desc)
        -> duct::Result<duct::rhi::BindGroupLayoutHandle> override;

    void DestroyBindGroupLayout(duct::rhi::BindGroupLayoutHandle handle) noexcept override;

    [[nodiscard]] auto AllocateBindGroup(duct::rhi::BindGroupLayoutHandle layout)
        -> duct::Result<duct::rhi::BindGroupHandle> override;
    [[nodiscard]] auto AllocateIndexedBindGroup(duct::rhi::BindGroupLayoutHandle layout,
                                                std::uint32_t version)
        -> duct::Result<duct::rhi::BindGroupHandle> override;
    [[nodiscard]] auto SetIndexedBindGroupPublished(duct::rhi::BindGroupHandle group,
                                                    bool published) -> duct::Result<void> override;

    void FreeBindGroup(duct::rhi::BindGroupHandle set) noexcept override;

    [[nodiscard]] auto UpdateBindGroup(std::span<const duct::rhi::BindGroupWrite> writes)
        -> duct::Result<void> override;

    [[nodiscard]] auto CreateShaderModule(const duct::rhi::ShaderModuleDesc& desc)
        -> duct::Result<duct::rhi::ShaderHandle> override;

    void DestroyShaderModule(duct::rhi::ShaderHandle handle) noexcept override;

    [[nodiscard]] auto CreatePipelineLayout(const duct::rhi::PipelineLayoutDesc&)
        -> duct::Result<duct::rhi::PipelineHandle> override;

    void DestroyPipelineLayout(duct::rhi::PipelineHandle handle) noexcept override;

    [[nodiscard]] auto CreateGraphicsPipeline(const duct::rhi::GraphicsPipelineDesc& desc)
        -> duct::Result<duct::rhi::PipelineHandle> override;

    void DestroyGraphicsPipeline(duct::rhi::PipelineHandle handle) noexcept override;

    [[nodiscard]] auto CreateComputePipeline(const duct::rhi::ComputePipelineDesc&)
        -> duct::Result<duct::rhi::PipelineHandle> override;
    void DestroyComputePipeline(duct::rhi::PipelineHandle handle) noexcept override;

    [[nodiscard]] auto
    QueryAccelerationStructureBuildSizes(const duct::rhi::AccelerationStructureBuildInputs&) const
        -> duct::Result<duct::rhi::AccelerationStructureBuildSizes> override;
    [[nodiscard]] auto
    WriteAccelerationStructureInstances(duct::rhi::BufferHandle, std::uint64_t,
                                        std::span<const duct::rhi::AccelerationStructureInstance>)
        -> duct::Result<void> override;
    [[nodiscard]] auto CreateAccelerationStructure(const duct::rhi::AccelerationStructureDesc& desc)
        -> duct::Result<duct::rhi::AccelerationStructureHandle> override;

    void
    DestroyAccelerationStructure(duct::rhi::AccelerationStructureHandle handle) noexcept override;

    [[nodiscard]] auto
    GetAccelerationStructureInfo(duct::rhi::AccelerationStructureHandle handle) const
        -> duct::Result<duct::rhi::AccelerationStructureInfo> override;

    [[nodiscard]] auto SubmitAndPresent(duct::rhi::PresentationBatch&& batch,
                                        duct::rhi::CommandList&)
        -> duct::Result<duct::rhi::SubmitPresentationBatchOutcome> override;

    [[nodiscard]] auto ReleasePresentationTarget(duct::rhi::PresentationTargetHandle target)
        -> duct::Result<duct::rhi::PresentationTargetRetirementTicket> override;

    [[nodiscard]] auto ServicePresentationRetirements(duct::rhi::PresentationRetirementServiceMode)
        -> duct::Result<duct::rhi::PresentationRetirementServiceResult> override;

    [[nodiscard]] auto
    IsPresentationTargetRetired(duct::rhi::PresentationTargetRetirementTicket ticket) const
        -> duct::Result<bool> override;

    [[nodiscard]] auto GetMockBuffer(duct::rhi::BufferHandle handle) -> MockBuffer& {
        assert(handle.IsValid());
        return buffers_.at(handle.index);
    }

    [[nodiscard]] auto GetMockBufferCount() const -> std::size_t {
        return buffers_.empty() ? 0 : buffers_.size() - 1;
    }

    [[nodiscard]] auto GetDestroyedCount() const -> std::size_t;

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

    void SetWireframeFillForTest(bool supported) {
        featureProfile_.supportsWireframeFill = supported;
    }
    [[nodiscard]] const auto& RecordedCommands() const noexcept { return commandList_; }
    [[nodiscard]] const auto& RecordedPipeline(duct::rhi::PipelineHandle handle) const {
        return pipelines_.at(handle.index);
    }
    [[nodiscard]] auto RecordedGroupLayout(duct::rhi::BindGroupHandle handle) const {
        return bindGroups_.at(handle.index).layout;
    }

    [[nodiscard]] auto GetBindGroupFreed(std::uint32_t index) const -> bool {
        return index < bindGroups_.size() && bindGroups_[index].freed;
    }

    [[nodiscard]] auto GetLayoutDestroyed(std::uint32_t index) const -> bool {
        return index < layouts_.size() && layouts_[index].destroyed;
    }

    [[nodiscard]] auto GetLastAllocatedBindGroup() const -> duct::rhi::BindGroupHandle;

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
        return GetShaderDestroyCount(index) != 0;
    }

    [[nodiscard]] auto GetPipelineDestroyed(std::uint32_t index) const -> bool {
        return GetPipelineDestroyCount(index) != 0;
    }

    [[nodiscard]] auto GetShaderDestroyCount(std::uint32_t index) const -> std::uint32_t {
        return index < shaders_.size() ? shaders_[index].destroyCount : 0U;
    }

    [[nodiscard]] auto GetPipelineDestroyCount(std::uint32_t index) const -> std::uint32_t {
        return index < pipelines_.size() ? pipelines_[index].destroyCount : 0U;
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
    void SetFailGraphicsPipelineCreateOnCall(std::size_t number) noexcept {
        failingGraphicsPipelineCreate_ = number;
    }
    void SetFailNextReadBuffer(bool value) { failNextReadBuffer_ = value; }
    void SetFailNextCopyTextureToBuffer(bool value) { failNextCopyTextureToBuffer_ = value; }
    void SetFailNextWaitForFrameCompletion(bool value) { failNextWaitForFrameCompletion_ = value; }
    void SetFailNextBeginPresentationBatch(bool value) noexcept {
        failNextBeginPresentationBatch_ = value;
    }
    void ResizePrimaryOnNextAcquireForTest(std::uint32_t width, std::uint32_t height) noexcept;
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
                                  std::vector<duct::rhi::FailedPresentationTargetAcquire> failed);
    void ClearForcedInactiveBatchForTest() noexcept { forcedInactiveOutcome_.reset(); }
    [[nodiscard]] auto AddSupplementalPresentationTargetForTest(
        duct::platform::WindowId windowId, std::uint32_t width = 1280, std::uint32_t height = 720,
        duct::rhi::Format format = duct::rhi::Format::B8G8R8A8_UNorm)
        -> duct::rhi::PresentationTargetHandle;
    void SetTargetPresentBehaviorForTest(duct::rhi::PresentationTargetHandle target,
                                         MockTargetPresentBehavior behavior);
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
    void SetPlacedResourceCompatibilityMask(std::uint32_t mask);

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
    void SetFrameConfig(std::uint32_t framesInFlight, std::uint32_t currentFrameSlot = 0);

    [[nodiscard]] auto BeginPrimaryPresentationBatchForTest()
        -> duct::Result<duct::rhi::PresentationBatchActive>;

    void MarkSubmittedGpuProgressForTest(duct::rhi::GpuProgressValue value) noexcept;

    [[nodiscard]] auto GetQueueTopology() const noexcept -> duct::rhi::QueueTopology override {
        return queueTopology_.value_or(duct::rhi::Device::GetQueueTopology());
    }

    void SetQueueTopologyForTest(duct::rhi::QueueTopology topology) noexcept {
        queueTopology_ = topology;
    }

    [[nodiscard]] auto GetLastSubmittedFrontier() const noexcept
        -> duct::rhi::GpuFrontier override {
        auto frontier = duct::rhi::Device::GetLastSubmittedFrontier();
        frontier.values[duct::rhi::QueueIndex(duct::rhi::GpuQueueClass::Copy)] =
            submittedCopyForTest_;
        return frontier;
    }

    void MarkSubmittedCopyForTest(std::uint64_t value) noexcept { submittedCopyForTest_ = value; }

    [[nodiscard]] auto GetCompletedFrontier() const noexcept -> duct::rhi::GpuFrontier override {
        auto frontier = duct::rhi::Device::GetCompletedFrontier();
        frontier.values[2] = completedCopyForTest_;
        return frontier;
    }

    void MarkCompletedCopyForTest(std::uint64_t value) noexcept { completedCopyForTest_ = value; }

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
                                          0, 1}) noexcept;

  private:
    std::optional<duct::rhi::QueueTopology> queueTopology_;
    std::uint64_t submittedCopyForTest_ = 0;
    std::uint64_t completedCopyForTest_ = 0;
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
    std::size_t failingGraphicsPipelineCreate_ = 0;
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
        -> MockPresentationTargetRecord*;

    [[nodiscard]] auto
    ResolvePresentationTarget(duct::rhi::PresentationTargetHandle target) const noexcept
        -> const MockPresentationTargetRecord*;

    [[nodiscard]] static auto
    FindBindingEntry(const std::vector<duct::rhi::BindGroupLayoutEntry>& bindings,
                     std::uint32_t binding) noexcept -> const duct::rhi::BindGroupLayoutEntry*;
};

[[nodiscard]] auto CreateMockMaterialBindGroupLayout(MockDevice& device)
    -> duct::rhi::BindGroupLayoutHandle;

[[nodiscard]] auto CreateMockSampledTexture(MockDevice& device) -> duct::rhi::TextureHandle;

} // namespace duct::tests::rendering
