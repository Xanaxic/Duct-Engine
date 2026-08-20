#pragma once

#include "editor_workspace_persistence.h"
#include "editor_workspace_presets.h"
#include "editor_workspace_runtime.h"

#include <array>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace duct::editor {

struct EditorShowPaneResult {
    bool topologyChanged = false;
    std::optional<EditorPaneRecoveryReason> recoveryReason;
};

struct EditorPaneFocusObservation {
    EditorPaneInstanceId pane;
    bool focused = false;
    bool activeTab = false;
};

struct EditorDockRegionMaterialization {
    EditorDockRegion region = EditorDockRegion::Documents;
    std::uint64_t topologyRevision = 0;
};

class EditorSceneWorkspaceDocking final {
  public:
    [[nodiscard]] static auto
    Create(EditorWorkspaceLayoutDocument document, const FrozenEditorPaneRegistry& paneRegistry,
           std::optional<EditorPaneStableKey> preferredInitialUtilityPane = std::nullopt)
        -> Result<EditorSceneWorkspaceDocking>;

    EditorSceneWorkspaceDocking(const EditorSceneWorkspaceDocking&) = delete;
    auto operator=(const EditorSceneWorkspaceDocking&) -> EditorSceneWorkspaceDocking& = delete;
    EditorSceneWorkspaceDocking(EditorSceneWorkspaceDocking&&) noexcept = default;
    auto operator=(EditorSceneWorkspaceDocking&&) noexcept
        -> EditorSceneWorkspaceDocking& = default;

    [[nodiscard]] auto Document() const -> EditorWorkspaceLayoutDocument;
    [[nodiscard]] auto PaneState() const noexcept -> const EditorPaneRuntimeState&;
    [[nodiscard]] auto Pane(const EditorPaneStableKey& stableKey) const
        -> Result<std::reference_wrapper<const EditorPaneInstanceState>>;
    [[nodiscard]] auto Panes(EditorDockRegion region) const
        -> Result<std::vector<std::reference_wrapper<const EditorPaneInstanceState>>>;

    [[nodiscard]] auto EnsurePresets() -> Result<void>;
    [[nodiscard]] auto Host(EditorDockRegion region) const -> Result<dgui::DguiDockHostId>;
    [[nodiscard]] auto HostStableId(EditorDockRegion region) const -> Result<std::string_view>;
    [[nodiscard]] auto Topology(EditorDockRegion region) const
        -> Result<std::reference_wrapper<const dgui::DguiDockTopologySnapshot>>;
    [[nodiscard]] auto TopologyRevision(EditorDockRegion region) const -> Result<std::uint64_t>;
    [[nodiscard]] auto ObserveTopology(EditorDockRegion region,
                                       dgui::DguiDockTopologySnapshot topology) -> Result<void>;
    [[nodiscard]] auto ClosePane(EditorPaneInstanceId pane,
                                 const dgui::DguiDockTopologySnapshot& topology) -> Result<void>;
    [[nodiscard]] auto HidePane(EditorPaneInstanceId pane) -> Result<void>;
    [[nodiscard]] auto ShowPane(EditorPaneInstanceId pane) -> Result<EditorShowPaneResult>;
    [[nodiscard]] auto ResetWorkspaceLayout() -> Result<void>;
    [[nodiscard]] auto PendingPaneFocus() const noexcept -> std::optional<EditorPaneInstanceId> {
        return pendingPaneFocus_;
    }
    [[nodiscard]] auto ObservePaneFocus(EditorPaneFocusObservation observation) -> Result<bool>;
    [[nodiscard]] auto FinalizeFrameMaterialization(
        std::span<const EditorDockRegionMaterialization> materializedRegions) -> Result<void>;

    [[nodiscard]] auto ShellState() const noexcept -> const EditorWorkspaceShellState&;
    [[nodiscard]] auto SetShellState(EditorWorkspaceShellState state) -> Result<void>;

    [[nodiscard]] auto CaptureLayout() const -> Result<EditorWorkspaceLayoutBundle>;
    [[nodiscard]] auto RestoreNativeLayout(const EditorWorkspaceLayoutRestorePlan& plan)
        -> Result<void>;

    [[nodiscard]] auto Runtime() noexcept -> dgui::DguiDockRuntime& { return dockRuntime_; }
    [[nodiscard]] auto Runtime() const noexcept -> const dgui::DguiDockRuntime& {
        return dockRuntime_;
    }
    [[nodiscard]] auto PaneRegistry() const noexcept -> const FrozenEditorPaneRegistry& {
        return paneRuntime_.PaneRegistry();
    }

  private:
    struct RegionState {
        EditorDockRegion region = EditorDockRegion::Documents;
        dgui::DguiDockHostId host;
        std::string stableId;
        std::optional<dgui::DguiDockTopologySnapshot> topology{};
        std::uint64_t topologyRevision = 1;
        std::optional<std::uint64_t> acceptedNativeRevision{};
        std::optional<std::uint64_t> capturableNativeRevision{};
        bool presetDirty = true;
    };

    EditorSceneWorkspaceDocking(EditorWorkspaceLayoutDocument document,
                                EditorWorkspaceRuntime workspaceRuntime,
                                EditorPaneRuntime paneRuntime, std::array<RegionState, 3> regions,
                                std::optional<EditorPaneStableKey> preferredInitialUtilityPane)
        : document_(std::move(document)), workspaceRuntime_(std::move(workspaceRuntime)),
          paneRuntime_(std::move(paneRuntime)), regions_(std::move(regions)),
          preferredInitialUtilityPane_(preferredInitialUtilityPane) {}

    [[nodiscard]] auto Region(EditorDockRegion region)
        -> Result<std::reference_wrapper<RegionState>>;
    [[nodiscard]] auto Region(EditorDockRegion region) const
        -> Result<std::reference_wrapper<const RegionState>>;
    [[nodiscard]] auto Workspace() -> EditorWorkspaceRecord&;
    [[nodiscard]] auto Workspace() const -> const EditorWorkspaceRecord&;

    EditorWorkspaceLayoutDocument document_{};
    EditorWorkspaceRuntime workspaceRuntime_;
    EditorPaneRuntime paneRuntime_;
    std::array<RegionState, 3> regions_{};
    dgui::DguiDockRuntime dockRuntime_{};
    std::optional<EditorPaneStableKey> preferredInitialUtilityPane_{};
    std::optional<EditorPaneInstanceId> pendingPaneFocus_{};
};

} // namespace duct::editor
