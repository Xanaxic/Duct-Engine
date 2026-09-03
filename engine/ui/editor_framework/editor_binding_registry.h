#pragma once

// Maps (context, InputChord) to EditorActionId. Context lives on the binding,
// not the action, so the same action can be reached from multiple chords and
// multiple contexts.
//
// Resolve miss (no binding for this context+chord) is normal control flow;
// returns Ok(nullopt), not Err. Only genuine errors (unknown action name, corrupt
// table) return Err.
//
// Context priority (see EditorInputContext below) is enforced by
// EditorInputSystem::ResolveFrame, not by this registry itself — the registry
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
/// EditorInputContextId following the EditorActionId pattern.
enum class EditorInputContext : std::uint8_t {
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
[[nodiscard]] constexpr auto ContextPriority(EditorInputContext ctx) noexcept -> int {
    switch (ctx) {
    case EditorInputContext::Modal:
        return 6;
    case EditorInputContext::TextEditing:
        return 5;
    case EditorInputContext::Gizmo:
        return 4;
    case EditorInputContext::Viewport:
        return 3;
    case EditorInputContext::Panel:
        return 2;
    case EditorInputContext::Workspace:
        return 1;
    case EditorInputContext::Global:
        return 0;
    }
    return 0;
}

/// Describes a binding: maps a chord in a context to an action stable-name.
struct EditorActionBindingDesc {
    std::string_view actionName; // resolved to EditorActionId on Bind
    EditorInputContext context = EditorInputContext::Global;
    InputChord chord{};
};

/// Binding registry: Bind + Resolve. The registry owns copies of all strings.
/// Not thread-safe; used from the editor main thread only.
class EditorBindingRegistry {
  public:
    explicit EditorBindingRegistry(const EditorActionRegistry& actions);

    // Non-copyable, movable.
    EditorBindingRegistry(const EditorBindingRegistry&) = delete;
    auto operator=(const EditorBindingRegistry&) -> EditorBindingRegistry& = delete;
    EditorBindingRegistry(EditorBindingRegistry&&) = default;
    auto operator=(EditorBindingRegistry&&) -> EditorBindingRegistry& = default;

    /// Bind a chord in a context to an action. Unknown actions and an already-owned
    /// context/chord pair return Err.
    /// Returns Err if actionName is not registered in the action registry.
    [[nodiscard]] auto Bind(EditorActionBindingDesc desc) -> Result<void>;

    /// Resolve a chord in a context to an action.
    /// Returns Ok(actionId) on hit, Ok(nullopt) on miss (normal control flow),
    /// Err only on genuine registry corruption.
    [[nodiscard]] auto Resolve(EditorInputContext context, const InputChord& chord) const
        -> Result<std::optional<EditorActionId>>;

    /// Iterate all registered bindings. Used by EditorInputSystem::ResolveFrame.
    /// Callback signature: (EditorActionId, EditorInputContext, const InputChord&) -> void.
    void ForEachBinding(const std::function<void(EditorActionId, EditorInputContext,
                                                 const InputChord&)>& callback) const;

  private:
    struct Binding {
        EditorActionId actionId{};
        EditorInputContext context = EditorInputContext::Global;
        InputChord chord{};
    };

    const EditorActionRegistry* actions_; // borrowed; outlives this registry
    std::vector<Binding> bindings_;
};

} // namespace duct::editor_framework
