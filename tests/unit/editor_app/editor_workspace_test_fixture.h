#pragma once

#include "editor-app/app/workspace/editor_scene_workspace_layout_defaults.h"
#include "editor-app/app/workspace/editor_workspace_accepted_state.h"
#include "editor-app/app/workspace/editor_workspace_layout_ops.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <initializer_list>
#include <memory>
#include <string>
#include <string_view>
#include <utility>

namespace duct::editor::test {

class StubPaneProvider final : public IPaneProvider {
  public:
    [[nodiscard]] auto EvaluateAvailability(const PaneAvailabilityContext&) const
        -> Result<SurfaceAvailability> override {
        return Result<SurfaceAvailability>::Ok({.state = SurfaceAvailabilityState::Ready});
    }

    [[nodiscard]] auto Draw(const PaneDrawContext&) const -> Result<void> override {
        return Result<void>::Ok();
    }
};

struct PaneSpec {
    std::string_view key;
    PaneCategory category = PaneCategory::Panel;
    PaneCapabilities capabilities =
        PaneCapabilities::Close | PaneCapabilities::Tab | PaneCapabilities::Split;
    workspace::SizeContract sizeContract{
        .ideal = {.width = 320.0F, .height = 280.0F},
        .usableMinimum = {.width = 220.0F, .height = 160.0F},
        .emergencyMinimum = {.width = 160.0F, .height = 100.0F},
    };
};

[[nodiscard]] inline auto PaneKey(std::string_view value) -> PaneStableKey {
    return {.value = std::string(value)};
}

[[nodiscard]] inline auto MakePaneRegistry(std::initializer_list<PaneSpec> panes)
    -> FrozenPaneRegistry {
    PaneRegistry registry;
    for (const auto& pane : panes) {
        auto registered = registry.RegisterPane({
            .stableKey = PaneKey(pane.key),
            .title = std::string(pane.key),
            .icon = ui_theme::EditorIconRole::EditorPanel,
            .category = pane.category,
            .capabilities = pane.capabilities,
            .sizeContract = pane.sizeContract,
            .provider = std::make_unique<StubPaneProvider>(),
        });
        EXPECT_TRUE(registered.IsOk()) << registered.GetError().Message();
    }
    auto frozen = registry.Freeze();
    EXPECT_TRUE(frozen.IsOk()) << frozen.GetError().Message();
    return std::move(frozen).Unwrap();
}

[[nodiscard]] inline auto ScenePaneKeys() -> SceneWorkspacePaneKeys {
    return {
        .hierarchy = PaneKey("test.scene.hierarchy"),
        .inspector = PaneKey("test.scene.inspector"),
        .assetBrowser = PaneKey("test.scene.asset_browser"),
        .console = PaneKey("test.scene.console"),
        .output = PaneKey("test.scene.output"),
    };
}

[[nodiscard]] inline auto MakeScenePaneRegistry() -> FrozenPaneRegistry {
    const auto keys = ScenePaneKeys();
    return MakePaneRegistry({
        {.key = keys.hierarchy.value, .category = PaneCategory::Panel},
        {.key = keys.inspector.value, .category = PaneCategory::Panel},
        {.key = keys.assetBrowser.value, .category = PaneCategory::Utility},
        {.key = keys.console.value, .category = PaneCategory::Utility},
        {.key = keys.output.value, .category = PaneCategory::Utility},
    });
}

[[nodiscard]] constexpr auto DefaultMetrics() -> SceneWorkspaceLayoutMetrics {
    return {
        .workspaceExtent = {.width = 1600.0F, .height = 900.0F},
        .viewportUsableMinimum = {.width = 640.0F, .height = 360.0F},
        .toolStationUsableMinimum = {.width = 260.0F, .height = 320.0F},
        .splitterThickness = 4.0F,
    };
}

[[nodiscard]] inline auto BuildDefaultWorkspace(const FrozenPaneRegistry& registry)
    -> workspace::AcceptedState {
    auto built = BuildDefaultSceneWorkspaceLayout(registry, ScenePaneKeys(), DefaultMetrics());
    EXPECT_TRUE(built.IsOk()) << built.GetError().Message();
    auto defaults = std::move(built).Unwrap();
    return {
        .layout = std::move(defaults.layout),
        .anchors = defaults.anchors,
        .toolStation = workspace::ToolStationState{},
    };
}

[[nodiscard]] inline auto AddNode(workspace::NodeArena& nodes, workspace::NodeContent content)
    -> workspace::NodeId {
    auto added = nodes.AddNode(std::move(content));
    EXPECT_TRUE(added.IsOk()) << added.GetError().Message();
    return std::move(added).Unwrap();
}

// A single floating host and a viewport-only primary shell for cross-host tests.
[[nodiscard]] inline auto BuildFloatingWorkspace(workspace::PaneGroup group,
                                                 workspace::LogicalRect rect)
    -> workspace::AcceptedState {
    workspace::AcceptedState state;
    state.anchors.viewportLeaf = AddNode(state.layout.nodes, workspace::ViewportLeaf{});
    state.anchors.mainWorkAreaRoot = state.anchors.viewportLeaf;
    state.anchors.leftSideRememberedWidth = 300;
    state.anchors.rightSideRememberedWidth = 360;
    state.anchors.bottomStrip.rememberedHeight = 220;
    const auto root = AddNode(state.layout.nodes, std::move(group));
    state.layout.floatingRoots = {{.root = root, .logicalRect = rect}};
    return state;
}

[[nodiscard]] inline auto FindPaneGroup(const workspace::Layout& layout, workspace::NodeId nodeId)
    -> const workspace::PaneGroup* {
    const auto* node = FindNode(layout, nodeId);
    return node == nullptr ? nullptr : std::get_if<workspace::PaneGroup>(&node->content);
}

[[nodiscard]] inline auto FindSplit(const workspace::Layout& layout, workspace::NodeId nodeId)
    -> const workspace::BinarySplit* {
    const auto* node = FindNode(layout, nodeId);
    return node == nullptr ? nullptr : std::get_if<workspace::BinarySplit>(&node->content);
}

struct BottomStripSplitFixture {
    workspace::NodeId root;
    workspace::NodeId retainedGroup;
    workspace::NodeId movedGroup;
};

[[nodiscard]] inline auto
SplitBottomStripUtilityPane(workspace::AcceptedState& state, const PaneStableKey& movedPane,
                            workspace::SplitAxis axis = workspace::SplitAxis::LeftRight)
    -> BottomStripSplitFixture {
    EXPECT_TRUE(state.anchors.bottomStrip.root.has_value());
    const auto retainedGroup = *state.anchors.bottomStrip.root;
    auto removed = workspace::RemovePaneTab(state.layout, retainedGroup, movedPane);
    EXPECT_TRUE(removed.IsOk()) << removed.GetError().Message();
    const auto movedGroup = AddNode(
        state.layout.nodes, workspace::PaneGroup{.tabs = {movedPane}, .activePane = movedPane});
    const auto root =
        AddNode(state.layout.nodes,
                workspace::BinarySplit{
                    .axis = axis, .first = retainedGroup, .second = movedGroup, .ratio = 0.5F});
    state.anchors.bottomStrip.root = root;
    return {.root = root, .retainedGroup = retainedGroup, .movedGroup = movedGroup};
}

} // namespace duct::editor::test
