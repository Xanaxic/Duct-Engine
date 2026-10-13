// Viewport fly-camera integration tests.
//
// Exercises the FULL pipeline Workbench composes each frame:
//   RegisterBuiltinActionsAndBindings  (real builtin actions + default chords)
//     -> ResolveViewportNavIds         (pre-resolved action ids)
//     -> InputSystem::ResolveFrame (Viewport/Panel/Global context stack)
//     -> ViewportNavigationTool::Tick  (drives ViewportCameraState + tuning)
//
// This is the consumer path the primitives feed; before this wiring the tool /
// input system / builtins were referenced only by their own unit tests.

#include "engine/ui/editor_framework/editor_action_registry.h"
#include "engine/ui/editor_framework/editor_binding_registry.h"
#include "engine/ui/editor_framework/editor_builtin_actions.h"
#include "engine/ui/editor_framework/editor_input_system.h"
#include "engine/ui/editor_framework/editor_viewport_camera_tuning.h"
#include "engine/ui/editor_framework/viewport_navigation_tool.h"

#include "engine/platform/event.h"
#include "engine/platform/input.h"

#include <array>
#include <cstdint>
#include <gtest/gtest.h>

namespace {

using namespace duct;
using namespace duct::editor_framework;

// Mirrors the captured-navigation activation set used by product input resolve.
constexpr std::array<InputContext, 2> kContexts{
    InputContext::Viewport,
    InputContext::Global,
};

// A small harness that owns the same objects Workbench owns and runs one frame
// of the navigation pipeline against a supplied platform::Input snapshot.
struct NavHarness {
    ActionRegistry actions;
    BindingRegistry bindings;
    InputSystem inputSystem;
    duct::editor_framework::ViewportNavIds navIds;
    duct::editor_framework::ViewportNavigationTool tool;

    NavHarness() : bindings(actions), inputSystem(actions, bindings) {
        // Real builtin actions + default chords — exactly what the workbench registers.
        EXPECT_TRUE(RegisterBuiltinActionsAndBindings(actions, bindings).IsOk());
        auto navIdsResult = duct::editor_framework::ResolveViewportNavIds(actions);
        EXPECT_TRUE(navIdsResult.IsOk()) << navIdsResult.GetError().Message();
        navIds = navIdsResult.Unwrap();
    }

    // Run one navigation frame; returns whether moveSpeed changed this frame.
    void Frame(const platform::Input& input, bool viewportHovered, bool wantsText, float mouseDx,
               float mouseDy, float dt, duct::editor::ViewportCameraState& camera,
               duct::editor::ViewportCameraTuning& tuning) {
        InputFrameDesc inputDesc{
            .input = input,
            .activeContexts = kContexts,
            .viewportHovered = viewportHovered,
            .imguiWantsTextInput = wantsText,
        };
        auto resolved = inputSystem.ResolveFrame(inputDesc);
        ASSERT_TRUE(resolved.IsOk()) << resolved.GetError().Message();
        statesStorage_ = std::move(resolved).Unwrap();

        duct::editor_framework::ViewportNavFrameDesc navDesc{};
        navDesc.ids = &navIds;
        navDesc.actionStates = statesStorage_;
        navDesc.mouseDeltaX = mouseDx;
        navDesc.mouseDeltaY = mouseDy;
        navDesc.deltaTimeSeconds = dt;
        navDesc.wheelDelta =
            viewportHovered && !wantsText ? input.GetMouseWheelDelta().second : 0.0F;
        navDesc.viewportHeight = 480.0F;
        tool.Tick(navDesc, camera, tuning);
    }

  private:
    std::vector<ActionState> statesStorage_;
};

// Build a platform::Input with RMB held and an optional key + wheel this frame.
void FeedFrame(platform::Input& input, bool rmbDown, platform::KeyCode key, bool keyDown,
               float wheelDy) {
    input.BeginFrame();
    if (rmbDown) {
        platform::Event ev;
        ev.type = platform::EventType::MouseButtonDown;
        ev.data.mouseButton.button = static_cast<std::uint8_t>(platform::MouseButton::Right);
        input.ApplyEvent(ev);
    }
    if (keyDown) {
        platform::Event ev;
        ev.type = platform::EventType::KeyDown;
        ev.data.key.key = static_cast<std::int32_t>(key);
        ev.data.key.mods = 0;
        input.ApplyEvent(ev);
    }
    if (wheelDy != 0.0F) {
        platform::Event ev;
        ev.type = platform::EventType::MouseWheel;
        ev.data.mouseWheel.dx = 0.0F;
        ev.data.mouseWheel.dy = wheelDy;
        input.ApplyEvent(ev);
    }
}

// RMB + W over a hovered viewport moves the camera forward (initial forward = -Z).
TEST(ViewportNavIntegration, RmbForwardMovesCameraAlongForward) {
    NavHarness h;
    platform::Input input;
    duct::editor::ViewportCameraState camera{};
    duct::editor::ViewportCameraTuning tuning{};
    const float startZ = camera.position.z;

    // RMB held + W down.
    FeedFrame(input, /*rmbDown=*/true, platform::KeyCode::W, /*keyDown=*/true, 0.0F);
    h.Frame(input, /*viewportHovered=*/true, /*wantsText=*/false, 0.0F, 0.0F, 1.0F / 60.0F, camera,
            tuning);

    EXPECT_TRUE(h.tool.IsNavigating());
    // Default yaw/pitch = 0 → forward is -Z, so position.z decreases.
    EXPECT_LT(camera.position.z, startZ);
}

TEST(ViewportNavIntegration, PointerCaptureFliesWithoutRmb) {
    NavHarness harness;
    platform::Input input;
    FeedFrame(input, false, platform::KeyCode::W, true, 0.0F);
    auto states = harness.inputSystem.ResolveFrame(
        {.input = input, .activeContexts = kContexts, .pointerCaptured = true});
    ASSERT_TRUE(states.IsOk());
    duct::editor::ViewportCameraState camera;
    duct::editor::ViewportCameraTuning tuning;
    const auto original = camera;
    harness.tool.Tick({.ids = &harness.navIds,
                       .actionStates = states.Unwrap(),
                       .mouseDeltaX = 10,
                       .mouseDeltaY = -5,
                       .deltaTimeSeconds = 1.0F / 60.0F,
                       .pointerCaptured = true},
                      camera, tuning);
    EXPECT_TRUE(harness.tool.IsNavigating());
    EXPECT_NE(camera.position, original.position);
    EXPECT_NE(camera.yawRadians, original.yawRadians);
    EXPECT_NE(camera.pitchRadians, original.pitchRadians);
    EXPECT_FALSE(input.IsMouseButtonDown(platform::MouseButton::Right));
}

// Same input but viewport NOT hovered: the Viewport-context RMB gate blocks
// movement entirely (no navigation).
TEST(ViewportNavIntegration, NotHoveredBlocksMovement) {
    NavHarness h;
    platform::Input input;
    duct::editor::ViewportCameraState camera{};
    duct::editor::ViewportCameraTuning tuning{};
    const auto start = camera.position;

    FeedFrame(input, /*rmbDown=*/true, platform::KeyCode::W, /*keyDown=*/true, 0.0F);
    h.Frame(input, /*viewportHovered=*/false, /*wantsText=*/false, 0.0F, 0.0F, 1.0F / 60.0F, camera,
            tuning);

    EXPECT_FLOAT_EQ(camera.position.x, start.x);
    EXPECT_FLOAT_EQ(camera.position.y, start.y);
    EXPECT_FLOAT_EQ(camera.position.z, start.z);
}

// ImGui text capture suppresses all viewport actions → no movement even when
// hovered with RMB+W down.
TEST(ViewportNavIntegration, TextCaptureSuppressesMovement) {
    NavHarness h;
    platform::Input input;
    duct::editor::ViewportCameraState camera{};
    duct::editor::ViewportCameraTuning tuning{};
    const auto start = camera.position;

    FeedFrame(input, /*rmbDown=*/true, platform::KeyCode::W, /*keyDown=*/true, 0.0F);
    h.Frame(input, /*viewportHovered=*/true, /*wantsText=*/true, 0.0F, 0.0F, 1.0F / 60.0F, camera,
            tuning);

    EXPECT_FLOAT_EQ(camera.position.z, start.z);
}

// RMB + wheel-up adjusts move speed geometrically and reports dirty (so the workbench
// persists tuning). RMB must be held for the wheel gate to apply.
TEST(ViewportNavIntegration, RmbWheelUpGeometricSpeedAdjustDirties) {
    NavHarness h;
    platform::Input input;
    duct::editor::ViewportCameraState camera{};
    duct::editor::ViewportCameraTuning tuning{};
    const float startSpeed = tuning.moveSpeed;

    FeedFrame(input, /*rmbDown=*/true, platform::KeyCode::W, /*keyDown=*/false, /*wheelDy=*/1.0F);
    h.Frame(input, /*viewportHovered=*/true, /*wantsText=*/false, 0.0F, 0.0F, 1.0F / 60.0F, camera,
            tuning);

    EXPECT_TRUE(h.tool.IsSpeedDirty());
    EXPECT_GT(tuning.moveSpeed, startSpeed);
    EXPECT_FLOAT_EQ(tuning.moveSpeed, startSpeed * tuning.speedAdjustFactor);
}

// Mouse drag with RMB held yaws/pitches the camera in the natural direction:
// mouse right -> look right (yaw decreases in Y-up right-handed), mouse down ->
// look down (pitch decreases).
TEST(ViewportNavIntegration, RmbMouseDragRotatesCamera) {
    NavHarness h;
    platform::Input input;
    duct::editor::ViewportCameraState camera{};
    duct::editor::ViewportCameraTuning tuning{};

    FeedFrame(input, /*rmbDown=*/true, platform::KeyCode::W, /*keyDown=*/false, 0.0F);
    h.Frame(input, /*viewportHovered=*/true, /*wantsText=*/false, /*mouseDx=*/50.0F,
            /*mouseDy=*/20.0F, 1.0F / 60.0F, camera, tuning);

    EXPECT_LT(camera.yawRadians, 0.0F);
    EXPECT_LT(camera.pitchRadians, 0.0F);
}

TEST(ViewportNavIntegration, SameMouseDeltaAppliesAgainOnASecondTick) {
    NavHarness h;
    platform::Input input;
    duct::editor::ViewportCameraState camera{};
    duct::editor::ViewportCameraTuning tuning{};

    FeedFrame(input, /*rmbDown=*/true, platform::KeyCode::W, /*keyDown=*/false, 0.0F);
    h.Frame(input, /*viewportHovered=*/true, /*wantsText=*/false, /*mouseDx=*/50.0F,
            /*mouseDy=*/20.0F, 1.0F / 60.0F, camera, tuning);
    const float yawAfterFirstTick = camera.yawRadians;
    const float pitchAfterFirstTick = camera.pitchRadians;
    EXPECT_LT(yawAfterFirstTick, 0.0F);
    EXPECT_LT(pitchAfterFirstTick, 0.0F);

    h.Frame(input, /*viewportHovered=*/true, /*wantsText=*/false, /*mouseDx=*/50.0F,
            /*mouseDy=*/20.0F, 1.0F / 60.0F, camera, tuning);
    EXPECT_LT(camera.yawRadians, yawAfterFirstTick);
    EXPECT_LT(camera.pitchRadians, pitchAfterFirstTick);
}

TEST(ViewportNavIntegration, OrthographicNavigationPansAndZoomsWithoutRotationOrDepthMovement) {
    for (const auto projection :
         {duct::editor::ViewportProjection::Top, duct::editor::ViewportProjection::Front,
          duct::editor::ViewportProjection::Left, duct::editor::ViewportProjection::Right}) {
        SCOPED_TRACE(static_cast<int>(projection));
        NavHarness harness;
        platform::Input input;
        duct::editor::ViewportCameraState camera;
        camera.projection = projection;
        camera.position = {2, 4, 6};
        camera.yawRadians = 0.4F;
        camera.pitchRadians = -0.3F;
        const auto before = camera;
        duct::editor::ViewportCameraTuning tuning;
        FeedFrame(input, true, platform::KeyCode::W, true, 1);
        harness.Frame(input, true, false, 48, 24, 1.0F / 60.0F, camera, tuning);
        EXPECT_EQ(camera.yawRadians, before.yawRadians);
        EXPECT_EQ(camera.pitchRadians, before.pitchRadians);
        EXPECT_LT(camera.orthographicHeight, before.orthographicHeight);
        EXPECT_EQ(camera.focusDistance, before.focusDistance);
        EXPECT_NE(camera.position, before.position);
        if (projection == duct::editor::ViewportProjection::Top) {
            EXPECT_FLOAT_EQ(camera.position.y, before.position.y);
        } else if (projection == duct::editor::ViewportProjection::Front) {
            EXPECT_FLOAT_EQ(camera.position.z, before.position.z);
        } else {
            EXPECT_FLOAT_EQ(camera.position.x, before.position.x);
            const float horizontalPan = camera.orthographicHeight * 48.0F / 480.0F;
            EXPECT_NEAR(camera.position.z - before.position.z,
                        projection == duct::editor::ViewportProjection::Left ? -horizontalPan
                                                                             : horizontalPan,
                        1e-6F);
            EXPECT_NEAR(camera.position.y - before.position.y,
                        camera.orthographicHeight * 24.0F / 480.0F, 1e-6F);
        }
        FeedFrame(input, false, platform::KeyCode::W, false, 1);
        platform::Event release;
        release.type = platform::EventType::MouseButtonUp;
        release.data.mouseButton.button = static_cast<std::uint8_t>(platform::MouseButton::Right);
        input.ApplyEvent(release);
        const auto zoomed = camera;
        harness.Frame(input, false, false, 48, 24, 1.0F / 60.0F, camera, tuning);
        EXPECT_EQ(camera.position, zoomed.position);
        EXPECT_EQ(camera.orthographicHeight, zoomed.orthographicHeight);
        EXPECT_EQ(camera.focusDistance, before.focusDistance);
    }
}

} // namespace
