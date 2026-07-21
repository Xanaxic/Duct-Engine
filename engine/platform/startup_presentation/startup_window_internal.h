#pragma once

#include "engine/core/error/result.h"
#include "engine/platform/startup_presentation/startup_window.h"

#include <cstdint>
#include <mutex>
#include <optional>

namespace duct::startup_presentation::detail {

[[nodiscard]] auto ValidateStartupSplashSpec(const StartupSplashSpec& spec) -> Result<void>;
[[nodiscard]] auto ValidateStartupSplashSnapshot(const StartupSplashSnapshot& snapshot)
    -> Result<void>;

// One owned producer publishes immutable visual snapshots; the native window thread consumes only
// the newest pending value. Sequence and rational progress remain monotonic across consumed slots.
class LatestStartupSnapshotMailbox final {
  public:
    LatestStartupSnapshotMailbox() = default;

    LatestStartupSnapshotMailbox(const LatestStartupSnapshotMailbox&) = delete;
    auto operator=(const LatestStartupSnapshotMailbox&) -> LatestStartupSnapshotMailbox& = delete;
    LatestStartupSnapshotMailbox(LatestStartupSnapshotMailbox&&) = delete;
    auto operator=(LatestStartupSnapshotMailbox&&) -> LatestStartupSnapshotMailbox& = delete;

    [[nodiscard]] auto Publish(StartupSplashSnapshot snapshot) -> Result<void>;
    [[nodiscard]] auto TakeLatest() -> std::optional<StartupSplashSnapshot>;

  private:
    std::mutex mutex_;
    std::optional<StartupSplashSnapshot> latest_;
    std::optional<std::uint64_t> lastPublishedSequence_;
    std::uint64_t lastProgressNumerator_ = 0;
    std::uint64_t lastProgressDenominator_ = 1;
};

} // namespace duct::startup_presentation::detail
