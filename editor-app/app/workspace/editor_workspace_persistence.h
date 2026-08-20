#pragma once

#include "editor_pane_runtime.h"
#include "editor_workspace_model.h"
#include "engine/core/error/result.h"
#include "engine/platform/display.h"
#include "engine/platform/window_chrome.h"
#include "engine/ui/dgui/dgui_dock_runtime.h"
#include "engine/ui/editor_framework/editor_document_id.h"

#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace duct::editor {

struct EditorPersistedWindowPlacement {
    platform::WindowPlacement logicalPlacement;
    platform::DesktopLogicalRect sourceUsableBounds;
    float sourceDpiScale = 1.0F;
};

struct EditorWindowHostRecord {
    EditorWindowHostId id;
    EditorWindowHostKind kind = EditorWindowHostKind::PrimaryEditor;
    std::string stableId{};
    std::optional<dgui::DguiDockHostId> dockHost{};
    std::string dockHostStableId{};
    std::optional<EditorPersistedWindowPlacement> placement{};
};

struct EditorWorkspaceDockRegionRecord {
    EditorDockRegion region = EditorDockRegion::Documents;
    dgui::DguiDockHostId dockHost;
    std::string dockHostStableId;
    std::string presetId;
};

struct EditorWorkspaceRecord {
    EditorWorkspaceInstanceId id;
    EditorWorkspaceKind kind = EditorWorkspaceKind::Scene;
    std::string stableId{};
    std::vector<EditorWorkspaceDockRegionRecord> dockRegions{};
    EditorWorkspaceShellState shellState{};
    std::optional<editor_framework::EditorDocumentId> documentBinding{};
};

struct EditorPaneRecord {
    std::string stableId;
    EditorPaneInstanceState state;
};

struct EditorWorkspaceLayoutDocument {
    static constexpr std::uint32_t kSchemaVersion = 4;

    std::uint32_t schemaVersion = kSchemaVersion;
    std::vector<EditorWindowHostRecord> hosts;
    EditorWorkspaceRuntimeState workspaceRuntime;
    std::vector<EditorWorkspaceRecord> workspaces;
    std::vector<EditorPaneRecord> panes;
    std::optional<EditorWorkspaceInstanceId> activeWorkspace;
    std::optional<EditorPaneInstanceId> activePane;
};

struct EditorDockHostLayoutRecord {
    dgui::DguiDockHostId dockHost;
    std::optional<dgui::DguiScopedDockLayoutBlob> blob{};
};

struct EditorWorkspaceLayoutBundle {
    /// Owning generation-boundary snapshot. It contains no borrowed DGUI/native state and remains
    /// valid while the previous UI generation is drained and destroyed.
    EditorWorkspaceLayoutDocument product;
    std::vector<EditorDockHostLayoutRecord> dockHosts{};
    std::vector<std::string> diagnostics{};
};

enum class EditorDockHostCaptureMode : std::uint8_t {
    ProductOnly,
    NativeSnapshot,
};

struct EditorDockHostCaptureSource {
    dgui::DguiDockHostId dockHost;
    EditorDockHostCaptureMode mode = EditorDockHostCaptureMode::ProductOnly;
    const dgui::DguiDockRuntime* runtime = nullptr;
};

enum class EditorDockHostRestoreMode : std::uint8_t {
    NativeBlob,
    DeterministicPreset,
};

struct EditorDockHostRestoreDecision {
    dgui::DguiDockHostId dockHost;
    EditorDockHostRestoreMode mode = EditorDockHostRestoreMode::DeterministicPreset;
    std::optional<dgui::DguiScopedDockLayoutBlob> blob{};
    std::string diagnostic{};
};

struct EditorWorkspaceLayoutRestorePlan {
    EditorWorkspaceLayoutDocument product;
    std::vector<EditorDockHostRestoreDecision> dockHosts{};
    std::vector<std::string> diagnostics{};
};

struct EditorResolvedWindowPlacement {
    platform::WindowPlacement logicalPlacement;
    platform::DisplayId display;
    float dpiScale = 1.0F;
    bool recovered = false;
    std::string diagnostic{};
};

[[nodiscard]] auto
ValidateEditorWorkspaceLayoutDocument(const EditorWorkspaceLayoutDocument& document)
    -> Result<void>;

[[nodiscard]] auto
CaptureEditorWorkspaceLayout(EditorWorkspaceLayoutDocument product,
                             std::span<const EditorDockHostCaptureSource> dockHosts)
    -> Result<EditorWorkspaceLayoutBundle>;

/// Validate product state first, then classify each host blob independently. Native corruption
/// never mutates the returned product document; its host receives an explicit preset decision.
[[nodiscard]] auto PrepareEditorWorkspaceLayoutRestore(const EditorWorkspaceLayoutBundle& bundle)
    -> Result<EditorWorkspaceLayoutRestorePlan>;

/// Resolve persistent logical coordinates against the current display topology. DisplayId is
/// process-local and is deliberately never serialized.
[[nodiscard]] auto
ResolveEditorPersistedWindowPlacement(const EditorPersistedWindowPlacement& persisted,
                                      std::span<const platform::DisplaySnapshot> displays)
    -> Result<EditorResolvedWindowPlacement>;

[[nodiscard]] auto SerializeEditorWorkspaceLayout(const EditorWorkspaceLayoutBundle& bundle)
    -> Result<std::string>;
[[nodiscard]] auto DeserializeEditorWorkspaceLayout(std::string_view text)
    -> Result<EditorWorkspaceLayoutBundle>;
[[nodiscard]] auto SaveEditorWorkspaceLayoutAtomic(const EditorWorkspaceLayoutBundle& bundle,
                                                   const std::filesystem::path& path)
    -> Result<void>;
[[nodiscard]] auto LoadEditorWorkspaceLayout(const std::filesystem::path& path)
    -> Result<EditorWorkspaceLayoutBundle>;

} // namespace duct::editor
