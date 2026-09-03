// Viewport fly-camera integration tests.
//
// Exercises the FULL pipeline EditorWorkbench composes each frame:
//   RegisterBuiltinActionsAndBindings  (real builtin actions + default chords)
//     -> ResolveViewportNavIds         (pre-resolved action ids)
//     -> EditorInputSystem::ResolveFrame (Viewport/Panel/Global context stack)
//     -> ViewportNavigationTool::Tick  (drives EditorViewportCameraState + tuning)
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
constexpr std::array<EditorInputContext, 2> kContexts{
    EditorInputContext::Viewport,
    EditorInputContext::Global,
};

// A small harness that owns the same objects EditorWorkbench owns and runs one frame
// of the navigation pipeline against a supplied platform::Input snapshot.
struct NavHarness {
    EditorActionRegistry actions;
    EditorBindingRegistry bindings;
    EditorInputSystem inputSystem;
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
               float mouseDy, float dt, duct::editor::EditorViewportCameraState& camera,
               duct::editor::EditorViewportCameraTuning& tuning) {
        EditorInputFrameDesc inputDesc{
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
        tool.Tick(navDesc, camera, tuning);
    }

  private:
    std::vector<EditorActionState> statesStorage_;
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
    duct::editor::EditorViewportCameraState camera{};
    duct::editor::EditorViewportCameraTuning tuning{};
    const float startZ = camera.position.z;

    // RMB held + W down.
    FeedFrame(input, /*rmbDown=*/true, platform::KeyCode::W, /*keyDown=*/true, 0.0F);
    h.Frame(input, /*viewportHovered=*/true, /*wantsText=*/false, 0.0F, 0.0F, 1.0F / 60.0F, camera,
            tuning);

    EXPECT_TRUE(h.tool.IsNavigating());
    // Default yaw/pitch = 0 → forward is -Z, so position.z decreases.
    EXPECT_LT(camera.position.z, startZ);
}

// Same input but viewport NOT hovered: the Viewport-context RMB gate blocks
// movement entirely (no navigation).
TEST(ViewportNavIntegration, NotHoveredBlocksMovement) {
    NavHarness h;
    platform::Input input;
    duct::editor::EditorViewportCameraState camera{};
    duct::editor::EditorViewportCameraTuning tuning{};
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
    duct::editor::EditorViewportCameraState camera{};
    duct::editor::EditorViewportCameraTuning tuning{};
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
    duct::editor::EditorViewportCameraState camera{};
    duct::editor::EditorViewportCameraTuning tuning{};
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
    duct::editor::EditorViewportCameraState camera{};
    duct::editor::EditorViewportCameraTuning tuning{};

    FeedFrame(input, /*rmbDown=*/true, platform::KeyCode::W, /*keyDown=*/false, 0.0F);
    h.Frame(input, /*viewportHovered=*/true, /*wantsText=*/false, /*mouseDx=*/50.0F,
            /*mouseDy=*/20.0F, 1.0F / 60.0F, camera, tuning);

    EXPECT_LT(camera.yawRadians, 0.0F);
    EXPECT_LT(camera.pitchRadians, 0.0F);
}

TEST(ViewportNavIntegration, SameMouseDeltaAppliesAgainOnASecondTick) {
    NavHarness h;
    platform::Input input;
    duct::editor::EditorViewportCameraState camera{};
    duct::editor::EditorViewportCameraTuning tuning{};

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

} // namespace
