#pragma once

#include "editor_pane_registry.h"
#include "editor_scene_workspace_state.h"

#include <span>
#include <variant>

namespace duct::editor {

enum class SceneDockPlacement : std::uint8_t {
    Tab,
    Left,
    Right,
    Top,
    Bottom,
};

struct SceneDockPaneLeafTarget {
    EditorWorkspaceNodeId paneGroup;
    SceneDockPlacement placement = SceneDockPlacement::Tab;
};

struct SceneDockViewportTarget {
    SceneDockPlacement placement = SceneDockPlacement::Left;
};

struct SceneDockMainWorkAreaTarget {
    SceneDockPlacement placement = SceneDockPlacement::Left;
};

struct SceneDockWorkspaceTarget {
    SceneDockPlacement placement = SceneDockPlacement::Left;
};

using SceneDockTarget = std::variant<SceneDockPaneLeafTarget, SceneDockViewportTarget,
                                     SceneDockMainWorkAreaTarget, SceneDockWorkspaceTarget>;

struct SceneDockPolicyProposal {
    std::span<const EditorPaneStableKey> movingPanes;
    SceneDockTarget target;
};

[[nodiscard]] auto ValidateSceneWorkspacePolicy(const EditorWorkspaceLayout& candidate,
                                                const SceneWorkspaceAnchors& anchors,
                                                const FrozenEditorPaneRegistry& paneRegistry)
    -> Result<void>;

[[nodiscard]] auto EvaluateSceneDockPolicy(const EditorWorkspaceLayout& candidate,
                                           const SceneWorkspaceAnchors& anchors,
                                           const FrozenEditorPaneRegistry& paneRegistry,
                                           const SceneDockPolicyProposal& proposal) -> Result<void>;

} // namespace duct::editor
