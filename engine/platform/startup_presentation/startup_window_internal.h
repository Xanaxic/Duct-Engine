#pragma once

#include "engine/core/error/result.h"
#include "engine/platform/startup_presentation/startup_window.h"
#include "engine/platform/startup_presentation/startup_window_layout.h"

#include <chrono>
#include <cstdint>
#include <mutex>
#include <optional>

namespace duct::startup_presentation::detail {

[[nodiscard]] auto ValidateStartupSplashSpec(const StartupSplashSpec& spec) -> Result<void>;
[[nodiscard]] auto ValidateStartupSplashSnapshot(const StartupSplashSnapshot& snapshot)
    -> Result<void>;
// Exact rational comparison without overflow; callers must validate non-zero denominators.
[[nodiscard]] auto CompareStartupProgress(std::uint64_t leftNumerator,
                                          std::uint64_t leftDenominator,
                                          std::uint64_t rightNumerator,
                                          std::uint64_t rightDenominator) noexcept -> int;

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

enum class StartupWindowTerminalKind : std::uint8_t {
    Failed,
};

struct StartupWindowTerminalEvent {
    StartupWindowTerminalKind kind = StartupWindowTerminalKind::Failed;
    std::optional<Error> failure;
};

// The first native failure wins. It is delivered at most once to Update or Close, while IsTerminal
// remains true afterward so a failed presentation cannot accept more snapshots.
class StartupWindowTerminalMailbox final {
  public:
    StartupWindowTerminalMailbox() = default;

    StartupWindowTerminalMailbox(const StartupWindowTerminalMailbox&) = delete;
    auto operator=(const StartupWindowTerminalMailbox&) -> StartupWindowTerminalMailbox& = delete;
    StartupWindowTerminalMailbox(StartupWindowTerminalMailbox&&) = delete;
    auto operator=(StartupWindowTerminalMailbox&&) -> StartupWindowTerminalMailbox& = delete;

    void ReportFailure(Error error);
    [[nodiscard]] auto Take() -> std::optional<StartupWindowTerminalEvent>;
    [[nodiscard]] auto IsTerminal() const -> bool;

  private:
    mutable std::mutex mutex_;
    std::optional<StartupWindowTerminalKind> kind_;
    std::optional<Error> failure_;
    bool consumed_ = false;
};

#if defined(DUCT_PLATFORM_WINDOWS)

struct InjectedStartupWindowInitializationFailure {
    Error error;
};

enum class StartupWindowRevealState : std::uint8_t {
    Waiting,
    SuppressedForTest,
    Visible,
};

class StartupWindowFactory final {
  public:
    [[nodiscard]] static auto
    Create(StartupSplashSpec spec, StartupSplashSnapshot snapshot,
           std::shared_ptr<IStartupWindowEventSink> eventSink = nullptr,
           std::optional<InjectedStartupWindowInitializationFailure> injectedFailure = std::nullopt,
           std::optional<std::uint32_t> initialDpiOverride = std::nullopt,
           bool suppressRevealForTest = false) -> Result<StartupWindow>;
};

// Narrow integration seam for deterministic hidden-window lifetime and failure-path tests.
class StartupWindowTestAccess final {
  public:
    [[nodiscard]] static auto
    CreateHidden(StartupSplashSpec spec, StartupSplashSnapshot snapshot,
                 std::shared_ptr<IStartupWindowEventSink> eventSink = nullptr)
        -> Result<StartupWindow>;
    [[nodiscard]] static auto CreateWithInitializationFailure(StartupSplashSpec spec,
                                                              StartupSplashSnapshot snapshot,
                                                              Error error) -> Result<StartupWindow>;
    [[nodiscard]] static auto CreateWithInitialDpi(StartupSplashSpec spec,
                                                   StartupSplashSnapshot snapshot,
                                                   std::uint32_t dpi) -> Result<StartupWindow>;
    [[nodiscard]] static auto CurrentPhysicalLayout(StartupWindow& window)
        -> Result<StartupPhysicalLayout>;
    [[nodiscard]] static auto CurrentRevealState(StartupWindow& window)
        -> Result<StartupWindowRevealState>;
    [[nodiscard]] static auto WaitForRevealState(StartupWindow& window,
                                                 std::chrono::milliseconds timeout)
        -> Result<StartupWindowRevealState>;
    [[nodiscard]] static auto WaitForAnimationDraws(StartupWindow& window,
                                                    std::uint32_t additionalDraws,
                                                    std::chrono::milliseconds timeout)
        -> Result<void>;
    [[nodiscard]] static auto QueryNativeHitTestForTest(StartupWindow& window, std::int32_t clientX,
                                                        std::int32_t clientY,
                                                        std::chrono::milliseconds timeout)
        -> Result<std::int64_t>;
    [[nodiscard]] static auto RequestCompletedMoveForTest(StartupWindow& window,
                                                          std::int32_t windowLeft,
                                                          std::int32_t windowTop) -> Result<void>;
    [[nodiscard]] static auto RequestDpiChangeForTest(StartupWindow& window, std::uint32_t dpi,
                                                      StartupMonitorWorkArea workArea)
        -> Result<void>;
    [[nodiscard]] static auto ProbeResponsive(StartupWindow& window,
                                              std::chrono::milliseconds timeout) -> Result<void>;
    [[nodiscard]] static auto RequestUserClose(StartupWindow& window) -> Result<void>;
    [[nodiscard]] static auto InjectAsyncFailure(StartupWindow& window, Error error)
        -> Result<void>;
    [[nodiscard]] static auto InjectEndDrawRecreateFailures(StartupWindow& window,
                                                            std::uint32_t count) -> Result<void>;
    [[nodiscard]] static auto WaitForTerminal(StartupWindow& window,
                                              std::chrono::milliseconds timeout) -> Result<void>;
};

#endif

} // namespace duct::startup_presentation::detail
