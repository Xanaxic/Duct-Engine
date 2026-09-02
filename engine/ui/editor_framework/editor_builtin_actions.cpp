#include "engine/ui/editor_framework/editor_builtin_actions.h"

#include "engine/core/error/error_code.h"
#include "engine/platform/input.h"
#include "engine/ui/editor_framework/editor_action_registry.h"
#include "engine/ui/editor_framework/editor_binding_registry.h"
#include "engine/ui/editor_framework/editor_input_chord.h"

namespace duct::editor_framework {

namespace {

[[nodiscard]] auto RegAction(EditorActionRegistry& r, std::string_view name,
                             std::string_view display, EditorActionKind kind) -> Result<void> {
    auto res = r.Register(EditorActionDesc{name, display, kind});
    if (res.IsErr()) {
        return duct::PropagateError(std::move(res).TakeError(), "RegisterBuiltinActions");
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto BindChord(EditorBindingRegistry& b, std::string_view name,
                             EditorInputContext ctx, InputChord chord) -> Result<void> {
    EditorActionBindingDesc desc;
    desc.actionName = name;
    desc.context = ctx;
    desc.chord = chord;
    auto res = b.Bind(desc);
    if (res.IsErr()) {
        return duct::PropagateError(std::move(res).TakeError(), "RegisterBuiltinBindings");
    }
    return Result<void>::Ok();
}

} // namespace

auto RegisterBuiltinActionsAndBindings(EditorActionRegistry& actions,
                                       EditorBindingRegistry& bindings) -> Result<void> {
    using K = EditorActionKind;
    using KC = platform::KeyCode;
    using MB = platform::MouseButton;
    using CTX = EditorInputContext;
    using F = EditorModifierFlag;

    // Register action names before binding chords so invalid bindings fail explicitly.

#define REG(name, display, kind)                                                                   \
    do {                                                                                           \
        auto _res = RegAction(actions, name, display, kind);                                       \
        if (_res.IsErr())                                                                          \
            return _res;                                                                           \
    } while (false)

    REG("duct.action.save", "Save", K::Trigger);
    REG("duct.action.undo", "Undo", K::Trigger);
    REG("duct.action.redo", "Redo", K::Trigger);

    REG("duct.action.viewport.navigate", "Viewport Navigate", K::Continuous);
    REG("duct.action.viewport.move_forward", "Move Forward", K::Continuous);
    REG("duct.action.viewport.move_backward", "Move Backward", K::Continuous);
    REG("duct.action.viewport.move_left", "Move Left", K::Continuous);
    REG("duct.action.viewport.move_right", "Move Right", K::Continuous);
    REG("duct.action.viewport.move_up", "Move Up", K::Continuous);
    REG("duct.action.viewport.move_down", "Move Down", K::Continuous);
    REG("duct.action.viewport.speed_boost", "Speed Boost", K::Continuous);
    REG("duct.action.viewport.adjust_speed", "Adjust Speed", K::Axis);
    REG("duct.action.viewport.focus_selection", "Focus Selection", K::Trigger);

    REG("duct.action.tool.select", "Select Tool", K::Trigger);
    REG("duct.action.tool.create", "Create Tool", K::Trigger);
    REG("duct.action.tool.translate", "Translate Tool", K::Trigger);
    REG("duct.action.tool.rotate", "Rotate Tool", K::Trigger);
    REG("duct.action.tool.scale", "Scale Tool", K::Trigger);

#undef REG

    // Bind default input chords after the action registry is complete.

#define BIND(name, ctx, chord)                                                                     \
    do {                                                                                           \
        auto _res = BindChord(bindings, name, ctx, chord);                                         \
        if (_res.IsErr())                                                                          \
            return _res;                                                                           \
    } while (false)

    // Global bindings (each chord built inline as a local var).
    {
        InputChord c;
        c.kind = InputTriggerKind::Key;
        c.key = KC::S;
        c.modifiers = F::Ctrl;
        BIND("duct.action.save", CTX::Global, c);
    }
    {
        InputChord c;
        c.kind = InputTriggerKind::Key;
        c.key = KC::Z;
        c.modifiers = F::Ctrl;
        BIND("duct.action.undo", CTX::Global, c);
    }
    {
        InputChord c;
        c.kind = InputTriggerKind::Key;
        c.key = KC::Y;
        c.modifiers = F::Ctrl;
        BIND("duct.action.redo", CTX::Global, c);
    }

    // Viewport — navigate: trigger = RMB press (no additional key, no gate).
    {
        InputChord c;
        c.kind = InputTriggerKind::MouseButton;
        c.mouseButton = MB::Right;
        BIND("duct.action.viewport.navigate", CTX::Viewport, c);
    }

    // Helper: build a Viewport chord with RMB gate + key trigger.
    const auto rmbKey = [&](KC key) -> InputChord {
        InputChord c;
        c.kind = InputTriggerKind::Key;
        c.key = key;
        c.hasHeldMouseButton = true;
        c.heldMouseButton = MB::Right;
        return c;
    };

    BIND("duct.action.viewport.move_forward", CTX::Viewport, rmbKey(KC::W));
    BIND("duct.action.viewport.move_backward", CTX::Viewport, rmbKey(KC::S));
    BIND("duct.action.viewport.move_left", CTX::Viewport, rmbKey(KC::A));
    BIND("duct.action.viewport.move_right", CTX::Viewport, rmbKey(KC::D));
    BIND("duct.action.viewport.move_down", CTX::Viewport, rmbKey(KC::Q));
    BIND("duct.action.viewport.move_up", CTX::Viewport, rmbKey(KC::E));

    // speed_boost: spec §5.2 — Continuous, trigger=LShift, gate=RMB.
    {
        InputChord c;
        c.kind = InputTriggerKind::Key;
        c.key = KC::LShift;
        c.modifiers = F::None;
        c.hasHeldMouseButton = true;
        c.heldMouseButton = MB::Right;
        BIND("duct.action.viewport.speed_boost", CTX::Viewport, c);
    }

    // adjust_speed: Axis (WheelY), gate=RMB.
    {
        InputChord c;
        c.kind = InputTriggerKind::Axis;
        c.axisSource = InputAxisSource::MouseWheelY;
        c.hasHeldMouseButton = true;
        c.heldMouseButton = MB::Right;
        BIND("duct.action.viewport.adjust_speed", CTX::Viewport, c);
    }

    // focus_selection: F key, no gate, Viewport context.
    {
        InputChord c;
        c.kind = InputTriggerKind::Key;
        c.key = KC::F;
        BIND("duct.action.viewport.focus_selection", CTX::Viewport, c);
    }

    // Tool shortcuts bind to Gizmo so RMB capture {Viewport, Global} and unfocused
    // {Panel, Global} cannot light them. Bare Q/W/E/R and Shift+A are different chords from
    // navigation inputs.
    {
        InputChord c;
        c.kind = InputTriggerKind::Key;
        c.key = KC::Q;
        BIND("duct.action.tool.select", CTX::Gizmo, c);
    }
    {
        InputChord c;
        c.kind = InputTriggerKind::Key;
        c.key = KC::A;
        c.modifiers = F::Shift;
        BIND("duct.action.tool.create", CTX::Gizmo, c);
    }
    {
        InputChord c;
        c.kind = InputTriggerKind::Key;
        c.key = KC::W;
        BIND("duct.action.tool.translate", CTX::Gizmo, c);
    }
    {
        InputChord c;
        c.kind = InputTriggerKind::Key;
        c.key = KC::E;
        BIND("duct.action.tool.rotate", CTX::Gizmo, c);
    }
    {
        InputChord c;
        c.kind = InputTriggerKind::Key;
        c.key = KC::R;
        BIND("duct.action.tool.scale", CTX::Gizmo, c);
    }

#undef BIND

    return Result<void>::Ok();
}

} // namespace duct::editor_framework
