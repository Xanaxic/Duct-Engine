#pragma once

#include "engine/core/error/result.h"
#include "engine/ui/editor_framework/editor_settings.h"

#include <cstdint>
#include <filesystem>
#include <string>

namespace duct::editor {

enum class SettingsLoadStatus : std::uint8_t {
    Loaded,
    DefaultsNoPath,
    DefaultsLoadFailed,
};

struct SettingsLoadReport {
    SettingsLoadStatus status = SettingsLoadStatus::DefaultsNoPath;
    std::string message{};
};

// Bootstrap-lifetime owner of process-global editor preferences. Project Manager and Workspace
// borrow this session; neither product surface owns or persists a second copy.
class SettingsSession final {
  public:
    [[nodiscard]] auto Load() -> SettingsLoadReport;
    [[nodiscard]] auto Persist() const -> Result<void>;
    [[nodiscard]] auto PersistPreferences(ui_runtime::UserScale scale, ViewportCameraTuning camera)
        -> Result<void>;

    [[nodiscard]] auto Settings() const noexcept -> const editor_framework::Settings&;
    void SetUserScale(ui_runtime::UserScale scale) noexcept;
    void SetViewportCamera(ViewportCameraTuning tuning) noexcept;
    void SetWindowSettings(editor_framework::WindowSettings settings) noexcept;

  private:
    editor_framework::Settings settings_{};
    std::filesystem::path settingsPath_;
    bool settingsPathValid_ = false;
};

} // namespace duct::editor
