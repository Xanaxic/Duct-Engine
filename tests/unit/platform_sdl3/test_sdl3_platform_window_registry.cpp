#include "engine/platform/event.h"
#include "engine/platform/platform.h"
#include "engine/platform/window.h"

#include <SDL3/SDL.h>

#include <gtest/gtest.h>

#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <utility>

namespace {

using duct::platform::Event;
using duct::platform::EventType;
using duct::platform::Platform;
using duct::platform::PlatformInitDesc;
using duct::platform::Window;
using duct::platform::WindowDesc;
using duct::platform::WindowInitialVisibility;
using duct::platform::WindowLogicalPosition;
using duct::platform::WindowShowActivation;
using duct::platform::WindowSurfaceIntent;
using duct::platform::WindowTaskbarMode;

[[nodiscard]] auto TryCreatePlatform(std::optional<Platform>& platform) -> bool {
    auto platformResult =
        Platform::Create(PlatformInitDesc{.appName = "M1 Platform Registry Test"});
    if (platformResult.IsErr()) {
        return false;
    }
    platform.emplace(std::move(platformResult).Unwrap());
    return true;
}

[[nodiscard]] auto CreateWindow(Platform& platform, const char* title) -> duct::Result<Window> {
    return platform.CreateWindow(WindowDesc{
        .title = title,
        .width = 320,
        .height = 240,
        .surfaceIntent = WindowSurfaceIntent::NativeHandleOnly,
        .initialVisibility = WindowInitialVisibility::Deferred,
    });
}

[[nodiscard]] auto CountEvents(const Platform& platform, EventType type,
                               duct::platform::WindowId id) -> std::size_t {
    std::size_t count = 0;
    for (const Event& event : platform.GetEvents()) {
        if (event.type == type && event.windowId == id) {
            ++count;
        }
    }
    return count;
}

} // namespace

TEST(SdlPlatformWindowRegistry, DefaultWindowHasInvalidTypedIdentity) {
    const Window window;
    EXPECT_FALSE(window.Id().IsValid());
}

TEST(SdlPlatformWindowRegistry, PlatformRejectsInvalidApplicationMetadata) {
    auto nullName = Platform::Create(PlatformInitDesc{.appName = nullptr});
    ASSERT_TRUE(nullName.IsErr());
    EXPECT_EQ(nullName.GetError().Code(), duct::ErrorCode::InvalidData);

    auto emptyName = Platform::Create(PlatformInitDesc{.appName = ""});
    ASSERT_TRUE(emptyName.IsErr());
    EXPECT_EQ(emptyName.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(SdlPlatformWindowRegistry, ShowActivationHintIsScopedToPlatformLifetime) {
    const char* originalShowHint = SDL_GetHint(SDL_HINT_WINDOW_ACTIVATE_WHEN_SHOWN);
    const std::optional<std::string> originalShow =
        originalShowHint != nullptr ? std::optional<std::string>{originalShowHint} : std::nullopt;
    const char* originalRaiseHint = SDL_GetHint(SDL_HINT_WINDOW_ACTIVATE_WHEN_RAISED);
    const std::optional<std::string> originalRaise =
        originalRaiseHint != nullptr ? std::optional<std::string>{originalRaiseHint} : std::nullopt;
    const auto restoreOriginalHints = [&]() -> bool {
        const bool showRestored =
            originalShow.has_value()
                ? SDL_SetHint(SDL_HINT_WINDOW_ACTIVATE_WHEN_SHOWN, originalShow->c_str())
                : SDL_ResetHint(SDL_HINT_WINDOW_ACTIVATE_WHEN_SHOWN);
        const bool raiseRestored =
            originalRaise.has_value()
                ? SDL_SetHint(SDL_HINT_WINDOW_ACTIVATE_WHEN_RAISED, originalRaise->c_str())
                : SDL_ResetHint(SDL_HINT_WINDOW_ACTIVATE_WHEN_RAISED);
        return showRestored && raiseRestored;
    };
    const bool showHintSet = SDL_SetHint(SDL_HINT_WINDOW_ACTIVATE_WHEN_SHOWN, "1");
    const bool raiseHintSet = SDL_SetHint(SDL_HINT_WINDOW_ACTIVATE_WHEN_RAISED, "0");
    if (!showHintSet || !raiseHintSet) {
        (void)restoreOriginalHints();
        GTEST_SKIP() << "SDL window-activation hints are externally overridden";
    }

    std::optional<Platform> platform;
    if (!TryCreatePlatform(platform)) {
        (void)restoreOriginalHints();
        GTEST_SKIP() << "No display server; cannot create SDL platform";
    }

    EXPECT_FALSE(SDL_GetHintBoolean(SDL_HINT_WINDOW_ACTIVATE_WHEN_SHOWN, true));
    EXPECT_TRUE(SDL_GetHintBoolean(SDL_HINT_WINDOW_ACTIVATE_WHEN_RAISED, false));
    platform.reset();
    EXPECT_TRUE(SDL_GetHintBoolean(SDL_HINT_WINDOW_ACTIVATE_WHEN_SHOWN, false));
    EXPECT_FALSE(SDL_GetHintBoolean(SDL_HINT_WINDOW_ACTIVATE_WHEN_RAISED, true));

    EXPECT_TRUE(restoreOriginalHints());
}

TEST(SdlPlatformWindowRegistry, PlatformExclusivelyOwnsProcessGlobalSdlLifetime) {
    std::optional<Platform> platform;
    if (!TryCreatePlatform(platform)) {
        GTEST_SKIP() << "No display server; cannot create SDL platform";
    }

    auto competing = Platform::Create(PlatformInitDesc{.appName = "M1 Competing Platform"});
    ASSERT_TRUE(competing.IsErr());
    EXPECT_EQ(competing.GetError().Code(), duct::ErrorCode::AlreadyExists);

    platform.reset();
    auto successor = Platform::Create(PlatformInitDesc{.appName = "M1 Successor Platform"});
    ASSERT_TRUE(successor.IsOk()) << successor.GetError().Message();
}

TEST(SdlPlatformWindowRegistry, InvalidCreationPoliciesFailBeforeNativeWindowCreation) {
    std::optional<Platform> platform;
    if (!TryCreatePlatform(platform)) {
        GTEST_SKIP() << "No display server; cannot create SDL windows";
    }

    auto nullTitle = platform->CreateWindow(WindowDesc{
        .title = nullptr,
        .surfaceIntent = WindowSurfaceIntent::NativeHandleOnly,
        .initialVisibility = WindowInitialVisibility::Deferred,
    });
    ASSERT_TRUE(nullTitle.IsErr());
    EXPECT_EQ(nullTitle.GetError().Code(), duct::ErrorCode::InvalidData);

    auto invalidVisibility = platform->CreateWindow(WindowDesc{
        .title = "M1 Invalid Visibility",
        .surfaceIntent = WindowSurfaceIntent::NativeHandleOnly,
        .initialVisibility = static_cast<WindowInitialVisibility>(255),
    });
    ASSERT_TRUE(invalidVisibility.IsErr());
    EXPECT_EQ(invalidVisibility.GetError().Code(), duct::ErrorCode::InvalidData);

    auto invalidTaskbar = platform->CreateWindow(WindowDesc{
        .title = "M1 Invalid Taskbar",
        .surfaceIntent = WindowSurfaceIntent::NativeHandleOnly,
        .initialVisibility = WindowInitialVisibility::Deferred,
        .taskbarMode = static_cast<WindowTaskbarMode>(255),
    });
    ASSERT_TRUE(invalidTaskbar.IsErr());
    EXPECT_EQ(invalidTaskbar.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(SdlPlatformWindowRegistry, DeferredWindowUsesStrictVisibilityTransitions) {
    std::optional<Platform> platform;
    if (!TryCreatePlatform(platform)) {
        GTEST_SKIP() << "No display server; cannot create SDL windows";
    }

    auto windowResult = CreateWindow(*platform, "M1 Deferred Visibility");
    ASSERT_TRUE(windowResult.IsOk()) << windowResult.GetError().Message();
    Window window = std::move(windowResult).Unwrap();

    auto visible = window.IsVisible();
    ASSERT_TRUE(visible.IsOk()) << visible.GetError().Message();
    EXPECT_FALSE(visible.Unwrap());
    EXPECT_TRUE(window.Hide().IsErr());

    auto show = window.Show(WindowShowActivation::NoActivate);
    ASSERT_TRUE(show.IsOk()) << show.GetError().Message();
    visible = window.IsVisible();
    ASSERT_TRUE(visible.IsOk()) << visible.GetError().Message();
    EXPECT_TRUE(visible.Unwrap());
    auto focused = window.IsFocused();
    ASSERT_TRUE(focused.IsOk()) << focused.GetError().Message();
    EXPECT_FALSE(focused.Unwrap());
    EXPECT_TRUE(window.Show(WindowShowActivation::NoActivate).IsErr());

    auto hide = window.Hide();
    ASSERT_TRUE(hide.IsOk()) << hide.GetError().Message();
    visible = window.IsVisible();
    ASSERT_TRUE(visible.IsOk()) << visible.GetError().Message();
    EXPECT_FALSE(visible.Unwrap());
    EXPECT_TRUE(window.Hide().IsErr());

    auto activateShow = window.Show(WindowShowActivation::Activate);
    ASSERT_TRUE(activateShow.IsOk()) << activateShow.GetError().Message();
    auto activate = window.Activate();
    ASSERT_TRUE(activate.IsOk()) << activate.GetError().Message();
    ASSERT_TRUE(window.Hide().IsOk());
}

TEST(SdlPlatformWindowRegistry, NonFocusableWindowRejectsActivationWithoutBecomingVisible) {
    std::optional<Platform> platform;
    if (!TryCreatePlatform(platform)) {
        GTEST_SKIP() << "No display server; cannot create SDL windows";
    }

    auto windowResult = platform->CreateWindow(WindowDesc{
        .title = "M1 Non Focusable",
        .width = 320,
        .height = 240,
        .surfaceIntent = WindowSurfaceIntent::NativeHandleOnly,
        .initialVisibility = WindowInitialVisibility::Deferred,
        .focusable = false,
    });
    ASSERT_TRUE(windowResult.IsOk()) << windowResult.GetError().Message();
    Window window = std::move(windowResult).Unwrap();

    auto activateShow = window.Show(WindowShowActivation::Activate);
    ASSERT_TRUE(activateShow.IsErr());
    EXPECT_EQ(activateShow.GetError().Code(), duct::ErrorCode::InvalidState);
    auto visible = window.IsVisible();
    ASSERT_TRUE(visible.IsOk()) << visible.GetError().Message();
    EXPECT_FALSE(visible.Unwrap());

    ASSERT_TRUE(window.Show(WindowShowActivation::NoActivate).IsOk());
    auto activate = window.Activate();
    ASSERT_TRUE(activate.IsErr());
    EXPECT_EQ(activate.GetError().Code(), duct::ErrorCode::InvalidState);
}

TEST(SdlPlatformWindowRegistry, WindowStateControlsValidateAndReachNativeWindow) {
    std::optional<Platform> platform;
    if (!TryCreatePlatform(platform)) {
        GTEST_SKIP() << "No display server; cannot create SDL windows";
    }

    auto windowResult = platform->CreateWindow(WindowDesc{
        .title = "M1 Window State",
        .width = 320,
        .height = 240,
        .surfaceIntent = WindowSurfaceIntent::NativeHandleOnly,
        .initialVisibility = WindowInitialVisibility::Deferred,
        .taskbarMode = WindowTaskbarMode::Utility,
        .alwaysOnTop = true,
    });
    ASSERT_TRUE(windowResult.IsOk()) << windowResult.GetError().Message();
    Window window = std::move(windowResult).Unwrap();

    auto nativeResult = window.GetNativeHandle();
    ASSERT_TRUE(nativeResult.IsOk()) << nativeResult.GetError().Message();
    auto* native = static_cast<SDL_Window*>(nativeResult.Unwrap());
    const SDL_WindowFlags flags = SDL_GetWindowFlags(native);
    EXPECT_NE(flags & SDL_WINDOW_UTILITY, 0U);
    EXPECT_NE(flags & SDL_WINDOW_ALWAYS_ON_TOP, 0U);
    EXPECT_NE(flags & SDL_WINDOW_HIDDEN, 0U);

    ASSERT_TRUE(window.SetTitle("M1 Renamed Window").IsOk());
    EXPECT_STREQ(SDL_GetWindowTitle(native), "M1 Renamed Window");
    EXPECT_TRUE(window.SetTitle(std::string_view{"bad\0title", 9}).IsErr());

    EXPECT_TRUE(window.SetOpacity(-0.01F).IsErr());
    EXPECT_TRUE(window.SetOpacity(1.01F).IsErr());
    EXPECT_TRUE(window.SetOpacity(std::numeric_limits<float>::quiet_NaN()).IsErr());
    auto validOpacity = window.SetOpacity(1.0F);
    if (validOpacity.IsErr()) {
        EXPECT_EQ(validOpacity.GetError().Code(), duct::ErrorCode::PlatformFailure);
    }
    ASSERT_TRUE(window.SetAlwaysOnTop(false).IsOk());
    EXPECT_EQ(SDL_GetWindowFlags(native) & SDL_WINDOW_ALWAYS_ON_TOP, 0U);
}

TEST(SdlPlatformWindowRegistry, WindowPositionUsesDesktopLogicalCoordinatesWhenSupported) {
    std::optional<Platform> platform;
    if (!TryCreatePlatform(platform)) {
        GTEST_SKIP() << "No display server; cannot create SDL windows";
    }

    auto windowResult = CreateWindow(*platform, "M1 Window Position");
    ASSERT_TRUE(windowResult.IsOk()) << windowResult.GetError().Message();
    Window window = std::move(windowResult).Unwrap();

    const std::string_view driver =
        SDL_GetCurrentVideoDriver() != nullptr ? SDL_GetCurrentVideoDriver() : "";
    const WindowLogicalPosition requested{.x = 80, .y = 90};
    auto setPosition = window.SetPosition(requested);
    if (driver != "windows" && driver != "x11") {
        ASSERT_TRUE(setPosition.IsErr());
        EXPECT_EQ(setPosition.GetError().Code(), duct::ErrorCode::InvalidData);
        EXPECT_TRUE(window.GetPosition().IsErr());
        return;
    }

    ASSERT_TRUE(setPosition.IsOk()) << setPosition.GetError().Message();
    ASSERT_TRUE(SDL_SyncWindow(static_cast<SDL_Window*>(window.GetNativeHandle().Unwrap())));
    auto position = window.GetPosition();
    ASSERT_TRUE(position.IsOk()) << position.GetError().Message();
    EXPECT_EQ(position.Unwrap().x, requested.x);
    EXPECT_EQ(position.Unwrap().y, requested.y);
}

TEST(SdlPlatformWindowRegistry, TwoLiveWindowsHaveDistinctTypedIdentitiesAndMoveKeepsLease) {
    std::optional<Platform> platform;
    if (!TryCreatePlatform(platform)) {
        GTEST_SKIP() << "No display server; cannot create SDL windows";
    }

    auto firstResult = CreateWindow(*platform, "M1 Registry First");
    auto secondResult = CreateWindow(*platform, "M1 Registry Second");
    ASSERT_TRUE(firstResult.IsOk()) << firstResult.GetError().Message();
    ASSERT_TRUE(secondResult.IsOk()) << secondResult.GetError().Message();
    Window first = std::move(firstResult).Unwrap();
    Window second = std::move(secondResult).Unwrap();

    ASSERT_TRUE(first.Id().IsValid());
    ASSERT_TRUE(second.Id().IsValid());
    EXPECT_NE(first.Id(), second.Id());

    const auto secondId = second.Id();
    Window moved = std::move(second);
    EXPECT_EQ(moved.Id(), secondId);
    EXPECT_FALSE(second.Id().IsValid());

    bool windowOperationRejected = false;
    bool pollRejected = false;
    bool createRejected = false;
    std::thread worker([&] {
        auto sizeResult = moved.GetLogicalSize();
        windowOperationRejected =
            sizeResult.IsErr() && sizeResult.GetError().Code() == duct::ErrorCode::InvalidState;

        auto pollResult = platform->PollEvents();
        pollRejected =
            pollResult.IsErr() && pollResult.GetError().Code() == duct::ErrorCode::InvalidState;

        auto createResult = CreateWindow(*platform, "M1 Registry Wrong Thread");
        createRejected =
            createResult.IsErr() && createResult.GetError().Code() == duct::ErrorCode::InvalidState;
    });
    worker.join();

    EXPECT_TRUE(windowOperationRejected);
    EXPECT_TRUE(pollRejected);
    EXPECT_TRUE(createRejected);
}

TEST(SdlPlatformWindowRegistry, AuxiliaryCloseIsTargetedAndDoesNotSetProcessQuit) {
    std::optional<Platform> platform;
    if (!TryCreatePlatform(platform)) {
        GTEST_SKIP() << "No display server; cannot create SDL windows";
    }

    auto primaryResult = CreateWindow(*platform, "M1 Close Primary");
    auto auxiliaryResult = CreateWindow(*platform, "M1 Close Auxiliary");
    ASSERT_TRUE(primaryResult.IsOk()) << primaryResult.GetError().Message();
    ASSERT_TRUE(auxiliaryResult.IsOk()) << auxiliaryResult.GetError().Message();
    Window primary = std::move(primaryResult).Unwrap();
    Window auxiliary = std::move(auxiliaryResult).Unwrap();

    ASSERT_TRUE(auxiliary.RequestClose().IsOk());
    auto poll = platform->PollEvents();
    ASSERT_TRUE(poll.IsOk()) << poll.GetError().Message();
    EXPECT_EQ(CountEvents(*platform, EventType::WindowClose, auxiliary.Id()), 1U);
    EXPECT_EQ(CountEvents(*platform, EventType::WindowClose, primary.Id()), 0U);
    EXPECT_FALSE(platform->ShouldQuit());

    SDL_Event quit{};
    quit.type = SDL_EVENT_QUIT;
    ASSERT_TRUE(SDL_PushEvent(&quit));
    poll = platform->PollEvents();
    ASSERT_TRUE(poll.IsOk()) << poll.GetError().Message();
    EXPECT_TRUE(platform->ShouldQuit());
}

TEST(SdlPlatformWindowRegistry, ResizeEventsRetainTheirOwningWindowIdentity) {
    std::optional<Platform> platform;
    if (!TryCreatePlatform(platform)) {
        GTEST_SKIP() << "No display server; cannot create SDL windows";
    }

    auto firstResult = CreateWindow(*platform, "M1 Resize First");
    auto secondResult = CreateWindow(*platform, "M1 Resize Second");
    ASSERT_TRUE(firstResult.IsOk()) << firstResult.GetError().Message();
    ASSERT_TRUE(secondResult.IsOk()) << secondResult.GetError().Message();
    Window first = std::move(firstResult).Unwrap();
    Window second = std::move(secondResult).Unwrap();

    auto firstNativeResult = first.GetNativeHandle();
    auto secondNativeResult = second.GetNativeHandle();
    ASSERT_TRUE(firstNativeResult.IsOk()) << firstNativeResult.GetError().Message();
    ASSERT_TRUE(secondNativeResult.IsOk()) << secondNativeResult.GetError().Message();
    auto* firstNative = static_cast<SDL_Window*>(firstNativeResult.Unwrap());
    auto* secondNative = static_cast<SDL_Window*>(secondNativeResult.Unwrap());

    SDL_Event firstResize{};
    firstResize.type = SDL_EVENT_WINDOW_RESIZED;
    firstResize.window.timestamp = SDL_GetTicksNS();
    firstResize.window.windowID = SDL_GetWindowID(firstNative);
    firstResize.window.data1 = 501;
    firstResize.window.data2 = 401;
    ASSERT_TRUE(SDL_PushEvent(&firstResize));

    SDL_Event secondResize{};
    secondResize.type = SDL_EVENT_WINDOW_RESIZED;
    secondResize.window.timestamp = SDL_GetTicksNS();
    secondResize.window.windowID = SDL_GetWindowID(secondNative);
    secondResize.window.data1 = 502;
    secondResize.window.data2 = 402;
    ASSERT_TRUE(SDL_PushEvent(&secondResize));

    auto poll = platform->PollEvents();
    ASSERT_TRUE(poll.IsOk()) << poll.GetError().Message();
    EXPECT_EQ(CountEvents(*platform, EventType::WindowResize, first.Id()), 1U);
    EXPECT_EQ(CountEvents(*platform, EventType::WindowResize, second.Id()), 1U);
}

TEST(SdlPlatformWindowRegistry, LateEventForDestroyedWindowIsDiscarded) {
    std::optional<Platform> platform;
    if (!TryCreatePlatform(platform)) {
        GTEST_SKIP() << "No display server; cannot create SDL windows";
    }

    auto windowResult = CreateWindow(*platform, "M1 Destroyed Window");
    ASSERT_TRUE(windowResult.IsOk()) << windowResult.GetError().Message();
    std::optional<Window> window;
    window.emplace(std::move(windowResult).Unwrap());
    const auto retiredId = window->Id();
    auto nativeResult = window->GetNativeHandle();
    ASSERT_TRUE(nativeResult.IsOk()) << nativeResult.GetError().Message();
    const SDL_WindowID retiredSdlId =
        SDL_GetWindowID(static_cast<SDL_Window*>(nativeResult.Unwrap()));
    ASSERT_NE(retiredSdlId, 0U);
    window.reset();

    SDL_Event lateResize{};
    lateResize.type = SDL_EVENT_WINDOW_RESIZED;
    lateResize.window.timestamp = SDL_GetTicksNS();
    lateResize.window.windowID = retiredSdlId;
    lateResize.window.data1 = 640;
    lateResize.window.data2 = 480;
    ASSERT_TRUE(SDL_PushEvent(&lateResize));

    auto poll = platform->PollEvents();
    ASSERT_TRUE(poll.IsOk()) << poll.GetError().Message();
    EXPECT_EQ(CountEvents(*platform, EventType::WindowResize, retiredId), 0U);
}
