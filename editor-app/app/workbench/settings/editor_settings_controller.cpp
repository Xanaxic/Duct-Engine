#include "editor_settings_controller.h"

#include "editor-app/app/bootstrap/editor_project_paths.h"
#include "engine/ui/editor_framework/editor_chrome_controller.h"

#include "engine/platform/window.h"

#include <string>
#include <utility>

namespace duct::editor {

auto EditorSettingsController::Load() -> Result<EditorSettingsLoadReport> {
    settings_ = editor_framework::EditorSettings{};
    settingsPath_.clear();
    settingsPathValid_ = false;

    auto pathResult = ResolveEditorSettingsPath();
    if (pathResult.IsErr()) {
        return Result<EditorSettingsLoadReport>::Ok(EditorSettingsLoadReport{
            .status = EditorSettingsLoadStatus::DefaultsNoPath,
            .message = std::string(pathResult.GetMessage()),
        });
    }

    settingsPath_ = std::move(pathResult).Unwrap();
    settingsPathValid_ = true;
    auto loaded = editor_framework::LoadEditorSettings(settingsPath_);
    if (loaded.IsErr()) {
        return Result<EditorSettingsLoadReport>::Ok(EditorSettingsLoadReport{
            .status = EditorSettingsLoadStatus::DefaultsLoadFailed,
            .message = std::string(loaded.GetMessage()),
        });
    }

    settings_ = std::move(loaded).Unwrap();
    return Result<EditorSettingsLoadReport>::Ok(EditorSettingsLoadReport{
        .status = EditorSettingsLoadStatus::Loaded,
    });
}

auto EditorSettingsController::Persist(platform::Window* window,
                                       const EditorViewportCameraTuning& cameraTuning,
                                       const EditorChromeController& chromeController)
    -> Result<void> {
    if (!settingsPathValid_) {
        return Result<void>::Ok();
    }

    settings_.viewportCamera = cameraTuning;
    if (window != nullptr && chromeController.IsInitialized()) {
        auto captured = chromeController.CaptureSettings(*window);
        if (captured.IsErr()) {
            return Result<void>::Err(captured.GetError(), "EditorSettingsController window: " +
                                                              std::string(captured.GetMessage()));
        }
        settings_.window = std::move(captured).Unwrap();
    }

    auto saved = editor_framework::SaveEditorSettingsAtomic(settings_, settingsPath_);
    if (saved.IsErr()) {
        return Result<void>::Err(saved.GetError(), std::string(saved.GetMessage()));
    }
    return Result<void>::Ok();
}

auto EditorSettingsController::Settings() const noexcept
    -> const editor_framework::EditorSettings& {
    return settings_;
}

} // namespace duct::editor
