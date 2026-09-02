// Tests for EditorSelection multi-select, EditorActionRegistry,
// EditorBindingRegistry, and EditorInputSystem frame API.

#include "engine/ui/editor_framework/edit_context.h"
#include "engine/ui/editor_framework/editor_action_registry.h"
#include "engine/ui/editor_framework/editor_binding_registry.h"
#include "engine/ui/editor_framework/editor_builtin_actions.h"
#include "engine/ui/editor_framework/editor_input_chord.h"
#include "engine/ui/editor_framework/editor_input_system.h"

#include "engine/core/identity/entity_handle.h"
#include "engine/core/identity/scene_entity_id.h"
#include "engine/ecs/world.h"
#include "engine/platform/input.h"
#include "engine/scene/scene_world.h"

#include <gtest/gtest.h>

namespace {

using namespace duct::editor_framework;
using namespace duct;

constexpr auto kCtrlModifiers = platform::KeyModifierFlags{} | platform::KeyModifier::Ctrl;
constexpr auto kShiftModifiers = platform::KeyModifierFlags{} | platform::KeyModifier::Shift;
constexpr std::uint16_t kRawSdlCtrlMask = 0x00C0;
constexpr std::uint16_t kRawSdlLShiftMask = 0x0001;

// ─────────────────────────────────────────────────────────────────────────────
// EditorSelection multi-select tests
// ─────────────────────────────────────────────────────────────────────────────

TEST(EditorSelection, StartsEmpty) {
    EditorSelection sel;
    EXPECT_FALSE(sel.HasSelection());
    EXPECT_FALSE(sel.primary.has_value());
    EXPECT_TRUE(sel.selected.empty());
}

TEST(EditorSelection, SelectSingleSetsPrimaryAndSet) {
    EditorSelection sel;
    ecs::EntityHandle e{42, 1};
    sel.SelectSingle(e);
    EXPECT_TRUE(sel.HasSelection());
    EXPECT_EQ(sel.primary.value(), e);
    ASSERT_EQ(sel.selected.size(), 1u);
    EXPECT_EQ(sel.selected[0], e);
}

TEST(EditorSelection, AddMultipleEntities) {
    EditorSelection sel;
    ecs::EntityHandle e1{1, 1}, e2{2, 1}, e3{3, 1};
    sel.Add(e1);
    sel.Add(e2);
    sel.Add(e3);
    // primary is the first added
    EXPECT_EQ(sel.primary.value(), e1);
    EXPECT_EQ(sel.selected.size(), 3u);
    EXPECT_TRUE(sel.Contains(e1));
    EXPECT_TRUE(sel.Contains(e2));
    EXPECT_TRUE(sel.Contains(e3));
}

TEST(EditorSelection, AddDoesNotDuplicate) {
    EditorSelection sel;
    ecs::EntityHandle e{10, 1};
    sel.Add(e);
    sel.Add(e);
    EXPECT_EQ(sel.selected.size(), 1u);
}

TEST(EditorSelection, RemoveEntityFromSet) {
    EditorSelection sel;
    ecs::EntityHandle e1{1, 1}, e2{2, 1};
    sel.Add(e1);
    sel.Add(e2);
    sel.Remove(e2);
    EXPECT_FALSE(sel.Contains(e2));
    EXPECT_EQ(sel.selected.size(), 1u);
    EXPECT_EQ(sel.primary.value(), e1); // primary unchanged
}

TEST(EditorSelection, RemovePrimaryDemotesToFirst) {
    EditorSelection sel;
    ecs::EntityHandle e1{1, 1}, e2{2, 1};
    sel.Add(e1);
    sel.Add(e2);
    sel.Remove(e1); // e1 was primary; e2 should become primary
    EXPECT_TRUE(sel.HasSelection());
    EXPECT_EQ(sel.primary.value(), e2);
}

TEST(EditorSelection, RemoveLastEntityClearsSelection) {
    EditorSelection sel;
    ecs::EntityHandle e{1, 1};
    sel.Add(e);
    sel.Remove(e);
    EXPECT_FALSE(sel.HasSelection());
    EXPECT_TRUE(sel.selected.empty());
}

TEST(EditorSelection, Clear) {
    EditorSelection sel;
    sel.Add(ecs::EntityHandle{1, 1});
    sel.Add(ecs::EntityHandle{2, 1});
    sel.Clear();
    EXPECT_FALSE(sel.HasSelection());
    EXPECT_TRUE(sel.selected.empty());
}

TEST(EditorSelection, SetPrimary) {
    EditorSelection sel;
    ecs::EntityHandle e1{1, 1}, e2{2, 1};
    sel.Add(e1);
    sel.Add(e2);
    sel.SetPrimary(e2);
    EXPECT_EQ(sel.primary.value(), e2);
}

// ─────────────────────────────────────────────────────────────────────────────
// SceneEntityId roundtrip test
// ─────────────────────────────────────────────────────────────────────────────

TEST(EditorSelection, SceneEntityIdRoundtrip) {
    ecs::World world;
    scene::SceneWorld sceneWorld(world);

    auto entityResult = sceneWorld.CreateEntity();
    ASSERT_TRUE(entityResult.IsOk());
    ecs::EntityHandle handle = entityResult.Unwrap();

    // GetSceneId → FindBySceneId → equal handle.
    auto sceneId = sceneWorld.GetSceneId(handle);
    ASSERT_TRUE(sceneId.has_value());

    auto recovered = sceneWorld.FindBySceneId(sceneId.value());
    ASSERT_TRUE(recovered.has_value());
    EXPECT_EQ(recovered.value(), handle);
}

// ─────────────────────────────────────────────────────────────────────────────
// EditorActionRegistry tests
// ─────────────────────────────────────────────────────────────────────────────

TEST(EditorActionRegistry, RegisterReturnsValidId) {
    EditorActionRegistry reg;
    auto result = reg.Register({"duct.action.save", "Save", EditorActionKind::Trigger});
    ASSERT_TRUE(result.IsOk());
    EXPECT_TRUE(result.Unwrap().IsValid());
}

TEST(EditorActionRegistry, FindRegisteredAction) {
    EditorActionRegistry reg;
    auto id = reg.Register({"duct.action.undo", "Undo", EditorActionKind::Trigger}).Unwrap();
    auto found = reg.Find("duct.action.undo");
    ASSERT_TRUE(found.IsOk());
    EXPECT_EQ(found.Unwrap(), id);
}

TEST(EditorActionRegistry, FindUnknownReturnsErr) {
    EditorActionRegistry reg;
    auto result = reg.Find("duct.action.does_not_exist");
    EXPECT_TRUE(result.IsErr());
}

TEST(EditorActionRegistry, DuplicateStableNameReturnsErr) {
    EditorActionRegistry reg;
    ASSERT_TRUE(reg.Register({"duct.action.save", "Save", EditorActionKind::Trigger}).IsOk());
    auto dup = reg.Register({"duct.action.save", "Save Again", EditorActionKind::Trigger});
    EXPECT_TRUE(dup.IsErr());
}

TEST(EditorActionRegistry, StringCopyOutlivesCallerBuffer) {
    EditorActionRegistry reg;
    EditorActionId id;
    {
        std::string name = "duct.action.temp";
        std::string display = "Temp";
        auto result = reg.Register({name, display, EditorActionKind::Trigger});
        ASSERT_TRUE(result.IsOk());
        id = result.Unwrap();
        // name and display go out of scope here
    }
    // Registry should still find the action from its own copy.
    auto found = reg.Find("duct.action.temp");
    ASSERT_TRUE(found.IsOk());
    EXPECT_EQ(found.Unwrap(), id);
}

// ─────────────────────────────────────────────────────────────────────────────
// EditorBindingRegistry tests
// ─────────────────────────────────────────────────────────────────────────────

TEST(EditorBindingRegistry, BindRegisteredActionSucceeds) {
    EditorActionRegistry actions;
    ASSERT_TRUE(actions.Register({"duct.action.save", "Save", EditorActionKind::Trigger}).IsOk());
    EditorBindingRegistry bindings(actions);

    InputChord chord{.kind = InputTriggerKind::Key,
                     .key = platform::KeyCode::S,
                     .modifiers = EditorModifierFlag::Ctrl};
    auto result = bindings.Bind({"duct.action.save", EditorInputContext::Global, chord});
    EXPECT_TRUE(result.IsOk());
}

TEST(EditorBindingRegistry, BindUnknownActionReturnsErr) {
    EditorActionRegistry actions;
    EditorBindingRegistry bindings(actions);
    InputChord chord{.kind = InputTriggerKind::Key, .key = platform::KeyCode::Z};
    auto result = bindings.Bind({"duct.action.does_not_exist", EditorInputContext::Global, chord});
    EXPECT_TRUE(result.IsErr());
}

TEST(EditorBindingRegistry, ResolveHitReturnsOkWithId) {
    EditorActionRegistry actions;
    auto idResult = actions.Register({"duct.action.undo", "Undo", EditorActionKind::Trigger});
    ASSERT_TRUE(idResult.IsOk());
    EditorActionId expectedId = idResult.Unwrap();

    EditorBindingRegistry bindings(actions);
    InputChord chord{.kind = InputTriggerKind::Key,
                     .key = platform::KeyCode::Z,
                     .modifiers = EditorModifierFlag::Ctrl};
    ASSERT_TRUE(bindings.Bind({"duct.action.undo", EditorInputContext::Global, chord}).IsOk());

    auto resolved = bindings.Resolve(EditorInputContext::Global, chord);
    ASSERT_TRUE(resolved.IsOk());
    ASSERT_TRUE(resolved.Unwrap().has_value());
    EXPECT_EQ(resolved.Unwrap().value(), expectedId);
}

TEST(EditorBindingRegistry, ResolveMissReturnsOkNullopt) {
    EditorActionRegistry actions;
    EditorBindingRegistry bindings(actions);
    InputChord chord{.kind = InputTriggerKind::Key, .key = platform::KeyCode::Z};
    auto result = bindings.Resolve(EditorInputContext::Global, chord);
    ASSERT_TRUE(result.IsOk()); // miss = Ok, not Err
    EXPECT_FALSE(result.Unwrap().has_value());
}

TEST(EditorBindingRegistry, HigherPriorityContextWins) {
    // Same chord bound in two contexts; Viewport > Panel.
    EditorActionRegistry actions;
    auto idViewport =
        actions.Register({"duct.action.test.nav", "Nav", EditorActionKind::Continuous}).Unwrap();
    auto idPanel =
        actions.Register({"duct.action.test.panel", "Panel", EditorActionKind::Trigger}).Unwrap();

    EditorBindingRegistry bindings(actions);
    InputChord chord{.kind = InputTriggerKind::Key, .key = platform::KeyCode::Q};
    ASSERT_TRUE(
        bindings.Bind({"duct.action.test.nav", EditorInputContext::Viewport, chord}).IsOk());
    ASSERT_TRUE(bindings.Bind({"duct.action.test.panel", EditorInputContext::Panel, chord}).IsOk());

    // Viewport resolution returns the viewport action.
    auto vp = bindings.Resolve(EditorInputContext::Viewport, chord);
    ASSERT_TRUE(vp.IsOk() && vp.Unwrap().has_value());
    EXPECT_EQ(vp.Unwrap().value(), idViewport);

    // Panel resolution returns the panel action.
    auto panel = bindings.Resolve(EditorInputContext::Panel, chord);
    ASSERT_TRUE(panel.IsOk() && panel.Unwrap().has_value());
    EXPECT_EQ(panel.Unwrap().value(), idPanel);
}

// ─────────────────────────────────────────────────────────────────────────────
// EditorInputSystem frame tests
// ─────────────────────────────────────────────────────────────────────────────

// Helper to build a platform::Input in a known state via simulated events.
// Calls BeginFrame before events so edge state is fresh.
struct FakeInput {
    platform::Input input;

    void PressKey(platform::KeyCode key) {
        input.BeginFrame();
        platform::Event ev;
        ev.type = platform::EventType::KeyDown;
        ev.data.key.key = static_cast<std::int32_t>(key);
        ev.data.key.mods = 0;
        input.ApplyEvent(ev);
    }

    void PressKeyWithModifiers(platform::KeyCode key, platform::KeyModifierFlags modifiers,
                               std::uint16_t rawMods) {
        input.BeginFrame();
        platform::Event ev;
        ev.type = platform::EventType::KeyDown;
        ev.data.key.key = static_cast<std::int32_t>(key);
        ev.data.key.modifiers = modifiers;
        ev.data.key.mods = rawMods;
        input.ApplyEvent(ev);
    }

    void HoldKey(platform::KeyCode key) {
        // Second call with same key: key was already down, so pressed stays false.
        platform::Event ev;
        ev.type = platform::EventType::KeyDown;
        ev.data.key.key = static_cast<std::int32_t>(key);
        ev.data.key.mods = 0;
        input.ApplyEvent(ev);
    }

    void ReleaseKey(platform::KeyCode key) {
        input.BeginFrame();
        platform::Event ev;
        ev.type = platform::EventType::KeyUp;
        ev.data.key.key = static_cast<std::int32_t>(key);
        ev.data.key.mods = 0;
        input.ApplyEvent(ev);
    }

    void PressMouseButton(platform::MouseButton btn) {
        input.BeginFrame();
        platform::Event ev;
        ev.type = platform::EventType::MouseButtonDown;
        ev.data.mouseButton.button = static_cast<std::uint8_t>(btn);
        input.ApplyEvent(ev);
    }

    void WheelY(float dy) {
        input.BeginFrame();
        platform::Event ev;
        ev.type = platform::EventType::MouseWheel;
        ev.data.mouseWheel.dx = 0.0f;
        ev.data.mouseWheel.dy = dy;
        input.ApplyEvent(ev);
    }

    void BeginNextFrame() { input.BeginFrame(); }
};

static EditorActionRegistry MakeBasicRegistry() {
    EditorActionRegistry reg;
    (void)reg.Register({"duct.action.undo", "Undo", EditorActionKind::Trigger});
    (void)reg.Register(
        {"duct.action.viewport.move_forward", "Move Fwd", EditorActionKind::Continuous});
    (void)reg.Register(
        {"duct.action.viewport.adjust_speed", "Adjust Speed", EditorActionKind::Axis});
    return reg;
}

// Trigger action: pressed=true on keydown, not on repeat.
TEST(EditorInputSystem, TriggerActionPressedOnKeyDownEdge) {
    EditorActionRegistry actions = MakeBasicRegistry();
    EditorBindingRegistry bindings(actions);

    InputChord chord{.kind = InputTriggerKind::Key,
                     .key = platform::KeyCode::Z,
                     .modifiers = EditorModifierFlag::Ctrl};
    ASSERT_TRUE(bindings.Bind({"duct.action.undo", EditorInputContext::Global, chord}).IsOk());

    EditorInputSystem sys(actions, bindings);

    FakeInput fake;
    fake.PressKeyWithModifiers(platform::KeyCode::Z, kCtrlModifiers, kRawSdlCtrlMask);

    EditorInputContext ctx = EditorInputContext::Global;
    EditorInputFrameDesc desc{.input = fake.input,
                              .activeContexts = {&ctx, 1},
                              .viewportHovered = false,
                              .imguiWantsTextInput = false};
    auto states = sys.ResolveFrame(desc);
    ASSERT_TRUE(states.IsOk());
    const auto& sv = states.Unwrap();
    ASSERT_EQ(sv.size(), 1u);
    EXPECT_TRUE(sv[0].pressed);
    EXPECT_EQ(sv[0].kind, EditorActionKind::Trigger);
}

TEST(EditorInputSystem, UnknownBoundActionReturnsErr) {
    EditorActionRegistry actionsWithBinding;
    ASSERT_TRUE(
        actionsWithBinding.Register({"duct.action.corrupt", "Corrupt", EditorActionKind::Trigger})
            .IsOk());
    EditorBindingRegistry bindings(actionsWithBinding);
    InputChord chord{.kind = InputTriggerKind::Key, .key = platform::KeyCode::Z};
    ASSERT_TRUE(bindings.Bind({"duct.action.corrupt", EditorInputContext::Global, chord}).IsOk());

    EditorActionRegistry emptyActions;
    EditorInputSystem sys(emptyActions, bindings);

    FakeInput fake;
    fake.PressKey(platform::KeyCode::Z);
    EditorInputContext ctx = EditorInputContext::Global;
    EditorInputFrameDesc desc{.input = fake.input,
                              .activeContexts = {&ctx, 1},
                              .viewportHovered = false,
                              .imguiWantsTextInput = false};

    auto states = sys.ResolveFrame(desc);
    EXPECT_TRUE(states.IsErr());
}

// Repeat keydown: WasKeyPressed is only set on first down-edge. A second
// KeyDown event when the key is already down should NOT fire pressed again.
TEST(EditorInputSystem, TriggerNotFiredOnRepeatKeydown) {
    EditorActionRegistry actions = MakeBasicRegistry();
    EditorBindingRegistry bindings(actions);

    InputChord chord{.kind = InputTriggerKind::Key,
                     .key = platform::KeyCode::Z,
                     .modifiers = EditorModifierFlag::Ctrl};
    ASSERT_TRUE(bindings.Bind({"duct.action.undo", EditorInputContext::Global, chord}).IsOk());

    EditorInputSystem sys(actions, bindings);
    FakeInput fake;

    // Frame 1: press.
    fake.PressKeyWithModifiers(platform::KeyCode::Z, kCtrlModifiers, kRawSdlCtrlMask);
    EditorInputContext ctx = EditorInputContext::Global;
    {
        EditorInputFrameDesc desc{.input = fake.input, .activeContexts = {&ctx, 1}};
        auto states = sys.ResolveFrame(desc);
        ASSERT_TRUE(states.IsOk());
        ASSERT_EQ(states.Unwrap().size(), 1u);
        EXPECT_TRUE(states.Unwrap()[0].pressed);
    }

    // Frame 2: simulated repeat (key stays down but no new down edge in our
    // Input). BeginFrame clears keysPressed_, so pressed = false.
    fake.input.BeginFrame();
    // Simulate SDL repeat event: re-send KeyDown while already down.
    // In our Input implementation, if key was already down, pressed stays false.
    {
        platform::Event ev;
        ev.type = platform::EventType::KeyDown;
        ev.data.key.key = static_cast<std::int32_t>(platform::KeyCode::Z);
        ev.data.key.modifiers = kCtrlModifiers;
        ev.data.key.mods = kRawSdlCtrlMask;
        fake.input.ApplyEvent(ev);
    }
    {
        EditorInputFrameDesc desc{.input = fake.input, .activeContexts = {&ctx, 1}};
        auto states = sys.ResolveFrame(desc);
        ASSERT_TRUE(states.IsOk());
        // No Trigger state should be emitted on repeat.
        EXPECT_TRUE(states.Unwrap().empty());
    }
}

// Continuous action: held=true while all gates are down.
TEST(EditorInputSystem, ContinuousActionHeld) {
    EditorActionRegistry actions = MakeBasicRegistry();
    EditorBindingRegistry bindings(actions);

    // RMB+W = move_forward (Continuous, gate=RMB, trigger=W).
    InputChord chord{.kind = InputTriggerKind::Key,
                     .key = platform::KeyCode::W,
                     .hasHeldMouseButton = true,
                     .heldMouseButton = platform::MouseButton::Right};
    ASSERT_TRUE(
        bindings.Bind({"duct.action.viewport.move_forward", EditorInputContext::Viewport, chord})
            .IsOk());

    EditorInputSystem sys(actions, bindings);
    FakeInput fake;

    // Press RMB first (it stays down across frames).
    fake.PressMouseButton(platform::MouseButton::Right);
    // Now press W in the same frame.
    {
        platform::Event ev;
        ev.type = platform::EventType::KeyDown;
        ev.data.key.key = static_cast<std::int32_t>(platform::KeyCode::W);
        ev.data.key.mods = 0;
        fake.input.ApplyEvent(ev);
    }

    EditorInputContext ctx = EditorInputContext::Viewport;
    EditorInputFrameDesc desc{
        .input = fake.input, .activeContexts = {&ctx, 1}, .viewportHovered = true};
    auto states = sys.ResolveFrame(desc);
    ASSERT_TRUE(states.IsOk());
    ASSERT_FALSE(states.Unwrap().empty());
    const auto& s = states.Unwrap()[0];
    EXPECT_TRUE(s.held);
    EXPECT_EQ(s.kind, EditorActionKind::Continuous);
}

// Axis action: axisValue set when wheel delta is non-zero.
TEST(EditorInputSystem, AxisActionWheelDelta) {
    EditorActionRegistry actions = MakeBasicRegistry();
    EditorBindingRegistry bindings(actions);

    InputChord chord{.kind = InputTriggerKind::Axis,
                     .axisSource = InputAxisSource::MouseWheelY,
                     .hasHeldMouseButton = true,
                     .heldMouseButton = platform::MouseButton::Right};
    ASSERT_TRUE(
        bindings.Bind({"duct.action.viewport.adjust_speed", EditorInputContext::Viewport, chord})
            .IsOk());

    EditorInputSystem sys(actions, bindings);
    FakeInput fake;

    // Hold RMB then spin wheel.
    fake.PressMouseButton(platform::MouseButton::Right);
    {
        platform::Event ev;
        ev.type = platform::EventType::MouseWheel;
        ev.data.mouseWheel.dx = 0.0f;
        ev.data.mouseWheel.dy = 3.0f;
        fake.input.ApplyEvent(ev);
    }

    EditorInputContext ctx = EditorInputContext::Viewport;
    EditorInputFrameDesc desc{
        .input = fake.input, .activeContexts = {&ctx, 1}, .viewportHovered = true};
    auto states = sys.ResolveFrame(desc);
    ASSERT_TRUE(states.IsOk());
    ASSERT_FALSE(states.Unwrap().empty());
    const auto& s = states.Unwrap()[0];
    EXPECT_EQ(s.kind, EditorActionKind::Axis);
    EXPECT_FLOAT_EQ(s.axisValue, 3.0f);
}

// Text capture suppresses non-TextEditing actions.
TEST(EditorInputSystem, TextCaptureSuppressesGlobalActions) {
    EditorActionRegistry actions = MakeBasicRegistry();
    EditorBindingRegistry bindings(actions);

    InputChord chord{.kind = InputTriggerKind::Key,
                     .key = platform::KeyCode::Z,
                     .modifiers = EditorModifierFlag::Ctrl};
    ASSERT_TRUE(bindings.Bind({"duct.action.undo", EditorInputContext::Global, chord}).IsOk());

    EditorInputSystem sys(actions, bindings);
    FakeInput fake;
    fake.PressKeyWithModifiers(platform::KeyCode::Z, kCtrlModifiers, kRawSdlCtrlMask);

    EditorInputContext ctx = EditorInputContext::Global;
    EditorInputFrameDesc desc{
        .input = fake.input, .activeContexts = {&ctx, 1}, .imguiWantsTextInput = true}; // capture!
    auto states = sys.ResolveFrame(desc);
    ASSERT_TRUE(states.IsOk());
    EXPECT_TRUE(states.Unwrap().empty()); // suppressed
}

// Viewport gate: Continuous chord with heldMouseButton does not fire when
// viewport is not hovered.
TEST(EditorInputSystem, ViewportGateBlockedWhenNotHovered) {
    EditorActionRegistry actions = MakeBasicRegistry();
    EditorBindingRegistry bindings(actions);

    InputChord chord{.kind = InputTriggerKind::Key,
                     .key = platform::KeyCode::W,
                     .hasHeldMouseButton = true,
                     .heldMouseButton = platform::MouseButton::Right};
    ASSERT_TRUE(
        bindings.Bind({"duct.action.viewport.move_forward", EditorInputContext::Viewport, chord})
            .IsOk());

    EditorInputSystem sys(actions, bindings);
    FakeInput fake;
    fake.PressMouseButton(platform::MouseButton::Right);
    {
        platform::Event ev;
        ev.type = platform::EventType::KeyDown;
        ev.data.key.key = static_cast<std::int32_t>(platform::KeyCode::W);
        ev.data.key.mods = 0;
        fake.input.ApplyEvent(ev);
    }

    EditorInputContext ctx = EditorInputContext::Viewport;
    EditorInputFrameDesc desc{
        .input = fake.input, .activeContexts = {&ctx, 1}, .viewportHovered = false}; // not hovered!
    auto states = sys.ResolveFrame(desc);
    ASSERT_TRUE(states.IsOk());
    EXPECT_TRUE(states.Unwrap().empty()); // blocked
}

// speed_boost: Continuous, trigger=LShift, gate=RMB; held when both are down.
TEST(EditorInputSystem, SpeedBoostHeldWhenShiftAndRmbDown) {
    EditorActionRegistry actions;
    ASSERT_TRUE(actions
                    .Register({"duct.action.viewport.speed_boost", "Speed Boost",
                               EditorActionKind::Continuous})
                    .IsOk());
    EditorBindingRegistry bindings(actions);

    // spec §5.2: trigger=LShift, gate=RMB, no modifiers.
    InputChord chord{.kind = InputTriggerKind::Key,
                     .key = platform::KeyCode::LShift,
                     .modifiers = EditorModifierFlag::None,
                     .hasHeldMouseButton = true,
                     .heldMouseButton = platform::MouseButton::Right};
    ASSERT_TRUE(
        bindings.Bind({"duct.action.viewport.speed_boost", EditorInputContext::Viewport, chord})
            .IsOk());

    EditorInputSystem sys(actions, bindings);
    FakeInput fake;

    // Hold RMB, then press Shift.
    fake.PressMouseButton(platform::MouseButton::Right);
    {
        platform::Event ev;
        ev.type = platform::EventType::KeyDown;
        ev.data.key.key = static_cast<std::int32_t>(platform::KeyCode::LShift);
        ev.data.key.modifiers = kShiftModifiers;
        ev.data.key.mods = kRawSdlLShiftMask;
        fake.input.ApplyEvent(ev);
    }

    EditorInputContext ctx = EditorInputContext::Viewport;
    EditorInputFrameDesc desc{
        .input = fake.input, .activeContexts = {&ctx, 1}, .viewportHovered = true};
    auto states = sys.ResolveFrame(desc);
    ASSERT_TRUE(states.IsOk());
    ASSERT_FALSE(states.Unwrap().empty());
    EXPECT_TRUE(states.Unwrap()[0].held);
}

// Built-in registrations smoke test: all built-in actions can be found.
TEST(EditorBuiltinActions, AllActionsRegistered) {
    EditorActionRegistry actions;
    EditorBindingRegistry bindings(actions);
    ASSERT_TRUE(RegisterBuiltinActionsAndBindings(actions, bindings).IsOk());

    // Spot-check a few stable names.
    EXPECT_TRUE(actions.Find("duct.action.save").IsOk());
    EXPECT_TRUE(actions.Find("duct.action.undo").IsOk());
    EXPECT_TRUE(actions.Find("duct.action.redo").IsOk());
    EXPECT_TRUE(actions.Find("duct.action.viewport.move_forward").IsOk());
    EXPECT_TRUE(actions.Find("duct.action.viewport.speed_boost").IsOk());
    EXPECT_TRUE(actions.Find("duct.action.viewport.adjust_speed").IsOk());
    EXPECT_TRUE(actions.Find("duct.action.tool.select").IsOk());
    EXPECT_TRUE(actions.Find("duct.action.tool.create").IsOk());
    EXPECT_TRUE(actions.Find("duct.action.tool.scale").IsOk());
}

TEST(EditorBuiltinActions, CreateShortcutBindsShiftAOnlyToGizmo) {
    EditorActionRegistry actions;
    EditorBindingRegistry bindings(actions);
    ASSERT_TRUE(RegisterBuiltinActionsAndBindings(actions, bindings).IsOk());

    InputChord shiftA;
    shiftA.kind = InputTriggerKind::Key;
    shiftA.key = platform::KeyCode::A;
    shiftA.modifiers = EditorModifierFlag::Shift;

    auto gizmo = bindings.Resolve(EditorInputContext::Gizmo, shiftA);
    ASSERT_TRUE(gizmo.IsOk()) << gizmo.GetError().Message();
    ASSERT_TRUE(gizmo.Unwrap().has_value());
    auto create = actions.Find("duct.action.tool.create");
    ASSERT_TRUE(create.IsOk());
    EXPECT_EQ(gizmo.Unwrap()->value, create.Unwrap().value);

    auto panel = bindings.Resolve(EditorInputContext::Panel, shiftA);
    ASSERT_TRUE(panel.IsOk()) << panel.GetError().Message();
    EXPECT_FALSE(panel.Unwrap().has_value());

    shiftA.modifiers = EditorModifierFlag::None;
    auto bareA = bindings.Resolve(EditorInputContext::Gizmo, shiftA);
    ASSERT_TRUE(bareA.IsOk()) << bareA.GetError().Message();
    EXPECT_FALSE(bareA.Unwrap().has_value());
}

TEST(EditorBuiltinActions, ToolShortcutsBindToGizmo) {
    EditorActionRegistry actions;
    EditorBindingRegistry bindings(actions);
    ASSERT_TRUE(RegisterBuiltinActionsAndBindings(actions, bindings).IsOk());

    InputChord chord;
    chord.kind = InputTriggerKind::Key;
    chord.key = platform::KeyCode::W;

    auto gizmo = bindings.Resolve(EditorInputContext::Gizmo, chord);
    ASSERT_TRUE(gizmo.IsOk()) << gizmo.GetError().Message();
    ASSERT_TRUE(gizmo.Unwrap().has_value());
    auto translate = actions.Find("duct.action.tool.translate");
    ASSERT_TRUE(translate.IsOk());
    EXPECT_EQ(gizmo.Unwrap()->value, translate.Unwrap().value);

    auto panel = bindings.Resolve(EditorInputContext::Panel, chord);
    ASSERT_TRUE(panel.IsOk()) << panel.GetError().Message();
    EXPECT_FALSE(panel.Unwrap().has_value());

    InputChord q;
    q.kind = InputTriggerKind::Key;
    q.key = platform::KeyCode::Q;
    auto gizmoQ = bindings.Resolve(EditorInputContext::Gizmo, q);
    ASSERT_TRUE(gizmoQ.IsOk());
    ASSERT_TRUE(gizmoQ.Unwrap().has_value());
    auto select = actions.Find("duct.action.tool.select");
    ASSERT_TRUE(select.IsOk());
    EXPECT_EQ(gizmoQ.Unwrap()->value, select.Unwrap().value);
}

TEST(EditorBuiltinActions, RegisterTwiceFails) {
    EditorActionRegistry actions;
    EditorBindingRegistry bindings(actions);
    ASSERT_TRUE(RegisterBuiltinActionsAndBindings(actions, bindings).IsOk());
    // Second call should fail because names are already registered.
    EXPECT_TRUE(RegisterBuiltinActionsAndBindings(actions, bindings).IsErr());
}

} // namespace
