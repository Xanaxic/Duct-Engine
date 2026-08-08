#pragma once

#include "engine/core/config/project_config.h"
#include "engine/core/identity/project_id.h"

#include <filesystem>
#include <optional>

namespace duct::editor {

/// Editor-side project session state.
///
/// Holds a snapshot of the current config::Project (7 canonical fields).
/// The session MUST NOT flatten the 7 Project fields into its own members —
/// two copies of project path data will inevitably drift. The optional<>
/// presence is the single source of truth for "is there a project?".
///
/// In addition to the project, the session carries editor-only user paths
/// (local machine preferences; not committed to the project repo and not
/// used to identify scenes or assets).
///
/// No-project mode: project == nullopt, HasProject() == false.
/// In this mode Save is unavailable and explicitly fails.
struct EditorProjectSession {
    // ------------------------------------------------------------------
    // Project authority snapshot.
    // Use optional<> presence as the single fact source — no redundant bool.
    // ------------------------------------------------------------------

    /// The loaded project. Absent means "no project" (no-project editor mode).
    std::optional<config::Project> project;

    // ------------------------------------------------------------------
    // Editor-only user paths (machine-local, not in project repo).
    // These do NOT affect scene / resource identity.
    // ------------------------------------------------------------------

    std::filesystem::path userProjectConfigDir;
    std::filesystem::path userLayoutPath;
    std::filesystem::path userWorkspaceLayoutPath;
    std::filesystem::path userKeymapPath;
    std::filesystem::path recentProjectsPath;

    // ------------------------------------------------------------------
    // Convenience accessors
    // ------------------------------------------------------------------

    /// True when a project is loaded.
    [[nodiscard]] auto HasProject() const noexcept -> bool { return project.has_value(); }

    /// The loaded project's id, or ProjectId::Null() when none.
    [[nodiscard]] auto ProjectId() const noexcept -> core::ProjectId {
        return project ? project->id : core::ProjectId::Null();
    }
};

} // namespace duct::editor
