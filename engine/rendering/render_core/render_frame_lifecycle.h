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
    [[nodiscard]] virtual auto WaitForFrameRetirement(RenderFrameSerial serial)
        -> Result<void> = 0;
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
    [[nodiscard]] auto Submit(const FrameToken& token) -> Result<void>;
    [[nodiscard]] auto Present() -> Result<void>;
    [[nodiscard]] auto Abort(const FrameToken& token, RenderFrameAbortReason reason)
        -> Result<void>;
    [[nodiscard]] auto RetireFrame(RenderFrameSerial completedSerial) -> Result<void>;
    [[nodiscard]] auto MarkGpuFenceRetired(RenderFrameSerial completedSerial) -> Result<void>;
    [[nodiscard]] auto NotifyDeviceLost(std::string message) -> Result<void>;
    [[nodiscard]] auto ValidateOwner(OwnerThreadToken token) const -> Result<void>;
    [[nodiscard]] auto ValidateToken(const FrameToken& token) const -> Result<void>;

    [[nodiscard]] auto State() const noexcept -> RenderFrameLifecycleState { return state_; }
    [[nodiscard]] auto Diagnostics() const noexcept -> const RenderDiagnostics& {
        return diagnostics_;
    }

  private:
    explicit RenderFrameLifecycle(RenderFrameLifecycleDesc desc);

    [[nodiscard]] auto FailTransition(const char* transition) const -> Result<void>;
    [[nodiscard]] auto ResolveBackPressureBeforeFrame(RenderFrameSlot nextSlot)
        -> Result<void>;
    [[nodiscard]] auto RejectBackPressure(const char* diagnosticCode,
                                          std::string message) -> Result<void>;
    [[nodiscard]] auto WaitAndRetire(RenderFrameSerial serial, const char* diagnosticCode,
                                     std::string failureContext) -> Result<void>;
    [[nodiscard]] auto OldestInFlightSerial() const noexcept -> RenderFrameSerial;
    void ExpireActiveToken() noexcept;
    [[nodiscard]] auto ActiveSlotAvailable(RenderFrameSlot slot) const noexcept -> bool;

    RenderFrameLifecycleDesc desc_{};
    RenderFrameLifecycleState state_ = RenderFrameLifecycleState::Idle;
    RenderFrameSerial nextSerial_{1};
    RenderFrameSerial activeSerial_{};
    RenderFrameSlot activeSlot_{};
    std::uint64_t tokenGeneration_ = 1;
    std::uint32_t inFlightCount_ = 0;
    std::vector<RenderFrameSerial> slotSerials_;
    std::vector<bool> slotInUse_;
    RenderDiagnostics diagnostics_;
};

[[nodiscard]] auto LifecycleStateName(RenderFrameLifecycleState state) noexcept -> const char*;

} // namespace duct::render
