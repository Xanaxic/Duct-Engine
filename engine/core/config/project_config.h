#pragma once

#include "engine/core/error/result.h"
#include "engine/core/identity/project_id.h"

#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace duct::config {

struct Project {
    core::ProjectId id = core::ProjectId::Null();
    std::string name;
    std::filesystem::path projectPath;
    std::filesystem::path projectRoot;
    std::filesystem::path contentRoot;
    std::filesystem::path defaultScene;
    std::filesystem::path engineConfigPath;
};

/// Load an existing project manifest. A missing file, a malformed or unsupported document, an
/// unknown key or section, and a missing required key all return Err; required fields have no
/// default-filled fallback.
[[nodiscard]] auto LoadProject(const std::filesystem::path& projectPath) -> Result<Project>;
[[nodiscard]] auto ParseProjectManifest(std::span<const std::byte> bytes,
                                        const std::filesystem::path& projectPath)
    -> Result<Project>;

/// Deprecated compatibility adapter retained for one migration cycle. projectPath is UTF-8 text;
/// native filesystem paths should use the std::filesystem::path overload.
[[nodiscard]] auto LoadProject(const char* projectPath) -> Result<Project>;

/// Save a .ductproj v1 manifest with the same atomic-replace policy as
/// WriteProjectManifestAtomic. Validates Project.id is non-Null and all path
/// fields are relative + traversal-safe before writing. Does NOT generate
/// ProjectId. Does NOT create scene/layout/template dirs. Returns Err on Null
/// id, empty/invalid paths, or IO failure.
[[nodiscard]] auto SaveProjectManifest(const Project& project,
                                       const std::filesystem::path& manifestPath) -> Result<void>;

/// Atomic write: write to a unique same-directory temp file, flush, then replace
/// manifestPath. On Windows, replace may fail with a sharing violation if the
/// target is open by another process; that surfaces as Err, not a silent
/// non-atomic overwrite.
[[nodiscard]] auto WriteProjectManifestAtomic(const Project& project,
                                              const std::filesystem::path& manifestPath)
    -> Result<void>;

/// Validated .ductproj v1 bytes for a recoverable project write session.
[[nodiscard]] auto BuildProjectManifestBytes(const Project& project)
    -> Result<std::vector<std::byte>>;

[[nodiscard]] auto ResolveContentPath(const Project& project, std::string_view relativePath)
    -> Result<std::filesystem::path>;

[[nodiscard]] auto ResolveDefaultScenePath(const Project& project) -> Result<std::filesystem::path>;

} // namespace duct::config
