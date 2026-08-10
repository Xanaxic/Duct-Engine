#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/editor_framework/editor_settings.h"

#include <cstdint>
#include <filesystem>
#include <string>

namespace duct::editor {

enum class EditorSettingsLoadStatus : std::uint8_t {
    Loaded,
    DefaultsNoPath,
    DefaultsLoadFailed,
};

struct EditorSettingsLoadReport {
    EditorSettingsLoadStatus status = EditorSettingsLoadStatus::DefaultsNoPath;
    std::string message{};
};

// Bootstrap-lifetime owner of process-global editor preferences. Project Manager and Workspace
// borrow this session; neither product surface owns or persists a second copy.
class EditorSettingsSession final {
  public:
    [[nodiscard]] auto Load() -> Result<EditorSettingsLoadReport>;
    [[nodiscard]] auto Persist() const -> Result<void>;

    [[nodiscard]] auto Settings() const noexcept -> const editor_framework::EditorSettings&;
    void SetUiScale(ui_runtime::UiUserScale scale) noexcept;
    void SetViewportCamera(EditorViewportCameraTuning tuning) noexcept;
    void SetWindowSettings(editor_framework::EditorWindowSettings settings) noexcept;

  private:
    editor_framework::EditorSettings settings_{};
    std::filesystem::path settingsPath_;
    bool settingsPathValid_ = false;
};

} // namespace duct::editor
