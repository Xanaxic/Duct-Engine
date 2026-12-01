#pragma once

#include "engine/rendering/d3d12/d3d12_frame_fence.h"
#include "engine/rendering/rhi/rhi_device.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>
#include <directx/d3d12.h>
#include <wrl/client.h>

#ifdef GetMessage
#undef GetMessage
#endif

#include <array>
#include <cstdint>
#include <vector>

namespace duct::rhi::d3d12 {

class DeviceLostTracker;

struct FrameExecutorInitInfo {
    ID3D12Device& device;
    ID3D12CommandQueue& commandQueue;
    DeviceLostTracker& deviceLostTracker;
    std::uint32_t framesInFlight = 1;
    bool enableDebugLabels = true;
    bool forceSingleQueue = false;
};

struct InternalCopyCommandList {
    Microsoft::WRL::ComPtr<ID3D12CommandAllocator> allocator;
    Microsoft::WRL::ComPtr<ID3D12GraphicsCommandList7> commandList;
};

class FrameExecutor {
  public:
    FrameExecutor() noexcept = default;
    ~FrameExecutor();

    FrameExecutor(const FrameExecutor&) = delete;
    auto operator=(const FrameExecutor&) -> FrameExecutor& = delete;
    FrameExecutor(FrameExecutor&& other) noexcept;
    auto operator=(FrameExecutor&& other) noexcept -> FrameExecutor&;

    [[nodiscard]] auto Init(const FrameExecutorInitInfo& info) -> Result<void>;
    void Shutdown() noexcept;

    [[nodiscard]] auto FramesInFlight() const noexcept -> std::uint32_t;
    [[nodiscard]] auto CurrentFrameSlot() const noexcept -> std::uint32_t;
    [[nodiscard]] auto FrameSerial() const noexcept -> std::uint64_t;
    [[nodiscard]] auto IsFrameInProgress() const noexcept -> bool;
    [[nodiscard]] auto GetFrameResourceContext() const -> Result<FrameResourceContext>;

    [[nodiscard]] auto BeginFrame() -> Result<void>;
    void EndFrameAfterFailure() noexcept;
    void AbortFrame() noexcept;
    void CompleteFrame() noexcept;

    [[nodiscard]] auto NativeCommandList() const noexcept -> ID3D12GraphicsCommandList7*;
    [[nodiscard]] auto ResetCurrentCommandList() -> Result<ID3D12GraphicsCommandList7*>;
    [[nodiscard]] auto CloseCurrentCommandList() -> Result<void>;
    [[nodiscard]] auto ExecuteCurrentCommandList() -> Result<void>;

    [[nodiscard]] auto SignalFence(const char* operation) -> Result<std::uint64_t>;
    [[nodiscard]] auto WaitForFenceValue(std::uint64_t value, const char* operation,
                                         std::uint64_t* waitNanoseconds = nullptr) -> Result<void>;
    [[nodiscard]] auto WaitForFrameSlot(std::uint32_t frameSlot) -> Result<void>;
    [[nodiscard]] auto WaitForGpu() -> Result<void>;
    [[nodiscard]] auto WaitForFrameCompletion(FrameResourceContext context) -> Result<void>;
    [[nodiscard]] auto MarkCurrentFrameSubmitted(std::uint64_t fenceValue) -> Result<void>;

    [[nodiscard]] auto GetLastSubmittedGpuProgress() const noexcept -> GpuProgressValue;
    void RetainFrameBatch(std::uint32_t slot, QueuePoint point) noexcept;
    [[nodiscard]] auto GetQueueTopology() const noexcept -> QueueTopology { return topology_; }
    [[nodiscard]] auto GetActualQueue(GpuQueueClass queue) const noexcept -> ID3D12CommandQueue* {
        if (QueueIndex(queue) >= kGpuQueueCount)
            return nullptr;
        return queue == GpuQueueClass::Graphics ? commandQueue_
                                                : workQueues_[QueueIndex(queue)].queue.Get();
    }
    [[nodiscard]] auto GetLastSubmittedFrontier(std::uint64_t generation) const noexcept
        -> GpuFrontier;
    [[nodiscard]] auto GetCompletedFrontier(std::uint64_t generation) const noexcept -> GpuFrontier;
    [[nodiscard]] auto PollCompletedFrontier(std::uint64_t generation) -> Result<GpuFrontier>;
    [[nodiscard]] auto CreateQueueRecording(GpuQueueClass channel)
        -> Result<InternalCopyCommandList>;
    [[nodiscard]] auto WaitForQueuePoints(GpuQueueClass channel, std::span<const QueuePoint> waits,
                                          std::uint64_t generation) -> Result<void>;
    [[nodiscard]] auto SubmitQueueBatch(GpuQueueClass channel,
                                        std::span<ID3D12CommandList* const> lists,
                                        std::span<const QueuePoint> waits, std::uint64_t generation)
        -> Result<SubmitQueueBatchOutcome>;
    [[nodiscard]] auto GetCompletedGpuProgress() const noexcept -> GpuProgressValue;
    [[nodiscard]] auto RefreshCompletedGpuProgress() noexcept -> GpuProgressValue;
    [[nodiscard]] auto IsGpuProgressRetired(GpuProgressValue value) const noexcept -> bool;
    [[nodiscard]] auto WaitForLastSubmittedGpuProgress(const char* operation) -> Result<void>;
    void MarkSubmittedProgress(GpuProgressValue progress) noexcept;
    [[nodiscard]] auto IssueCompletedRetirementToken(std::uint64_t generation,
                                                     const char* debugName)
        -> Result<GpuRetirementToken>;

    [[nodiscard]] auto BeginInternalCopyCommandList(const char* operation)
        -> Result<InternalCopyCommandList>;
    [[nodiscard]] auto SubmitAndWaitInternalCopy(InternalCopyCommandList& command,
                                                 const char* operation,
                                                 std::uint64_t* waitNanoseconds) -> Result<void>;

  private:
    friend struct DeviceTestAccess;
    [[nodiscard]] auto RecreateClosedCommandList(ID3D12CommandAllocator& commandAllocator)
        -> Result<void>;
    [[nodiscard]] auto RequireInitialized(const char* operation) const -> Result<void>;
    [[nodiscard]] auto WaitForFenceValue(ID3D12Fence& fence, std::uint64_t value,
                                         const char* operation,
                                         std::uint64_t* waitNanoseconds = nullptr) -> Result<void>;

    ID3D12Device* device_ = nullptr;
    ID3D12CommandQueue* commandQueue_ = nullptr;
    DeviceLostTracker* deviceLostTracker_ = nullptr;

    std::vector<Microsoft::WRL::ComPtr<ID3D12CommandAllocator>> commandAllocators_;
    // CommandList7 is stored because it covers CommandList6. Current recording only calls methods
    // that existed on CommandList4. Do not call newer methods until a product path needs them.
    Microsoft::WRL::ComPtr<ID3D12GraphicsCommandList7> commandList_;
    Microsoft::WRL::ComPtr<ID3D12Fence> fence_;
    struct WorkQueue {
        Microsoft::WRL::ComPtr<ID3D12CommandQueue> queue;
        Microsoft::WRL::ComPtr<ID3D12Fence> fence;
        std::uint64_t submitted = 0;
        std::uint64_t completed = 0;
    };
    std::array<WorkQueue, kGpuQueueCount> workQueues_{};
    QueueTopology topology_{};
    FrameFenceTracker frameFences_;
    HANDLE fenceEvent_ = nullptr;
    std::uint64_t fenceValue_ = 0;
    std::uint32_t framesInFlight_ = 1;
    std::uint32_t currentFrameSlot_ = 0;
    std::uint64_t frameSerial_ = 0;
    std::vector<GpuFrontier> frameBatchWork_;
    std::vector<std::uint64_t> submittedFrameSerials_;
    GpuProgressValue lastSubmittedGpuProgress_{};
    GpuProgressValue completedGpuProgress_{};
    bool enableDebugLabels_ = true;
    bool frameInProgress_ = false;
};

} // namespace duct::rhi::d3d12
