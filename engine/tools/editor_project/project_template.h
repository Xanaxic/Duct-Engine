#pragma once

// Editor Project Template Service (PR 6b) — creates a new project from the
// default template: casts a ProjectId, builds the directory tree, writes the
// default scene / engine.toml / default_layout.ini, and finally writes the
// .ductproj manifest via PR 6a's writer.
//
// Boundary (spec §3.1): this service casts ProjectId (GenerateProjectIdV4),
// generates the template tree, and calls PR 6a's writer + PR 5b's
// WriteProjectRecommendedDefaultLayout. It does NOT modify core config, does
// NOT create runtime documents (that's PR 6c), does NOT provide a UI.

#include "engine/core/config/project_config.h"
#include "engine/core/error/result.h"

#include <filesystem>
#include <string>

namespace duct::editor_project {

struct CreateProjectTemplateDesc {
    std::string projectName;               // user-supplied project name
    std::filesystem::path targetParentDir; // parent of the project directory
};

/// Create a new project from the default template.
///
/// Steps (spec §2.1):
///   1. Cast ProjectId via GenerateProjectIdV4.
///   2. Construct config::Project.
///   3. Create directory tree (Content/Scenes, Config, .duct/editor).
///   4. Write default scene (empty SceneWorld serialized).
///   5. Write engine.toml (default config).
///   6. Write .duct/editor/default_layout.ini via PR 5b LayoutManager.
///   7. Write .ductproj via PR 6a WriteProjectManifestAtomic (last step —
///      manifest success = project is valid on disk).
///   8. Return the constructed config::Project.
///
/// Transactional best-effort cleanup (spec §2.2): if the manifest has not been
/// successfully written and the target project dir was created by this call,
/// the created files/dirs are removed on failure. If cleanup itself fails, the
/// Err carries a partial-path diagnostic.
///
/// If the target directory pre-exists and is non-empty, returns Err without
/// writing (no overwrite in E6).
[[nodiscard]] auto CreateProjectFromTemplate(const CreateProjectTemplateDesc& desc)
    -> Result<config::Project>;

} // namespace duct::editor_project
