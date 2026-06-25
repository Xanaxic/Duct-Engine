#include "engine/platform/event.h"
#include "engine/platform/platform.h"
#include "engine/platform/timer.h"
#include "engine/platform/window.h"

#include <cstdint>
#include <gtest/gtest.h>
#include <string>
#include <string_view>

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
    }

    // Test 3: PlatformInitDesc defaults
    {
        duct::platform::PlatformInitDesc desc;
        EXPECT_TRUE(desc.appName != nullptr);
        EXPECT_TRUE(std::string(desc.appName) == "Duct Engine");
        EXPECT_TRUE(desc.enableGamepad == false);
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
        EXPECT_TRUE(event.windowId == 0);
    }

    // Test 7: Event with WindowResizeData
    {
        duct::platform::Event event;
        event.type = duct::platform::EventType::WindowResize;
        event.windowId = 1;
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

    // Test 9: Event with MouseMoveData
    {
        duct::platform::Event event;
        event.type = duct::platform::EventType::MouseMove;
        event.data.mouseMove.x = 100.0f;
        event.data.mouseMove.y = 200.0f;
        event.data.mouseMove.dx = 5.0f;
        event.data.mouseMove.dy = -3.0f;
        EXPECT_TRUE(event.data.mouseMove.x == 100.0f);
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
        EXPECT_TRUE(window.IsMinimized() == false);
        // New text-input lifecycle API also returns errors on uninitialised Window.
        EXPECT_TRUE(window.SetTextInputEnabled(true).IsErr());
        EXPECT_TRUE(window.SetTextInputEnabled(false).IsErr());
        EXPECT_FALSE(window.IsTextInputEnabled());
        duct::platform::TextInputRect rect{0, 0, 100, 20};
        EXPECT_TRUE(window.SetTextInputArea(rect, 0).IsErr());
        EXPECT_TRUE(window.GetDisplayScale().IsErr());
        EXPECT_TRUE(window.SetCursorShape(duct::platform::CursorShape::Arrow).IsErr());
        EXPECT_TRUE(window.SetCursorVisible(true).IsErr());
        EXPECT_TRUE(window.SetCursorVisible(false).IsErr());
    }
}
