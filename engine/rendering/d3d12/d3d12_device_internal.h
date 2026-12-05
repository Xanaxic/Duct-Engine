#pragma once

#include "engine/rendering/d3d12/d3d12_adapter.h"
#include "engine/rendering/d3d12/d3d12_descriptor_storage.h"
#include "engine/rendering/d3d12/d3d12_device.h"
#include "engine/rendering/d3d12/d3d12_device_lost.h"
#include "engine/rendering/d3d12/d3d12_gpu_allocator.h"
#include "engine/rendering/d3d12/d3d12_resource_registry.h"
#include "engine/rendering/d3d12/d3d12_validation_diagnostics.h"
#include "engine/rendering/d3d12/execution/d3d12_frame_executor.h"
#include "engine/rendering/d3d12/execution/d3d12_recorded_uses.h"
#include "engine/rendering/d3d12/pipeline/d3d12_pipeline_library.h"
#include "engine/rendering/d3d12/presentation/d3d12_presentation_owner_internal.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>
#include <directx/d3d12.h>
#include <dxgi1_6.h>
#include <wrl/client.h>

#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace duct::rhi::d3d12 {

struct DxrBuildInputs {
    D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS input{};
    std::vector<D3D12_RAYTRACING_GEOMETRY_DESC> geometry;

    [[nodiscard]] auto Native() const noexcept
        -> D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS {
        auto result = input;
        if (!geometry.empty())
            result.pGeometryDescs = geometry.data();
        return result;
    }
};

struct Device::Impl {
    class CommandList final : public rhi::CommandList {
      public:
        CommandList(Impl& owner, ID3D12GraphicsCommandList7& commandList, CommandListUses& uses,
                    std::uint64_t frameSerial, bool presentation = true) noexcept
            : owner_(owner), commandList_(commandList), uses_(uses), frameSerial_(frameSerial),
              presentation_(presentation) {}
        ~CommandList() override;

        auto Begin() -> Result<void> override;
        auto End() -> Result<void> override;
        auto ResetTimestamps(TimestampQueryPoolHandle pool, std::uint32_t first,
                             std::uint32_t count) -> Result<void> override;
        auto WriteTimestamp(TimestampQueryPoolHandle pool, std::uint32_t index)
            -> Result<void> override;
        auto ResolveTimestamps(TimestampQueryPoolHandle pool, std::uint32_t first,
                               std::uint32_t count) -> Result<void> override;
        auto BeginRendering(const RenderingInfo& info) -> Result<void> override;
        auto EndRendering() -> Result<void> override;
        auto BuildAccelerationStructure(const AccelerationStructureBuildDesc& desc)
            -> Result<void> override;
        auto TransitionResources(std::span<const ResourceBarrierDesc> barriers)
            -> Result<void> override;
        auto ExpectBatchEntryStates(std::span<const ResourceBarrierDesc> states)
            -> Result<void> override;
        struct BatchResourceStates {
            struct HandleHash {
                auto operator()(const auto& handle) const noexcept -> std::size_t {
                    return Hash(handle);
                }
            };
            using State = std::pair<ResourceState, D3D12_RESOURCE_STATES>;
            std::unordered_map<TextureHandle, State, HandleHash> textures;
            std::unordered_map<BufferHandle, State, HandleHash> buffers;
        };
        [[nodiscard]] auto ValidateBatchEntryStates(const BatchResourceStates& prior = {}) const
            -> Result<void>;
        void AccumulateBatchExitStates(BatchResourceStates& prior) const;
        auto CopyTextureRegion(const RenderingAttachmentTarget& source, TextureHandle destination,
                               const TextureCopyRegion& region) -> Result<void> override;
        auto CopyBufferToTexture(BufferHandle src, std::uint64_t srcOffset,
                                 std::uint32_t srcRowPitchBytes, TextureHandle dst,
                                 const TextureCopyRegion& dstRegion) -> Result<void> override;
        auto CopyTextureToBuffer(TextureHandle src, BufferHandle dst, std::uint32_t rowPitch)
            -> Result<void> override;
        auto SetPipeline(PipelineHandle pipeline) -> Result<void> override;
        auto SetComputePipeline(PipelineHandle pipeline) -> Result<void> override;
        auto SetComputeBindGroup(std::uint32_t groupIndex, PipelineHandle pipelineLayout,
                                 BindGroupHandle bindGroup) -> Result<void> override;
        auto Dispatch(std::uint32_t x, std::uint32_t y, std::uint32_t z) -> Result<void> override;
        auto CopyBufferRegion(BufferHandle src, std::uint64_t srcOffset, BufferHandle dst,
                              std::uint64_t dstOffset, std::uint64_t size) -> Result<void> override;
        auto SetViewport(const Viewport& viewport) -> Result<void> override;
        auto SetScissor(const ScissorRect& rect) -> Result<void> override;
        auto SetVertexBufferAt(std::uint32_t slot, BufferHandle buffer, std::uint64_t offset = 0)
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
        [[nodiscard]] auto NativeCloseFailed() const noexcept -> bool {
            return state_ == State::CloseFailed;
        }

        [[nodiscard]] auto FrameSerial() const noexcept -> std::uint64_t { return frameSerial_; }
        void MarkSubmitted() noexcept;
        [[nodiscard]] auto TimestampRanges() const noexcept
            -> std::span<const TimestampQueryRange> {
            return timestampRanges_;
        }
        auto ValidateTimestampSubmission() const -> Result<void>;
        void CommitTimestampSubmission(QueuePoint point) noexcept;

        [[nodiscard]] auto UsedBindGroups() const noexcept -> std::span<const BindGroupHandle> {
            return state_ == State::Initial ? std::span<const BindGroupHandle>{}
                                            : uses_.bindGroups.Handles();
        }
        [[nodiscard]] auto UsedAccelerationStructures() const noexcept
            -> std::span<const AccelerationStructureHandle> {
            return state_ == State::Initial ? std::span<const AccelerationStructureHandle>{}
                                            : uses_.accelerationStructures.Handles();
        }
        [[nodiscard]] auto UsedBuffers() const noexcept -> std::span<const BufferHandle> {
            return state_ == State::Initial ? std::span<const BufferHandle>{}
                                            : uses_.buffers.Handles();
        }
        [[nodiscard]] auto UsedTextures() const noexcept -> std::span<const TextureHandle> {
            return state_ == State::Initial ? std::span<const TextureHandle>{}
                                            : uses_.textures.Handles();
        }
        [[nodiscard]] auto UsedPipelineLayouts() const noexcept -> std::span<const PipelineHandle> {
            return state_ == State::Initial ? std::span<const PipelineHandle>{}
                                            : uses_.pipelineLayouts.Handles();
        }
        [[nodiscard]] auto UsedGraphicsPipelines() const noexcept
            -> std::span<const PipelineHandle> {
            return state_ == State::Initial ? std::span<const PipelineHandle>{}
                                            : uses_.graphicsPipelines.Handles();
        }

        [[nodiscard]] auto UsedComputePipelines() const noexcept
            -> std::span<const PipelineHandle> {
            return state_ == State::Initial ? std::span<const PipelineHandle>{}
                                            : uses_.computePipelines.Handles();
        }

      private:
        auto BindGroup(std::uint32_t groupIndex, PipelineHandle pipelineLayout,
                       BindGroupHandle bindGroup, bool compute) -> Result<void>;
        template <typename Handle> struct RecordedResourceState {
            Handle handle{};
            ResourceState state = ResourceState::Common;
            D3D12_RESOURCE_STATES native = D3D12_RESOURCE_STATE_COMMON;
        };

        template <typename Handle, typename Record>
        [[nodiscard]] static auto
        GetRecordedState(const std::vector<RecordedResourceState<Handle>>& states, Handle handle,
                         const Record& record) noexcept -> RecordedResourceState<Handle>;

        template <typename Handle>
        static void SetRecordedState(std::vector<RecordedResourceState<Handle>>& states,
                                     Handle handle, ResourceState state,
                                     D3D12_RESOURCE_STATES native);

        enum class State : std::uint8_t {
            Initial,
            Recording,
            InRendering,
            Executable,
            CloseFailed,
            Submitted,
        };

        [[nodiscard]] auto RequireRecording(const char* operation) const -> Result<void>;
        [[nodiscard]] auto RequireRendering(const char* operation) const -> Result<void>;
        [[nodiscard]] auto ValidateBoundGraphicsPipeline(const char* operation) const
            -> Result<void>;
        void TrackBindGroupUse(BindGroupHandle bindGroup);
        void TrackBufferUse(BufferHandle buffer);
        void TrackAccelerationStructureUse(AccelerationStructureHandle accelerationStructure);
        void TrackTextureUse(TextureHandle texture);
        void TrackPipelineLayoutUse(PipelineHandle pipelineLayout);
        void TrackGraphicsPipelineUse(PipelineHandle pipeline);

        Impl& owner_;
        ID3D12GraphicsCommandList7& commandList_;
        CommandListUses& uses_;
        std::uint64_t frameSerial_ = 0;
        bool presentation_ = true;
        State state_ = State::Initial;
        Format activeColorAttachmentFormat_ = Format::Undefined;
        Format activeDepthAttachmentFormat_ = Format::Undefined;
        bool activeHasDepth_ = false;
        bool activeExternalTransitions_ = false;
        RenderingAttachmentTarget activeColorTarget_{};
        RenderingAttachmentTarget activeDepthTarget_{};
        ResourceState activeColorFinalState_ = ResourceState::Present;
        ResourceState activeDepthFinalState_ = ResourceState::DepthWrite;
        bool boundPipelineWritesDepth_ = false;
        bool hasBoundGraphicsPipeline_ = false;
        PipelineHandle computeLayout_{};
        PipelineHandle boundPipeline_{};
        PipelineHandle boundPipelineLayout_{};
        Format boundPipelineColorAttachmentFormat_ = Format::Undefined;
        Format boundPipelineDepthAttachmentFormat_ = Format::Undefined;
        VertexBufferStrides vertexStrides_{};
        std::uint32_t requiredVertexSlots_ = 0, boundVertexSlots_ = 0;
        bool hasBoundIndexBuffer_ = false;
        std::vector<TimestampQueryRange> timestampRanges_;
        std::vector<BufferHandle> copyScratch_;
        std::vector<RecordedResourceState<TextureHandle>> recordedTextureStates_;
        std::vector<RecordedResourceState<BufferHandle>> recordedBufferStates_;
        std::vector<std::pair<ResourceBarrierDesc, D3D12_RESOURCE_STATES>> entryStates_;
        std::vector<RecordedResourceState<AccelerationStructureHandle>> recordedAsStates_;
    };

    ~Impl();

    [[nodiscard]] auto ResolveActivePresentationTarget(PresentationTargetHandle handle,
                                                       const char* operation)
        -> Result<ActivePresentationTargetView>;

    void Destroy() noexcept;
    void ReleaseAllRegisteredResources() noexcept;
    [[nodiscard]] auto DeviceLostMessage(const char* operation) const -> std::string;
    [[nodiscard]] auto SignalFence(const char* operation) -> Result<std::uint64_t>;
    [[nodiscard]] auto WaitForFenceValue(std::uint64_t value, const char* operation)
        -> Result<void>;
    [[nodiscard]] auto BeginFrameExecution() -> Result<void>;
    [[nodiscard]] auto WaitForGpu() -> Result<void>;
    [[nodiscard]] auto WaitForFrameCompletion(FrameResourceContext context) -> Result<void>;
    [[nodiscard]] auto IsFrameInProgress() const noexcept -> bool;
    [[nodiscard]] auto FrameSerial() const noexcept -> std::uint64_t;
    void EndFrameAfterFailure() noexcept;
    void AbortCurrentFrame() noexcept;
    void CompleteSubmittedFrame() noexcept;
    [[nodiscard]] auto BeginInternalCopyCommandList(const char* operation)
        -> Result<InternalCopyCommandList>;
    [[nodiscard]] auto SubmitAndWaitInternalCopy(InternalCopyCommandList& command,
                                                 const char* operation,
                                                 std::uint64_t* waitNanoseconds = nullptr)
        -> Result<void>;
    [[nodiscard]] auto RefreshCompletedGpuProgress() noexcept -> GpuProgressValue;
    [[nodiscard]] auto MakeDxrBuildInputs(const AccelerationStructureBuildInputs& inputs,
                                          bool sizesOnly = false) const -> Result<DxrBuildInputs>;
    [[nodiscard]] auto DxrBuildSizes(const DxrBuildInputs& inputs) const
        -> Result<AccelerationStructureBuildSizes>;
    [[nodiscard]] auto CreateBuffer(const BufferDesc& desc) -> Result<BufferHandle>;
    void DestroyBuffer(BufferHandle handle) noexcept;
    void ReleaseBufferResources(BufferRecord& record) noexcept;
    void ReleaseTextureResources(TextureRecord& record) noexcept;
    void FinalizeBackingBlockRelease(BackingBlockHandle handle,
                                     BackingBlockRecord& record) noexcept;
    void ReleaseRetiredResources() noexcept;
    void ReleaseRetiredDescriptors() noexcept;
    void ReleaseRetired() noexcept;
    [[nodiscard]] auto ReleaseBindGroupDescriptors(BindGroupRecord& record, const char* operation)
        -> Result<void>;
    [[nodiscard]] auto CreateTextureAttachmentViews(TextureRecord& record) -> Result<void>;

    Microsoft::WRL::ComPtr<IDXGIFactory6> factory_;
    Microsoft::WRL::ComPtr<IDXGIAdapter1> adapter_;
    // Device10 is stored so a later caller can use enhanced barriers. Current code only calls
    // methods that existed on Device5. Do not call Device10 methods until a product path needs
    // them.
    Microsoft::WRL::ComPtr<ID3D12Device10> device_;
    PipelineLibrary pipelineLibrary_;
    Microsoft::WRL::ComPtr<ID3D12CommandQueue> commandQueue_;
    DeviceLostTracker deviceLostTracker_;
    std::unique_ptr<PresentationOwner> presentationOwner_;
    FrameExecutor frameExecutor_;
    CommandListUses presentationUses_;
    std::unique_ptr<CommandList> currentCommandList_;
    struct QueueRecording {
        CommandListUses uses;
        InternalCopyCommandList native;
        std::unique_ptr<CommandList> list;
        QueuePoint submission;
    };
    std::array<std::deque<QueueRecording>, kGpuQueueCount> queueRecordings_;
    std::uint64_t queueDeviceGeneration_ = 0;
    [[nodiscard]] auto HasUnsubmittedQueueCommands() const noexcept -> bool;
    [[nodiscard]] auto HasRecordedBindGroupReference(BindGroupHandle group) const noexcept -> bool;
    [[nodiscard]] auto TrackCommandListUses(const CommandList& list, GpuFrontier submitted)
        -> Result<void>;

    GpuAllocator gpuAllocator_{};
    ResourceRegistries registries_{};
    DescriptorStorage descriptorStorage_{};
    std::optional<ValidationDiagnosticsSession> validationDiagnostics_{};

    bool enableDebugLabels_ = true;

    FeatureProfile featureProfile_{};
    BackendCapabilitySnapshot capabilities_{};

    struct TimestampPool {
        Microsoft::WRL::ComPtr<ID3D12QueryHeap> heap;
        Microsoft::WRL::ComPtr<ID3D12Resource> readback;
        std::uint64_t* mapped = nullptr;
        std::uint32_t generation = 1;
        std::uint32_t count = 0;
        GpuQueueClass queue = GpuQueueClass::Graphics;
        std::vector<std::uint8_t> resolved;
        std::vector<QueuePoint> progress;
    };
    std::array<TimestampCapabilities, kGpuQueueCount> timestampCaps_{};
    std::vector<TimestampPool> timestampPools_;
    auto GetTimestampPool(TimestampQueryPoolHandle pool, std::uint32_t first, std::uint32_t count)
        -> Result<std::reference_wrapper<TimestampPool>>;
};

} // namespace duct::rhi::d3d12
