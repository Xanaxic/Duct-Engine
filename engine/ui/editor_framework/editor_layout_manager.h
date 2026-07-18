#pragma once

// Editor Layout Manager owns Duct's versioned layout envelope, source
// precedence, diagnostics, and atomic persistence. Dear ImGui docking state
// remains opaque and is handled only through DGUI.

#include "engine/core/error/result.h"
#include "engine/core/identity/project_id.h"
#include "engine/ui/dgui/dgui_dock_layout_service.h"
#include "engine/ui/editor_framework/editor_panel_registry.h"

#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace duct::editor_framework {

/// Session-independent project scope. Does not depend on EditorProjectSession;
/// callers adapt their project session into this value struct.
struct EditorLayoutProjectScope {
    core::ProjectId projectId = core::ProjectId::Null();
    std::filesystem::path projectRoot{};
    std::filesystem::path projectRecommendedLayoutPath{};
    std::filesystem::path userProjectLayoutPath{};
};

struct EditorLayoutLoadDesc {
    std::optional<EditorLayoutProjectScope> projectScope{};
    std::filesystem::path globalUserLayoutPath{};
    bool forceBuiltInDefault = false;
};

struct EditorLayoutLoadReport {
    enum class Source {
        BuiltInDefault,
        ProjectRecommended,
        UserProject,
        GlobalUser,
    } source = Source::BuiltInDefault;

    enum class RecoveryReason {
        None,
        Missing,
        InvalidDuctLayout,
        UnsupportedOrNativeLayout,
        IoError,
    } recoveryReason = RecoveryReason::None;

    bool loaded = false;
    std::string message;
    bool recovered = false;
};

struct EditorLayoutSaveDesc {
    std::optional<EditorLayoutProjectScope> projectScope{};
    std::filesystem::path globalUserLayoutPath{};

    enum class Target {
        UserProject,
        GlobalUser,
    } target = Target::UserProject;
};

struct EditorPanelOpenStateSnapshot {
    std::string stablePanelId;
    bool open = true;
};

/// Memory-only live layout value. It intentionally contains no native dock ID
/// and can be restored only after a new DGUI generation has been initialized.
struct EditorLayoutSnapshot {
    dgui::DguiDockLayoutBlob dockLayout;
    std::vector<EditorPanelOpenStateSnapshot> panelStates{};
};

struct EditorBuiltInDefaultLayoutDesc {
    const dgui::DguiContext* context = nullptr;
    dgui::DguiDockspaceHandle dockspace{};
    dgui::DguiDockLayoutService* dockService = nullptr;
    EditorPanelRegistry* panels = nullptr;
};

[[nodiscard]] auto ToDguiDockPlacement(EditorDockSlot slot) -> dgui::DguiDockPlacement;

class EditorLayoutManager {
  public:
    EditorLayoutManager();
    ~EditorLayoutManager();

    EditorLayoutManager(const EditorLayoutManager&) = delete;
    auto operator=(const EditorLayoutManager&) -> EditorLayoutManager& = delete;
    EditorLayoutManager(EditorLayoutManager&&) noexcept;
    auto operator=(EditorLayoutManager&&) noexcept -> EditorLayoutManager&;

    /// Select and parse a persisted layout according to the documented source
    /// priority. This only stages a snapshot; native restore is explicit.
    [[nodiscard]] auto Load(EditorLayoutLoadDesc desc) -> Result<EditorLayoutLoadReport>;

    /// Restore the snapshot selected by Load after the current DGUI generation
    /// exists. Missing layouts leave the built-in-default request pending.
    [[nodiscard]] auto RestoreLoadedLayout(dgui::DguiDockLayoutService& dockService,
                                           EditorPanelRegistry& panels) -> Result<void>;

    /// Capture the current live DGUI generation without writing to disk.
    [[nodiscard]] auto CaptureSnapshot(dgui::DguiDockLayoutService& dockService,
                                       const EditorPanelRegistry& panels) const
        -> Result<EditorLayoutSnapshot>;

    /// Restore a memory snapshot into the current DGUI generation. Unknown
    /// panel names are diagnosed and skipped; current panels not represented in
    /// the snapshot remain at their defaults.
    [[nodiscard]] auto RestoreSnapshot(const EditorLayoutSnapshot& snapshot,
                                       dgui::DguiDockLayoutService& dockService,
                                       EditorPanelRegistry& panels) -> Result<void>;

    /// Persist an explicitly captured layout snapshot by atomic replacement.
    [[nodiscard]] auto Save(EditorLayoutSaveDesc desc, const EditorLayoutSnapshot& snapshot)
        -> Result<void>;

    /// Request an immediate built-in layout reset. EditorShell applies it after
    /// it has created the current frame's opaque DGUI dockspace handle.
    [[nodiscard]] auto ResetToBuiltInDefault() -> Result<void>;

    [[nodiscard]] auto ApplyBuiltInDefaultLayout(const EditorBuiltInDefaultLayoutDesc& desc)
        -> Result<void>;

    [[nodiscard]] auto NeedsBuiltInDefaultLayout() const noexcept -> bool;

    /// Serialize the most recently applied built-in layout as a Duct-owned v2
    /// envelope. This never exposes the DGUI native payload format directly.
    [[nodiscard]] auto BuildDefaultLayoutIni() const -> Result<std::string>;

    [[nodiscard]] auto
    WriteProjectRecommendedDefaultLayout(const std::filesystem::path& projectRoot) -> Result<void>;

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace duct::editor_framework
