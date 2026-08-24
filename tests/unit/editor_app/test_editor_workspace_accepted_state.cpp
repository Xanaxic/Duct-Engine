#include "editor-app/app/workspace/editor_workspace_accepted_state.h"

#include "editor-app/app/workspace/editor_pane_registry.h"
#include "engine/core/error/error_code.h"

#include <gtest/gtest.h>

#include <initializer_list>
#include <limits>
#include <memory>
#include <string>
#include <string_view>
#include <utility>

namespace {

using duct::ErrorCode;
using duct::Result;
using namespace duct::editor;

class AcceptedStatePaneProvider final : public IEditorPaneProvider {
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

[[nodiscard]] auto PaneKey(std::string_view value) -> EditorPaneStableKey {
    return EditorPaneStableKey{.value = std::string(value)};
}

[[nodiscard]] auto FreezeRegistry(std::initializer_list<std::string_view> stableKeys)
    -> FrozenEditorPaneRegistry {
    EditorPaneRegistry registry;
    for (const auto stableKey : stableKeys) {
        auto registered = registry.RegisterPane({
            .stableKey = PaneKey(stableKey),
            .title = "Pane",
            .icon = duct::ui_theme::EditorIconRole::EditorPanel,
            .category = EditorPaneCategory::Panel,
            .capabilities = EditorPaneCapabilities::Close | EditorPaneCapabilities::Tab |
                            EditorPaneCapabilities::Split | EditorPaneCapabilities::Float,
            .sizeContract =
                {
                    .ideal = {.width = 320.0F, .height = 320.0F},
                    .usableMinimum = {.width = 240.0F, .height = 180.0F},
                    .emergencyMinimum = {.width = 180.0F, .height = 100.0F},
                },
            .provider = std::make_unique<AcceptedStatePaneProvider>(),
        });
        EXPECT_TRUE(registered.IsOk()) << registered.GetError().Message();
    }
    auto frozen = registry.Freeze();
    EXPECT_TRUE(frozen.IsOk()) << frozen.GetError().Message();
    return std::move(frozen).Unwrap();
}

[[nodiscard]] auto AddNode(EditorWorkspaceNodeArena& nodes, EditorWorkspaceNodeContent content)
    -> EditorWorkspaceNodeId {
    return std::move(nodes.AddNode(std::move(content))).Unwrap();
}

[[nodiscard]] auto MakeAcceptedState() -> EditorWorkspaceAcceptedState {
    EditorWorkspaceNodeArena nodes;
    const auto viewport = AddNode(nodes, EditorWorkspaceViewportLeaf{});
    const auto hierarchy = PaneKey("scene.hierarchy");
    const auto hierarchyGroup =
        AddNode(nodes, EditorWorkspacePaneGroup{.tabs = {hierarchy}, .activePane = hierarchy});
    const auto root = AddNode(nodes, EditorWorkspaceBinarySplit{
                                         .axis = EditorWorkspaceSplitAxis::LeftRight,
                                         .first = viewport,
                                         .second = hierarchyGroup,
                                         .ratio = 0.7F,
                                     });
    return {
        .layout = {.primaryRoot = root, .nodes = std::move(nodes)},
        .anchors = {.viewportLeaf = viewport, .mainWorkAreaRoot = root},
        .toolStation =
            {
                .placement =
                    EditorWorkspaceDockedToolStationPlacement{
                        .side = EditorWorkspaceToolStationSide::Left},
                .visible = true,
                .contextDeckExpanded = false,
            },
    };
}

[[nodiscard]] auto MakeFloatingBlueprint(std::initializer_list<std::string_view> paneKeys)
    -> EditorWorkspaceRecoveryTreeBlueprint {
    EditorWorkspaceNodeArena nodes;
    std::vector<EditorPaneStableKey> tabs;
    for (const auto paneKey : paneKeys) {
        tabs.push_back(PaneKey(paneKey));
    }
    const auto root =
        AddNode(nodes, EditorWorkspacePaneGroup{.tabs = tabs, .activePane = tabs.front()});
    return {.root = root, .nodes = std::move(nodes)};
}

TEST(EditorWorkspaceAcceptedStateValidation, AcceptsOwnedProductState) {
    auto registry = FreezeRegistry({"scene.hierarchy"});
    auto state = MakeAcceptedState();

    auto result = ValidateEditorWorkspaceAcceptedState(state, registry);

    EXPECT_TRUE(result.IsOk()) << result.GetError().Message();
}

TEST(EditorWorkspaceAcceptedStateValidation, RejectsInvalidFloatingToolStationRectangle) {
    auto registry = FreezeRegistry({"scene.hierarchy"});
    auto state = MakeAcceptedState();
    state.toolStation.placement = EditorWorkspaceFloatingToolStationPlacement{
        .logicalRect = {.x = 0.0F,
                        .y = 0.0F,
                        .width = std::numeric_limits<float>::infinity(),
                        .height = 400.0F},
    };

    auto result = ValidateEditorWorkspaceAcceptedState(state, registry);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), ErrorCode::InvalidData);
}

TEST(EditorWorkspaceAcceptedStateValidation, RejectsPaneThatIsVisibleAndHidden) {
    auto registry = FreezeRegistry({"scene.hierarchy"});
    auto state = MakeAcceptedState();
    state.hidden.panes.push_back({
        .pane = PaneKey("scene.hierarchy"),
        .recovery = EditorWorkspaceDockedPaneRecovery{},
    });

    auto result = ValidateEditorWorkspaceAcceptedState(state, registry);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), ErrorCode::InvalidData);
}

TEST(EditorWorkspaceAcceptedStateValidation, AcceptsDockedRecoveryWithNoLiveCandidate) {
    auto registry = FreezeRegistry({"scene.hierarchy", "scene.inspector"});
    auto state = MakeAcceptedState();
    state.hidden.panes.push_back({
        .pane = PaneKey("scene.inspector"),
        .recovery = EditorWorkspaceDockedPaneRecovery{},
    });

    auto result = ValidateEditorWorkspaceAcceptedState(state, registry);

    EXPECT_TRUE(result.IsOk()) << result.GetError().Message();
}

TEST(EditorWorkspaceAcceptedStateValidation, AcceptsOrderedDockedRecoveryCandidates) {
    auto registry = FreezeRegistry({"scene.hierarchy", "scene.inspector"});
    auto state = MakeAcceptedState();
    state.hidden.panes.push_back({
        .pane = PaneKey("scene.inspector"),
        .recovery =
            EditorWorkspaceDockedPaneRecovery{
                .candidates =
                    {
                        EditorWorkspaceTabRecoveryCandidate{
                            .paneGroup = EditorWorkspaceNodeId{2U},
                            .tabIndex = 1U,
                        },
                        EditorWorkspaceSplitRecoveryCandidate{
                            .targetNode = state.layout.primaryRoot,
                            .axis = EditorWorkspaceSplitAxis::LeftRight,
                            .placement = EditorWorkspaceSplitPlacement::After,
                            .firstChildRatio = 0.7F,
                        },
                    },
            },
    });

    auto result = ValidateEditorWorkspaceAcceptedState(state, registry);

    EXPECT_TRUE(result.IsOk()) << result.GetError().Message();
}

TEST(EditorWorkspaceAcceptedStateValidation, RejectsTabRecoveryTargetThatIsNotPaneGroup) {
    auto registry = FreezeRegistry({"scene.hierarchy", "scene.inspector"});
    auto state = MakeAcceptedState();
    state.hidden.panes.push_back({
        .pane = PaneKey("scene.inspector"),
        .recovery =
            EditorWorkspaceDockedPaneRecovery{
                .candidates = {EditorWorkspaceTabRecoveryCandidate{
                    .paneGroup = state.anchors.viewportLeaf,
                    .tabIndex = 0,
                }},
            },
    });

    auto result = ValidateEditorWorkspaceAcceptedState(state, registry);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), ErrorCode::InvalidData);
}

TEST(EditorWorkspaceAcceptedStateValidation, AcceptsSharedHiddenFloatingRecoveryBlueprint) {
    auto registry = FreezeRegistry({"scene.hierarchy", "scene.asset_browser", "scene.console"});
    auto state = MakeAcceptedState();
    const EditorWorkspaceRecoveryGroupId groupId{1U};
    state.hidden.floatingGroups.push_back({
        .id = groupId,
        .blueprint = MakeFloatingBlueprint({"scene.asset_browser", "scene.console"}),
        .placement =
            EditorWorkspaceStoredFloatingRecoveryPlacement{
                .logicalRect = {.x = 100.0F, .y = 120.0F, .width = 640.0F, .height = 480.0F}},
    });
    state.hidden.panes.push_back({
        .pane = PaneKey("scene.asset_browser"),
        .recovery = EditorWorkspaceFloatingPaneRecovery{.group = groupId},
    });
    state.hidden.panes.push_back({
        .pane = PaneKey("scene.console"),
        .recovery = EditorWorkspaceFloatingPaneRecovery{.group = groupId},
    });

    auto result = ValidateEditorWorkspaceAcceptedState(state, registry);

    EXPECT_TRUE(result.IsOk()) << result.GetError().Message();
}

TEST(EditorWorkspaceAcceptedStateValidation, AcceptsPartiallyRestoredFloatingRecoveryGroup) {
    auto registry = FreezeRegistry({"scene.hierarchy", "scene.asset_browser", "scene.console"});
    auto state = MakeAcceptedState();
    const auto assetBrowser = PaneKey("scene.asset_browser");
    const auto floatingRoot =
        AddNode(state.layout.nodes,
                EditorWorkspacePaneGroup{.tabs = {assetBrowser}, .activePane = assetBrowser});
    state.layout.floatingRoots.push_back({
        .root = floatingRoot,
        .logicalRect = {.x = 100.0F, .y = 120.0F, .width = 640.0F, .height = 480.0F},
    });
    const EditorWorkspaceRecoveryGroupId groupId{1U};
    state.hidden.floatingGroups.push_back({
        .id = groupId,
        .blueprint = MakeFloatingBlueprint({"scene.asset_browser", "scene.console"}),
        .placement = EditorWorkspaceVisibleFloatingRecoveryPlacement{.root = floatingRoot},
    });
    state.hidden.panes.push_back({
        .pane = PaneKey("scene.console"),
        .recovery = EditorWorkspaceFloatingPaneRecovery{.group = groupId},
    });

    auto result = ValidateEditorWorkspaceAcceptedState(state, registry);

    EXPECT_TRUE(result.IsOk()) << result.GetError().Message();
}

TEST(EditorWorkspaceAcceptedStateValidation, RejectsUnknownFloatingRecoveryGroup) {
    auto registry = FreezeRegistry({"scene.hierarchy", "scene.console"});
    auto state = MakeAcceptedState();
    state.hidden.panes.push_back({
        .pane = PaneKey("scene.console"),
        .recovery =
            EditorWorkspaceFloatingPaneRecovery{.group = EditorWorkspaceRecoveryGroupId{99U}},
    });

    auto result = ValidateEditorWorkspaceAcceptedState(state, registry);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), ErrorCode::InvalidData);
}

TEST(EditorWorkspaceAcceptedStateValidation, RejectsUnownedPaneInFloatingRecoveryBlueprint) {
    auto registry = FreezeRegistry({"scene.hierarchy", "scene.asset_browser", "scene.console"});
    auto state = MakeAcceptedState();
    const EditorWorkspaceRecoveryGroupId groupId{1U};
    state.hidden.floatingGroups.push_back({
        .id = groupId,
        .blueprint = MakeFloatingBlueprint({"scene.asset_browser", "scene.console"}),
        .placement =
            EditorWorkspaceStoredFloatingRecoveryPlacement{
                .logicalRect = {.x = 100.0F, .y = 120.0F, .width = 640.0F, .height = 480.0F}},
    });
    state.hidden.panes.push_back({
        .pane = PaneKey("scene.asset_browser"),
        .recovery = EditorWorkspaceFloatingPaneRecovery{.group = groupId},
    });

    auto result = ValidateEditorWorkspaceAcceptedState(state, registry);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), ErrorCode::InvalidData);
}

TEST(EditorWorkspaceAcceptedStateValidation, RejectsViewportInFloatingRecoveryBlueprint) {
    auto registry = FreezeRegistry({"scene.hierarchy", "scene.console"});
    auto state = MakeAcceptedState();
    EditorWorkspaceNodeArena blueprintNodes;
    const auto blueprintRoot = AddNode(blueprintNodes, EditorWorkspaceViewportLeaf{});
    const EditorWorkspaceRecoveryGroupId groupId{1U};
    state.hidden.floatingGroups.push_back({
        .id = groupId,
        .blueprint = {.root = blueprintRoot, .nodes = std::move(blueprintNodes)},
        .placement =
            EditorWorkspaceStoredFloatingRecoveryPlacement{
                .logicalRect = {.x = 100.0F, .y = 120.0F, .width = 640.0F, .height = 480.0F}},
    });
    state.hidden.panes.push_back({
        .pane = PaneKey("scene.console"),
        .recovery = EditorWorkspaceFloatingPaneRecovery{.group = groupId},
    });

    auto result = ValidateEditorWorkspaceAcceptedState(state, registry);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), ErrorCode::InvalidData);
}

TEST(EditorWorkspaceAcceptedStateValidation, RejectsVisibleRecoveryRootOutsideFloatingRoots) {
    auto registry = FreezeRegistry({"scene.hierarchy", "scene.console"});
    auto state = MakeAcceptedState();
    const EditorWorkspaceRecoveryGroupId groupId{1U};
    state.hidden.floatingGroups.push_back({
        .id = groupId,
        .blueprint = MakeFloatingBlueprint({"scene.console"}),
        .placement =
            EditorWorkspaceVisibleFloatingRecoveryPlacement{.root = state.anchors.mainWorkAreaRoot},
    });
    state.hidden.panes.push_back({
        .pane = PaneKey("scene.console"),
        .recovery = EditorWorkspaceFloatingPaneRecovery{.group = groupId},
    });

    auto result = ValidateEditorWorkspaceAcceptedState(state, registry);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), ErrorCode::InvalidData);
}

TEST(EditorWorkspaceAcceptedStateValidation, RejectsInvalidFloatingRootRectangle) {
    auto registry = FreezeRegistry({"scene.hierarchy", "scene.console"});
    auto state = MakeAcceptedState();
    const auto console = PaneKey("scene.console");
    const auto floatingRoot = AddNode(
        state.layout.nodes, EditorWorkspacePaneGroup{.tabs = {console}, .activePane = console});
    state.layout.floatingRoots.push_back({
        .root = floatingRoot,
        .logicalRect = {.x = 100.0F, .y = 120.0F, .width = 0.0F, .height = 480.0F},
    });

    auto result = ValidateEditorWorkspaceAcceptedState(state, registry);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), ErrorCode::InvalidData);
}

} // namespace
