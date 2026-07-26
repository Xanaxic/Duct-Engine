#pragma once

#include "rhi_handles.h"
#include "rhi_types.h"

#include "engine/core/error/result.h"
#include "engine/platform/window_id.h"

#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace duct::rhi {

class RHIDevice;

struct FrameResourceContext {
    std::uint32_t frameSlot = 0;
    std::uint32_t framesInFlight = 0;
    std::uint64_t frameSerial = 0;
};

struct GpuProgressValue {
    std::uint64_t value = 0;

    [[nodiscard]] constexpr auto IsValid() const noexcept -> bool { return value != 0; }
    [[nodiscard]] constexpr auto operator==(GpuProgressValue other) const noexcept -> bool {
        return value == other.value;
    }
    [[nodiscard]] constexpr auto operator!=(GpuProgressValue other) const noexcept -> bool {
        return !(*this == other);
    }
    [[nodiscard]] constexpr auto operator<(GpuProgressValue other) const noexcept -> bool {
        return value < other.value;
    }
    [[nodiscard]] constexpr auto operator>(GpuProgressValue other) const noexcept -> bool {
        return other < *this;
    }
    [[nodiscard]] constexpr auto operator<=(GpuProgressValue other) const noexcept -> bool {
        return !(other < *this);
    }
    [[nodiscard]] constexpr auto operator>=(GpuProgressValue other) const noexcept -> bool {
        return !(*this < other);
    }
};

enum class GpuQueueClass : std::uint8_t {
    Graphics,
    Compute,
    Copy,
};

struct GpuRetirementToken {
    GpuQueueClass queue = GpuQueueClass::Graphics;
    GpuProgressValue progress{};
    std::uint64_t frameSerial = 0;

    [[nodiscard]] constexpr auto IsValid() const noexcept -> bool { return progress.IsValid(); }
};

enum class PresentationPacingRole : std::uint8_t {
    PrimaryFramePacer,
    Follower,
};

struct PresentationTargetDesc {
    PresentMode preferredPresentMode = PresentMode::Fifo;
    PresentationPacingRole pacingRole = PresentationPacingRole::Follower;
    bool transferSource = false;
    std::string debugName;
};

struct PresentationTargetInfo {
    platform::WindowId windowId{};
    Format colorFormat = Format::Undefined;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    PresentMode actualPresentMode = PresentMode::Fifo;
    PresentationPacingRole pacingRole = PresentationPacingRole::Follower;
};

struct PresentationTargetRequest {
    PresentationTargetHandle target{};
};

enum class PresentationUnavailableReason : std::uint8_t {
    ZeroExtent,
    NotReady,
    OutOfDate,
    Occluded,
    SurfaceLost,
};

struct AcquiredPresentationTarget {
    PresentationTargetHandle target{};
    PresentationTargetInfo info{};
};

struct UnavailablePresentationTarget {
    PresentationTargetHandle target{};
    PresentationUnavailableReason reason = PresentationUnavailableReason::NotReady;
};

struct FailedPresentationTargetAcquire {
    PresentationTargetHandle target{};
    Error failure;
};

// Device-scoped proof that a presentation batch owns one active device frame. A live token must
// be consumed exactly once by AbortPresentationBatch or SubmitAndPresent.
class PresentationBatch final {
  public:
    PresentationBatch() noexcept = default;
    ~PresentationBatch();

    PresentationBatch(PresentationBatch&& other) noexcept;
    auto operator=(PresentationBatch&& other) noexcept -> PresentationBatch&;

    PresentationBatch(const PresentationBatch&) = delete;
    auto operator=(const PresentationBatch&) -> PresentationBatch& = delete;

    [[nodiscard]] auto IsValid() const noexcept -> bool {
        return owner_ != nullptr && serial_ != 0;
    }

  private:
    friend class RHIDevice;

    PresentationBatch(RHIDevice& owner, std::uint64_t serial) noexcept
        : owner_(&owner), serial_(serial) {}
    void Invalidate() noexcept {
        owner_ = nullptr;
        serial_ = 0;
    }

    RHIDevice* owner_ = nullptr;
    std::uint64_t serial_ = 0;
};

struct PresentationBatchActive {
    PresentationBatch batch;
    FrameResourceContext frame;
    std::vector<AcquiredPresentationTarget> acquired;
    std::vector<UnavailablePresentationTarget> unavailable;
    std::vector<FailedPresentationTargetAcquire> failed;
};

struct PresentationBatchInactive {
    std::vector<UnavailablePresentationTarget> unavailable;
    std::vector<FailedPresentationTargetAcquire> failed;
};

using BeginPresentationBatchOutcome =
    std::variant<PresentationBatchActive, PresentationBatchInactive>;

struct PresentedTarget {
    PresentationTargetHandle target{};
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    bool suboptimal = false;
};

enum class NotPresentedReason : std::uint8_t {
    OutOfDate,
    Occluded,
    SurfaceLost,
    StillDrawing,
};

struct NotPresentedTarget {
    PresentationTargetHandle target{};
    NotPresentedReason reason = NotPresentedReason::OutOfDate;
};

struct FailedPresentationTarget {
    PresentationTargetHandle target{};
    Error failure;
};

using PresentationTargetSubmitOutcome =
    std::variant<PresentedTarget, NotPresentedTarget, FailedPresentationTarget>;

class SubmittedPresentationBatch final {
  public:
    [[nodiscard]] static auto Create(GpuProgressValue progress,
                                     std::span<const PresentationTargetHandle> acquiredTargets,
                                     std::vector<PresentationTargetSubmitOutcome> targetOutcomes)
        -> Result<SubmittedPresentationBatch>;

    [[nodiscard]] auto Progress() const noexcept -> GpuProgressValue { return progress_; }
    [[nodiscard]] auto TargetOutcomes() const noexcept
        -> std::span<const PresentationTargetSubmitOutcome> {
        return targetOutcomes_;
    }
    [[nodiscard]] auto TakeTargetOutcomes() && noexcept
        -> std::vector<PresentationTargetSubmitOutcome> {
        return std::move(targetOutcomes_);
    }

  private:
    SubmittedPresentationBatch(GpuProgressValue progress,
                               std::vector<PresentationTargetSubmitOutcome> targetOutcomes)
        : progress_(progress), targetOutcomes_(std::move(targetOutcomes)) {}

    GpuProgressValue progress_{};
    std::vector<PresentationTargetSubmitOutcome> targetOutcomes_;
};

class RhiUntrackableSubmission {
  public:
    explicit RhiUntrackableSubmission(Error&& terminalError);

    [[nodiscard]] auto GetError() const noexcept -> const Error& { return terminalError_; }
    [[nodiscard]] auto TakeError() && -> Error { return std::move(terminalError_); }

  private:
    Error terminalError_;
};

using SubmitPresentationBatchOutcome =
    std::variant<SubmittedPresentationBatch, RhiUntrackableSubmission>;

struct PresentationTargetRetirementTicket {
    std::uint64_t serial = 0;

    [[nodiscard]] constexpr auto IsValid() const noexcept -> bool { return serial != 0; }
    friend constexpr auto operator==(PresentationTargetRetirementTicket,
                                     PresentationTargetRetirementTicket) noexcept -> bool = default;
};

enum class PresentationRetirementServiceMode : std::uint8_t {
    PollOnly,
    AllowPresentQueueDrain,
};

struct PresentationRetirementServiceResult {
    std::uint32_t retiredTicketCount = 0;
    bool presentQueueDrainRequired = false;
};

// Move-only factory result keeps the primary target explicitly named from the first public owner.
struct RHIDeviceCreateResult {
    RHIDeviceCreateResult(std::unique_ptr<RHIDevice> deviceValue,
                          PresentationTargetHandle primaryTarget) noexcept;
    ~RHIDeviceCreateResult();

    RHIDeviceCreateResult(RHIDeviceCreateResult&&) noexcept;
    auto operator=(RHIDeviceCreateResult&&) noexcept -> RHIDeviceCreateResult&;

    RHIDeviceCreateResult(const RHIDeviceCreateResult&) = delete;
    auto operator=(const RHIDeviceCreateResult&) -> RHIDeviceCreateResult& = delete;

    std::unique_ptr<RHIDevice> device;
    PresentationTargetHandle primaryPresentationTarget{};
};

} // namespace duct::rhi
