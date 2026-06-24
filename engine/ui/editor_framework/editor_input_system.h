#pragma once

// EditorInputSystem (PR 7b, E6.5) — per-frame input state resolver.
// Converts platform::Input into a flat list of EditorActionState values,
// handling context priority, Continuous/Trigger/Axis semantics, repeat-keydown
// suppression, ImGui text capture suppression, and viewport gating.
//
// Frame API:
//   1. Host fills EditorInputFrameDesc with platform::Input, active contexts,
//      and ImGui capture flags.
//   2. Call ResolveFrame() → Result<vector<EditorActionState>>.
//   3. Consumers check state.pressed / state.held / state.axisValue.

#include "engine/core/error/result.h"
#include "engine/platform/input.h"
#include "engine/ui/editor_framework/editor_action_registry.h"
#include "engine/ui/editor_framework/editor_binding_registry.h"

#include <span>
#include <unordered_map>
#include <vector>

namespace duct::editor_framework {

/// Per-frame description passed to EditorInputSystem::ResolveFrame().
struct EditorInputFrameDesc {
    const platform::Input& input;
    /// Active contexts ordered high-priority → low-priority.
    std::span<const EditorInputContext> activeContexts;
    /// True when the mouse pointer is inside the ViewportPanel rect.
    bool viewportHovered = false;
    /// True when ImGui wants text input (io.WantCaptureKeyboard).
    /// Non-TextEditing context actions are fully suppressed when true.
    bool imguiWantsTextInput = false;
};

/// Resolved state for a single action in this frame.
/// Trigger: check pressed. Continuous: check held. Axis: check axisValue != 0.
struct EditorActionState {
    EditorActionId action{};
    EditorActionKind kind = EditorActionKind::Trigger;
    /// This frame the action just triggered (Trigger: keydown edge, NOT repeat).
    bool pressed = false;
    /// Action is continuously active (Continuous: all chord gates satisfied).
    bool held = false;
    /// This frame the action was just released.
    bool released = false;
    /// Axis delta this frame (Axis kind only; 0 for other kinds).
    float axisValue = 0.0F;
};

/// Per-frame input → action state resolver.
///
/// Owns previous-frame held state to compute released correctly for Continuous
/// actions. One instance lives for the editor session lifetime.
class EditorInputSystem {
public:
    EditorInputSystem(EditorActionRegistry& actions, EditorBindingRegistry& bindings);

    // Non-copyable, movable.
    EditorInputSystem(const EditorInputSystem&) = delete;
    auto operator=(const EditorInputSystem&) -> EditorInputSystem& = delete;
    EditorInputSystem(EditorInputSystem&&) = default;
    auto operator=(EditorInputSystem&&) -> EditorInputSystem& = default;

    /// Resolve all active bindings for this frame.
    /// Rules (spec §5.1, plan §12.6):
    ///  - Process activeContexts high-priority first; a chord consumed by a
    ///    higher-priority context does not fire in a lower-priority context.
    ///  - Trigger: pressed = WasKeyPressed / WasMouseButtonPressed (edge only;
    ///    SDL repeat keydown does not produce a new down-edge, so repeat is
    ///    naturally suppressed — no frame-global isKeyRepeat flag needed).
    ///  - Continuous: held = all chord gates (heldMouseButton, modifiers, trigger
    ///    key/button) are currently down. released = was held last frame and not
    ///    held this frame.
    ///  - Axis: axisValue = wheel delta; non-zero → non-empty state entry.
    ///  - imguiWantsTextInput suppresses all non-TextEditing context actions.
    ///  - Chords with a held-mouse-button gate and viewportHovered=false do not
    ///    fire when the binding context is Viewport.
    [[nodiscard]] auto ResolveFrame(const EditorInputFrameDesc& desc)
        -> Result<std::vector<EditorActionState>>;

private:
    EditorActionRegistry* actions_;   // borrowed; outlives this system
    EditorBindingRegistry* bindings_; // borrowed; outlives this system

    // Previous-frame held state for computing released on Continuous actions.
    // Key: EditorActionId::value
    std::unordered_map<std::uint64_t, bool> prevHeld_;

    // Check whether a chord's trigger condition is met (key/button edge for
    // Trigger; key/button held for Continuous gate side).
    [[nodiscard]] auto IsChordTriggerPressed(const InputChord& chord,
                                             const platform::Input& input) const noexcept -> bool;
    [[nodiscard]] auto IsChordTriggerHeld(const InputChord& chord,
                                          const platform::Input& input) const noexcept -> bool;
    [[nodiscard]] auto IsChordModifiersHeld(const InputChord& chord,
                                            const platform::Input& input) const noexcept -> bool;
    [[nodiscard]] auto IsChordGateHeld(const InputChord& chord,
                                       const platform::Input& input) const noexcept -> bool;
};

} // namespace duct::editor_framework
