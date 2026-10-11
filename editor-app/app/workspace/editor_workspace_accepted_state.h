#pragma once

#include "editor-app/app/workbench/viewport/editor_viewport_state.h"
#include "editor_scene_workspace_state.h"
#include "editor_workspace_state.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <variant>
#include <vector>

namespace duct::editor {
class FrozenPaneRegistry;
}

namespace duct::editor::workspace {

class RecoveryGroupId final {
  public:
    constexpr RecoveryGroupId() noexcept = default;
    explicit constexpr RecoveryGroupId(std::uint32_t value) noexcept : value_(value) {}

    [[nodiscard]] constexpr auto IsValid() const noexcept -> bool { return value_ != 0; }
    [[nodiscard]] constexpr auto Value() const noexcept -> std::uint32_t { return value_; }
    friend constexpr auto operator==(RecoveryGroupId, RecoveryGroupId) noexcept -> bool = default;

  private:
    std::uint32_t value_ = 0;
};

struct ToolStationState {
    bool visible = true;
    bool contextDeckExpanded = false;
};

struct TabRecoveryCandidate {
    NodeId paneGroup;
    std::size_t tabIndex = 0;
};

struct SplitRecoveryCandidate {
    NodeId targetNode;
    SplitAxis axis = SplitAxis::LeftRight;
    SplitPlacement placement = SplitPlacement::After;
    float firstChildRatio = 0.5F;
};

enum class Container : std::uint8_t {
    MainWorkArea,
    LeftSide,
    RightSide,
    BottomStrip,
};

[[nodiscard]] constexpr auto IsContainer(Container container) noexcept -> bool {
    return container == Container::MainWorkArea || container == Container::LeftSide ||
           container == Container::RightSide || container == Container::BottomStrip;
}

struct ContainerRecoveryCandidate {
    Container container = Container::MainWorkArea;
};

using RecoveryCandidate =
    std::variant<TabRecoveryCandidate, SplitRecoveryCandidate, ContainerRecoveryCandidate>;

struct DockedPaneRecovery {
    std::vector<RecoveryCandidate> candidates;
};

struct FloatingPaneRecovery {
    RecoveryGroupId group;
};

using PaneRecovery = std::variant<DockedPaneRecovery, FloatingPaneRecovery>;

struct HiddenPaneState {
    PaneStableKey pane;
    PaneRecovery recovery;
};

struct RecoveryTreeBlueprint {
    NodeId root;
    NodeArena nodes;
};

struct StoredFloatingRecoveryPlacement {
    LogicalRect logicalRect;
};

struct VisibleFloatingRecoveryPlacement {
    NodeId root;
};

using FloatingRecoveryPlacement =
    std::variant<StoredFloatingRecoveryPlacement, VisibleFloatingRecoveryPlacement>;

struct FloatingRecoveryGroup {
    RecoveryGroupId id;
    RecoveryTreeBlueprint blueprint;
    FloatingRecoveryPlacement placement;
};

struct HiddenState {
    std::vector<HiddenPaneState> panes{};
    std::vector<FloatingRecoveryGroup> floatingGroups{};
};

struct AcceptedState {
    Layout layout{};
    SceneWorkspaceAnchors anchors{};
    ToolStationState toolStation{};
    HiddenState hidden{};
    // Codec load/save carrier. Session clears this; ViewportController owns live viewport state.
    std::optional<ViewportWorkspaceState> viewport{ViewportWorkspaceState{}};
};

[[nodiscard]] auto ValidateAcceptedState(const AcceptedState& state,
                                         const FrozenPaneRegistry& paneRegistry) -> Result<void>;

} // namespace duct::editor::workspace
