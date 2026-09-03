// Viewport input ownership tests.
//
// The viewport image is pure draw output. Product routing owns pointer gestures and derives
// keyboard ownership from the same event decision, not from draw-time UI state.

#include "editor-app/app/product/dispatch/editor_viewport_input_router.h"

#include "engine/platform/event.h"
#include "engine/platform/input.h"
#include "engine/ui/editor_framework/editor_action_registry.h"
#include "engine/ui/editor_framework/editor_binding_registry.h"
#include "engine/ui/editor_framework/editor_builtin_actions.h"
#include "engine/ui/editor_framework/editor_input_system.h"
#include "engine/ui/editor_framework/viewport_navigation_tool.h"

#include <array>
#include <cstdint>

#include <gtest/gtest.h>

namespace {

using duct::editor::EditorSceneViewportEventTarget;
using duct::editor::EditorViewportInputDecision;
using duct::editor::EditorViewportInputFacts;
using duct::editor::EditorViewportInputRoute;
using duct::editor::EditorViewportInputRouter;
using duct::editor::EditorViewportPointerMode;

constexpr auto Window(std::uint32_t index) -> duct::platform::WindowId {
    return {.index = index, .generation = 1};
}

constexpr auto kNavigationButton =
    static_cast<std::uint8_t>(EditorViewportInputRouter::kNavigationButton);

auto MouseButtonEvent(duct::platform::EventType type, duct::platform::WindowId window,
                      std::uint8_t button) -> duct::platform::Event {
    duct::platform::Event event;
    event.type = type;
    event.windowId = window;
    event.data.mouseButton.button = button;
    return event;
}

auto MouseMoveEvent(duct::platform::WindowId window, float dx, float dy) -> duct::platform::Event {
    duct::platform::Event event;
    event.type = duct::platform::EventType::MouseMove;
    event.windowId = window;
    event.data.mouseMove.dx = dx;
    event.data.mouseMove.dy = dy;
    return event;
}

auto KeyEvent(duct::platform::EventType type, duct::platform::WindowId window,
              duct::platform::KeyCode key) -> duct::platform::Event {
    duct::platform::Event event;
    event.type = type;
    event.windowId = window;
    event.data.key.key = static_cast<std::int32_t>(key);
    return event;
}

auto OverViewport() -> EditorViewportInputFacts {
    return {.target = EditorSceneViewportEventTarget::Pointer};
}

auto OverPanel() -> EditorViewportInputFacts {
    return {.target = EditorSceneViewportEventTarget::None};
}

TEST(EditorViewportInputRouter, PrimaryPressAssignsKeyboardOwnershipFromItsFinalRoute) {
    constexpr auto kLeftButton = static_cast<std::uint8_t>(duct::platform::MouseButton::Left);
    const auto press =
        MouseButtonEvent(duct::platform::EventType::MouseButtonDown, Window(1), kLeftButton);

    auto owned = duct::editor::ResolveViewportKeyboardOwnership(
        press, {.target = EditorSceneViewportEventTarget::Pointer},
        {.route = EditorViewportInputRoute::Engine});
    ASSERT_TRUE(owned.has_value());
    EXPECT_TRUE(*owned);

    auto uiOwned = duct::editor::ResolveViewportKeyboardOwnership(
        press, {.target = EditorSceneViewportEventTarget::Pointer},
        {.route = EditorViewportInputRoute::Editor});
    ASSERT_TRUE(uiOwned.has_value());
    EXPECT_FALSE(*uiOwned);

    auto outside = duct::editor::ResolveViewportKeyboardOwnership(
        press, {.target = EditorSceneViewportEventTarget::None},
        {.route = EditorViewportInputRoute::Engine});
    ASSERT_TRUE(outside.has_value());
    EXPECT_FALSE(*outside);
}

TEST(EditorViewportInputRouter, NonPrimaryPressEventsDoNotChangeKeyboardOwnership) {
    const EditorViewportInputFacts facts{
        .target = EditorSceneViewportEventTarget::Pointer,
    };
    const EditorViewportInputDecision decision{.route = EditorViewportInputRoute::Engine};
    constexpr auto kLeftButton = static_cast<std::uint8_t>(duct::platform::MouseButton::Left);

    EXPECT_FALSE(
        duct::editor::ResolveViewportKeyboardOwnership(
            MouseButtonEvent(duct::platform::EventType::MouseButtonUp, Window(1), kLeftButton),
            facts, decision)
            .has_value());
    EXPECT_FALSE(duct::editor::ResolveViewportKeyboardOwnership(
                     MouseButtonEvent(duct::platform::EventType::MouseButtonDown, Window(1),
                                      kNavigationButton),
                     facts, decision)
                     .has_value());
    EXPECT_FALSE(
        duct::editor::ResolveViewportKeyboardOwnership(
            KeyEvent(duct::platform::EventType::KeyDown, Window(1), duct::platform::KeyCode::W),
            facts, decision)
            .has_value());
}

TEST(EditorViewportInputRouter, NavigationPressOverTheImageStartsCapture) {
    EditorViewportInputRouter router;

    auto press = router.Observe(
        MouseButtonEvent(duct::platform::EventType::MouseButtonDown, Window(1), kNavigationButton),
        OverViewport());
    ASSERT_TRUE(press.IsOk()) << press.GetError().Message();
    EXPECT_EQ(press.Unwrap().route, EditorViewportInputRoute::Engine);
    EXPECT_TRUE(press.Unwrap().captured);
    EXPECT_EQ(press.Unwrap().desiredPointerMode, EditorViewportPointerMode::Relative);
    EXPECT_EQ(router.CaptureWindow(), Window(1));
}

TEST(EditorViewportInputRouter, GestureSurvivesThePointerLeavingTheViewportRect) {
    EditorViewportInputRouter router;
    ASSERT_TRUE(router
                    .Observe(MouseButtonEvent(duct::platform::EventType::MouseButtonDown, Window(1),
                                              kNavigationButton),
                             OverViewport())
                    .IsOk());

    // The pointer is now over a different pane with keyboard ownership. The active gesture still
    // owns the input.
    auto motion = router.Observe(MouseMoveEvent(Window(1), 40.0F, -12.0F), OverPanel());
    ASSERT_TRUE(motion.IsOk()) << motion.GetError().Message();
    EXPECT_EQ(motion.Unwrap().route, EditorViewportInputRoute::Engine);

    auto key = router.Observe(
        KeyEvent(duct::platform::EventType::KeyDown, Window(1), duct::platform::KeyCode::W),
        OverPanel());
    ASSERT_TRUE(key.IsOk()) << key.GetError().Message();
    EXPECT_EQ(key.Unwrap().route, EditorViewportInputRoute::Engine);
    EXPECT_EQ(router.DesiredPointerMode(), EditorViewportPointerMode::Relative);
}

TEST(EditorViewportInputRouter, OnlyTheNavigationButtonReleaseEndsTheGesture) {
    EditorViewportInputRouter router;
    ASSERT_TRUE(router
                    .Observe(MouseButtonEvent(duct::platform::EventType::MouseButtonDown, Window(1),
                                              kNavigationButton),
                             OverViewport())
                    .IsOk());

    constexpr auto kLeftButton = static_cast<std::uint8_t>(duct::platform::MouseButton::Left);
    ASSERT_TRUE(router
                    .Observe(MouseButtonEvent(duct::platform::EventType::MouseButtonDown, Window(1),
                                              kLeftButton),
                             OverPanel())
                    .IsOk());
    auto otherRelease = router.Observe(
        MouseButtonEvent(duct::platform::EventType::MouseButtonUp, Window(1), kLeftButton),
        OverPanel());
    ASSERT_TRUE(otherRelease.IsOk());
    EXPECT_TRUE(router.IsCaptured());

    auto release = router.Observe(
        MouseButtonEvent(duct::platform::EventType::MouseButtonUp, Window(1), kNavigationButton),
        OverPanel());
    ASSERT_TRUE(release.IsOk()) << release.GetError().Message();
    // The release itself still reaches the engine so platform::Input sees the button go up.
    EXPECT_EQ(release.Unwrap().route, EditorViewportInputRoute::Engine);
    EXPECT_FALSE(release.Unwrap().captured);
    EXPECT_EQ(release.Unwrap().desiredPointerMode, EditorViewportPointerMode::Absolute);
    EXPECT_FALSE(router.IsCaptured());
}

TEST(EditorViewportInputRouter, KeyReleaseKeepsTheOwnerThatReceivedItsPress) {
    EditorViewportInputRouter router;
    duct::platform::Input input;
    input.BeginFrame();

    const auto navigateDown =
        MouseButtonEvent(duct::platform::EventType::MouseButtonDown, Window(1), kNavigationButton);
    auto navigatePress = router.Observe(navigateDown, OverViewport());
    ASSERT_TRUE(navigatePress.IsOk()) << navigatePress.GetError().Message();
    ASSERT_EQ(navigatePress.Unwrap().route, EditorViewportInputRoute::Engine);
    input.ApplyEvent(navigateDown);

    const auto keyDown =
        KeyEvent(duct::platform::EventType::KeyDown, Window(1), duct::platform::KeyCode::W);
    auto keyPress = router.Observe(keyDown, OverPanel());
    ASSERT_TRUE(keyPress.IsOk()) << keyPress.GetError().Message();
    ASSERT_EQ(keyPress.Unwrap().route, EditorViewportInputRoute::Engine);
    input.ApplyEvent(keyDown);
    ASSERT_TRUE(input.IsKeyDown(duct::platform::KeyCode::W));

    const auto navigateUp =
        MouseButtonEvent(duct::platform::EventType::MouseButtonUp, Window(1), kNavigationButton);
    auto navigateRelease = router.Observe(navigateUp, OverPanel());
    ASSERT_TRUE(navigateRelease.IsOk()) << navigateRelease.GetError().Message();
    ASSERT_EQ(navigateRelease.Unwrap().route, EditorViewportInputRoute::Engine);
    input.ApplyEvent(navigateUp);
    ASSERT_FALSE(router.IsCaptured());

    const auto keyUp =
        KeyEvent(duct::platform::EventType::KeyUp, Window(1), duct::platform::KeyCode::W);
    auto keyRelease = router.Observe(keyUp, OverPanel());
    ASSERT_TRUE(keyRelease.IsOk()) << keyRelease.GetError().Message();
    ASSERT_EQ(keyRelease.Unwrap().route, EditorViewportInputRoute::Engine);
    input.ApplyEvent(keyUp);
    EXPECT_FALSE(input.IsKeyDown(duct::platform::KeyCode::W));
    EXPECT_TRUE(input.WasKeyReleased(duct::platform::KeyCode::W));
}

TEST(EditorViewportInputRouter, MouseReleaseKeepsTheOwnerThatReceivedItsPress) {
    EditorViewportInputRouter router;
    ASSERT_TRUE(router
                    .Observe(MouseButtonEvent(duct::platform::EventType::MouseButtonDown, Window(1),
                                              kNavigationButton),
                             OverViewport())
                    .IsOk());

    constexpr auto kLeftButton = static_cast<std::uint8_t>(duct::platform::MouseButton::Left);
    auto leftPress = router.Observe(
        MouseButtonEvent(duct::platform::EventType::MouseButtonDown, Window(1), kLeftButton),
        OverPanel());
    ASSERT_TRUE(leftPress.IsOk()) << leftPress.GetError().Message();
    ASSERT_EQ(leftPress.Unwrap().route, EditorViewportInputRoute::Engine);

    ASSERT_TRUE(router
                    .Observe(MouseButtonEvent(duct::platform::EventType::MouseButtonUp, Window(1),
                                              kNavigationButton),
                             OverPanel())
                    .IsOk());
    ASSERT_FALSE(router.IsCaptured());

    auto leftRelease = router.Observe(
        MouseButtonEvent(duct::platform::EventType::MouseButtonUp, Window(1), kLeftButton),
        OverPanel());
    ASSERT_TRUE(leftRelease.IsOk()) << leftRelease.GetError().Message();
    EXPECT_EQ(leftRelease.Unwrap().route, EditorViewportInputRoute::Engine);
}

TEST(EditorViewportInputRouter, NavigationOverridesAStaleUiKeyboardClaim) {
    EditorViewportInputRouter router;
    EXPECT_TRUE(router.ShouldSuppressViewportActions(true));

    ASSERT_TRUE(router
                    .Observe(MouseButtonEvent(duct::platform::EventType::MouseButtonDown, Window(1),
                                              kNavigationButton),
                             OverViewport())
                    .IsOk());
    EXPECT_FALSE(router.ShouldSuppressViewportActions(true));

    ASSERT_TRUE(router
                    .Observe(MouseButtonEvent(duct::platform::EventType::MouseButtonUp, Window(1),
                                              kNavigationButton),
                             OverPanel())
                    .IsOk());
    EXPECT_TRUE(router.ShouldSuppressViewportActions(true));
}

TEST(EditorViewportInputRouter, EndingCapturePreservesOutstandingEngineReleases) {
    EditorViewportInputRouter router;
    ASSERT_TRUE(router
                    .Observe(MouseButtonEvent(duct::platform::EventType::MouseButtonDown, Window(1),
                                              kNavigationButton),
                             OverViewport())
                    .IsOk());
    ASSERT_TRUE(router
                    .Observe(KeyEvent(duct::platform::EventType::KeyDown, Window(1),
                                      duct::platform::KeyCode::W),
                             OverPanel())
                    .IsOk());

    router.EndCapture();
    ASSERT_FALSE(router.IsCaptured());

    auto release = router.Observe(
        KeyEvent(duct::platform::EventType::KeyUp, Window(1), duct::platform::KeyCode::W),
        OverPanel());
    ASSERT_TRUE(release.IsOk()) << release.GetError().Message();
    EXPECT_EQ(release.Unwrap().route, EditorViewportInputRoute::Engine);
}

TEST(EditorViewportInputRouter, FocusLossClearsOutstandingEngineOwnership) {
    EditorViewportInputRouter router;
    ASSERT_TRUE(router
                    .Observe(MouseButtonEvent(duct::platform::EventType::MouseButtonDown, Window(1),
                                              kNavigationButton),
                             OverViewport())
                    .IsOk());
    ASSERT_TRUE(router
                    .Observe(KeyEvent(duct::platform::EventType::KeyDown, Window(1),
                                      duct::platform::KeyCode::W),
                             OverPanel())
                    .IsOk());
    ASSERT_TRUE(router
                    .Observe(MouseButtonEvent(duct::platform::EventType::MouseButtonUp, Window(1),
                                              kNavigationButton),
                             OverPanel())
                    .IsOk());

    duct::platform::Event focusLost;
    focusLost.type = duct::platform::EventType::WindowFocus;
    focusLost.windowId = Window(1);
    focusLost.data.windowFocus.gained = false;
    router.ObserveLifecycleEvent(focusLost);

    auto release = router.Observe(
        KeyEvent(duct::platform::EventType::KeyUp, Window(1), duct::platform::KeyCode::W),
        OverPanel());
    ASSERT_TRUE(release.IsOk()) << release.GetError().Message();
    EXPECT_EQ(release.Unwrap().route, EditorViewportInputRoute::Editor);
}

TEST(EditorViewportInputRouter, PressOutsideTheViewportNeverStartsAGesture) {
    EditorViewportInputRouter router;

    auto press = router.Observe(
        MouseButtonEvent(duct::platform::EventType::MouseButtonDown, Window(1), kNavigationButton),
        OverPanel());
    ASSERT_TRUE(press.IsOk()) << press.GetError().Message();
    EXPECT_EQ(press.Unwrap().route, EditorViewportInputRoute::Editor);
    EXPECT_FALSE(router.IsCaptured());
    EXPECT_EQ(router.DesiredPointerMode(), EditorViewportPointerMode::Absolute);
}

TEST(EditorViewportInputRouter, ViewportGeometryOwnsPointerEventsWithoutAGesture) {
    EditorViewportInputRouter router;

    auto inside = router.Observe(MouseMoveEvent(Window(1), 1.0F, 1.0F), OverViewport());
    ASSERT_TRUE(inside.IsOk());
    EXPECT_EQ(inside.Unwrap().route, EditorViewportInputRoute::Engine);

    auto outside = router.Observe(MouseMoveEvent(Window(1), 1.0F, 1.0F), OverPanel());
    ASSERT_TRUE(outside.IsOk());
    EXPECT_EQ(outside.Unwrap().route, EditorViewportInputRoute::Editor);
}

TEST(EditorViewportInputRouter, LosingFocusEndsTheGestureWithoutAButtonRelease) {
    EditorViewportInputRouter router;
    ASSERT_TRUE(router
                    .Observe(MouseButtonEvent(duct::platform::EventType::MouseButtonDown, Window(1),
                                              kNavigationButton),
                             OverViewport())
                    .IsOk());

    duct::platform::Event otherWindowFocus;
    otherWindowFocus.type = duct::platform::EventType::WindowFocus;
    otherWindowFocus.windowId = Window(2);
    otherWindowFocus.data.windowFocus.gained = false;
    router.ObserveLifecycleEvent(otherWindowFocus);
    EXPECT_TRUE(router.IsCaptured());

    duct::platform::Event focusLost;
    focusLost.type = duct::platform::EventType::WindowFocus;
    focusLost.windowId = Window(1);
    focusLost.data.windowFocus.gained = false;
    router.ObserveLifecycleEvent(focusLost);
    EXPECT_FALSE(router.IsCaptured());
    EXPECT_EQ(router.DesiredPointerMode(), EditorViewportPointerMode::Absolute);
}

TEST(EditorViewportInputRouter, InputFromAnotherWindowIsNotPartOfTheGesture) {
    EditorViewportInputRouter router;
    ASSERT_TRUE(router
                    .Observe(MouseButtonEvent(duct::platform::EventType::MouseButtonDown, Window(1),
                                              kNavigationButton),
                             OverViewport())
                    .IsOk());

    auto foreign = router.Observe(MouseMoveEvent(Window(2), 5.0F, 5.0F), OverPanel());
    ASSERT_TRUE(foreign.IsOk());
    EXPECT_EQ(foreign.Unwrap().route, EditorViewportInputRoute::Editor);
    EXPECT_TRUE(router.IsCaptured());
}

TEST(EditorViewportInputRouter, NonInputEventsAreRejectedRatherThanGivenAnOwner) {
    EditorViewportInputRouter router;

    duct::platform::Event resize;
    resize.type = duct::platform::EventType::WindowResize;
    resize.windowId = Window(1);
    auto rejected = router.Observe(resize, OverViewport());
    ASSERT_TRUE(rejected.IsErr());
    EXPECT_EQ(rejected.GetError().Code(), duct::ErrorCode::InvalidData);
}

// The end-to-end anchor for the original defect: events the router hands to the engine must land
// in platform::Input and light up the real navigate action resolved from the builtin bindings.
TEST(EditorViewportInputRouter, RoutedNavigationPressReachesInputAndActivatesTheNavigateAction) {
    duct::editor_framework::EditorActionRegistry actions;
    duct::editor_framework::EditorBindingRegistry bindings(actions);
    ASSERT_TRUE(
        duct::editor_framework::RegisterBuiltinActionsAndBindings(actions, bindings).IsOk());
    duct::editor_framework::EditorInputSystem inputSystem(actions, bindings);
    auto navIds = duct::editor_framework::ResolveViewportNavIds(actions);
    ASSERT_TRUE(navIds.IsOk()) << navIds.GetError().Message();

    EditorViewportInputRouter router;
    duct::platform::Input input;
    input.BeginFrame();

    const auto press =
        MouseButtonEvent(duct::platform::EventType::MouseButtonDown, Window(1), kNavigationButton);
    auto decision = router.Observe(press, OverViewport());
    ASSERT_TRUE(decision.IsOk()) << decision.GetError().Message();
    ASSERT_EQ(decision.Unwrap().route, EditorViewportInputRoute::Engine);
    input.ApplyEvent(press);
    ASSERT_TRUE(input.IsMouseButtonDown(duct::platform::MouseButton::Right));

    constexpr std::array kContexts{
        duct::editor_framework::EditorInputContext::Viewport,
        duct::editor_framework::EditorInputContext::Global,
    };
    auto resolved = inputSystem.ResolveFrame({
        .input = input,
        .activeContexts = kContexts,
        // The workbench feeds the same ownership state to this gate that the router used above.
        .viewportHovered = router.IsCaptured(),
        .imguiWantsTextInput = false,
    });
    ASSERT_TRUE(resolved.IsOk()) << resolved.GetError().Message();

    const auto states = std::move(resolved).Unwrap();
    ASSERT_FALSE(states.empty());
    bool navigateHeld = false;
    for (const auto& state : states) {
        if (state.action == navIds.Unwrap().navigate) {
            navigateHeld = state.held;
        }
    }
    EXPECT_TRUE(navigateHeld);
}

} // namespace
