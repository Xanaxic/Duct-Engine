#include "engine/platform/sdl3/event_wait_sdl3_internal.h"

#include <limits>
#include <string>
#include <utility>

namespace duct::platform::detail {

auto WaitForSdlEvent(std::chrono::milliseconds timeout, SdlEventWaitOperations operations)
    -> Result<PlatformEventWaitOutcome> {
    if (timeout.count() < 0 || timeout.count() > static_cast<std::chrono::milliseconds::rep>(
                                                     std::numeric_limits<Sint32>::max())) {
        return Result<PlatformEventWaitOutcome>::Err(
            ErrorCode::InvalidData,
            "Event wait timeout must fit a non-negative SDL millisecond timeout",
            ErrorSubsystem::Platform);
    }
    if (operations.waitEventTimeout == nullptr || operations.flushEvent == nullptr ||
        operations.clearError == nullptr || operations.getError == nullptr) {
        return Result<PlatformEventWaitOutcome>::Err(ErrorCode::InvalidState,
                                                     "SDL event-wait operations are incomplete",
                                                     ErrorSubsystem::Platform);
    }

    operations.clearError();
    const bool eventAvailable =
        operations.waitEventTimeout(nullptr, static_cast<Sint32>(timeout.count()));
    std::string nativeError;
    if (!eventAvailable) {
        const char* errorText = operations.getError();
        if (errorText != nullptr) {
            nativeError = errorText;
        }
    }

    // SDL implements its poll/wait cycle with SDL_EVENT_POLL_SENTINEL. A non-consuming wait can
    // leave that sentinel in the queue; an event enqueued after the wait would then sit behind the
    // sentinel and SDL_PollEvent would not expose it until the following poll cycle. PollEvents is
    // Duct's only consumer, so remove only SDL's internal cycle marker before returning.
    operations.flushEvent(SDL_EVENT_POLL_SENTINEL);

    if (eventAvailable) {
        return Result<PlatformEventWaitOutcome>::Ok(PlatformEventWaitOutcome::EventAvailable);
    }

    if (!nativeError.empty()) {
        return Result<PlatformEventWaitOutcome>::Err(ErrorCode::PlatformFailure,
                                                     "SDL_WaitEventTimeout failed: " + nativeError,
                                                     ErrorSubsystem::Platform);
    }
    return Result<PlatformEventWaitOutcome>::Ok(PlatformEventWaitOutcome::TimedOut);
}

auto SdlEventPumpGuard::Acquire(bool& active, std::string_view operation)
    -> Result<SdlEventPumpGuard> {
    if (active) {
        return Result<SdlEventPumpGuard>::Err(
            ErrorCode::InvalidState,
            std::string(operation) + " cannot run while the SDL event pump is already active",
            ErrorSubsystem::Platform);
    }
    active = true;
    return Result<SdlEventPumpGuard>::Ok(SdlEventPumpGuard(active));
}

SdlEventPumpGuard::SdlEventPumpGuard(bool& active) noexcept : active_(&active) {}

SdlEventPumpGuard::SdlEventPumpGuard(SdlEventPumpGuard&& other) noexcept
    : active_(std::exchange(other.active_, nullptr)) {}

auto SdlEventPumpGuard::operator=(SdlEventPumpGuard&& other) noexcept -> SdlEventPumpGuard& {
    if (this != &other) {
        Release();
        active_ = std::exchange(other.active_, nullptr);
    }
    return *this;
}

SdlEventPumpGuard::~SdlEventPumpGuard() {
    Release();
}

void SdlEventPumpGuard::Release() noexcept {
    if (active_ != nullptr) {
        *active_ = false;
        active_ = nullptr;
    }
}

} // namespace duct::platform::detail
