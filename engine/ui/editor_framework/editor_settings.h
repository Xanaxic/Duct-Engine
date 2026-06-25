#pragma once

// editor_settings.h — EditorSettings read/write contract.
//
// Owner: duct_editor_framework (spec §2.4).
// Path:  <UserConfig>/Duct/Editor/editor_settings.toml
// Schema v1 (TOML):
//   version = 1
//   [viewport_camera]
//   move_speed = …
//   …
//
// Recovery rules:
//   missing file  -> Ok(defaults), no error; diagnostic on first write
//   missing field  -> fill with struct default
//   old version    -> migrate; unfilled fields use defaults
//   extra keys/sections -> ignored (forward-compatible)
//   corrupted TOML -> Err + diagnostic; caller falls back to defaults
//
// Write: atomic (temp file → rename).

#include "engine/core/error/result.h"
#include "engine/ui/editor_framework/editor_viewport_camera_tuning.h"

#include <filesystem>

namespace duct::editor_framework {

/// Aggregated user-level editor settings.
/// Currently holds camera tuning. Additional editor preferences should be added
/// as explicit schema fields.
struct EditorSettings {
    static constexpr int kCurrentVersion = 1;

    int version = kCurrentVersion;
    duct::editor::EditorViewportCameraTuning viewportCamera{};
};

/// Load editor settings from path.
/// - Missing file: returns Ok(defaults); no error.
/// - Missing fields: filled with struct defaults.
/// - Corrupted TOML: returns Err.
/// - Extra keys/sections: ignored (forward-compatible).
[[nodiscard]] auto LoadEditorSettings(const std::filesystem::path& path) -> Result<EditorSettings>;

/// Atomically write editor settings to path (temp→rename).
/// On first write of a new file, logs a visible diagnostic.
/// Returns Err on IO failure.
[[nodiscard]] auto SaveEditorSettingsAtomic(const EditorSettings& settings,
                                            const std::filesystem::path& path) -> Result<void>;

} // namespace duct::editor_framework
