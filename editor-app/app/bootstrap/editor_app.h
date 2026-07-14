#pragma once

#include "editor-app/app/manager/project_manager_startup_error.h"
#include "editor-app/app/manager/project_manager/preview/project_manager_preview_scenarios.h"

// duct_editor_app — editor application entry point.
//
// Application-layer boundary for the editor.  This library wraps
// duct_application by injecting EditorRenderPath as the RenderPathFactory and
// wiring duct_editor_panels into the application lifecycle.
//
// It is the ONLY place in the editor that is allowed to include
// engine/application headers.  Panels and widgets MUST NOT depend on
// this library.
//
// Layer: L12 (depends on duct_application, duct_editor_panels)
// Namespace: duct::editor
//
// Forbidden includes in this file and its TUs:
//   engine/application/internal/application_internal.h

#include "engine/core/error/result.h"

#include <filesystem>
#include <optional>
#include <string>

namespace duct::editor {

struct EditorLaunchDesc {
    const char* projectPath = nullptr;
    const char* engineResourceRoot = nullptr;
};

struct EditorProjectManagerLaunchDesc {
    std::filesystem::path indexPath;
    std::optional<ProjectManagerStartupError> startupError;
    const char* engineResourceRoot = nullptr;
    // Selects dev-only deterministic fixtures, not a separate renderer.
    bool visualPreview = false;
    bool visualPreviewCaptureSync = false;
    ProjectManagerVisualPreviewScenario visualPreviewScenario =
        ProjectManagerVisualPreviewScenario::Projects;
};

struct EditorProjectManagerLaunchResult {
    std::optional<std::filesystem::path> selectedProjectPath;
};

/// Build and run the editor application: injects EditorRenderPath via
/// ApplicationDesc::renderPathFactory and runs the app loop.
/// Returns the application's run result.
[[nodiscard]] auto RunEditor(const EditorLaunchDesc& launchDesc = {}) -> duct::Result<void>;

[[nodiscard]] auto RunProjectManager(const EditorProjectManagerLaunchDesc& launchDesc)
    -> duct::Result<EditorProjectManagerLaunchResult>;

} // namespace duct::editor
