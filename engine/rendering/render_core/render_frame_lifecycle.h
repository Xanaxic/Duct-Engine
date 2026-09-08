#pragma once

#include "engine/rendering/render_core/render_diagnostics.h"
#include "engine/rendering/render_core/render_runtime_contract.h"

#include <cstdint>
#include <string>
#include <vector>

namespace duct::render {

class RenderFrameLifecycle;

class IFrameRetirementWaiter {
  public:
    virtual ~IFrameRetirementWaiter() = default;
    [[nodiscard]] virtual auto WaitForFrameRetirement(RenderFrameSerial serial) -> Result<void> = 0;
};

// Push notification seam: the lifecycle (timing authority) emits this whenever
// RenderFrameLifecycle::MarkGpuFenceRetired transitions a slot from in-flight to retired, or
// CancelUnsubmittedFrame releases a frame that never reached GPU submission.
// Subscribers (e.g. TransientResourcePool) use it to mark pool slots reusable without inventing
// a second retirement tracker. The lifecycle remains the sole owner of slot/serial state;
// subscribers must not mutate lifecycle state from within the callback. Notifications are
// delivered on the same thread that called the lifecycle operation.
class IFrameRetirementSubscriber {
  public:
    virtual ~IFrameRetirementSubscriber() = default;
    virtual void OnFrameSlotRetired(RenderFrameSlot slot, RenderFrameSerial serial) = 0;
    virtual void OnFrameSlotCanceled(RenderFrameSlot slot, RenderFrameSerial serial) = 0;
};

class FrameToken {
  public:
    FrameToken() = default;

    [[nodiscard]] auto GetFrameSlot() const -> Result<RenderFrameSlot>;
    [[nodiscard]] auto GetFrameSerial() const -> Result<RenderFrameSerial>;
    [[nodiscard]] auto GetResourceIdentity(const RenderOutputId& outputId) const
        -> Result<RenderFrameResourceIdentity>;

  private:
    friend class RenderFrameLifecycle;

    FrameToken(RenderFrameLifecycle* lifecycle, RenderFrameSerial serial, RenderFrameSlot slot,
               std::uint64_t generation) noexcept;

    RenderFrameLifecycle* lifecycle_ = nullptr;
    RenderFrameSerial serial_{};
    RenderFrameSlot slot_{};
    std::uint64_t generation_ = 0;
};

enum class RenderFrameLifecycleState : std::uint8_t {
    Idle,
    FrameBeginning,
    OutputsAcquired,
    GraphBuilding,
    SubmissionPrepared,
    Submitted,
    Presenting,
    Retiring,
    Aborting,
    DeviceLost,
    Destroyed,
};

struct RenderFrameLifecycleDesc {
    FramesInFlightConfig framesInFlight;
    FrameBackPressurePolicy backPressurePolicy = FrameBackPressurePolicy::RejectWhenUnsafe;
    OwnerThreadAccessPolicy ownerThreadPolicy = OwnerThreadAccessPolicy::SingleOwnerThread;
    OwnerThreadToken ownerToken{1};
    IFrameRetirementWaiter* retirementWaiter = nullptr;
};

class RenderFrameLifecycle {
  public:
    [[nodiscard]] static auto Create(const RenderFrameLifecycleDesc& desc)
        -> Result<RenderFrameLifecycle>;

    [[nodiscard]] auto BeginFrame(const RenderFrameBeginDesc& desc) -> Result<FrameToken>;
    [[nodiscard]] auto AcquireOutputs(const FrameToken& token) -> Result<void>;
    [[nodiscard]] auto BeginGraphBuild(const FrameToken& token) -> Result<void>;
    [[nodiscard]] auto PrepareSubmission(const FrameToken& token) -> Result<void>;
    [[nodiscard]] auto ConfirmGpuSubmission(RenderFrameSerial submittedSerial) -> Result<void>;
    [[nodiscard]] auto Present() -> Result<void>;
    [[nodiscard]] auto Abort(const FrameToken& token, RenderFrameAbortReason reason)
        -> Result<void>;
    [[nodiscard]] auto RetireFrame(RenderFrameSerial completedSerial) -> Result<void>;
    [[nodiscard]] auto MarkGpuFenceRetired(RenderFrameSerial completedSerial) -> Result<void>;
    /// Release one frame that did not submit GPU work. Cancellation is exact and may be
    /// out-of-order; it never advances LastRetiredSerial().
    [[nodiscard]] auto CancelUnsubmittedFrame(RenderFrameSerial canceledSerial) -> Result<void>;
    /// Explicitly wait for and retire every submitted frame. This is the only
    /// safe precondition for destroying generation-owned GPU resources.
    [[nodiscard]] auto DrainInFlightFrames() -> Result<void>;
    [[nodiscard]] auto NotifyDeviceLost(std::string message) -> Result<void>;
    /// Terminal device-loss teardown. Clears frame bookkeeping without reporting retirement or
    /// cancellation to subscribers because GPU completion can no longer be proven. Resource owners
    /// must destroy their whole device-owned generation after this transition, never reuse it.
    [[nodiscard]] auto AbandonDeviceLostFrames() -> Result<void>;
    [[nodiscard]] auto ValidateOwner(OwnerThreadToken token) const -> Result<void>;
    [[nodiscard]] auto ValidateToken(const FrameToken& token) const -> Result<void>;

    // Subscribe to push notifications when a slot retires (see IFrameRetirementSubscriber).
    // Multiple subscribers may be registered; registration order is preserved on dispatch.
    // A nullptr subscriber is rejected. Duplicate registration of the same pointer is rejected.
    // Subscribers must remain valid until unregistered; unregistering a never-registered pointer
    // is rejected. All dispatch happens on the thread that calls MarkGpuFenceRetired.
    [[nodiscard]] auto RegisterRetirementSubscriber(IFrameRetirementSubscriber* subscriber)
        -> Result<void>;
    [[nodiscard]] auto UnregisterRetirementSubscriber(IFrameRetirementSubscriber* subscriber)
        -> Result<void>;

    [[nodiscard]] auto State() const noexcept -> RenderFrameLifecycleState { return state_; }
    [[nodiscard]] auto CpuSubmitLead() const noexcept -> std::uint32_t {
        return desc_.framesInFlight.cpuSubmitLead;
    }
    [[nodiscard]] auto InFlightCount() const noexcept -> std::uint32_t { return inFlightCount_; }
    [[nodiscard]] auto LastRetiredSerial() const noexcept -> RenderFrameSerial {
        return lastRetiredSerial_;
    }
    [[nodiscard]] auto Diagnostics() const noexcept -> const RenderDiagnostics& {
        return diagnostics_;
    }

  private:
    explicit RenderFrameLifecycle(RenderFrameLifecycleDesc desc);

    [[nodiscard]] auto FailTransition(const char* transition) const -> Result<void>;
    [[nodiscard]] auto ResolveBackPressureBeforeFrame(RenderFrameSlot nextSlot) -> Result<void>;
    [[nodiscard]] auto RejectBackPressure(const char* diagnosticCode, std::string message)
        -> Result<void>;
    [[nodiscard]] auto WaitAndRetire(RenderFrameSerial serial, const char* diagnosticCode,
                                     std::string failureContext) -> Result<void>;
    [[nodiscard]] auto OldestInFlightSerial() const noexcept -> RenderFrameSerial;
    void ExpireActiveToken() noexcept;
    [[nodiscard]] auto ActiveSlotAvailable(RenderFrameSlot slot) const noexcept -> bool;

    enum class FrameSlotState : std::uint8_t {
        Free,
        ActiveUnsubmitted,
        SubmittedPending,
    };

    RenderFrameLifecycleDesc desc_{};
    RenderFrameLifecycleState state_ = RenderFrameLifecycleState::Idle;
    RenderFrameSerial nextSerial_{1};
    std::uint32_t nextFrameSlot_ = 0;
    RenderFrameSerial activeSerial_{};
    RenderFrameSlot activeSlot_{};
    std::uint64_t tokenGeneration_ = 1;
    std::uint32_t inFlightCount_ = 0;
    RenderFrameSerial lastRetiredSerial_{};
    std::vector<RenderFrameSerial> slotSerials_;
    std::vector<FrameSlotState> slotStates_;
    std::vector<IFrameRetirementSubscriber*> retirementSubscribers_;
    RenderDiagnostics diagnostics_;
};

[[nodiscard]] auto LifecycleStateName(RenderFrameLifecycleState state) noexcept -> const char*;

} // namespace duct::render
