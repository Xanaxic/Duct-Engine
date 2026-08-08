#pragma once

#include "editor-app/app/workspace/editor_pane_runtime.h"
#include "editor-app/app/workspace/editor_workspace_presets.h"
#include "editor-app/app/workspace/editor_workspace_runtime.h"
#include "engine/ui/dgui/dgui_dock_runtime.h"

#include <array>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <utility>
#include <vector>

namespace duct::editor {

struct EditorUiPreviewDockWorkspaceState {
    EditorWorkspaceKind kind = EditorWorkspaceKind::Scene;
    EditorWorkspaceInstanceId workspace;
    dgui::DguiDockHostId dockHost;
    std::optional<dgui::DguiDockTopologySnapshot> topology{};
    dgui::DguiVec2 presetExtent{};
    std::uint64_t topologyRevision = 1;
    bool presetDirty = true;
    bool appliedWorkTrayOpen = true;
    float rememberedWorkTrayHeight = 300.0F;
};

class EditorUiPreviewDocking final {
  public:
    [[nodiscard]] static auto Create() -> Result<EditorUiPreviewDocking>;

    EditorUiPreviewDocking(const EditorUiPreviewDocking&) = delete;
    auto operator=(const EditorUiPreviewDocking&) -> EditorUiPreviewDocking& = delete;
    EditorUiPreviewDocking(EditorUiPreviewDocking&&) noexcept = default;
    auto operator=(EditorUiPreviewDocking&&) noexcept -> EditorUiPreviewDocking& = default;

    [[nodiscard]] auto DockRuntime() noexcept -> dgui::DguiDockRuntime& { return dockRuntime_; }
    [[nodiscard]] auto PaneRuntime() noexcept -> EditorPaneRuntime& { return paneRuntime_; }
    [[nodiscard]] auto WorkspaceRuntime() noexcept -> EditorWorkspaceRuntime& {
        return workspaceRuntime_;
    }

    [[nodiscard]] auto Workspace(EditorWorkspaceKind kind)
        -> Result<std::reference_wrapper<EditorUiPreviewDockWorkspaceState>>;
    [[nodiscard]] auto Panes(EditorWorkspaceKind kind) const
        -> std::vector<std::reference_wrapper<const EditorPaneInstanceState>>;
    [[nodiscard]] auto EnsurePreset(EditorWorkspaceKind kind, dgui::DguiVec2 extent)
        -> Result<void>;
    [[nodiscard]] auto ActivateWorkspace(EditorWorkspaceKind kind) -> Result<void>;
    [[nodiscard]] auto SetToolboxExpanded(EditorWorkspaceKind kind, bool expanded) -> Result<void>;
    [[nodiscard]] auto SynchronizeWorkTrayOpen(EditorWorkspaceKind kind, bool open, float uiScale,
                                               float collapsedExtent) -> Result<void>;
    [[nodiscard]] auto SetActiveDocument(EditorWorkspaceKind kind,
                                         dgui::DguiDockSemanticNodeId node,
                                         dgui::DguiDockPaneId pane) -> Result<void>;
    [[nodiscard]] auto ClosePane(EditorWorkspaceKind kind, EditorPaneInstanceId pane,
                                 const dgui::DguiDockTopologySnapshot& topology) -> Result<void>;
    [[nodiscard]] auto ObserveTopology(EditorWorkspaceKind kind,
                                       dgui::DguiDockTopologySnapshot topology) -> Result<void>;

  private:
    EditorUiPreviewDocking(EditorWorkspaceRuntime workspaceRuntime, EditorPaneRuntime paneRuntime,
                           std::array<EditorUiPreviewDockWorkspaceState, 4> workspaces)
        : workspaceRuntime_(std::move(workspaceRuntime)), paneRuntime_(std::move(paneRuntime)),
          workspaces_(std::move(workspaces)) {}

    EditorWorkspaceRuntime workspaceRuntime_;
    EditorPaneRuntime paneRuntime_;
    dgui::DguiDockRuntime dockRuntime_;
    std::array<EditorUiPreviewDockWorkspaceState, 4> workspaces_;
};

} // namespace duct::editor
