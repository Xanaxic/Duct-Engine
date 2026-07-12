#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/editor_framework/editor_settings.h"
#include "engine/ui/editor_framework/editor_viewport_camera_tuning.h"

#include <cstdint>
#include <filesystem>
#include <string>

namespace duct::platform {
class Window;
} // namespace duct::platform

namespace duct::editor {

class EditorChromeController;

enum class EditorSettingsLoadStatus : std::uint8_t {
    Loaded,
    DefaultsNoPath,
    DefaultsLoadFailed,
};

struct EditorSettingsLoadReport {
    EditorSettingsLoadStatus status = EditorSettingsLoadStatus::DefaultsNoPath;
    std::string message{};
};

class EditorSettingsController {
  public:
    [[nodiscard]] auto Load() -> Result<EditorSettingsLoadReport>;

    [[nodiscard]] auto Persist(platform::Window* window,
                               const EditorViewportCameraTuning& cameraTuning,
                               const EditorChromeController& chromeController) -> Result<void>;

    [[nodiscard]] auto Settings() const noexcept -> const editor_framework::EditorSettings&;

  private:
    editor_framework::EditorSettings settings_{};
    std::filesystem::path settingsPath_;
    bool settingsPathValid_ = false;
};

} // namespace duct::editor
