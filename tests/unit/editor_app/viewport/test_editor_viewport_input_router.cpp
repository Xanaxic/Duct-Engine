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
#include <utility>

#include <gtest/gtest.h>

namespace {

using duct::editor::SceneViewportEventTarget;
using duct::editor::ViewportInputDecision;
using duct::editor::ViewportInputFacts;
using duct::editor::ViewportInputRoute;
using duct::editor::ViewportInputRouter;
using duct::editor::ViewportPointerMode;

constexpr auto Window(std::uint32_t index) -> duct::platform::WindowId {
    return {.index = index, .generation = 1};
}

constexpr auto kNavigationButton =
    static_cast<std::uint8_t>(duct::editor_framework::kViewportNavigationButton);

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

auto OverViewport() -> ViewportInputFacts {
    return {.target = SceneViewportEventTarget::Pointer};
}

auto OverPanel() -> ViewportInputFacts {
    return {.target = SceneViewportEventTarget::None};
}

class ViewportContextClickTest : public ::testing::Test {
  protected:
    ViewportInputRouter router;
    void Press(const ViewportInputFacts& facts = OverViewport()) {
        auto event = MouseButtonEvent(duct::platform::EventType::MouseButtonDown, Window(1),
                                      kNavigationButton);
        event.data.mouseButton.position = {.local = {73.0F, 91.0F}, .hasLocal = true};
        ASSERT_TRUE(router.Observe(event, facts).IsOk());
    }
    auto Release() -> ViewportInputDecision {
        return router
            .Observe(MouseButtonEvent(duct::platform::EventType::MouseButtonUp, Window(1),
                                      kNavigationButton),
                     OverViewport())
            .Unwrap();
    }
};

TEST(EditorViewportInputRouter, GameCaptureKeepsOwnershipAfterTheNavigationButtonIsReleased) {
    ViewportInputRouter router;
    router.CaptureGameInput(Window(1), 0);
    auto pressed = router.Observe(
        MouseButtonEvent(duct::platform::EventType::MouseButtonDown, Window(1), kNavigationButton),
        OverViewport());
    ASSERT_TRUE(pressed.IsOk());
    EXPECT_EQ(pressed.Unwrap().route, ViewportInputRoute::Game);
    const auto released = router.Observe(
        MouseButtonEvent(duct::platform::EventType::MouseButtonUp, Window(1), kNavigationButton),
        OverViewport());
    ASSERT_TRUE(released.IsOk());
    EXPECT_EQ(released.Unwrap().route, ViewportInputRoute::Game);
    EXPECT_TRUE(router.IsGameCaptured());
    EXPECT_EQ(released.Unwrap().desiredPointerMode, ViewportPointerMode::Relative);
    EXPECT_FALSE(released.Unwrap().contextMenuAt.has_value());
    const auto key = router.Observe(
        KeyEvent(duct::platform::EventType::KeyDown, Window(1), duct::platform::KeyCode::W),
        OverPanel());
    ASSERT_TRUE(key.IsOk());
    EXPECT_EQ(key.Unwrap().route, ViewportInputRoute::Game);
}

TEST_F(ViewportContextClickTest, StationaryReleaseRequestsThePressPositionOnce) {
    Press();
    const auto released = Release();
    EXPECT_EQ(released.desiredPointerMode, ViewportPointerMode::Absolute);
    EXPECT_FALSE(released.captured);
    ASSERT_TRUE(released.contextMenuAt.has_value());
    EXPECT_FLOAT_EQ(released.contextMenuAt->x, 73.0F);
    EXPECT_FLOAT_EQ(released.contextMenuAt->y, 91.0F);
    EXPECT_FALSE(Release().contextMenuAt.has_value());
}

class ViewportContextTravelTest : public ViewportContextClickTest,
                                  public ::testing::WithParamInterface<std::pair<float, bool>> {};

TEST_P(ViewportContextTravelTest, AccumulatedMotionSeparatesClickFromNavigation) {
    Press();
    const auto first = router.Observe(MouseMoveEvent(Window(1), 2.0F, 0.0F), OverViewport());
    ASSERT_TRUE(first.IsOk());
    EXPECT_EQ(first.Unwrap().route, ViewportInputRoute::Editor);
    EXPECT_EQ(first.Unwrap().desiredPointerMode, ViewportPointerMode::Absolute);
    EXPECT_TRUE(first.Unwrap().captured);
    const auto second =
        router.Observe(MouseMoveEvent(Window(1), GetParam().first - 2.0F, 0.0F), OverViewport());
    ASSERT_TRUE(second.IsOk());
    EXPECT_EQ(second.Unwrap().route,
              GetParam().second ? ViewportInputRoute::Editor : ViewportInputRoute::Engine);
    EXPECT_EQ(second.Unwrap().desiredPointerMode,
              GetParam().second ? ViewportPointerMode::Absolute : ViewportPointerMode::Relative);
    EXPECT_TRUE(second.Unwrap().captured);
    EXPECT_EQ(Release().contextMenuAt.has_value(), GetParam().second);
}

TEST_F(ViewportContextClickTest, MotionAfterCrossingDeadZoneStaysWithEngine) {
    Press();
    EXPECT_EQ(router.Observe(MouseMoveEvent(Window(1), 7.0F, 0.0F), OverViewport()).Unwrap().route,
              ViewportInputRoute::Engine);
    EXPECT_EQ(router.Observe(MouseMoveEvent(Window(1), -7.0F, 0.0F), OverViewport()).Unwrap().route,
              ViewportInputRoute::Engine);
    EXPECT_EQ(router.Observe(MouseMoveEvent(Window(1), 1.0F, 0.0F), OverViewport()).Unwrap().route,
              ViewportInputRoute::Engine);
    EXPECT_FALSE(Release().contextMenuAt.has_value());
}

TEST_F(ViewportContextClickTest, WheelStartsNavigationAndSuppressesContextRequest) {
    Press();
    duct::platform::Event wheel;
    wheel.windowId = Window(1);
    wheel.type = duct::platform::EventType::MouseWheel;
    wheel.data.mouseWheel.dy = 1.0F;
    const auto decision = router.Observe(wheel, OverViewport()).Unwrap();
    EXPECT_EQ(decision.route, ViewportInputRoute::Engine);
    EXPECT_EQ(decision.desiredPointerMode, ViewportPointerMode::Relative);
    EXPECT_TRUE(decision.captured);
    EXPECT_FALSE(Release().contextMenuAt.has_value());
}

INSTANTIATE_TEST_SUITE_P(LogicalPixels, ViewportContextTravelTest,
                         ::testing::Values(std::pair{5.0F, true}, std::pair{7.0F, false}));

TEST_F(ViewportContextClickTest, NavigationKeySuppressesContextRequest) {
    Press();
    const auto decision = router.Observe(
        KeyEvent(duct::platform::EventType::KeyDown, Window(1), duct::platform::KeyCode::W),
        OverViewport());
    ASSERT_TRUE(decision.IsOk());
    EXPECT_EQ(decision.Unwrap().desiredPointerMode, ViewportPointerMode::Relative);
    EXPECT_TRUE(decision.Unwrap().captured);
    EXPECT_FALSE(Release().contextMenuAt.has_value());
}

TEST_F(ViewportContextClickTest, PanelPressNeverRequestsViewportContext) {
    Press(OverPanel());
    EXPECT_FALSE(Release().contextMenuAt.has_value());
}

class ViewportContextCancellationTest : public ViewportContextClickTest,
                                        public ::testing::WithParamInterface<int> {};

TEST_P(ViewportContextCancellationTest, CancellationDiscardsTheContextClick) {
    Press();
    if (GetParam() == 0)
        router.EndCapture();
    else if (GetParam() == 1)
        router.Reset();
    else {
        duct::platform::Event event;
        event.type = duct::platform::EventType::WindowFocus;
        event.windowId = Window(1);
        event.data.windowFocus.gained = false;
        router.ObserveLifecycleEvent(event);
    }
    EXPECT_FALSE(Release().contextMenuAt.has_value());
}

INSTANTIATE_TEST_SUITE_P(CaptureInvalidation, ViewportContextCancellationTest,
                         ::testing::Values(0, 1, 2));

TEST(EditorViewportInputRouter, EditorKeyRepeatAndReleaseKeepTheirOwnerDuringNavigation) {
    ViewportInputRouter router;
    const auto press =
        KeyEvent(duct::platform::EventType::KeyDown, Window(1), duct::platform::KeyCode::W);
    ASSERT_EQ(router.Observe(press, OverPanel()).Unwrap().route, ViewportInputRoute::Editor);
    ASSERT_TRUE(router
                    .Observe(MouseButtonEvent(duct::platform::EventType::MouseButtonDown, Window(1),
                                              kNavigationButton),
                             OverViewport())
                    .IsOk());
    auto repeat = press;
    repeat.data.key.repeat = true;
    EXPECT_EQ(router.Observe(repeat, OverViewport()).Unwrap().route, ViewportInputRoute::Editor);
    EXPECT_EQ(router
                  .Observe(KeyEvent(duct::platform::EventType::KeyUp, Window(1),
                                    duct::platform::KeyCode::W),
                           OverViewport())
                  .Unwrap()
                  .route,
              ViewportInputRoute::Editor);
}

TEST(EditorViewportInputRouter, NavigationPressOverTheImageStartsCapture) {
    ViewportInputRouter router;

    auto press = router.Observe(
        MouseButtonEvent(duct::platform::EventType::MouseButtonDown, Window(1), kNavigationButton),
        OverViewport());
    ASSERT_TRUE(press.IsOk()) << press.GetError().Message();
    EXPECT_EQ(press.Unwrap().route, ViewportInputRoute::Engine);
    EXPECT_TRUE(press.Unwrap().captured);
    EXPECT_EQ(press.Unwrap().desiredPointerMode, ViewportPointerMode::Absolute);
    EXPECT_EQ(router.CaptureWindow(), Window(1));
}

TEST(EditorViewportInputRouter, GestureSurvivesThePointerLeavingTheViewportRect) {
    ViewportInputRouter router;
    ASSERT_TRUE(router
                    .Observe(MouseButtonEvent(duct::platform::EventType::MouseButtonDown, Window(1),
                                              kNavigationButton),
                             OverViewport())
                    .IsOk());

    // The pointer is now over a different pane with keyboard ownership. The active gesture still
    // owns the input.
    auto motion = router.Observe(MouseMoveEvent(Window(1), 40.0F, -12.0F), OverPanel());
    ASSERT_TRUE(motion.IsOk()) << motion.GetError().Message();
    EXPECT_EQ(motion.Unwrap().route, ViewportInputRoute::Engine);

    auto key = router.Observe(
        KeyEvent(duct::platform::EventType::KeyDown, Window(1), duct::platform::KeyCode::W),
        OverPanel());
    ASSERT_TRUE(key.IsOk()) << key.GetError().Message();
    EXPECT_EQ(key.Unwrap().route, ViewportInputRoute::Engine);
    EXPECT_EQ(router.DesiredPointerMode(), ViewportPointerMode::Relative);
}

TEST(EditorViewportInputRouter, OnlyTheNavigationButtonReleaseEndsTheGesture) {
    ViewportInputRouter router;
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
    EXPECT_EQ(release.Unwrap().route, ViewportInputRoute::Engine);
    EXPECT_FALSE(release.Unwrap().captured);
    EXPECT_EQ(release.Unwrap().desiredPointerMode, ViewportPointerMode::Absolute);
    EXPECT_FALSE(router.IsCaptured());
}

TEST(EditorViewportInputRouter, KeyReleaseKeepsTheOwnerThatReceivedItsPress) {
    ViewportInputRouter router;
    duct::platform::Input input;
    input.BeginFrame();

    const auto navigateDown =
        MouseButtonEvent(duct::platform::EventType::MouseButtonDown, Window(1), kNavigationButton);
    auto navigatePress = router.Observe(navigateDown, OverViewport());
    ASSERT_TRUE(navigatePress.IsOk()) << navigatePress.GetError().Message();
    ASSERT_EQ(navigatePress.Unwrap().route, ViewportInputRoute::Engine);
    input.ApplyEvent(navigateDown);

    const auto keyDown =
        KeyEvent(duct::platform::EventType::KeyDown, Window(1), duct::platform::KeyCode::W);
    auto keyPress = router.Observe(keyDown, OverPanel());
    ASSERT_TRUE(keyPress.IsOk()) << keyPress.GetError().Message();
    ASSERT_EQ(keyPress.Unwrap().route, ViewportInputRoute::Engine);
    input.ApplyEvent(keyDown);
    ASSERT_TRUE(input.IsKeyDown(duct::platform::KeyCode::W));

    const auto navigateUp =
        MouseButtonEvent(duct::platform::EventType::MouseButtonUp, Window(1), kNavigationButton);
    auto navigateRelease = router.Observe(navigateUp, OverPanel());
    ASSERT_TRUE(navigateRelease.IsOk()) << navigateRelease.GetError().Message();
    ASSERT_EQ(navigateRelease.Unwrap().route, ViewportInputRoute::Engine);
    input.ApplyEvent(navigateUp);
    ASSERT_FALSE(router.IsCaptured());

    const auto keyUp =
        KeyEvent(duct::platform::EventType::KeyUp, Window(1), duct::platform::KeyCode::W);
    auto keyRelease = router.Observe(keyUp, OverPanel());
    ASSERT_TRUE(keyRelease.IsOk()) << keyRelease.GetError().Message();
    ASSERT_EQ(keyRelease.Unwrap().route, ViewportInputRoute::Engine);
    input.ApplyEvent(keyUp);
    EXPECT_FALSE(input.IsKeyDown(duct::platform::KeyCode::W));
    EXPECT_TRUE(input.WasKeyReleased(duct::platform::KeyCode::W));
}

TEST(EditorViewportInputRouter, MouseReleaseKeepsTheOwnerThatReceivedItsPress) {
    ViewportInputRouter router;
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
    ASSERT_EQ(leftPress.Unwrap().route, ViewportInputRoute::Engine);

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
    EXPECT_EQ(leftRelease.Unwrap().route, ViewportInputRoute::Engine);
}

TEST(EditorViewportInputRouter, NavigationOverridesAStaleUiKeyboardClaim) {
    ViewportInputRouter router;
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
    ViewportInputRouter router;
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
    EXPECT_EQ(release.Unwrap().route, ViewportInputRoute::Engine);
}

TEST(EditorViewportInputRouter, FocusLossClearsOutstandingEngineOwnership) {
    ViewportInputRouter router;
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
    EXPECT_EQ(release.Unwrap().route, ViewportInputRoute::Editor);
}

TEST(EditorViewportInputRouter, MinimizingTheCapturedWindowEndsTheGestureWithoutAFocusEvent) {
    ViewportInputRouter router;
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

    // Minimizing an unrelated window must not disturb the gesture.
    duct::platform::Event otherMinimized;
    otherMinimized.type = duct::platform::EventType::WindowMinimized;
    otherMinimized.windowId = Window(2);
    router.ObserveLifecycleEvent(otherMinimized);
    EXPECT_TRUE(router.IsCaptured());

    duct::platform::Event minimized;
    minimized.type = duct::platform::EventType::WindowMinimized;
    minimized.windowId = Window(1);
    router.ObserveLifecycleEvent(minimized);

    EXPECT_FALSE(router.IsCaptured());
    EXPECT_EQ(router.DesiredPointerMode(), ViewportPointerMode::Absolute);

    auto release = router.Observe(
        KeyEvent(duct::platform::EventType::KeyUp, Window(1), duct::platform::KeyCode::W),
        OverPanel());
    ASSERT_TRUE(release.IsOk()) << release.GetError().Message();
    EXPECT_EQ(release.Unwrap().route, ViewportInputRoute::Editor);
}

TEST(EditorViewportInputRouter, PressOutsideTheViewportNeverStartsAGesture) {
    ViewportInputRouter router;

    auto press = router.Observe(
        MouseButtonEvent(duct::platform::EventType::MouseButtonDown, Window(1), kNavigationButton),
        OverPanel());
    ASSERT_TRUE(press.IsOk()) << press.GetError().Message();
    EXPECT_EQ(press.Unwrap().route, ViewportInputRoute::Editor);
    EXPECT_FALSE(router.IsCaptured());
    EXPECT_EQ(router.DesiredPointerMode(), ViewportPointerMode::Absolute);
}

TEST(EditorViewportInputRouter, ViewportGeometryOwnsPointerEventsWithoutAGesture) {
    ViewportInputRouter router;

    auto inside = router.Observe(MouseMoveEvent(Window(1), 1.0F, 1.0F), OverViewport());
    ASSERT_TRUE(inside.IsOk());
    EXPECT_EQ(inside.Unwrap().route, ViewportInputRoute::Engine);

    auto outside = router.Observe(MouseMoveEvent(Window(1), 1.0F, 1.0F), OverPanel());
    ASSERT_TRUE(outside.IsOk());
    EXPECT_EQ(outside.Unwrap().route, ViewportInputRoute::Editor);
}

TEST(EditorViewportInputRouter, LosingFocusEndsTheGestureWithoutAButtonRelease) {
    ViewportInputRouter router;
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
    EXPECT_EQ(router.DesiredPointerMode(), ViewportPointerMode::Absolute);
}

TEST(EditorViewportInputRouter, InputFromAnotherWindowIsNotPartOfTheGesture) {
    ViewportInputRouter router;
    ASSERT_TRUE(router
                    .Observe(MouseButtonEvent(duct::platform::EventType::MouseButtonDown, Window(1),
                                              kNavigationButton),
                             OverViewport())
                    .IsOk());

    auto foreign = router.Observe(MouseMoveEvent(Window(2), 5.0F, 5.0F), OverPanel());
    ASSERT_TRUE(foreign.IsOk());
    EXPECT_EQ(foreign.Unwrap().route, ViewportInputRoute::Editor);
    EXPECT_TRUE(router.IsCaptured());
}

TEST(EditorViewportInputRouter, NonInputEventsAreRejectedRatherThanGivenAnOwner) {
    ViewportInputRouter router;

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
    duct::editor_framework::ActionRegistry actions;
    duct::editor_framework::BindingRegistry bindings(actions);
    ASSERT_TRUE(
        duct::editor_framework::RegisterBuiltinActionsAndBindings(actions, bindings).IsOk());
    duct::editor_framework::InputSystem inputSystem(actions, bindings);
    auto navIds = duct::editor_framework::ResolveViewportNavIds(actions);
    ASSERT_TRUE(navIds.IsOk()) << navIds.GetError().Message();

    ViewportInputRouter router;
    duct::platform::Input input;
    input.BeginFrame();

    const auto press =
        MouseButtonEvent(duct::platform::EventType::MouseButtonDown, Window(1), kNavigationButton);
    auto decision = router.Observe(press, OverViewport());
    ASSERT_TRUE(decision.IsOk()) << decision.GetError().Message();
    ASSERT_EQ(decision.Unwrap().route, ViewportInputRoute::Engine);
    input.ApplyEvent(press);
    ASSERT_TRUE(input.IsMouseButtonDown(duct::platform::MouseButton::Right));

    constexpr std::array kContexts{
        duct::editor_framework::InputContext::Viewport,
        duct::editor_framework::InputContext::Global,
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
