#pragma once

#include "editor-app/app/manager/project_manager_startup_error.h"
#include "editor-app/app/manager/project_manager/preview/project_manager_preview_scenarios.h"

#include "engine/core/config/project_config.h"
#include "engine/core/error/result.h"

#include <cstdint>
#include <optional>
#include <string>

namespace duct::editor {

enum class EditorBootstrapMode : std::uint8_t {
    ProjectManager,
    Workspace,
};

enum class EditorBuildKind : std::uint8_t {
    Debug,
    Development,
    Release,
};

[[nodiscard]] constexpr auto DefaultEditorBuildKind() noexcept -> EditorBuildKind {
#if defined(DUCT_RELEASE)
    return EditorBuildKind::Release;
#elif defined(DUCT_DEVELOPMENT)
    return EditorBuildKind::Development;
#else
    return EditorBuildKind::Debug;
#endif
}

struct EditorBootstrapDesc {
    const char* projectPath = nullptr;
    const char* engineResourceRoot = nullptr;
    const char* projectIndexPath = nullptr;
    // Dev-only deterministic Project Manager scenario. The formal entry uses the same renderer.
    bool pmVisualPreview = false;
    // App-private synchronization for the visual capture harness.
    bool pmVisualPreviewCaptureSync = false;
    ProjectManagerVisualPreviewScenario pmVisualPreviewScenario =
        ProjectManagerVisualPreviewScenario::Projects;
    EditorBuildKind buildKind = DefaultEditorBuildKind();
};

struct EditorBootstrapPlan {
    EditorBootstrapMode mode = EditorBootstrapMode::ProjectManager;
    std::optional<config::Project> project;
    std::optional<ProjectManagerStartupError> managerStartupError;
};

[[nodiscard]] auto ResolveEditorBootstrap(const EditorBootstrapDesc& desc)
    -> Result<EditorBootstrapPlan>;

[[nodiscard]] auto RunEditorBootstrap(const EditorBootstrapDesc& desc) -> Result<void>;

} // namespace duct::editor
