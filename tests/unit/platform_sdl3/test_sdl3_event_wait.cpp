#include "engine/platform/sdl3/event_wait_sdl3_internal.h"

#include <SDL3/SDL.h>

#include <chrono>
#include <limits>
#include <string>
#include <utility>

#include <gtest/gtest.h>

namespace {

using duct::platform::PlatformEventWaitOutcome;
using duct::platform::detail::SdlEventPumpGuard;
using duct::platform::detail::SdlEventWaitOperations;
using duct::platform::detail::WaitForSdlEvent;

struct FakeWaitState;
FakeWaitState* gFakeWaitState = nullptr;

struct FakeWaitState {
    FakeWaitState() { gFakeWaitState = this; }
    ~FakeWaitState() {
        if (gFakeWaitState == this) {
            gFakeWaitState = nullptr;
        }
    }

    FakeWaitState(const FakeWaitState&) = delete;
    auto operator=(const FakeWaitState&) -> FakeWaitState& = delete;

    bool eventAvailable = false;
    bool clearCalled = false;
    int waitCalls = 0;
    int flushCalls = 0;
    SDL_Event* receivedEvent = reinterpret_cast<SDL_Event*>(1);
    Sint32 receivedTimeout = -1;
    Uint32 flushedEventType = 0;
    std::string errorAfterWait;
    std::string currentError;
};

auto SDLCALL FakeWaitEventTimeout(SDL_Event* event, Sint32 timeout) -> bool {
    if (gFakeWaitState == nullptr) {
        return false;
    }
    ++gFakeWaitState->waitCalls;
    gFakeWaitState->receivedEvent = event;
    gFakeWaitState->receivedTimeout = timeout;
    gFakeWaitState->currentError = gFakeWaitState->errorAfterWait;
    return gFakeWaitState->eventAvailable;
}

auto SDLCALL FakeClearError() -> bool {
    if (gFakeWaitState != nullptr) {
        gFakeWaitState->clearCalled = true;
        gFakeWaitState->currentError.clear();
    }
    return true;
}

void SDLCALL FakeFlushEvent(Uint32 type) {
    if (gFakeWaitState != nullptr) {
        ++gFakeWaitState->flushCalls;
        gFakeWaitState->flushedEventType = type;
    }
}

auto SDLCALL FakeGetError() -> const char* {
    return gFakeWaitState != nullptr ? gFakeWaitState->currentError.c_str() : "missing fake state";
}

[[nodiscard]] auto FakeOperations() -> SdlEventWaitOperations {
    return SdlEventWaitOperations{
        .waitEventTimeout = &FakeWaitEventTimeout,
        .flushEvent = &FakeFlushEvent,
        .clearError = &FakeClearError,
        .getError = &FakeGetError,
    };
}

TEST(SdlEventWait, ReportsAvailableWithoutSupplyingAConsumerBuffer) {
    FakeWaitState state{};
    state.eventAvailable = true;

    auto result = WaitForSdlEvent(std::chrono::milliseconds(37), FakeOperations());

    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    EXPECT_EQ(result.Unwrap(), PlatformEventWaitOutcome::EventAvailable);
    EXPECT_TRUE(state.clearCalled);
    EXPECT_EQ(state.waitCalls, 1);
    EXPECT_EQ(state.receivedEvent, nullptr);
    EXPECT_EQ(state.receivedTimeout, 37);
    EXPECT_EQ(state.flushCalls, 1);
    EXPECT_EQ(state.flushedEventType, SDL_EVENT_POLL_SENTINEL);
}

TEST(SdlEventWait, DistinguishesTimeoutFromNativeFailure) {
    FakeWaitState state{};
    state.currentError = "stale error must be cleared";

    auto timedOut = WaitForSdlEvent(std::chrono::milliseconds(0), FakeOperations());
    ASSERT_TRUE(timedOut.IsOk()) << timedOut.GetError().Message();
    EXPECT_EQ(timedOut.Unwrap(), PlatformEventWaitOutcome::TimedOut);

    state.errorAfterWait = "injected event wait failure";
    auto failed = WaitForSdlEvent(std::chrono::milliseconds(1), FakeOperations());
    ASSERT_TRUE(failed.IsErr());
    EXPECT_EQ(failed.GetError().Code(), duct::ErrorCode::PlatformFailure);
    EXPECT_NE(std::string(failed.GetError().Message()).find(state.errorAfterWait),
              std::string::npos);
    EXPECT_EQ(state.flushCalls, 2);
}

TEST(SdlEventWait, RejectsInfiniteOrNarrowingTimeoutsBeforeCallingSdl) {
    FakeWaitState state{};

    auto negative = WaitForSdlEvent(std::chrono::milliseconds(-1), FakeOperations());
    ASSERT_TRUE(negative.IsErr());
    EXPECT_EQ(negative.GetError().Code(), duct::ErrorCode::InvalidData);

    const auto tooLarge = std::chrono::milliseconds(
        static_cast<std::chrono::milliseconds::rep>(std::numeric_limits<Sint32>::max()) + 1);
    auto overflow = WaitForSdlEvent(tooLarge, FakeOperations());
    ASSERT_TRUE(overflow.IsErr());
    EXPECT_EQ(overflow.GetError().Code(), duct::ErrorCode::InvalidData);
    EXPECT_EQ(state.waitCalls, 0);
}

TEST(SdlEventPumpGuard, RejectsReentrancyAndReleasesOnEveryScopeExit) {
    bool active = false;
    {
        auto firstResult = SdlEventPumpGuard::Acquire(active, "PollEvents");
        ASSERT_TRUE(firstResult.IsOk()) << firstResult.GetError().Message();
        auto first = std::move(firstResult).Unwrap();
        EXPECT_TRUE(active);

        auto nested = SdlEventPumpGuard::Acquire(active, "WaitForEvents");
        ASSERT_TRUE(nested.IsErr());
        EXPECT_EQ(nested.GetError().Code(), duct::ErrorCode::InvalidState);
    }
    EXPECT_FALSE(active);

    auto successor = SdlEventPumpGuard::Acquire(active, "WaitForEvents");
    ASSERT_TRUE(successor.IsOk()) << successor.GetError().Message();
}

} // namespace
