#pragma once

// Registers built-in editor actions and their default bindings into the
// provided registries.
//
// Called once at editor startup (Workbench::Initialize or equivalent).
// Stable names follow the "duct.action.*" convention.

#include "engine/core/error/result.h"
#include "engine/platform/input.h"

#include <string_view>

namespace duct::editor_framework {

class ActionRegistry;
class BindingRegistry;

inline constexpr std::string_view kImportAssetAction = "duct.action.file.import_asset";
inline constexpr std::string_view kRenameAction = "duct.action.edit.rename";
inline constexpr std::string_view kDeleteAction = "duct.action.edit.delete";
inline constexpr std::string_view kCopyAction = "duct.action.edit.copy";
inline constexpr std::string_view kCutAction = "duct.action.edit.cut";
inline constexpr std::string_view kPasteAction = "duct.action.edit.paste";
inline constexpr std::string_view kDuplicateAction = "duct.action.edit.duplicate";
inline constexpr std::string_view kCancelInteractionAction = "duct.action.interaction.cancel";

/// The mouse button that starts viewport navigation, matching the
/// "duct.action.viewport.navigate" binding and the RMB-gated fly-camera chords. The viewport input
/// router consumes this as the single source for its gesture button.
inline constexpr platform::MouseButton kViewportNavigationButton = platform::MouseButton::Right;

/// Register all built-in actions into actions, then bind their default chords
/// into bindings. Returns Err on duplicate names or unknown action references.
[[nodiscard]] auto RegisterBuiltinActionsAndBindings(ActionRegistry& actions,
                                                     BindingRegistry& bindings) -> Result<void>;

} // namespace duct::editor_framework
