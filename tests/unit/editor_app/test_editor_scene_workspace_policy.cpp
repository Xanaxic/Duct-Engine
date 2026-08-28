#include "editor-app/app/workspace/editor_scene_workspace_policy.h"
#include "editor-app/app/workspace/editor_workspace_layout_ops.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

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

enum class UtilityFixtureLocation {
    Bottom,
    Top,
};

struct DepthPolicyFixture {
    FrozenEditorPaneRegistry paneRegistry;
    EditorWorkspaceLayout layout;
    SceneWorkspaceAnchors anchors;
};

enum class DepthTreeLocation {
    Primary,
    Floating,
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

[[nodiscard]] auto
MakePolicyFixture(UtilityFixtureLocation utilityLocation = UtilityFixtureLocation::Bottom)
    -> PolicyFixture {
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
        .first = utilityLocation == UtilityFixtureLocation::Bottom ? viewport.Unwrap()
                                                                   : utilityGroup.Unwrap(),
        .second = utilityLocation == UtilityFixtureLocation::Bottom ? utilityGroup.Unwrap()
                                                                    : viewport.Unwrap(),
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

    PolicyFixture fixture{
        .paneRegistry = std::move(frozen).Unwrap(),
        .layout = {.primaryRoot = root.Unwrap(), .nodes = std::move(nodes)},
        .anchors = {.viewportLeaf = viewport.Unwrap(),
                    .mainWorkAreaRoot = viewport.Unwrap(),
                    .bottomStrip = SceneWorkspaceBottomStrip{.root = utilityGroup.Unwrap()}},
        .utilityGroup = utilityGroup.Unwrap(),
        .hierarchyGroup = hierarchyGroup.Unwrap(),
        .assetBrowser = assetBrowser,
        .console = console,
        .hierarchy = hierarchy,
        .inspector = inspector,
        .tabOnlyPanel = tabOnlyPanel,
    };
    auto structure = ValidateEditorWorkspaceLayout(fixture.layout, fixture.paneRegistry);
    EXPECT_TRUE(structure.IsOk()) << structure.GetError().Message();
    return fixture;
}

[[nodiscard]] auto
MakeDepthPolicyFixture(std::size_t splitDepth,
                       DepthTreeLocation treeLocation = DepthTreeLocation::Primary)
    -> DepthPolicyFixture {
    constexpr EditorPaneCapabilities kDockCapabilities =
        EditorPaneCapabilities::Close | EditorPaneCapabilities::Tab | EditorPaneCapabilities::Split;
    const std::size_t paneCount =
        treeLocation == DepthTreeLocation::Primary ? splitDepth : splitDepth + 1U;
    EditorPaneRegistry registry;
    std::vector<EditorPaneStableKey> paneKeys;
    paneKeys.reserve(paneCount);
    for (std::size_t index = 0; index < paneCount; ++index) {
        paneKeys.push_back({.value = "test.scene.depth_" + std::to_string(index)});
        RegisterPane(registry, paneKeys.back().value, EditorPaneCategory::Utility,
                     kDockCapabilities);
    }
    auto frozen = registry.Freeze();
    EXPECT_TRUE(frozen.IsOk()) << frozen.GetError().Message();

    EditorWorkspaceNodeArena nodes;
    auto viewport = nodes.AddNode(EditorWorkspaceViewportLeaf{});
    EXPECT_TRUE(viewport.IsOk()) << viewport.GetError().Message();
    EditorWorkspaceNodeId treeRoot = viewport.Unwrap();
    std::span<const EditorPaneStableKey> remainingPanes = paneKeys;
    if (treeLocation == DepthTreeLocation::Floating) {
        auto firstGroup = nodes.AddNode(EditorWorkspacePaneGroup{
            .tabs = {paneKeys.front()},
            .activePane = paneKeys.front(),
        });
        EXPECT_TRUE(firstGroup.IsOk()) << firstGroup.GetError().Message();
        treeRoot = firstGroup.Unwrap();
        remainingPanes = remainingPanes.subspan(1U);
    }
    for (const auto& paneKey : remainingPanes) {
        auto paneGroup = nodes.AddNode(EditorWorkspacePaneGroup{
            .tabs = {paneKey},
            .activePane = paneKey,
        });
        EXPECT_TRUE(paneGroup.IsOk()) << paneGroup.GetError().Message();
        auto split = nodes.AddNode(EditorWorkspaceBinarySplit{
            .axis = EditorWorkspaceSplitAxis::LeftRight,
            .first = treeRoot,
            .second = paneGroup.Unwrap(),
            .ratio = 0.5F,
        });
        EXPECT_TRUE(split.IsOk()) << split.GetError().Message();
        treeRoot = split.Unwrap();
    }

    EditorWorkspaceLayout layout{.primaryRoot = treeRoot, .nodes = std::move(nodes)};
    EditorWorkspaceNodeId mainWorkAreaRoot = treeRoot;
    if (treeLocation == DepthTreeLocation::Floating) {
        layout.primaryRoot = viewport.Unwrap();
        layout.floatingRoots = {{
            .root = treeRoot,
            .logicalRect = {.x = 100.0F, .y = 100.0F, .width = 640.0F, .height = 480.0F},
        }};
        mainWorkAreaRoot = viewport.Unwrap();
    }
    DepthPolicyFixture fixture{
        .paneRegistry = std::move(frozen).Unwrap(),
        .layout = std::move(layout),
        .anchors = {.viewportLeaf = viewport.Unwrap(), .mainWorkAreaRoot = mainWorkAreaRoot},
    };
    auto structure = ValidateEditorWorkspaceLayout(fixture.layout, fixture.paneRegistry);
    EXPECT_TRUE(structure.IsOk()) << structure.GetError().Message();
    return fixture;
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

TEST(EditorSceneWorkspacePolicy, RejectsPanelSubtreeAsBottomStrip) {
    auto fixture = MakePolicyFixture();
    fixture.anchors.bottomStrip = SceneWorkspaceBottomStrip{.root = fixture.hierarchyGroup};

    auto validated =
        ValidateSceneWorkspacePolicy(fixture.layout, fixture.anchors, fixture.paneRegistry);

    ASSERT_TRUE(validated.IsErr());
    EXPECT_EQ(validated.GetError().Code(), ErrorCode::InvalidData);
}

TEST(EditorSceneWorkspacePolicy, RejectsBottomStripAboveItsVerticalSibling) {
    auto fixture = MakePolicyFixture(UtilityFixtureLocation::Top);

    auto validated =
        ValidateSceneWorkspacePolicy(fixture.layout, fixture.anchors, fixture.paneRegistry);

    ASSERT_TRUE(validated.IsErr());
    EXPECT_EQ(validated.GetError().Code(), ErrorCode::InvalidData);
}

TEST(EditorSceneWorkspacePolicy, RejectsViewportSpanAttachedAtWorkspaceRoot) {
    auto fixture = MakePolicyFixture();
    ASSERT_TRUE(RelocateEditorWorkspaceBottomStrip(
                    fixture.layout, fixture.anchors.bottomStrip->root,
                    fixture.layout.primaryRoot)
                    .IsOk());

    auto validated =
        ValidateSceneWorkspacePolicy(fixture.layout, fixture.anchors, fixture.paneRegistry);

    ASSERT_TRUE(validated.IsErr());
    EXPECT_EQ(validated.GetError().Message(),
              "Viewport-width Bottom Strip attachment does not match its horizontal span");
}

TEST(EditorSceneWorkspacePolicy, RejectsTreeBeyondSplitDepthLimit) {
    auto fixture = MakeDepthPolicyFixture(9U);

    auto validated =
        ValidateSceneWorkspacePolicy(fixture.layout, fixture.anchors, fixture.paneRegistry);

    ASSERT_TRUE(validated.IsErr());
    EXPECT_EQ(validated.GetError().Code(), ErrorCode::InvalidData);
}

TEST(EditorSceneWorkspacePolicy, AcceptsTreeAtSplitDepthLimit) {
    auto fixture = MakeDepthPolicyFixture(8U);

    auto validated =
        ValidateSceneWorkspacePolicy(fixture.layout, fixture.anchors, fixture.paneRegistry);

    EXPECT_TRUE(validated.IsOk()) << validated.GetError().Message();
}

TEST(EditorSceneWorkspacePolicy, RejectsFloatingTreeBeyondSplitDepthLimit) {
    auto fixture = MakeDepthPolicyFixture(9U, DepthTreeLocation::Floating);

    auto validated =
        ValidateSceneWorkspacePolicy(fixture.layout, fixture.anchors, fixture.paneRegistry);

    ASSERT_TRUE(validated.IsErr());
    EXPECT_EQ(validated.GetError().Code(), ErrorCode::InvalidData);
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

TEST(EditorSceneWorkspacePolicy, AllowsSameCategoryPaneLeafSplit) {
    auto fixture = MakePolicyFixture();
    const std::array movingPanes{fixture.console};

    auto evaluated = EvaluateSceneDockPolicy(
        fixture.layout, fixture.anchors, fixture.paneRegistry,
        {.movingPanes = movingPanes,
         .target = SceneDockPaneLeafTarget{.paneGroup = fixture.utilityGroup,
                                           .placement = SceneDockPlacement::Right}});

    EXPECT_TRUE(evaluated.IsOk()) << evaluated.GetError().Message();
}

TEST(EditorSceneWorkspacePolicy, RejectsCrossCategoryPaneLeafSplit) {
    auto fixture = MakePolicyFixture();
    const std::array movingPanes{fixture.hierarchy};

    auto evaluated = EvaluateSceneDockPolicy(
        fixture.layout, fixture.anchors, fixture.paneRegistry,
        {.movingPanes = movingPanes,
         .target = SceneDockPaneLeafTarget{.paneGroup = fixture.utilityGroup,
                                           .placement = SceneDockPlacement::Left}});

    EXPECT_TRUE(evaluated.IsErr());
}

TEST(EditorSceneWorkspacePolicy, AcceptsViewportWidthStripWhenMainWorkAreaIsNestedInTheStripCell) {
    auto fixture = MakePolicyFixture();
    EditorWorkspaceNodeArena nodes;
    auto viewport = nodes.AddNode(EditorWorkspaceViewportLeaf{});
    ASSERT_TRUE(viewport.IsOk()) << viewport.GetError().Message();
    const auto viewportId = viewport.Unwrap();
    auto utilityGroup = nodes.AddNode(EditorWorkspacePaneGroup{
        .tabs = {fixture.assetBrowser, fixture.console},
        .activePane = fixture.assetBrowser,
    });
    ASSERT_TRUE(utilityGroup.IsOk()) << utilityGroup.GetError().Message();
    const auto utilityId = utilityGroup.Unwrap();
    auto hierarchyGroup = nodes.AddNode(EditorWorkspacePaneGroup{
        .tabs = {fixture.hierarchy},
        .activePane = fixture.hierarchy,
    });
    ASSERT_TRUE(hierarchyGroup.IsOk()) << hierarchyGroup.GetError().Message();
    auto inspectorGroup = nodes.AddNode(EditorWorkspacePaneGroup{
        .tabs = {fixture.inspector},
        .activePane = fixture.inspector,
    });
    ASSERT_TRUE(inspectorGroup.IsOk()) << inspectorGroup.GetError().Message();
    auto wrap = nodes.AddNode(EditorWorkspaceBinarySplit{
        .axis = EditorWorkspaceSplitAxis::LeftRight,
        .first = hierarchyGroup.Unwrap(),
        .second = viewportId,
        .ratio = 0.5F,
    });
    ASSERT_TRUE(wrap.IsOk()) << wrap.GetError().Message();
    auto mainWorkArea = nodes.AddNode(EditorWorkspaceBinarySplit{
        .axis = EditorWorkspaceSplitAxis::TopBottom,
        .first = wrap.Unwrap(),
        .second = utilityId,
        .ratio = 0.7F,
    });
    ASSERT_TRUE(mainWorkArea.IsOk()) << mainWorkArea.GetError().Message();
    auto root = nodes.AddNode(EditorWorkspaceBinarySplit{
        .axis = EditorWorkspaceSplitAxis::LeftRight,
        .first = mainWorkArea.Unwrap(),
        .second = inspectorGroup.Unwrap(),
        .ratio = 0.75F,
    });
    ASSERT_TRUE(root.IsOk()) << root.GetError().Message();

    fixture.layout = {.primaryRoot = root.Unwrap(), .nodes = std::move(nodes)};
    fixture.anchors = {.viewportLeaf = viewportId,
                       .mainWorkAreaRoot = viewportId,
                       .bottomStrip = SceneWorkspaceBottomStrip{.root = utilityId}};

    auto validated =
        ValidateSceneWorkspacePolicy(fixture.layout, fixture.anchors, fixture.paneRegistry);
    ASSERT_TRUE(validated.IsOk()) << validated.GetError().Message();
}

} // namespace
