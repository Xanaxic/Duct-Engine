#include "engine/ui/editor_framework/editor_input_system.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"

#include <algorithm>
#include <optional>

namespace duct::editor_framework {

namespace {

[[nodiscard]] auto ToEditorModifiers(platform::KeyModifierFlags modifiers) noexcept
    -> EditorModifierFlag {
    using EditorFlag = EditorModifierFlag;
    using PlatformFlag = platform::KeyModifier;
    auto result = EditorFlag::None;
    if (modifiers.Has(PlatformFlag::Ctrl)) {
        result = result | EditorFlag::Ctrl;
    }
    if (modifiers.Has(PlatformFlag::Shift)) {
        result = result | EditorFlag::Shift;
    }
    if (modifiers.Has(PlatformFlag::Alt)) {
        result = result | EditorFlag::Alt;
    }
    if (modifiers.Has(PlatformFlag::Gui)) {
        result = result | EditorFlag::Gui;
    }
    return result;
}

} // namespace

EditorInputSystem::EditorInputSystem(EditorActionRegistry& actions, EditorBindingRegistry& bindings)
    : actions_(&actions), bindings_(&bindings) {}

// ── Helper: is the chord's trigger key/button currently held ─────────────────

auto EditorInputSystem::IsChordTriggerHeld(const InputChord& chord,
                                           const platform::Input& input) const noexcept -> bool {
    switch (chord.kind) {
    case InputTriggerKind::Key:
        return input.IsKeyDown(chord.key);
    case InputTriggerKind::MouseButton:
        return input.IsMouseButtonDown(chord.mouseButton);
    case InputTriggerKind::Axis:
        return false;
    }
    return false;
}

// ── Helper: are all required modifiers currently held ────────────────────────

auto EditorInputSystem::IsChordModifiersHeld(const InputChord& chord,
                                             const platform::Input& input) const noexcept -> bool {
    using F = EditorModifierFlag;
    if ((chord.modifiers & F::Ctrl) != F::None && !input.IsCtrlDown()) {
        return false;
    }
    if ((chord.modifiers & F::Shift) != F::None && !input.IsShiftDown()) {
        return false;
    }
    if ((chord.modifiers & F::Alt) != F::None && !input.IsAltDown()) {
        return false;
    }
    if ((chord.modifiers & F::Gui) != F::None && !input.IsGuiDown()) {
        return false;
    }
    return true;
}

// ── Helper: is the optional held-mouse-button gate satisfied ─────────────────

auto EditorInputSystem::IsChordGateHeld(const InputChord& chord,
                                        const platform::Input& input) const noexcept -> bool {
    if (!chord.hasHeldMouseButton) {
        return true; // no gate → always satisfied
    }
    return input.IsMouseButtonDown(chord.heldMouseButton);
}

auto EditorInputSystem::ResolveTriggerEvent(const EditorTriggerEventDesc& desc) const
    -> Result<EditorTriggerEventResolution> {
    EditorTriggerEventResolution resolution;
    if (desc.event.type != platform::EventType::KeyDown) {
        return Result<EditorTriggerEventResolution>::Ok(resolution);
    }

    InputChord eventChord;
    eventChord.kind = InputTriggerKind::Key;
    eventChord.key = static_cast<platform::KeyCode>(desc.event.data.key.key);
    eventChord.modifiers = ToEditorModifiers(desc.event.data.key.modifiers);

    std::vector<EditorInputContext> contexts(desc.activeContexts.begin(),
                                             desc.activeContexts.end());
    std::sort(contexts.begin(), contexts.end(), [](EditorInputContext a, EditorInputContext b) {
        return ContextPriority(a) > ContextPriority(b);
    });
    for (const auto context : contexts) {
        DUCT_TRY_ASSIGN(const auto action, bindings_->Resolve(context, eventChord));
        if (!action.has_value()) {
            continue;
        }
        DUCT_TRY_ASSIGN(const auto kind, actions_->GetKind(*action));
        if (kind != EditorActionKind::Trigger) {
            continue;
        }
        resolution.claimed = true;
        resolution.context = context;
        if (!desc.event.data.key.repeat) {
            resolution.pressedAction = *action;
        }
        return Result<EditorTriggerEventResolution>::Ok(resolution);
    }
    return Result<EditorTriggerEventResolution>::Ok(resolution);
}

// ── ResolveFrame ─────────────────────────────────────────────────────────────

auto EditorInputSystem::ResolveFrame(const EditorInputFrameDesc& desc)
    -> Result<std::vector<EditorActionState>> {
    std::vector<EditorActionState> states;
    std::optional<Error> resolveError;

    // Build sorted context list (high priority first) from the active contexts.
    std::vector<EditorInputContext> contexts(desc.activeContexts.begin(),
                                             desc.activeContexts.end());
    std::sort(contexts.begin(), contexts.end(), [](EditorInputContext a, EditorInputContext b) {
        return ContextPriority(a) > ContextPriority(b);
    });

    // Chords claimed by a higher-priority context; won't fire in lower ones.
    std::vector<InputChord> claimed;

    const auto isChordClaimed = [&](const InputChord& chord) -> bool {
        for (const auto& c : claimed) {
            if (c == chord) {
                return true;
            }
        }
        return false;
    };

    // Iterate all bindings. We process them in context-priority order by
    // iterating all bindings for each context level.
    for (const auto ctx : contexts) {
        // imguiWantsTextInput suppresses all non-TextEditing context actions.
        if (desc.imguiWantsTextInput && ctx != EditorInputContext::TextEditing) {
            continue;
        }

        bindings_->ForEachBinding(
            [&](EditorActionId actionId, EditorInputContext bindingCtx, const InputChord& chord) {
                if (resolveError.has_value()) {
                    return;
                }
                if (bindingCtx != ctx) {
                    return; // not this context pass
                }

                // Viewport-context chords with a held-mouse-button gate: suppress
                // when mouse is not inside the viewport (spec §5.1).
                if (ctx == EditorInputContext::Viewport && chord.hasHeldMouseButton &&
                    !desc.viewportHovered) {
                    return;
                }

                // Already claimed by a higher-priority context.
                if (isChordClaimed(chord)) {
                    return;
                }

                auto kindResult = actions_->GetKind(actionId);
                if (kindResult.IsErr()) {
                    auto error = kindResult.GetError();
                    resolveError = std::move(error).WithContext(
                        "EditorInputSystem::ResolveFrame binding references unknown action id " +
                        std::to_string(actionId.value));
                    return;
                }
                const EditorActionKind kind = kindResult.Unwrap();

                const bool modsOk = IsChordModifiersHeld(chord, desc.input);
                const bool gateOk = IsChordGateHeld(chord, desc.input);

                EditorActionState state;
                state.action = actionId;
                state.kind = kind;
                bool emit = false;

                switch (kind) {
                case EditorActionKind::Trigger:
                    // Trigger actions resolve from the owning native-window event before
                    // Application defaults. They must not reappear from primary Input here.
                    break;
                case EditorActionKind::Continuous: {
                    const bool triggerHeld = IsChordTriggerHeld(chord, desc.input);
                    state.held = modsOk && gateOk && triggerHeld;

                    const bool wasHeld = [&] {
                        auto it = prevHeld_.find(actionId.value);
                        return it != prevHeld_.end() ? it->second : false;
                    }();
                    state.released = wasHeld && !state.held;
                    state.pressed = state.held && !wasHeld; // first frame of becoming held

                    if (state.held || state.released) {
                        emit = true;
                        claimed.push_back(chord);
                    }
                    break;
                }
                case EditorActionKind::Axis: {
                    if (!modsOk || !gateOk) {
                        break;
                    }
                    auto [wx, wy] = desc.input.GetMouseWheelDelta();
                    switch (chord.axisSource) {
                    case InputAxisSource::MouseWheelY:
                        state.axisValue = wy;
                        break;
                    case InputAxisSource::MouseWheelX:
                        state.axisValue = wx;
                        break;
                    }
                    if (state.axisValue != 0.0F) {
                        emit = true;
                        claimed.push_back(chord);
                    }
                    break;
                }
                }

                if (emit) {
                    states.push_back(state);
                }
            });
        if (resolveError.has_value()) {
            return Result<std::vector<EditorActionState>>::Err(std::move(*resolveError));
        }
    }

    // Update prevHeld_ for next frame (Continuous actions only).
    // Clear entries for actions no longer held so the map doesn't grow unboundedly
    // through a session. We rebuild it from this frame's results.
    prevHeld_.clear();
    for (const auto& s : states) {
        if (s.kind == EditorActionKind::Continuous) {
            prevHeld_[s.action.value] = s.held;
        }
    }

    return Result<std::vector<EditorActionState>>::Ok(std::move(states));
}

} // namespace duct::editor_framework
