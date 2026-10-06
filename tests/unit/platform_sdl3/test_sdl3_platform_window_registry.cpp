#include "engine/platform/event.h"
#include "engine/platform/platform.h"
#include "engine/platform/window.h"

#include <SDL3/SDL.h>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
// commctrl.h requires the Win32 callback declarations from windows.h; keep this dependency order.
// clang-format off
#include <commctrl.h>
// clang-format on
#include <windowsx.h>
#ifdef CreateWindow
#undef CreateWindow
#endif
#endif

#include <gtest/gtest.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <iterator>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

namespace {

using duct::platform::Event;
using duct::platform::EventQueue;
using duct::platform::EventType;
using duct::platform::EventWaitOutcome;
using duct::platform::InitDesc;
using duct::platform::Platform;
using duct::platform::PointerRoutingPolicy;
using duct::platform::Window;
using duct::platform::WindowChromeMode;
using duct::platform::WindowDesc;
using duct::platform::WindowId;
using duct::platform::WindowInitialVisibility;
using duct::platform::WindowLogicalPosition;
using duct::platform::WindowPointerInputMode;
using duct::platform::WindowShowActivation;
using duct::platform::WindowSizeConstraints;
using duct::platform::WindowSurfaceIntent;
using duct::platform::WindowTaskbarMode;
using duct::platform::WindowWorkAreaPolicy;

#if defined(_WIN32)
constexpr UINT_PTR kChainedWindowSubclassId = 0x54455354;
constexpr UINT_PTR kConstraintWindowSubclassId = 0x53495A45;

struct WindowFrameTransitionCounter {
    std::uint32_t count = 0;
};

LRESULT CALLBACK ChainedWindowSubclassProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam,
                                           UINT_PTR, DWORD_PTR referenceData) {
    if (message == WM_NCACTIVATE && referenceData != 0) {
        auto* messages = reinterpret_cast<std::vector<std::pair<WPARAM, LPARAM>>*>(referenceData);
        messages->emplace_back(wParam, lParam);
    }
    return DefSubclassProc(hwnd, message, wParam, lParam);
}

LRESULT CALLBACK ConstraintWindowSubclassProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam,
                                              UINT_PTR, DWORD_PTR referenceData) {
    auto* counter = reinterpret_cast<WindowFrameTransitionCounter*>(referenceData);
    if (counter != nullptr && (message == WM_NCCALCSIZE || message == WM_WINDOWPOSCHANGING)) {
        ++counter->count;
    }
    return DefSubclassProc(hwnd, message, wParam, lParam);
}
#endif

[[nodiscard]] auto TryCreatePlatform(std::optional<Platform>& platform) -> bool {
    auto platformResult = Platform::Create(InitDesc{.appName = "M1 Platform Registry Test"});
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

[[nodiscard]] auto FindEvent(const Platform& platform, EventType type, WindowId id)
    -> std::vector<Event>::const_iterator {
    return std::find_if(
        platform.GetEvents().begin(), platform.GetEvents().end(),
        [&](const Event& event) { return event.type == type && event.windowId == id; });
}

struct NativeCreationEventInjection {
    std::atomic<bool> allowInjection{true};
    std::atomic<bool> injected{false};
    std::atomic<bool> pushSucceeded{false};
};

// Non-coalescible marker. WindowMoved payload cannot identify a creation-time event because the
// queue keeps only the last move fact for that WindowId.
constexpr SDL_Keycode kNativeCreationMarkerKey = SDLK_F12;

bool SDLCALL InjectWindowEventDuringNativeCreation(void* userdata, SDL_Event* event) {
    auto& injection = *static_cast<NativeCreationEventInjection*>(userdata);
    if (!injection.allowInjection.load(std::memory_order_acquire) ||
        event->type < SDL_EVENT_WINDOW_FIRST || event->type > SDL_EVENT_WINDOW_LAST ||
        event->window.windowID == 0) {
        return true;
    }

    bool expected = false;
    if (!injection.injected.compare_exchange_strong(expected, true, std::memory_order_acq_rel)) {
        return true;
    }

    SDL_Event marker{};
    marker.key.type = SDL_EVENT_KEY_DOWN;
    marker.key.timestamp = event->common.timestamp;
    marker.key.windowID = event->window.windowID;
    marker.key.scancode = SDL_SCANCODE_F12;
    marker.key.key = kNativeCreationMarkerKey;
    marker.key.down = true;
    injection.pushSucceeded.store(SDL_PushEvent(&marker), std::memory_order_release);
    return true;
}

} // namespace

TEST(SdlPlatformWindowRegistry, DefaultWindowHasInvalidTypedIdentity) {
    const Window window;
    EXPECT_FALSE(window.Id().IsValid());
}

TEST(SdlPlatformWindowRegistry, EventsQueuedDuringNativeCreationBelongToNewWindow) {
    std::optional<Platform> platform;
    if (!TryCreatePlatform(platform)) {
        GTEST_SKIP() << "No display server; cannot create SDL windows";
    }

    NativeCreationEventInjection injection;
    ASSERT_TRUE(SDL_AddEventWatch(InjectWindowEventDuringNativeCreation, &injection));
    auto windowResult = platform->CreateWindow(WindowDesc{
        .title = "M1 Native Creation Event Boundary",
        .width = 320,
        .height = 240,
        .surfaceIntent = WindowSurfaceIntent::NativeHandleOnly,
        .initialVisibility = WindowInitialVisibility::Visible,
    });
    injection.allowInjection.store(false, std::memory_order_release);
    SDL_RemoveEventWatch(InjectWindowEventDuringNativeCreation, &injection);

    ASSERT_TRUE(windowResult.IsOk()) << windowResult.GetError().Message();
    if (!injection.injected.load(std::memory_order_acquire)) {
        GTEST_SKIP() << "SDL backend emitted no window event during native creation";
    }
    ASSERT_TRUE(injection.pushSucceeded.load(std::memory_order_acquire));
    Window window = std::move(windowResult).Unwrap();

    auto poll = platform->PollEvents();
    ASSERT_TRUE(poll.IsOk()) << poll.GetError().Message();
    const auto marker = std::find_if(
        platform->GetEvents().begin(), platform->GetEvents().end(), [&](const Event& event) {
            return event.type == EventType::KeyDown && event.windowId == window.Id() &&
                   event.data.key.key == static_cast<std::int32_t>(kNativeCreationMarkerKey);
        });
    EXPECT_NE(marker, platform->GetEvents().end());
}

TEST(SdlPlatformWindowRegistry, PlatformRejectsInvalidApplicationMetadata) {
    auto nullName = Platform::Create(InitDesc{.appName = nullptr});
    ASSERT_TRUE(nullName.IsErr());
    EXPECT_EQ(nullName.GetError().Code(), duct::ErrorCode::InvalidData);

    auto emptyName = Platform::Create(InitDesc{.appName = ""});
    ASSERT_TRUE(emptyName.IsErr());
    EXPECT_EQ(emptyName.GetError().Code(), duct::ErrorCode::InvalidData);

    auto invalidPointerPolicy = Platform::Create(InitDesc{
        .appName = "M1 Invalid Pointer Policy",
        .pointerRouting = static_cast<PointerRoutingPolicy>(255),
    });
    ASSERT_TRUE(invalidPointerPolicy.IsErr());
    EXPECT_EQ(invalidPointerPolicy.GetError().Code(), duct::ErrorCode::InvalidData);

    auto zeroEventBudget = Platform::Create(InitDesc{
        .appName = "M1 Zero Event Budget",
        .eventQueueCapacity = 0,
    });
    ASSERT_TRUE(zeroEventBudget.IsErr());
    EXPECT_EQ(zeroEventBudget.GetError().Code(), duct::ErrorCode::InvalidData);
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

TEST(SdlPlatformWindowRegistry, PointerRoutingHintsFollowConfiguredPlatformLifetime) {
    const char* originalAutoHint = SDL_GetHint(SDL_HINT_MOUSE_AUTO_CAPTURE);
    const std::optional<std::string> originalAuto =
        originalAutoHint != nullptr ? std::optional<std::string>{originalAutoHint} : std::nullopt;
    const char* originalClickHint = SDL_GetHint(SDL_HINT_MOUSE_FOCUS_CLICKTHROUGH);
    const std::optional<std::string> originalClick =
        originalClickHint != nullptr ? std::optional<std::string>{originalClickHint} : std::nullopt;
    const auto restoreOriginalHints = [&]() -> bool {
        const bool autoApplied =
            originalAuto.has_value()
                ? SDL_SetHint(SDL_HINT_MOUSE_AUTO_CAPTURE, originalAuto->c_str())
                : SDL_ResetHint(SDL_HINT_MOUSE_AUTO_CAPTURE);
        const char* effectiveAuto = SDL_GetHint(SDL_HINT_MOUSE_AUTO_CAPTURE);
        const bool autoRestored =
            autoApplied ||
            (originalAuto.has_value() ? effectiveAuto != nullptr && effectiveAuto == *originalAuto
                                      : effectiveAuto == nullptr);
        const bool clickApplied =
            originalClick.has_value()
                ? SDL_SetHint(SDL_HINT_MOUSE_FOCUS_CLICKTHROUGH, originalClick->c_str())
                : SDL_ResetHint(SDL_HINT_MOUSE_FOCUS_CLICKTHROUGH);
        const char* effectiveClick = SDL_GetHint(SDL_HINT_MOUSE_FOCUS_CLICKTHROUGH);
        const bool clickRestored =
            clickApplied || (originalClick.has_value()
                                 ? effectiveClick != nullptr && effectiveClick == *originalClick
                                 : effectiveClick == nullptr);
        return autoRestored && clickRestored;
    };
    if (!SDL_SetHint(SDL_HINT_MOUSE_AUTO_CAPTURE, "1") ||
        !SDL_SetHint(SDL_HINT_MOUSE_FOCUS_CLICKTHROUGH, "0")) {
        (void)restoreOriginalHints();
        GTEST_SKIP() << "SDL pointer hints are externally overridden";
    }

    auto defaultResult = Platform::Create(InitDesc{
        .appName = "M1 Default Pointer Policy",
        .pointerRouting = PointerRoutingPolicy::SingleWindowDefault,
    });
    if (defaultResult.IsErr()) {
        (void)restoreOriginalHints();
        GTEST_SKIP() << "No display server; cannot create SDL platform";
    }
    std::optional<Platform> platform;
    platform.emplace(std::move(defaultResult).Unwrap());
    EXPECT_TRUE(SDL_GetHintBoolean(SDL_HINT_MOUSE_AUTO_CAPTURE, false));
    EXPECT_FALSE(SDL_GetHintBoolean(SDL_HINT_MOUSE_FOCUS_CLICKTHROUGH, true));
    platform.reset();
    EXPECT_TRUE(SDL_GetHintBoolean(SDL_HINT_MOUSE_AUTO_CAPTURE, false));
    EXPECT_FALSE(SDL_GetHintBoolean(SDL_HINT_MOUSE_FOCUS_CLICKTHROUGH, true));

    auto crossResult = Platform::Create(InitDesc{
        .appName = "M1 Cross Window Pointer Policy",
        .pointerRouting = PointerRoutingPolicy::CrossWindowDrag,
    });
    if (crossResult.IsErr()) {
        (void)restoreOriginalHints();
        FAIL() << crossResult.GetError().Message();
    }
    platform.emplace(std::move(crossResult).Unwrap());
    EXPECT_FALSE(SDL_GetHintBoolean(SDL_HINT_MOUSE_AUTO_CAPTURE, true));
    EXPECT_TRUE(SDL_GetHintBoolean(SDL_HINT_MOUSE_FOCUS_CLICKTHROUGH, false));
    platform.reset();
    EXPECT_TRUE(SDL_GetHintBoolean(SDL_HINT_MOUSE_AUTO_CAPTURE, false));
    EXPECT_FALSE(SDL_GetHintBoolean(SDL_HINT_MOUSE_FOCUS_CLICKTHROUGH, true));
    EXPECT_TRUE(restoreOriginalHints());
}

TEST(SdlPlatformWindowRegistry, PlatformExclusivelyOwnsProcessGlobalSdlLifetime) {
    std::optional<Platform> platform;
    if (!TryCreatePlatform(platform)) {
        GTEST_SKIP() << "No display server; cannot create SDL platform";
    }

    auto competing = Platform::Create(InitDesc{.appName = "M1 Competing Platform"});
    ASSERT_TRUE(competing.IsErr());
    EXPECT_EQ(competing.GetError().Code(), duct::ErrorCode::AlreadyExists);

    platform.reset();
    auto successor = Platform::Create(InitDesc{.appName = "M1 Successor Platform"});
    ASSERT_TRUE(successor.IsOk()) << successor.GetError().Message();
}

TEST(SdlPlatformWindowRegistry, WindowIdentityDoesNotAliasAcrossPlatformLifetimes) {
    WindowId staleId{};
    {
        std::optional<Platform> firstPlatform;
        if (!TryCreatePlatform(firstPlatform)) {
            GTEST_SKIP() << "No display server; cannot create SDL platform";
        }
        auto firstWindowResult = CreateWindow(*firstPlatform, "M1 First Platform Window");
        ASSERT_TRUE(firstWindowResult.IsOk()) << firstWindowResult.GetError().Message();
        Window firstWindow = std::move(firstWindowResult).Unwrap();
        staleId = firstWindow.Id();
    }

    std::optional<Platform> secondPlatform;
    ASSERT_TRUE(TryCreatePlatform(secondPlatform));
    auto secondWindowResult = CreateWindow(*secondPlatform, "M1 Second Platform Window");
    ASSERT_TRUE(secondWindowResult.IsOk()) << secondWindowResult.GetError().Message();
    Window secondWindow = std::move(secondWindowResult).Unwrap();

    EXPECT_NE(secondWindow.Id(), staleId);
    auto staleParentResult = secondPlatform->CreateWindow(WindowDesc{
        .title = "M1 Cross Platform Stale Parent",
        .width = 320,
        .height = 240,
        .surfaceIntent = WindowSurfaceIntent::NativeHandleOnly,
        .initialVisibility = WindowInitialVisibility::Deferred,
        .parent = staleId,
    });
    EXPECT_TRUE(staleParentResult.IsErr());
}

TEST(SdlPlatformWindowRegistry, DisplayQueryReturnsFreshOwnedValidatedSnapshots) {
    std::optional<Platform> platform;
    if (!TryCreatePlatform(platform)) {
        GTEST_SKIP() << "No display server; cannot query SDL display topology";
    }

    auto firstResult = platform->GetDisplays();
    ASSERT_TRUE(firstResult.IsOk()) << firstResult.GetError().Message();
    auto first = std::move(firstResult).Unwrap();
    ASSERT_FALSE(first.empty());

    std::size_t primaryCount = 0;
    for (std::size_t index = 0; index < first.size(); ++index) {
        const auto& display = first[index];
        EXPECT_TRUE(display.id.IsValid());
        EXPECT_GT(display.bounds.width, 0U);
        EXPECT_GT(display.bounds.height, 0U);
        EXPECT_GT(display.usableBounds.width, 0U);
        EXPECT_GT(display.usableBounds.height, 0U);
        EXPECT_TRUE(std::isfinite(display.dpiScale));
        EXPECT_GT(display.dpiScale, 0.0F);
        primaryCount += display.primary ? 1U : 0U;
        for (std::size_t other = index + 1; other < first.size(); ++other) {
            EXPECT_NE(display.id, first[other].id);
        }
    }
    EXPECT_EQ(primaryCount, 1U);

    const auto firstDisplayId = first.front().id;
    first.front().bounds.width = 0U;
    auto secondResult = platform->GetDisplays();
    ASSERT_TRUE(secondResult.IsOk()) << secondResult.GetError().Message();
    const auto second = std::move(secondResult).Unwrap();
    const auto matching =
        std::find_if(second.begin(), second.end(),
                     [firstDisplayId](const auto& d) { return d.id == firstDisplayId; });
    if (matching != second.end()) {
        EXPECT_GT(matching->bounds.width, 0U);
    }
}

TEST(SdlPlatformWindowRegistry, CapabilityQueryMatchesActiveVideoBackend) {
    std::optional<Platform> platform;
    if (!TryCreatePlatform(platform)) {
        GTEST_SKIP() << "No display server; cannot query SDL video capabilities";
    }

    auto result = platform->GetMultiWindowCapabilities();
    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    const auto capabilities = result.Unwrap();
    auto pointerRouting = platform->GetPointerRoutingPolicy();
    ASSERT_TRUE(pointerRouting.IsOk()) << pointerRouting.GetError().Message();
    EXPECT_EQ(pointerRouting.Unwrap(), PointerRoutingPolicy::SingleWindowDefault);
    const std::string_view driver =
        SDL_GetCurrentVideoDriver() != nullptr ? SDL_GetCurrentVideoDriver() : "";
    if (driver == "windows") {
        EXPECT_TRUE(capabilities.topLevelWindows);
        EXPECT_TRUE(capabilities.absoluteWindowPosition);
        EXPECT_TRUE(capabilities.globalMousePosition);
        EXPECT_TRUE(capabilities.hoveredWindowIdentity);
        EXPECT_TRUE(capabilities.crossWindowPointerCapture);
        EXPECT_TRUE(capabilities.pointerInputPassthrough);
        EXPECT_TRUE(capabilities.perWindowDpi);
        EXPECT_TRUE(capabilities.utilityWindows);
        EXPECT_TRUE(capabilities.parentWindows);
        EXPECT_TRUE(capabilities.borderlessWindows);
    }
}

TEST(SdlPlatformWindowRegistry, PointerQueriesRespectCapabilitiesAndTypedOwnership) {
    std::optional<Platform> platform;
    if (!TryCreatePlatform(platform)) {
        GTEST_SKIP() << "No display server; cannot query pointer state";
    }
    auto windowResult = CreateWindow(*platform, "M1 Pointer Query Window");
    ASSERT_TRUE(windowResult.IsOk()) << windowResult.GetError().Message();
    Window window = std::move(windowResult).Unwrap();

    auto capabilitiesResult = platform->GetMultiWindowCapabilities();
    ASSERT_TRUE(capabilitiesResult.IsOk()) << capabilitiesResult.GetError().Message();
    const auto capabilities = capabilitiesResult.Unwrap();

    auto position = platform->GetGlobalPointerPosition();
    if (capabilities.globalMousePosition) {
        ASSERT_TRUE(position.IsOk()) << position.GetError().Message();
        EXPECT_TRUE(std::isfinite(position.Unwrap().x));
        EXPECT_TRUE(std::isfinite(position.Unwrap().y));
    } else {
        ASSERT_TRUE(position.IsErr());
        EXPECT_EQ(position.GetError().Code(), duct::ErrorCode::InvalidData);
    }

    auto focus = platform->GetPointerFocusWindowId();
    if (capabilities.hoveredWindowIdentity) {
        ASSERT_TRUE(focus.IsOk()) << focus.GetError().Message();
        if (focus.Unwrap().has_value()) {
            EXPECT_EQ(*focus.Unwrap(), window.Id());
        }
    } else {
        ASSERT_TRUE(focus.IsErr());
        EXPECT_EQ(focus.GetError().Code(), duct::ErrorCode::InvalidData);
    }

    auto defaultCapture = platform->SetPointerCapture(window.Id());
    if (capabilities.crossWindowPointerCapture) {
        ASSERT_TRUE(defaultCapture.IsErr());
        EXPECT_EQ(defaultCapture.GetError().Code(), duct::ErrorCode::InvalidState);
    } else {
        ASSERT_TRUE(defaultCapture.IsErr());
        EXPECT_EQ(defaultCapture.GetError().Code(), duct::ErrorCode::InvalidData);
    }
}

TEST(SdlPlatformWindowRegistry, CrossWindowCaptureDefersNonForegroundWindow) {
    auto platformResult = Platform::Create(InitDesc{
        .appName = "M1 Pointer Capture Guard",
        .pointerRouting = PointerRoutingPolicy::CrossWindowDrag,
    });
    if (platformResult.IsErr()) {
        GTEST_SKIP() << "No display server; cannot validate pointer capture";
    }
    Platform platform = std::move(platformResult).Unwrap();
    auto pointerRouting = platform.GetPointerRoutingPolicy();
    ASSERT_TRUE(pointerRouting.IsOk()) << pointerRouting.GetError().Message();
    EXPECT_EQ(pointerRouting.Unwrap(), PointerRoutingPolicy::CrossWindowDrag);
    auto windowResult = CreateWindow(platform, "M1 Hidden Capture Target");
    ASSERT_TRUE(windowResult.IsOk()) << windowResult.GetError().Message();
    Window window = std::move(windowResult).Unwrap();

    auto capabilities = platform.GetMultiWindowCapabilities();
    ASSERT_TRUE(capabilities.IsOk()) << capabilities.GetError().Message();
    auto capture = platform.SetPointerCapture(window.Id());
    if (capabilities.Unwrap().crossWindowPointerCapture) {
        ASSERT_TRUE(capture.IsOk()) << capture.GetError().Message();
        EXPECT_EQ(capture.Unwrap(),
                  duct::platform::PointerCaptureUpdateOutcome::DeferredFocusChanged);
        EXPECT_TRUE(platform.SetPointerCapture(std::nullopt).IsOk());
    } else {
        ASSERT_TRUE(capture.IsErr());
        EXPECT_EQ(capture.GetError().Code(), duct::ErrorCode::InvalidData);
    }
}

TEST(SdlPlatformWindowRegistry, DisplayAndCapabilityQueriesRejectNonOwnerThread) {
    std::optional<Platform> platform;
    if (!TryCreatePlatform(platform)) {
        GTEST_SKIP() << "No display server; cannot validate SDL query thread affinity";
    }

    std::optional<duct::ErrorCode> displaysError;
    std::optional<duct::ErrorCode> capabilitiesError;
    std::optional<duct::ErrorCode> pointerRoutingError;
    std::optional<duct::ErrorCode> pointerPositionError;
    std::optional<duct::ErrorCode> pointerFocusError;
    std::optional<duct::ErrorCode> pointerCaptureError;
    std::thread worker([&]() {
        auto displays = platform->GetDisplays();
        if (displays.IsErr()) {
            displaysError = displays.GetError().Code();
        }
        auto capabilities = platform->GetMultiWindowCapabilities();
        if (capabilities.IsErr()) {
            capabilitiesError = capabilities.GetError().Code();
        }
        auto pointerRouting = platform->GetPointerRoutingPolicy();
        if (pointerRouting.IsErr()) {
            pointerRoutingError = pointerRouting.GetError().Code();
        }
        auto pointerPosition = platform->GetGlobalPointerPosition();
        if (pointerPosition.IsErr()) {
            pointerPositionError = pointerPosition.GetError().Code();
        }
        auto pointerFocus = platform->GetPointerFocusWindowId();
        if (pointerFocus.IsErr()) {
            pointerFocusError = pointerFocus.GetError().Code();
        }
        auto pointerCapture = platform->SetPointerCapture(std::nullopt);
        if (pointerCapture.IsErr()) {
            pointerCaptureError = pointerCapture.GetError().Code();
        }
    });
    worker.join();

    ASSERT_TRUE(displaysError.has_value());
    EXPECT_EQ(*displaysError, duct::ErrorCode::InvalidState);
    ASSERT_TRUE(capabilitiesError.has_value());
    EXPECT_EQ(*capabilitiesError, duct::ErrorCode::InvalidState);
    ASSERT_TRUE(pointerRoutingError.has_value());
    EXPECT_EQ(*pointerRoutingError, duct::ErrorCode::InvalidState);
    ASSERT_TRUE(pointerPositionError.has_value());
    EXPECT_EQ(*pointerPositionError, duct::ErrorCode::InvalidState);
    ASSERT_TRUE(pointerFocusError.has_value());
    EXPECT_EQ(*pointerFocusError, duct::ErrorCode::InvalidState);
    ASSERT_TRUE(pointerCaptureError.has_value());
    EXPECT_EQ(*pointerCaptureError, duct::ErrorCode::InvalidState);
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

    auto invalidPointerInput = platform->CreateWindow(WindowDesc{
        .title = "M1 Invalid Pointer Input",
        .surfaceIntent = WindowSurfaceIntent::NativeHandleOnly,
        .initialVisibility = WindowInitialVisibility::Deferred,
        .pointerInputMode = static_cast<WindowPointerInputMode>(255),
    });
    ASSERT_TRUE(invalidPointerInput.IsErr());
    EXPECT_EQ(invalidPointerInput.GetError().Code(), duct::ErrorCode::InvalidData);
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

#if defined(_WIN32)
TEST(SdlPlatformWindowRegistry, CustomChromeRegionMatchesFirstShowAndRestore) {
    std::optional<Platform> platform;
    if (!TryCreatePlatform(platform)) {
        GTEST_SKIP() << "No display server; cannot create SDL windows";
    }
    auto created = platform->CreateWindow(WindowDesc{
        .title = "Custom chrome rounded region",
        .width = 640,
        .height = 480,
        .surfaceIntent = WindowSurfaceIntent::NativeHandleOnly,
        .chromeMode = WindowChromeMode::CustomEditorChrome,
        .initialVisibility = WindowInitialVisibility::Deferred,
        .taskbarMode = WindowTaskbarMode::Utility,
    });
    ASSERT_TRUE(created.IsOk()) << created.GetError().Message();
    auto window = std::move(created).Unwrap();
    auto native = window.GetNativeHandle();
    ASSERT_TRUE(native.IsOk());
    auto* sdlWindow = static_cast<SDL_Window*>(native.Unwrap());
    auto hwnd = static_cast<HWND>(SDL_GetPointerProperty(
        SDL_GetWindowProperties(sdlWindow), SDL_PROP_WINDOW_WIN32_HWND_POINTER, nullptr));
    ASSERT_NE(hwnd, nullptr);
    auto checkRegion = [&]() {
        RECT client{};
        ASSERT_TRUE(GetClientRect(hwnd, &client));
        HRGN region = CreateRectRgn(0, 0, 0, 0);
        ASSERT_NE(region, nullptr);
        EXPECT_EQ(GetWindowRgn(hwnd, region), COMPLEXREGION);
        RECT bounds{};
        GetRgnBox(region, &bounds);
        EXPECT_EQ(bounds.right, client.right);
        EXPECT_EQ(bounds.bottom, client.bottom);
        EXPECT_FALSE(PtInRegion(region, 0, 0));
        EXPECT_FALSE(PtInRegion(region, client.right - 1, 0));
        EXPECT_FALSE(PtInRegion(region, 0, client.bottom - 1));
        EXPECT_FALSE(PtInRegion(region, client.right - 1, client.bottom - 1));
        EXPECT_TRUE(PtInRegion(region, client.right / 2, 0));
        DeleteObject(region);
    };
    checkRegion();
    ASSERT_TRUE(window.Show(WindowShowActivation::NoActivate).IsOk());
    checkRegion();
    SendMessageW(hwnd, WM_SYSCOMMAND, SC_MAXIMIZE, 0);
    SendMessageW(hwnd, WM_SYSCOMMAND, SC_RESTORE, 0);
    checkRegion();
}

TEST(SdlPlatformWindowRegistry, CustomChromeForwardsActivationWithoutNativeCaptionPainting) {
    std::optional<Platform> platform;
    if (!TryCreatePlatform(platform)) {
        GTEST_SKIP() << "No display server; cannot create SDL windows";
    }
    auto created = CreateWindow(*platform, "Custom chrome activation forwarding");
    ASSERT_TRUE(created.IsOk()) << created.GetError().Message();
    auto window = std::move(created).Unwrap();
    auto native = window.GetNativeHandle();
    ASSERT_TRUE(native.IsOk());
    auto* sdlWindow = static_cast<SDL_Window*>(native.Unwrap());
    const auto hwnd = static_cast<HWND>(SDL_GetPointerProperty(
        SDL_GetWindowProperties(sdlWindow), SDL_PROP_WINDOW_WIN32_HWND_POINTER, nullptr));
    ASSERT_NE(hwnd, nullptr);

    std::vector<std::pair<WPARAM, LPARAM>> messages;
    ASSERT_TRUE(SetWindowSubclass(hwnd, ChainedWindowSubclassProc, kChainedWindowSubclassId,
                                  reinterpret_cast<DWORD_PTR>(&messages)));
    ASSERT_TRUE(window.SetChromeMode(WindowChromeMode::CustomEditorChrome).IsOk());
    messages.clear();
    SendMessageW(hwnd, WM_NCACTIVATE, TRUE, 0);
    SendMessageW(hwnd, WM_NCACTIVATE, FALSE, 0);
    EXPECT_TRUE(RemoveWindowSubclass(hwnd, ChainedWindowSubclassProc, kChainedWindowSubclassId));

    ASSERT_EQ(messages.size(), 2u);
    EXPECT_EQ(messages[0].first, static_cast<WPARAM>(TRUE));
    EXPECT_EQ(messages[1].first, static_cast<WPARAM>(FALSE));
    EXPECT_EQ(messages[0].second, static_cast<LPARAM>(-1));
    EXPECT_EQ(messages[1].second, static_cast<LPARAM>(-1));
}

TEST(SdlPlatformWindowRegistry, DeferredCustomEditorChromeCoexistsWithChainedSubclass) {
    std::optional<Platform> platform;
    if (!TryCreatePlatform(platform)) {
        GTEST_SKIP() << "No display server; cannot create SDL windows";
    }

    auto windowResult = platform->CreateWindow(WindowDesc{
        .title = "S1 Deferred Custom Chrome",
        .width = 640,
        .height = 480,
        .surfaceIntent = WindowSurfaceIntent::VulkanSurface,
        .chromeMode = WindowChromeMode::CustomEditorChrome,
        .initialVisibility = WindowInitialVisibility::Deferred,
    });
    ASSERT_TRUE(windowResult.IsOk()) << windowResult.GetError().Message();
    Window window = std::move(windowResult).Unwrap();

    auto nativeResult = window.GetNativeHandle();
    ASSERT_TRUE(nativeResult.IsOk()) << nativeResult.GetError().Message();
    auto* sdlWindow = static_cast<SDL_Window*>(nativeResult.Unwrap());
    const auto hwnd = static_cast<HWND>(SDL_GetPointerProperty(
        SDL_GetWindowProperties(sdlWindow), SDL_PROP_WINDOW_WIN32_HWND_POINTER, nullptr));
    ASSERT_NE(hwnd, nullptr);

    auto visible = window.IsVisible();
    ASSERT_TRUE(visible.IsOk()) << visible.GetError().Message();
    EXPECT_FALSE(visible.Unwrap());

    ASSERT_TRUE(SetWindowSubclass(hwnd, ChainedWindowSubclassProc, kChainedWindowSubclassId, 0));

    ASSERT_TRUE(window.SetHitTestProvider(duct::platform::WindowHitTestProvider{}).IsOk());
    visible = window.IsVisible();
    ASSERT_TRUE(visible.IsOk()) << visible.GetError().Message();
    EXPECT_FALSE(visible.Unwrap());

    auto passthrough = window.SetPointerInputMode(WindowPointerInputMode::Passthrough);
    EXPECT_TRUE(passthrough.IsOk()) << passthrough.GetError().Message();
    ASSERT_TRUE(window.SetPointerInputMode(WindowPointerInputMode::Normal).IsOk());

    ASSERT_TRUE(window.Show(WindowShowActivation::NoActivate).IsOk());
    ASSERT_TRUE(window.Hide().IsOk());

    EXPECT_TRUE(RemoveWindowSubclass(hwnd, ChainedWindowSubclassProc, kChainedWindowSubclassId));
}
#endif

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

#if defined(_WIN32)
TEST(SdlPlatformWindowRegistry, RepeatedSizeConstraintsDoNotRecalculateTheNativeFrame) {
    std::optional<Platform> platform;
    if (!TryCreatePlatform(platform)) {
        GTEST_SKIP() << "No display server; cannot create SDL windows";
    }

    const WindowSizeConstraints initialConstraints{
        .minimumWidth = 320,
        .minimumHeight = 220,
        .workAreaPolicy = WindowWorkAreaPolicy::KeepAccessible,
        .accessibleTitleBarHeight = 28,
        .accessibleHorizontalSpan = 72,
    };
    auto windowResult = platform->CreateWindow(WindowDesc{
        .title = "M1 Idempotent Size Constraints",
        .width = 640,
        .height = 480,
        .surfaceIntent = WindowSurfaceIntent::NativeHandleOnly,
        .chromeMode = WindowChromeMode::CustomEditorChrome,
        .sizeConstraints = initialConstraints,
        .initialVisibility = WindowInitialVisibility::Deferred,
        .taskbarMode = WindowTaskbarMode::Utility,
    });
    ASSERT_TRUE(windowResult.IsOk()) << windowResult.GetError().Message();
    Window window = std::move(windowResult).Unwrap();

    auto nativeResult = window.GetNativeHandle();
    ASSERT_TRUE(nativeResult.IsOk()) << nativeResult.GetError().Message();
    auto* native = static_cast<SDL_Window*>(nativeResult.Unwrap());
    const SDL_PropertiesID properties = SDL_GetWindowProperties(native);
    ASSERT_NE(properties, 0U);
    HWND hwnd = static_cast<HWND>(
        SDL_GetPointerProperty(properties, SDL_PROP_WINDOW_WIN32_HWND_POINTER, nullptr));
    ASSERT_NE(hwnd, nullptr);

    WindowFrameTransitionCounter counter;
    ASSERT_TRUE(SetWindowSubclass(hwnd, ConstraintWindowSubclassProc, kConstraintWindowSubclassId,
                                  reinterpret_cast<DWORD_PTR>(&counter)));

    ASSERT_TRUE(window.SetSizeConstraints(initialConstraints).IsOk());
    EXPECT_EQ(counter.count, 0U);

    auto changedConstraints = initialConstraints;
    changedConstraints.minimumWidth = 360;
    ASSERT_TRUE(window.SetSizeConstraints(changedConstraints).IsOk());
    EXPECT_GT(counter.count, 0U);

    EXPECT_TRUE(
        RemoveWindowSubclass(hwnd, ConstraintWindowSubclassProc, kConstraintWindowSubclassId));
}

TEST(SdlPlatformWindowRegistry, Win32OwnedUtilityKeepsTheProductOwnerAcrossRecreation) {
    std::optional<Platform> platform;
    if (!TryCreatePlatform(platform)) {
        GTEST_SKIP() << "No display server; cannot create SDL windows";
    }

    auto ownerResult = CreateWindow(*platform, "M1 Utility Owner");
    ASSERT_TRUE(ownerResult.IsOk()) << ownerResult.GetError().Message();
    Window owner = std::move(ownerResult).Unwrap();
    auto ownerNative = owner.GetNativeHandle();
    ASSERT_TRUE(ownerNative.IsOk()) << ownerNative.GetError().Message();
    auto* ownerSdl = static_cast<SDL_Window*>(ownerNative.Unwrap());
    const SDL_PropertiesID ownerProperties = SDL_GetWindowProperties(ownerSdl);
    ASSERT_NE(ownerProperties, 0U);
    HWND ownerHwnd = static_cast<HWND>(
        SDL_GetPointerProperty(ownerProperties, SDL_PROP_WINDOW_WIN32_HWND_POINTER, nullptr));
    ASSERT_NE(ownerHwnd, nullptr);

    for (int iteration = 0; iteration < 2; ++iteration) {
        auto toolResult = platform->CreateWindow(WindowDesc{
            .title = "M1 Owned Utility",
            .width = 320,
            .height = 240,
            .surfaceIntent = WindowSurfaceIntent::NativeHandleOnly,
            .initialVisibility = WindowInitialVisibility::Deferred,
            .taskbarMode = WindowTaskbarMode::Utility,
            .parent = owner.Id(),
        });
        ASSERT_TRUE(toolResult.IsOk()) << toolResult.GetError().Message();
        Window tool = std::move(toolResult).Unwrap();
        auto toolNative = tool.GetNativeHandle();
        ASSERT_TRUE(toolNative.IsOk()) << toolNative.GetError().Message();
        auto* toolSdl = static_cast<SDL_Window*>(toolNative.Unwrap());
        EXPECT_EQ(SDL_GetWindowParent(toolSdl), ownerSdl);

        const SDL_PropertiesID toolProperties = SDL_GetWindowProperties(toolSdl);
        ASSERT_NE(toolProperties, 0U);
        HWND toolHwnd = static_cast<HWND>(
            SDL_GetPointerProperty(toolProperties, SDL_PROP_WINDOW_WIN32_HWND_POINTER, nullptr));
        ASSERT_NE(toolHwnd, nullptr);
        EXPECT_EQ(GetWindow(toolHwnd, GW_OWNER), ownerHwnd);
        EXPECT_EQ(GetWindowLongPtrW(toolHwnd, GWL_EXSTYLE) & WS_EX_APPWINDOW, 0);
    }

    auto standaloneResult = CreateWindow(*platform, "M1 Utility Follow-up");
    ASSERT_TRUE(standaloneResult.IsOk()) << standaloneResult.GetError().Message();
    Window standalone = std::move(standaloneResult).Unwrap();
    auto standaloneNative = standalone.GetNativeHandle();
    ASSERT_TRUE(standaloneNative.IsOk()) << standaloneNative.GetError().Message();
    auto* standaloneSdl = static_cast<SDL_Window*>(standaloneNative.Unwrap());
    const SDL_PropertiesID standaloneProperties = SDL_GetWindowProperties(standaloneSdl);
    ASSERT_NE(standaloneProperties, 0U);
    HWND standaloneHwnd = static_cast<HWND>(
        SDL_GetPointerProperty(standaloneProperties, SDL_PROP_WINDOW_WIN32_HWND_POINTER, nullptr));
    ASSERT_NE(standaloneHwnd, nullptr);
    EXPECT_EQ(GetWindow(standaloneHwnd, GW_OWNER), nullptr);
}

TEST(SdlPlatformWindowRegistry, Win32PointerPassthroughUsesNativeHitTestingAndRestoresNormal) {
    std::optional<Platform> platform;
    if (!TryCreatePlatform(platform)) {
        GTEST_SKIP() << "No display server; cannot create SDL windows";
    }

    auto windowResult = platform->CreateWindow(WindowDesc{
        .title = "M1 Win32 Pointer Passthrough",
        .width = 320,
        .height = 240,
        .surfaceIntent = WindowSurfaceIntent::NativeHandleOnly,
        .initialVisibility = WindowInitialVisibility::Deferred,
        .pointerInputMode = WindowPointerInputMode::Passthrough,
    });
    ASSERT_TRUE(windowResult.IsOk()) << windowResult.GetError().Message();
    Window window = std::move(windowResult).Unwrap();

    auto nativeResult = window.GetNativeHandle();
    ASSERT_TRUE(nativeResult.IsOk()) << nativeResult.GetError().Message();
    auto* native = static_cast<SDL_Window*>(nativeResult.Unwrap());
    const SDL_PropertiesID properties = SDL_GetWindowProperties(native);
    ASSERT_NE(properties, 0U);
    HWND hwnd = static_cast<HWND>(
        SDL_GetPointerProperty(properties, SDL_PROP_WINDOW_WIN32_HWND_POINTER, nullptr));
    ASSERT_NE(hwnd, nullptr);

    RECT rect{};
    ASSERT_TRUE(GetWindowRect(hwnd, &rect));
    const LPARAM point = MAKELPARAM(rect.left + 20, rect.top + 20);
    EXPECT_EQ(SendMessageW(hwnd, WM_NCHITTEST, 0, point), HTTRANSPARENT);

    ASSERT_TRUE(window.SetPointerInputMode(WindowPointerInputMode::Normal).IsOk());
    EXPECT_NE(SendMessageW(hwnd, WM_NCHITTEST, 0, point), HTTRANSPARENT);
    ASSERT_TRUE(window.SetPointerInputMode(WindowPointerInputMode::Passthrough).IsOk());
    EXPECT_EQ(SendMessageW(hwnd, WM_NCHITTEST, 0, point), HTTRANSPARENT);

    ASSERT_TRUE(window.SetChromeMode(duct::platform::WindowChromeMode::CustomEditorChrome).IsOk());
    EXPECT_EQ(SendMessageW(hwnd, WM_NCHITTEST, 0, point), HTTRANSPARENT);
    ASSERT_TRUE(window.SetPointerInputMode(WindowPointerInputMode::Normal).IsOk());
    EXPECT_NE(SendMessageW(hwnd, WM_NCHITTEST, 0, point), HTTRANSPARENT);
    ASSERT_TRUE(window.SetPointerInputMode(WindowPointerInputMode::Passthrough).IsOk());
    ASSERT_TRUE(window.SetChromeMode(duct::platform::WindowChromeMode::NativeDecorated).IsOk());
    EXPECT_EQ(SendMessageW(hwnd, WM_NCHITTEST, 0, point), HTTRANSPARENT);
    ASSERT_TRUE(window.SetPointerInputMode(WindowPointerInputMode::Normal).IsOk());
    EXPECT_NE(SendMessageW(hwnd, WM_NCHITTEST, 0, point), HTTRANSPARENT);
}
#endif

TEST(SdlPlatformWindowRegistry, WindowPositionReportsNativeDesktopLogicalCoordinatesWhenSupported) {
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
    auto* native = static_cast<SDL_Window*>(window.GetNativeHandle().Unwrap());
    ASSERT_TRUE(SDL_SyncWindow(native));
    auto position = window.GetPosition();
    ASSERT_TRUE(position.IsOk()) << position.GetError().Message();

    int nativeX = 0;
    int nativeY = 0;
    ASSERT_TRUE(SDL_GetWindowPosition(native, &nativeX, &nativeY));
    EXPECT_EQ(position.Unwrap().x, nativeX);
    EXPECT_EQ(position.Unwrap().y, nativeY);

    // SetPosition is a window-system request. A window manager may constrain or deny the exact
    // coordinates, and X11 defers a hidden window's pending position until its first mapping.
}

TEST(SdlPlatformWindowRegistry, BorderlessChromeIsGenericAndReversible) {
    std::optional<Platform> platform;
    if (!TryCreatePlatform(platform)) {
        GTEST_SKIP() << "No display server; cannot create SDL windows";
    }

    auto windowResult = platform->CreateWindow(WindowDesc{
        .title = "M1 Borderless Auxiliary Window",
        .width = 320,
        .height = 240,
        .surfaceIntent = WindowSurfaceIntent::NativeHandleOnly,
        .chromeMode = duct::platform::WindowChromeMode::Borderless,
        .initialVisibility = WindowInitialVisibility::Deferred,
    });
    ASSERT_TRUE(windowResult.IsOk()) << windowResult.GetError().Message();
    Window window = std::move(windowResult).Unwrap();

    auto native = window.GetNativeHandle();
    ASSERT_TRUE(native.IsOk()) << native.GetError().Message();
    auto* sdlWindow = static_cast<SDL_Window*>(native.Unwrap());
    EXPECT_NE(SDL_GetWindowFlags(sdlWindow) & SDL_WINDOW_BORDERLESS, 0U);

    auto capabilities = window.GetChromeCapabilities();
    ASSERT_TRUE(capabilities.IsOk()) << capabilities.GetError().Message();
    EXPECT_TRUE(capabilities.Unwrap().borderless);
    EXPECT_FALSE(capabilities.Unwrap().customEditorChrome);

    ASSERT_TRUE(window.SetChromeMode(duct::platform::WindowChromeMode::NativeDecorated).IsOk());
    EXPECT_EQ(SDL_GetWindowFlags(sdlWindow) & SDL_WINDOW_BORDERLESS, 0U);

    ASSERT_TRUE(window.SetChromeMode(duct::platform::WindowChromeMode::Borderless).IsOk());
    EXPECT_NE(SDL_GetWindowFlags(sdlWindow) & SDL_WINDOW_BORDERLESS, 0U);
}

TEST(SdlPlatformWindowRegistry, ParentRelationTracksNativeWindowAndRejectsInvalidGraphs) {
    std::optional<Platform> platform;
    if (!TryCreatePlatform(platform)) {
        GTEST_SKIP() << "No display server; cannot create SDL windows";
    }

    auto rootResult = CreateWindow(*platform, "M1 Parent Root");
    auto alternateResult = CreateWindow(*platform, "M1 Parent Alternate");
    ASSERT_TRUE(rootResult.IsOk()) << rootResult.GetError().Message();
    ASSERT_TRUE(alternateResult.IsOk()) << alternateResult.GetError().Message();
    Window root = std::move(rootResult).Unwrap();
    Window alternate = std::move(alternateResult).Unwrap();

    auto childResult = platform->CreateWindow(WindowDesc{
        .title = "M1 Parent Child",
        .width = 320,
        .height = 240,
        .surfaceIntent = WindowSurfaceIntent::NativeHandleOnly,
        .initialVisibility = WindowInitialVisibility::Deferred,
        .parent = root.Id(),
    });
    ASSERT_TRUE(childResult.IsOk()) << childResult.GetError().Message();
    Window child = std::move(childResult).Unwrap();

    auto grandchildResult = platform->CreateWindow(WindowDesc{
        .title = "M1 Parent Grandchild",
        .width = 320,
        .height = 240,
        .surfaceIntent = WindowSurfaceIntent::NativeHandleOnly,
        .initialVisibility = WindowInitialVisibility::Deferred,
        .parent = child.Id(),
    });
    ASSERT_TRUE(grandchildResult.IsOk()) << grandchildResult.GetError().Message();
    Window grandchild = std::move(grandchildResult).Unwrap();

    auto rootNative = root.GetNativeHandle();
    auto alternateNative = alternate.GetNativeHandle();
    auto childNative = child.GetNativeHandle();
    ASSERT_TRUE(rootNative.IsOk()) << rootNative.GetError().Message();
    ASSERT_TRUE(alternateNative.IsOk()) << alternateNative.GetError().Message();
    ASSERT_TRUE(childNative.IsOk()) << childNative.GetError().Message();
    EXPECT_EQ(SDL_GetWindowParent(static_cast<SDL_Window*>(childNative.Unwrap())),
              static_cast<SDL_Window*>(rootNative.Unwrap()));

    ASSERT_TRUE(child.SetParent(alternate.Id()).IsOk());
    EXPECT_EQ(SDL_GetWindowParent(static_cast<SDL_Window*>(childNative.Unwrap())),
              static_cast<SDL_Window*>(alternateNative.Unwrap()));
    ASSERT_TRUE(child.SetParent(std::nullopt).IsOk());
    EXPECT_EQ(SDL_GetWindowParent(static_cast<SDL_Window*>(childNative.Unwrap())), nullptr);
    ASSERT_TRUE(child.SetParent(root.Id()).IsOk());

    auto selfParent = child.SetParent(child.Id());
    ASSERT_TRUE(selfParent.IsErr());
    EXPECT_EQ(selfParent.GetError().Code(), duct::ErrorCode::InvalidData);
    auto cycle = root.SetParent(grandchild.Id());
    ASSERT_TRUE(cycle.IsErr());
    EXPECT_EQ(cycle.GetError().Code(), duct::ErrorCode::InvalidData);

    WindowId staleParent{};
    {
        auto temporaryResult = CreateWindow(*platform, "M1 Stale Parent");
        ASSERT_TRUE(temporaryResult.IsOk()) << temporaryResult.GetError().Message();
        Window temporary = std::move(temporaryResult).Unwrap();
        staleParent = temporary.Id();
    }
    auto stale = child.SetParent(staleParent);
    ASSERT_TRUE(stale.IsErr());
}

TEST(SdlPlatformWindowRegistry, RetirementQuarantinesEventsAndRequiresChildFirstOrder) {
    std::optional<Platform> platform;
    if (!TryCreatePlatform(platform)) {
        GTEST_SKIP() << "No display server; cannot create SDL windows";
    }

    auto parentResult = CreateWindow(*platform, "M1 Retirement Parent");
    ASSERT_TRUE(parentResult.IsOk()) << parentResult.GetError().Message();
    Window parent = std::move(parentResult).Unwrap();
    auto childResult = platform->CreateWindow(WindowDesc{
        .title = "M1 Retirement Child",
        .width = 320,
        .height = 240,
        .surfaceIntent = WindowSurfaceIntent::NativeHandleOnly,
        .initialVisibility = WindowInitialVisibility::Deferred,
        .parent = parent.Id(),
    });
    ASSERT_TRUE(childResult.IsOk()) << childResult.GetError().Message();
    Window child = std::move(childResult).Unwrap();

    auto childNative = child.GetNativeHandle();
    ASSERT_TRUE(childNative.IsOk()) << childNative.GetError().Message();
    const SDL_WindowID childSdlId = SDL_GetWindowID(static_cast<SDL_Window*>(childNative.Unwrap()));
    ASSERT_NE(childSdlId, 0U);

    SDL_Event lateResize{};
    lateResize.type = SDL_EVENT_WINDOW_RESIZED;
    lateResize.window.timestamp = SDL_GetTicksNS();
    lateResize.window.windowID = childSdlId;
    lateResize.window.data1 = 640;
    lateResize.window.data2 = 480;
    ASSERT_TRUE(SDL_PushEvent(&lateResize));

    auto parentFirst = parent.BeginRetirement();
    ASSERT_TRUE(parentFirst.IsErr());
    EXPECT_EQ(parentFirst.GetError().Code(), duct::ErrorCode::InvalidState);
    EXPECT_TRUE(parent.IsVisible().IsOk());

    const WindowId retiredChildId = child.Id();
    ASSERT_TRUE(child.BeginRetirement().IsOk());
    EXPECT_TRUE(child.IsVisible().IsErr());
    EXPECT_TRUE(child.SetTitle("retired").IsErr());
    EXPECT_TRUE(child.SetPointerInputMode(WindowPointerInputMode::Normal).IsErr());
    EXPECT_TRUE(child.GetNativeHandle().IsErr());
    EXPECT_TRUE(child.IsTextInputEnabled().IsErr());
    EXPECT_TRUE(child.BeginRetirement().IsErr());

    auto poll = platform->PollEvents();
    ASSERT_TRUE(poll.IsOk()) << poll.GetError().Message();
    EXPECT_EQ(CountEvents(*platform, EventType::WindowResize, retiredChildId), 0U);

    ASSERT_TRUE(parent.BeginRetirement().IsOk());
    EXPECT_TRUE(parent.IsVisible().IsErr());
}

TEST(SdlPlatformWindowRegistry, OutOfOrderParentLeaseDestructionKeepsChildNativeWindowSafe) {
    std::optional<Platform> platform;
    if (!TryCreatePlatform(platform)) {
        GTEST_SKIP() << "No display server; cannot create SDL windows";
    }

    auto parentResult = CreateWindow(*platform, "M1 Destruction Parent");
    ASSERT_TRUE(parentResult.IsOk()) << parentResult.GetError().Message();
    std::optional<Window> parent;
    parent.emplace(std::move(parentResult).Unwrap());
    auto childResult = platform->CreateWindow(WindowDesc{
        .title = "M1 Destruction Child",
        .width = 320,
        .height = 240,
        .surfaceIntent = WindowSurfaceIntent::NativeHandleOnly,
        .initialVisibility = WindowInitialVisibility::Deferred,
        .parent = parent->Id(),
    });
    ASSERT_TRUE(childResult.IsOk()) << childResult.GetError().Message();
    Window child = std::move(childResult).Unwrap();
    auto childNativeResult = child.GetNativeHandle();
    ASSERT_TRUE(childNativeResult.IsOk()) << childNativeResult.GetError().Message();
    auto* childNative = static_cast<SDL_Window*>(childNativeResult.Unwrap());

    parent.reset();

    EXPECT_EQ(SDL_GetWindowParent(childNative), nullptr);
    auto visible = child.IsVisible();
    ASSERT_TRUE(visible.IsOk()) << visible.GetError().Message();
    EXPECT_FALSE(visible.Unwrap());
}

TEST(SdlPlatformWindowRegistry, UnownedPointerMotionDoesNotDegradeEventPolling) {
    std::optional<Platform> platform;
    if (!TryCreatePlatform(platform)) {
        GTEST_SKIP() << "No display server; cannot create SDL platform";
    }
    auto initialPoll = platform->PollEvents();
    ASSERT_TRUE(initialPoll.IsOk()) << initialPoll.GetError().Message();

    SDL_Event motion{};
    motion.type = SDL_EVENT_MOUSE_MOTION;
    motion.motion.timestamp = SDL_GetTicksNS();
    motion.motion.windowID = 0;
    motion.motion.x = 12.0F;
    motion.motion.y = 18.0F;
    ASSERT_TRUE(SDL_PushEvent(&motion));

    auto poll = platform->PollEvents();

    ASSERT_TRUE(poll.IsOk()) << poll.GetError().Message();
    EXPECT_EQ(std::ranges::count(platform->GetEvents(), EventType::MouseMove, &Event::type), 0);
}

TEST(SdlPlatformWindowRegistry, UnownedKeyboardDoesNotFaultPollingOrDelayOwnedKeys) {
    std::optional<Platform> platform;
    if (!TryCreatePlatform(platform)) {
        GTEST_SKIP() << "No display server; cannot create SDL windows";
    }
    auto created = CreateWindow(*platform, "Keyboard ownership");
    ASSERT_TRUE(created.IsOk()) << created.GetError().Message();
    Window window = std::move(created).Unwrap();
    auto native = window.GetNativeHandle();
    ASSERT_TRUE(native.IsOk()) << native.GetError().Message();
    const auto nativeId = SDL_GetWindowID(static_cast<SDL_Window*>(native.Unwrap()));
    ASSERT_NE(nativeId, 0U);
    ASSERT_TRUE(platform->PollEvents().IsOk());

    const auto queueKey = [](SDL_EventType type, SDL_WindowID owner) {
        SDL_Event event{};
        event.key.type = type;
        event.key.timestamp = SDL_GetTicksNS();
        event.key.windowID = owner;
        event.key.key = SDLK_P;
        return SDL_PushEvent(&event);
    };
    ASSERT_TRUE(queueKey(SDL_EVENT_KEY_DOWN, 0));
    ASSERT_TRUE(queueKey(SDL_EVENT_KEY_UP, 0));
    auto unownedPoll = platform->PollEvents();
    ASSERT_TRUE(unownedPoll.IsOk()) << unownedPoll.GetError().Message();
    EXPECT_EQ(std::ranges::count(platform->GetEvents(), EventType::KeyDown, &Event::type), 0);
    EXPECT_EQ(std::ranges::count(platform->GetEvents(), EventType::KeyUp, &Event::type), 0);

    SDL_Event focus{};
    focus.window.type = SDL_EVENT_WINDOW_FOCUS_GAINED;
    focus.window.timestamp = SDL_GetTicksNS();
    focus.window.windowID = nativeId;
    ASSERT_TRUE(SDL_PushEvent(&focus));
    ASSERT_TRUE(queueKey(SDL_EVENT_KEY_DOWN, nativeId));
    ASSERT_TRUE(queueKey(SDL_EVENT_KEY_UP, nativeId));
    ASSERT_TRUE(queueKey(SDL_EVENT_KEY_DOWN, 0));
    ASSERT_TRUE(queueKey(SDL_EVENT_KEY_UP, 0));
    auto focusedPoll = platform->PollEvents();
    ASSERT_TRUE(focusedPoll.IsOk()) << focusedPoll.GetError().Message();
    const auto& events = platform->GetEvents();
    ASSERT_EQ(events.size(), 3U);
    EXPECT_EQ(events[0].type, EventType::WindowFocus);
    EXPECT_TRUE(events[0].data.windowFocus.gained);
    EXPECT_EQ(events[1].type, EventType::KeyDown);
    EXPECT_EQ(events[2].type, EventType::KeyUp);
    for (const auto& event : events)
        EXPECT_EQ(event.windowId, window.Id());
    EXPECT_EQ(events[1].data.key.key, SDLK_P);
    EXPECT_EQ(events[2].data.key.key, SDLK_P);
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

TEST(SdlPlatformWindowRegistry, BoundedWaitPreservesTargetedCloseForExactlyOnePoll) {
    std::optional<Platform> platform;
    if (!TryCreatePlatform(platform)) {
        GTEST_SKIP() << "No display server; cannot create SDL windows";
    }

    auto windowResult = CreateWindow(*platform, "M1 Event Wait Hidden Window");
    ASSERT_TRUE(windowResult.IsOk()) << windowResult.GetError().Message();
    Window window = std::move(windowResult).Unwrap();

    auto initialPoll = platform->PollEvents();
    ASSERT_TRUE(initialPoll.IsOk()) << initialPoll.GetError().Message();
    // Window creation may publish an asynchronous native event after the initial poll. The
    // deterministic event-wait unit test owns timeout classification; this real-window test only
    // needs to finish the initial wait cycle before injecting the close event.
    auto initialWait = platform->WaitForEvents(std::chrono::milliseconds(0));
    ASSERT_TRUE(initialWait.IsOk()) << initialWait.GetError().Message();

    auto nativeResult = window.GetNativeHandle();
    ASSERT_TRUE(nativeResult.IsOk()) << nativeResult.GetError().Message();
    const SDL_WindowID nativeId = SDL_GetWindowID(static_cast<SDL_Window*>(nativeResult.Unwrap()));
    ASSERT_NE(nativeId, 0U);

    SDL_Event close{};
    close.window.type = SDL_EVENT_WINDOW_CLOSE_REQUESTED;
    close.window.timestamp = SDL_GetTicksNS();
    close.window.windowID = nativeId;
    ASSERT_TRUE(SDL_PushEvent(&close));

    auto available = platform->WaitForEvents(std::chrono::milliseconds(50));
    ASSERT_TRUE(available.IsOk()) << available.GetError().Message();
    EXPECT_EQ(available.Unwrap(), EventWaitOutcome::EventAvailable);
    EXPECT_EQ(CountEvents(*platform, EventType::WindowClose, window.Id()), 0U);

    auto firstPoll = platform->PollEvents();
    ASSERT_TRUE(firstPoll.IsOk()) << firstPoll.GetError().Message();
    EXPECT_EQ(CountEvents(*platform, EventType::WindowClose, window.Id()), 1U);

    auto secondPoll = platform->PollEvents();
    ASSERT_TRUE(secondPoll.IsOk()) << secondPoll.GetError().Message();
    EXPECT_EQ(CountEvents(*platform, EventType::WindowClose, window.Id()), 0U);
}

TEST(SdlPlatformWindowRegistry, BoundedWaitRejectsNonOwnerThread) {
    std::optional<Platform> platform;
    if (!TryCreatePlatform(platform)) {
        GTEST_SKIP() << "No display server; cannot create SDL platform";
    }

    bool rejected = false;
    std::thread worker([&] {
        auto wait = platform->WaitForEvents(std::chrono::milliseconds(0));
        rejected = wait.IsErr() && wait.GetError().Code() == duct::ErrorCode::InvalidState;
    });
    worker.join();
    EXPECT_TRUE(rejected);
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

TEST(SdlPlatformWindowRegistry, InputEventsRetainOwningWindowIdentityWithoutBroadcast) {
    std::optional<Platform> platform;
    if (!TryCreatePlatform(platform)) {
        GTEST_SKIP() << "No display server; cannot create SDL windows";
    }

    auto firstResult = CreateWindow(*platform, "M1 Input First");
    auto secondResult = CreateWindow(*platform, "M1 Input Second");
    ASSERT_TRUE(firstResult.IsOk()) << firstResult.GetError().Message();
    ASSERT_TRUE(secondResult.IsOk()) << secondResult.GetError().Message();
    Window first = std::move(firstResult).Unwrap();
    Window second = std::move(secondResult).Unwrap();

    auto firstNativeResult = first.GetNativeHandle();
    auto secondNativeResult = second.GetNativeHandle();
    ASSERT_TRUE(firstNativeResult.IsOk()) << firstNativeResult.GetError().Message();
    ASSERT_TRUE(secondNativeResult.IsOk()) << secondNativeResult.GetError().Message();
    const SDL_WindowID firstNativeId =
        SDL_GetWindowID(static_cast<SDL_Window*>(firstNativeResult.Unwrap()));
    const SDL_WindowID secondNativeId =
        SDL_GetWindowID(static_cast<SDL_Window*>(secondNativeResult.Unwrap()));
    ASSERT_NE(firstNativeId, 0U);
    ASSERT_NE(secondNativeId, 0U);

    auto initialPoll = platform->PollEvents();
    ASSERT_TRUE(initialPoll.IsOk()) << initialPoll.GetError().Message();

    SDL_Event keyDown{};
    keyDown.key.type = SDL_EVENT_KEY_DOWN;
    keyDown.key.timestamp = SDL_GetTicksNS();
    keyDown.key.windowID = firstNativeId;
    keyDown.key.key = SDLK_A;
    ASSERT_TRUE(SDL_PushEvent(&keyDown));

    SDL_Event keyUp{};
    keyUp.key.type = SDL_EVENT_KEY_UP;
    keyUp.key.timestamp = SDL_GetTicksNS();
    keyUp.key.windowID = secondNativeId;
    keyUp.key.key = SDLK_B;
    ASSERT_TRUE(SDL_PushEvent(&keyUp));

    SDL_Event motion{};
    motion.motion.type = SDL_EVENT_MOUSE_MOTION;
    motion.motion.timestamp = SDL_GetTicksNS();
    motion.motion.windowID = firstNativeId;
    motion.motion.x = 12.0F;
    motion.motion.y = 34.0F;
    motion.motion.xrel = 1.0F;
    motion.motion.yrel = -2.0F;
    ASSERT_TRUE(SDL_PushEvent(&motion));

    SDL_Event wheel{};
    wheel.wheel.type = SDL_EVENT_MOUSE_WHEEL;
    wheel.wheel.timestamp = SDL_GetTicksNS();
    wheel.wheel.windowID = secondNativeId;
    wheel.wheel.x = 0.0F;
    wheel.wheel.y = 1.0F;
    wheel.wheel.mouse_x = 56.0F;
    wheel.wheel.mouse_y = 78.0F;
    ASSERT_TRUE(SDL_PushEvent(&wheel));

    SDL_Event textInput{};
    textInput.text.type = SDL_EVENT_TEXT_INPUT;
    textInput.text.timestamp = SDL_GetTicksNS();
    textInput.text.windowID = firstNativeId;
    textInput.text.text = "x";
    ASSERT_TRUE(SDL_PushEvent(&textInput));

    SDL_Event focus{};
    focus.window.type = SDL_EVENT_WINDOW_FOCUS_GAINED;
    focus.window.timestamp = SDL_GetTicksNS();
    focus.window.windowID = secondNativeId;
    ASSERT_TRUE(SDL_PushEvent(&focus));

    auto poll = platform->PollEvents();
    ASSERT_TRUE(poll.IsOk()) << poll.GetError().Message();

    const auto findEvent = [&](EventType type, WindowId id) {
        return std::find_if(
            platform->GetEvents().begin(), platform->GetEvents().end(),
            [&](const Event& event) { return event.type == type && event.windowId == id; });
    };
    EXPECT_NE(findEvent(EventType::KeyDown, first.Id()), platform->GetEvents().end());
    EXPECT_EQ(findEvent(EventType::KeyDown, second.Id()), platform->GetEvents().end());
    EXPECT_NE(findEvent(EventType::KeyUp, second.Id()), platform->GetEvents().end());
    EXPECT_EQ(findEvent(EventType::KeyUp, first.Id()), platform->GetEvents().end());
    EXPECT_NE(findEvent(EventType::MouseMove, first.Id()), platform->GetEvents().end());
    EXPECT_EQ(findEvent(EventType::MouseMove, second.Id()), platform->GetEvents().end());
    EXPECT_NE(findEvent(EventType::MouseWheel, second.Id()), platform->GetEvents().end());
    EXPECT_EQ(findEvent(EventType::MouseWheel, first.Id()), platform->GetEvents().end());
    EXPECT_NE(findEvent(EventType::TextInput, first.Id()), platform->GetEvents().end());
    EXPECT_EQ(findEvent(EventType::TextInput, second.Id()), platform->GetEvents().end());
    EXPECT_NE(findEvent(EventType::WindowFocus, second.Id()), platform->GetEvents().end());
    EXPECT_EQ(findEvent(EventType::WindowFocus, first.Id()), platform->GetEvents().end());
    EXPECT_FALSE(platform->ShouldQuit());
}

class SdlPlatformCoalescingStormTest : public testing::TestWithParam<std::size_t> {};

TEST_P(SdlPlatformCoalescingStormTest, ResizeAndMouseMotionRemainOrderedWithinBudget) {
    const std::size_t windowCount = GetParam();
    auto platformResult = Platform::Create(InitDesc{
        .appName = "M1 Event Coalescing Storm Test",
        .eventQueueCapacity = windowCount * EventQueue::kCoalescibleTypeCount,
    });
    if (platformResult.IsErr()) {
        GTEST_SKIP() << "No display server; cannot create SDL windows";
    }
    Platform platform = std::move(platformResult).Unwrap();

    std::vector<Window> windows;
    std::vector<SDL_WindowID> nativeIds;
    windows.reserve(windowCount);
    nativeIds.reserve(windowCount);
    for (std::size_t index = 0; index < windowCount; ++index) {
        auto windowResult = CreateWindow(platform, "M1 Hidden Coalescing Window");
        ASSERT_TRUE(windowResult.IsOk()) << windowResult.GetError().Message();
        windows.push_back(std::move(windowResult).Unwrap());
        auto nativeResult = windows.back().GetNativeHandle();
        ASSERT_TRUE(nativeResult.IsOk()) << nativeResult.GetError().Message();
        const SDL_WindowID nativeId =
            SDL_GetWindowID(static_cast<SDL_Window*>(nativeResult.Unwrap()));
        ASSERT_NE(nativeId, 0U);
        nativeIds.push_back(nativeId);
    }

    auto initialPoll = platform.PollEvents();
    ASSERT_TRUE(initialPoll.IsOk()) << initialPoll.GetError().Message();

    constexpr std::size_t kStormIterations = 320;
    for (std::size_t iteration = 0; iteration < kStormIterations; ++iteration) {
        for (std::size_t index = 0; index < windowCount; ++index) {
            SDL_Event resize{};
            resize.window.type = SDL_EVENT_WINDOW_RESIZED;
            resize.window.timestamp = SDL_GetTicksNS();
            resize.window.windowID = nativeIds[index];
            resize.window.data1 = static_cast<Sint32>(640U + iteration + index);
            resize.window.data2 = static_cast<Sint32>(480U + iteration + index);
            ASSERT_TRUE(SDL_PushEvent(&resize));

            SDL_Event motion{};
            motion.motion.type = SDL_EVENT_MOUSE_MOTION;
            motion.motion.timestamp = SDL_GetTicksNS();
            motion.motion.windowID = nativeIds[index];
            motion.motion.x = static_cast<float>(iteration + index);
            motion.motion.y = static_cast<float>(iteration * 2U + index);
            motion.motion.xrel = 1.0F;
            motion.motion.yrel = -0.5F;
            ASSERT_TRUE(SDL_PushEvent(&motion));
        }
    }

    auto poll = platform.PollEvents();
    ASSERT_TRUE(poll.IsOk()) << poll.GetError().Message();
    ASSERT_LE(platform.GetEvents().size(), windowCount * EventQueue::kCoalescibleTypeCount);
    for (std::size_t index = 0; index < windowCount; ++index) {
        EXPECT_EQ(CountEvents(platform, EventType::WindowResize, windows[index].Id()), 1U);
        EXPECT_EQ(CountEvents(platform, EventType::MouseMove, windows[index].Id()), 1U);

        const auto resize = FindEvent(platform, EventType::WindowResize, windows[index].Id());
        ASSERT_NE(resize, platform.GetEvents().end());
        EXPECT_EQ(resize->data.windowResize.width,
                  640U + static_cast<std::uint32_t>(kStormIterations - 1U + index));
        EXPECT_EQ(resize->data.windowResize.height,
                  480U + static_cast<std::uint32_t>(kStormIterations - 1U + index));

        const auto motion = FindEvent(platform, EventType::MouseMove, windows[index].Id());
        ASSERT_NE(motion, platform.GetEvents().end());
        EXPECT_LT(std::distance(platform.GetEvents().begin(), resize),
                  std::distance(platform.GetEvents().begin(), motion));
        EXPECT_FLOAT_EQ(motion->data.mouseMove.position.local.x,
                        static_cast<float>(kStormIterations - 1U + index));
        EXPECT_FLOAT_EQ(motion->data.mouseMove.position.local.y,
                        static_cast<float>((kStormIterations - 1U) * 2U + index));
        EXPECT_FLOAT_EQ(motion->data.mouseMove.dx, static_cast<float>(kStormIterations));
        EXPECT_FLOAT_EQ(motion->data.mouseMove.dy, static_cast<float>(kStormIterations) * -0.5F);
    }
}

INSTANTIATE_TEST_SUITE_P(WindowCounts, SdlPlatformCoalescingStormTest,
                         testing::Values(std::size_t{1}, std::size_t{2}, std::size_t{4}));

TEST(SdlPlatformWindowRegistry, EventBudgetFailureNamesTypeWindowAndCounts) {
    auto platformResult = Platform::Create(InitDesc{
        .appName = "M1 Event Budget Diagnostic Test",
        .eventQueueCapacity = 2,
    });
    if (platformResult.IsErr()) {
        GTEST_SKIP() << "No display server; cannot create SDL windows";
    }
    Platform platform = std::move(platformResult).Unwrap();

    auto windowResult = CreateWindow(platform, "M1 Hidden Event Budget Window");
    ASSERT_TRUE(windowResult.IsOk()) << windowResult.GetError().Message();
    Window window = std::move(windowResult).Unwrap();
    auto nativeResult = window.GetNativeHandle();
    ASSERT_TRUE(nativeResult.IsOk()) << nativeResult.GetError().Message();
    const SDL_WindowID nativeId = SDL_GetWindowID(static_cast<SDL_Window*>(nativeResult.Unwrap()));
    ASSERT_NE(nativeId, 0U);

    auto initialPoll = platform.PollEvents();
    ASSERT_TRUE(initialPoll.IsOk()) << initialPoll.GetError().Message();
    for (std::int32_t key = 1; key <= 3; ++key) {
        SDL_Event event{};
        event.key.type = SDL_EVENT_KEY_DOWN;
        event.key.timestamp = SDL_GetTicksNS();
        event.key.windowID = nativeId;
        event.key.key = key;
        ASSERT_TRUE(SDL_PushEvent(&event));
    }

    auto poll = platform.PollEvents();
    ASSERT_TRUE(poll.IsErr());
    const std::string message{poll.GetError().Message()};
    EXPECT_NE(message.find("type=KeyDown"), std::string::npos);
    EXPECT_NE(message.find("window={index=" + std::to_string(window.Id().index) +
                           ",generation=" + std::to_string(window.Id().generation) + "}"),
              std::string::npos);
    EXPECT_NE(message.find("count=2"), std::string::npos);
    EXPECT_NE(message.find("capacity=2"), std::string::npos);
}

TEST(SdlPlatformWindowRegistry, LifecycleEventsRetainOwningWindowIdentity) {
    std::optional<Platform> platform;
    if (!TryCreatePlatform(platform)) {
        GTEST_SKIP() << "No display server; cannot create SDL windows";
    }

    auto firstResult = CreateWindow(*platform, "M1 Lifecycle First");
    auto secondResult = CreateWindow(*platform, "M1 Lifecycle Second");
    ASSERT_TRUE(firstResult.IsOk()) << firstResult.GetError().Message();
    ASSERT_TRUE(secondResult.IsOk()) << secondResult.GetError().Message();
    Window first = std::move(firstResult).Unwrap();
    Window second = std::move(secondResult).Unwrap();

    auto firstNativeResult = first.GetNativeHandle();
    auto secondNativeResult = second.GetNativeHandle();
    ASSERT_TRUE(firstNativeResult.IsOk()) << firstNativeResult.GetError().Message();
    ASSERT_TRUE(secondNativeResult.IsOk()) << secondNativeResult.GetError().Message();
    const SDL_WindowID firstNativeId =
        SDL_GetWindowID(static_cast<SDL_Window*>(firstNativeResult.Unwrap()));
    const SDL_WindowID secondNativeId =
        SDL_GetWindowID(static_cast<SDL_Window*>(secondNativeResult.Unwrap()));
    ASSERT_NE(firstNativeId, 0U);
    ASSERT_NE(secondNativeId, 0U);

    auto initialPoll = platform->PollEvents();
    ASSERT_TRUE(initialPoll.IsOk()) << initialPoll.GetError().Message();

    const auto pushWindowEvent = [](SDL_EventType type, SDL_WindowID nativeId, Sint32 data1 = 0,
                                    Sint32 data2 = 0) {
        SDL_Event event{};
        event.window.type = type;
        event.window.timestamp = SDL_GetTicksNS();
        event.window.windowID = nativeId;
        event.window.data1 = data1;
        event.window.data2 = data2;
        return SDL_PushEvent(&event);
    };

    ASSERT_TRUE(pushWindowEvent(SDL_EVENT_WINDOW_MOVED, firstNativeId, -1280, 64));
    ASSERT_TRUE(pushWindowEvent(SDL_EVENT_WINDOW_MOUSE_ENTER, secondNativeId));
    ASSERT_TRUE(pushWindowEvent(SDL_EVENT_WINDOW_MOUSE_LEAVE, firstNativeId));
    ASSERT_TRUE(pushWindowEvent(SDL_EVENT_WINDOW_MINIMIZED, secondNativeId));
    ASSERT_TRUE(pushWindowEvent(SDL_EVENT_WINDOW_RESTORED, firstNativeId));

    auto poll = platform->PollEvents();
    ASSERT_TRUE(poll.IsOk()) << poll.GetError().Message();
    EXPECT_EQ(CountEvents(*platform, EventType::WindowMoved, first.Id()), 1U);
    EXPECT_EQ(CountEvents(*platform, EventType::WindowPointerEnter, second.Id()), 1U);
    EXPECT_EQ(CountEvents(*platform, EventType::WindowPointerLeave, first.Id()), 1U);
    EXPECT_EQ(CountEvents(*platform, EventType::WindowMinimized, second.Id()), 1U);
    EXPECT_EQ(CountEvents(*platform, EventType::WindowRestored, first.Id()), 1U);
    EXPECT_FALSE(platform->ShouldQuit());

    const auto moved = std::find_if(
        platform->GetEvents().begin(), platform->GetEvents().end(), [&](const Event& event) {
            return event.type == EventType::WindowMoved && event.windowId == first.Id();
        });
    ASSERT_NE(moved, platform->GetEvents().end());
    EXPECT_EQ(moved->data.windowMoved.x, -1280);
    EXPECT_EQ(moved->data.windowMoved.y, 64);
}

TEST(SdlPlatformWindowRegistry, PointerEventsExposeExplicitLocalAndDesktopValidity) {
    std::optional<Platform> platform;
    if (!TryCreatePlatform(platform)) {
        GTEST_SKIP() << "No display server; cannot create SDL windows";
    }

    auto windowResult = CreateWindow(*platform, "M1 Pointer Event Coordinates");
    ASSERT_TRUE(windowResult.IsOk()) << windowResult.GetError().Message();
    Window window = std::move(windowResult).Unwrap();

    auto nativeResult = window.GetNativeHandle();
    ASSERT_TRUE(nativeResult.IsOk()) << nativeResult.GetError().Message();
    const SDL_WindowID nativeId = SDL_GetWindowID(static_cast<SDL_Window*>(nativeResult.Unwrap()));
    ASSERT_NE(nativeId, 0U);

    auto capabilitiesResult = platform->GetMultiWindowCapabilities();
    ASSERT_TRUE(capabilitiesResult.IsOk()) << capabilitiesResult.GetError().Message();
    const auto capabilities = capabilitiesResult.Unwrap();
    const bool expectDesktop =
        capabilities.absoluteWindowPosition && capabilities.globalMousePosition;

    auto initialPoll = platform->PollEvents();
    ASSERT_TRUE(initialPoll.IsOk()) << initialPoll.GetError().Message();

    SDL_Event moved{};
    moved.type = SDL_EVENT_WINDOW_MOVED;
    moved.window.timestamp = SDL_GetTicksNS();
    moved.window.windowID = nativeId;
    moved.window.data1 = -1600;
    moved.window.data2 = 80;
    ASSERT_TRUE(SDL_PushEvent(&moved));

    SDL_Event motion{};
    motion.type = SDL_EVENT_MOUSE_MOTION;
    motion.motion.timestamp = SDL_GetTicksNS();
    motion.motion.windowID = nativeId;
    motion.motion.x = 25.5F;
    motion.motion.y = 12.25F;
    motion.motion.xrel = 4.0F;
    motion.motion.yrel = -3.0F;
    ASSERT_TRUE(SDL_PushEvent(&motion));

    SDL_Event buttonDown{};
    buttonDown.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
    buttonDown.button.timestamp = SDL_GetTicksNS();
    buttonDown.button.windowID = nativeId;
    buttonDown.button.button = SDL_BUTTON_LEFT;
    buttonDown.button.x = 0.0F;
    buttonDown.button.y = 0.0F;
    ASSERT_TRUE(SDL_PushEvent(&buttonDown));

    SDL_Event buttonUp = buttonDown;
    buttonUp.type = SDL_EVENT_MOUSE_BUTTON_UP;
    buttonUp.button.timestamp = SDL_GetTicksNS();
    ASSERT_TRUE(SDL_PushEvent(&buttonUp));

    SDL_Event wheel{};
    wheel.type = SDL_EVENT_MOUSE_WHEEL;
    wheel.wheel.timestamp = SDL_GetTicksNS();
    wheel.wheel.windowID = nativeId;
    wheel.wheel.x = 0.0F;
    wheel.wheel.y = 1.0F;
    wheel.wheel.mouse_x = 30.0F;
    wheel.wheel.mouse_y = 40.0F;
    ASSERT_TRUE(SDL_PushEvent(&wheel));

    auto poll = platform->PollEvents();
    ASSERT_TRUE(poll.IsOk()) << poll.GetError().Message();

    const auto findEvent = [&](EventType type) {
        return std::find_if(platform->GetEvents().begin(), platform->GetEvents().end(),
                            [&](const Event& event) {
                                return event.type == type && event.windowId == window.Id();
                            });
    };

    const auto mouseMove = findEvent(EventType::MouseMove);
    ASSERT_NE(mouseMove, platform->GetEvents().end());
    EXPECT_TRUE(mouseMove->data.mouseMove.position.hasLocal);
    EXPECT_FLOAT_EQ(mouseMove->data.mouseMove.position.local.x, 25.5F);
    EXPECT_FLOAT_EQ(mouseMove->data.mouseMove.position.local.y, 12.25F);
    EXPECT_EQ(mouseMove->data.mouseMove.position.hasDesktop, expectDesktop);
    if (expectDesktop) {
        EXPECT_FLOAT_EQ(mouseMove->data.mouseMove.position.desktop.x, -1574.5F);
        EXPECT_FLOAT_EQ(mouseMove->data.mouseMove.position.desktop.y, 92.25F);
    }

    const auto mouseButton = findEvent(EventType::MouseButtonDown);
    ASSERT_NE(mouseButton, platform->GetEvents().end());
    EXPECT_TRUE(mouseButton->data.mouseButton.position.hasLocal);
    EXPECT_FLOAT_EQ(mouseButton->data.mouseButton.position.local.x, 0.0F);
    EXPECT_FLOAT_EQ(mouseButton->data.mouseButton.position.local.y, 0.0F);
    EXPECT_EQ(mouseButton->data.mouseButton.position.hasDesktop, expectDesktop);
    if (expectDesktop) {
        EXPECT_FLOAT_EQ(mouseButton->data.mouseButton.position.desktop.x, -1600.0F);
        EXPECT_FLOAT_EQ(mouseButton->data.mouseButton.position.desktop.y, 80.0F);
    }

    const auto mouseWheel = findEvent(EventType::MouseWheel);
    ASSERT_NE(mouseWheel, platform->GetEvents().end());
    EXPECT_TRUE(mouseWheel->data.mouseWheel.position.hasLocal);
    EXPECT_FLOAT_EQ(mouseWheel->data.mouseWheel.position.local.x, 30.0F);
    EXPECT_FLOAT_EQ(mouseWheel->data.mouseWheel.position.local.y, 40.0F);
    EXPECT_EQ(mouseWheel->data.mouseWheel.position.hasDesktop, expectDesktop);
    if (expectDesktop) {
        EXPECT_FLOAT_EQ(mouseWheel->data.mouseWheel.position.desktop.x, -1570.0F);
        EXPECT_FLOAT_EQ(mouseWheel->data.mouseWheel.position.desktop.y, 120.0F);
    }
    EXPECT_FALSE(platform->ShouldQuit());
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
