#pragma once

#include "editor_pane_catalog.h"
#include "editor_workspace_model.h"
#include "engine/core/error/result.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <utility>
#include <variant>
#include <vector>

namespace duct::editor {

enum class EditorDockSplitDirection : std::uint8_t {
    None,
    Horizontal,
    Vertical,
};

enum class EditorDockPlacementRelative : std::uint8_t {
    Tab,
    Before,
    After,
};

struct EditorDockReturnAnchor {
    EditorWorkspaceInstanceId workspace;
    dgui::DguiDockSemanticNodeId parentNode;
    std::optional<EditorPaneInstanceId> sibling;
    EditorDockSplitDirection splitDirection = EditorDockSplitDirection::None;
    EditorDockPlacementRelative placement = EditorDockPlacementRelative::Tab;
    float splitRatio = 0.5F;
    std::size_t tabIndex = 0;
};

struct EditorPaneInstanceState {
    EditorPaneInstanceId id;
    EditorPaneKind kind = EditorPaneKind::Toolbox;
    EditorWorkspaceKind workspaceKind = EditorWorkspaceKind::Scene;
    EditorWorkspaceInstanceId workspace;
    dgui::DguiDockPaneId dockPane;
    std::optional<EditorWindowHostId> windowHost;
    std::optional<dgui::DguiDockHostId> dockHost;
    std::optional<EditorDockReturnAnchor> returnAnchor;
    bool open = true;
    bool toolboxContextDeckExpanded = true;
};

struct EditorPaneRuntimeState {
    std::vector<EditorPaneInstanceState> panes;
};

enum class EditorPaneRecoveryReason : std::uint8_t {
    MissingReturnAnchor,
    InvalidReturnAnchor,
};

struct EditorApplyPaneDockTopologyEffect {
    dgui::DguiDockTopologySnapshot topology;
};

struct EditorCreatePaneToolHostEffect {
    EditorWindowHostId windowHost;
    dgui::DguiDockHostId dockHost;
    dgui::DguiDockTopologySnapshot initialTopology;
    EditorPaneInstanceId pane;
};

struct EditorDestroyPaneToolHostEffect {
    EditorWindowHostId windowHost;
    dgui::DguiDockHostId dockHost;
};

struct EditorSetPanePreferredExtentEffect {
    EditorPaneInstanceId pane;
    EditorPaneExtent preferredExtent;
};

struct EditorPersistPaneLayoutEffect {};

using EditorPaneRuntimeEffect =
    std::variant<EditorApplyPaneDockTopologyEffect, EditorCreatePaneToolHostEffect,
                 EditorDestroyPaneToolHostEffect, EditorSetPanePreferredExtentEffect,
                 EditorPersistPaneLayoutEffect>;

struct EditorPaneRuntimeMutation {
    std::vector<EditorPaneRuntimeEffect> effects;
};

struct EditorPaneReturnResolution {
    EditorDockReturnAnchor anchor;
    bool usedPreset = false;
    std::optional<EditorPaneRecoveryReason> recoveryReason;
};

struct EditorRawFloatingNormalizationRequest {
    EditorPaneInstanceId pane;
    dgui::DguiDockTopologySnapshot sourceTopology;
    EditorWindowHostId targetWindowHost;
    dgui::DguiDockHostId targetDockHost;
    dgui::DguiDockSemanticNodeId targetRoot;
};

enum class EditorRawFloatingNormalizationState : std::uint8_t {
    Idle,
    AwaitingToolHostCreation,
};

class EditorPaneRuntime final {
  public:
    [[nodiscard]] static auto Create(EditorPaneCatalog catalog, EditorPaneRuntimeState initialState)
        -> Result<EditorPaneRuntime>;

    EditorPaneRuntime(const EditorPaneRuntime&) = delete;
    auto operator=(const EditorPaneRuntime&) -> EditorPaneRuntime& = delete;
    EditorPaneRuntime(EditorPaneRuntime&&) noexcept = default;
    auto operator=(EditorPaneRuntime&&) noexcept -> EditorPaneRuntime& = default;

    [[nodiscard]] auto State() const noexcept -> const EditorPaneRuntimeState& { return state_; }
    [[nodiscard]] auto Catalog() const noexcept -> const EditorPaneCatalog& { return catalog_; }
    [[nodiscard]] auto RawFloatingState() const noexcept -> EditorRawFloatingNormalizationState {
        return normalizationState_;
    }

    [[nodiscard]] auto RecordStableDockCommit(EditorPaneInstanceId pane,
                                              const dgui::DguiDockTopologySnapshot& topology)
        -> Result<void>;
    [[nodiscard]] auto
    ResolveReturnAnchor(EditorPaneInstanceId pane, EditorWorkspaceInstanceId targetWorkspace,
                        EditorWorkspaceKind targetWorkspaceKind,
                        const dgui::DguiDockTopologySnapshot& currentTopology) const
        -> Result<EditorPaneReturnResolution>;
    [[nodiscard]] auto ClosePane(EditorPaneInstanceId pane, EditorWindowHostKind hostKind,
                                 const dgui::DguiDockTopologySnapshot& topology)
        -> Result<EditorPaneRuntimeMutation>;
    [[nodiscard]] auto SetToolboxContextDeckExpanded(EditorPaneInstanceId pane, bool expanded)
        -> Result<EditorPaneRuntimeMutation>;

    [[nodiscard]] auto
    PrepareRawFloatingNormalization(EditorRawFloatingNormalizationRequest request)
        -> Result<EditorPaneRuntimeMutation>;
    [[nodiscard]] auto ConfirmRawFloatingNormalization() -> Result<EditorPaneRuntimeMutation>;
    [[nodiscard]] auto RejectRawFloatingNormalization() -> Result<void>;
    [[nodiscard]] auto AbortRawFloatingNormalizationAfterCreation()
        -> Result<EditorPaneRuntimeMutation>;

  private:
    EditorPaneRuntime(EditorPaneCatalog catalog, EditorPaneRuntimeState state)
        : catalog_(std::move(catalog)), state_(std::move(state)) {}

    void ResetNormalization() noexcept;

    EditorPaneCatalog catalog_;
    EditorPaneRuntimeState state_;
    EditorRawFloatingNormalizationState normalizationState_ =
        EditorRawFloatingNormalizationState::Idle;
    std::optional<EditorRawFloatingNormalizationRequest> pendingNormalization_;
    std::optional<dgui::DguiDockTopologySnapshot> pendingSourceCleanup_;
};

} // namespace duct::editor
