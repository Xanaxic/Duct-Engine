#pragma once

#include "editor_scene_workspace_state.h"
#include "editor_workspace_state.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <variant>
#include <vector>

namespace duct::editor {

class FrozenEditorPaneRegistry;

class EditorWorkspaceRecoveryGroupId final {
  public:
    constexpr EditorWorkspaceRecoveryGroupId() noexcept = default;
    explicit constexpr EditorWorkspaceRecoveryGroupId(std::uint32_t value) noexcept
        : value_(value) {}

    [[nodiscard]] constexpr auto IsValid() const noexcept -> bool { return value_ != 0; }
    [[nodiscard]] constexpr auto Value() const noexcept -> std::uint32_t { return value_; }
    friend constexpr auto operator==(EditorWorkspaceRecoveryGroupId,
                                     EditorWorkspaceRecoveryGroupId) noexcept -> bool = default;

  private:
    std::uint32_t value_ = 0;
};

struct EditorWorkspaceToolStationState {
    bool visible = true;
    bool contextDeckExpanded = false;
};

struct EditorWorkspaceTabRecoveryCandidate {
    EditorWorkspaceNodeId paneGroup;
    std::size_t tabIndex = 0;
};

struct EditorWorkspaceSplitRecoveryCandidate {
    EditorWorkspaceNodeId targetNode;
    EditorWorkspaceSplitAxis axis = EditorWorkspaceSplitAxis::LeftRight;
    EditorWorkspaceSplitPlacement placement = EditorWorkspaceSplitPlacement::After;
    float firstChildRatio = 0.5F;
};

enum class EditorWorkspaceContainer : std::uint8_t {
    MainWorkArea,
    LeftSide,
    RightSide,
    BottomStrip,
};

[[nodiscard]] constexpr auto IsWorkspaceContainer(EditorWorkspaceContainer container) noexcept
    -> bool {
    return container == EditorWorkspaceContainer::MainWorkArea ||
           container == EditorWorkspaceContainer::LeftSide ||
           container == EditorWorkspaceContainer::RightSide ||
           container == EditorWorkspaceContainer::BottomStrip;
}

struct EditorWorkspaceContainerRecoveryCandidate {
    EditorWorkspaceContainer container = EditorWorkspaceContainer::MainWorkArea;
};

using EditorWorkspaceRecoveryCandidate =
    std::variant<EditorWorkspaceTabRecoveryCandidate, EditorWorkspaceSplitRecoveryCandidate,
                 EditorWorkspaceContainerRecoveryCandidate>;

struct EditorWorkspaceDockedPaneRecovery {
    std::vector<EditorWorkspaceRecoveryCandidate> candidates;
};

struct EditorWorkspaceFloatingPaneRecovery {
    EditorWorkspaceRecoveryGroupId group;
};

using EditorWorkspacePaneRecovery =
    std::variant<EditorWorkspaceDockedPaneRecovery, EditorWorkspaceFloatingPaneRecovery>;

struct EditorWorkspaceHiddenPaneState {
    EditorPaneStableKey pane;
    EditorWorkspacePaneRecovery recovery;
};

struct EditorWorkspaceRecoveryTreeBlueprint {
    EditorWorkspaceNodeId root;
    EditorWorkspaceNodeArena nodes;
};

struct EditorWorkspaceStoredFloatingRecoveryPlacement {
    EditorWorkspaceLogicalRect logicalRect;
};

struct EditorWorkspaceVisibleFloatingRecoveryPlacement {
    EditorWorkspaceNodeId root;
};

using EditorWorkspaceFloatingRecoveryPlacement =
    std::variant<EditorWorkspaceStoredFloatingRecoveryPlacement,
                 EditorWorkspaceVisibleFloatingRecoveryPlacement>;

struct EditorWorkspaceFloatingRecoveryGroup {
    EditorWorkspaceRecoveryGroupId id;
    EditorWorkspaceRecoveryTreeBlueprint blueprint;
    EditorWorkspaceFloatingRecoveryPlacement placement;
};

struct EditorWorkspaceHiddenState {
    std::vector<EditorWorkspaceHiddenPaneState> panes{};
    std::vector<EditorWorkspaceFloatingRecoveryGroup> floatingGroups{};
};

struct EditorWorkspaceAcceptedState {
    EditorWorkspaceLayout layout{};
    SceneWorkspaceAnchors anchors{};
    EditorWorkspaceToolStationState toolStation{};
    EditorWorkspaceHiddenState hidden{};
};

[[nodiscard]] auto
ValidateEditorWorkspaceAcceptedState(const EditorWorkspaceAcceptedState& state,
                                     const FrozenEditorPaneRegistry& paneRegistry) -> Result<void>;

} // namespace duct::editor
