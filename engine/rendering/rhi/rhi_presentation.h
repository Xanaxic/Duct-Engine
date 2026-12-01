#pragma once

#include "rhi_handles.h"
#include "rhi_types.h"

#include "engine/core/error/result.h"
#include "engine/platform/window_id.h"

#include <array>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace duct::rhi {

class Device;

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

inline constexpr std::size_t kGpuQueueCount = 3;

[[nodiscard]] constexpr auto QueueIndex(GpuQueueClass queue) noexcept -> std::size_t {
    return static_cast<std::size_t>(queue);
}

struct QueuePoint {
    GpuQueueClass queue = GpuQueueClass::Graphics;
    std::uint64_t value = 0;
    std::uint64_t deviceGeneration = 0;
};

struct GpuFrontier {
    std::array<std::uint64_t, kGpuQueueCount> values{};
    std::uint64_t deviceGeneration = 0;

    [[nodiscard]] constexpr auto IsEmpty() const noexcept -> bool {
        return values[0] == 0 && values[1] == 0 && values[2] == 0;
    }

    [[nodiscard]] constexpr auto operator==(const GpuFrontier&) const noexcept -> bool = default;
};

[[nodiscard]] constexpr auto FrontierAt(QueuePoint point) noexcept -> GpuFrontier {
    GpuFrontier result{.deviceGeneration = point.deviceGeneration};
    result.values[QueueIndex(point.queue)] = point.value;
    return result;
}

[[nodiscard]] constexpr auto Completed(GpuFrontier done, GpuFrontier need) noexcept -> bool {
    if (need.IsEmpty())
        return true;
    if (need.deviceGeneration == 0 || done.deviceGeneration != need.deviceGeneration)
        return false;
    for (std::size_t queue = 0; queue < kGpuQueueCount; ++queue) {
        if (done.values[queue] < need.values[queue])
            return false;
    }
    return true;
}

// Call only with points from a single device generation. Empty frontiers carry no usage.
[[nodiscard]] constexpr auto Join(GpuFrontier a, GpuFrontier b) noexcept -> GpuFrontier {
    if (a.IsEmpty())
        return b;
    if (b.IsEmpty())
        return a;
    if (a.deviceGeneration != b.deviceGeneration) {
        a.deviceGeneration = 0; // A mismatched join must never become completed work.
        return a;
    }
    for (std::size_t queue = 0; queue < kGpuQueueCount; ++queue) {
        if (b.values[queue] > a.values[queue])
            a.values[queue] = b.values[queue];
    }
    return a;
}

struct QueueCapabilities {
    bool graphics = false;
    bool compute = false;
    bool copy = false;
    std::array<std::uint32_t, 3> imageTransferGranularity{};
    std::uint32_t timestampValidBits = 0;
};

struct QueueTopology {
    std::array<GpuQueueClass, kGpuQueueCount> actual{};
    std::array<QueueCapabilities, kGpuQueueCount> channels{};
    bool exclusiveQueueOwnership = false;

    [[nodiscard]] constexpr auto Resolve(GpuQueueClass requested) const noexcept -> GpuQueueClass {
        return actual[QueueIndex(requested)];
    }
};

struct GpuRetirementToken {
    GpuFrontier frontier{};
    std::uint64_t frameSerial = 0;

    [[nodiscard]] constexpr auto IsValid() const noexcept -> bool {
        return !frontier.IsEmpty() && frontier.deviceGeneration != 0;
    }

    void Include(GpuRetirementToken use) noexcept {
        frontier = Join(frontier, use.frontier);
        if (use.frameSerial > frameSerial)
            frameSerial = use.frameSerial;
    }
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
    friend class Device;

    PresentationBatch(Device& owner, std::uint64_t serial) noexcept
        : owner_(&owner), serial_(serial) {}
    void Invalidate() noexcept {
        owner_ = nullptr;
        serial_ = 0;
    }

    Device* owner_ = nullptr;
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

class UntrackableSubmission {
  public:
    explicit UntrackableSubmission(Error&& terminalError);

    [[nodiscard]] auto GetError() const noexcept -> const Error& { return terminalError_; }
    [[nodiscard]] auto TakeError() && -> Error { return std::move(terminalError_); }

  private:
    Error terminalError_;
};

using SubmitPresentationBatchOutcome =
    std::variant<SubmittedPresentationBatch, UntrackableSubmission>;

// Err means no command lists were executed. An uncertain execution has no publishable point.
using SubmitQueueBatchOutcome = std::variant<QueuePoint, UntrackableSubmission>;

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
struct DeviceCreateResult {
    DeviceCreateResult(std::unique_ptr<Device> deviceValue,
                       PresentationTargetHandle primaryTarget) noexcept;
    ~DeviceCreateResult();

    DeviceCreateResult(DeviceCreateResult&&) noexcept;
    auto operator=(DeviceCreateResult&&) noexcept -> DeviceCreateResult&;

    DeviceCreateResult(const DeviceCreateResult&) = delete;
    auto operator=(const DeviceCreateResult&) -> DeviceCreateResult& = delete;

    std::unique_ptr<Device> device;
    PresentationTargetHandle primaryPresentationTarget{};
};

} // namespace duct::rhi
