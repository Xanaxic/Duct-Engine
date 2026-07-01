#pragma once

#include "d3d12_frame_fence.h"
#include "engine/rendering/rhi/rhi_device.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>
#include <d3d12.h>
#include <wrl/client.h>

#ifdef GetMessage
#undef GetMessage
#endif

#include <cstdint>
#include <vector>

namespace duct::rhi::d3d12 {

class D3D12DeviceLostTracker;

struct D3D12FrameExecutorInitInfo {
    ID3D12Device& device;
    ID3D12CommandQueue& commandQueue;
    D3D12DeviceLostTracker& deviceLostTracker;
    std::uint32_t framesInFlight = 1;
    bool enableDebugLabels = true;
};

struct D3D12InternalCopyCommandList {
    Microsoft::WRL::ComPtr<ID3D12CommandAllocator> allocator;
    Microsoft::WRL::ComPtr<ID3D12GraphicsCommandList> commandList;
};

class D3D12FrameExecutor {
  public:
    D3D12FrameExecutor() noexcept = default;
    ~D3D12FrameExecutor();

    D3D12FrameExecutor(const D3D12FrameExecutor&) = delete;
    auto operator=(const D3D12FrameExecutor&) -> D3D12FrameExecutor& = delete;
    D3D12FrameExecutor(D3D12FrameExecutor&& other) noexcept;
    auto operator=(D3D12FrameExecutor&& other) noexcept -> D3D12FrameExecutor&;

    [[nodiscard]] auto Init(const D3D12FrameExecutorInitInfo& info) -> Result<void>;
    void Shutdown() noexcept;

    [[nodiscard]] auto FramesInFlight() const noexcept -> std::uint32_t;
    [[nodiscard]] auto CurrentFrameSlot() const noexcept -> std::uint32_t;
    [[nodiscard]] auto FrameSerial() const noexcept -> std::uint64_t;
    [[nodiscard]] auto IsFrameInProgress() const noexcept -> bool;
    [[nodiscard]] auto GetFrameResourceContext() const -> Result<FrameResourceContext>;

    [[nodiscard]] auto BeginFrame() -> Result<void>;
    void EndFrameAfterFailure() noexcept;
    void AbortFrame() noexcept;
    void CompleteSubmittedFrame() noexcept;

    [[nodiscard]] auto NativeCommandList() const noexcept -> ID3D12GraphicsCommandList*;
    [[nodiscard]] auto ResetCurrentCommandListForRecording() -> Result<ID3D12GraphicsCommandList*>;
    [[nodiscard]] auto CloseCurrentCommandList() -> Result<void>;
    [[nodiscard]] auto ExecuteCurrentCommandList() -> Result<void>;

    [[nodiscard]] auto SignalFence(const char* operation) -> Result<std::uint64_t>;
    [[nodiscard]] auto WaitForFenceValue(std::uint64_t value, const char* operation)
        -> Result<void>;
    [[nodiscard]] auto WaitForFrameSlot(std::uint32_t frameSlot) -> Result<void>;
    [[nodiscard]] auto WaitForGpu() -> Result<void>;
    [[nodiscard]] auto WaitForFrameCompletion(FrameResourceContext context) -> Result<void>;
    [[nodiscard]] auto MarkCurrentFrameSubmitted(std::uint64_t fenceValue) -> Result<void>;

    [[nodiscard]] auto GetLastSubmittedGpuProgress() const noexcept -> GpuProgressValue;
    [[nodiscard]] auto GetCompletedGpuProgress() const noexcept -> GpuProgressValue;
    [[nodiscard]] auto RefreshCompletedGpuProgress() noexcept -> GpuProgressValue;
    [[nodiscard]] auto IsGpuProgressRetired(GpuProgressValue value) const noexcept -> bool;
    [[nodiscard]] auto WaitForLastSubmittedGpuProgress(const char* operation) -> Result<void>;
    void MarkSubmittedProgress(GpuProgressValue progress) noexcept;
    void MarkCompletedProgress(GpuProgressValue progress) noexcept;
    [[nodiscard]] auto IssueAlreadyCompletedGpuRetirementTokenForIdleOrSynchronousWork(
        GpuQueueClass queue, const char* debugName) -> Result<GpuRetirementToken>;

    [[nodiscard]] auto BeginInternalCopyCommandList(const char* operation)
        -> Result<D3D12InternalCopyCommandList>;
    [[nodiscard]] auto SubmitAndWaitInternalCopy(D3D12InternalCopyCommandList& command,
                                                 const char* operation) -> Result<void>;

  private:
    [[nodiscard]] auto RecreateClosedCommandList(ID3D12CommandAllocator& commandAllocator)
        -> Result<void>;
    [[nodiscard]] auto RequireInitialized(const char* operation) const -> Result<void>;

    ID3D12Device* device_ = nullptr;
    ID3D12CommandQueue* commandQueue_ = nullptr;
    D3D12DeviceLostTracker* deviceLostTracker_ = nullptr;

    std::vector<Microsoft::WRL::ComPtr<ID3D12CommandAllocator>> commandAllocators_;
    Microsoft::WRL::ComPtr<ID3D12GraphicsCommandList> commandList_;
    Microsoft::WRL::ComPtr<ID3D12Fence> fence_;
    D3D12FrameFenceTracker frameFences_;
    HANDLE fenceEvent_ = nullptr;
    std::uint64_t fenceValue_ = 0;
    std::uint32_t framesInFlight_ = 1;
    std::uint32_t currentFrameSlot_ = 0;
    std::uint64_t frameSerial_ = 0;
    std::vector<std::uint64_t> submittedFrameSerials_;
    GpuProgressValue lastSubmittedGpuProgress_{};
    GpuProgressValue completedGpuProgress_{};
    bool enableDebugLabels_ = true;
    bool frameInProgress_ = false;
};

} // namespace duct::rhi::d3d12
