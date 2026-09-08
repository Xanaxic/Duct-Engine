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
        return Result<SurfaceAvailability>::Ok(
            {.state = SurfaceAvailabilityState::Ready});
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
    WorkspaceSizeContract sizeContract{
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
    -> WorkspaceAcceptedState {
    auto built = BuildDefaultSceneWorkspaceLayout(registry, ScenePaneKeys(), DefaultMetrics());
    EXPECT_TRUE(built.IsOk()) << built.GetError().Message();
    auto defaults = std::move(built).Unwrap();
    return {
        .layout = std::move(defaults.layout),
        .anchors = defaults.anchors,
        .toolStation = WorkspaceToolStationState{},
    };
}

[[nodiscard]] inline auto AddNode(WorkspaceNodeArena& nodes,
                                  WorkspaceNodeContent content) -> WorkspaceNodeId {
    auto added = nodes.AddNode(std::move(content));
    EXPECT_TRUE(added.IsOk()) << added.GetError().Message();
    return std::move(added).Unwrap();
}

[[nodiscard]] inline auto FindNode(const WorkspaceLayout& layout,
                                   WorkspaceNodeId nodeId) -> const WorkspaceNode* {
    const auto found = std::ranges::find(layout.nodes.Nodes(), nodeId, &WorkspaceNode::id);
    return found == layout.nodes.Nodes().end() ? nullptr : &*found;
}

[[nodiscard]] inline auto FindPaneGroup(const WorkspaceLayout& layout,
                                        WorkspaceNodeId nodeId)
    -> const WorkspacePaneGroup* {
    const auto* node = FindNode(layout, nodeId);
    return node == nullptr ? nullptr : std::get_if<WorkspacePaneGroup>(&node->content);
}

[[nodiscard]] inline auto FindSplit(const WorkspaceLayout& layout,
                                    WorkspaceNodeId nodeId)
    -> const WorkspaceBinarySplit* {
    const auto* node = FindNode(layout, nodeId);
    return node == nullptr ? nullptr : std::get_if<WorkspaceBinarySplit>(&node->content);
}

struct BottomStripSplitFixture {
    WorkspaceNodeId root;
    WorkspaceNodeId retainedGroup;
    WorkspaceNodeId movedGroup;
};

[[nodiscard]] inline auto
SplitBottomStripUtilityPane(WorkspaceAcceptedState& state,
                            const PaneStableKey& movedPane,
                            WorkspaceSplitAxis axis = WorkspaceSplitAxis::LeftRight)
    -> BottomStripSplitFixture {
    EXPECT_TRUE(state.anchors.bottomStrip.root.has_value());
    const auto retainedGroup = *state.anchors.bottomStrip.root;
    auto removed = RemoveWorkspacePaneTab(state.layout, retainedGroup, movedPane);
    EXPECT_TRUE(removed.IsOk()) << removed.GetError().Message();
    const auto movedGroup = AddNode(
        state.layout.nodes, WorkspacePaneGroup{.tabs = {movedPane}, .activePane = movedPane});
    const auto root =
        AddNode(state.layout.nodes,
                WorkspaceBinarySplit{
                    .axis = axis, .first = retainedGroup, .second = movedGroup, .ratio = 0.5F});
    state.anchors.bottomStrip.root = root;
    return {.root = root, .retainedGroup = retainedGroup, .movedGroup = movedGroup};
}

} // namespace duct::editor::test
