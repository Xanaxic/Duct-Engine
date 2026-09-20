#pragma once

#include "engine/platform/event.h"

#include <chrono>
#include <cstdint>
#include <optional>

namespace duct::app {

struct FramebufferExtent {
    std::uint32_t width = 0;
    std::uint32_t height = 0;
};

// Coalesces platform resize notifications without owning renderer state. Minimize publishes
// a zero extent even when the native framebuffer keeps its previous dimensions.
class WindowResizeCoalescer {
  public:
    using Clock = std::chrono::steady_clock;

    explicit WindowResizeCoalescer(platform::WindowId primaryWindowId = {}) noexcept
        : primaryWindowId_(primaryWindowId) {}

    void Observe(const platform::Event& event) noexcept;
    // Marks one complete PollEvents + Observe pass. Startup reveal logic uses the monotonic
    // generation to prove that at least one later event pump occurred after Show.
    void CompleteEventPump() noexcept;
    [[nodiscard]] auto TakeReadyExtent(Clock::time_point now) noexcept
        -> std::optional<FramebufferExtent>;
    // A restore is not guaranteed to emit a framebuffer-resize event when the restored size is
    // unchanged. Keep reconciliation pending until the caller has queried and applied a live,
    // non-zero framebuffer extent.
    [[nodiscard]] bool NeedsFramebufferExtentReconciliation() const noexcept;
    void ConfirmFramebufferExtentReconciled() noexcept;
    [[nodiscard]] bool IsInteractiveResize() const noexcept;
    [[nodiscard]] bool HasPendingExtent() const noexcept;
    [[nodiscard]] auto EventPumpGeneration() const noexcept -> std::uint64_t;

  private:
    static constexpr auto kInteractiveCommitInterval = std::chrono::milliseconds(33);

    std::optional<FramebufferExtent> pendingExtent_;
    std::optional<Clock::time_point> lastCommit_;
    bool interactiveResize_ = false;
    bool minimized_ = false;
    bool forceCommit_ = false;
    bool framebufferExtentReconciliationPending_ = false;
    std::uint64_t eventPumpGeneration_ = 0;
    platform::WindowId primaryWindowId_{};
};

} // namespace duct::app
