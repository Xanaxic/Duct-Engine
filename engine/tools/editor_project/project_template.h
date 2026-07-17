#pragma once

// Creates a new project from the default template: casts a ProjectId, builds
// the directory tree, writes the default scene / engine.toml, and finally
// writes the .ductproj manifest.
//
// Boundary: this service generates project files and delegates manifest
// serialization to its owning module. It does not modify core config, create
// runtime documents, generate editor layout state, or provide UI.

#include "engine/core/config/project_config.h"
#include "engine/core/error/result.h"

#include <filesystem>
#include <string>
#include <string_view>

namespace duct::editor_project {

enum class CreateProjectTargetPolicy {
    AllowExistingEmptyLegacy,
    RequireMissingTarget,
};

struct CreateProjectTemplateDesc {
    std::string projectName;               // user-supplied project name
    std::filesystem::path targetParentDir; // parent of the project directory
    CreateProjectTargetPolicy targetPolicy = CreateProjectTargetPolicy::AllowExistingEmptyLegacy;
};

/// Validate the portable UTF-8 project-name contract used by project creation.
///
/// The contract intentionally rejects names that are unsafe on any supported
/// desktop platform, including Windows device names, even when called on Linux.
[[nodiscard]] auto ValidateProjectName(std::string_view projectName) -> Result<void>;

/// Create a new project from the default template.
///
/// Missing targets are generated in an owned sibling staging directory, fully
/// verified through LoadProject, then atomically renamed without replacement.
/// That rename is the only commit point. Pre-commit failures remove only owned
/// staging; cleanup failures are attached to the primary Error as related errors.
///
/// AllowExistingEmptyLegacy preserves the v0 source contract for callers that
/// provide an existing empty directory. That compatibility path is explicitly
/// non-atomic, emits a diagnostic, never removes the caller-owned root, and only
/// removes known entries created by this invocation on failure. New product
/// paths should use RequireMissingTarget.
[[nodiscard]] auto CreateProjectFromTemplate(const CreateProjectTemplateDesc& desc)
    -> Result<config::Project>;

} // namespace duct::editor_project
