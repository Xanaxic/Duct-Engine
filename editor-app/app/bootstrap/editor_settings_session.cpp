#include "editor_settings_session.h"

#include "editor-app/app/bootstrap/editor_project_paths.h"

#include <utility>

namespace duct::editor {

auto EditorSettingsSession::Load() -> Result<EditorSettingsLoadReport> {
    settings_ = editor_framework::EditorSettings{};
    settingsPath_.clear();
    settingsPathValid_ = false;

    auto pathResult = ResolveEditorSettingsPath();
    if (pathResult.IsErr()) {
        return Result<EditorSettingsLoadReport>::Ok(EditorSettingsLoadReport{
            .status = EditorSettingsLoadStatus::DefaultsNoPath,
            .message = std::string(pathResult.GetError().Message()),
        });
    }

    settingsPath_ = std::move(pathResult).Unwrap();
    settingsPathValid_ = true;
    auto loaded = editor_framework::LoadEditorSettings(settingsPath_);
    if (loaded.IsErr()) {
        return Result<EditorSettingsLoadReport>::Ok(EditorSettingsLoadReport{
            .status = EditorSettingsLoadStatus::DefaultsLoadFailed,
            .message = std::string(loaded.GetError().Message()),
        });
    }

    settings_ = std::move(loaded).Unwrap();
    return Result<EditorSettingsLoadReport>::Ok(
        EditorSettingsLoadReport{.status = EditorSettingsLoadStatus::Loaded});
}

auto EditorSettingsSession::Persist() const -> Result<void> {
    if (!settingsPathValid_) {
        return Result<void>::Ok();
    }
    return editor_framework::SaveEditorSettingsAtomic(settings_, settingsPath_);
}

auto EditorSettingsSession::Settings() const noexcept
    -> const editor_framework::EditorSettings& {
    return settings_;
}

void EditorSettingsSession::SetUiScale(ui_runtime::UiUserScale scale) noexcept {
    settings_.uiScale = scale;
}

void EditorSettingsSession::SetViewportCamera(EditorViewportCameraTuning tuning) noexcept {
    settings_.viewportCamera = tuning;
}

void EditorSettingsSession::SetWindowSettings(
    editor_framework::EditorWindowSettings settings) noexcept {
    settings_.window = std::move(settings);
}

} // namespace duct::editor
