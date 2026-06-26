#pragma once

#include "engine/core/config/project_config.h"
#include "engine/core/error/result.h"

#include <cstdint>
#include <optional>
#include <string>

namespace duct::editor {

enum class EditorBootstrapMode : std::uint8_t {
    ProjectLauncher,
    Workspace,
    DevEmptyWorkspace,
};

struct EditorBootstrapDesc {
    const char* projectPath = nullptr;
    const char* engineResourceRoot = nullptr;
    const char* projectIndexPath = nullptr;
    bool devEmptyWorkspace = false;
};

struct EditorBootstrapPlan {
    EditorBootstrapMode mode = EditorBootstrapMode::ProjectLauncher;
    std::optional<config::Project> project;
    std::string launcherInitialError;
};

[[nodiscard]] auto ResolveEditorBootstrap(const EditorBootstrapDesc& desc)
    -> Result<EditorBootstrapPlan>;

[[nodiscard]] auto RunEditorBootstrap(const EditorBootstrapDesc& desc) -> Result<void>;

} // namespace duct::editor
