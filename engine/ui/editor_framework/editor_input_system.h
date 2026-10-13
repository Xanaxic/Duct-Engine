#pragma once

// Editor input resolver. Trigger actions resolve directly from platform events so every
// editor-owned native window uses the same binding table before Application defaults run.
// Continuous and Axis actions resolve from the per-frame platform::Input snapshot.
//
// Frame API:
//   1. Host fills InputFrameDesc with platform::Input, active contexts,
//      and ImGui capture flags.
//   2. Call ResolveFrame() → Result<vector<ActionState>>.
//   3. Consumers check Continuous state.pressed/held/released or Axis state.axisValue.

#include "engine/core/error/result.h"
#include "engine/platform/input.h"
#include "engine/ui/editor_framework/editor_action_registry.h"
#include "engine/ui/editor_framework/editor_binding_registry.h"

#include <optional>
#include <span>
#include <unordered_map>
#include <vector>

namespace duct::editor_framework {

/// Per-frame description passed to InputSystem::ResolveFrame().
struct InputFrameDesc {
    const platform::Input& input;
    /// Active contexts ordered high-priority → low-priority.
    std::span<const InputContext> activeContexts;
    /// True when the mouse pointer is inside the active viewport pane rect.
    bool viewportHovered = false;
    /// True when the native UI backend reports an active text editor.
    /// Non-TextEditing context actions are fully suppressed when true.
    bool imguiWantsTextInput = false;
    // Captured navigation replaces held-button and hover gates only in the Viewport context.
    bool pointerCaptured = false;
};

struct TriggerEventDesc {
    const platform::Event& event;
    /// Active contexts ordered high-priority → low-priority.
    std::span<const InputContext> activeContexts;
};

struct TriggerEventResolution {
    /// A Trigger binding owns this chord. Repeated KeyDown remains claimed but emits no action.
    bool claimed = false;
    std::optional<ActionId> pressedAction{};
    InputContext context = InputContext::Global;
};

/// Resolved state for a single action in this frame.
/// Frame-resolved Continuous or Axis state. Trigger actions use TriggerEventResolution.
struct ActionState {
    ActionId action{};
    ActionKind kind = ActionKind::Trigger;
    /// This frame a Continuous action became held.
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
class InputSystem {
  public:
    InputSystem(ActionRegistry& actions, BindingRegistry& bindings);

    // Non-copyable, movable.
    InputSystem(const InputSystem&) = delete;
    auto operator=(const InputSystem&) -> InputSystem& = delete;
    InputSystem(InputSystem&&) = default;
    auto operator=(InputSystem&&) -> InputSystem& = default;

    /// Resolve one event against Trigger bindings using exact modifier equality.
    [[nodiscard]] auto ResolveTriggerEvent(const TriggerEventDesc& desc) const
        -> Result<TriggerEventResolution>;

    /// Resolve Continuous and Axis bindings for this frame. Trigger bindings are exclusively
    /// owned by ResolveTriggerEvent and never appear in this result.
    /// Rules:
    ///  - Process activeContexts high-priority first; a chord consumed by a
    ///    higher-priority context does not fire in a lower-priority context.
    ///  - Continuous: held = all chord gates (heldMouseButton, modifiers, trigger
    ///    key/button) are currently down. released = was held last frame and not
    ///    held this frame.
    ///  - Axis: axisValue = wheel delta; non-zero → non-empty state entry.
    ///  - imguiWantsTextInput suppresses all non-TextEditing context actions.
    ///  - Viewport chords with a held-mouse-button gate require hover and the held button;
    ///    pointerCaptured substitutes for both gates. Other contexts/chords keep their gates.
    [[nodiscard]] auto ResolveFrame(const InputFrameDesc& desc) -> Result<std::vector<ActionState>>;

  private:
    ActionRegistry* actions_;   // borrowed; outlives this system
    BindingRegistry* bindings_; // borrowed; outlives this system

    // Previous-frame held state for computing released on Continuous actions.
    // Key: ActionId::value
    std::unordered_map<std::uint64_t, bool> prevHeld_;

    [[nodiscard]] auto IsChordTriggerHeld(const InputChord& chord,
                                          const platform::Input& input) const noexcept -> bool;
    [[nodiscard]] auto IsChordModifiersHeld(const InputChord& chord,
                                            const platform::Input& input) const noexcept -> bool;
    [[nodiscard]] auto IsChordGateHeld(const InputChord& chord,
                                       const platform::Input& input) const noexcept -> bool;
};

} // namespace duct::editor_framework
