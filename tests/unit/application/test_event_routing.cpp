#include "tests/shared/application/render_path_test_support.h"
// tests/unit/application/test_event_routing.cpp
//
// Unit tests for the game loop event routing contract introduced in E0:
//
//   - IRenderPath::HandleEvent is called BEFORE Input::ApplyEvent
//   - A render path that returns Consumed prevents the event from entering Input
//   - Quit/WindowClose bypass HandleEvent but must ask the render path's close
//     callback before the app requests quit
//   - WindowFramebufferResize remains a system event but never asks the close callback
//   - Esc key still triggers quit when not consumed by the render path
//   - HandleEvent errors are treated as PassThrough (no silent event drop)
//   - Default IRenderPath::HandleEvent returns PassThrough
//
// Tests call RouteEventDecision() — the real production routing function
// extracted from game_loop.cpp — so any change to the real decision logic
// will cause these tests to fail.

#include "engine/application/engine_context.h"
#include "engine/application/event_routing.h"
#include "engine/application/render_path.h"
#include "engine/core/error/error_code.h"
#include "engine/core/error/result.h"
#include "engine/platform/event.h"
#include "engine/platform/input.h"

#include <cstdint>
#include <gtest/gtest.h>
#include <optional>
#include <vector>

using namespace duct;
using namespace duct::app;
using namespace duct::platform;

namespace {

// ─────────────────────────────────────────────────────────────────────────────
// Test double — controllable render path
// ─────────────────────────────────────────────────────────────────────────────

class ControlledRenderPath final : public duct::tests::StubRenderPath {
  public:
    // Configurable behaviour for HandleEvent.
    enum class Behaviour { ReturnPassThrough, ReturnConsumed, ReturnError };
    enum class CloseBehaviour { Proceed, Defer, ReturnError };

    explicit ControlledRenderPath(Behaviour b = Behaviour::ReturnPassThrough) : behaviour_(b) {}

    auto Name() const noexcept -> std::string_view override { return "controlled"; }

    auto HandleEvent(EngineContext&, const Event& /*event*/) -> Result<EventDisposition> override {
        ++handleEventCallCount;
        switch (behaviour_) {
        case Behaviour::ReturnConsumed:
            return Result<EventDisposition>::Ok(EventDisposition::Consumed);
        case Behaviour::ReturnError:
            return Result<EventDisposition>::Err(ErrorCode::BackendFailure,
                                                 "simulated HandleEvent failure",
                                                 duct::ErrorSubsystem::Application);
        default:
            return Result<EventDisposition>::Ok(EventDisposition::PassThrough);
        }
    }

    auto OnCloseRequested(EngineContext&, CloseRequestOrigin origin)
        -> Result<CloseDecision> override {
        ++closeRequestCallCount;
        lastCloseOrigin = origin;
        switch (closeBehaviour) {
        case CloseBehaviour::Defer:
            return Result<CloseDecision>::Ok(CloseDecision::Defer);
        case CloseBehaviour::ReturnError:
            return Result<CloseDecision>::Err(ErrorCode::BackendFailure,
                                              "simulated close request failure",
                                              duct::ErrorSubsystem::Application);
        case CloseBehaviour::Proceed:
            return Result<CloseDecision>::Ok(CloseDecision::Proceed);
        }
        return Result<CloseDecision>::Ok(CloseDecision::Proceed);
    }

    int handleEventCallCount = 0;
    int closeRequestCallCount = 0;
    CloseBehaviour closeBehaviour = CloseBehaviour::Proceed;
    std::optional<CloseRequestOrigin> lastCloseOrigin;

  private:
    Behaviour behaviour_;
};

class ControlledSupplementalRenderPath final : public duct::tests::StubRenderPath,
                                               public ISupplementalPresentationPath {
  public:
    auto Name() const noexcept -> std::string_view override { return "supplemental"; }

    auto HandleEvent(EngineContext&, const Event&) -> Result<EventDisposition> override {
        ++handleEventCallCount;
        if (failHandleEvent) {
            return Result<EventDisposition>::Err(ErrorCode::BackendFailure,
                                                 "supplemental event failure",
                                                 ErrorSubsystem::Application);
        }
        return Result<EventDisposition>::Ok(disposition);
    }

    bool OwnsSupplementalWindow(WindowId window) const noexcept override {
        return window == supplementalWindow;
    }

    auto CollectPresentationTargets(EngineContext&)
        -> Result<std::vector<duct::rhi::PresentationTargetHandle>> override {
        return Result<std::vector<duct::rhi::PresentationTargetHandle>>::Ok({});
    }

    auto OnSupplementalFrameOutcome(EngineContext&, const SupplementalFrameOutcome&)
        -> Result<void> override {
        return Result<void>::Ok();
    }

    auto ServiceSupplementalRetirements(EngineContext&) -> Result<void> override {
        return Result<void>::Ok();
    }

    WindowId supplementalWindow{2, 1};
    EventDisposition disposition = EventDisposition::PassThrough;
    bool failHandleEvent = false;
    int handleEventCallCount = 0;
};

// Helper: make a KeyDown event with the given KeyCode.
static Event MakeKeyDown(KeyCode kc) {
    Event e;
    e.type = EventType::KeyDown;
    e.data.key.key = static_cast<std::int32_t>(kc);
    return e;
}

static Event MakeKeyUp(KeyCode kc) {
    Event e;
    e.type = EventType::KeyUp;
    e.data.key.key = static_cast<std::int32_t>(kc);
    return e;
}

static Event MakeQuit() {
    Event e;
    e.type = EventType::Quit;
    return e;
}

static Event MakeWindowClose() {
    Event e;
    e.type = EventType::WindowClose;
    return e;
}

static Event MakeResize(std::uint32_t w, std::uint32_t h) {
    Event e;
    e.type = EventType::WindowFramebufferResize;
    e.data.windowFramebufferResize.width = w;
    e.data.windowFramebufferResize.height = h;
    return e;
}

static Event MakeMouseButtonDown() {
    Event e;
    e.type = EventType::MouseButtonDown;
    return e;
}

static Event MakeTextInput(const char* utf8) {
    Event e;
    e.type = EventType::TextInput;
    std::uint8_t n = 0;
    while (utf8[n] != '\0' && n < sizeof(e.data.textInput.utf8) - 1) {
        e.data.textInput.utf8[n] = utf8[n];
        ++n;
    }
    e.data.textInput.length = n;
    return e;
}

} // namespace

// ─────────────────────────────────────────────────────────────────────────────
// Default HandleEvent contract
// ─────────────────────────────────────────────────────────────────────────────

TEST(EventRouting, DefaultHandleEventReturnsPassThrough) {
    // A concrete render path that does NOT override HandleEvent must still
    // return PassThrough (via the default implementation in render_path.cpp).
    duct::tests::StubRenderPath path;
    EngineContext ctx{};
    Event e = MakeKeyDown(KeyCode::A);
    auto result = path.HandleEvent(ctx, e);
    ASSERT_TRUE(result.IsOk());
    EXPECT_EQ(result.Unwrap(), EventDisposition::PassThrough);
}

// ─────────────────────────────────────────────────────────────────────────────
// PassThrough: event enters Input normally
// ─────────────────────────────────────────────────────────────────────────────

TEST(EventRouting, PassThroughEventEntersInput) {
    ControlledRenderPath path{ControlledRenderPath::Behaviour::ReturnPassThrough};
    EngineContext ctx{};
    Input input;
    input.BeginFrame();

    auto decision = RouteEventDecision(MakeKeyDown(KeyCode::A), &path, ctx);
    EXPECT_TRUE(decision.applyToInput) << "PassThrough event must be routed to Input";
    EXPECT_FALSE(decision.consumed);

    // Drive Input to verify the event actually registers.
    if (decision.applyToInput) {
        input.ApplyEvent(MakeKeyDown(KeyCode::A));
    }
    EXPECT_TRUE(input.WasKeyPressed(KeyCode::A)) << "Key A should appear as pressed in Input";
    EXPECT_EQ(path.handleEventCallCount, 1) << "HandleEvent must be called once";
}

// ─────────────────────────────────────────────────────────────────────────────
// Consumed: event does NOT enter Input
// ─────────────────────────────────────────────────────────────────────────────

TEST(EventRouting, ConsumedInputDoesNotEnterInput) {
    ControlledRenderPath path{ControlledRenderPath::Behaviour::ReturnConsumed};
    EngineContext ctx{};
    Input input;
    input.BeginFrame();

    auto decision = RouteEventDecision(MakeKeyDown(KeyCode::A), &path, ctx);
    EXPECT_TRUE(decision.consumed) << "HandleEvent returned Consumed";
    EXPECT_FALSE(decision.applyToInput) << "Consumed event must NOT enter Input";

    if (decision.applyToInput) {
        input.ApplyEvent(MakeKeyDown(KeyCode::A));
    }
    EXPECT_FALSE(input.WasKeyPressed(KeyCode::A))
        << "Key A must NOT be in Input when consumed by render path";
    EXPECT_EQ(path.handleEventCallCount, 1) << "HandleEvent must still be called once";
}

TEST(EventRouting, ConsumedKeyUpStillAppliesWhenInputHoldsTheKey) {
    Input input;
    input.BeginFrame();
    input.ApplyEvent(MakeKeyDown(KeyCode::W));
    EXPECT_TRUE(input.IsKeyDown(KeyCode::W));

    ControlledRenderPath path{ControlledRenderPath::Behaviour::ReturnConsumed};
    EngineContext ctx{.input = &input};

    auto decision = RouteEventDecision(MakeKeyUp(KeyCode::W), &path, ctx);
    EXPECT_TRUE(decision.consumed);
    EXPECT_TRUE(decision.applyToInput) << "A held key must receive its matching release";
    if (decision.applyToInput) {
        input.ApplyEvent(MakeKeyUp(KeyCode::W));
    }
    EXPECT_FALSE(input.IsKeyDown(KeyCode::W));
}

TEST(EventRouting, ConsumedKeyUpDoesNotApplyWhenInputDoesNotHoldTheKey) {
    Input input;
    input.BeginFrame();
    ControlledRenderPath path{ControlledRenderPath::Behaviour::ReturnConsumed};
    EngineContext ctx{.input = &input};

    auto decision = RouteEventDecision(MakeKeyUp(KeyCode::W), &path, ctx);
    EXPECT_TRUE(decision.consumed);
    EXPECT_FALSE(decision.applyToInput);
}

// ─────────────────────────────────────────────────────────────────────────────
// System close events bypass HandleEvent and use close decisions
// ─────────────────────────────────────────────────────────────────────────────

TEST(EventRouting, QuitDefaultProceedRequestsQuit) {
    ControlledRenderPath path{ControlledRenderPath::Behaviour::ReturnConsumed};
    EngineContext ctx{};

    auto decision = RouteEventDecision(MakeQuit(), &path, ctx);
    EXPECT_TRUE(decision.closeRequested);
    EXPECT_FALSE(decision.closeDeferred);
    EXPECT_FALSE(decision.closeRequestErrored);
    EXPECT_TRUE(decision.requestQuit) << "Proceed must trigger requestQuit";
    EXPECT_EQ(path.handleEventCallCount, 0)
        << "HandleEvent must NOT be called for Quit (system event)";
    EXPECT_EQ(path.closeRequestCallCount, 1);
    EXPECT_FALSE(decision.applyToInput) << "System events must not enter Input";
}

TEST(EventRouting, WindowCloseProceedRequestsQuit) {
    ControlledRenderPath path{ControlledRenderPath::Behaviour::ReturnConsumed};
    EngineContext ctx{};

    auto decision = RouteEventDecision(MakeWindowClose(), &path, ctx);
    EXPECT_TRUE(decision.closeRequested);
    EXPECT_FALSE(decision.closeDeferred);
    EXPECT_FALSE(decision.closeRequestErrored);
    EXPECT_TRUE(decision.requestQuit) << "WindowClose proceed must trigger requestQuit";
    EXPECT_EQ(path.handleEventCallCount, 0)
        << "HandleEvent must NOT be called for WindowClose (system event)";
    EXPECT_EQ(path.closeRequestCallCount, 1);
}

TEST(EventRouting, WindowCloseDeferDoesNotQuit) {
    ControlledRenderPath path;
    path.closeBehaviour = ControlledRenderPath::CloseBehaviour::Defer;
    EngineContext ctx{};

    auto decision = RouteEventDecision(MakeWindowClose(), &path, ctx);
    EXPECT_TRUE(decision.closeRequested);
    EXPECT_TRUE(decision.closeDeferred);
    EXPECT_FALSE(decision.closeRequestErrored);
    EXPECT_FALSE(decision.requestQuit) << "Deferred close must keep the app running";
    EXPECT_EQ(path.handleEventCallCount, 0);
    EXPECT_EQ(path.closeRequestCallCount, 1);
}

TEST(EventRouting, QuitRoutesOperatingSystemShutdownOrigin) {
    ControlledRenderPath path{ControlledRenderPath::Behaviour::ReturnConsumed};
    EngineContext ctx{};

    auto decision = RouteEventDecision(MakeQuit(), &path, ctx);
    EXPECT_TRUE(decision.closeRequested);
    EXPECT_TRUE(decision.requestQuit);
    ASSERT_TRUE(path.lastCloseOrigin.has_value());
    EXPECT_EQ(*path.lastCloseOrigin, CloseRequestOrigin::OperatingSystemShutdown);
    EXPECT_EQ(path.closeRequestCallCount, 1);
}

TEST(EventRouting, WindowCloseRoutesUserWindowCloseOrigin) {
    ControlledRenderPath path{ControlledRenderPath::Behaviour::ReturnConsumed};
    EngineContext ctx{};

    auto decision = RouteEventDecision(MakeWindowClose(), &path, ctx);
    EXPECT_TRUE(decision.closeRequested);
    EXPECT_TRUE(decision.requestQuit);
    ASSERT_TRUE(path.lastCloseOrigin.has_value());
    EXPECT_EQ(*path.lastCloseOrigin, CloseRequestOrigin::UserWindowClose);
    EXPECT_EQ(path.closeRequestCallCount, 1);
}

TEST(EventRouting, QuitDeferKeepsAppRunning) {
    ControlledRenderPath path;
    path.closeBehaviour = ControlledRenderPath::CloseBehaviour::Defer;
    EngineContext ctx{};

    auto decision = RouteEventDecision(MakeQuit(), &path, ctx);
    EXPECT_TRUE(decision.closeRequested);
    EXPECT_TRUE(decision.closeDeferred);
    EXPECT_FALSE(decision.requestQuit);
    ASSERT_TRUE(path.lastCloseOrigin.has_value());
    EXPECT_EQ(*path.lastCloseOrigin, CloseRequestOrigin::OperatingSystemShutdown);
}

TEST(EventRouting, CloseRequestErrorFallsBackToQuit) {
    ControlledRenderPath path;
    path.closeBehaviour = ControlledRenderPath::CloseBehaviour::ReturnError;
    EngineContext ctx{};

    auto decision = RouteEventDecision(MakeWindowClose(), &path, ctx);
    EXPECT_TRUE(decision.closeRequested);
    EXPECT_FALSE(decision.closeDeferred);
    EXPECT_TRUE(decision.closeRequestErrored);
    EXPECT_TRUE(decision.requestQuit)
        << "Close callback errors must fail open so the window can close";
    EXPECT_EQ(path.handleEventCallCount, 0);
    EXPECT_EQ(path.closeRequestCallCount, 1);
}

TEST(EventRouting, FramebufferResizeIsSystemEventNotConsumed) {
    ControlledRenderPath path{ControlledRenderPath::Behaviour::ReturnConsumed};
    EngineContext ctx{};

    // Resize does not set requestQuit but HandleEvent must NOT be called.
    auto decision = RouteEventDecision(MakeResize(800, 600), &path, ctx);
    EXPECT_FALSE(decision.requestQuit) << "resize must not trigger quit";
    EXPECT_FALSE(decision.closeRequested) << "resize must not ask the close callback";
    EXPECT_EQ(path.handleEventCallCount, 0)
        << "HandleEvent must NOT be called for WindowFramebufferResize (system event)";
    EXPECT_EQ(path.closeRequestCallCount, 0);
    EXPECT_FALSE(decision.applyToInput) << "resize system events must not enter Input";
}

TEST(EventRouting, InteractiveResizeNotifiesRenderPathButCannotBeConsumed) {
    ControlledRenderPath path{ControlledRenderPath::Behaviour::ReturnConsumed};
    EngineContext ctx{};
    Event event{};
    event.type = EventType::WindowInteractiveResizeBegin;

    auto decision = RouteEventDecision(event, &path, ctx);
    EXPECT_EQ(path.handleEventCallCount, 1);
    EXPECT_FALSE(decision.consumed);
    EXPECT_FALSE(decision.applyToInput);
}

// ─────────────────────────────────────────────────────────────────────────────
// Escape key: unchanged behaviour when not consumed
// ─────────────────────────────────────────────────────────────────────────────

TEST(EventRouting, EscapeKeyTriggersQuitWhenNotConsumed) {
    ControlledRenderPath path{ControlledRenderPath::Behaviour::ReturnPassThrough};
    EngineContext ctx{};

    auto decision = RouteEventDecision(MakeKeyDown(KeyCode::Escape), &path, ctx);
    EXPECT_TRUE(decision.requestQuit) << "Esc must trigger quit when not consumed";
    EXPECT_TRUE(decision.applyToInput) << "Esc must be routed to Input when not consumed";
}

TEST(EventRouting, EscapeKeyDoesNotTriggerQuitWhenConsumed) {
    ControlledRenderPath path{ControlledRenderPath::Behaviour::ReturnConsumed};
    EngineContext ctx{};

    auto decision = RouteEventDecision(MakeKeyDown(KeyCode::Escape), &path, ctx);
    EXPECT_FALSE(decision.requestQuit) << "Esc must NOT trigger quit when consumed by render path";
    EXPECT_FALSE(decision.applyToInput) << "Esc must NOT be routed to Input when consumed";
}

// ─────────────────────────────────────────────────────────────────────────────
// HandleEvent error: treated as PassThrough (no silent drop)
// ─────────────────────────────────────────────────────────────────────────────

TEST(EventRouting, HandleEventErrorTreatedAsPassThrough) {
    ControlledRenderPath path{ControlledRenderPath::Behaviour::ReturnError};
    EngineContext ctx{};
    Input input;
    input.BeginFrame();

    // When HandleEvent returns Err, the event must NOT be silently dropped.
    // It should fall through to Input as if PassThrough.
    auto decision = RouteEventDecision(MakeKeyDown(KeyCode::B), &path, ctx);
    EXPECT_TRUE(decision.applyToInput)
        << "When HandleEvent errors, event must still be routed to Input (no silent drop)";
    EXPECT_TRUE(decision.handleEventErrored) << "handleEventErrored must be set";
    EXPECT_NE(decision.handleEventError.find("simulated HandleEvent failure"), std::string::npos)
        << "HandleEvent diagnostics must survive fail-open routing";
    EXPECT_FALSE(decision.consumed) << "error must not set consumed";

    if (decision.applyToInput) {
        input.ApplyEvent(MakeKeyDown(KeyCode::B));
    }
    EXPECT_TRUE(input.WasKeyPressed(KeyCode::B));
    EXPECT_EQ(path.handleEventCallCount, 1) << "HandleEvent was still called";
}

// ─────────────────────────────────────────────────────────────────────────────
// No render path: events pass through unchanged
// ─────────────────────────────────────────────────────────────────────────────

TEST(EventRouting, NullRenderPathEventsPassThrough) {
    EngineContext ctx{};
    Input input;
    input.BeginFrame();

    auto decision = RouteEventDecision(MakeKeyDown(KeyCode::W), nullptr, ctx);
    EXPECT_TRUE(decision.applyToInput) << "Without a render path all events pass through";
    EXPECT_FALSE(decision.consumed);

    if (decision.applyToInput) {
        input.ApplyEvent(MakeKeyDown(KeyCode::W));
    }
    EXPECT_TRUE(input.WasKeyPressed(KeyCode::W));
}

// ─────────────────────────────────────────────────────────────────────────────
// E5 input-routing closure: consumed mouse / text never reach Input
// ─────────────────────────────────────────────────────────────────────────────

TEST(EventRouting, ConsumedMouseEventDoesNotEnterInput) {
    // Mirrors the editor case where ImGui WantCaptureMouse() is true: clicking on
    // a panel must not pass through to the viewport / global input.
    ControlledRenderPath path{ControlledRenderPath::Behaviour::ReturnConsumed};
    EngineContext ctx;

    auto decision = RouteEventDecision(MakeMouseButtonDown(), &path, ctx);
    EXPECT_TRUE(decision.consumed);
    EXPECT_FALSE(decision.applyToInput) << "Consumed mouse event must not enter Input";
    EXPECT_EQ(path.handleEventCallCount, 1);
}

TEST(EventRouting, ConsumedTextInputDoesNotEnterInputOrTriggerShortcut) {
    // Mirrors typing into a focused Inspector field: ImGui WantCaptureKeyboard()
    // is true, so the text event is consumed and never reaches global input, and
    // (being consumed) cannot trigger a global shortcut / default Esc-quit.
    ControlledRenderPath path{ControlledRenderPath::Behaviour::ReturnConsumed};
    EngineContext ctx{};

    auto decision = RouteEventDecision(MakeTextInput("x"), &path, ctx);
    EXPECT_TRUE(decision.consumed);
    EXPECT_FALSE(decision.applyToInput) << "Consumed text input must not enter Input";
    EXPECT_FALSE(decision.requestQuit);
    EXPECT_EQ(path.handleEventCallCount, 1);
}

TEST(EventRouting, PassThroughMouseEventEntersInput) {
    // When ImGui does not capture (pointer outside panels / over the viewport),
    // the v0 editor passes mouse events through to global input.
    ControlledRenderPath path{ControlledRenderPath::Behaviour::ReturnPassThrough};
    EngineContext ctx{};

    auto decision = RouteEventDecision(MakeMouseButtonDown(), &path, ctx);
    EXPECT_FALSE(decision.consumed);
    EXPECT_TRUE(decision.applyToInput) << "Unconsumed mouse event must reach Input";
    EXPECT_EQ(path.handleEventCallCount, 1);
}

TEST(EventRouting, SupplementalInputNeverEntersGlobalInputOrRequestsQuit) {
    ControlledSupplementalRenderPath path;
    EngineContext context{.primaryWindowId = WindowId{1, 1}};
    auto event = MakeKeyDown(KeyCode::Escape);
    event.windowId = path.supplementalWindow;

    auto routed = RouteApplicationEventDecision(event, &path, &path, context);

    ASSERT_TRUE(routed.IsOk());
    EXPECT_TRUE(routed.Unwrap().routedToSupplementalOwner);
    EXPECT_FALSE(routed.Unwrap().applyToInput);
    EXPECT_FALSE(routed.Unwrap().requestQuit);
    EXPECT_EQ(path.handleEventCallCount, 1);
}

TEST(EventRouting, SupplementalCloseStaysOutOfPrimaryCloseWorkflow) {
    ControlledSupplementalRenderPath path;
    EngineContext context{.primaryWindowId = WindowId{1, 1}};
    auto event = MakeWindowClose();
    event.windowId = path.supplementalWindow;

    auto routed = RouteApplicationEventDecision(event, &path, &path, context);

    ASSERT_TRUE(routed.IsOk());
    EXPECT_TRUE(routed.Unwrap().routedToSupplementalOwner);
    EXPECT_FALSE(routed.Unwrap().closeRequested);
    EXPECT_FALSE(routed.Unwrap().requestQuit);
    EXPECT_EQ(path.handleEventCallCount, 1);
}

TEST(EventRouting, SupplementalHandlerFailureFailsClosed) {
    ControlledSupplementalRenderPath path;
    path.failHandleEvent = true;
    EngineContext context{.primaryWindowId = WindowId{1, 1}};
    auto event = MakeMouseButtonDown();
    event.windowId = path.supplementalWindow;

    auto routed = RouteApplicationEventDecision(event, &path, &path, context);

    ASSERT_TRUE(routed.IsErr());
    EXPECT_EQ(routed.GetError().Code(), ErrorCode::BackendFailure);
}

TEST(EventRouting, LiveUnownedWindowEventFailsClosed) {
    ControlledSupplementalRenderPath path;
    EngineContext context{.primaryWindowId = WindowId{1, 1}};
    auto event = MakeTextInput("x");
    event.windowId = WindowId{9, 3};

    auto routed = RouteApplicationEventDecision(event, &path, &path, context);

    ASSERT_TRUE(routed.IsErr());
    EXPECT_EQ(routed.GetError().Code(), ErrorCode::InvalidState);
    EXPECT_EQ(path.handleEventCallCount, 0);
}

TEST(EventRouting, PrimaryFocusLossRequestsGlobalInputReset) {
    ControlledSupplementalRenderPath path;
    EngineContext context{.primaryWindowId = WindowId{1, 1}};
    Event event{};
    event.type = EventType::WindowFocus;
    event.windowId = context.primaryWindowId;
    event.data.windowFocus.gained = false;

    auto routed = RouteApplicationEventDecision(event, &path, &path, context);

    ASSERT_TRUE(routed.IsOk());
    EXPECT_TRUE(routed.Unwrap().releasePrimaryInputForFocusLoss);
    EXPECT_FALSE(routed.Unwrap().routedToSupplementalOwner);
}

TEST(EventRouting, InputOnlyEscapeReachesGameplayWithoutRequestingQuit) {
    ControlledSupplementalRenderPath path;
    path.disposition = EventDisposition::InputOnly;
    Input input;
    EngineContext context{.primaryWindowId = WindowId{1, 1}, .input = &input};
    auto event = MakeKeyDown(KeyCode::Escape);
    event.windowId = context.primaryWindowId;
    const auto routed = RouteApplicationEventDecision(event, &path, &path, context);
    ASSERT_TRUE(routed.IsOk());
    EXPECT_FALSE(routed.Unwrap().requestQuit);
    ASSERT_TRUE(routed.Unwrap().applyToInput);
    input.ApplyEvent(event);
    EXPECT_TRUE(input.IsKeyDown(KeyCode::Escape));
    EXPECT_TRUE(input.WasKeyPressed(KeyCode::Escape));
}

TEST(EventRouting, InputOnlySupplementalAdmissionIncludesOnlyKeysAndMouse) {
    ControlledSupplementalRenderPath path;
    path.disposition = EventDisposition::InputOnly;
    Input input;
    EngineContext context{.primaryWindowId = WindowId{1, 1}, .input = &input};
    auto key = MakeKeyDown(KeyCode::W);
    key.windowId = path.supplementalWindow;
    auto routed = RouteApplicationEventDecision(key, &path, &path, context);
    ASSERT_TRUE(routed.IsOk());
    ASSERT_TRUE(routed.Unwrap().applyToInput);
    input.ApplyEvent(key);
    EXPECT_TRUE(input.IsKeyDown(KeyCode::W));
    for (const auto type :
         {EventType::KeyUp, EventType::MouseButtonDown, EventType::MouseButtonUp,
          EventType::MouseMove, EventType::MouseWheel, EventType::WindowFocus,
          EventType::WindowClose, EventType::WindowFramebufferResize, EventType::TextInput}) {
        SCOPED_TRACE(static_cast<int>(type));
        Event event{};
        event.type = type;
        event.windowId = path.supplementalWindow;
        routed = RouteApplicationEventDecision(event, &path, &path, context);
        ASSERT_TRUE(routed.IsOk());
        const bool lifecycleOrText =
            type == EventType::WindowFocus || type == EventType::WindowClose ||
            type == EventType::WindowFramebufferResize || type == EventType::TextInput;
        EXPECT_EQ(routed.Unwrap().applyToInput, !lifecycleOrText);
        EXPECT_FALSE(routed.Unwrap().requestQuit);
        EXPECT_FALSE(routed.Unwrap().releasePrimaryInputForFocusLoss);
    }
    key.windowId = WindowId{9, 3};
    routed = RouteApplicationEventDecision(key, &path, &path, context);
    ASSERT_TRUE(routed.IsErr());
    EXPECT_EQ(routed.GetError().Code(), ErrorCode::InvalidState);
}

TEST(EventRouting, InputOnlyCannotConsumePrimaryCloseOrQuit) {
    ControlledSupplementalRenderPath path;
    path.disposition = EventDisposition::InputOnly;
    EngineContext context{.primaryWindowId = WindowId{1, 1}};
    for (const auto type : {EventType::Quit, EventType::WindowClose}) {
        Event event{};
        event.type = type;
        event.windowId = context.primaryWindowId;
        const auto routed = RouteApplicationEventDecision(event, &path, &path, context);
        ASSERT_TRUE(routed.IsOk());
        EXPECT_TRUE(routed.Unwrap().requestQuit);
        EXPECT_FALSE(routed.Unwrap().applyToInput);
        EXPECT_FALSE(routed.Unwrap().consumed);
    }
}
