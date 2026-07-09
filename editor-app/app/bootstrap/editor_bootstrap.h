#pragma once

#include "engine/core/config/project_config.h"
#include "engine/core/error/result.h"

#include <cstdint>
#include <optional>
#include <string>

namespace duct::editor {

enum class EditorBootstrapMode : std::uint8_t {
    ProjectManager,
    Workspace,
    DevEmptyWorkspace,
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
    bool devEmptyWorkspace = false;
    // Dev-only Project Manager visual skeleton (fake data layout). Not a product path.
    bool pmVisualPreview = false;
    EditorBuildKind buildKind = DefaultEditorBuildKind();
};

struct EditorBootstrapPlan {
    EditorBootstrapMode mode = EditorBootstrapMode::ProjectManager;
    std::optional<config::Project> project;
    std::string managerInitialError;
};

[[nodiscard]] auto ResolveEditorBootstrap(const EditorBootstrapDesc& desc)
    -> Result<EditorBootstrapPlan>;

[[nodiscard]] auto RunEditorBootstrap(const EditorBootstrapDesc& desc) -> Result<void>;

} // namespace duct::editor
