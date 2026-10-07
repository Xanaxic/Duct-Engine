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
    REG(kDeleteAction, "Delete", K::Trigger);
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

#define BIND(name, ctx, chord)                                                                     \
    do {                                                                                           \
        auto _res = BindChord(bindings, name, ctx, chord);                                         \
        if (_res.IsErr())                                                                          \
            return _res;                                                                           \
    } while (false)

    struct TriggerBinding {
        std::string_view action;
        CTX context;
        KC key;
        ModifierFlag modifiers;
    };
    const TriggerBinding triggerBindings[]{
        {kRenameAction, CTX::Panel, KC::F2, F::None},
        {"duct.action.folder.open", CTX::Panel, KC::Return, F::None},
        {"duct.action.folder.parent", CTX::Panel, KC::Backspace, F::None},
        {"duct.action.folder.create", CTX::Panel, KC::N, F::Ctrl | F::Shift},
        {"duct.action.save", CTX::Global, KC::S, F::Ctrl},
        {"duct.action.save", CTX::TextEditing, KC::S, F::Ctrl},
        {"duct.action.undo", CTX::Global, KC::Z, F::Ctrl},
        {"duct.action.redo", CTX::Global, KC::Y, F::Ctrl},
        {kDeleteAction, CTX::Workspace, KC::Delete, F::None},
        {"duct.action.interaction.cancel", CTX::Global, KC::Escape, F::None},
        {"duct.action.interaction.cancel", CTX::Viewport, KC::Escape, F::None},
        {"duct.action.interaction.cancel", CTX::Modal, KC::Escape, F::None},
        {"duct.action.edit.select_all", CTX::Workspace, KC::A, F::Ctrl},
        {"duct.action.edit.deselect_all", CTX::Workspace, KC::A, F::Alt},
        {"duct.action.edit.invert_selection", CTX::Workspace, KC::I, F::Ctrl},
        {"duct.action.view.frame_selected", CTX::Workspace, KC::F, F::None},
        {"duct.action.view.frame_all", CTX::Workspace, KC::Home, F::None},
        {"duct.action.object.hide", CTX::Workspace, KC::H, F::None},
        {"duct.action.object.unhide_all", CTX::Workspace, KC::H, F::Alt},
        {"duct.action.object.isolate", CTX::Workspace, KC::Slash, F::None},
        {kImportAssetAction, CTX::Workspace, KC::I, F::Ctrl | F::Shift},
        // Workspace Q/W/E/R and Shift+C differ from RMB-gated Viewport navigation chords.
        {"duct.action.tool.select", CTX::Workspace, KC::Q, F::None},
        {"duct.action.tool.create", CTX::Workspace, KC::C, F::Shift},
        {"duct.action.tool.translate", CTX::Workspace, KC::W, F::None},
        {"duct.action.tool.rotate", CTX::Workspace, KC::E, F::None},
        {"duct.action.tool.scale", CTX::Workspace, KC::R, F::None},
        {kCopyAction, CTX::Workspace, KC::C, F::Ctrl},
        {kCutAction, CTX::Workspace, KC::X, F::Ctrl},
        {kPasteAction, CTX::Workspace, KC::V, F::Ctrl},
        {kDuplicateAction, CTX::Workspace, KC::D, F::Ctrl},
        {"duct.action.object.reset_position", CTX::Workspace, KC::W, F::Alt},
        {"duct.action.object.reset_rotation", CTX::Workspace, KC::E, F::Alt},
        {"duct.action.object.reset_scale", CTX::Workspace, KC::R, F::Alt},
        {"duct.action.object.set_parent", CTX::Workspace, KC::P, F::None},
        {"duct.action.object.clear_parent", CTX::Workspace, KC::P, F::Alt},
        {"duct.action.create.empty", CTX::Workspace, KC::N, F::Ctrl | F::Shift},
        {"duct.action.create.empty_child", CTX::Workspace, KC::N, F::Alt | F::Shift},
    };
    for (const auto& binding : triggerBindings) {
        InputChord chord;
        chord.kind = InputTriggerKind::Key;
        chord.key = binding.key;
        chord.modifiers = binding.modifiers;
        BIND(binding.action, binding.context, chord);
    }

    {
        InputChord c;
        c.kind = InputTriggerKind::MouseButton;
        c.mouseButton = kViewportNavigationButton;
        BIND("duct.action.viewport.navigate", CTX::Viewport, c);
    }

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

    {
        InputChord c;
        c.kind = InputTriggerKind::Key;
        c.key = KC::LShift;
        c.modifiers = F::None;
        c.hasHeldMouseButton = true;
        c.heldMouseButton = kViewportNavigationButton;
        BIND("duct.action.viewport.speed_boost", CTX::Viewport, c);
    }

    {
        InputChord c;
        c.kind = InputTriggerKind::Axis;
        c.axisSource = InputAxisSource::MouseWheelY;
        c.hasHeldMouseButton = true;
        c.heldMouseButton = kViewportNavigationButton;
        BIND("duct.action.viewport.adjust_speed", CTX::Viewport, c);
    }

#undef BIND

    return Result<void>::Ok();
}

} // namespace duct::editor_framework
