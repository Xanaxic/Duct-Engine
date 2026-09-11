#pragma once

#include "editor_pane_registry.h"
#include "editor_scene_workspace_state.h"

#include <span>
#include <type_traits>
#include <variant>

namespace duct::editor {

enum class SceneDockPlacement : std::uint8_t {
    Tab,
    Left,
    Right,
    Top,
    Bottom,
};

struct SceneDockPaneTarget {
    workspace::NodeId paneGroup;
    SceneDockPlacement placement = SceneDockPlacement::Tab;

    friend auto operator==(const SceneDockPaneTarget&, const SceneDockPaneTarget&)
        -> bool = default;
};

enum class SceneDockScope : std::uint8_t {
    Local,
    Outer,
};

enum class SceneDockEdge : std::uint8_t {
    Left,
    Right,
    Bottom,
};

enum class SceneDockAvailability : std::uint8_t {
    Available,
    Unavailable,
};

struct SceneDockEdgeTarget {
    SceneDockScope scope = SceneDockScope::Local;
    SceneDockEdge edge = SceneDockEdge::Left;

    friend auto operator==(const SceneDockEdgeTarget&, const SceneDockEdgeTarget&)
        -> bool = default;
};

using SceneDockTarget = std::variant<SceneDockPaneTarget, SceneDockEdgeTarget>;

[[nodiscard]] constexpr auto IsDockScope(SceneDockScope scope) noexcept -> bool {
    return scope == SceneDockScope::Local || scope == SceneDockScope::Outer;
}

[[nodiscard]] constexpr auto IsDockEdge(SceneDockEdge edge) noexcept -> bool {
    return edge == SceneDockEdge::Left || edge == SceneDockEdge::Right ||
           edge == SceneDockEdge::Bottom;
}

[[nodiscard]] inline auto DockOuterRoot(SceneWorkspaceAnchors& anchors, SceneDockEdge edge) noexcept
    -> std::optional<workspace::NodeId>* {
    switch (edge) {
    case SceneDockEdge::Left:
        return &anchors.leftSideRoot;
    case SceneDockEdge::Right:
        return &anchors.rightSideRoot;
    case SceneDockEdge::Bottom:
        return &anchors.bottomStrip.root;
    }
    return nullptr;
}

[[nodiscard]] inline auto DockOuterRoot(const SceneWorkspaceAnchors& anchors,
                                        SceneDockEdge edge) noexcept
    -> const std::optional<workspace::NodeId>* {
    switch (edge) {
    case SceneDockEdge::Left:
        return &anchors.leftSideRoot;
    case SceneDockEdge::Right:
        return &anchors.rightSideRoot;
    case SceneDockEdge::Bottom:
        return &anchors.bottomStrip.root;
    }
    return nullptr;
}

[[nodiscard]] constexpr auto DockPlacement(SceneDockEdge edge) noexcept
    -> std::optional<SceneDockPlacement> {
    switch (edge) {
    case SceneDockEdge::Left:
        return SceneDockPlacement::Left;
    case SceneDockEdge::Right:
        return SceneDockPlacement::Right;
    case SceneDockEdge::Bottom:
        return SceneDockPlacement::Bottom;
    }
    return std::nullopt;
}

[[nodiscard]] inline auto DockPlacement(const SceneDockTarget& target) noexcept
    -> std::optional<SceneDockPlacement> {
    return std::visit(
        [](const auto& typed) -> std::optional<SceneDockPlacement> {
            if constexpr (std::is_same_v<std::decay_t<decltype(typed)>, SceneDockPaneTarget>) {
                if (typed.placement == SceneDockPlacement::Tab ||
                    typed.placement == SceneDockPlacement::Left ||
                    typed.placement == SceneDockPlacement::Right ||
                    typed.placement == SceneDockPlacement::Top ||
                    typed.placement == SceneDockPlacement::Bottom) {
                    return typed.placement;
                }
                return std::nullopt;
            } else {
                return DockPlacement(typed.edge);
            }
        },
        target);
}

struct SceneDockPolicyProposal {
    std::span<const PaneStableKey> movingPanes;
    SceneDockTarget target;
};

[[nodiscard]] auto ValidateSceneWorkspacePolicy(const workspace::Layout& candidate,
                                                const SceneWorkspaceAnchors& anchors,
                                                const FrozenPaneRegistry& paneRegistry)
    -> Result<void>;

[[nodiscard]] auto EvaluateSceneDockPolicy(const workspace::Layout& candidate,
                                           const SceneWorkspaceAnchors& anchors,
                                           const FrozenPaneRegistry& paneRegistry,
                                           const SceneDockPolicyProposal& proposal)
    -> Result<SceneDockAvailability>;

} // namespace duct::editor
