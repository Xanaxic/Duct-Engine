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

// Coalesces platform resize notifications without owning any renderer state.
class WindowResizeCoordinator {
  public:
    using Clock = std::chrono::steady_clock;

    void Observe(const platform::Event& event) noexcept;
    [[nodiscard]] auto TakeReadyExtent(Clock::time_point now) noexcept
        -> std::optional<FramebufferExtent>;
    [[nodiscard]] bool IsInteractiveResize() const noexcept;

  private:
    static constexpr auto kInteractiveCommitInterval = std::chrono::milliseconds(33);

    std::optional<FramebufferExtent> pendingExtent_;
    std::optional<Clock::time_point> lastCommit_;
    bool interactiveResize_ = false;
    bool forceCommit_ = false;
};

} // namespace duct::app
