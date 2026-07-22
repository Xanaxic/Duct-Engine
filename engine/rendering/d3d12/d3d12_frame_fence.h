#pragma once

#include "engine/core/error/result.h"

#include <cstdint>
#include <vector>

namespace duct::rhi::d3d12 {

inline constexpr std::uint32_t kMaxD3D12FrameSlots = 8;

[[nodiscard]] auto ResolveD3D12FrameSlotCount(std::uint32_t requested) -> Result<std::uint32_t>;

enum class D3D12FenceCompletionState : std::uint8_t {
    Pending,
    Completed,
    DeviceRemoved,
};

// ID3D12Fence::GetCompletedValue returns UINT64_MAX when the device has been removed. Check that
// sentinel before the ordinary monotonic fence comparison so device loss cannot masquerade as
// successful completion.
[[nodiscard]] auto ClassifyD3D12FenceCompletion(std::uint64_t completedValue,
                                                std::uint64_t requestedValue) noexcept
    -> D3D12FenceCompletionState;

// Tracks the fence value associated with each CPU frame slot. A slot with value 0 has no
// submitted GPU work and may be reused without waiting.
class D3D12FrameFenceTracker {
  public:
    void Reset(std::uint32_t framesInFlight);
    void Clear() noexcept;

    [[nodiscard]] auto FramesInFlight() const noexcept -> std::uint32_t;
    [[nodiscard]] auto PendingFenceValue(std::uint32_t frameSlot) const noexcept -> std::uint64_t;
    [[nodiscard]] auto MarkSubmitted(std::uint32_t frameSlot, std::uint64_t fenceValue)
        -> Result<void>;
    [[nodiscard]] auto MarkRetired(std::uint32_t frameSlot) -> Result<void>;

  private:
    std::vector<std::uint64_t> slotFenceValues_;
};

} // namespace duct::rhi::d3d12
