#pragma once

// Editor Layout Manager — sole owner of editor dock-layout state.
//
// Core contract (spec §9.7): native layout persistence is disabled outside
// this manager. All dock-state load/save/reset timing is controlled here. This prevents "reset
// layout" and "persisted user layout" from fighting each other.
//
// Load priority (high → low, spec §9.3):
//   1. User project layout      (<UserConfig>/Duct/Editor/projects/<ProjectId>/layout.ini)
//   2. Project-recommended      (<ProjectRoot>/.duct/editor/default_layout.ini)
//   3. Global user layout        (<UserConfig>/Duct/Editor/layout.ini)
//   4. Built-in default          (programmatic DGUI layout, spec §9.5)
//
// The built-in layout only runs when there is no saved user layout OR on
// explicit reset — never every frame (would overwrite user-dragged layouts).
//
// Identity model: layout paths use core::ProjectId (persistent) for the
// per-project user path. The LayoutManager itself is process-local and does
// not persist its own state — it reads/writes Duct-owned layout blobs.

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
    enum class RecoveryReason {
        None,
        Missing,
        InvalidDuctLayout,
        UnsupportedOrNativeLayout,
        IoError
    } recoveryReason = RecoveryReason::None;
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

    /// Load dock state by priority (spec §9.3). Requires the owning DGUI
    /// layout context.
    /// On failure at a given priority, records a diagnostic and falls through
    /// to the next lower priority (recovered=true).
    [[nodiscard]] auto Load(EditorLayoutLoadDesc desc) -> Result<EditorLayoutLoadReport>;

    /// Save current dock state to the target path (atomic write).
    [[nodiscard]] auto Save(EditorLayoutSaveDesc desc) -> Result<void>;

    /// Discard current dock state and rebuild the built-in default layout via
    /// DGUI (spec §9.5).
    [[nodiscard]] auto ResetToBuiltInDefault() -> Result<void>;

    /// Build the Duct-owned default layout blob using panel stable names from
    /// the registry. This does not call native DockBuilder/ini APIs.
    [[nodiscard]] auto ApplyBuiltInDefaultLayout(const EditorBuiltInDefaultLayoutDesc& desc)
        -> Result<void>;

    [[nodiscard]] auto NeedsBuiltInDefaultLayout() const noexcept -> bool;

    /// Generate the default layout blob from the already-applied built-in
    /// default. Returns Err if the current DGUI layout state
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
