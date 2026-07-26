#include "d3d12_frame_fence.h"

#include <limits>

namespace duct::rhi::d3d12 {

auto ResolveD3D12FrameSlotCount(std::uint32_t requested) -> Result<std::uint32_t> {
    if (requested == 0) {
        return Result<std::uint32_t>::Ok(1);
    }
    if (requested > kMaxD3D12FrameSlots) {
        return Result<std::uint32_t>::Err(
            ErrorCode::InvalidData, "D3D12 maxFramesInFlight must be between 1 and 8 inclusive",
            duct::ErrorSubsystem::Rendering);
    }
    return Result<std::uint32_t>::Ok(requested);
}

auto ClassifyD3D12FenceCompletion(std::uint64_t completedValue,
                                  std::uint64_t requestedValue) noexcept
    -> D3D12FenceCompletionState {
    if (completedValue == (std::numeric_limits<std::uint64_t>::max)()) {
        return D3D12FenceCompletionState::DeviceRemoved;
    }
    if (completedValue >= requestedValue) {
        return D3D12FenceCompletionState::Completed;
    }
    return D3D12FenceCompletionState::Pending;
}

void D3D12FrameFenceTracker::Reset(std::uint32_t framesInFlight) {
    slotFenceValues_.assign(framesInFlight == 0 ? 1u : framesInFlight, 0);
}

void D3D12FrameFenceTracker::Clear() noexcept {
    for (std::uint64_t& value : slotFenceValues_) {
        value = 0;
    }
}

auto D3D12FrameFenceTracker::FramesInFlight() const noexcept -> std::uint32_t {
    return static_cast<std::uint32_t>(slotFenceValues_.size());
}

auto D3D12FrameFenceTracker::PendingFenceValue(std::uint32_t frameSlot) const noexcept
    -> std::uint64_t {
    if (frameSlot >= slotFenceValues_.size()) {
        return 0;
    }
    return slotFenceValues_[frameSlot];
}

auto D3D12FrameFenceTracker::MarkSubmitted(std::uint32_t frameSlot, std::uint64_t fenceValue)
    -> Result<void> {
    if (frameSlot >= slotFenceValues_.size()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "D3D12 frame fence received an out-of-range frame slot",
                                 duct::ErrorSubsystem::Rendering);
    }
    if (fenceValue == 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "D3D12 frame fence requires a non-zero fence value",
                                 duct::ErrorSubsystem::Rendering);
    }
    slotFenceValues_[frameSlot] = fenceValue;
    return Result<void>::Ok();
}

auto D3D12FrameFenceTracker::MarkRetired(std::uint32_t frameSlot) -> Result<void> {
    if (frameSlot >= slotFenceValues_.size()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "D3D12 frame fence received an out-of-range frame slot",
                                 duct::ErrorSubsystem::Rendering);
    }
    slotFenceValues_[frameSlot] = 0;
    return Result<void>::Ok();
}

} // namespace duct::rhi::d3d12
