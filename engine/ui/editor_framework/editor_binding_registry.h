#pragma once

// Maps (context, InputChord) to ActionId. Context lives on the binding,
// not the action, so the same action can be reached from multiple chords and
// multiple contexts.
//
// Resolve miss (no binding for this context+chord) is normal control flow and
// returns nullopt. Bind still returns Err for unknown action names and chord
// conflicts.
//
// Context priority (see InputContext below) is enforced by
// InputSystem::ResolveFrame, not by this registry itself — the registry
// only provides lookup.
//
// Keymap persistence, user override layers, conflict detection, and rebinding
// UI are explicit future extensions; they are not silently emulated here.

#include "engine/core/error/result.h"
#include "engine/ui/editor_framework/editor_action_registry.h"
#include "engine/ui/editor_framework/editor_input_chord.h"

#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace duct::editor_framework {

/// Editor input context. Closed enum for the current editor surface. When
/// panel-local contexts need user registration, upgrade this to a registered
/// EditorInputContextId following the ActionId pattern.
enum class InputContext : std::uint8_t {
    Global,
    Workspace,
    Panel,
    Viewport,
    Gizmo,
    Modal,
    TextEditing,
};

/// Priority order (high → low):
///   Modal > TextEditing > Gizmo > Viewport > Panel > Workspace > Global
/// Higher numeric value = higher priority.
[[nodiscard]] constexpr auto ContextPriority(InputContext ctx) noexcept -> int {
    switch (ctx) {
    case InputContext::Modal:
        return 6;
    case InputContext::TextEditing:
        return 5;
    case InputContext::Gizmo:
        return 4;
    case InputContext::Viewport:
        return 3;
    case InputContext::Panel:
        return 2;
    case InputContext::Workspace:
        return 1;
    case InputContext::Global:
        return 0;
    }
    return 0;
}

/// Describes a binding: maps a chord in a context to an action stable-name.
struct ActionBindingDesc {
    std::string_view actionName; // resolved to ActionId on Bind
    InputContext context = InputContext::Global;
    InputChord chord{};
};

/// Binding registry: Bind + Resolve. The registry owns copies of all strings.
/// Not thread-safe; used from the editor main thread only.
class BindingRegistry {
  public:
    explicit BindingRegistry(const ActionRegistry& actions);

    // Non-copyable, movable.
    BindingRegistry(const BindingRegistry&) = delete;
    auto operator=(const BindingRegistry&) -> BindingRegistry& = delete;
    BindingRegistry(BindingRegistry&&) = default;
    auto operator=(BindingRegistry&&) -> BindingRegistry& = default;

    /// Bind a chord in a context to an action. Unknown actions and an already-owned
    /// context/chord pair return Err.
    /// Returns Err if actionName is not registered in the action registry.
    [[nodiscard]] auto Bind(ActionBindingDesc desc) -> Result<void>;

    /// Resolve a chord in a context to an action.
    /// Returns the action on hit, nullopt on miss (normal control flow).
    [[nodiscard]] auto Resolve(InputContext context, const InputChord& chord) const
        -> std::optional<ActionId>;

    /// Iterate all registered bindings. Used by InputSystem::ResolveFrame.
    /// Callback signature: (ActionId, InputContext, const InputChord&) -> void.
    void ForEachBinding(
        const std::function<void(ActionId, InputContext, const InputChord&)>& callback) const;

    /// First registered chord for the action; an unbound action is normal absence.
    [[nodiscard]] auto FindChord(std::string_view actionName) const
        -> Result<std::optional<InputChord>>;

  private:
    struct Binding {
        ActionId actionId{};
        InputContext context = InputContext::Global;
        InputChord chord{};
    };

    const ActionRegistry* actions_; // borrowed; outlives this registry
    std::vector<Binding> bindings_;
};

} // namespace duct::editor_framework
