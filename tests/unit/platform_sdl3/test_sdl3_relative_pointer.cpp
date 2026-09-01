#include "engine/platform/sdl3/pointer_routing_sdl3_internal.h"
#include "engine/platform/sdl3/window_sdl3_internal.h"

#include <SDL3/SDL.h>

#include <cstdint>

#include <gtest/gtest.h>

namespace {

using duct::platform::WindowId;
using duct::platform::detail::PointerOwnersReleased;
using duct::platform::detail::SdlPlatformLifetimeState;
using duct::platform::detail::SdlRelativePointerController;
using duct::platform::detail::SdlRelativePointerOperations;

struct FakeRelativeState;
FakeRelativeState* gFakeRelativeState = nullptr;

struct FakeRelativeState {
    FakeRelativeState() { gFakeRelativeState = this; }
    ~FakeRelativeState() {
        if (gFakeRelativeState == this) {
            gFakeRelativeState = nullptr;
        }
    }

    FakeRelativeState(const FakeRelativeState&) = delete;
    auto operator=(const FakeRelativeState&) -> FakeRelativeState& = delete;

    bool active = false;
    bool failEnable = false;
    bool failDisable = false;
    bool reportActivation = true;
    int enableCalls = 0;
    int disableCalls = 0;
    int warpCalls = 0;
    float warpX = 0.0F;
    float warpY = 0.0F;
    float globalX = 300.0F;
    float globalY = 200.0F;
    int windowX = 100;
    int windowY = 50;
    SDL_Window* window = nullptr;
};

auto SDLCALL FakeSetRelative(SDL_Window* window, bool enabled) -> bool {
    if (gFakeRelativeState == nullptr || gFakeRelativeState->window != window) {
        return false;
    }
    if (enabled) {
        ++gFakeRelativeState->enableCalls;
        if (gFakeRelativeState->failEnable) {
            return false;
        }
        gFakeRelativeState->active = true;
        return true;
    }
    ++gFakeRelativeState->disableCalls;
    if (gFakeRelativeState->failDisable) {
        return false;
    }
    gFakeRelativeState->active = false;
    return true;
}

auto SDLCALL FakeGetRelative(SDL_Window* window) -> bool {
    return gFakeRelativeState != nullptr && gFakeRelativeState->window == window &&
           gFakeRelativeState->active && gFakeRelativeState->reportActivation;
}

auto SDLCALL FakeGetGlobalMouseState(float* x, float* y) -> SDL_MouseButtonFlags {
    if (gFakeRelativeState != nullptr) {
        if (x != nullptr) {
            *x = gFakeRelativeState->globalX;
        }
        if (y != nullptr) {
            *y = gFakeRelativeState->globalY;
        }
    }
    return 0;
}

auto SDLCALL FakeGetWindowPosition(SDL_Window* window, int* x, int* y) -> bool {
    if (gFakeRelativeState == nullptr || gFakeRelativeState->window != window) {
        return false;
    }
    if (x != nullptr) {
        *x = gFakeRelativeState->windowX;
    }
    if (y != nullptr) {
        *y = gFakeRelativeState->windowY;
    }
    return true;
}

void SDLCALL FakeWarpMouseInWindow(SDL_Window* window, float x, float y) {
    if (gFakeRelativeState == nullptr || gFakeRelativeState->window != window) {
        return;
    }
    ++gFakeRelativeState->warpCalls;
    gFakeRelativeState->warpX = x;
    gFakeRelativeState->warpY = y;
}

auto SDLCALL FakeGetError() -> const char* {
    return "injected relative pointer failure";
}

[[nodiscard]] auto FakeOperations() -> SdlRelativePointerOperations {
    return SdlRelativePointerOperations{
        .setRelativeMouseMode = &FakeSetRelative,
        .getRelativeMouseMode = &FakeGetRelative,
        .getGlobalMouseState = &FakeGetGlobalMouseState,
        .getWindowPosition = &FakeGetWindowPosition,
        .warpMouseInWindow = &FakeWarpMouseInWindow,
        .getError = &FakeGetError,
    };
}

[[nodiscard]] auto FakeWindow(std::uintptr_t value) -> SDL_Window* {
    return reinterpret_cast<SDL_Window*>(value);
}

TEST(SdlRelativePointerController, UnsupportedBackendFailsInsteadOfReportingSuccess) {
    FakeRelativeState state{};
    state.window = FakeWindow(1U);
    SdlRelativePointerController controller(FakeOperations());

    const WindowId targetId{.index = 1U, .generation = 1U};
    auto begin = controller.Begin(targetId, state.window);
    ASSERT_TRUE(begin.IsErr());
    EXPECT_EQ(begin.GetError().Code(), duct::ErrorCode::InvalidData);
    EXPECT_FALSE(controller.Target().has_value());
    EXPECT_EQ(state.enableCalls, 0);
}

TEST(SdlRelativePointerController, SecondWindowCannotStealTheActiveInterval) {
    FakeRelativeState state{};
    state.window = FakeWindow(2U);
    SdlRelativePointerController controller(FakeOperations());
    controller.Configure(true);

    const WindowId targetId{.index = 2U, .generation = 3U};
    const WindowId otherId{.index = 4U, .generation = 5U};
    ASSERT_TRUE(controller.Begin(targetId, state.window).IsOk());
    EXPECT_TRUE(controller.IsActiveFor(targetId));

    auto stolen = controller.Begin(otherId, FakeWindow(3U));
    ASSERT_TRUE(stolen.IsErr());
    EXPECT_EQ(stolen.GetError().Code(), duct::ErrorCode::InvalidState);
    EXPECT_TRUE(controller.IsActiveFor(targetId));
    EXPECT_EQ(state.enableCalls, 1);
}

TEST(SdlRelativePointerController, RepeatedBeginForTheSameWindowIsIdempotent) {
    FakeRelativeState state{};
    state.window = FakeWindow(4U);
    SdlRelativePointerController controller(FakeOperations());
    controller.Configure(true);

    const WindowId targetId{.index = 6U, .generation = 7U};
    ASSERT_TRUE(controller.Begin(targetId, state.window).IsOk());
    ASSERT_TRUE(controller.Begin(targetId, state.window).IsOk());
    EXPECT_EQ(state.enableCalls, 1);
}

TEST(SdlRelativePointerController, ReleaseRestoresThePositionCapturedAtBegin) {
    FakeRelativeState state{};
    state.window = FakeWindow(5U);
    state.globalX = 340.0F;
    state.globalY = 220.0F;
    state.windowX = 100;
    state.windowY = 50;
    SdlRelativePointerController controller(FakeOperations());
    controller.Configure(true);

    const WindowId targetId{.index = 8U, .generation = 9U};
    ASSERT_TRUE(controller.Begin(targetId, state.window).IsOk());
    ASSERT_TRUE(controller.Release().IsOk());

    EXPECT_EQ(state.warpCalls, 1);
    EXPECT_FLOAT_EQ(state.warpX, 240.0F);
    EXPECT_FLOAT_EQ(state.warpY, 170.0F);
    EXPECT_FALSE(controller.Target().has_value());
    EXPECT_EQ(state.disableCalls, 1);
}

TEST(SdlRelativePointerController, FocusLossReleasesOnlyTheOwningWindow) {
    FakeRelativeState state{};
    state.window = FakeWindow(6U);
    SdlRelativePointerController controller(FakeOperations());
    controller.Configure(true);

    const WindowId targetId{.index = 10U, .generation = 11U};
    const WindowId otherId{.index = 12U, .generation = 13U};
    ASSERT_TRUE(controller.Begin(targetId, state.window).IsOk());

    ASSERT_TRUE(controller.ObserveFocusLost(otherId).IsOk());
    EXPECT_TRUE(controller.IsActiveFor(targetId));

    ASSERT_TRUE(controller.ObserveFocusLost(targetId).IsOk());
    EXPECT_FALSE(controller.Target().has_value());
    EXPECT_FALSE(state.active);
}

TEST(SdlRelativePointerController, ReconciliationDropsOwnershipAfterNativeAutoRelease) {
    FakeRelativeState state{};
    state.window = FakeWindow(7U);
    SdlRelativePointerController controller(FakeOperations());
    controller.Configure(true);

    const WindowId targetId{.index = 14U, .generation = 15U};
    ASSERT_TRUE(controller.Begin(targetId, state.window).IsOk());
    ASSERT_TRUE(controller.ReconcileNativeState().IsOk());
    EXPECT_TRUE(controller.IsActiveFor(targetId));

    state.active = false;
    ASSERT_TRUE(controller.ReconcileNativeState().IsOk());
    EXPECT_FALSE(controller.Target().has_value());
}

TEST(SdlRelativePointerController, NativeFailureNeverInventsAnActiveInterval) {
    FakeRelativeState state{};
    state.window = FakeWindow(8U);
    state.failEnable = true;
    SdlRelativePointerController controller(FakeOperations());
    controller.Configure(true);

    const WindowId targetId{.index = 16U, .generation = 17U};
    auto begin = controller.Begin(targetId, state.window);
    ASSERT_TRUE(begin.IsErr());
    EXPECT_EQ(begin.GetError().Code(), duct::ErrorCode::PlatformFailure);
    EXPECT_FALSE(controller.Target().has_value());
    EXPECT_EQ(state.warpCalls, 0);
}

TEST(SdlRelativePointerController, ActivationThatDoesNotTakeEffectRollsBack) {
    FakeRelativeState state{};
    state.window = FakeWindow(9U);
    state.reportActivation = false;
    SdlRelativePointerController controller(FakeOperations());
    controller.Configure(true);

    const WindowId targetId{.index = 18U, .generation = 19U};
    auto begin = controller.Begin(targetId, state.window);
    ASSERT_TRUE(begin.IsErr());
    EXPECT_EQ(begin.GetError().Code(), duct::ErrorCode::PlatformFailure);
    EXPECT_FALSE(controller.Target().has_value());
    EXPECT_EQ(state.disableCalls, 1);
}

TEST(SdlRelativePointerController, ReleaseWithoutAnActiveIntervalIsANoOp) {
    FakeRelativeState state{};
    state.window = FakeWindow(10U);
    SdlRelativePointerController controller(FakeOperations());
    controller.Configure(true);

    ASSERT_TRUE(controller.Release().IsOk());
    EXPECT_EQ(state.disableCalls, 0);
    EXPECT_EQ(state.warpCalls, 0);
}

TEST(SdlRelativePointerController, NativeWindowStaysAliveWhileRelativeModeRetainsItsOwner) {
    FakeRelativeState state{};
    state.window = FakeWindow(11U);
    SdlRelativePointerController controller(FakeOperations());
    controller.Configure(true);

    const WindowId targetId{.index = 20U, .generation = 21U};
    ASSERT_TRUE(controller.Begin(targetId, state.window).IsOk());

    state.failDisable = true;
    auto release = controller.Release();
    ASSERT_TRUE(release.IsErr());
    EXPECT_EQ(controller.Target(), targetId);

    SdlPlatformLifetimeState lifetime{};
    lifetime.relativePointer = &controller;
    EXPECT_FALSE(PointerOwnersReleased(lifetime, targetId));

    state.failDisable = false;
    ASSERT_TRUE(controller.Release().IsOk());
    EXPECT_TRUE(PointerOwnersReleased(lifetime, targetId));
}

} // namespace
