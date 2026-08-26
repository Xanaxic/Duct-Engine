#include "editor-app/app/workspace/editor_scene_workspace_layout_defaults.h"

#include "engine/core/error/result_macros.h"

#include <gtest/gtest.h>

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

[[nodiscard]] auto MakeSizeContract(EditorWorkspaceLogicalExtent ideal,
                                    EditorWorkspaceLogicalExtent usableMinimum)
    -> EditorWorkspaceSizeContract {
    return {
        .ideal = ideal,
        .usableMinimum = usableMinimum,
        .emergencyMinimum = {.width = usableMinimum.width * 0.75F,
                             .height = usableMinimum.height * 0.75F},
    };
}

auto RegisterPane(EditorPaneRegistry& registry, std::string_view stableKey,
                  EditorPaneCategory category, EditorWorkspaceSizeContract sizeContract) -> void {
    auto registered = registry.RegisterPane({
        .stableKey = {.value = std::string(stableKey)},
        .title = "Pane",
        .icon = ui_theme::EditorIconRole::EditorPanel,
        .category = category,
        .capabilities = EditorPaneCapabilities::Close | EditorPaneCapabilities::Tab |
                        EditorPaneCapabilities::Split,
        .sizeContract = sizeContract,
        .provider = std::make_unique<StubPaneProvider>(),
    });
    ASSERT_TRUE(registered.IsOk()) << registered.GetError().Message();
}

[[nodiscard]] auto ScenePaneKeys() -> SceneWorkspacePaneKeys {
    return {
        .hierarchy = {.value = "test.scene.hierarchy"},
        .inspector = {.value = "test.scene.inspector"},
        .assetBrowser = {.value = "test.scene.asset_browser"},
        .console = {.value = "test.scene.console"},
        .output = {.value = "test.scene.output"},
    };
}

[[nodiscard]] auto MakePaneRegistry() -> FrozenEditorPaneRegistry {
    const auto paneKeys = ScenePaneKeys();
    EditorPaneRegistry registry;
    RegisterPane(
        registry, paneKeys.hierarchy.value, EditorPaneCategory::Panel,
        MakeSizeContract({.width = 320.0F, .height = 320.0F}, {.width = 240.0F, .height = 180.0F}));
    RegisterPane(
        registry, paneKeys.inspector.value, EditorPaneCategory::Panel,
        MakeSizeContract({.width = 340.0F, .height = 480.0F}, {.width = 280.0F, .height = 260.0F}));
    RegisterPane(
        registry, paneKeys.assetBrowser.value, EditorPaneCategory::Utility,
        MakeSizeContract({.width = 720.0F, .height = 320.0F}, {.width = 480.0F, .height = 220.0F}));
    RegisterPane(
        registry, paneKeys.console.value, EditorPaneCategory::Utility,
        MakeSizeContract({.width = 640.0F, .height = 260.0F}, {.width = 400.0F, .height = 160.0F}));
    RegisterPane(
        registry, paneKeys.output.value, EditorPaneCategory::Utility,
        MakeSizeContract({.width = 640.0F, .height = 260.0F}, {.width = 400.0F, .height = 160.0F}));
    auto frozen = registry.Freeze();
    EXPECT_TRUE(frozen.IsOk()) << frozen.GetError().Message();
    return std::move(frozen).Unwrap();
}

[[nodiscard]] auto FindNode(const EditorWorkspaceLayout& layout, EditorWorkspaceNodeId id)
    -> const EditorWorkspaceNode* {
    const auto found = std::ranges::find(layout.nodes.Nodes(), id, &EditorWorkspaceNode::id);
    return found == layout.nodes.Nodes().end() ? nullptr : &*found;
}

[[nodiscard]] constexpr auto DefaultLayoutMetrics() -> EditorSceneWorkspaceLayoutMetrics {
    return {
        .workspaceExtent = {.width = 1600.0F, .height = 900.0F},
        .viewportUsableMinimum = {.width = 640.0F, .height = 360.0F},
        .toolStationUsableMinimum = {.width = 260.0F, .height = 320.0F},
        .splitterThickness = 4.0F,
    };
}

TEST(EditorSceneWorkspaceLayoutDefaults, BuildsProductTopologyFromCurrentWorkspace) {
    const auto paneKeys = ScenePaneKeys();
    auto paneRegistry = MakePaneRegistry();
    const auto metrics = DefaultLayoutMetrics();

    auto built = BuildDefaultSceneWorkspaceLayout(paneRegistry, paneKeys, metrics);

    ASSERT_TRUE(built.IsOk()) << built.GetError().Message();
    const auto& sceneWorkspace = built.Unwrap();
    const auto& layout = sceneWorkspace.layout;
    EXPECT_TRUE(layout.floatingRoots.empty());
    EXPECT_EQ(layout.nodes.Nodes().size(), 7U);

    const auto* rootNode = FindNode(layout, layout.primaryRoot);
    ASSERT_NE(rootNode, nullptr);
    const auto* root = std::get_if<EditorWorkspaceBinarySplit>(&rootNode->content);
    ASSERT_NE(root, nullptr);
    EXPECT_EQ(root->axis, EditorWorkspaceSplitAxis::LeftRight);
    EXPECT_NEAR(root->ratio, 1256.0F / 1596.0F, 0.0001F);

    const auto* mainWorkAreaNode = FindNode(layout, root->first);
    ASSERT_NE(mainWorkAreaNode, nullptr);
    const auto* mainWorkArea = std::get_if<EditorWorkspaceBinarySplit>(&mainWorkAreaNode->content);
    ASSERT_NE(mainWorkArea, nullptr);
    EXPECT_EQ(mainWorkArea->axis, EditorWorkspaceSplitAxis::TopBottom);
    EXPECT_EQ(mainWorkArea->first, sceneWorkspace.anchors.viewportLeaf);
    EXPECT_EQ(mainWorkArea->first, sceneWorkspace.anchors.mainWorkAreaRoot);
    ASSERT_TRUE(sceneWorkspace.anchors.bottomStrip.has_value());
    EXPECT_EQ(mainWorkArea->second, sceneWorkspace.anchors.bottomStrip->root);
    EXPECT_EQ(sceneWorkspace.anchors.bottomStrip->span.left,
              EditorBottomStripLeftBoundary::Workspace);
    EXPECT_EQ(sceneWorkspace.anchors.bottomStrip->span.right,
              EditorBottomStripRightBoundary::Viewport);
    EXPECT_NEAR(mainWorkArea->ratio, 576.0F / 896.0F, 0.0001F);

    const auto* utilityNode = FindNode(layout, mainWorkArea->second);
    ASSERT_NE(utilityNode, nullptr);
    const auto* utilityGroup = std::get_if<EditorWorkspacePaneGroup>(&utilityNode->content);
    ASSERT_NE(utilityGroup, nullptr);
    ASSERT_EQ(utilityGroup->tabs.size(), 3U);
    EXPECT_EQ(utilityGroup->tabs[0], paneKeys.assetBrowser);
    EXPECT_EQ(utilityGroup->tabs[1], paneKeys.console);
    EXPECT_EQ(utilityGroup->tabs[2], paneKeys.output);
    EXPECT_EQ(utilityGroup->activePane, paneKeys.assetBrowser);

    const auto* panelColumnNode = FindNode(layout, root->second);
    ASSERT_NE(panelColumnNode, nullptr);
    const auto* panelColumn = std::get_if<EditorWorkspaceBinarySplit>(&panelColumnNode->content);
    ASSERT_NE(panelColumn, nullptr);
    EXPECT_EQ(panelColumn->axis, EditorWorkspaceSplitAxis::TopBottom);
    EXPECT_NEAR(panelColumn->ratio, 0.4F, 0.0001F);

    const auto* hierarchyNode = FindNode(layout, panelColumn->first);
    ASSERT_NE(hierarchyNode, nullptr);
    const auto* hierarchy = std::get_if<EditorWorkspacePaneGroup>(&hierarchyNode->content);
    ASSERT_NE(hierarchy, nullptr);
    ASSERT_EQ(hierarchy->tabs.size(), 1U);
    EXPECT_EQ(hierarchy->tabs.front(), paneKeys.hierarchy);

    const auto* inspectorNode = FindNode(layout, panelColumn->second);
    ASSERT_NE(inspectorNode, nullptr);
    const auto* inspector = std::get_if<EditorWorkspacePaneGroup>(&inspectorNode->content);
    ASSERT_NE(inspector, nullptr);
    ASSERT_EQ(inspector->tabs.size(), 1U);
    EXPECT_EQ(inspector->tabs.front(), paneKeys.inspector);

    EXPECT_TRUE(ValidateEditorWorkspaceLayout(layout, paneRegistry).IsOk());
}

TEST(EditorSceneWorkspaceLayoutDefaults, GivesAdditionalWidthToTheMainWorkArea) {
    const auto paneKeys = ScenePaneKeys();
    auto paneRegistry = MakePaneRegistry();
    const auto standardMetrics = DefaultLayoutMetrics();
    auto wideMetrics = standardMetrics;
    wideMetrics.workspaceExtent.width = 1800.0F;

    auto standard = BuildDefaultSceneWorkspaceLayout(paneRegistry, paneKeys, standardMetrics);
    auto wide = BuildDefaultSceneWorkspaceLayout(paneRegistry, paneKeys, wideMetrics);

    ASSERT_TRUE(standard.IsOk()) << standard.GetError().Message();
    ASSERT_TRUE(wide.IsOk()) << wide.GetError().Message();
    const auto* standardRootNode =
        FindNode(standard.Unwrap().layout, standard.Unwrap().layout.primaryRoot);
    const auto* wideRootNode = FindNode(wide.Unwrap().layout, wide.Unwrap().layout.primaryRoot);
    ASSERT_NE(standardRootNode, nullptr);
    ASSERT_NE(wideRootNode, nullptr);
    const auto* standardRoot = std::get_if<EditorWorkspaceBinarySplit>(&standardRootNode->content);
    const auto* wideRoot = std::get_if<EditorWorkspaceBinarySplit>(&wideRootNode->content);
    ASSERT_NE(standardRoot, nullptr);
    ASSERT_NE(wideRoot, nullptr);
    const float standardPanelWidth =
        (1.0F - standardRoot->ratio) *
        (standardMetrics.workspaceExtent.width - standardMetrics.splitterThickness);
    const float widePanelWidth = (1.0F - wideRoot->ratio) * (wideMetrics.workspaceExtent.width -
                                                             wideMetrics.splitterThickness);
    EXPECT_NEAR(standardPanelWidth, 340.0F, 0.0001F);
    EXPECT_NEAR(widePanelWidth, 340.0F, 0.0001F);
    EXPECT_GT(wideRoot->ratio, standardRoot->ratio);
}

TEST(EditorSceneWorkspaceLayoutDefaults, RejectsWidthBelowUsableMinimums) {
    const auto paneKeys = ScenePaneKeys();
    auto paneRegistry = MakePaneRegistry();
    auto metrics = DefaultLayoutMetrics();
    metrics.workspaceExtent.width = 1100.0F;

    auto built = BuildDefaultSceneWorkspaceLayout(paneRegistry, paneKeys, metrics);

    ASSERT_TRUE(built.IsErr());
    EXPECT_EQ(built.GetError().Code(), ErrorCode::InvalidData);
}

} // namespace
