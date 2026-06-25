#pragma once

// Editor Layout Manager — sole owner of ImGui dock state.
//
// Core contract (spec §9.7): io.IniFilename is set to nullptr by Load(), so
// ImGui never reads/writes its own .ini file. All dock-state load/save/reset
// timing is controlled by this manager. This prevents "reset layout" and
// "persisted user layout" from fighting each other.
//
// Load priority (high → low, spec §9.3):
//   1. User project layout      (<UserConfig>/Duct/Editor/projects/<ProjectId>/layout.ini)
//   2. Project-recommended      (<ProjectRoot>/.duct/editor/default_layout.ini)
//   3. Global user layout        (<UserConfig>/Duct/Editor/layout.ini)
//   4. Built-in default          (DockBuilder programmatic, spec §9.5)
//
// DockBuilder only runs when there is no saved user layout OR on explicit
// reset — never every frame (would overwrite user-dragged layouts).
//
// Identity model: layout paths use core::ProjectId (persistent) for the
// per-project user path. The LayoutManager itself is process-local and does
// not persist its own state — it reads/writes .ini blobs via ImGui's
// LoadIniSettingsFromMemory / SaveIniSettingsToMemory.

#include "engine/core/error/result.h"
#include "engine/core/identity/project_id.h"

#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>

namespace duct::editor_framework {

class EditorPanelRegistry;

/// Session-independent project scope. Does not depend on EditorProjectSession;
/// callers adapt their project session into this value struct.
struct EditorLayoutProjectScope {
    core::ProjectId projectId = core::ProjectId::Null();
    std::filesystem::path projectRoot;
    std::filesystem::path
        projectRecommendedLayoutPath; // <ProjectRoot>/.duct/editor/default_layout.ini
    std::filesystem::path
        userProjectLayoutPath; // <UserConfig>/Duct/Editor/projects/<ProjectId>/layout.ini
};

struct EditorLayoutLoadDesc {
    std::optional<EditorLayoutProjectScope> projectScope;
    std::filesystem::path globalUserLayoutPath; // <UserConfig>/Duct/Editor/layout.ini
    bool forceBuiltInDefault = false;           // reset: true
};

struct EditorLayoutLoadReport {
    enum class Source {
        BuiltInDefault,
        ProjectRecommended,
        UserProject,
        GlobalUser
    } source = Source::BuiltInDefault;
    bool loaded = false;
    std::string message; // diagnostic on failure/degradation
    bool recovered = false;
};

struct EditorLayoutSaveDesc {
    std::optional<EditorLayoutProjectScope> projectScope;
    std::filesystem::path globalUserLayoutPath;
    enum class Target { UserProject, GlobalUser } target = Target::UserProject;
};

struct EditorBuiltInDefaultLayoutDesc {
    std::uint32_t dockspaceId = 0;
    float dockspaceWidth = 0.0F;
    float dockspaceHeight = 0.0F;
    const EditorPanelRegistry* panels = nullptr;
};

class EditorLayoutManager {
  public:
    EditorLayoutManager();
    ~EditorLayoutManager();

    EditorLayoutManager(const EditorLayoutManager&) = delete;
    auto operator=(const EditorLayoutManager&) -> EditorLayoutManager& = delete;
    EditorLayoutManager(EditorLayoutManager&&) noexcept;
    auto operator=(EditorLayoutManager&&) noexcept -> EditorLayoutManager&;

    /// Load dock state by priority (spec §9.3). Sets io.IniFilename = nullptr
    /// on first call (disables ImGui auto .ini). Requires a live ImGui context.
    /// On failure at a given priority, records a diagnostic and falls through
    /// to the next lower priority (recovered=true).
    [[nodiscard]] auto Load(EditorLayoutLoadDesc desc) -> Result<EditorLayoutLoadReport>;

    /// Save current dock state to the target path (atomic write). Uses
    /// ImGui::SaveIniSettingsToMemory to extract the blob.
    [[nodiscard]] auto Save(EditorLayoutSaveDesc desc) -> Result<void>;

    /// Discard current dock state and rebuild the built-in default layout via
    /// DockBuilder (spec §9.5). Requires a live ImGui context.
    [[nodiscard]] auto ResetToBuiltInDefault() -> Result<void>;

    /// Apply the DockBuilder default layout using panel stable labels from the
    /// registry. Called by ResetToBuiltInDefault and by Load when no user
    /// layout exists.
    [[nodiscard]] auto ApplyDockBuilderLayout(const EditorBuiltInDefaultLayoutDesc& desc)
        -> Result<void>;

    [[nodiscard]] auto NeedsBuiltInDefaultLayout() const noexcept -> bool;

    /// Generate the default layout .ini blob from the already-applied
    /// DockBuilder built-in default. Returns Err if the current ImGui context
    /// has not applied the built-in default layout; this prevents transient
    /// empty contexts from being serialized as project defaults.
    [[nodiscard]] auto BuildDefaultLayoutIni() const -> Result<std::string>;

    /// Convenience: write the already-applied default layout .ini to
    /// <ProjectRoot>/.duct/editor/default_layout.ini (atomic write).
    [[nodiscard]] auto
    WriteProjectRecommendedDefaultLayout(const std::filesystem::path& projectRoot) -> Result<void>;

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace duct::editor_framework
