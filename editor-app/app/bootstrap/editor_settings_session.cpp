#include "editor_settings_session.h"

#include "editor-app/app/bootstrap/editor_project_paths.h"

#include <utility>

namespace duct::editor {

auto SettingsSession::Load() -> SettingsLoadReport {
    settings_ = editor_framework::Settings{};
    settingsPath_.clear();
    settingsPathValid_ = false;

    auto pathResult = ResolveSettingsPath();
    if (pathResult.IsErr()) {
        return SettingsLoadReport{
            .status = SettingsLoadStatus::DefaultsNoPath,
            .message = std::string(pathResult.GetError().Message()),
        };
    }

    settingsPath_ = std::move(pathResult).Unwrap();
    settingsPathValid_ = true;
    auto loaded = editor_framework::LoadSettings(settingsPath_);
    if (loaded.IsErr()) {
        return SettingsLoadReport{
            .status = SettingsLoadStatus::DefaultsLoadFailed,
            .message = std::string(loaded.GetError().Message()),
        };
    }

    settings_ = std::move(loaded).Unwrap();
    return SettingsLoadReport{.status = SettingsLoadStatus::Loaded};
}

auto SettingsSession::Persist() const -> Result<void> {
    if (!settingsPathValid_) {
        return Result<void>::Ok();
    }
    return editor_framework::SaveSettingsAtomic(settings_, settingsPath_);
}

auto SettingsSession::PersistPreferences(ui_runtime::UserScale scale, ViewportCameraTuning camera)
    -> Result<void> {
    if (!settingsPathValid_)
        return Result<void>::Err(ErrorCode::InvalidPath, "Editor settings path is unavailable.",
                                 ErrorSubsystem::Editor);
    const auto previous = settings_;
    SetUserScale(scale);
    SetViewportCamera(camera);
    auto saved = Persist();
    if (saved.IsErr())
        settings_ = previous;
    return saved;
}

auto SettingsSession::Settings() const noexcept -> const editor_framework::Settings& {
    return settings_;
}

void SettingsSession::SetUserScale(ui_runtime::UserScale scale) noexcept {
    settings_.uiScale = scale;
}

void SettingsSession::SetViewportCamera(ViewportCameraTuning tuning) noexcept {
    settings_.viewportCamera = tuning;
}

void SettingsSession::SetWindowSettings(editor_framework::WindowSettings settings) noexcept {
    settings_.window = std::move(settings);
}

} // namespace duct::editor
