#pragma once

#include "engine/core/error/error_code.h"
#include "engine/core/error/result.h"

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace duct::rhi {

struct DeviceLostInfo {
    ErrorCode error = ErrorCode::DeviceLost;
    std::string message;
};

struct DeviceLostObserverId {
    std::uint64_t value = 0;

    [[nodiscard]] bool IsValid() const noexcept { return value != 0; }
    [[nodiscard]] explicit operator bool() const noexcept { return IsValid(); }

    friend bool operator==(DeviceLostObserverId lhs, DeviceLostObserverId rhs) noexcept = default;
};

using DeviceLostObserverCallback = std::function<void(const DeviceLostInfo&)>;

// Shared observer helper for backend implementations. Notifications are snapshot-based so
// observers may unregister or add observers from callbacks without invalidating iteration.
class DeviceLostObserverRegistry {
  public:
    [[nodiscard]] auto Register(DeviceLostObserverCallback callback)
        -> Result<DeviceLostObserverId>;
    void Unregister(DeviceLostObserverId id) noexcept;
    // Direct notification requires confirmed native device loss. Software tracking failures
    // must drain submitted work first, because observers may immediately release GPU objects.
    void NotifyOnce(const DeviceLostInfo& info);
    void NotifyAfterGpuDrain(const DeviceLostInfo& info,
                             const std::function<Result<void>()>& drainSubmittedWork);

    [[nodiscard]] bool HasDeviceLost() const noexcept { return deviceLost_; }
    [[nodiscard]] auto GetDeviceLostInfo() const noexcept -> const DeviceLostInfo& {
        return deviceLostInfo_;
    }

  private:
    struct Entry {
        DeviceLostObserverId id;
        DeviceLostObserverCallback callback;
        bool notified = false;
    };

    std::uint64_t nextObserverId_ = 1;
    bool deviceLost_ = false;
    DeviceLostInfo deviceLostInfo_;
    std::vector<Entry> observers_;
};

} // namespace duct::rhi
