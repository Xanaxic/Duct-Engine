#include "rhi_device.h"

#include "engine/core/error/assert.h"

#include <algorithm>
#include <unordered_set>
#include <utility>

namespace duct::rhi {

namespace {

struct PresentationTargetHasher {
    [[nodiscard]] auto operator()(PresentationTargetHandle target) const noexcept -> std::size_t {
        return Hash(target);
    }
};

[[nodiscard]] auto TargetFromOutcome(const PresentationTargetSubmitOutcome& outcome) noexcept
    -> PresentationTargetHandle {
    return std::visit([](const auto& fact) { return fact.target; }, outcome);
}

} // namespace

PresentationBatch::~PresentationBatch() {
    if (IsValid()) {
        Fatal("RHI", "PresentationBatch destroyed without exactly-once terminalization");
    }
}

PresentationBatch::PresentationBatch(PresentationBatch&& other) noexcept
    : owner_(std::exchange(other.owner_, nullptr)), serial_(std::exchange(other.serial_, 0)) {}

auto PresentationBatch::operator=(PresentationBatch&& other) noexcept -> PresentationBatch& {
    if (this == &other) {
        return *this;
    }
    if (IsValid()) {
        Fatal("RHI", "PresentationBatch overwritten without exactly-once terminalization");
    }
    owner_ = std::exchange(other.owner_, nullptr);
    serial_ = std::exchange(other.serial_, 0);
    return *this;
}

auto SubmittedPresentationBatch::Create(GpuProgressValue progress,
                                        std::span<const PresentationTargetHandle> acquiredTargets,
                                        std::vector<PresentationTargetSubmitOutcome> targetOutcomes)
    -> Result<SubmittedPresentationBatch> {
    if (!progress.IsValid()) {
        return Result<SubmittedPresentationBatch>::Err(
            ErrorCode::InvalidData, "Submitted presentation batch requires valid GPU progress",
            ErrorSubsystem::Rendering);
    }
    if (acquiredTargets.empty() || acquiredTargets.size() != targetOutcomes.size()) {
        return Result<SubmittedPresentationBatch>::Err(
            ErrorCode::InvalidData,
            "Submitted presentation batch requires exactly one outcome per acquired target",
            ErrorSubsystem::Rendering);
    }

    std::unordered_set<PresentationTargetHandle, PresentationTargetHasher> acquired;
    acquired.reserve(acquiredTargets.size());
    for (PresentationTargetHandle target : acquiredTargets) {
        if (!target.IsValid() || !acquired.insert(target).second) {
            return Result<SubmittedPresentationBatch>::Err(
                ErrorCode::InvalidData,
                "Submitted presentation batch acquired target set is invalid or duplicated",
                ErrorSubsystem::Rendering);
        }
    }

    std::unordered_set<PresentationTargetHandle, PresentationTargetHasher> reported;
    reported.reserve(targetOutcomes.size());
    for (const PresentationTargetSubmitOutcome& outcome : targetOutcomes) {
        const PresentationTargetHandle target = TargetFromOutcome(outcome);
        if (!target.IsValid() || !acquired.contains(target) || !reported.insert(target).second) {
            return Result<SubmittedPresentationBatch>::Err(
                ErrorCode::InvalidData,
                "Submitted presentation batch target outcomes are stale, foreign, or duplicated",
                ErrorSubsystem::Rendering);
        }
        if (const auto* presented = std::get_if<PresentedTarget>(&outcome);
            presented != nullptr && (presented->width == 0 || presented->height == 0)) {
            return Result<SubmittedPresentationBatch>::Err(
                ErrorCode::InvalidData,
                "Presented target requires the exact non-zero presented extent",
                ErrorSubsystem::Rendering);
        }
    }

    return Result<SubmittedPresentationBatch>::Ok(
        SubmittedPresentationBatch(progress, std::move(targetOutcomes)));
}

UntrackableSubmission::UntrackableSubmission(Error&& terminalError)
    : terminalError_(std::move(terminalError)) {
    if (terminalError_.Code() != ErrorCode::DeviceLost) {
        Fatal("RHI", "Untrackable submission requires a terminal DeviceLost error");
    }
}

DeviceCreateResult::DeviceCreateResult(std::unique_ptr<Device> deviceValue,
                                       PresentationTargetHandle primaryTarget) noexcept
    : device(std::move(deviceValue)), primaryPresentationTarget(primaryTarget) {}

DeviceCreateResult::~DeviceCreateResult() = default;
DeviceCreateResult::DeviceCreateResult(DeviceCreateResult&&) noexcept = default;
auto DeviceCreateResult::operator=(DeviceCreateResult&&) noexcept -> DeviceCreateResult& = default;

auto Device::CreatePresentationBatchToken(std::uint64_t serial) -> PresentationBatch {
    if (serial == 0) {
        Fatal("RHI", "Presentation batch serial must be non-zero");
    }
    return PresentationBatch(*this, serial);
}

auto Device::ConsumePresentationBatchToken(PresentationBatch&& batch, std::uint64_t expectedSerial)
    -> Result<void> {
    if (batch.owner_ != this || batch.serial_ == 0 || batch.serial_ != expectedSerial) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Presentation batch token is stale or belongs to another device",
                                 ErrorSubsystem::Rendering);
    }
    batch.Invalidate();
    return Result<void>::Ok();
}

const char* BackendName(Backend backend) noexcept {
    switch (backend) {
    case Backend::Vulkan:
        return "Vulkan";
    case Backend::D3D12:
        return "D3D12";
    }
    return "Unknown";
}

const char* AdapterTypeName(AdapterType type) noexcept {
    switch (type) {
    case AdapterType::Unknown:
        return "Unknown";
    case AdapterType::Other:
        return "Other";
    case AdapterType::IntegratedGpu:
        return "Integrated GPU";
    case AdapterType::DiscreteGpu:
        return "Discrete GPU";
    case AdapterType::VirtualGpu:
        return "Virtual GPU";
    case AdapterType::Software:
        return "Software";
    }
    return "Unknown";
}

namespace {

[[nodiscard]] auto AdapterTypeScore(AdapterType type) noexcept -> int {
    switch (type) {
    case AdapterType::DiscreteGpu:
        return 1000;
    case AdapterType::IntegratedGpu:
        return 100;
    case AdapterType::VirtualGpu:
        return 50;
    case AdapterType::Software:
    case AdapterType::Other:
    case AdapterType::Unknown:
        return 0;
    }
    return 0;
}

[[nodiscard]] auto IsPreferredAdapter(const AdapterInfo& candidate,
                                      const AdapterInfo& current) noexcept -> bool {
    const int candidateScore = AdapterSelectionScore(candidate);
    const int currentScore = AdapterSelectionScore(current);
    if (candidateScore != currentScore) {
        return candidateScore > currentScore;
    }
    if (candidate.dedicatedMemoryBytes != current.dedicatedMemoryBytes) {
        return candidate.dedicatedMemoryBytes > current.dedicatedMemoryBytes;
    }
    return candidate.runtimeOrdinal < current.runtimeOrdinal;
}

} // namespace

int AdapterSelectionScore(const AdapterInfo& adapter) noexcept {
    return AdapterTypeScore(adapter.type) + static_cast<int>(adapter.maxTexture2DDimension / 1024u);
}

auto SelectDefaultAdapter(std::span<const AdapterInfo> adapters) -> Result<AdapterInfo> {
    const AdapterInfo* best = nullptr;
    for (const AdapterInfo& adapter : adapters) {
        if (!adapter.supportsRequiredFeatures) {
            continue;
        }
        if (!best || IsPreferredAdapter(adapter, *best)) {
            best = &adapter;
        }
    }

    if (!best) {
        return Result<AdapterInfo>::Err(
            ErrorCode::InvalidData,
            "SelectDefaultAdapter: no adapter supports the required RHI features",
            duct::ErrorSubsystem::Rendering);
    }
    return Result<AdapterInfo>::Ok(*best);
}

auto DeviceLostObserverRegistry::Register(DeviceLostObserverCallback callback)
    -> Result<DeviceLostObserverId> {
    if (!callback) {
        return Result<DeviceLostObserverId>::Err(
            ErrorCode::InvalidData, "RegisterDeviceLostObserver: callback must not be empty",
            duct::ErrorSubsystem::Rendering);
    }

    const DeviceLostObserverId id{nextObserverId_++};
    observers_.push_back(Entry{.id = id, .callback = std::move(callback)});

    if (deviceLost_) {
        for (Entry& observer : observers_) {
            if (observer.id == id) {
                observer.notified = true;
                observer.callback(deviceLostInfo_);
                break;
            }
        }
    }

    return Result<DeviceLostObserverId>::Ok(id);
}

void DeviceLostObserverRegistry::Unregister(DeviceLostObserverId id) noexcept {
    if (!id.IsValid()) {
        return;
    }
    const auto removeIt =
        std::remove_if(observers_.begin(), observers_.end(),
                       [id](const Entry& entry) noexcept { return entry.id == id; });
    observers_.erase(removeIt, observers_.end());
}

void DeviceLostObserverRegistry::NotifyAfterGpuDrain(
    const DeviceLostInfo& info, const std::function<Result<void>()>& drainSubmittedWork) {
    if (deviceLost_) {
        return;
    }
    auto drained = drainSubmittedWork();
    if (deviceLost_) {
        return;
    }
    if (drained.IsErr()) {
        // Continuing cleanup would destroy objects still referenced by a healthy GPU. The
        // backend must report native loss during the drain if completion is no longer possible.
        Fatal("RHI", Error(info.error, info.message, ErrorSubsystem::Rendering)
                         .WithRelated(std::move(drained).TakeError())
                         .WithContext("cannot safely release untrackable GPU work"));
    }
    NotifyOnce(info);
}

void DeviceLostObserverRegistry::NotifyOnce(const DeviceLostInfo& info) {
    if (!deviceLost_) {
        deviceLostInfo_ = info;
        deviceLost_ = true;
    }

    std::vector<Entry> snapshot;
    snapshot.reserve(observers_.size());
    for (const Entry& observer : observers_) {
        if (!observer.notified) {
            snapshot.push_back(observer);
        }
    }

    for (const Entry& observer : snapshot) {
        observer.callback(deviceLostInfo_);
        for (Entry& liveObserver : observers_) {
            if (liveObserver.id == observer.id) {
                liveObserver.notified = true;
                break;
            }
        }
    }
}

} // namespace duct::rhi
