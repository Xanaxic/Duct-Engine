#pragma once

// EditorBuiltinActions (PR 7b, E6.5) — registers all E6 built-in editor
// actions and their default bindings into the provided registries.
//
// Called once at editor startup (EditorHost::Initialize or equivalent).
// Stable names follow the "duct.action.*" convention (spec §3.1 / §6).

#include "engine/core/error/result.h"

namespace duct::editor_framework {

class EditorActionRegistry;
class EditorBindingRegistry;

/// Register all E6 built-in actions into actions, then bind their default
/// chords into bindings. Returns Err on any registration failure (duplicate
/// name or unknown action name during bind — should never happen in practice
/// since we control both registries).
[[nodiscard]] auto RegisterBuiltinActionsAndBindings(EditorActionRegistry& actions,
                                                      EditorBindingRegistry& bindings)
    -> Result<void>;

} // namespace duct::editor_framework
