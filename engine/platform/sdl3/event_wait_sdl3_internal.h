#pragma once

#include "engine/core/error/result.h"
#include "engine/platform/platform.h"

#include <SDL3/SDL.h>

#include <chrono>
#include <string_view>

namespace duct::platform::detail {

/// Injectable SDL boundary for deterministic wait outcome and native-error tests.
struct SdlEventWaitOperations {
    decltype(&SDL_WaitEventTimeout) waitEventTimeout = &SDL_WaitEventTimeout;
    decltype(&SDL_FlushEvent) flushEvent = &SDL_FlushEvent;
    decltype(&SDL_ClearError) clearError = &SDL_ClearError;
    decltype(&SDL_GetError) getError = &SDL_GetError;
};

/// Waits without removing the available SDL event from the queue.
[[nodiscard]] auto WaitForSdlEvent(std::chrono::milliseconds timeout,
                                   SdlEventWaitOperations operations = {})
    -> Result<PlatformEventWaitOutcome>;

/// Enforces exclusive, non-reentrant access to SDL event pumping and waiting.
class SdlEventPumpGuard final {
  public:
    [[nodiscard]] static auto Acquire(bool& active, std::string_view operation)
        -> Result<SdlEventPumpGuard>;

    SdlEventPumpGuard(SdlEventPumpGuard&& other) noexcept;
    auto operator=(SdlEventPumpGuard&& other) noexcept -> SdlEventPumpGuard&;
    ~SdlEventPumpGuard();

    SdlEventPumpGuard(const SdlEventPumpGuard&) = delete;
    auto operator=(const SdlEventPumpGuard&) -> SdlEventPumpGuard& = delete;

  private:
    explicit SdlEventPumpGuard(bool& active) noexcept;
    void Release() noexcept;

    bool* active_ = nullptr;
};

} // namespace duct::platform::detail
