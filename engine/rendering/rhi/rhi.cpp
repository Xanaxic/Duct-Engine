#include "rhi_device.h"

#include <algorithm>
#include <utility>

namespace duct::rhi {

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
