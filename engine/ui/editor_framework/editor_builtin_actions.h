#pragma once

// Registers built-in editor actions and their default bindings into the
// provided registries.
//
// Called once at editor startup (Workbench::Initialize or equivalent).
// Stable names follow the "duct.action.*" convention.

#include "engine/core/error/result.h"

namespace duct::editor_framework {

class ActionRegistry;
class BindingRegistry;

/// Register all built-in actions into actions, then bind their default chords
/// into bindings. Returns Err on duplicate names or unknown action references.
[[nodiscard]] auto RegisterBuiltinActionsAndBindings(ActionRegistry& actions,
                                                     BindingRegistry& bindings)
    -> Result<void>;

} // namespace duct::editor_framework
