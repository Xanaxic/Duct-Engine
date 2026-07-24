#pragma once

#include "d3d12_adapter.h"
#include "d3d12_descriptor_storage.h"
#include "d3d12_device.h"
#include "d3d12_device_lost.h"
#include "d3d12_frame_executor.h"
#include "d3d12_gpu_allocator.h"
#include "d3d12_present_status.h"
#include "d3d12_presentation_target.h"
#include "d3d12_resource_registry.h"
#include "d3d12_validation_diagnostics.h"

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
#include <dxgi1_6.h>
#include <wrl/client.h>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace duct::rhi::d3d12 {

namespace device_detail {

inline constexpr std::uint32_t kMaxOutstandingPresentationRetirements = 64;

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

} // namespace device_detail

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

    ~Impl();

    [[nodiscard]] auto CreatePresentationTargetRecord(const platform::Window& window,
                                                      const PresentationTargetDesc& desc,
                                                      bool allowPrimary)
        -> Result<PresentationTargetHandle>;
    [[nodiscard]] auto ResolvePresentationRecord(PresentationTargetHandle handle,
                                                 const char* operation)
        -> Result<std::reference_wrapper<device_detail::D3D12PresentationRecord>>;
    [[nodiscard]] auto ResolvePresentationRecord(PresentationTargetHandle handle,
                                                 const char* operation) const
        -> Result<std::reference_wrapper<const device_detail::D3D12PresentationRecord>>;
    [[nodiscard]] auto ResolveActivePresentationRecord(PresentationTargetHandle handle,
                                                       const char* operation)
        -> Result<std::reference_wrapper<device_detail::D3D12PresentationRecord>>;
    [[nodiscard]] auto IsAcquiredInActiveBatch(PresentationTargetHandle handle) const noexcept
        -> bool;
    void ClearActivePresentationBatch() noexcept;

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
        -> Result<D3D12InternalCopyCommandList>;
    [[nodiscard]] auto SubmitAndWaitInternalCopy(D3D12InternalCopyCommandList& command,
                                                 const char* operation) -> Result<void>;
    [[nodiscard]] auto RefreshCompletedGpuProgress() noexcept -> GpuProgressValue;
    void ReleaseBufferResources(D3D12BufferRecord& record) noexcept;
    void ReleaseTextureResources(D3D12TextureRecord& record) noexcept;
    void ReleaseCompletedResourceRetirements() noexcept;
    void ReleaseCompletedDescriptorRetirements() noexcept;
    void ReleaseCompletedRetirements() noexcept;
    [[nodiscard]] auto ReleaseDescriptor(D3D12DescriptorAllocation allocation,
                                         GpuProgressValue lastUseProgress, const char* operation)
        -> Result<void>;
    [[nodiscard]] auto ReleaseBindGroupDescriptors(D3D12BindGroupRecord& record,
                                                   const char* operation) -> Result<void>;
    [[nodiscard]] auto CreateTextureAttachmentViews(D3D12TextureRecord& record) -> Result<void>;

    Microsoft::WRL::ComPtr<IDXGIFactory6> factory_;
    Microsoft::WRL::ComPtr<IDXGIAdapter1> adapter_;
    Microsoft::WRL::ComPtr<ID3D12Device> device_;
    Microsoft::WRL::ComPtr<ID3D12CommandQueue> commandQueue_;
    std::vector<device_detail::D3D12PresentationRecord> presentationTargets_;
    ::duct::rhi::detail::BackendPresentationTargetRegistry presentationTargetRegistry_;
    std::optional<::duct::rhi::detail::BackendPresentationResourceRetirementTracker>
        presentationRetirementTracker_;
    std::vector<device_detail::D3D12PresentationRetirementRecord> presentationRetirementRecords_;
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

} // namespace duct::rhi::d3d12
