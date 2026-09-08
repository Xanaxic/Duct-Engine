#include "editor_settings_session.h"

#include "editor-app/app/bootstrap/editor_project_paths.h"

#include <utility>

namespace duct::editor {

auto SettingsSession::Load() -> Result<SettingsLoadReport> {
    settings_ = editor_framework::Settings{};
    settingsPath_.clear();
    settingsPathValid_ = false;

    auto pathResult = ResolveSettingsPath();
    if (pathResult.IsErr()) {
        return Result<SettingsLoadReport>::Ok(SettingsLoadReport{
            .status = SettingsLoadStatus::DefaultsNoPath,
            .message = std::string(pathResult.GetError().Message()),
        });
    }

    settingsPath_ = std::move(pathResult).Unwrap();
    settingsPathValid_ = true;
    auto loaded = editor_framework::LoadSettings(settingsPath_);
    if (loaded.IsErr()) {
        return Result<SettingsLoadReport>::Ok(SettingsLoadReport{
            .status = SettingsLoadStatus::DefaultsLoadFailed,
            .message = std::string(loaded.GetError().Message()),
        });
    }

    settings_ = std::move(loaded).Unwrap();
    return Result<SettingsLoadReport>::Ok(
        SettingsLoadReport{.status = SettingsLoadStatus::Loaded});
}

auto SettingsSession::Persist() const -> Result<void> {
    if (!settingsPathValid_) {
        return Result<void>::Ok();
    }
    return editor_framework::SaveSettingsAtomic(settings_, settingsPath_);
}

auto SettingsSession::Settings() const noexcept
    -> const editor_framework::Settings& {
    return settings_;
}

void SettingsSession::SetUiScale(ui_runtime::UiUserScale scale) noexcept {
    settings_.uiScale = scale;
}

void SettingsSession::SetViewportCamera(ViewportCameraTuning tuning) noexcept {
    settings_.viewportCamera = tuning;
}

void SettingsSession::SetWindowSettings(
    editor_framework::WindowSettings settings) noexcept {
    settings_.window = std::move(settings);
}

} // namespace duct::editor
