#include "editor-app/app/workspace/editor_scene_workspace_policy.h"

#include <gtest/gtest.h>

#include <array>
#include <memory>
#include <string>
#include <string_view>
#include <utility>

namespace {

using namespace duct;
using namespace duct::editor;

class StubPaneProvider final : public IEditorPaneProvider {
  public:
    [[nodiscard]] auto EvaluateAvailability(const EditorPaneAvailabilityContext&) const
        -> Result<EditorSurfaceAvailability> override {
        return Result<EditorSurfaceAvailability>::Ok(
            {.state = EditorSurfaceAvailabilityState::Ready});
    }

    [[nodiscard]] auto Draw(const EditorPaneDrawContext&) const -> Result<void> override {
        return Result<void>::Ok();
    }
};

struct PolicyFixture {
    FrozenEditorPaneRegistry paneRegistry;
    EditorWorkspaceLayout layout;
    SceneWorkspaceAnchors anchors;
    EditorWorkspaceNodeId utilityGroup;
    EditorWorkspaceNodeId hierarchyGroup;
    EditorPaneStableKey assetBrowser;
    EditorPaneStableKey console;
    EditorPaneStableKey hierarchy;
    EditorPaneStableKey inspector;
    EditorPaneStableKey tabOnlyPanel;
};

auto RegisterPane(EditorPaneRegistry& registry, std::string_view stableKey,
                  EditorPaneCategory category, EditorPaneCapabilities capabilities) -> void {
    auto registered = registry.RegisterPane({
        .stableKey = {.value = std::string(stableKey)},
        .title = "Pane",
        .icon = ui_theme::EditorIconRole::EditorPanel,
        .category = category,
        .capabilities = capabilities,
        .sizeContract = {.ideal = {.width = 400.0F, .height = 300.0F},
                         .usableMinimum = {.width = 240.0F, .height = 160.0F},
                         .emergencyMinimum = {.width = 180.0F, .height = 120.0F}},
        .provider = std::make_unique<StubPaneProvider>(),
    });
    ASSERT_TRUE(registered.IsOk()) << registered.GetError().Message();
}

[[nodiscard]] auto MakePolicyFixture() -> PolicyFixture {
    constexpr EditorPaneCapabilities kDockCapabilities =
        EditorPaneCapabilities::Close | EditorPaneCapabilities::Tab | EditorPaneCapabilities::Split;
    const EditorPaneStableKey assetBrowser{.value = "test.scene.asset_browser"};
    const EditorPaneStableKey console{.value = "test.scene.console"};
    const EditorPaneStableKey hierarchy{.value = "test.scene.hierarchy"};
    const EditorPaneStableKey inspector{.value = "test.scene.inspector"};
    const EditorPaneStableKey tabOnlyPanel{.value = "test.scene.tab_only_panel"};

    EditorPaneRegistry registry;
    RegisterPane(registry, assetBrowser.value, EditorPaneCategory::Utility, kDockCapabilities);
    RegisterPane(registry, console.value, EditorPaneCategory::Utility, kDockCapabilities);
    RegisterPane(registry, hierarchy.value, EditorPaneCategory::Panel, kDockCapabilities);
    RegisterPane(registry, inspector.value, EditorPaneCategory::Panel, kDockCapabilities);
    RegisterPane(registry, tabOnlyPanel.value, EditorPaneCategory::Panel,
                 EditorPaneCapabilities::Close | EditorPaneCapabilities::Tab);
    auto frozen = registry.Freeze();
    EXPECT_TRUE(frozen.IsOk()) << frozen.GetError().Message();

    EditorWorkspaceNodeArena nodes;
    auto viewport = nodes.AddNode(EditorWorkspaceViewportLeaf{});
    auto utilityGroup = nodes.AddNode(EditorWorkspacePaneGroup{
        .tabs = {assetBrowser, console},
        .activePane = assetBrowser,
    });
    auto mainWorkArea = nodes.AddNode(EditorWorkspaceBinarySplit{
        .axis = EditorWorkspaceSplitAxis::TopBottom,
        .first = viewport.Unwrap(),
        .second = utilityGroup.Unwrap(),
        .ratio = 0.7F,
    });
    auto hierarchyGroup = nodes.AddNode(EditorWorkspacePaneGroup{
        .tabs = {hierarchy},
        .activePane = hierarchy,
    });
    auto inspectorGroup = nodes.AddNode(EditorWorkspacePaneGroup{
        .tabs = {inspector},
        .activePane = inspector,
    });
    auto panelColumn = nodes.AddNode(EditorWorkspaceBinarySplit{
        .axis = EditorWorkspaceSplitAxis::TopBottom,
        .first = hierarchyGroup.Unwrap(),
        .second = inspectorGroup.Unwrap(),
        .ratio = 0.4F,
    });
    auto root = nodes.AddNode(EditorWorkspaceBinarySplit{
        .axis = EditorWorkspaceSplitAxis::LeftRight,
        .first = mainWorkArea.Unwrap(),
        .second = panelColumn.Unwrap(),
        .ratio = 0.75F,
    });

    return {
        .paneRegistry = std::move(frozen).Unwrap(),
        .layout = {.primaryRoot = root.Unwrap(), .nodes = std::move(nodes)},
        .anchors = {.viewportLeaf = viewport.Unwrap(),
                    .mainWorkAreaRoot = mainWorkArea.Unwrap(),
                    .bottomStripRoot = utilityGroup.Unwrap()},
        .utilityGroup = utilityGroup.Unwrap(),
        .hierarchyGroup = hierarchyGroup.Unwrap(),
        .assetBrowser = assetBrowser,
        .console = console,
        .hierarchy = hierarchy,
        .inspector = inspector,
        .tabOnlyPanel = tabOnlyPanel,
    };
}

TEST(EditorSceneWorkspacePolicy, AllowsUtilityTabMergeIntoUtilityPaneGroup) {
    auto fixture = MakePolicyFixture();
    const std::array movingPanes{fixture.console};

    auto evaluated = EvaluateSceneDockPolicy(
        fixture.layout, fixture.anchors, fixture.paneRegistry,
        {.movingPanes = movingPanes,
         .target = SceneDockPaneLeafTarget{.paneGroup = fixture.utilityGroup,
                                           .placement = SceneDockPlacement::Tab}});

    EXPECT_TRUE(evaluated.IsOk()) << evaluated.GetError().Message();
}

TEST(EditorSceneWorkspacePolicy, AllowsUtilityAtWorkspaceBottom) {
    auto fixture = MakePolicyFixture();
    const std::array movingPanes{fixture.console};

    auto evaluated = EvaluateSceneDockPolicy(
        fixture.layout, fixture.anchors, fixture.paneRegistry,
        {.movingPanes = movingPanes,
         .target = SceneDockWorkspaceTarget{.placement = SceneDockPlacement::Bottom}});

    EXPECT_TRUE(evaluated.IsOk()) << evaluated.GetError().Message();
}

TEST(EditorSceneWorkspacePolicy, AllowsPanelAtWorkspaceLeft) {
    auto fixture = MakePolicyFixture();
    const std::array movingPanes{fixture.hierarchy};

    auto evaluated = EvaluateSceneDockPolicy(
        fixture.layout, fixture.anchors, fixture.paneRegistry,
        {.movingPanes = movingPanes,
         .target = SceneDockWorkspaceTarget{.placement = SceneDockPlacement::Left}});

    EXPECT_TRUE(evaluated.IsOk()) << evaluated.GetError().Message();
}

TEST(EditorSceneWorkspacePolicy, AllowsUtilityAtViewportBottom) {
    auto fixture = MakePolicyFixture();
    const std::array movingPanes{fixture.assetBrowser};

    auto evaluated = EvaluateSceneDockPolicy(
        fixture.layout, fixture.anchors, fixture.paneRegistry,
        {.movingPanes = movingPanes,
         .target = SceneDockViewportTarget{.placement = SceneDockPlacement::Bottom}});

    EXPECT_TRUE(evaluated.IsOk()) << evaluated.GetError().Message();
}

TEST(EditorSceneWorkspacePolicy, AllowsPanelSplitWithinPanelPaneGroup) {
    auto fixture = MakePolicyFixture();
    const std::array movingPanes{fixture.inspector};

    auto evaluated = EvaluateSceneDockPolicy(
        fixture.layout, fixture.anchors, fixture.paneRegistry,
        {.movingPanes = movingPanes,
         .target = SceneDockPaneLeafTarget{.paneGroup = fixture.hierarchyGroup,
                                           .placement = SceneDockPlacement::Top}});

    EXPECT_TRUE(evaluated.IsOk()) << evaluated.GetError().Message();
}

TEST(EditorSceneWorkspacePolicy, RejectsViewportAnchorThatDoesNotReferenceViewport) {
    auto fixture = MakePolicyFixture();
    fixture.anchors.viewportLeaf = fixture.utilityGroup;
    const std::array movingPanes{fixture.hierarchy};

    auto evaluated = EvaluateSceneDockPolicy(
        fixture.layout, fixture.anchors, fixture.paneRegistry,
        {.movingPanes = movingPanes,
         .target = SceneDockWorkspaceTarget{.placement = SceneDockPlacement::Left}});

    ASSERT_TRUE(evaluated.IsErr());
    EXPECT_EQ(evaluated.GetError().Code(), ErrorCode::InvalidData);
}

TEST(EditorSceneWorkspacePolicy, RejectsCrossCategoryPaneLeafTarget) {
    auto fixture = MakePolicyFixture();
    const std::array movingPanes{fixture.hierarchy};

    auto evaluated = EvaluateSceneDockPolicy(
        fixture.layout, fixture.anchors, fixture.paneRegistry,
        {.movingPanes = movingPanes,
         .target = SceneDockPaneLeafTarget{.paneGroup = fixture.utilityGroup,
                                           .placement = SceneDockPlacement::Tab}});

    EXPECT_TRUE(evaluated.IsErr());
}

TEST(EditorSceneWorkspacePolicy, RejectsOuterTopPlacement) {
    auto fixture = MakePolicyFixture();
    const std::array movingPanes{fixture.assetBrowser};

    auto evaluated = EvaluateSceneDockPolicy(
        fixture.layout, fixture.anchors, fixture.paneRegistry,
        {.movingPanes = movingPanes,
         .target = SceneDockMainWorkAreaTarget{.placement = SceneDockPlacement::Top}});

    EXPECT_TRUE(evaluated.IsErr());
}

TEST(EditorSceneWorkspacePolicy, RejectsPanelAtWorkspaceBottom) {
    auto fixture = MakePolicyFixture();
    const std::array movingPanes{fixture.hierarchy};

    auto evaluated = EvaluateSceneDockPolicy(
        fixture.layout, fixture.anchors, fixture.paneRegistry,
        {.movingPanes = movingPanes,
         .target = SceneDockWorkspaceTarget{.placement = SceneDockPlacement::Bottom}});

    EXPECT_TRUE(evaluated.IsErr());
}

TEST(EditorSceneWorkspacePolicy, RejectsPaneMissingSplitCapability) {
    auto fixture = MakePolicyFixture();
    const std::array movingPanes{fixture.tabOnlyPanel};

    auto evaluated = EvaluateSceneDockPolicy(
        fixture.layout, fixture.anchors, fixture.paneRegistry,
        {.movingPanes = movingPanes,
         .target = SceneDockWorkspaceTarget{.placement = SceneDockPlacement::Left}});

    EXPECT_TRUE(evaluated.IsErr());
}

TEST(EditorSceneWorkspacePolicy, AllowsPanelAtMainWorkAreaRight) {
    auto fixture = MakePolicyFixture();
    const std::array movingPanes{fixture.inspector};

    auto evaluated = EvaluateSceneDockPolicy(
        fixture.layout, fixture.anchors, fixture.paneRegistry,
        {.movingPanes = movingPanes,
         .target = SceneDockMainWorkAreaTarget{.placement = SceneDockPlacement::Right}});

    EXPECT_TRUE(evaluated.IsOk()) << evaluated.GetError().Message();
}

} // namespace
