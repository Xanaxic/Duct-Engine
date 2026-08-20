#pragma once

#include "editor_pane_identity.h"
#include "editor_pane_registry.h"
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
    EditorDockRegion region = EditorDockRegion::Documents;
    std::optional<EditorPaneInstanceId> sibling{};
    EditorDockSplitDirection splitDirection = EditorDockSplitDirection::None;
    EditorDockPlacementRelative placement = EditorDockPlacementRelative::Tab;
    float splitRatio = 0.5F;
    std::size_t tabIndex = 0;
};

[[nodiscard]] auto IsValidEditorDockReturnAnchor(const EditorDockReturnAnchor& anchor) noexcept
    -> bool;

struct EditorPaneInstanceState {
    EditorPaneInstanceId id;
    EditorPaneStableKey stableKey{};
    EditorWorkspaceKind workspaceKind = EditorWorkspaceKind::Scene;
    EditorWorkspaceInstanceId workspace;
    dgui::DguiDockPaneId dockPane;
    std::optional<EditorWindowHostId> windowHost{};
    std::optional<dgui::DguiDockHostId> dockHost{};
    std::optional<EditorDockReturnAnchor> returnAnchor{};
    bool open = true;
};

struct EditorPaneRuntimeState {
    std::vector<EditorPaneInstanceState> panes;
};

enum class EditorPaneRecoveryReason : std::uint8_t {
    MissingReturnAnchor,
    ReturnAnchorUnavailable,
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

struct EditorPersistPaneLayoutEffect {};

using EditorPaneRuntimeEffect =
    std::variant<EditorApplyPaneDockTopologyEffect, EditorCreatePaneToolHostEffect,
                 EditorDestroyPaneToolHostEffect, EditorPersistPaneLayoutEffect>;

struct EditorPaneRuntimeMutation {
    std::vector<EditorPaneRuntimeEffect> effects;
};

struct EditorPaneReturnResolution {
    EditorDockReturnAnchor anchor;
    bool usedPreset = false;
    std::optional<EditorPaneRecoveryReason> recoveryReason{};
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
    [[nodiscard]] static auto Create(const FrozenEditorPaneRegistry& registry,
                                     EditorPaneRuntimeState initialState)
        -> Result<EditorPaneRuntime>;

    EditorPaneRuntime(const EditorPaneRuntime&) = delete;
    auto operator=(const EditorPaneRuntime&) -> EditorPaneRuntime& = delete;
    EditorPaneRuntime(EditorPaneRuntime&&) noexcept = default;
    auto operator=(EditorPaneRuntime&&) noexcept -> EditorPaneRuntime& = default;

    [[nodiscard]] auto State() const noexcept -> const EditorPaneRuntimeState& { return state_; }
    [[nodiscard]] auto PaneRegistry() const noexcept -> const FrozenEditorPaneRegistry& {
        return *registry_;
    }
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
    [[nodiscard]] auto ShowPane(EditorPaneInstanceId pane, EditorWindowHostId windowHost,
                                dgui::DguiDockHostId dockHost) -> Result<bool>;
    [[nodiscard]] auto
    PrepareRawFloatingNormalization(EditorRawFloatingNormalizationRequest request)
        -> Result<EditorPaneRuntimeMutation>;
    [[nodiscard]] auto ConfirmRawFloatingNormalization() -> Result<EditorPaneRuntimeMutation>;
    [[nodiscard]] auto RejectRawFloatingNormalization() -> Result<void>;
    [[nodiscard]] auto AbortRawFloatingNormalizationAfterCreation()
        -> Result<EditorPaneRuntimeMutation>;

  private:
    EditorPaneRuntime(const FrozenEditorPaneRegistry* registry, EditorPaneRuntimeState state)
        : registry_(registry), state_(std::move(state)) {}

    void ResetNormalization() noexcept;

    const FrozenEditorPaneRegistry* registry_ = nullptr;
    EditorPaneRuntimeState state_;
    EditorRawFloatingNormalizationState normalizationState_ =
        EditorRawFloatingNormalizationState::Idle;
    std::optional<EditorRawFloatingNormalizationRequest> pendingNormalization_;
    std::optional<dgui::DguiDockTopologySnapshot> pendingSourceCleanup_;
};

} // namespace duct::editor
