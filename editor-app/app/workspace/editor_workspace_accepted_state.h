#pragma once

#include "editor_scene_workspace_state.h"
#include "editor_workspace_state.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <variant>
#include <vector>

namespace duct::editor {

class FrozenPaneRegistry;

class WorkspaceRecoveryGroupId final {
  public:
    constexpr WorkspaceRecoveryGroupId() noexcept = default;
    explicit constexpr WorkspaceRecoveryGroupId(std::uint32_t value) noexcept
        : value_(value) {}

    [[nodiscard]] constexpr auto IsValid() const noexcept -> bool { return value_ != 0; }
    [[nodiscard]] constexpr auto Value() const noexcept -> std::uint32_t { return value_; }
    friend constexpr auto operator==(WorkspaceRecoveryGroupId,
                                     WorkspaceRecoveryGroupId) noexcept -> bool = default;

  private:
    std::uint32_t value_ = 0;
};

struct WorkspaceToolStationState {
    bool visible = true;
    bool contextDeckExpanded = false;
};

struct WorkspaceTabRecoveryCandidate {
    WorkspaceNodeId paneGroup;
    std::size_t tabIndex = 0;
};

struct WorkspaceSplitRecoveryCandidate {
    WorkspaceNodeId targetNode;
    WorkspaceSplitAxis axis = WorkspaceSplitAxis::LeftRight;
    WorkspaceSplitPlacement placement = WorkspaceSplitPlacement::After;
    float firstChildRatio = 0.5F;
};

enum class WorkspaceContainer : std::uint8_t {
    MainWorkArea,
    LeftSide,
    RightSide,
    BottomStrip,
};

[[nodiscard]] constexpr auto IsWorkspaceContainer(WorkspaceContainer container) noexcept
    -> bool {
    return container == WorkspaceContainer::MainWorkArea ||
           container == WorkspaceContainer::LeftSide ||
           container == WorkspaceContainer::RightSide ||
           container == WorkspaceContainer::BottomStrip;
}

struct WorkspaceContainerRecoveryCandidate {
    WorkspaceContainer container = WorkspaceContainer::MainWorkArea;
};

using WorkspaceRecoveryCandidate =
    std::variant<WorkspaceTabRecoveryCandidate, WorkspaceSplitRecoveryCandidate,
                 WorkspaceContainerRecoveryCandidate>;

struct WorkspaceDockedPaneRecovery {
    std::vector<WorkspaceRecoveryCandidate> candidates;
};

struct WorkspaceFloatingPaneRecovery {
    WorkspaceRecoveryGroupId group;
};

using WorkspacePaneRecovery =
    std::variant<WorkspaceDockedPaneRecovery, WorkspaceFloatingPaneRecovery>;

struct WorkspaceHiddenPaneState {
    PaneStableKey pane;
    WorkspacePaneRecovery recovery;
};

struct WorkspaceRecoveryTreeBlueprint {
    WorkspaceNodeId root;
    WorkspaceNodeArena nodes;
};

struct WorkspaceStoredFloatingRecoveryPlacement {
    WorkspaceLogicalRect logicalRect;
};

struct WorkspaceVisibleFloatingRecoveryPlacement {
    WorkspaceNodeId root;
};

using WorkspaceFloatingRecoveryPlacement =
    std::variant<WorkspaceStoredFloatingRecoveryPlacement,
                 WorkspaceVisibleFloatingRecoveryPlacement>;

struct WorkspaceFloatingRecoveryGroup {
    WorkspaceRecoveryGroupId id;
    WorkspaceRecoveryTreeBlueprint blueprint;
    WorkspaceFloatingRecoveryPlacement placement;
};

struct WorkspaceHiddenState {
    std::vector<WorkspaceHiddenPaneState> panes{};
    std::vector<WorkspaceFloatingRecoveryGroup> floatingGroups{};
};

struct WorkspaceAcceptedState {
    WorkspaceLayout layout{};
    SceneWorkspaceAnchors anchors{};
    WorkspaceToolStationState toolStation{};
    WorkspaceHiddenState hidden{};
};

[[nodiscard]] auto
ValidateWorkspaceAcceptedState(const WorkspaceAcceptedState& state,
                                     const FrozenPaneRegistry& paneRegistry) -> Result<void>;

} // namespace duct::editor
