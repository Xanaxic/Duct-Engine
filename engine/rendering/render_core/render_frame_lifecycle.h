#pragma once

#include "engine/rendering/render_core/render_diagnostics.h"
#include "engine/rendering/render_core/render_runtime_contract.h"

#include <cstdint>
#include <string>
#include <vector>

namespace duct::render {

class FrameLifecycle;

class IFrameRetirementWaiter {
  public:
    virtual ~IFrameRetirementWaiter() = default;
    [[nodiscard]] virtual auto WaitForFrameRetirement(FrameSerial serial) -> Result<void> = 0;
};

// Push notification seam: the lifecycle (timing authority) emits this whenever
// FrameLifecycle::MarkGpuFenceRetired transitions a slot from in-flight to retired, or
// CancelUnsubmittedFrame releases a frame that never reached GPU submission.
// Subscribers (e.g. TransientResourcePool) use it to mark pool slots reusable without inventing
// a second retirement tracker. The lifecycle remains the sole owner of slot/serial state;
// subscribers must not mutate lifecycle state from within the callback. Notifications are
// delivered on the same thread that called the lifecycle operation.
class IFrameRetirementSubscriber {
  public:
    virtual ~IFrameRetirementSubscriber() = default;
    virtual void OnFrameSlotRetired(FrameSlot slot, FrameSerial serial) = 0;
    virtual void OnFrameSlotCanceled(FrameSlot slot, FrameSerial serial) = 0;
};

class FrameToken {
  public:
    FrameToken() = default;

    [[nodiscard]] auto GetFrameSlot() const -> Result<FrameSlot>;
    [[nodiscard]] auto GetFrameSerial() const -> Result<FrameSerial>;
    [[nodiscard]] auto GetResourceIdentity(const OutputId& outputId) const
        -> Result<FrameResourceIdentity>;

  private:
    friend class FrameLifecycle;

    FrameToken(FrameLifecycle* lifecycle, FrameSerial serial, FrameSlot slot,
               std::uint64_t generation) noexcept;

    FrameLifecycle* lifecycle_ = nullptr;
    FrameSerial serial_{};
    FrameSlot slot_{};
    std::uint64_t generation_ = 0;
};

enum class FrameLifecycleState : std::uint8_t {
    Idle,
    FrameBeginning,
    OutputsAcquired,
    GraphBuilding,
    SubmissionPrepared,
    Submitted,
    Presenting,
    Retiring,
    Aborting,
    // CPU frame-tracking terminal: in-flight slots can no longer be retired or cancelled
    // through the lifecycle. Does not mean the RHI backend is lost. Wait for still-healthy GPU
    // work with Device::IsDeviceLost(); abandon GPU generations only when that backend flag is set.
    DeviceLost,
    Destroyed,
};

struct FrameLifecycleDesc {
    FramesInFlightConfig framesInFlight;
    FrameBackPressurePolicy backPressurePolicy = FrameBackPressurePolicy::RejectWhenUnsafe;
    OwnerThreadAccessPolicy ownerThreadPolicy = OwnerThreadAccessPolicy::SingleOwnerThread;
    OwnerThreadToken ownerToken{1};
    IFrameRetirementWaiter* retirementWaiter = nullptr;
};

class FrameLifecycle {
  public:
    [[nodiscard]] static auto Create(const FrameLifecycleDesc& desc) -> Result<FrameLifecycle>;

    [[nodiscard]] auto BeginFrame(const FrameBeginDesc& desc) -> Result<FrameToken>;
    [[nodiscard]] auto AcquireOutputs(const FrameToken& token) -> Result<void>;
    [[nodiscard]] auto BeginGraphBuild(const FrameToken& token) -> Result<void>;
    [[nodiscard]] auto PrepareSubmission(const FrameToken& token) -> Result<void>;
    [[nodiscard]] auto ConfirmGpuSubmission(FrameSerial submittedSerial) -> Result<void>;
    [[nodiscard]] auto Present() -> Result<void>;
    [[nodiscard]] auto Abort(const FrameToken& token, FrameAbortReason reason) -> Result<void>;
    [[nodiscard]] auto RetireFrame(FrameSerial completedSerial) -> Result<void>;
    [[nodiscard]] auto MarkGpuFenceRetired(FrameSerial completedSerial) -> Result<void>;
    /// Release one frame that did not submit GPU work. Cancellation is exact and may be
    /// out-of-order; it never advances LastRetiredSerial().
    [[nodiscard]] auto CancelUnsubmittedFrame(FrameSerial canceledSerial) -> Result<void>;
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

    [[nodiscard]] auto State() const noexcept -> FrameLifecycleState { return state_; }
    [[nodiscard]] auto CpuSubmitLead() const noexcept -> std::uint32_t {
        return desc_.framesInFlight.cpuSubmitLead;
    }
    [[nodiscard]] auto InFlightCount() const noexcept -> std::uint32_t { return inFlightCount_; }
    [[nodiscard]] auto LastRetiredSerial() const noexcept -> FrameSerial {
        return lastRetiredSerial_;
    }
    [[nodiscard]] auto Diagnostics() const noexcept -> const ::duct::render::Diagnostics& {
        return diagnostics_;
    }

  private:
    explicit FrameLifecycle(FrameLifecycleDesc desc);

    [[nodiscard]] auto FailTransition(const char* transition) const -> Result<void>;
    [[nodiscard]] auto ResolveBackPressureBeforeFrame(FrameSlot nextSlot) -> Result<void>;
    [[nodiscard]] auto RejectBackPressure(const char* diagnosticCode, std::string message)
        -> Result<void>;
    [[nodiscard]] auto WaitAndRetire(FrameSerial serial, const char* diagnosticCode,
                                     std::string failureContext) -> Result<void>;
    [[nodiscard]] auto OldestInFlightSerial() const noexcept -> FrameSerial;
    void ExpireActiveToken() noexcept;
    [[nodiscard]] auto ActiveSlotAvailable(FrameSlot slot) const noexcept -> bool;

    enum class FrameSlotState : std::uint8_t {
        Free,
        ActiveUnsubmitted,
        SubmittedPending,
    };

    FrameLifecycleDesc desc_{};
    FrameLifecycleState state_ = FrameLifecycleState::Idle;
    FrameSerial nextSerial_{1};
    std::uint32_t nextFrameSlot_ = 0;
    FrameSerial activeSerial_{};
    FrameSlot activeSlot_{};
    std::uint64_t tokenGeneration_ = 1;
    std::uint32_t inFlightCount_ = 0;
    FrameSerial lastRetiredSerial_{};
    std::vector<FrameSerial> slotSerials_;
    std::vector<FrameSlotState> slotStates_;
    std::vector<IFrameRetirementSubscriber*> retirementSubscribers_;
    ::duct::render::Diagnostics diagnostics_;
};

[[nodiscard]] auto LifecycleStateName(FrameLifecycleState state) noexcept -> const char*;

} // namespace duct::render
