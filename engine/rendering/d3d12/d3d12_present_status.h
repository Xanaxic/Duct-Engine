#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <dxgi.h>

#ifdef GetMessage
#undef GetMessage
#endif

#include <cstdint>

namespace duct::rhi::d3d12::detail {

// Backend-private classification of IDXGISwapChain::Present results. Only S_OK proves that DXGI
// accepted the presentation. In particular, DXGI_STATUS_OCCLUDED is a successful HRESULT but is
// not a Presented fact.
enum class D3D12PresentDisposition : std::uint8_t {
    Presented,
    Occluded,
    StillDrawing,
    UnknownSuccess,
    Failed,
};

struct D3D12PresentStatus {
    D3D12PresentDisposition disposition = D3D12PresentDisposition::Failed;
    HRESULT nativeResult = E_FAIL;

    [[nodiscard]] constexpr auto IsPresented() const noexcept -> bool {
        return disposition == D3D12PresentDisposition::Presented;
    }

    // The current back-buffer index may advance only after the one native result that proves an
    // accepted presentation. Target-local unavailable and failure results preserve the previous
    // index until a later successful Present or explicit swapchain recreation.
    [[nodiscard]] constexpr auto ShouldRefreshBackBufferIndex() const noexcept -> bool {
        return IsPresented();
    }

    // Unknown successful HRESULTs are not readiness evidence, but DXGI may still have accepted
    // work. Retirement therefore conservatively requires the explicit WSI drain used by this
    // backend instead of treating the target as never presented.
    [[nodiscard]] constexpr auto RequiresWsiRetirement() const noexcept -> bool {
        return disposition == D3D12PresentDisposition::Presented ||
               disposition == D3D12PresentDisposition::UnknownSuccess;
    }
};

// Per-target proof used before the backend performs its final shared DXGI/DWM queue drain.
// Polling the frame-latency object is deliberately non-blocking. Once observed, the proof is
// latched because waiting on a native synchronization object may consume its signaled state.
class D3D12PresentationRetirementState final {
  public:
    constexpr void RequireWsiRetirement() noexcept { requiresWsiRetirement_ = true; }

    constexpr void ObserveFrameLatencyCompletion(bool ready) noexcept {
        frameLatencyCompletionObserved_ = frameLatencyCompletionObserved_ || ready;
    }

    [[nodiscard]] constexpr auto RequiresSharedPresentQueueDrain() const noexcept -> bool {
        return requiresWsiRetirement_;
    }

    [[nodiscard]] constexpr auto CanDrainSharedPresentQueue() const noexcept -> bool {
        return !requiresWsiRetirement_ || frameLatencyCompletionObserved_;
    }

  private:
    bool requiresWsiRetirement_ = false;
    bool frameLatencyCompletionObserved_ = false;
};

[[nodiscard]] constexpr auto ClassifyD3D12PresentResult(HRESULT result) noexcept
    -> D3D12PresentStatus {
    if (result == S_OK) {
        return D3D12PresentStatus{
            .disposition = D3D12PresentDisposition::Presented,
            .nativeResult = result,
        };
    }
    if (result == DXGI_STATUS_OCCLUDED) {
        return D3D12PresentStatus{
            .disposition = D3D12PresentDisposition::Occluded,
            .nativeResult = result,
        };
    }
    if (result == DXGI_ERROR_WAS_STILL_DRAWING) {
        return D3D12PresentStatus{
            .disposition = D3D12PresentDisposition::StillDrawing,
            .nativeResult = result,
        };
    }
    if (result >= 0) {
        return D3D12PresentStatus{
            .disposition = D3D12PresentDisposition::UnknownSuccess,
            .nativeResult = result,
        };
    }
    return D3D12PresentStatus{
        .disposition = D3D12PresentDisposition::Failed,
        .nativeResult = result,
    };
}

} // namespace duct::rhi::d3d12::detail
