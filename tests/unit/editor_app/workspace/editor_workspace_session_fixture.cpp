#include "editor_workspace_session_fixture.h"

#include "editor-app/app/workspace/editor_workspace_session.h"

#include "editor-app/app/workspace/editor_workspace_layout_ops.h"
#include "editor_workspace_test_fixture.h"
#include "tests/support/ui_layout_scale_test_support.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <limits>

namespace duct::editor::workspace_session_test {

[[nodiscard]] auto SolveGeometry(const ::duct::editor::workspace::AcceptedState& state,
                                 const FrozenPaneRegistry& registry,
                                 ::duct::editor::workspace::LogicalRect workspaceRect,
                                 duct::ui_runtime::LayoutScale uiScale,
                                 workspace::SizeTier sizeTier)
    -> Result<::duct::editor::workspace::Geometry> {
    return ::duct::editor::workspace::SolveGeometry({
        .layout = state.layout,
        .paneRegistry = registry,
        .anchors = state.anchors,
        .toolStation = state.toolStation,
        .workspaceRect = workspaceRect,
        .viewportSizeContract =
            {
                .ideal = {.width = 960.0F, .height = 640.0F},
                .usableMinimum = {.width = 640.0F, .height = 360.0F},
                .emergencyMinimum = {.width = 480.0F, .height = 270.0F},
            },
        .splitterThickness = 4.0F,
        .uiScale = uiScale,
        .sizeTier = sizeTier,
        .paneTabHeight = 28.0F,
    });
}

[[nodiscard]] auto Center(const ::duct::editor::workspace::LogicalRect& rect)
    -> ::duct::editor::workspace::LogicalPoint {
    return {.x = rect.x + rect.width * 0.5F, .y = rect.y + rect.height * 0.5F};
}

[[nodiscard]] auto EdgeTargetPoint(const ::duct::editor::workspace::Geometry& geometry,
                                   SceneDockScope scope, SceneDockEdge edge)
    -> ::duct::editor::workspace::LogicalPoint {
    const std::array targets{SceneDockTarget{SceneDockEdgeTarget{.scope = scope, .edge = edge}}};
    auto resolved = ::duct::editor::workspace::ResolveDockTargets(geometry, targets);
    EXPECT_TRUE(resolved.IsOk()) << resolved.GetError().Message();
    const auto found = std::ranges::find(resolved.Unwrap(), targets.front(),
                                         &::duct::editor::workspace::DockTargetGeometry::target);
    EXPECT_NE(found, resolved.Unwrap().end());
    return Center(found->hitRect);
}

[[nodiscard]] auto LocalTargetPoint(const ::duct::editor::workspace::Geometry& geometry,
                                    SceneDockPlacement placement)
    -> ::duct::editor::workspace::LogicalPoint {
    if (placement == SceneDockPlacement::Left) {
        return EdgeTargetPoint(geometry, SceneDockScope::Local, SceneDockEdge::Left);
    }
    if (placement == SceneDockPlacement::Right) {
        return EdgeTargetPoint(geometry, SceneDockScope::Local, SceneDockEdge::Right);
    }
    return EdgeTargetPoint(geometry, SceneDockScope::Local, SceneDockEdge::Bottom);
}

[[nodiscard]] auto PaneTargetPoint(const ::duct::editor::workspace::Geometry& geometry,
                                   ::duct::editor::workspace::NodeId paneGroup,
                                   SceneDockPlacement placement)
    -> ::duct::editor::workspace::LogicalPoint {
    const std::array targets{
        SceneDockTarget{SceneDockPaneTarget{
            .paneGroup = paneGroup,
            .placement = SceneDockPlacement::Tab,
        }},
        SceneDockTarget{SceneDockPaneTarget{
            .paneGroup = paneGroup,
            .placement = SceneDockPlacement::Left,
        }},
        SceneDockTarget{SceneDockPaneTarget{
            .paneGroup = paneGroup,
            .placement = SceneDockPlacement::Right,
        }},
        SceneDockTarget{SceneDockPaneTarget{
            .paneGroup = paneGroup,
            .placement = SceneDockPlacement::Top,
        }},
        SceneDockTarget{SceneDockPaneTarget{
            .paneGroup = paneGroup,
            .placement = SceneDockPlacement::Bottom,
        }},
    };
    auto resolved = ::duct::editor::workspace::ResolveDockTargets(geometry, targets);
    EXPECT_TRUE(resolved.IsOk()) << resolved.GetError().Message();
    const auto found = std::ranges::find_if(resolved.Unwrap(), [&](const auto& target) {
        const auto* pane = std::get_if<SceneDockPaneTarget>(&target.target);
        return pane != nullptr && pane->paneGroup == paneGroup && pane->placement == placement;
    });
    EXPECT_NE(found, resolved.Unwrap().end());
    return Center(found->hitRect);
}

[[nodiscard]] auto NodeRect(const ::duct::editor::workspace::Geometry& geometry,
                            ::duct::editor::workspace::NodeId nodeId)
    -> ::duct::editor::workspace::LogicalRect {
    const auto found = std::ranges::find(geometry.tree.nodes, nodeId,
                                         &::duct::editor::workspace::NodeGeometry::nodeId);
    EXPECT_NE(found, geometry.tree.nodes.end());
    return found == geometry.tree.nodes.end() ? ::duct::editor::workspace::LogicalRect{}
                                              : found->rect;
}

[[nodiscard]] auto FindPaneGroupContaining(const ::duct::editor::workspace::Layout& layout,
                                           const PaneStableKey& pane)
    -> std::optional<::duct::editor::workspace::NodeId> {
    for (const auto& node : layout.nodes.Nodes()) {
        const auto* group = std::get_if<::duct::editor::workspace::PaneGroup>(&node.content);
        if (group != nullptr && std::ranges::find(group->tabs, pane) != group->tabs.end()) {
            return node.id;
        }
    }
    return std::nullopt;
}

[[nodiscard]] auto BuildUtilityWorkspace() -> ::duct::editor::workspace::AcceptedState {
    ::duct::editor::workspace::AcceptedState state;
    state.anchors.viewportLeaf =
        AddNode(state.layout.nodes, ::duct::editor::workspace::ViewportLeaf{});
    state.anchors.mainWorkAreaRoot = state.anchors.viewportLeaf;
    state.anchors.bottomStrip.root = AddNode(
        state.layout.nodes,
        ::duct::editor::workspace::PaneGroup{
            .tabs = {ScenePaneKeys().assetBrowser, ScenePaneKeys().console, ScenePaneKeys().output},
            .activePane = ScenePaneKeys().assetBrowser});
    state.anchors.leftSideRememberedWidth = 300.0F;
    state.anchors.rightSideRememberedWidth = 360.0F;
    state.anchors.bottomStrip.rememberedHeight = 220.0F;
    return state;
}

[[nodiscard]] auto BuildConcurrentRightWorkspace() -> ::duct::editor::workspace::AcceptedState {
    ::duct::editor::workspace::AcceptedState state;
    state.anchors.viewportLeaf =
        AddNode(state.layout.nodes, ::duct::editor::workspace::ViewportLeaf{});
    const auto utility = AddNode(
        state.layout.nodes,
        ::duct::editor::workspace::PaneGroup{
            .tabs = {ScenePaneKeys().assetBrowser, ScenePaneKeys().console, ScenePaneKeys().output},
            .activePane = ScenePaneKeys().console});
    state.anchors.mainWorkAreaRoot =
        AddNode(state.layout.nodes, ::duct::editor::workspace::BinarySplit{
                                        .axis = ::duct::editor::workspace::SplitAxis::LeftRight,
                                        .first = state.anchors.viewportLeaf,
                                        .second = utility,
                                        .ratio = 0.557F});
    state.anchors.rightSideRoot =
        AddNode(state.layout.nodes,
                ::duct::editor::workspace::PaneGroup{.tabs = {ScenePaneKeys().inspector},
                                                     .activePane = ScenePaneKeys().inspector});
    const auto bottomPane = PaneKey("test.scene.bottom");
    state.anchors.bottomStrip.root =
        AddNode(state.layout.nodes, ::duct::editor::workspace::PaneGroup{.tabs = {bottomPane},
                                                                         .activePane = bottomPane});
    state.anchors.leftSideRememberedWidth = 300.0F;
    state.anchors.rightSideRememberedWidth = 500.0F;
    state.anchors.bottomStrip.rememberedHeight = 220.0F;
    return state;
}

[[nodiscard]] auto SplitterRect(const ::duct::editor::workspace::Geometry& geometry,
                                ::duct::editor::workspace::NodeId splitNode)
    -> ::duct::editor::workspace::LogicalRect {
    const auto found = std::ranges::find(geometry.tree.splitters, splitNode,
                                         &::duct::editor::workspace::SplitterGeometry::splitNodeId);
    EXPECT_NE(found, geometry.tree.splitters.end());
    return found == geometry.tree.splitters.end() ? ::duct::editor::workspace::LogicalRect{}
                                                  : found->rect;
}

[[nodiscard]] auto MakeProductSizedRegistry() -> FrozenPaneRegistry {
    const auto keys = ScenePaneKeys();
    return MakePaneRegistry({
        {.key = keys.hierarchy.value,
         .category = PaneCategory::Panel,
         .sizeContract =
             {
                 .ideal = {.width = 320.0F, .height = 320.0F},
                 .usableMinimum = {.width = 240.0F, .height = 180.0F},
                 .emergencyMinimum = {.width = 180.0F, .height = 100.0F},
             }},
        {.key = keys.inspector.value,
         .category = PaneCategory::Panel,
         .sizeContract =
             {
                 .ideal = {.width = 340.0F, .height = 480.0F},
                 .usableMinimum = {.width = 280.0F, .height = 260.0F},
                 .emergencyMinimum = {.width = 220.0F, .height = 140.0F},
             }},
        {.key = keys.assetBrowser.value,
         .category = PaneCategory::Utility,
         .sizeContract =
             {
                 .ideal = {.width = 720.0F, .height = 320.0F},
                 .usableMinimum = {.width = 360.0F, .height = 220.0F},
                 .emergencyMinimum = {.width = 300.0F, .height = 140.0F},
             }},
        {.key = keys.console.value,
         .category = PaneCategory::Utility,
         .sizeContract =
             {
                 .ideal = {.width = 640.0F, .height = 260.0F},
                 .usableMinimum = {.width = 280.0F, .height = 160.0F},
                 .emergencyMinimum = {.width = 280.0F, .height = 120.0F},
             }},
        {.key = keys.output.value,
         .category = PaneCategory::Utility,
         .sizeContract =
             {
                 .ideal = {.width = 640.0F, .height = 260.0F},
                 .usableMinimum = {.width = 280.0F, .height = 160.0F},
                 .emergencyMinimum = {.width = 280.0F, .height = 120.0F},
             }},
        {.key = "test.scene.bottom",
         .category = PaneCategory::Utility,
         .sizeContract =
             {
                 .ideal = {.width = 640.0F, .height = 260.0F},
                 .usableMinimum = {.width = 280.0F, .height = 160.0F},
                 .emergencyMinimum = {.width = 280.0F, .height = 120.0F},
             }},
    });
}

void ExpectSameRect(const ::duct::editor::workspace::LogicalRect& actual,
                    const ::duct::editor::workspace::LogicalRect& expected) {
    EXPECT_FLOAT_EQ(actual.x, expected.x);
    EXPECT_FLOAT_EQ(actual.y, expected.y);
    EXPECT_FLOAT_EQ(actual.width, expected.width);
    EXPECT_FLOAT_EQ(actual.height, expected.height);
}

} // namespace duct::editor::workspace_session_test
