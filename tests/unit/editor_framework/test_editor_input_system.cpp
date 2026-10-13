// Tests for Selection multi-select, ActionRegistry,
// BindingRegistry, and InputSystem frame API.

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

#include <array>
#include <utility>

namespace {

using namespace duct::editor_framework;
using namespace duct;

constexpr auto kCtrlModifiers = platform::KeyModifierFlags{} | platform::KeyModifier::Ctrl;
constexpr auto kShiftModifiers = platform::KeyModifierFlags{} | platform::KeyModifier::Shift;
constexpr std::uint16_t kRawSdlCtrlMask = 0x00C0;
constexpr std::uint16_t kRawSdlLShiftMask = 0x0001;
constexpr auto kInsertKey = static_cast<platform::KeyCode>(0x40000049);

// ─────────────────────────────────────────────────────────────────────────────
// Selection multi-select tests
// ─────────────────────────────────────────────────────────────────────────────

TEST(EditorSelection, StartsEmpty) {
    Selection sel;
    EXPECT_FALSE(sel.HasSelection());
    EXPECT_FALSE(sel.primary.has_value());
    EXPECT_TRUE(sel.selected.empty());
}

TEST(EditorSelection, SelectSingleSetsPrimaryAndSet) {
    Selection sel;
    ecs::EntityHandle e{42, 1};
    sel.SelectSingle(e);
    EXPECT_TRUE(sel.HasSelection());
    EXPECT_EQ(sel.primary.value(), e);
    ASSERT_EQ(sel.selected.size(), 1u);
    EXPECT_EQ(sel.selected[0], e);
}

TEST(EditorSelection, AddMultipleEntities) {
    Selection sel;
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
    Selection sel;
    ecs::EntityHandle e{10, 1};
    sel.Add(e);
    sel.Add(e);
    EXPECT_EQ(sel.selected.size(), 1u);
}

TEST(EditorSelection, RemoveEntityFromSet) {
    Selection sel;
    ecs::EntityHandle e1{1, 1}, e2{2, 1};
    sel.Add(e1);
    sel.Add(e2);
    sel.Remove(e2);
    EXPECT_FALSE(sel.Contains(e2));
    EXPECT_EQ(sel.selected.size(), 1u);
    EXPECT_EQ(sel.primary.value(), e1); // primary unchanged
}

TEST(EditorSelection, RemovePrimaryDemotesToFirst) {
    Selection sel;
    ecs::EntityHandle e1{1, 1}, e2{2, 1};
    sel.Add(e1);
    sel.Add(e2);
    sel.Remove(e1); // e1 was primary; e2 should become primary
    EXPECT_TRUE(sel.HasSelection());
    EXPECT_EQ(sel.primary.value(), e2);
}

TEST(EditorSelection, RemoveLastEntityClearsSelection) {
    Selection sel;
    ecs::EntityHandle e{1, 1};
    sel.Add(e);
    sel.Remove(e);
    EXPECT_FALSE(sel.HasSelection());
    EXPECT_TRUE(sel.selected.empty());
}

TEST(EditorSelection, Clear) {
    Selection sel;
    sel.Add(ecs::EntityHandle{1, 1});
    sel.Add(ecs::EntityHandle{2, 1});
    sel.Clear();
    EXPECT_FALSE(sel.HasSelection());
    EXPECT_TRUE(sel.selected.empty());
}

TEST(EditorSelection, SetPrimary) {
    Selection sel;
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
    scene::World sceneWorld(world);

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
// ActionRegistry tests
// ─────────────────────────────────────────────────────────────────────────────

TEST(EditorActionRegistry, RegisterReturnsValidId) {
    ActionRegistry reg;
    auto result = reg.Register({"duct.action.save", "Save", ActionKind::Trigger});
    ASSERT_TRUE(result.IsOk());
    EXPECT_TRUE(result.Unwrap().IsValid());
}

TEST(EditorActionRegistry, FindRegisteredAction) {
    ActionRegistry reg;
    auto id = reg.Register({"duct.action.undo", "Undo", ActionKind::Trigger}).Unwrap();
    auto found = reg.Find("duct.action.undo");
    ASSERT_TRUE(found.IsOk());
    EXPECT_EQ(found.Unwrap(), id);
}

TEST(EditorActionRegistry, FindUnknownReturnsErr) {
    ActionRegistry reg;
    auto result = reg.Find("duct.action.does_not_exist");
    EXPECT_TRUE(result.IsErr());
}

TEST(EditorActionRegistry, DuplicateStableNameReturnsErr) {
    ActionRegistry reg;
    ASSERT_TRUE(reg.Register({"duct.action.save", "Save", ActionKind::Trigger}).IsOk());
    auto dup = reg.Register({"duct.action.save", "Save Again", ActionKind::Trigger});
    EXPECT_TRUE(dup.IsErr());
}

TEST(EditorActionRegistry, StringCopyOutlivesCallerBuffer) {
    ActionRegistry reg;
    ActionId id;
    {
        std::string name = "duct.action.temp";
        std::string display = "Temp";
        auto result = reg.Register({name, display, ActionKind::Trigger});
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
// BindingRegistry tests
// ─────────────────────────────────────────────────────────────────────────────

TEST(EditorBindingRegistry, BindRegisteredActionSucceeds) {
    ActionRegistry actions;
    ASSERT_TRUE(actions.Register({"duct.action.save", "Save", ActionKind::Trigger}).IsOk());
    BindingRegistry bindings(actions);

    InputChord chord{.kind = InputTriggerKind::Key,
                     .key = platform::KeyCode::S,
                     .modifiers = ModifierFlag::Ctrl};
    auto result = bindings.Bind({"duct.action.save", InputContext::Global, chord});
    EXPECT_TRUE(result.IsOk());
}

TEST(EditorBindingRegistry, BindUnknownActionReturnsErr) {
    ActionRegistry actions;
    BindingRegistry bindings(actions);
    InputChord chord{.kind = InputTriggerKind::Key, .key = platform::KeyCode::Z};
    auto result = bindings.Bind({"duct.action.does_not_exist", InputContext::Global, chord});
    EXPECT_TRUE(result.IsErr());
}

TEST(EditorBindingRegistry, ResolveHitReturnsActionId) {
    ActionRegistry actions;
    auto idResult = actions.Register({"duct.action.undo", "Undo", ActionKind::Trigger});
    ASSERT_TRUE(idResult.IsOk());
    ActionId expectedId = idResult.Unwrap();

    BindingRegistry bindings(actions);
    InputChord chord{.kind = InputTriggerKind::Key,
                     .key = platform::KeyCode::Z,
                     .modifiers = ModifierFlag::Ctrl};
    ASSERT_TRUE(bindings.Bind({"duct.action.undo", InputContext::Global, chord}).IsOk());

    auto resolved = bindings.Resolve(InputContext::Global, chord);
    ASSERT_TRUE(resolved.has_value());
    EXPECT_EQ(*resolved, expectedId);
}

TEST(EditorBindingRegistry, ResolveMissReturnsNullopt) {
    ActionRegistry actions;
    BindingRegistry bindings(actions);
    InputChord chord{.kind = InputTriggerKind::Key, .key = platform::KeyCode::Z};
    auto result = bindings.Resolve(InputContext::Global, chord);
    EXPECT_FALSE(result.has_value());
}

TEST(EditorBindingRegistry, RejectsTwoOwnersForTheSameContextChord) {
    ActionRegistry actions;
    ASSERT_TRUE(actions.Register({"duct.action.first", "First", ActionKind::Trigger}).IsOk());
    ASSERT_TRUE(actions.Register({"duct.action.second", "Second", ActionKind::Trigger}).IsOk());
    BindingRegistry bindings(actions);
    const InputChord chord{.kind = InputTriggerKind::Key, .key = platform::KeyCode::Q};
    ASSERT_TRUE(bindings.Bind({"duct.action.first", InputContext::Gizmo, chord}).IsOk());
    EXPECT_TRUE(bindings.Bind({"duct.action.second", InputContext::Gizmo, chord}).IsErr());
}

TEST(EditorBindingRegistry, HigherPriorityContextWins) {
    // Same chord bound in two contexts; Viewport > Panel.
    ActionRegistry actions;
    auto idViewport =
        actions.Register({"duct.action.test.nav", "Nav", ActionKind::Continuous}).Unwrap();
    auto idPanel =
        actions.Register({"duct.action.test.panel", "Panel", ActionKind::Trigger}).Unwrap();

    BindingRegistry bindings(actions);
    InputChord chord{.kind = InputTriggerKind::Key, .key = platform::KeyCode::Q};
    ASSERT_TRUE(bindings.Bind({"duct.action.test.nav", InputContext::Viewport, chord}).IsOk());
    ASSERT_TRUE(bindings.Bind({"duct.action.test.panel", InputContext::Panel, chord}).IsOk());

    // Viewport resolution returns the viewport action.
    auto vp = bindings.Resolve(InputContext::Viewport, chord);
    ASSERT_TRUE(vp.has_value());
    EXPECT_EQ(*vp, idViewport);

    // Panel resolution returns the panel action.
    auto panel = bindings.Resolve(InputContext::Panel, chord);
    ASSERT_TRUE(panel.has_value());
    EXPECT_EQ(*panel, idPanel);
}

// ─────────────────────────────────────────────────────────────────────────────
// InputSystem frame tests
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

static ActionRegistry MakeBasicRegistry() {
    ActionRegistry reg;
    (void)reg.Register({"duct.action.undo", "Undo", ActionKind::Trigger});
    (void)reg.Register({"duct.action.viewport.move_forward", "Move Fwd", ActionKind::Continuous});
    (void)reg.Register({"duct.action.viewport.adjust_speed", "Adjust Speed", ActionKind::Axis});
    return reg;
}

TEST(EditorInputSystem, TriggerActionResolvesFromExactKeyDownEvent) {
    ActionRegistry actions = MakeBasicRegistry();
    BindingRegistry bindings(actions);

    InputChord chord{.kind = InputTriggerKind::Key,
                     .key = platform::KeyCode::Z,
                     .modifiers = ModifierFlag::Ctrl};
    ASSERT_TRUE(bindings.Bind({"duct.action.undo", InputContext::Global, chord}).IsOk());

    InputSystem sys(actions, bindings);

    platform::Event event;
    event.type = platform::EventType::KeyDown;
    event.data.key.key = static_cast<std::int32_t>(platform::KeyCode::Z);
    event.data.key.modifiers = kCtrlModifiers;
    const InputContext context = InputContext::Global;
    auto resolution = sys.ResolveTriggerEvent({.event = event, .activeContexts = {&context, 1}});
    ASSERT_TRUE(resolution.IsOk());
    EXPECT_TRUE(resolution.Unwrap().claimed);
    ASSERT_TRUE(resolution.Unwrap().pressedAction.has_value());
    EXPECT_EQ(*resolution.Unwrap().pressedAction, actions.Find("duct.action.undo").Unwrap());

    event.data.key.modifiers = kCtrlModifiers | platform::KeyModifier::Shift;
    resolution = sys.ResolveTriggerEvent({.event = event, .activeContexts = {&context, 1}});
    ASSERT_TRUE(resolution.IsOk());
    EXPECT_FALSE(resolution.Unwrap().claimed);
}

TEST(EditorInputSystem, UnknownBoundActionReturnsErr) {
    ActionRegistry actionsWithBinding;
    ASSERT_TRUE(actionsWithBinding.Register({"duct.action.corrupt", "Corrupt", ActionKind::Trigger})
                    .IsOk());
    BindingRegistry bindings(actionsWithBinding);
    InputChord chord{.kind = InputTriggerKind::Key, .key = platform::KeyCode::Z};
    ASSERT_TRUE(bindings.Bind({"duct.action.corrupt", InputContext::Global, chord}).IsOk());

    ActionRegistry emptyActions;
    InputSystem sys(emptyActions, bindings);

    FakeInput fake;
    fake.PressKey(platform::KeyCode::Z);
    InputContext ctx = InputContext::Global;
    InputFrameDesc desc{.input = fake.input,
                        .activeContexts = {&ctx, 1},
                        .viewportHovered = false,
                        .imguiWantsTextInput = false};

    auto states = sys.ResolveFrame(desc);
    EXPECT_TRUE(states.IsErr());
}

TEST(EditorInputSystem, RepeatedTriggerIsClaimedWithoutAnotherAction) {
    ActionRegistry actions = MakeBasicRegistry();
    BindingRegistry bindings(actions);

    InputChord chord{.kind = InputTriggerKind::Key,
                     .key = platform::KeyCode::Z,
                     .modifiers = ModifierFlag::Ctrl};
    ASSERT_TRUE(bindings.Bind({"duct.action.undo", InputContext::Global, chord}).IsOk());

    InputSystem sys(actions, bindings);
    platform::Event event;
    event.type = platform::EventType::KeyDown;
    event.data.key.key = static_cast<std::int32_t>(platform::KeyCode::Z);
    event.data.key.modifiers = kCtrlModifiers;
    event.data.key.repeat = true;
    const InputContext context = InputContext::Global;

    auto resolution = sys.ResolveTriggerEvent({.event = event, .activeContexts = {&context, 1}});
    ASSERT_TRUE(resolution.IsOk());
    EXPECT_TRUE(resolution.Unwrap().claimed);
    EXPECT_FALSE(resolution.Unwrap().pressedAction.has_value());

    event.type = platform::EventType::KeyUp;
    resolution = sys.ResolveTriggerEvent({.event = event, .activeContexts = {&context, 1}});
    ASSERT_TRUE(resolution.IsOk());
    EXPECT_FALSE(resolution.Unwrap().claimed);
}

TEST(EditorInputSystem, ResolveFrameNeverEmitsTriggerActions) {
    ActionRegistry actions = MakeBasicRegistry();
    BindingRegistry bindings(actions);
    ASSERT_TRUE(bindings
                    .Bind({"duct.action.undo",
                           InputContext::Global,
                           {.kind = InputTriggerKind::Key,
                            .key = platform::KeyCode::Z,
                            .modifiers = ModifierFlag::Ctrl}})
                    .IsOk());
    InputSystem sys(actions, bindings);
    FakeInput fake;
    fake.PressKeyWithModifiers(platform::KeyCode::Z, kCtrlModifiers, kRawSdlCtrlMask);
    const InputContext context = InputContext::Global;
    auto states = sys.ResolveFrame({.input = fake.input, .activeContexts = {&context, 1}});
    ASSERT_TRUE(states.IsOk());
    EXPECT_TRUE(states.Unwrap().empty());
}

// Continuous action: held=true while all gates are down.
TEST(EditorInputSystem, ContinuousActionHeld) {
    ActionRegistry actions = MakeBasicRegistry();
    BindingRegistry bindings(actions);

    // RMB+W = move_forward (Continuous, gate=RMB, trigger=W).
    InputChord chord{.kind = InputTriggerKind::Key,
                     .key = platform::KeyCode::W,
                     .hasHeldMouseButton = true,
                     .heldMouseButton = platform::MouseButton::Right};
    ASSERT_TRUE(
        bindings.Bind({"duct.action.viewport.move_forward", InputContext::Viewport, chord}).IsOk());

    InputSystem sys(actions, bindings);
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

    InputContext ctx = InputContext::Viewport;
    InputFrameDesc desc{.input = fake.input, .activeContexts = {&ctx, 1}, .viewportHovered = true};
    auto states = sys.ResolveFrame(desc);
    ASSERT_TRUE(states.IsOk());
    ASSERT_FALSE(states.Unwrap().empty());
    const auto& s = states.Unwrap()[0];
    EXPECT_TRUE(s.held);
    EXPECT_EQ(s.kind, ActionKind::Continuous);
}

TEST(EditorInputSystem, PointerCaptureReplacesOnlyViewportHeldButtonGates) {
    for (const auto context : {InputContext::Viewport, InputContext::Panel}) {
        for (const bool gated : {false, true}) {
            for (const bool captured : {false, true}) {
                SCOPED_TRACE(static_cast<int>(context));
                SCOPED_TRACE(gated);
                SCOPED_TRACE(captured);
                ActionRegistry actions = MakeBasicRegistry();
                BindingRegistry bindings(actions);
                ASSERT_TRUE(bindings
                                .Bind({"duct.action.viewport.move_forward",
                                       context,
                                       {.kind = InputTriggerKind::Key,
                                        .key = platform::KeyCode::W,
                                        .hasHeldMouseButton = gated,
                                        .heldMouseButton = platform::MouseButton::Right}})
                                .IsOk());
                InputSystem system(actions, bindings);
                FakeInput fake;
                fake.PressKey(platform::KeyCode::W);
                ASSERT_FALSE(fake.input.IsMouseButtonDown(platform::MouseButton::Right));
                auto states = system.ResolveFrame({.input = fake.input,
                                                   .activeContexts = {&context, 1},
                                                   .viewportHovered = false,
                                                   .pointerCaptured = captured});
                ASSERT_TRUE(states.IsOk());
                const bool expected = !gated || (context == InputContext::Viewport && captured);
                ASSERT_EQ(states.Unwrap().size(), expected ? 1U : 0U);
                if (expected)
                    EXPECT_TRUE(states.Unwrap().front().held);
            }
        }
    }
}

// Axis action: axisValue set when wheel delta is non-zero.
TEST(EditorInputSystem, AxisActionWheelDelta) {
    ActionRegistry actions = MakeBasicRegistry();
    BindingRegistry bindings(actions);

    InputChord chord{.kind = InputTriggerKind::Axis,
                     .axisSource = InputAxisSource::MouseWheelY,
                     .hasHeldMouseButton = true,
                     .heldMouseButton = platform::MouseButton::Right};
    ASSERT_TRUE(
        bindings.Bind({"duct.action.viewport.adjust_speed", InputContext::Viewport, chord}).IsOk());

    InputSystem sys(actions, bindings);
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

    InputContext ctx = InputContext::Viewport;
    InputFrameDesc desc{.input = fake.input, .activeContexts = {&ctx, 1}, .viewportHovered = true};
    auto states = sys.ResolveFrame(desc);
    ASSERT_TRUE(states.IsOk());
    ASSERT_FALSE(states.Unwrap().empty());
    const auto& s = states.Unwrap()[0];
    EXPECT_EQ(s.kind, ActionKind::Axis);
    EXPECT_FLOAT_EQ(s.axisValue, 3.0f);
}

// Text capture suppresses non-TextEditing actions.
TEST(EditorInputSystem, TextCaptureSuppressesGlobalActions) {
    ActionRegistry actions = MakeBasicRegistry();
    BindingRegistry bindings(actions);

    InputChord chord{.kind = InputTriggerKind::Key,
                     .key = platform::KeyCode::Z,
                     .modifiers = ModifierFlag::Ctrl};
    ASSERT_TRUE(bindings.Bind({"duct.action.undo", InputContext::Global, chord}).IsOk());

    InputSystem sys(actions, bindings);
    FakeInput fake;
    fake.PressKeyWithModifiers(platform::KeyCode::Z, kCtrlModifiers, kRawSdlCtrlMask);

    InputContext ctx = InputContext::Global;
    InputFrameDesc desc{
        .input = fake.input, .activeContexts = {&ctx, 1}, .imguiWantsTextInput = true}; // capture!
    auto states = sys.ResolveFrame(desc);
    ASSERT_TRUE(states.IsOk());
    EXPECT_TRUE(states.Unwrap().empty()); // suppressed
}

// Viewport gate: Continuous chord with heldMouseButton does not fire when
// viewport is not hovered.
TEST(EditorInputSystem, ViewportGateBlockedWhenNotHovered) {
    ActionRegistry actions = MakeBasicRegistry();
    BindingRegistry bindings(actions);

    InputChord chord{.kind = InputTriggerKind::Key,
                     .key = platform::KeyCode::W,
                     .hasHeldMouseButton = true,
                     .heldMouseButton = platform::MouseButton::Right};
    ASSERT_TRUE(
        bindings.Bind({"duct.action.viewport.move_forward", InputContext::Viewport, chord}).IsOk());

    InputSystem sys(actions, bindings);
    FakeInput fake;
    fake.PressMouseButton(platform::MouseButton::Right);
    {
        platform::Event ev;
        ev.type = platform::EventType::KeyDown;
        ev.data.key.key = static_cast<std::int32_t>(platform::KeyCode::W);
        ev.data.key.mods = 0;
        fake.input.ApplyEvent(ev);
    }

    InputContext ctx = InputContext::Viewport;
    InputFrameDesc desc{
        .input = fake.input, .activeContexts = {&ctx, 1}, .viewportHovered = false}; // not hovered!
    auto states = sys.ResolveFrame(desc);
    ASSERT_TRUE(states.IsOk());
    EXPECT_TRUE(states.Unwrap().empty()); // blocked
}

// speed_boost: Continuous, trigger=LShift, gate=RMB; held when both are down.
TEST(EditorInputSystem, SpeedBoostHeldWhenShiftAndRmbDown) {
    ActionRegistry actions;
    ASSERT_TRUE(
        actions
            .Register({"duct.action.viewport.speed_boost", "Speed Boost", ActionKind::Continuous})
            .IsOk());
    BindingRegistry bindings(actions);

    // spec §5.2: trigger=LShift, gate=RMB, no modifiers.
    InputChord chord{.kind = InputTriggerKind::Key,
                     .key = platform::KeyCode::LShift,
                     .modifiers = ModifierFlag::None,
                     .hasHeldMouseButton = true,
                     .heldMouseButton = platform::MouseButton::Right};
    ASSERT_TRUE(
        bindings.Bind({"duct.action.viewport.speed_boost", InputContext::Viewport, chord}).IsOk());

    InputSystem sys(actions, bindings);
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

    InputContext ctx = InputContext::Viewport;
    InputFrameDesc desc{.input = fake.input, .activeContexts = {&ctx, 1}, .viewportHovered = true};
    auto states = sys.ResolveFrame(desc);
    ASSERT_TRUE(states.IsOk());
    ASSERT_FALSE(states.Unwrap().empty());
    EXPECT_TRUE(states.Unwrap()[0].held);
}

// Built-in registrations smoke test: all built-in actions can be found.
TEST(EditorBuiltinActions, AllActionsRegistered) {
    ActionRegistry actions;
    BindingRegistry bindings(actions);
    ASSERT_TRUE(RegisterBuiltinActionsAndBindings(actions, bindings).IsOk());

    // Spot-check a few stable names.
    EXPECT_TRUE(actions.Find("duct.action.save").IsOk());
    EXPECT_TRUE(actions.Find("duct.action.undo").IsOk());
    EXPECT_TRUE(actions.Find("duct.action.redo").IsOk());
    EXPECT_TRUE(actions.Find("duct.action.edit.delete").IsOk());
    EXPECT_TRUE(actions.Find("duct.action.interaction.cancel").IsOk());
    EXPECT_TRUE(actions.Find("duct.action.viewport.move_forward").IsOk());
    EXPECT_TRUE(actions.Find("duct.action.viewport.speed_boost").IsOk());
    EXPECT_TRUE(actions.Find("duct.action.viewport.adjust_speed").IsOk());
    EXPECT_TRUE(actions.Find("duct.action.tool.select").IsOk());
    EXPECT_TRUE(actions.Find("duct.action.tool.create").IsOk());
    EXPECT_TRUE(actions.Find("duct.action.tool.scale").IsOk());
}

TEST(EditorBuiltinActions, CreateShortcutBindsShiftCOnlyToWorkspace) {
    ActionRegistry actions;
    BindingRegistry bindings(actions);
    ASSERT_TRUE(RegisterBuiltinActionsAndBindings(actions, bindings).IsOk());

    InputChord shiftC;
    shiftC.kind = InputTriggerKind::Key;
    shiftC.key = platform::KeyCode::C;
    shiftC.modifiers = ModifierFlag::Shift;

    auto workspace = bindings.Resolve(InputContext::Workspace, shiftC);
    ASSERT_TRUE(workspace.has_value());
    auto create = actions.Find("duct.action.tool.create");
    ASSERT_TRUE(create.IsOk());
    EXPECT_EQ(workspace->value, create.Unwrap().value);

    auto gizmo = bindings.Resolve(InputContext::Gizmo, shiftC);
    EXPECT_FALSE(gizmo.has_value());

    auto panel = bindings.Resolve(InputContext::Panel, shiftC);
    EXPECT_FALSE(panel.has_value());

    shiftC.modifiers = ModifierFlag::None;
    auto bareC = bindings.Resolve(InputContext::Workspace, shiftC);
    EXPECT_FALSE(bareC.has_value());
}

TEST(EditorBuiltinActions, FrameShortcutsBindBareKeysOnlyToWorkspace) {
    ActionRegistry actions;
    BindingRegistry bindings(actions);
    ASSERT_TRUE(RegisterBuiltinActionsAndBindings(actions, bindings).IsOk());
    InputSystem inputSystem(actions, bindings);
    const std::array contexts{InputContext::Panel, InputContext::Workspace};
    for (const auto [key, name] :
         {std::pair{platform::KeyCode::F, "duct.action.view.frame_selected"},
          std::pair{platform::KeyCode::Home, "duct.action.view.frame_all"}}) {
        InputChord chord;
        chord.kind = InputTriggerKind::Key;
        chord.key = key;
        const auto binding = bindings.Resolve(InputContext::Workspace, chord);
        ASSERT_TRUE(binding.has_value());
        const auto action = actions.Find(name);
        ASSERT_TRUE(action.IsOk());
        EXPECT_EQ(binding->value, action.Unwrap().value);
        const auto formatted = FormatChord(chord);
        ASSERT_TRUE(formatted.IsOk());
        EXPECT_EQ(formatted.Unwrap(), key == platform::KeyCode::F ? "F" : "Home");
        EXPECT_FALSE(bindings.Resolve(InputContext::Panel, chord).has_value());
        EXPECT_FALSE(bindings.Resolve(InputContext::Viewport, chord).has_value());
        platform::Event event;
        event.type = platform::EventType::KeyDown;
        event.data.key.key = static_cast<std::int32_t>(key);
        const auto routed =
            inputSystem.ResolveTriggerEvent({.event = event, .activeContexts = contexts});
        ASSERT_TRUE(routed.IsOk());
        EXPECT_TRUE(routed.Unwrap().claimed);
        EXPECT_EQ(routed.Unwrap().context, InputContext::Workspace);
        EXPECT_EQ(routed.Unwrap().pressedAction, action.Unwrap());
    }
}

TEST(EditorBuiltinActions, ShiftADoesNotBindCreate) {
    ActionRegistry actions;
    BindingRegistry bindings(actions);
    ASSERT_TRUE(RegisterBuiltinActionsAndBindings(actions, bindings).IsOk());

    InputChord shiftA;
    shiftA.kind = InputTriggerKind::Key;
    shiftA.key = platform::KeyCode::A;
    shiftA.modifiers = ModifierFlag::Shift;

    auto workspace = bindings.Resolve(InputContext::Workspace, shiftA);
    EXPECT_FALSE(workspace.has_value());

    auto gizmo = bindings.Resolve(InputContext::Gizmo, shiftA);
    EXPECT_FALSE(gizmo.has_value());
}

TEST(EditorBuiltinActions, ToolShortcutsBindToWorkspace) {
    ActionRegistry actions;
    BindingRegistry bindings(actions);
    ASSERT_TRUE(RegisterBuiltinActionsAndBindings(actions, bindings).IsOk());

    InputChord chord;
    chord.kind = InputTriggerKind::Key;
    chord.key = platform::KeyCode::W;

    auto workspace = bindings.Resolve(InputContext::Workspace, chord);
    ASSERT_TRUE(workspace.has_value());
    auto translate = actions.Find("duct.action.tool.translate");
    ASSERT_TRUE(translate.IsOk());
    EXPECT_EQ(workspace->value, translate.Unwrap().value);

    auto gizmo = bindings.Resolve(InputContext::Gizmo, chord);
    EXPECT_FALSE(gizmo.has_value());

    auto panel = bindings.Resolve(InputContext::Panel, chord);
    EXPECT_FALSE(panel.has_value());

    InputChord q;
    q.kind = InputTriggerKind::Key;
    q.key = platform::KeyCode::Q;
    auto workspaceQ = bindings.Resolve(InputContext::Workspace, q);
    ASSERT_TRUE(workspaceQ.has_value());
    auto select = actions.Find("duct.action.tool.select");
    ASSERT_TRUE(select.IsOk());
    EXPECT_EQ(workspaceQ->value, select.Unwrap().value);
}

TEST(EditorBuiltinActions, TriggerEventsRequireExactModifiersAndKnownProductChords) {
    ActionRegistry actions;
    BindingRegistry bindings(actions);
    ASSERT_TRUE(RegisterBuiltinActionsAndBindings(actions, bindings).IsOk());
    InputSystem inputSystem(actions, bindings);
    constexpr std::array contexts{InputContext::Panel, InputContext::Workspace,
                                  InputContext::Global};

    const auto resolve = [&](platform::KeyCode key, platform::KeyModifierFlags modifiers = {}) {
        platform::Event event;
        event.type = platform::EventType::KeyDown;
        event.data.key.key = static_cast<std::int32_t>(key);
        event.data.key.modifiers = modifiers;
        return inputSystem.ResolveTriggerEvent({.event = event, .activeContexts = contexts});
    };

    auto save = resolve(platform::KeyCode::S, kCtrlModifiers);
    ASSERT_TRUE(save.IsOk());
    EXPECT_TRUE(save.Unwrap().claimed);
    auto saveWithShift =
        resolve(platform::KeyCode::S, kCtrlModifiers | platform::KeyModifier::Shift);
    ASSERT_TRUE(saveWithShift.IsOk());
    EXPECT_FALSE(saveWithShift.Unwrap().claimed);

    auto deleteKey = resolve(platform::KeyCode::Delete);
    ASSERT_TRUE(deleteKey.IsOk());
    EXPECT_TRUE(deleteKey.Unwrap().claimed);
    auto controlDelete = resolve(platform::KeyCode::Delete, kCtrlModifiers);
    ASSERT_TRUE(controlDelete.IsOk());
    EXPECT_FALSE(controlDelete.Unwrap().claimed);

    auto cancel = resolve(platform::KeyCode::Escape);
    ASSERT_TRUE(cancel.IsOk());
    EXPECT_TRUE(cancel.Unwrap().claimed);
    EXPECT_EQ(cancel.Unwrap().context, InputContext::Global);
    auto shiftCancel = resolve(platform::KeyCode::Escape, kShiftModifiers);
    ASSERT_TRUE(shiftCancel.IsOk());
    EXPECT_FALSE(shiftCancel.Unwrap().claimed);

    auto create = resolve(platform::KeyCode::C, kShiftModifiers);
    ASSERT_TRUE(create.IsOk());
    EXPECT_TRUE(create.Unwrap().claimed);
    auto createWithCtrl =
        resolve(platform::KeyCode::C, kShiftModifiers | platform::KeyModifier::Ctrl);
    ASSERT_TRUE(createWithCtrl.IsOk());
    EXPECT_FALSE(createWithCtrl.Unwrap().claimed);

    EXPECT_FALSE(resolve(platform::KeyCode::A, kShiftModifiers).Unwrap().claimed);
    EXPECT_FALSE(resolve(platform::KeyCode::T).Unwrap().claimed);
    EXPECT_FALSE(resolve(kInsertKey).Unwrap().claimed);
}

TEST(EditorBuiltinActions, TextEditingOnlyExposesSaveProductCommand) {
    ActionRegistry actions;
    BindingRegistry bindings(actions);
    ASSERT_TRUE(RegisterBuiltinActionsAndBindings(actions, bindings).IsOk());
    InputSystem inputSystem(actions, bindings);
    const InputContext context = InputContext::TextEditing;

    const auto resolve = [&](platform::KeyCode key, platform::KeyModifierFlags modifiers = {}) {
        platform::Event event;
        event.type = platform::EventType::KeyDown;
        event.data.key.key = static_cast<std::int32_t>(key);
        event.data.key.modifiers = modifiers;
        return inputSystem.ResolveTriggerEvent({.event = event, .activeContexts = {&context, 1}})
            .Unwrap();
    };

    EXPECT_TRUE(resolve(platform::KeyCode::S, kCtrlModifiers).claimed);
    EXPECT_FALSE(resolve(platform::KeyCode::Z, kCtrlModifiers).claimed);
    EXPECT_FALSE(resolve(platform::KeyCode::Y, kCtrlModifiers).claimed);
    EXPECT_FALSE(resolve(platform::KeyCode::Delete).claimed);
    EXPECT_FALSE(resolve(platform::KeyCode::Escape).claimed);
    EXPECT_FALSE(resolve(platform::KeyCode::Q).claimed);
    EXPECT_FALSE(resolve(platform::KeyCode::C, kShiftModifiers).claimed);
}

TEST(EditorBuiltinActions, RegisterTwiceFails) {
    ActionRegistry actions;
    BindingRegistry bindings(actions);
    ASSERT_TRUE(RegisterBuiltinActionsAndBindings(actions, bindings).IsOk());
    // Second call should fail because names are already registered.
    EXPECT_TRUE(RegisterBuiltinActionsAndBindings(actions, bindings).IsErr());
}

struct SelectionShortcut {
    platform::KeyCode key;
    ModifierFlag modifier;
    std::string_view action;
};
class SelectionShortcutTest : public ::testing::TestWithParam<SelectionShortcut> {};

TEST_P(SelectionShortcutTest, ResolvesWorkspaceActionWithoutConflict) {
    ActionRegistry actions;
    BindingRegistry bindings(actions);
    ASSERT_TRUE(RegisterBuiltinActionsAndBindings(actions, bindings).IsOk());
    const InputChord chord{
        .kind = InputTriggerKind::Key, .key = GetParam().key, .modifiers = GetParam().modifier};
    const auto action = bindings.Resolve(InputContext::Workspace, chord);
    ASSERT_TRUE(action.has_value());
    const auto expected = actions.Find(GetParam().action);
    ASSERT_TRUE(expected.IsOk());
    EXPECT_EQ(*action, expected.Unwrap());
}

INSTANTIATE_TEST_SUITE_P(
    Selection, SelectionShortcutTest,
    ::testing::Values(
        SelectionShortcut{platform::KeyCode::A, ModifierFlag::Ctrl, "duct.action.edit.select_all"},
        SelectionShortcut{platform::KeyCode::A, ModifierFlag::Alt, "duct.action.edit.deselect_all"},
        SelectionShortcut{platform::KeyCode::I, ModifierFlag::Ctrl,
                          "duct.action.edit.invert_selection"},
        SelectionShortcut{platform::KeyCode::H, ModifierFlag::None, "duct.action.object.hide"},
        SelectionShortcut{platform::KeyCode::H, ModifierFlag::Alt, "duct.action.object.unhide_all"},
        SelectionShortcut{platform::KeyCode::Slash, ModifierFlag::None,
                          "duct.action.object.isolate"}));

TEST(EditorInputSystem, TextEditingCaptureDoesNotResolveSelectAllTrigger) {
    ActionRegistry actions;
    BindingRegistry bindings(actions);
    ASSERT_TRUE(RegisterBuiltinActionsAndBindings(actions, bindings).IsOk());
    InputSystem system(actions, bindings);
    platform::Event event;
    event.type = platform::EventType::KeyDown;
    event.data.key.key = static_cast<std::int32_t>(platform::KeyCode::A);
    event.data.key.modifiers = kCtrlModifiers;
    const std::array contexts{InputContext::TextEditing};
    const auto result = system.ResolveTriggerEvent({.event = event, .activeContexts = contexts});
    ASSERT_TRUE(result.IsOk());
    EXPECT_FALSE(result.Unwrap().claimed);
    EXPECT_FALSE(result.Unwrap().pressedAction.has_value());
}

TEST(EditorBuiltinActions, SceneCreationChordCoexistsWithPanelFolderCreationAndWorkspaceImport) {
    ActionRegistry actions;
    BindingRegistry bindings(actions);
    ASSERT_TRUE(RegisterBuiltinActionsAndBindings(actions, bindings).IsOk());
    const InputChord create{.kind = InputTriggerKind::Key,
                            .key = platform::KeyCode::N,
                            .modifiers = ModifierFlag::Ctrl | ModifierFlag::Shift};
    const auto workspace = bindings.Resolve(InputContext::Workspace, create);
    const auto panel = bindings.Resolve(InputContext::Panel, create);
    ASSERT_TRUE(workspace.has_value());
    ASSERT_TRUE(panel.has_value());
    EXPECT_EQ(*workspace, actions.Find("duct.action.create.empty").Unwrap());
    EXPECT_EQ(*panel, actions.Find("duct.action.folder.create").Unwrap());
    auto import = create;
    import.key = platform::KeyCode::I;
    const auto importAction = bindings.Resolve(InputContext::Workspace, import);
    ASSERT_TRUE(importAction.has_value());
    EXPECT_EQ(*importAction, actions.Find("duct.action.file.import_asset").Unwrap());
}

} // namespace
