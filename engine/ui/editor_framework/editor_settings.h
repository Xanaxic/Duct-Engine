#pragma once

// editor_settings.h — Settings read/write contract.
//
// Owner: duct_editor_framework (spec §2.4).
// Path:  <UserConfig>/Duct/Editor/editor_settings.toml
// Schema v3 (TOML):
//   version = 3
//   [ui]
//   scale = "100_percent" | "125_percent" | "150_percent"
//   [viewport_camera]
//   move_speed = …
//   …
//   [window]
//   chrome_mode = "native_decorated" | "borderless" | "custom_editor_chrome"
//   x = …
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
#include "engine/platform/window_chrome.h"
#include "engine/ui/editor_framework/editor_viewport_camera_tuning.h"
#include "engine/ui/ui_runtime/ui_user_scale.h"

#include <filesystem>
#include <optional>

namespace duct::editor_framework {

/// Aggregated user-level editor settings. Process-global UI preferences, camera
/// tuning, and window state are explicit versioned schema fields.
struct WindowSettings {
#if defined(DUCT_PLATFORM_WINDOWS)
    duct::platform::WindowChromeMode chromeMode =
        duct::platform::WindowChromeMode::CustomEditorChrome;
#else
    duct::platform::WindowChromeMode chromeMode = duct::platform::WindowChromeMode::NativeDecorated;
#endif
    std::optional<duct::platform::WindowPlacement> placement{};
};

struct Settings {
    static constexpr int kCurrentVersion = 3;

    int version = kCurrentVersion;
    ui_runtime::UiUserScale uiScale = ui_runtime::UiUserScale::Percent100;
    duct::editor::ViewportCameraTuning viewportCamera{};
    WindowSettings window{};
};

/// Load editor settings from path.
/// - Missing file: returns Ok(defaults); no error.
/// - Missing fields: filled with struct defaults.
/// - Corrupted TOML: returns Err.
/// - Extra keys/sections: ignored (forward-compatible).
[[nodiscard]] auto LoadSettings(const std::filesystem::path& path) -> Result<Settings>;

/// Atomically write editor settings to path (temp→rename).
/// On first write of a new file, logs a visible diagnostic.
/// Returns Err on IO failure.
[[nodiscard]] auto SaveSettingsAtomic(const Settings& settings,
                                            const std::filesystem::path& path) -> Result<void>;

} // namespace duct::editor_framework
