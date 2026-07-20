#include "engine/platform/event.h"
#include "engine/platform/platform.h"
#include "engine/platform/window.h"

#include <SDL3/SDL.h>

#include <gtest/gtest.h>

#include <optional>
#include <string>
#include <thread>
#include <utility>

namespace {

using duct::platform::Event;
using duct::platform::EventType;
using duct::platform::Platform;
using duct::platform::PlatformInitDesc;
using duct::platform::Window;
using duct::platform::WindowDesc;
using duct::platform::WindowSurfaceIntent;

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
