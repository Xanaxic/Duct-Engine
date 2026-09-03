#pragma once

// Editor input resolver. Trigger actions resolve directly from platform events so every
// editor-owned native window uses the same binding table before Application defaults run.
// Continuous and Axis actions resolve from the per-frame platform::Input snapshot.
//
// Frame API:
//   1. Host fills EditorInputFrameDesc with platform::Input, active contexts,
//      and ImGui capture flags.
//   2. Call ResolveFrame() → Result<vector<EditorActionState>>.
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

/// Per-frame description passed to EditorInputSystem::ResolveFrame().
struct EditorInputFrameDesc {
    const platform::Input& input;
    /// Active contexts ordered high-priority → low-priority.
    std::span<const EditorInputContext> activeContexts;
    /// True when the mouse pointer is inside the active viewport pane rect.
    bool viewportHovered = false;
    /// True when the native UI backend reports an active text editor.
    /// Non-TextEditing context actions are fully suppressed when true.
    bool imguiWantsTextInput = false;
};

struct EditorTriggerEventDesc {
    const platform::Event& event;
    /// Active contexts ordered high-priority → low-priority.
    std::span<const EditorInputContext> activeContexts;
};

struct EditorTriggerEventResolution {
    /// A Trigger binding owns this chord. Repeated KeyDown remains claimed but emits no action.
    bool claimed = false;
    std::optional<EditorActionId> pressedAction{};
    EditorInputContext context = EditorInputContext::Global;
};

/// Resolved state for a single action in this frame.
/// Frame-resolved Continuous or Axis state. Trigger actions use EditorTriggerEventResolution.
struct EditorActionState {
    EditorActionId action{};
    EditorActionKind kind = EditorActionKind::Trigger;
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
class EditorInputSystem {
  public:
    EditorInputSystem(EditorActionRegistry& actions, EditorBindingRegistry& bindings);

    // Non-copyable, movable.
    EditorInputSystem(const EditorInputSystem&) = delete;
    auto operator=(const EditorInputSystem&) -> EditorInputSystem& = delete;
    EditorInputSystem(EditorInputSystem&&) = default;
    auto operator=(EditorInputSystem&&) -> EditorInputSystem& = default;

    /// Resolve one event against Trigger bindings using exact modifier equality.
    [[nodiscard]] auto ResolveTriggerEvent(const EditorTriggerEventDesc& desc) const
        -> Result<EditorTriggerEventResolution>;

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

    [[nodiscard]] auto IsChordTriggerHeld(const InputChord& chord,
                                          const platform::Input& input) const noexcept -> bool;
    [[nodiscard]] auto IsChordModifiersHeld(const InputChord& chord,
                                            const platform::Input& input) const noexcept -> bool;
    [[nodiscard]] auto IsChordGateHeld(const InputChord& chord,
                                       const platform::Input& input) const noexcept -> bool;
};

} // namespace duct::editor_framework
