#include "engine/platform/sdl3/window_registry_sdl3_internal.h"
#include "engine/platform/sdl3/window_sdl3_internal.h"

#include <SDL3/SDL.h>

#include <cstdint>
#include <string>

#include <gtest/gtest.h>

namespace {

using duct::platform::detail::BeginSdlWindowRetirement;
using duct::platform::detail::SdlWindowLifecycle;
using duct::platform::detail::SdlWindowRegistry;
using duct::platform::detail::SdlWindowRetirementOperations;

struct FakeRetirementState;
FakeRetirementState* gFakeRetirementState = nullptr;

struct FakeRetirementState {
    FakeRetirementState() { gFakeRetirementState = this; }
    ~FakeRetirementState() {
        if (gFakeRetirementState == this) {
            gFakeRetirementState = nullptr;
        }
    }

    FakeRetirementState(const FakeRetirementState&) = delete;
    auto operator=(const FakeRetirementState&) -> FakeRetirementState& = delete;

    SDL_WindowFlags flags = 0;
    bool hideSucceeds = true;
    std::string error;
    std::uint32_t getFlagsCalls = 0;
    std::uint32_t hideCalls = 0;
};

auto SDLCALL FakeGetWindowFlags(SDL_Window*) -> SDL_WindowFlags {
    if (gFakeRetirementState == nullptr) {
        return 0;
    }
    ++gFakeRetirementState->getFlagsCalls;
    return gFakeRetirementState->flags;
}

auto SDLCALL FakeHideWindow(SDL_Window*) -> bool {
    if (gFakeRetirementState == nullptr) {
        return false;
    }
    ++gFakeRetirementState->hideCalls;
    return gFakeRetirementState->hideSucceeds;
}

auto SDLCALL FakeGetError() -> const char* {
    return gFakeRetirementState != nullptr ? gFakeRetirementState->error.c_str()
                                           : "missing fake retirement state";
}

[[nodiscard]] auto FakeOperations() -> SdlWindowRetirementOperations {
    return SdlWindowRetirementOperations{
        .getWindowFlags = &FakeGetWindowFlags,
        .hideWindow = &FakeHideWindow,
        .getError = &FakeGetError,
    };
}

[[nodiscard]] auto FakeWindow() -> SDL_Window* {
    return reinterpret_cast<SDL_Window*>(static_cast<std::uintptr_t>(0x1));
}

TEST(SdlWindowRetirement, HideFailureReportsDiagnosticAfterIrreversibleTransition) {
    FakeRetirementState state{};
    state.hideSucceeds = false;
    state.error = "injected hide failure";

    SdlWindowRegistry registry;
    auto registered = registry.Register(FakeWindow(), 41, 100);
    ASSERT_TRUE(registered.IsOk()) << registered.GetError().Message();
    const auto windowId = registered.Unwrap();

    auto retirement =
        BeginSdlWindowRetirement(registry, windowId, FakeWindow(), 200, FakeOperations());

    ASSERT_TRUE(retirement.IsOk()) << retirement.GetError().Message();
    ASSERT_TRUE(retirement.Unwrap().nativeHideFailure.has_value());
    EXPECT_EQ(retirement.Unwrap().nativeHideFailure->Code(), duct::ErrorCode::PlatformFailure);
    EXPECT_NE(retirement.Unwrap().nativeHideFailure->Message().find(state.error),
              std::string::npos);
    EXPECT_EQ(state.getFlagsCalls, 1U);
    EXPECT_EQ(state.hideCalls, 1U);

    auto record = registry.Resolve(windowId);
    ASSERT_TRUE(record.IsOk()) << record.GetError().Message();
    EXPECT_EQ(record.Unwrap().get().lifecycle, SdlWindowLifecycle::Retiring);
    EXPECT_EQ(registry.GetLiveCount(), 0U);
    EXPECT_EQ(registry.GetLeaseCount(), 1U);

    auto repeated =
        BeginSdlWindowRetirement(registry, windowId, FakeWindow(), 300, FakeOperations());
    ASSERT_TRUE(repeated.IsErr());
    EXPECT_EQ(repeated.GetError().Code(), duct::ErrorCode::InvalidState);
    EXPECT_EQ(state.hideCalls, 1U);

    ASSERT_TRUE(registry.Release(windowId, 400).IsOk());
}

TEST(SdlWindowRetirement, AlreadyHiddenWindowTransitionsWithoutNativeHide) {
    FakeRetirementState state{};
    state.flags = SDL_WINDOW_HIDDEN;

    SdlWindowRegistry registry;
    auto registered = registry.Register(FakeWindow(), 42, 100);
    ASSERT_TRUE(registered.IsOk()) << registered.GetError().Message();
    const auto windowId = registered.Unwrap();

    auto retirement =
        BeginSdlWindowRetirement(registry, windowId, FakeWindow(), 200, FakeOperations());

    ASSERT_TRUE(retirement.IsOk()) << retirement.GetError().Message();
    EXPECT_FALSE(retirement.Unwrap().nativeHideFailure.has_value());
    EXPECT_EQ(state.getFlagsCalls, 1U);
    EXPECT_EQ(state.hideCalls, 0U);
    ASSERT_TRUE(registry.Release(windowId, 300).IsOk());
}

} // namespace
