#include "engine/platform/sdl3/pointer_routing_sdl3_internal.h"
#include "engine/platform/sdl3/window_sdl3_internal.h"

#include <SDL3/SDL.h>

#include <cstdint>
#include <optional>
#include <string>

#include <gtest/gtest.h>

namespace {

using duct::platform::PointerCaptureUpdateOutcome;
using duct::platform::PointerRoutingPolicy;
using duct::platform::WindowId;
using duct::platform::detail::PointerOwnersReleased;
using duct::platform::detail::SdlPlatformLifetimeState;
using duct::platform::detail::SdlPointerCaptureController;
using duct::platform::detail::SdlPointerCaptureOperations;
using duct::platform::detail::SdlPointerRoutingOwnership;

struct FakeCaptureState;
FakeCaptureState* gFakeCaptureState = nullptr;

struct FakeCaptureState {
    FakeCaptureState() { gFakeCaptureState = this; }
    ~FakeCaptureState() {
        if (gFakeCaptureState == this) {
            gFakeCaptureState = nullptr;
        }
    }

    FakeCaptureState(const FakeCaptureState&) = delete;
    auto operator=(const FakeCaptureState&) -> FakeCaptureState& = delete;

    bool active = false;
    bool failEnable = false;
    bool failDisable = false;
    bool exposeCaptureFlag = true;
    bool keyboardFocusAvailable = true;
    bool loseKeyboardFocusOnEnable = false;
    int enableCalls = 0;
    int disableCalls = 0;
    SDL_Window* target = nullptr;
    SDL_Window* mouseFocus = nullptr;
};

auto SDLCALL FakeCaptureMouse(bool enabled) -> bool {
    if (gFakeCaptureState == nullptr) {
        return false;
    }
    if (enabled) {
        ++gFakeCaptureState->enableCalls;
        if (gFakeCaptureState->loseKeyboardFocusOnEnable) {
            gFakeCaptureState->keyboardFocusAvailable = false;
            return false;
        }
        if (gFakeCaptureState->failEnable) {
            return false;
        }
        gFakeCaptureState->active = true;
        return true;
    }
    ++gFakeCaptureState->disableCalls;
    if (gFakeCaptureState->failDisable) {
        return false;
    }
    gFakeCaptureState->active = false;
    return true;
}

auto SDLCALL FakeGetWindowFlags(SDL_Window* window) -> SDL_WindowFlags {
    if (gFakeCaptureState != nullptr && gFakeCaptureState->active &&
        gFakeCaptureState->exposeCaptureFlag && gFakeCaptureState->target == window) {
        return SDL_WINDOW_MOUSE_CAPTURE;
    }
    return 0;
}

auto SDLCALL FakeGetMouseFocus() -> SDL_Window* {
    return gFakeCaptureState != nullptr ? gFakeCaptureState->mouseFocus : nullptr;
}

auto SDLCALL FakeGetError() -> const char* {
    return "injected pointer capture failure";
}

auto SDLCALL FakeGetKeyboardFocus() -> SDL_Window* {
    return gFakeCaptureState != nullptr && gFakeCaptureState->keyboardFocusAvailable
               ? gFakeCaptureState->target
               : nullptr;
}

[[nodiscard]] auto FakeOperations() -> SdlPointerCaptureOperations {
    return SdlPointerCaptureOperations{
        .captureMouse = &FakeCaptureMouse,
        .getWindowFlags = &FakeGetWindowFlags,
        .getMouseFocus = &FakeGetMouseFocus,
        .getKeyboardFocus = &FakeGetKeyboardFocus,
        .getError = &FakeGetError,
    };
}

class ScopedPointerHintSnapshot final {
  public:
    ScopedPointerHintSnapshot()
        : autoCapture_(Capture(SDL_HINT_MOUSE_AUTO_CAPTURE)),
          focusClickThrough_(Capture(SDL_HINT_MOUSE_FOCUS_CLICKTHROUGH)) {}

    ~ScopedPointerHintSnapshot() {
        Restore(SDL_HINT_MOUSE_FOCUS_CLICKTHROUGH, focusClickThrough_);
        Restore(SDL_HINT_MOUSE_AUTO_CAPTURE, autoCapture_);
    }

  private:
    [[nodiscard]] static auto Capture(const char* name) -> std::optional<std::string> {
        const char* value = SDL_GetHint(name);
        return value != nullptr ? std::optional<std::string>{value} : std::nullopt;
    }

    static void Restore(const char* name, const std::optional<std::string>& value) {
        if (value.has_value()) {
            (void)SDL_SetHint(name, value->c_str());
        } else {
            (void)SDL_ResetHint(name);
        }
    }

    std::optional<std::string> autoCapture_;
    std::optional<std::string> focusClickThrough_;
};

TEST(SdlPointerRoutingHints, SingleWindowDefaultDoesNotMutateProcessPolicy) {
    const ScopedPointerHintSnapshot restore;
    if (!SDL_SetHint(SDL_HINT_MOUSE_AUTO_CAPTURE, "1") ||
        !SDL_SetHint(SDL_HINT_MOUSE_FOCUS_CLICKTHROUGH, "0")) {
        GTEST_SKIP() << "SDL pointer hints are externally overridden";
    }

    auto ownership = SdlPointerRoutingOwnership::Acquire(PointerRoutingPolicy::SingleWindowDefault);
    ASSERT_TRUE(ownership.IsOk()) << ownership.GetError().Message();
    EXPECT_TRUE(SDL_GetHintBoolean(SDL_HINT_MOUSE_AUTO_CAPTURE, false));
    EXPECT_FALSE(SDL_GetHintBoolean(SDL_HINT_MOUSE_FOCUS_CLICKTHROUGH, true));
    auto token = std::move(ownership).Unwrap();
    token.reset();
    EXPECT_TRUE(SDL_GetHintBoolean(SDL_HINT_MOUSE_AUTO_CAPTURE, false));
    EXPECT_FALSE(SDL_GetHintBoolean(SDL_HINT_MOUSE_FOCUS_CLICKTHROUGH, true));
}

TEST(SdlPointerRoutingHints, CrossWindowDragOwnsAndRestoresExactProcessPolicy) {
    const ScopedPointerHintSnapshot restore;
    if (!SDL_SetHint(SDL_HINT_MOUSE_AUTO_CAPTURE, "1") ||
        !SDL_SetHint(SDL_HINT_MOUSE_FOCUS_CLICKTHROUGH, "0")) {
        GTEST_SKIP() << "SDL pointer hints are externally overridden";
    }

    auto ownership = SdlPointerRoutingOwnership::Acquire(PointerRoutingPolicy::CrossWindowDrag);
    ASSERT_TRUE(ownership.IsOk()) << ownership.GetError().Message();
    EXPECT_FALSE(SDL_GetHintBoolean(SDL_HINT_MOUSE_AUTO_CAPTURE, true));
    EXPECT_TRUE(SDL_GetHintBoolean(SDL_HINT_MOUSE_FOCUS_CLICKTHROUGH, false));
    auto token = std::move(ownership).Unwrap();
    token.reset();
    EXPECT_TRUE(SDL_GetHintBoolean(SDL_HINT_MOUSE_AUTO_CAPTURE, false));
    EXPECT_FALSE(SDL_GetHintBoolean(SDL_HINT_MOUSE_FOCUS_CLICKTHROUGH, true));
}

TEST(SdlPointerRoutingHints, UnknownPolicyFailsWithoutMutatingHints) {
    const ScopedPointerHintSnapshot restore;
    if (!SDL_SetHint(SDL_HINT_MOUSE_AUTO_CAPTURE, "1") ||
        !SDL_SetHint(SDL_HINT_MOUSE_FOCUS_CLICKTHROUGH, "0")) {
        GTEST_SKIP() << "SDL pointer hints are externally overridden";
    }

    auto ownership = SdlPointerRoutingOwnership::Acquire(static_cast<PointerRoutingPolicy>(255));
    ASSERT_TRUE(ownership.IsErr());
    EXPECT_EQ(ownership.GetError().Code(), duct::ErrorCode::InvalidData);
    EXPECT_TRUE(SDL_GetHintBoolean(SDL_HINT_MOUSE_AUTO_CAPTURE, false));
    EXPECT_FALSE(SDL_GetHintBoolean(SDL_HINT_MOUSE_FOCUS_CLICKTHROUGH, true));
}

TEST(SdlPointerCaptureController, RequiresForegroundWindowAndActiveButtonInterval) {
    FakeCaptureState state{};
    SdlPointerCaptureController controller(FakeOperations());
    controller.Configure(true);

    const WindowId targetId{.index = 1U, .generation = 2U};
    auto* target = reinterpret_cast<SDL_Window*>(static_cast<std::uintptr_t>(1U));
    auto* other = reinterpret_cast<SDL_Window*>(static_cast<std::uintptr_t>(2U));
    state.target = target;

    auto wrongForeground = controller.Begin(targetId, target, other, SDL_BUTTON_LMASK);
    ASSERT_TRUE(wrongForeground.IsOk());
    EXPECT_EQ(wrongForeground.Unwrap(), PointerCaptureUpdateOutcome::DeferredFocusChanged);
    auto noButton = controller.Begin(targetId, target, target, 0);
    ASSERT_TRUE(noButton.IsOk());
    EXPECT_EQ(noButton.Unwrap(), PointerCaptureUpdateOutcome::DeferredButtonReleased);
    EXPECT_EQ(state.enableCalls, 0);
}

TEST(SdlPointerCaptureController, ReleasesOnlyAfterCapturedButtonsAreUp) {
    FakeCaptureState state{};
    SdlPointerCaptureController controller(FakeOperations());
    controller.Configure(true);

    const WindowId targetId{.index = 3U, .generation = 4U};
    const WindowId otherId{.index = 5U, .generation = 6U};
    auto* target = reinterpret_cast<SDL_Window*>(static_cast<std::uintptr_t>(3U));
    auto* other = reinterpret_cast<SDL_Window*>(static_cast<std::uintptr_t>(4U));
    state.target = target;

    ASSERT_TRUE(controller.Begin(targetId, target, target, SDL_BUTTON_LMASK).IsOk());
    ASSERT_TRUE(controller.ObserveButtonDown(targetId, SDL_BUTTON_RIGHT).IsOk());
    EXPECT_TRUE(controller.Target().has_value());
    auto competing = controller.Begin(otherId, other, other, SDL_BUTTON_LMASK);
    ASSERT_TRUE(competing.IsErr());
    EXPECT_EQ(competing.GetError().Code(), duct::ErrorCode::InvalidState);

    ASSERT_TRUE(controller.ObserveButtonUp(targetId, SDL_BUTTON_LEFT).IsOk());
    EXPECT_TRUE(controller.Target().has_value());
    EXPECT_TRUE(state.active);
    ASSERT_TRUE(controller.ObserveButtonUp(targetId, SDL_BUTTON_RIGHT).IsOk());
    EXPECT_FALSE(controller.Target().has_value());
    EXPECT_FALSE(state.active);
    EXPECT_EQ(state.enableCalls, 1);
    EXPECT_EQ(state.disableCalls, 1);
}

TEST(SdlPointerCaptureController, FocusLossAndOwnedRetirementReleaseCapture) {
    FakeCaptureState state{};
    SdlPointerCaptureController controller(FakeOperations());
    controller.Configure(true);

    const WindowId targetId{.index = 7U, .generation = 8U};
    const WindowId otherId{.index = 9U, .generation = 10U};
    auto* target = reinterpret_cast<SDL_Window*>(static_cast<std::uintptr_t>(5U));
    state.target = target;

    ASSERT_TRUE(controller.Begin(targetId, target, target, SDL_BUTTON_LMASK).IsOk());
    ASSERT_TRUE(controller.ObserveFocusLost(otherId).IsOk());
    EXPECT_TRUE(controller.Target().has_value());
    ASSERT_TRUE(controller.ObserveFocusLost(targetId).IsOk());
    EXPECT_FALSE(controller.Target().has_value());

    ASSERT_TRUE(controller.Begin(targetId, target, target, SDL_BUTTON_LMASK).IsOk());
    ASSERT_TRUE(controller.ReleaseIfOwned(targetId).IsOk());
    EXPECT_FALSE(controller.Target().has_value());
}

TEST(SdlPointerCaptureController, ReconciliationClosesDroppedReleaseAndNativeAutoRelease) {
    FakeCaptureState state{};
    SdlPointerCaptureController controller(FakeOperations());
    controller.Configure(true);

    const WindowId targetId{.index = 13U, .generation = 14U};
    auto* target = reinterpret_cast<SDL_Window*>(static_cast<std::uintptr_t>(7U));
    state.target = target;

    ASSERT_TRUE(controller.Begin(targetId, target, target, SDL_BUTTON_LMASK).IsOk());
    ASSERT_TRUE(controller.ReconcileNativeState(SDL_BUTTON_LMASK).IsOk());
    EXPECT_TRUE(controller.Target().has_value());
    ASSERT_TRUE(controller.ReconcileNativeState(0).IsOk());
    EXPECT_FALSE(controller.Target().has_value());

    ASSERT_TRUE(controller.Begin(targetId, target, target, SDL_BUTTON_LMASK).IsOk());
    state.active = false;
    ASSERT_TRUE(controller.ReconcileNativeState(SDL_BUTTON_LMASK).IsOk());
    EXPECT_FALSE(controller.Target().has_value());
}

TEST(SdlPointerCaptureController, RepeatedBeginReacquiresAfterNativeAutoRelease) {
    FakeCaptureState state{};
    SdlPointerCaptureController controller(FakeOperations());
    controller.Configure(true);

    const WindowId targetId{.index = 15U, .generation = 16U};
    auto* target = reinterpret_cast<SDL_Window*>(static_cast<std::uintptr_t>(8U));
    state.target = target;

    ASSERT_TRUE(controller.Begin(targetId, target, target, SDL_BUTTON_LMASK).IsOk());
    state.active = false;
    ASSERT_TRUE(controller.Begin(targetId, target, target, SDL_BUTTON_LMASK).IsOk());
    EXPECT_EQ(controller.Target(), targetId);
    EXPECT_TRUE(state.active);
    EXPECT_EQ(state.enableCalls, 2);
}

TEST(SdlPointerCaptureController, NativeConfirmationRaceRollsBackAndDefers) {
    FakeCaptureState state{};
    SdlPointerCaptureController controller(FakeOperations());
    controller.Configure(true);

    const WindowId targetId{.index = 17U, .generation = 18U};
    auto* target = reinterpret_cast<SDL_Window*>(static_cast<std::uintptr_t>(9U));
    state.target = target;
    state.exposeCaptureFlag = false;

    auto begin = controller.Begin(targetId, target, target, SDL_BUTTON_LMASK);
    ASSERT_TRUE(begin.IsOk()) << begin.GetError().Message();
    EXPECT_EQ(begin.Unwrap(), PointerCaptureUpdateOutcome::DeferredFocusChanged);
    EXPECT_EQ(state.enableCalls, 1);
    EXPECT_EQ(state.disableCalls, 1);
    EXPECT_FALSE(state.active);
    EXPECT_FALSE(controller.Target().has_value());
}

TEST(SdlPointerCaptureController, NativeFailuresNeverInventSuccessfulState) {
    FakeCaptureState state{};
    SdlPointerCaptureController controller(FakeOperations());
    controller.Configure(true);

    const WindowId targetId{.index = 11U, .generation = 12U};
    auto* target = reinterpret_cast<SDL_Window*>(static_cast<std::uintptr_t>(6U));
    state.target = target;
    state.mouseFocus = target;
    state.failEnable = true;
    auto begin = controller.Begin(targetId, target, target, SDL_BUTTON_LMASK);
    ASSERT_TRUE(begin.IsErr());
    EXPECT_EQ(begin.GetError().Code(), duct::ErrorCode::PlatformFailure);
    EXPECT_FALSE(controller.Target().has_value());

    state.failEnable = false;
    ASSERT_TRUE(controller.Begin(targetId, target, target, SDL_BUTTON_LMASK).IsOk());
    state.failDisable = true;
    auto release = controller.Release();
    ASSERT_TRUE(release.IsErr());
    EXPECT_EQ(release.GetError().Code(), duct::ErrorCode::PlatformFailure);
    EXPECT_TRUE(controller.Target().has_value());
    EXPECT_TRUE(state.active);
}

TEST(SdlPointerCaptureController, KeyboardFocusLossDefersWhileMouseStillHoversTarget) {
    FakeCaptureState state;
    SdlPointerCaptureController controller(FakeOperations());
    controller.Configure(true);
    const WindowId targetId{21U, 22U};
    auto* target = reinterpret_cast<SDL_Window*>(static_cast<std::uintptr_t>(11U));
    state.target = state.mouseFocus = target;
    state.keyboardFocusAvailable = false;

    auto deferred = controller.Begin(targetId, target, target, SDL_BUTTON_LMASK);
    ASSERT_TRUE(deferred.IsOk()) << deferred.GetError().Message();
    EXPECT_EQ(deferred.Unwrap(), PointerCaptureUpdateOutcome::DeferredFocusChanged);
    EXPECT_EQ(state.enableCalls, 0);
    EXPECT_FALSE(controller.Target().has_value());

    state.keyboardFocusAvailable = true;
    state.loseKeyboardFocusOnEnable = true;
    auto raced = controller.Begin(targetId, target, target, SDL_BUTTON_LMASK);
    ASSERT_TRUE(raced.IsOk()) << raced.GetError().Message();
    EXPECT_EQ(raced.Unwrap(), PointerCaptureUpdateOutcome::DeferredFocusChanged);
    EXPECT_EQ(state.enableCalls, 1);
    EXPECT_FALSE(controller.Target().has_value());
}

TEST(SdlPointerCaptureController, FocusLossDuringNativeAcquireDefersRetry) {
    FakeCaptureState state{};
    SdlPointerCaptureController controller(FakeOperations());
    controller.Configure(true);

    const WindowId targetId{.index = 21U, .generation = 22U};
    auto* target = reinterpret_cast<SDL_Window*>(static_cast<std::uintptr_t>(11U));
    state.target = target;
    state.failEnable = true;

    auto begin = controller.Begin(targetId, target, target, SDL_BUTTON_LMASK);

    ASSERT_TRUE(begin.IsOk()) << begin.GetError().Message();
    EXPECT_EQ(begin.Unwrap(), PointerCaptureUpdateOutcome::DeferredFocusChanged);
    EXPECT_FALSE(controller.Target().has_value());
    EXPECT_FALSE(state.active);
}

TEST(SdlPointerCaptureController, NativeWindowStaysAliveWhileCaptureRetainsItsOwner) {
    FakeCaptureState state{};
    SdlPointerCaptureController controller(FakeOperations());
    controller.Configure(true);

    const WindowId targetId{.index = 19U, .generation = 20U};
    auto* target = reinterpret_cast<SDL_Window*>(static_cast<std::uintptr_t>(10U));
    state.target = target;
    ASSERT_TRUE(controller.Begin(targetId, target, target, SDL_BUTTON_LMASK).IsOk());

    state.failDisable = true;
    ASSERT_TRUE(controller.Release().IsErr());

    SdlPlatformLifetimeState lifetime{};
    lifetime.pointerCapture = &controller;
    EXPECT_FALSE(PointerOwnersReleased(lifetime, targetId));
}

} // namespace
