#include "engine/ui/editor_framework/editor_builtin_actions.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/platform/input.h"
#include "engine/ui/editor_framework/editor_action_registry.h"
#include "engine/ui/editor_framework/editor_binding_registry.h"
#include "engine/ui/editor_framework/editor_input_chord.h"

namespace duct::editor_framework {

namespace {

[[nodiscard]] auto RegAction(ActionRegistry& r, std::string_view name, std::string_view display,
                             ActionKind kind) -> Result<void> {
    auto res = r.Register(ActionDesc{name, display, kind});
    if (res.IsErr()) {
        return duct::PropagateError(std::move(res).TakeError(), "RegisterBuiltinActions");
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto BindChord(BindingRegistry& b, std::string_view name, InputContext ctx,
                             InputChord chord) -> Result<void> {
    ActionBindingDesc desc;
    desc.actionName = name;
    desc.context = ctx;
    desc.chord = chord;
    DUCT_TRY(b.Bind(desc), "RegisterBuiltinBindings");
    return Result<void>::Ok();
}

} // namespace

auto RegisterBuiltinActionsAndBindings(ActionRegistry& actions, BindingRegistry& bindings)
    -> Result<void> {
    using K = ActionKind;
    using KC = platform::KeyCode;
    using CTX = InputContext;
    using F = ModifierFlag;

    // Register action names before binding chords so invalid bindings fail explicitly.

#define REG(name, display, kind)                                                                   \
    do {                                                                                           \
        auto _res = RegAction(actions, name, display, kind);                                       \
        if (_res.IsErr())                                                                          \
            return _res;                                                                           \
    } while (false)

    REG("duct.action.save", "Save", K::Trigger);
    REG(kImportAssetAction, "Import Asset", K::Trigger);
    REG("duct.action.undo", "Undo", K::Trigger);
    REG("duct.action.redo", "Redo", K::Trigger);
    REG("duct.action.edit.select_all", "Select All", K::Trigger);
    REG("duct.action.edit.deselect_all", "Deselect All", K::Trigger);
    REG("duct.action.edit.invert_selection", "Invert Selection", K::Trigger);
    REG("duct.action.edit.delete", "Delete", K::Trigger);
    REG(kCopyAction, "Copy", K::Trigger);
    REG(kCutAction, "Cut", K::Trigger);
    REG(kPasteAction, "Paste", K::Trigger);
    REG(kDuplicateAction, "Duplicate", K::Trigger);
    REG("duct.action.view.frame_selected", "Frame Selected", K::Trigger);
    REG("duct.action.view.frame_all", "Frame All", K::Trigger);
    REG("duct.action.object.hide", "Hide", K::Trigger);
    REG("duct.action.object.unhide_all", "Unhide All", K::Trigger);
    REG("duct.action.object.isolate", "Isolate", K::Trigger);
    REG(kRenameAction, "Rename", K::Trigger);
    REG("duct.action.folder.create", "New Folder", K::Trigger);
    REG("duct.action.folder.open", "Open Folder", K::Trigger);
    REG("duct.action.folder.parent", "Parent Folder", K::Trigger);
    REG("duct.action.interaction.cancel", "Cancel Interaction", K::Trigger);

    REG("duct.action.object.reset_position", "Reset Position", K::Trigger);
    REG("duct.action.object.reset_rotation", "Reset Rotation", K::Trigger);
    REG("duct.action.object.reset_scale", "Reset Scale", K::Trigger);
    REG("duct.action.object.set_parent", "Set Parent", K::Trigger);
    REG("duct.action.object.clear_parent", "Clear Parent", K::Trigger);
    REG("duct.action.create.empty", "Empty Entity", K::Trigger);
    REG("duct.action.create.empty_child", "Empty Child", K::Trigger);

    REG("duct.action.viewport.navigate", "Viewport Navigate", K::Continuous);
    REG("duct.action.viewport.move_forward", "Move Forward", K::Continuous);
    REG("duct.action.viewport.move_backward", "Move Backward", K::Continuous);
    REG("duct.action.viewport.move_left", "Move Left", K::Continuous);
    REG("duct.action.viewport.move_right", "Move Right", K::Continuous);
    REG("duct.action.viewport.move_up", "Move Up", K::Continuous);
    REG("duct.action.viewport.move_down", "Move Down", K::Continuous);
    REG("duct.action.viewport.speed_boost", "Speed Boost", K::Continuous);
    REG("duct.action.viewport.adjust_speed", "Adjust Speed", K::Axis);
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

    {
        InputChord chord;
        chord.kind = InputTriggerKind::Key;
        chord.key = KC::F2;
        BIND(kRenameAction, CTX::Panel, chord);
        chord.key = KC::Return;
        BIND("duct.action.folder.open", CTX::Panel, chord);
        chord.key = KC::Backspace;
        BIND("duct.action.folder.parent", CTX::Panel, chord);
        chord.key = KC::N;
        chord.modifiers = F::Ctrl | F::Shift;
        BIND("duct.action.folder.create", CTX::Panel, chord);
    }
    // Global bindings (each chord built inline as a local var).
    {
        InputChord c;
        c.kind = InputTriggerKind::Key;
        c.key = KC::S;
        c.modifiers = F::Ctrl;
        BIND("duct.action.save", CTX::Global, c);
        BIND("duct.action.save", CTX::TextEditing, c);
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
    {
        InputChord c;
        c.kind = InputTriggerKind::Key;
        c.key = KC::Delete;
        BIND("duct.action.edit.delete", CTX::Workspace, c);
    }
    {
        InputChord c;
        c.kind = InputTriggerKind::Key;
        c.key = KC::Escape;
        BIND("duct.action.interaction.cancel", CTX::Global, c);
        BIND("duct.action.interaction.cancel", CTX::Viewport, c);
        BIND("duct.action.interaction.cancel", CTX::Modal, c);
    }

    {
        InputChord chord;
        chord.kind = InputTriggerKind::Key;
        chord.key = KC::A;
        chord.modifiers = F::Ctrl;
        BIND("duct.action.edit.select_all", CTX::Workspace, chord);
        chord.modifiers = F::Alt;
        BIND("duct.action.edit.deselect_all", CTX::Workspace, chord);
        chord.key = KC::I;
        chord.modifiers = F::Ctrl;
        BIND("duct.action.edit.invert_selection", CTX::Workspace, chord);
    }

    {
        InputChord chord;
        chord.kind = InputTriggerKind::Key;
        chord.key = KC::F;
        BIND("duct.action.view.frame_selected", CTX::Workspace, chord);
        chord.key = KC::Home;
        BIND("duct.action.view.frame_all", CTX::Workspace, chord);
    }

    {
        InputChord chord;
        chord.kind = InputTriggerKind::Key;
        chord.key = KC::H;
        BIND("duct.action.object.hide", CTX::Workspace, chord);
        chord.modifiers = F::Alt;
        BIND("duct.action.object.unhide_all", CTX::Workspace, chord);
        chord.key = KC::Slash;
        chord.modifiers = F::None;
        BIND("duct.action.object.isolate", CTX::Workspace, chord);
    }

    // Viewport — navigate: trigger = RMB press (no additional key, no gate).
    {
        InputChord c;
        c.kind = InputTriggerKind::MouseButton;
        c.mouseButton = kViewportNavigationButton;
        BIND("duct.action.viewport.navigate", CTX::Viewport, c);
    }

    // Helper: build a Viewport chord with RMB gate + key trigger.
    const auto rmbKey = [&](KC key) -> InputChord {
        InputChord c;
        c.kind = InputTriggerKind::Key;
        c.key = key;
        c.hasHeldMouseButton = true;
        c.heldMouseButton = kViewportNavigationButton;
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
        c.heldMouseButton = kViewportNavigationButton;
        BIND("duct.action.viewport.speed_boost", CTX::Viewport, c);
    }

    // adjust_speed: Axis (WheelY), gate=RMB.
    {
        InputChord c;
        c.kind = InputTriggerKind::Axis;
        c.axisSource = InputAxisSource::MouseWheelY;
        c.hasHeldMouseButton = true;
        c.heldMouseButton = kViewportNavigationButton;
        BIND("duct.action.viewport.adjust_speed", CTX::Viewport, c);
    }

    {
        InputChord chord;
        chord.kind = InputTriggerKind::Key;
        chord.key = KC::I;
        chord.modifiers = F::Ctrl | F::Shift;
        BIND(kImportAssetAction, CTX::Workspace, chord);
    }

    // Toolbox / Tool Station tool switching lives on Workspace. Bare Q/W/E/R and
    // Shift+C are different chords from RMB-gated Viewport navigation inputs.
    {
        InputChord c;
        c.kind = InputTriggerKind::Key;
        c.key = KC::Q;
        BIND("duct.action.tool.select", CTX::Workspace, c);
    }
    {
        InputChord c;
        c.kind = InputTriggerKind::Key;
        c.key = KC::C;
        c.modifiers = F::Shift;
        BIND("duct.action.tool.create", CTX::Workspace, c);
    }
    {
        InputChord c;
        c.kind = InputTriggerKind::Key;
        c.key = KC::W;
        BIND("duct.action.tool.translate", CTX::Workspace, c);
    }
    {
        InputChord c;
        c.kind = InputTriggerKind::Key;
        c.key = KC::E;
        BIND("duct.action.tool.rotate", CTX::Workspace, c);
    }
    {
        InputChord c;
        c.kind = InputTriggerKind::Key;
        c.key = KC::R;
        BIND("duct.action.tool.scale", CTX::Workspace, c);
    }

    struct SceneBinding {
        std::string_view action;
        KC key;
        ModifierFlag modifiers;
    };
    const SceneBinding sceneBindings[]{
        {kCopyAction, KC::C, F::Ctrl},
        {kCutAction, KC::X, F::Ctrl},
        {kPasteAction, KC::V, F::Ctrl},
        {kDuplicateAction, KC::D, F::Ctrl},
        {"duct.action.object.reset_position", KC::W, F::Alt},
        {"duct.action.object.reset_rotation", KC::E, F::Alt},
        {"duct.action.object.reset_scale", KC::R, F::Alt},
        {"duct.action.object.set_parent", KC::P, F::None},
        {"duct.action.object.clear_parent", KC::P, F::Alt},
        {"duct.action.create.empty", KC::N, F::Ctrl | F::Shift},
        {"duct.action.create.empty_child", KC::N, F::Alt | F::Shift},
    };
    for (const auto& binding : sceneBindings) {
        InputChord chord;
        chord.kind = InputTriggerKind::Key;
        chord.key = binding.key;
        chord.modifiers = binding.modifiers;
        BIND(binding.action, CTX::Workspace, chord);
    }

#undef BIND

    return Result<void>::Ok();
}

} // namespace duct::editor_framework
