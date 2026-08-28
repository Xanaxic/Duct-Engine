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

    friend auto operator==(const SceneDockPaneLeafTarget&, const SceneDockPaneLeafTarget&)
        -> bool = default;
};

struct SceneDockViewportTarget {
    SceneDockPlacement placement = SceneDockPlacement::Left;

    friend auto operator==(const SceneDockViewportTarget&, const SceneDockViewportTarget&)
        -> bool = default;
};

struct SceneDockMainWorkAreaTarget {
    SceneDockPlacement placement = SceneDockPlacement::Left;

    friend auto operator==(const SceneDockMainWorkAreaTarget&, const SceneDockMainWorkAreaTarget&)
        -> bool = default;
};

struct SceneDockWorkspaceTarget {
    SceneDockPlacement placement = SceneDockPlacement::Left;

    friend auto operator==(const SceneDockWorkspaceTarget&, const SceneDockWorkspaceTarget&)
        -> bool = default;
};

using SceneDockTarget = std::variant<SceneDockPaneLeafTarget, SceneDockViewportTarget,
                                     SceneDockMainWorkAreaTarget, SceneDockWorkspaceTarget>;

struct SceneDockPolicyProposal {
    std::span<const EditorPaneStableKey> movingPanes;
    SceneDockTarget target;
};

[[nodiscard]] auto ResolveSceneBottomStripAttachmentTarget(
    const EditorWorkspaceLayout& layout, const SceneWorkspaceAnchors& anchors,
    EditorBottomStripSpan span) -> Result<EditorWorkspaceNodeId>;

[[nodiscard]] auto ValidateSceneWorkspacePolicy(const EditorWorkspaceLayout& candidate,
                                                const SceneWorkspaceAnchors& anchors,
                                                const FrozenEditorPaneRegistry& paneRegistry)
    -> Result<void>;

[[nodiscard]] auto EvaluateSceneDockPolicy(const EditorWorkspaceLayout& candidate,
                                           const SceneWorkspaceAnchors& anchors,
                                           const FrozenEditorPaneRegistry& paneRegistry,
                                           const SceneDockPolicyProposal& proposal) -> Result<void>;

} // namespace duct::editor
