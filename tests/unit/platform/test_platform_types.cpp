#include "engine/platform/event.h"
#include "engine/platform/platform.h"
#include "engine/platform/timer.h"
#include "engine/platform/window.h"
#include "engine/platform/window_chrome_internal.h"

#if defined(_WIN32)
#include "engine/platform/win32/window_chrome_win32.h"
#endif

#include <cstdint>
#include <gtest/gtest.h>
#include <optional>
#include <string>
#include <string_view>

TEST(PlatformWindowChrome, CommonResolverHonorsExplicitRegionsBeforeFallback) {
    duct::platform::WindowHitTestProvider provider;
    provider.fallbackTitleBarHeight = 64;
    provider.fallbackResizeBorder = 6;
    provider.regions.push_back(duct::platform::WindowHitTestRect{
        .region = duct::platform::WindowHitTestRegion::Client,
        .rect = duct::platform::WindowChromeRect{.x = 900, .y = 6, .width = 100, .height = 58},
    });

    EXPECT_EQ(duct::platform::detail::ResolveWindowHitTestRegion(provider, 1000, 700, 950, 20),
              duct::platform::WindowHitTestRegion::Client);
    EXPECT_EQ(duct::platform::detail::ResolveWindowHitTestRegion(provider, 1000, 700, 400, 20),
              duct::platform::WindowHitTestRegion::Caption);
    EXPECT_EQ(duct::platform::detail::ResolveWindowHitTestRegion(provider, 1000, 700, 2, 2),
              duct::platform::WindowHitTestRegion::ResizeTopLeft);
    EXPECT_EQ(duct::platform::detail::ResolveWindowHitTestRegion(provider, 1000, 700, 999, 350),
              duct::platform::WindowHitTestRegion::ResizeRight);
}

TEST(PlatformWindowChrome, CommonResolverRejectsPointsOutsideProviderExtent) {
    const std::optional<duct::platform::WindowHitTestProvider> provider;
    EXPECT_EQ(duct::platform::detail::ResolveWindowHitTestRegion(provider, 1000, 700, -1, 20),
              duct::platform::WindowHitTestRegion::Client);
    EXPECT_EQ(duct::platform::detail::ResolveWindowHitTestRegion(provider, 1000, 700, 1000, 20),
              duct::platform::WindowHitTestRegion::Client);
    EXPECT_EQ(duct::platform::detail::ResolveWindowHitTestRegion(provider, 0, 700, 0, 0),
              duct::platform::WindowHitTestRegion::Client);
}

TEST(PlatformWindowChrome, CommonResolverClassifiesResizeRegions) {
    EXPECT_TRUE(duct::platform::detail::IsResizeHitTestRegion(
        duct::platform::WindowHitTestRegion::ResizeBottomRight));
    EXPECT_FALSE(duct::platform::detail::IsResizeHitTestRegion(
        duct::platform::WindowHitTestRegion::Caption));
    EXPECT_FALSE(duct::platform::detail::IsResizeHitTestRegion(
        duct::platform::WindowHitTestRegion::MaximizeButton));
}

#if defined(_WIN32)
TEST(PlatformNativeError, Win32AndHResultFactoriesPreserveNativeMetadata) {
    const auto win32Error = duct::platform::win32::MakeWin32Error("SetWindowPos", 5U);
    EXPECT_EQ(win32Error.Code(), duct::ErrorCode::PlatformFailure);
    EXPECT_EQ(win32Error.Subsystem(), duct::ErrorSubsystem::Platform);
    ASSERT_TRUE(win32Error.NativeCode().has_value());
    EXPECT_EQ(win32Error.NativeCode()->domain, duct::NativeErrorDomain::Win32);
    EXPECT_EQ(win32Error.NativeCode()->value, 5);

    constexpr HRESULT kFailure = static_cast<HRESULT>(0x80004005L);
    const auto hresultError =
        duct::platform::win32::MakeHResultError("DwmExtendFrameIntoClientArea", kFailure);
    EXPECT_EQ(hresultError.Code(), duct::ErrorCode::PlatformFailure);
    ASSERT_TRUE(hresultError.NativeCode().has_value());
    EXPECT_EQ(hresultError.NativeCode()->domain, duct::NativeErrorDomain::HResult);
    EXPECT_EQ(hresultError.NativeCode()->value, static_cast<std::int64_t>(kFailure));
}

TEST(PlatformWindowChrome, MapsClientPointUsingProviderAndClientExtents) {
    const auto dpiVirtualized = duct::platform::win32::MapClientPointToProviderCoordinates(
        POINT{.x = 1268, .y = 20}, SIZE{.cx = 1360, .cy = 980}, SIZE{.cx = 1360, .cy = 980});
    ASSERT_TRUE(dpiVirtualized.has_value());
    EXPECT_EQ(dpiVirtualized->x, 1268);
    EXPECT_EQ(dpiVirtualized->y, 20);

    const auto highDensity = duct::platform::win32::MapClientPointToProviderCoordinates(
        POINT{.x = 1902, .y = 30}, SIZE{.cx = 2040, .cy = 1470}, SIZE{.cx = 1360, .cy = 980});
    ASSERT_TRUE(highDensity.has_value());
    EXPECT_EQ(highDensity->x, 1268);
    EXPECT_EQ(highDensity->y, 20);
}

TEST(PlatformWindowChrome, RejectsInvalidProviderCoordinateExtents) {
    EXPECT_FALSE(duct::platform::win32::MapClientPointToProviderCoordinates(
                     POINT{.x = 1, .y = 1}, SIZE{.cx = 0, .cy = 980}, SIZE{.cx = 1360, .cy = 980})
                     .has_value());
}

TEST(PlatformWindowChrome, FallbackHitTestUsesProviderExtentWithoutSecondDpiConversion) {
    constexpr SIZE kProviderExtent{.cx = 2040, .cy = 1470};

    EXPECT_EQ(duct::platform::win32::ResolveFallbackHitTest(kProviderExtent, 1945, 90, 6, 64),
              HTCLIENT);
    EXPECT_EQ(duct::platform::win32::ResolveFallbackHitTest(kProviderExtent, 2039, 90, 6, 64),
              HTRIGHT);
}

TEST(PlatformWindowChrome, MaximizedBoundsUseWorkAreaAt1080p2kAnd4k) {
    struct Case {
        RECT monitor;
        RECT work;
        POINT expectedPosition;
        POINT expectedSize;
    };
    constexpr Case kCases[]{
        {
            .monitor = RECT{.left = 0, .top = 0, .right = 1920, .bottom = 1080},
            .work = RECT{.left = 0, .top = 0, .right = 1920, .bottom = 1040},
            .expectedPosition = POINT{.x = 0, .y = 0},
            .expectedSize = POINT{.x = 1920, .y = 1040},
        },
        {
            .monitor = RECT{.left = 0, .top = 0, .right = 2560, .bottom = 1440},
            .work = RECT{.left = 0, .top = 48, .right = 2560, .bottom = 1440},
            .expectedPosition = POINT{.x = 0, .y = 48},
            .expectedSize = POINT{.x = 2560, .y = 1392},
        },
        {
            .monitor = RECT{.left = -3840, .top = 0, .right = 0, .bottom = 2160},
            .work = RECT{.left = -3840, .top = 0, .right = -64, .bottom = 2160},
            .expectedPosition = POINT{.x = 0, .y = 0},
            .expectedSize = POINT{.x = 3776, .y = 2160},
        },
    };

    for (const auto& testCase : kCases) {
        MINMAXINFO info{};
        duct::platform::win32::ApplyMaximizedWorkArea(testCase.monitor, testCase.work, info);
        EXPECT_EQ(info.ptMaxPosition.x, testCase.expectedPosition.x);
        EXPECT_EQ(info.ptMaxPosition.y, testCase.expectedPosition.y);
        EXPECT_EQ(info.ptMaxSize.x, testCase.expectedSize.x);
        EXPECT_EQ(info.ptMaxSize.y, testCase.expectedSize.y);
    }
}

TEST(PlatformWindowChrome, ClientDrawnMaximizePreservesNativeHitTest) {
    duct::platform::WindowHitTestProvider provider;
    provider.maximizeButtonPaintPolicy =
        duct::platform::WindowMaximizeButtonPaintPolicy::ClientDrawn;
    provider.regions.push_back(duct::platform::WindowHitTestRect{
        .region = duct::platform::WindowHitTestRegion::MaximizeButton,
        .rect = duct::platform::WindowChromeRect{.x = 100, .y = 0, .width = 46, .height = 32},
    });

    EXPECT_EQ(
        duct::platform::win32::HitTestFromProvider(provider, SIZE{.cx = 200, .cy = 100}, 120, 16),
        HTMAXBUTTON);
}

TEST(PlatformWindowChrome, ClientDrawnMaximizeConsumesNativeCaptionMouseMessages) {
    using duct::platform::win32::Win32MaximizeMessageAction;

    duct::platform::WindowHitTestProvider provider;
    provider.maximizeButtonPaintPolicy =
        duct::platform::WindowMaximizeButtonPaintPolicy::ClientDrawn;

    EXPECT_EQ(duct::platform::win32::ResolveClientDrawnMaximizeMessage(provider, WM_NCMOUSEMOVE,
                                                                       HTMAXBUTTON),
              (duct::platform::win32::Win32MaximizeMessageDecision{
                  .action = Win32MaximizeMessageAction::Hover,
              }));
    EXPECT_EQ(duct::platform::win32::ResolveClientDrawnMaximizeMessage(provider, WM_NCLBUTTONDOWN,
                                                                       HTMAXBUTTON),
              (duct::platform::win32::Win32MaximizeMessageDecision{
                  .action = Win32MaximizeMessageAction::Press,
              }));
    EXPECT_EQ(duct::platform::win32::ResolveClientDrawnMaximizeMessage(provider, WM_NCLBUTTONUP,
                                                                       HTMAXBUTTON),
              (duct::platform::win32::Win32MaximizeMessageDecision{
                  .action = Win32MaximizeMessageAction::Release,
              }));
    EXPECT_EQ(duct::platform::win32::ResolveClientDrawnMaximizeMessage(provider, WM_NCMOUSELEAVE,
                                                                       HTNOWHERE),
              (duct::platform::win32::Win32MaximizeMessageDecision{
                  .action = Win32MaximizeMessageAction::Leave,
              }));

    EXPECT_EQ(duct::platform::win32::ResolveClientDrawnMaximizeMessage(provider, WM_NCMOUSEMOVE,
                                                                       HTMINBUTTON),
              duct::platform::win32::Win32MaximizeMessageDecision{});
    EXPECT_EQ(duct::platform::win32::ResolveClientDrawnMaximizeMessage(provider, WM_NCLBUTTONDOWN,
                                                                       HTCLOSE),
              duct::platform::win32::Win32MaximizeMessageDecision{});
}

TEST(PlatformWindowChrome, PlatformRenderedMaximizeMessagesContinueToNativeWindowProcedure) {
    duct::platform::WindowHitTestProvider provider;

    EXPECT_EQ(duct::platform::win32::ResolveClientDrawnMaximizeMessage(provider, WM_NCMOUSEMOVE,
                                                                       HTMAXBUTTON),
              duct::platform::win32::Win32MaximizeMessageDecision{});
}

TEST(PlatformWindowChrome, ResolvesNativeCaptionButtonCommandFromHitTest) {
    using duct::platform::win32::Win32CaptionButtonCommand;

    EXPECT_EQ(duct::platform::win32::ResolveCaptionButtonCommand(HTMAXBUTTON),
              Win32CaptionButtonCommand::MaximizeOrRestore);
    EXPECT_EQ(duct::platform::win32::ResolveCaptionButtonCommand(HTCLIENT),
              Win32CaptionButtonCommand::None);
}
#endif

TEST(PlatformDisplayTypes, DefaultsAreInvalidOrUnsupported) {
    const duct::platform::DisplayId displayId;
    EXPECT_FALSE(displayId.IsValid());
    EXPECT_FALSE(static_cast<bool>(displayId));

    const duct::platform::DesktopLogicalRect rect;
    EXPECT_EQ(rect.x, 0);
    EXPECT_EQ(rect.y, 0);
    EXPECT_EQ(rect.width, 0U);
    EXPECT_EQ(rect.height, 0U);

    const duct::platform::DisplaySnapshot display;
    EXPECT_FALSE(display.id.IsValid());
    EXPECT_EQ(display.dpiScale, 1.0F);
    EXPECT_FALSE(display.primary);

    const duct::platform::DesktopLogicalPosition pointerPosition;
    EXPECT_EQ(pointerPosition.x, 0.0F);
    EXPECT_EQ(pointerPosition.y, 0.0F);

    const duct::platform::MultiWindowCapabilities capabilities;
    EXPECT_FALSE(capabilities.topLevelWindows);
    EXPECT_FALSE(capabilities.absoluteWindowPosition);
    EXPECT_FALSE(capabilities.globalMousePosition);
    EXPECT_FALSE(capabilities.hoveredWindowIdentity);
    EXPECT_FALSE(capabilities.crossWindowPointerCapture);
    EXPECT_FALSE(capabilities.pointerInputPassthrough);
    EXPECT_FALSE(capabilities.perWindowDpi);
    EXPECT_FALSE(capabilities.utilityWindows);
    EXPECT_FALSE(capabilities.parentWindows);
    EXPECT_FALSE(capabilities.borderlessWindows);
}

TEST(PlatformDisplayTypes, UninitializedPlatformQueriesFailExplicitly) {
    duct::platform::Platform platform;
    const auto displays = platform.GetDisplays();
    ASSERT_TRUE(displays.IsErr());
    EXPECT_EQ(displays.GetError().Code(), duct::ErrorCode::NotInitialized);
    const auto capabilities = platform.GetMultiWindowCapabilities();
    ASSERT_TRUE(capabilities.IsErr());
    EXPECT_EQ(capabilities.GetError().Code(), duct::ErrorCode::NotInitialized);
    const auto pointerRouting = platform.GetPointerRoutingPolicy();
    ASSERT_TRUE(pointerRouting.IsErr());
    EXPECT_EQ(pointerRouting.GetError().Code(), duct::ErrorCode::NotInitialized);
    const auto pointerPosition = platform.GetGlobalPointerPosition();
    ASSERT_TRUE(pointerPosition.IsErr());
    EXPECT_EQ(pointerPosition.GetError().Code(), duct::ErrorCode::NotInitialized);
    const auto pointerFocus = platform.GetPointerFocusWindowId();
    ASSERT_TRUE(pointerFocus.IsErr());
    EXPECT_EQ(pointerFocus.GetError().Code(), duct::ErrorCode::NotInitialized);
    const auto capture = platform.SetPointerCapture(std::nullopt);
    ASSERT_TRUE(capture.IsErr());
    EXPECT_EQ(capture.GetError().Code(), duct::ErrorCode::NotInitialized);
}

TEST(PlatformTypes, MigratedCases) {
    // Test 1: VsyncMode values
    {
        EXPECT_TRUE(duct::platform::VsyncMode::Off == duct::platform::VsyncMode::Off);
        EXPECT_TRUE(duct::platform::VsyncMode::On == duct::platform::VsyncMode::On);
        EXPECT_TRUE(duct::platform::VsyncMode::Mailbox == duct::platform::VsyncMode::Mailbox);
        EXPECT_TRUE(duct::platform::VsyncMode::Adaptive == duct::platform::VsyncMode::Adaptive);
    }

    // Test 2: WindowDesc defaults
    {
        duct::platform::WindowDesc desc;
        EXPECT_TRUE(desc.title != nullptr);
        EXPECT_TRUE(std::string(desc.title) == "Duct Engine");
        EXPECT_TRUE(desc.width == 1280);
        EXPECT_TRUE(desc.height == 720);
        EXPECT_TRUE(desc.vsync == duct::platform::VsyncMode::Mailbox);
        EXPECT_TRUE(desc.resizable == true);
        EXPECT_TRUE(desc.highDpi == true);
        EXPECT_EQ(desc.surfaceIntent, duct::platform::WindowSurfaceIntent::VulkanSurface);
        EXPECT_TRUE(desc.chromeMode == duct::platform::WindowChromeMode::NativeDecorated);
        EXPECT_EQ(desc.sizeConstraints.minimumWidth, 320u);
        EXPECT_EQ(desc.sizeConstraints.minimumHeight, 200u);
        EXPECT_EQ(desc.sizeConstraints.workAreaPolicy, duct::platform::WindowWorkAreaPolicy::None);
        EXPECT_EQ(desc.initialVisibility, duct::platform::WindowInitialVisibility::Visible);
        EXPECT_EQ(desc.taskbarMode, duct::platform::WindowTaskbarMode::Normal);
        EXPECT_EQ(desc.pointerInputMode, duct::platform::WindowPointerInputMode::Normal);
        EXPECT_FALSE(desc.parent.has_value());
        EXPECT_FALSE(desc.initialPosition.has_value());
        EXPECT_TRUE(desc.focusable);
        EXPECT_FALSE(desc.alwaysOnTop);
    }

    // Test 3: PlatformInitDesc defaults
    {
        duct::platform::PlatformInitDesc desc;
        EXPECT_TRUE(desc.appName != nullptr);
        EXPECT_TRUE(std::string(desc.appName) == "Duct Engine");
        EXPECT_TRUE(desc.enableGamepad == false);
        EXPECT_EQ(desc.pointerRouting, duct::platform::PointerRoutingPolicy::SingleWindowDefault);
        EXPECT_EQ(desc.eventQueueCapacity, duct::platform::EventQueue::kDefaultCapacity);
    }

    // Test 4: EventType enum values
    {
        auto t = duct::platform::EventType::Quit;
        (void)t;
        t = duct::platform::EventType::WindowClose;
        (void)t;
        t = duct::platform::EventType::WindowResize;
        (void)t;
        t = duct::platform::EventType::WindowFramebufferResize;
        (void)t;
        t = duct::platform::EventType::WindowInteractiveResizeBegin;
        (void)t;
        t = duct::platform::EventType::WindowInteractiveResizeEnd;
        (void)t;
        t = duct::platform::EventType::WindowFocus;
        (void)t;
        t = duct::platform::EventType::KeyDown;
        (void)t;
        t = duct::platform::EventType::KeyUp;
        (void)t;
        t = duct::platform::EventType::MouseMove;
        (void)t;
        t = duct::platform::EventType::MouseButtonDown;
        (void)t;
        t = duct::platform::EventType::MouseButtonUp;
        (void)t;
        t = duct::platform::EventType::MouseWheel;
        (void)t;
        t = duct::platform::EventType::TextInput;
        (void)t;
        t = duct::platform::EventType::WindowDisplayScaleChanged;
        (void)t;
        t = duct::platform::EventType::WindowMoved;
        (void)t;
        t = duct::platform::EventType::WindowPointerEnter;
        (void)t;
        t = duct::platform::EventType::WindowPointerLeave;
        (void)t;
        t = duct::platform::EventType::WindowMinimized;
        (void)t;
        t = duct::platform::EventType::WindowRestored;
        (void)t;
    }

    // Test 5: CursorShape enum values
    {
        auto shape = duct::platform::CursorShape::Arrow;
        (void)shape;
        shape = duct::platform::CursorShape::TextInput;
        (void)shape;
        shape = duct::platform::CursorShape::Crosshair;
        (void)shape;
        shape = duct::platform::CursorShape::ResizeAll;
        (void)shape;
        shape = duct::platform::CursorShape::ResizeNS;
        (void)shape;
        shape = duct::platform::CursorShape::ResizeEW;
        (void)shape;
        shape = duct::platform::CursorShape::ResizeNESW;
        (void)shape;
        shape = duct::platform::CursorShape::ResizeNWSE;
        (void)shape;
        shape = duct::platform::CursorShape::Hand;
        (void)shape;
        shape = duct::platform::CursorShape::Wait;
        (void)shape;
        shape = duct::platform::CursorShape::Progress;
        (void)shape;
        shape = duct::platform::CursorShape::NotAllowed;
        (void)shape;
    }

    // Test 6: Event struct default initialization
    {
        duct::platform::Event event;
        EXPECT_FALSE(event.windowId.IsValid());
    }

    // Test 6b: Window chrome contract types
    {
        auto mode = duct::platform::WindowChromeMode::NativeDecorated;
        (void)mode;
        mode = duct::platform::WindowChromeMode::Borderless;
        (void)mode;
        mode = duct::platform::WindowChromeMode::CustomEditorChrome;
        (void)mode;

        auto region = duct::platform::WindowHitTestRegion::Client;
        (void)region;
        region = duct::platform::WindowHitTestRegion::Caption;
        (void)region;
        region = duct::platform::WindowHitTestRegion::ResizeLeft;
        (void)region;
        region = duct::platform::WindowHitTestRegion::ResizeRight;
        (void)region;
        region = duct::platform::WindowHitTestRegion::ResizeTop;
        (void)region;
        region = duct::platform::WindowHitTestRegion::ResizeBottom;
        (void)region;
        region = duct::platform::WindowHitTestRegion::ResizeTopLeft;
        (void)region;
        region = duct::platform::WindowHitTestRegion::ResizeTopRight;
        (void)region;
        region = duct::platform::WindowHitTestRegion::ResizeBottomLeft;
        (void)region;
        region = duct::platform::WindowHitTestRegion::ResizeBottomRight;
        (void)region;
        region = duct::platform::WindowHitTestRegion::MinimizeButton;
        (void)region;
        region = duct::platform::WindowHitTestRegion::MaximizeButton;
        (void)region;
        region = duct::platform::WindowHitTestRegion::CloseButton;
        (void)region;

        duct::platform::WindowHitTestProvider provider;
        EXPECT_TRUE(provider.fallbackTitleBarHeight > 0);
        EXPECT_TRUE(provider.fallbackResizeBorder > 0);
        EXPECT_EQ(provider.maximizeButtonPaintPolicy,
                  duct::platform::WindowMaximizeButtonPaintPolicy::PlatformRendered);

        duct::platform::WindowChromeCapabilities capabilities;
        EXPECT_TRUE(capabilities.nativeDecorated);
        EXPECT_FALSE(capabilities.borderless);
        EXPECT_FALSE(capabilities.customEditorChrome);
        EXPECT_FALSE(capabilities.clientChromeHitTest);
        EXPECT_EQ(capabilities.maximizeButtonActionOwner,
                  duct::platform::WindowMaximizeButtonActionOwner::Platform);
        EXPECT_EQ(capabilities.interactiveResizePresentationOwner,
                  duct::platform::WindowInteractiveResizePresentationOwner::Platform);
        EXPECT_EQ(duct::platform::kInteractiveResizeBackground.r, 19);
        EXPECT_EQ(duct::platform::kInteractiveResizeLabelColor.r, 214);
        EXPECT_STREQ(duct::platform::kInteractiveResizeLabel, "Resizing...");
        EXPECT_TRUE(capabilities.dpi == 96);
    }

    // Test 7: Event with WindowResizeData
    {
        duct::platform::Event event;
        event.type = duct::platform::EventType::WindowResize;
        event.windowId = duct::platform::WindowId{.index = 1U, .generation = 1U};
        event.data.windowResize.width = 1920;
        event.data.windowResize.height = 1080;
        EXPECT_TRUE(event.data.windowResize.width == 1920);
        EXPECT_TRUE(event.data.windowResize.height == 1080);
    }

    // Test 8: Event with KeyData
    {
        duct::platform::Event event;
        event.type = duct::platform::EventType::KeyDown;
        event.data.key.key = 65; // 'A'
        event.data.key.mods = 0;
        event.data.key.repeat = false;
        EXPECT_TRUE(event.data.key.key == 65);
    }

    // Test 8a: Event with virtual-desktop WindowMoved position
    {
        duct::platform::Event event;
        event.type = duct::platform::EventType::WindowMoved;
        event.data.windowMoved = duct::platform::WindowLogicalPosition{.x = -1920, .y = 75};
        EXPECT_EQ(event.data.windowMoved.x, -1920);
        EXPECT_EQ(event.data.windowMoved.y, 75);
    }

    // Test 9: Event with MouseMoveData
    {
        duct::platform::Event event;
        event.type = duct::platform::EventType::MouseMove;
        event.data.mouseMove.position.local = {.x = 100.0F, .y = 200.0F};
        event.data.mouseMove.position.desktop = {.x = -1180.0F, .y = 264.0F};
        event.data.mouseMove.position.hasLocal = true;
        event.data.mouseMove.position.hasDesktop = true;
        event.data.mouseMove.dx = 5.0f;
        event.data.mouseMove.dy = -3.0f;
        EXPECT_TRUE(event.data.mouseMove.position.local.x == 100.0F);
        EXPECT_TRUE(event.data.mouseMove.position.desktop.x == -1180.0F);
        EXPECT_TRUE(event.data.mouseMove.position.hasLocal);
        EXPECT_TRUE(event.data.mouseMove.position.hasDesktop);
        EXPECT_TRUE(event.data.mouseMove.dx == 5.0f);
    }

    // Test 10: BackendName
    {
        EXPECT_TRUE(std::string_view(duct::platform::BackendName()) == "SDL3");
    }

    // Test 11: Window default is null-like
    {
        duct::platform::Window window;
        // Default-constructed Window has no impl, so failable queries return errors.
        EXPECT_TRUE(window.GetLogicalSize().IsErr());
        EXPECT_TRUE(window.GetFramebufferSize().IsErr());
        EXPECT_TRUE(window.GetPosition().IsErr());
        EXPECT_TRUE(window.SetPosition({.x = -100, .y = 50}).IsErr());
        EXPECT_TRUE(window.IsVisible().IsErr());
        EXPECT_TRUE(window.IsFocused().IsErr());
        EXPECT_TRUE(window.IsMinimized().IsErr());
        EXPECT_TRUE(window.Show(duct::platform::WindowShowActivation::NoActivate).IsErr());
        EXPECT_TRUE(window.Hide().IsErr());
        EXPECT_TRUE(window.Activate().IsErr());
        EXPECT_TRUE(window.SetTitle("Duct").IsErr());
        EXPECT_TRUE(window.SetOpacity(1.0F).IsErr());
        EXPECT_TRUE(window.SetAlwaysOnTop(true).IsErr());
        EXPECT_TRUE(window.SetParent(std::nullopt).IsErr());
        EXPECT_TRUE(window.BeginRetirement().IsErr());
        // New text-input lifecycle API also returns errors on uninitialised Window.
        EXPECT_TRUE(window.SetTextInputEnabled(true).IsErr());
        EXPECT_TRUE(window.SetTextInputEnabled(false).IsErr());
        EXPECT_TRUE(window.IsTextInputEnabled().IsErr());
        duct::platform::TextInputRect rect{0, 0, 100, 20};
        EXPECT_TRUE(window.SetTextInputArea(rect, 0).IsErr());
        EXPECT_TRUE(window.GetDisplayScale().IsErr());
        EXPECT_TRUE(window.SetCursorShape(duct::platform::CursorShape::Arrow).IsErr());
        EXPECT_TRUE(window.SetCursorVisible(true).IsErr());
        EXPECT_TRUE(window.SetCursorVisible(false).IsErr());
        EXPECT_TRUE(
            window.SetChromeMode(duct::platform::WindowChromeMode::NativeDecorated).IsErr());
        EXPECT_TRUE(window.SetHitTestProvider(duct::platform::WindowHitTestProvider{}).IsErr());
        EXPECT_TRUE(window.ClearHitTestProvider().IsErr());
        EXPECT_TRUE(window.Minimize().IsErr());
        EXPECT_TRUE(window.MaximizeOrRestore().IsErr());
        EXPECT_TRUE(window.RequestClose().IsErr());
        EXPECT_TRUE(window.IsMaximized().IsErr());
        EXPECT_TRUE(window.GetPlacement().IsErr());
        EXPECT_TRUE(
            window.SetPlacement(duct::platform::WindowPlacement{.width = 1, .height = 1}).IsErr());
        EXPECT_TRUE(window.GetChromeCapabilities().IsErr());
        EXPECT_TRUE(window.SetSizeConstraints(duct::platform::WindowSizeConstraints{}).IsErr());
    }
}
