#include "editor-app/app/workspace/editor_workspace_session.h"
#include "tests/support/ui_layout_scale_test_support.h"

#include "editor-app/app/workspace/editor_pane_registry.h"
#include "editor-app/app/workspace/editor_scene_pane_keys.h"
#include "editor-app/app/workspace/editor_scene_workspace_layout_defaults.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <memory>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace {

using duct::Result;
using namespace duct::editor;

class SessionPaneProvider final : public IEditorPaneProvider {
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

[[nodiscard]] auto FreezeRegistry() -> FrozenEditorPaneRegistry {
    EditorPaneRegistry registry;
    struct PaneRegistration {
        std::string_view key;
        EditorPaneCategory category = EditorPaneCategory::Panel;
    };
    constexpr std::array registrations{
        PaneRegistration{.key = "scene.hierarchy"},
        PaneRegistration{.key = "scene.inspector"},
        PaneRegistration{.key = "scene.asset_browser", .category = EditorPaneCategory::Utility},
        PaneRegistration{.key = "scene.console", .category = EditorPaneCategory::Utility},
        PaneRegistration{.key = "scene.output_log", .category = EditorPaneCategory::Utility},
        PaneRegistration{.key = "plugin.metrics", .category = EditorPaneCategory::Utility},
    };
    for (const auto& registration : registrations) {
        auto registered = registry.RegisterPane({
            .stableKey = PaneKey(registration.key),
            .title = "Pane",
            .icon = duct::ui_theme::EditorIconRole::EditorPanel,
            .category = registration.category,
            .capabilities = EditorPaneCapabilities::Close | EditorPaneCapabilities::Tab |
                            EditorPaneCapabilities::Split | EditorPaneCapabilities::Float,
            .sizeContract =
                {
                    .ideal = {.width = 260.0F, .height = 300.0F},
                    .usableMinimum = {.width = 180.0F, .height = 160.0F},
                    .emergencyMinimum = {.width = 140.0F, .height = 100.0F},
                },
            .provider = std::make_unique<SessionPaneProvider>(),
        });
        EXPECT_TRUE(registered.IsOk()) << registered.GetError().Message();
    }
    auto frozen = registry.Freeze();
    EXPECT_TRUE(frozen.IsOk()) << frozen.GetError().Message();
    return std::move(frozen).Unwrap();
}

[[nodiscard]] auto ScenePaneKeys() -> SceneWorkspacePaneKeys {
    return {
        .hierarchy = PaneKey("scene.hierarchy"),
        .inspector = PaneKey("scene.inspector"),
        .assetBrowser = PaneKey("scene.asset_browser"),
        .console = PaneKey("scene.console"),
        .output = PaneKey("scene.output_log"),
    };
}

[[nodiscard]] constexpr auto DefaultLayoutMetrics() -> EditorSceneWorkspaceLayoutMetrics {
    return {
        .workspaceExtent = {.width = 1000.0F, .height = 700.0F},
        .viewportUsableMinimum = {.width = 320.0F, .height = 240.0F},
        .toolStationUsableMinimum = {.width = 260.0F, .height = 320.0F},
        .splitterThickness = 4.0F,
    };
}

[[nodiscard]] auto AddNode(EditorWorkspaceNodeArena& nodes, EditorWorkspaceNodeContent content)
    -> EditorWorkspaceNodeId {
    return std::move(nodes.AddNode(std::move(content))).Unwrap();
}

struct SessionFixtureState {
    EditorWorkspaceAcceptedState accepted;
    EditorWorkspaceNodeId viewport;
    EditorWorkspaceNodeId sourceGroup;
    EditorWorkspaceNodeId targetGroup;
};

[[nodiscard]] auto MakeAcceptedState() -> SessionFixtureState {
    EditorWorkspaceNodeArena nodes;
    const auto viewport = AddNode(nodes, EditorWorkspaceViewportLeaf{});
    const auto hierarchy = PaneKey("scene.hierarchy");
    const auto sourceGroup =
        AddNode(nodes, EditorWorkspacePaneGroup{.tabs = {hierarchy}, .activePane = hierarchy});
    const auto root = AddNode(nodes, EditorWorkspaceBinarySplit{
                                         .axis = EditorWorkspaceSplitAxis::LeftRight,
                                         .first = viewport,
                                         .second = sourceGroup,
                                         .ratio = 0.72F,
                                     });
    EditorWorkspaceAcceptedState accepted{
        .layout = {.primaryRoot = root, .nodes = std::move(nodes)},
        .anchors = {.viewportLeaf = viewport, .mainWorkAreaRoot = viewport},
        .toolStation =
            {
                .placement = EditorWorkspaceDockedToolStationPlacement{},
                .visible = false,
            },
    };
    accepted.hidden.panes.push_back({
        .pane = PaneKey("scene.inspector"),
        .recovery =
            EditorWorkspaceDockedPaneRecovery{
                .candidates =
                    {
                        EditorWorkspaceTabRecoveryCandidate{
                            .paneGroup = sourceGroup,
                            .tabIndex = 1U,
                        },
                        EditorWorkspaceSplitRecoveryCandidate{
                            .targetNode = viewport,
                            .axis = EditorWorkspaceSplitAxis::LeftRight,
                            .placement = EditorWorkspaceSplitPlacement::After,
                            .firstChildRatio = 0.7F,
                        },
                    },
            },
    });
    return {.accepted = std::move(accepted), .viewport = viewport, .sourceGroup = sourceGroup};
}

[[nodiscard]] auto MakeMultiTabAcceptedState() -> SessionFixtureState {
    EditorWorkspaceNodeArena nodes;
    const auto viewport = AddNode(nodes, EditorWorkspaceViewportLeaf{});
    const auto hierarchy = PaneKey("scene.hierarchy");
    const auto inspector = PaneKey("scene.inspector");
    const auto sourceGroup = AddNode(
        nodes, EditorWorkspacePaneGroup{.tabs = {hierarchy, inspector}, .activePane = hierarchy});
    const auto root = AddNode(nodes, EditorWorkspaceBinarySplit{
                                         .axis = EditorWorkspaceSplitAxis::LeftRight,
                                         .first = viewport,
                                         .second = sourceGroup,
                                         .ratio = 0.72F,
                                     });
    return {
        .accepted =
            {
                .layout = {.primaryRoot = root, .nodes = std::move(nodes)},
                .anchors = {.viewportLeaf = viewport, .mainWorkAreaRoot = viewport},
                .toolStation =
                    {
                        .placement = EditorWorkspaceDockedToolStationPlacement{},
                        .visible = false,
                    },
            },
        .viewport = viewport,
        .sourceGroup = sourceGroup,
    };
}

[[nodiscard]] auto MakeFloatingRecoveryAcceptedState() -> SessionFixtureState {
    EditorWorkspaceNodeArena nodes;
    const auto viewport = AddNode(nodes, EditorWorkspaceViewportLeaf{});
    const auto hierarchy = PaneKey("scene.hierarchy");
    const auto floatingGroup =
        AddNode(nodes, EditorWorkspacePaneGroup{.tabs = {hierarchy}, .activePane = hierarchy});

    EditorWorkspaceNodeArena blueprintNodes;
    const auto inspector = PaneKey("scene.inspector");
    const auto blueprintRoot =
        AddNode(blueprintNodes,
                EditorWorkspacePaneGroup{.tabs = {hierarchy, inspector}, .activePane = hierarchy});
    const EditorWorkspaceRecoveryGroupId recoveryGroup{1U};
    EditorWorkspaceAcceptedState accepted{
        .layout =
            {
                .primaryRoot = viewport,
                .floatingRoots = {{.root = floatingGroup,
                                   .logicalRect = {.x = 1040.0F,
                                                   .y = 80.0F,
                                                   .width = 360.0F,
                                                   .height = 480.0F}}},
                .nodes = std::move(nodes),
            },
        .anchors = {.viewportLeaf = viewport, .mainWorkAreaRoot = viewport},
        .toolStation =
            {
                .placement = EditorWorkspaceDockedToolStationPlacement{},
                .visible = false,
            },
        .hidden =
            {
                .panes = {{.pane = inspector,
                           .recovery =
                               EditorWorkspaceFloatingPaneRecovery{.group = recoveryGroup}}},
                .floatingGroups =
                    {{.id = recoveryGroup,
                      .blueprint = {.root = blueprintRoot, .nodes = std::move(blueprintNodes)},
                      .placement =
                          EditorWorkspaceVisibleFloatingRecoveryPlacement{.root = floatingGroup}}},
            },
    };
    return {
        .accepted = std::move(accepted),
        .viewport = viewport,
        .sourceGroup = floatingGroup,
    };
}

[[nodiscard]] auto MakeStandaloneFloatingAcceptedState() -> SessionFixtureState {
    EditorWorkspaceNodeArena nodes;
    const auto viewport = AddNode(nodes, EditorWorkspaceViewportLeaf{});
    const auto hierarchy = PaneKey("scene.hierarchy");
    const auto floatingGroup =
        AddNode(nodes, EditorWorkspacePaneGroup{.tabs = {hierarchy}, .activePane = hierarchy});
    return {
        .accepted =
            {
                .layout =
                    {
                        .primaryRoot = viewport,
                        .floatingRoots = {{.root = floatingGroup,
                                           .logicalRect = {.x = 1040.0F,
                                                           .y = 80.0F,
                                                           .width = 360.0F,
                                                           .height = 480.0F}}},
                        .nodes = std::move(nodes),
                    },
                .anchors = {.viewportLeaf = viewport, .mainWorkAreaRoot = viewport},
                .toolStation =
                    {
                        .placement = EditorWorkspaceDockedToolStationPlacement{},
                        .visible = false,
                    },
            },
        .viewport = viewport,
        .sourceGroup = floatingGroup,
    };
}

[[nodiscard]] auto MakeBottomStripAcceptedState() -> SessionFixtureState {
    EditorWorkspaceNodeArena nodes;
    const auto viewport = AddNode(nodes, EditorWorkspaceViewportLeaf{});
    const auto console = PaneKey("scene.console");
    const auto bottomStrip =
        AddNode(nodes, EditorWorkspacePaneGroup{.tabs = {console}, .activePane = console});
    const auto root = AddNode(nodes, EditorWorkspaceBinarySplit{
                                         .axis = EditorWorkspaceSplitAxis::TopBottom,
                                         .first = viewport,
                                         .second = bottomStrip,
                                         .ratio = 0.7F,
                                     });
    return {
        .accepted =
            {
                .layout = {.primaryRoot = root, .nodes = std::move(nodes)},
                .anchors = {.viewportLeaf = viewport,
                            .mainWorkAreaRoot = viewport,
                            .bottomStrip = SceneWorkspaceBottomStrip{.root = bottomStrip}},
                .toolStation =
                    {
                        .placement = EditorWorkspaceDockedToolStationPlacement{},
                        .visible = false,
                    },
            },
        .viewport = viewport,
        .sourceGroup = bottomStrip,
    };
}

[[nodiscard]] auto MakePluginHiddenAcceptedState() -> SessionFixtureState {
    EditorWorkspaceNodeArena nodes;
    const auto viewport = AddNode(nodes, EditorWorkspaceViewportLeaf{});
    EditorWorkspaceAcceptedState accepted{
        .layout = {.primaryRoot = viewport, .nodes = std::move(nodes)},
        .anchors = {.viewportLeaf = viewport, .mainWorkAreaRoot = viewport},
        .toolStation =
            {
                .placement = EditorWorkspaceDockedToolStationPlacement{},
                .visible = false,
            },
    };
    accepted.hidden.panes.push_back({
        .pane = PaneKey("plugin.metrics"),
        .recovery = EditorWorkspaceDockedPaneRecovery{},
    });
    return {.accepted = std::move(accepted), .viewport = viewport};
}

[[nodiscard]] auto
SolveGeometry(const EditorWorkspaceSession& session, const FrozenEditorPaneRegistry& paneRegistry,
              duct::ui_runtime::UiUserScale userScale = duct::ui_runtime::UiUserScale::Percent100,
              EditorWorkspaceSizeTier sizeTier = EditorWorkspaceSizeTier::UsableMinimum,
              EditorWorkspaceLogicalExtent workspaceExtent = {.width = 1000.0F, .height = 700.0F})
    -> EditorWorkspaceGeometry {
    auto solved = SolveWorkspaceGeometry({
        .layout = session.AcceptedState().layout,
        .paneRegistry = paneRegistry,
        .anchors = session.AcceptedState().anchors,
        .toolStation = session.AcceptedState().toolStation,
        .workspaceRect = {.x = 0.0F,
                          .y = 0.0F,
                          .width = workspaceExtent.width,
                          .height = workspaceExtent.height},
        .viewportSizeContract =
            {
                .ideal = {.width = 640.0F, .height = 480.0F},
                .usableMinimum = {.width = 320.0F, .height = 240.0F},
                .emergencyMinimum = {.width = 240.0F, .height = 160.0F},
            },
        .splitterThickness = 4.0F,
        .uiScale = duct::test::MakeUiLayoutScale(userScale),
        .sizeTier = sizeTier,
        .paneTabHeight = 19.0F * duct::test::MakeUiLayoutScale(userScale).Value(),
    });
    EXPECT_TRUE(solved.IsOk()) << solved.GetError().Message();
    return std::move(solved).Unwrap();
}

[[nodiscard]] auto FindPaneGroup(const EditorWorkspaceLayout& layout,
                                 const EditorPaneStableKey& pane) -> EditorWorkspaceNodeId {
    for (const auto& node : layout.nodes.Nodes()) {
        const auto* group = std::get_if<EditorWorkspacePaneGroup>(&node.content);
        if (group != nullptr && std::ranges::find(group->tabs, pane) != group->tabs.end()) {
            return node.id;
        }
    }
    return {};
}

[[nodiscard]] auto FindSplitContaining(const EditorWorkspaceLayout& layout,
                                       EditorWorkspaceNodeId first, EditorWorkspaceNodeId second)
    -> const EditorWorkspaceBinarySplit* {
    for (const auto& node : layout.nodes.Nodes()) {
        const auto* split = std::get_if<EditorWorkspaceBinarySplit>(&node.content);
        if (split != nullptr && split->first == first && split->second == second) {
            return split;
        }
    }
    return nullptr;
}

TEST(EditorWorkspaceSession, ActivatesPaneTabThroughAtomicCommand) {
    auto registry = FreezeRegistry();
    auto fixture = MakeMultiTabAcceptedState();
    auto session =
        std::move(EditorWorkspaceSession::Create(std::move(fixture.accepted), registry)).Unwrap();

    auto activated = session.ActivatePaneTab(
        {.paneGroup = fixture.sourceGroup, .pane = PaneKey("scene.inspector"), .baseRevision = 0U});

    ASSERT_TRUE(activated.IsOk()) << activated.GetError().Message();
    const auto& group = std::get<EditorWorkspacePaneGroup>(
        session.AcceptedState().layout.nodes.Nodes()[fixture.sourceGroup.Value() - 1U].content);
    EXPECT_EQ(group.activePane, PaneKey("scene.inspector"));
    EXPECT_EQ(session.Revision(), 1U);
    EXPECT_TRUE(session.PersistenceDirty());
}

TEST(EditorWorkspaceSession, ClickGestureActivatesOnlyAfterReleaseBelowDragThreshold) {
    auto registry = FreezeRegistry();
    auto fixture = MakeMultiTabAcceptedState();
    auto session =
        std::move(EditorWorkspaceSession::Create(std::move(fixture.accepted), registry)).Unwrap();

    ASSERT_TRUE(session
                    .PressPaneTab({.pane = PaneKey("scene.inspector"),
                                   .sourcePaneGroup = fixture.sourceGroup,
                                   .pointer = {.x = 10.0F, .y = 10.0F},
                                   .dragThreshold = 6.0F,
                                   .baseRevision = 0U})
                    .IsOk());
    ASSERT_TRUE(
        session.MovePaneTab({.pointer = {.x = 14.0F, .y = 10.0F}, .acceptedRevision = 0U}).IsOk());
    EXPECT_TRUE(session.Feedback().IsPaneTabPressed());
    EXPECT_EQ(session.Revision(), 0U);

    ASSERT_TRUE(session.ReleasePaneTab({.releasedOverSourceTab = true, .baseRevision = 0U}).IsOk());

    const auto& group = std::get<EditorWorkspacePaneGroup>(
        session.AcceptedState().layout.nodes.Nodes()[fixture.sourceGroup.Value() - 1U].content);
    EXPECT_EQ(group.activePane, PaneKey("scene.inspector"));
    EXPECT_EQ(session.Revision(), 1U);
    EXPECT_FALSE(session.Feedback().IsPaneTabGestureActive());
}

TEST(EditorWorkspaceSession, DragGesturePreparesReorderWithoutMutatingAcceptedState) {
    auto registry = FreezeRegistry();
    auto fixture = MakeMultiTabAcceptedState();
    auto session =
        std::move(EditorWorkspaceSession::Create(std::move(fixture.accepted), registry)).Unwrap();

    ASSERT_TRUE(session
                    .PressPaneTab({.pane = PaneKey("scene.inspector"),
                                   .sourcePaneGroup = fixture.sourceGroup,
                                   .pointer = {.x = 10.0F, .y = 10.0F},
                                   .dragThreshold = 6.0F,
                                   .baseRevision = 0U})
                    .IsOk());
    ASSERT_TRUE(session
                    .MovePaneTab({.pointer = {.x = 20.0F, .y = 10.0F},
                                  .destinationIndex = 0U,
                                  .acceptedRevision = 0U})
                    .IsOk());

    ASSERT_TRUE(session.Feedback().IsPaneTabDragging());
    const auto& before = std::get<EditorWorkspacePaneGroup>(
        session.AcceptedState().layout.nodes.Nodes()[fixture.sourceGroup.Value() - 1U].content);
    EXPECT_EQ(before.tabs[0], PaneKey("scene.hierarchy"));
    EXPECT_EQ(before.tabs[1], PaneKey("scene.inspector"));
    EXPECT_EQ(session.Revision(), 0U);

    ASSERT_TRUE(
        session.ReleasePaneTab({.releasedOverSourceTab = false, .baseRevision = 0U}).IsOk());

    const auto& after = std::get<EditorWorkspacePaneGroup>(
        session.AcceptedState().layout.nodes.Nodes()[fixture.sourceGroup.Value() - 1U].content);
    EXPECT_EQ(after.tabs[0], PaneKey("scene.inspector"));
    EXPECT_EQ(after.tabs[1], PaneKey("scene.hierarchy"));
    EXPECT_EQ(session.Revision(), 1U);
}

TEST(EditorWorkspaceSession, DragReleaseWithoutInsertionCancelsWithoutMutation) {
    auto registry = FreezeRegistry();
    auto fixture = MakeMultiTabAcceptedState();
    auto session =
        std::move(EditorWorkspaceSession::Create(std::move(fixture.accepted), registry)).Unwrap();

    ASSERT_TRUE(session
                    .PressPaneTab({.pane = PaneKey("scene.hierarchy"),
                                   .sourcePaneGroup = fixture.sourceGroup,
                                   .pointer = {.x = 10.0F, .y = 10.0F},
                                   .dragThreshold = 6.0F,
                                   .baseRevision = 0U})
                    .IsOk());
    ASSERT_TRUE(
        session.MovePaneTab({.pointer = {.x = 20.0F, .y = 10.0F}, .acceptedRevision = 0U}).IsOk());
    ASSERT_TRUE(
        session.ReleasePaneTab({.releasedOverSourceTab = false, .baseRevision = 0U}).IsOk());

    const auto& group = std::get<EditorWorkspacePaneGroup>(
        session.AcceptedState().layout.nodes.Nodes()[fixture.sourceGroup.Value() - 1U].content);
    EXPECT_EQ(group.tabs[0], PaneKey("scene.hierarchy"));
    EXPECT_EQ(group.tabs[1], PaneKey("scene.inspector"));
    EXPECT_EQ(session.Revision(), 0U);
    EXPECT_FALSE(session.PersistenceDirty());
}

TEST(EditorWorkspaceSession, SameStripReorderSupportsLastInsertionAndRejectsStaleMovement) {
    auto registry = FreezeRegistry();
    auto fixture = MakeMultiTabAcceptedState();
    auto session =
        std::move(EditorWorkspaceSession::Create(std::move(fixture.accepted), registry)).Unwrap();

    ASSERT_TRUE(session
                    .PressPaneTab({.pane = PaneKey("scene.hierarchy"),
                                   .sourcePaneGroup = fixture.sourceGroup,
                                   .pointer = {.x = 10.0F, .y = 10.0F},
                                   .dragThreshold = 6.0F,
                                   .baseRevision = 0U})
                    .IsOk());
    auto stale = session.MovePaneTab(
        {.pointer = {.x = 20.0F, .y = 10.0F}, .destinationIndex = 1U, .acceptedRevision = 1U});
    EXPECT_TRUE(stale.IsOk());
    EXPECT_FALSE(session.Feedback().IsPaneTabGestureActive());
    EXPECT_EQ(session.Revision(), 0U);

    ASSERT_TRUE(session
                    .PressPaneTab({.pane = PaneKey("scene.hierarchy"),
                                   .sourcePaneGroup = fixture.sourceGroup,
                                   .pointer = {.x = 10.0F, .y = 10.0F},
                                   .dragThreshold = 6.0F,
                                   .baseRevision = 0U})
                    .IsOk());
    ASSERT_TRUE(session
                    .MovePaneTab({.pointer = {.x = 20.0F, .y = 10.0F},
                                  .destinationIndex = 1U,
                                  .acceptedRevision = 0U})
                    .IsOk());
    ASSERT_TRUE(
        session.ReleasePaneTab({.releasedOverSourceTab = false, .baseRevision = 0U}).IsOk());

    const auto& group = std::get<EditorWorkspacePaneGroup>(
        session.AcceptedState().layout.nodes.Nodes()[fixture.sourceGroup.Value() - 1U].content);
    EXPECT_EQ(group.tabs[0], PaneKey("scene.inspector"));
    EXPECT_EQ(group.tabs[1], PaneKey("scene.hierarchy"));
    EXPECT_EQ(session.Revision(), 1U);
}

TEST(EditorWorkspaceSession, ResizesSplitWithinSolvedMinimums) {
    auto registry = FreezeRegistry();
    auto fixture = MakeAcceptedState();
    const auto splitNode = fixture.accepted.layout.primaryRoot;
    auto session =
        std::move(EditorWorkspaceSession::Create(std::move(fixture.accepted), registry)).Unwrap();
    const auto geometry = SolveGeometry(session, registry);

    auto resized = session.ResizeSplit({.splitNode = splitNode,
                                        .pointer = {.x = 40.0F, .y = 350.0F},
                                        .acceptedRevision = 0U,
                                        .geometryGeneration = 3U,
                                        .sizeTier = EditorWorkspaceSizeTier::UsableMinimum},
                                       geometry);

    ASSERT_TRUE(resized.IsOk()) << resized.GetError().Message();
    const auto& split = std::get<EditorWorkspaceBinarySplit>(
        session.AcceptedState().layout.nodes.Nodes()[splitNode.Value() - 1U].content);
    EXPECT_FLOAT_EQ(split.ratio, 320.0F / 996.0F);
    EXPECT_EQ(session.Revision(), 1U);
    EXPECT_TRUE(session.PersistenceDirty());
}

TEST(EditorWorkspaceSession, RejectsStaleSplitResizeAndPreservesAcceptedState) {
    auto registry = FreezeRegistry();
    auto fixture = MakeAcceptedState();
    const auto splitNode = fixture.accepted.layout.primaryRoot;
    auto session =
        std::move(EditorWorkspaceSession::Create(std::move(fixture.accepted), registry)).Unwrap();
    const auto geometry = SolveGeometry(session, registry);
    const auto ratioBefore =
        std::get<EditorWorkspaceBinarySplit>(
            session.AcceptedState().layout.nodes.Nodes()[splitNode.Value() - 1U].content)
            .ratio;

    auto resized = session.ResizeSplit({.splitNode = splitNode,
                                        .pointer = {.x = 500.0F, .y = 350.0F},
                                        .acceptedRevision = 1U,
                                        .geometryGeneration = 3U},
                                       geometry);

    EXPECT_TRUE(resized.IsErr());
    const auto ratioAfter =
        std::get<EditorWorkspaceBinarySplit>(
            session.AcceptedState().layout.nodes.Nodes()[splitNode.Value() - 1U].content)
            .ratio;
    EXPECT_FLOAT_EQ(ratioAfter, ratioBefore);
    EXPECT_EQ(session.Revision(), 0U);
    EXPECT_FALSE(session.PersistenceDirty());
}

TEST(EditorWorkspaceSession, ClosesDockedPaneIntoOrderedRecoveryAtomically) {
    auto registry = FreezeRegistry();
    auto fixture = MakeMultiTabAcceptedState();
    auto session =
        std::move(EditorWorkspaceSession::Create(std::move(fixture.accepted), registry)).Unwrap();
    const auto geometry = SolveGeometry(session, registry);

    auto closed = session.ClosePane(
        {.pane = PaneKey("scene.hierarchy"), .baseRevision = 0U, .geometryGeneration = 1U},
        geometry);

    ASSERT_TRUE(closed.IsOk()) << closed.GetError().Message();
    EXPECT_EQ(session.Revision(), 1U);
    EXPECT_TRUE(session.PersistenceDirty());
    EXPECT_FALSE(
        FindPaneGroup(session.AcceptedState().layout, PaneKey("scene.hierarchy")).IsValid());
    EXPECT_TRUE(
        FindPaneGroup(session.AcceptedState().layout, PaneKey("scene.inspector")).IsValid());
    ASSERT_EQ(session.AcceptedState().hidden.panes.size(), 1U);
    EXPECT_EQ(session.AcceptedState().hidden.panes.front().pane, PaneKey("scene.hierarchy"));
    const auto* recovery = std::get_if<EditorWorkspaceDockedPaneRecovery>(
        &session.AcceptedState().hidden.panes.front().recovery);
    ASSERT_NE(recovery, nullptr);
    ASSERT_EQ(recovery->candidates.size(), 2U);
    const auto* tab =
        std::get_if<EditorWorkspaceTabRecoveryCandidate>(&recovery->candidates.front());
    ASSERT_NE(tab, nullptr);
    EXPECT_EQ(tab->tabIndex, 0U);
    EXPECT_EQ(tab->paneGroup,
              FindPaneGroup(session.AcceptedState().layout, PaneKey("scene.inspector")));
    const auto* split =
        std::get_if<EditorWorkspaceSplitRecoveryCandidate>(&recovery->candidates.back());
    ASSERT_NE(split, nullptr);
    EXPECT_EQ(split->targetNode, session.AcceptedState().anchors.viewportLeaf);
    EXPECT_EQ(split->axis, EditorWorkspaceSplitAxis::LeftRight);
    EXPECT_EQ(split->placement, EditorWorkspaceSplitPlacement::After);
    EXPECT_FLOAT_EQ(split->firstChildRatio, 0.72F);
    EXPECT_TRUE(ValidateEditorWorkspaceAcceptedState(session.AcceptedState(), registry).IsOk());
}

TEST(EditorWorkspaceSession, ClosesLastFloatingPaneIntoStoredRecoveryGroup) {
    auto registry = FreezeRegistry();
    auto fixture = MakeStandaloneFloatingAcceptedState();
    auto session =
        std::move(EditorWorkspaceSession::Create(std::move(fixture.accepted), registry)).Unwrap();
    const auto geometry = SolveGeometry(session, registry);

    auto closed = session.ClosePane(
        {.pane = PaneKey("scene.hierarchy"), .baseRevision = 0U, .geometryGeneration = 1U},
        geometry);

    ASSERT_TRUE(closed.IsOk()) << closed.GetError().Message();
    EXPECT_TRUE(session.AcceptedState().layout.floatingRoots.empty());
    ASSERT_EQ(session.AcceptedState().hidden.panes.size(), 1U);
    const auto* paneRecovery = std::get_if<EditorWorkspaceFloatingPaneRecovery>(
        &session.AcceptedState().hidden.panes.front().recovery);
    ASSERT_NE(paneRecovery, nullptr);
    ASSERT_EQ(session.AcceptedState().hidden.floatingGroups.size(), 1U);
    const auto& recoveryGroup = session.AcceptedState().hidden.floatingGroups.front();
    EXPECT_EQ(paneRecovery->group, recoveryGroup.id);
    const auto* placement =
        std::get_if<EditorWorkspaceStoredFloatingRecoveryPlacement>(&recoveryGroup.placement);
    ASSERT_NE(placement, nullptr);
    EXPECT_EQ(
        placement->logicalRect,
        (EditorWorkspaceLogicalRect{.x = 1040.0F, .y = 80.0F, .width = 360.0F, .height = 480.0F}));
    ASSERT_EQ(recoveryGroup.blueprint.nodes.Nodes().size(), 1U);
    const auto* blueprintPane = std::get_if<EditorWorkspacePaneGroup>(
        &recoveryGroup.blueprint.nodes.Nodes().front().content);
    ASSERT_NE(blueprintPane, nullptr);
    ASSERT_EQ(blueprintPane->tabs.size(), 1U);
    EXPECT_EQ(blueprintPane->tabs.front(), PaneKey("scene.hierarchy"));
    EXPECT_TRUE(ValidateEditorWorkspaceAcceptedState(session.AcceptedState(), registry).IsOk());
}

TEST(EditorWorkspaceSession, ClosesLastBottomStripPaneAndClearsOptionalAnchor) {
    auto registry = FreezeRegistry();
    auto fixture = MakeBottomStripAcceptedState();
    auto session =
        std::move(EditorWorkspaceSession::Create(std::move(fixture.accepted), registry)).Unwrap();
    const auto geometry = SolveGeometry(session, registry);

    auto closed = session.ClosePane(
        {.pane = PaneKey("scene.console"), .baseRevision = 0U, .geometryGeneration = 1U}, geometry);

    ASSERT_TRUE(closed.IsOk()) << closed.GetError().Message();
    EXPECT_FALSE(session.AcceptedState().anchors.bottomStrip.has_value());
    EXPECT_EQ(session.AcceptedState().layout.primaryRoot,
              session.AcceptedState().anchors.viewportLeaf);
    ASSERT_EQ(session.AcceptedState().hidden.panes.size(), 1U);
    EXPECT_EQ(session.AcceptedState().hidden.panes.front().pane, PaneKey("scene.console"));
    EXPECT_TRUE(ValidateEditorWorkspaceAcceptedState(session.AcceptedState(), registry).IsOk());
}

TEST(EditorWorkspaceSession, KeepsDirtyUntilCurrentPersistenceSnapshotIsAcknowledged) {
    auto registry = FreezeRegistry();
    auto fixture = MakeMultiTabAcceptedState();
    auto session =
        std::move(EditorWorkspaceSession::Create(std::move(fixture.accepted), registry)).Unwrap();

    ASSERT_TRUE(session
                    .ActivatePaneTab({.paneGroup = fixture.sourceGroup,
                                      .pane = PaneKey("scene.inspector"),
                                      .baseRevision = 0U})
                    .IsOk());
    const auto firstSnapshot = session.CreatePersistenceSnapshot();
    EXPECT_EQ(firstSnapshot.revision, 1U);
    ASSERT_TRUE(session
                    .ActivatePaneTab({.paneGroup = fixture.sourceGroup,
                                      .pane = PaneKey("scene.hierarchy"),
                                      .baseRevision = 1U})
                    .IsOk());

    ASSERT_TRUE(session.AcknowledgePersistenceWrite(firstSnapshot.revision).IsOk());
    EXPECT_TRUE(session.PersistenceDirty());
    const auto currentSnapshot = session.CreatePersistenceSnapshot();
    EXPECT_EQ(currentSnapshot.revision, 2U);
    ASSERT_TRUE(session.AcknowledgePersistenceWrite(currentSnapshot.revision).IsOk());
    EXPECT_FALSE(session.PersistenceDirty());
}

TEST(EditorWorkspaceSession, ShowsDockedPaneAtFirstValidTabRecovery) {
    auto registry = FreezeRegistry();
    auto fixture = MakeAcceptedState();
    auto session =
        std::move(EditorWorkspaceSession::Create(std::move(fixture.accepted), registry)).Unwrap();
    const auto geometry = SolveGeometry(session, registry);

    auto shown = session.ShowPane(
        {.pane = PaneKey("scene.inspector"), .baseRevision = 0U, .geometryGeneration = 1U},
        geometry, ScenePaneKeys());

    ASSERT_TRUE(shown.IsOk()) << shown.GetError().Message();
    EXPECT_TRUE(session.AcceptedState().hidden.panes.empty());
    const auto paneGroup =
        FindPaneGroup(session.AcceptedState().layout, PaneKey("scene.inspector"));
    EXPECT_EQ(paneGroup, FindPaneGroup(session.AcceptedState().layout, PaneKey("scene.hierarchy")));
    const auto groupNode = std::ranges::find(session.AcceptedState().layout.nodes.Nodes(),
                                             paneGroup, &EditorWorkspaceNode::id);
    ASSERT_NE(groupNode, session.AcceptedState().layout.nodes.Nodes().end());
    const auto* group = std::get_if<EditorWorkspacePaneGroup>(&groupNode->content);
    ASSERT_NE(group, nullptr);
    ASSERT_EQ(group->tabs.size(), 2U);
    EXPECT_EQ(group->tabs[0], PaneKey("scene.hierarchy"));
    EXPECT_EQ(group->tabs[1], PaneKey("scene.inspector"));
    EXPECT_EQ(group->activePane, PaneKey("scene.inspector"));
}

TEST(EditorWorkspaceSession, ShowsLastBottomStripPaneAndRestoresItsAnchor) {
    auto registry = FreezeRegistry();
    auto fixture = MakeBottomStripAcceptedState();
    auto session =
        std::move(EditorWorkspaceSession::Create(std::move(fixture.accepted), registry)).Unwrap();
    auto geometry = SolveGeometry(session, registry);
    ASSERT_TRUE(
        session
            .ClosePane(
                {.pane = PaneKey("scene.console"), .baseRevision = 0U, .geometryGeneration = 1U},
                geometry)
            .IsOk());
    geometry = SolveGeometry(session, registry);

    auto shown = session.ShowPane(
        {.pane = PaneKey("scene.console"), .baseRevision = 1U, .geometryGeneration = 2U}, geometry,
        ScenePaneKeys());

    ASSERT_TRUE(shown.IsOk()) << shown.GetError().Message();
    ASSERT_TRUE(session.AcceptedState().anchors.bottomStrip.has_value());
    EXPECT_EQ(session.AcceptedState().anchors.bottomStrip->root,
              FindPaneGroup(session.AcceptedState().layout, PaneKey("scene.console")));
    EXPECT_TRUE(session.AcceptedState().hidden.panes.empty());
}

TEST(EditorWorkspaceSession, ShowsFloatingPaneByProjectingSharedRecoveryBlueprint) {
    auto registry = FreezeRegistry();
    auto fixture = MakeFloatingRecoveryAcceptedState();
    auto session =
        std::move(EditorWorkspaceSession::Create(std::move(fixture.accepted), registry)).Unwrap();
    const auto geometry = SolveGeometry(session, registry);

    auto shown = session.ShowPane(
        {.pane = PaneKey("scene.inspector"), .baseRevision = 0U, .geometryGeneration = 1U},
        geometry, ScenePaneKeys());

    ASSERT_TRUE(shown.IsOk()) << shown.GetError().Message();
    EXPECT_TRUE(session.AcceptedState().hidden.panes.empty());
    EXPECT_TRUE(session.AcceptedState().hidden.floatingGroups.empty());
    ASSERT_EQ(session.AcceptedState().layout.floatingRoots.size(), 1U);
    const auto hierarchyGroup =
        FindPaneGroup(session.AcceptedState().layout, PaneKey("scene.hierarchy"));
    const auto inspectorGroup =
        FindPaneGroup(session.AcceptedState().layout, PaneKey("scene.inspector"));
    EXPECT_EQ(hierarchyGroup, inspectorGroup);
}

TEST(EditorWorkspaceSession, ShowsBuiltInPanelAtDefaultRelationshipAfterRecoveryExpires) {
    auto registry = FreezeRegistry();
    auto fixture = MakeAcceptedState();
    auto* recovery = std::get_if<EditorWorkspaceDockedPaneRecovery>(
        &fixture.accepted.hidden.panes.front().recovery);
    ASSERT_NE(recovery, nullptr);
    recovery->candidates.clear();
    auto session =
        std::move(EditorWorkspaceSession::Create(std::move(fixture.accepted), registry)).Unwrap();
    const auto geometry = SolveGeometry(session, registry);

    auto shown = session.ShowPane(
        {.pane = PaneKey("scene.inspector"), .baseRevision = 0U, .geometryGeneration = 1U},
        geometry, ScenePaneKeys());

    ASSERT_TRUE(shown.IsOk()) << shown.GetError().Message();
    const auto hierarchyGroup =
        FindPaneGroup(session.AcceptedState().layout, PaneKey("scene.hierarchy"));
    const auto inspectorGroup =
        FindPaneGroup(session.AcceptedState().layout, PaneKey("scene.inspector"));
    EXPECT_NE(hierarchyGroup, inspectorGroup);
    const auto* split =
        FindSplitContaining(session.AcceptedState().layout, hierarchyGroup, inspectorGroup);
    ASSERT_NE(split, nullptr);
    EXPECT_EQ(split->axis, EditorWorkspaceSplitAxis::TopBottom);
}

TEST(EditorWorkspaceSession, ShowsPluginUtilityThroughCategoryFallback) {
    auto registry = FreezeRegistry();
    auto fixture = MakePluginHiddenAcceptedState();
    auto session =
        std::move(EditorWorkspaceSession::Create(std::move(fixture.accepted), registry)).Unwrap();
    const auto geometry = SolveGeometry(session, registry);

    auto shown = session.ShowPane(
        {.pane = PaneKey("plugin.metrics"), .baseRevision = 0U, .geometryGeneration = 1U}, geometry,
        ScenePaneKeys());

    ASSERT_TRUE(shown.IsOk()) << shown.GetError().Message();
    ASSERT_TRUE(session.AcceptedState().anchors.bottomStrip.has_value());
    EXPECT_EQ(session.AcceptedState().anchors.bottomStrip->root,
              FindPaneGroup(session.AcceptedState().layout, PaneKey("plugin.metrics")));
    EXPECT_TRUE(session.AcceptedState().hidden.panes.empty());
}

TEST(EditorWorkspaceSession, ResetsWorkspaceToDeterministicSceneLayoutAtomically) {
    auto registry = FreezeRegistry();
    auto fixture = MakePluginHiddenAcceptedState();
    auto session =
        std::move(EditorWorkspaceSession::Create(std::move(fixture.accepted), registry)).Unwrap();
    const auto geometry = SolveGeometry(session, registry);

    auto reset = session.ResetWorkspace({.baseRevision = 0U, .geometryGeneration = 1U}, geometry,
                                        ScenePaneKeys(), DefaultLayoutMetrics());

    ASSERT_TRUE(reset.IsOk()) << reset.GetError().Message();
    EXPECT_EQ(session.Revision(), 1U);
    EXPECT_TRUE(session.PersistenceDirty());
    EXPECT_TRUE(session.AcceptedState().layout.floatingRoots.empty());
    EXPECT_TRUE(session.AcceptedState().anchors.bottomStrip.has_value());
    for (const auto& pane : {"scene.hierarchy", "scene.inspector", "scene.asset_browser",
                             "scene.console", "scene.output_log"}) {
        EXPECT_TRUE(FindPaneGroup(session.AcceptedState().layout, PaneKey(pane)).IsValid());
    }
    EXPECT_FALSE(
        FindPaneGroup(session.AcceptedState().layout, PaneKey("plugin.metrics")).IsValid());
    ASSERT_EQ(session.AcceptedState().hidden.panes.size(), 1U);
    EXPECT_EQ(session.AcceptedState().hidden.panes.front().pane, PaneKey("plugin.metrics"));
    EXPECT_TRUE(std::holds_alternative<EditorWorkspaceDockedPaneRecovery>(
        session.AcceptedState().hidden.panes.front().recovery));
    EXPECT_TRUE(session.AcceptedState().hidden.floatingGroups.empty());
    EXPECT_TRUE(session.AcceptedState().toolStation.visible);
    EXPECT_TRUE(std::holds_alternative<EditorWorkspaceDockedToolStationPlacement>(
        session.AcceptedState().toolStation.placement));
}

TEST(EditorWorkspaceSession, RejectsStaleWorkspaceResetWithoutChangingAcceptedState) {
    auto registry = FreezeRegistry();
    auto fixture = MakeAcceptedState();
    auto session =
        std::move(EditorWorkspaceSession::Create(std::move(fixture.accepted), registry)).Unwrap();
    const auto geometry = SolveGeometry(session, registry);
    const auto rootBefore = session.AcceptedState().layout.primaryRoot;

    auto reset = session.ResetWorkspace({.baseRevision = 1U, .geometryGeneration = 1U}, geometry,
                                        ScenePaneKeys(), DefaultLayoutMetrics());

    EXPECT_TRUE(reset.IsErr());
    EXPECT_EQ(session.AcceptedState().layout.primaryRoot, rootBefore);
    EXPECT_EQ(session.Revision(), 0U);
    EXPECT_FALSE(session.PersistenceDirty());
}

TEST(EditorWorkspaceSession, PreservesAcceptedStateWhenResetDefaultsCannotFit) {
    auto registry = FreezeRegistry();
    auto fixture = MakeAcceptedState();
    auto session =
        std::move(EditorWorkspaceSession::Create(std::move(fixture.accepted), registry)).Unwrap();
    const auto geometry = SolveGeometry(session, registry);
    const auto rootBefore = session.AcceptedState().layout.primaryRoot;
    auto metrics = DefaultLayoutMetrics();
    metrics.toolStationUsableMinimum.width = 900.0F;

    auto reset = session.ResetWorkspace({.baseRevision = 0U, .geometryGeneration = 1U}, geometry,
                                        ScenePaneKeys(), metrics);

    EXPECT_TRUE(reset.IsErr());
    EXPECT_EQ(session.AcceptedState().layout.primaryRoot, rootBefore);
    EXPECT_EQ(session.Revision(), 0U);
    EXPECT_FALSE(session.PersistenceDirty());
}

TEST(EditorWorkspaceSession, ExpandsAndCollapsesContextDeckWithoutChangingAcceptedTree) {
    auto registry = FreezeRegistry();
    auto fixture = MakeAcceptedState();
    fixture.accepted.toolStation.visible = true;
    auto session =
        std::move(EditorWorkspaceSession::Create(std::move(fixture.accepted), registry)).Unwrap();
    const auto geometry = SolveGeometry(session, registry);
    const auto rootBefore = session.AcceptedState().layout.primaryRoot;
    EXPECT_FALSE(session.AcceptedState().toolStation.contextDeckExpanded);

    auto expanded =
        session.SetContextDeckExpanded({.expanded = true,
                                        .baseRevision = 0U,
                                        .geometryGeneration = 1U,
                                        .sizeTier = EditorWorkspaceSizeTier::UsableMinimum},
                                       geometry);
    ASSERT_TRUE(expanded.IsOk()) << expanded.GetError().Message();
    EXPECT_TRUE(session.AcceptedState().toolStation.contextDeckExpanded);
    EXPECT_EQ(session.AcceptedState().layout.primaryRoot, rootBefore);
    EXPECT_EQ(session.Revision(), 1U);
    EXPECT_TRUE(session.PersistenceDirty());

    const auto expandedGeometry = SolveGeometry(session, registry);
    ASSERT_TRUE(expandedGeometry.scopes.toolStation.has_value());
    EXPECT_NEAR(expandedGeometry.scopes.toolStation->width, 320.0F, 0.001F);

    auto unchanged = session.SetContextDeckExpanded(
        {.expanded = true, .baseRevision = 1U, .geometryGeneration = 2U}, expandedGeometry);
    ASSERT_TRUE(unchanged.IsOk()) << unchanged.GetError().Message();
    EXPECT_EQ(session.Revision(), 1U);

    auto collapsed = session.SetContextDeckExpanded(
        {.expanded = false, .baseRevision = 1U, .geometryGeneration = 2U}, expandedGeometry);
    ASSERT_TRUE(collapsed.IsOk()) << collapsed.GetError().Message();
    EXPECT_FALSE(session.AcceptedState().toolStation.contextDeckExpanded);
    EXPECT_EQ(session.Revision(), 2U);
}

TEST(EditorWorkspaceSession, RejectsStaleContextDeckExpandAndPreservesAcceptedState) {
    auto registry = FreezeRegistry();
    auto fixture = MakeAcceptedState();
    auto session =
        std::move(EditorWorkspaceSession::Create(std::move(fixture.accepted), registry)).Unwrap();
    const auto geometry = SolveGeometry(session, registry);

    auto expanded = session.SetContextDeckExpanded(
        {.expanded = true, .baseRevision = 1U, .geometryGeneration = 1U}, geometry);

    EXPECT_TRUE(expanded.IsErr());
    EXPECT_FALSE(session.AcceptedState().toolStation.contextDeckExpanded);
    EXPECT_EQ(session.Revision(), 0U);
    EXPECT_FALSE(session.PersistenceDirty());
}

[[nodiscard]] auto MakeThreeUtilityAcceptedState() -> SessionFixtureState {
    EditorWorkspaceNodeArena nodes;
    const auto viewport = AddNode(nodes, EditorWorkspaceViewportLeaf{});
    const auto asset = PaneKey("scene.asset_browser");
    const auto console = PaneKey("scene.console");
    const auto output = PaneKey("scene.output_log");
    const auto utilityGroup = AddNode(
        nodes, EditorWorkspacePaneGroup{.tabs = {asset, console, output}, .activePane = asset});
    const auto root = AddNode(nodes, EditorWorkspaceBinarySplit{
                                         .axis = EditorWorkspaceSplitAxis::TopBottom,
                                         .first = viewport,
                                         .second = utilityGroup,
                                         .ratio = 0.45F,
                                     });
    return {
        .accepted =
            {
                .layout = {.primaryRoot = root, .nodes = std::move(nodes)},
                .anchors = {.viewportLeaf = viewport,
                            .mainWorkAreaRoot = viewport,
                            .bottomStrip = SceneWorkspaceBottomStrip{.root = utilityGroup}},
                .toolStation =
                    {
                        .placement = EditorWorkspaceDockedToolStationPlacement{},
                        .visible = false,
                    },
            },
        .viewport = viewport,
        .sourceGroup = utilityGroup,
    };
}

[[nodiscard]] auto MakeBottomStripSpanAcceptedState() -> SessionFixtureState {
    EditorWorkspaceNodeArena nodes;
    const auto viewport = AddNode(nodes, EditorWorkspaceViewportLeaf{});
    const auto asset = PaneKey("scene.asset_browser");
    const auto console = PaneKey("scene.console");
    const auto assetGroup =
        AddNode(nodes, EditorWorkspacePaneGroup{.tabs = {asset}, .activePane = asset});
    const auto consoleGroup =
        AddNode(nodes, EditorWorkspacePaneGroup{.tabs = {console}, .activePane = console});
    const auto bottomStrip = AddNode(nodes, EditorWorkspaceBinarySplit{
                                                .axis = EditorWorkspaceSplitAxis::LeftRight,
                                                .first = assetGroup,
                                                .second = consoleGroup,
                                                .ratio = 0.4F,
                                            });
    const auto mainColumn = AddNode(nodes, EditorWorkspaceBinarySplit{
                                               .axis = EditorWorkspaceSplitAxis::TopBottom,
                                               .first = viewport,
                                               .second = bottomStrip,
                                               .ratio = 0.65F,
                                           });
    const auto inspector = PaneKey("scene.inspector");
    const auto inspectorGroup =
        AddNode(nodes, EditorWorkspacePaneGroup{.tabs = {inspector}, .activePane = inspector});
    const auto root = AddNode(nodes, EditorWorkspaceBinarySplit{
                                         .axis = EditorWorkspaceSplitAxis::LeftRight,
                                         .first = mainColumn,
                                         .second = inspectorGroup,
                                         .ratio = 0.8F,
                                     });
    return {
        .accepted =
            {
                .layout = {.primaryRoot = root, .nodes = std::move(nodes)},
                .anchors = {.viewportLeaf = viewport,
                            .mainWorkAreaRoot = viewport,
                            .bottomStrip = SceneWorkspaceBottomStrip{.root = bottomStrip}},
                .toolStation = {.placement = EditorWorkspaceDockedToolStationPlacement{},
                                .visible = false},
            },
        .viewport = viewport,
        .sourceGroup = bottomStrip,
        .targetGroup = inspectorGroup,
    };
}

[[nodiscard]] auto DockTargetHitPoint(const EditorWorkspaceGeometry& geometry,
                                      EditorWorkspaceNodeId paneGroup, SceneDockPlacement placement)
    -> EditorWorkspaceLogicalPoint {
    const SceneDockTarget target{
        SceneDockPaneLeafTarget{.paneGroup = paneGroup, .placement = placement}};
    const std::array targets{target};
    auto resolved = ResolveWorkspaceDockTargets(geometry, targets);
    EXPECT_TRUE(resolved.IsOk()) << resolved.GetError().Message();
    EXPECT_EQ(resolved.Unwrap().size(), 1U);
    const auto& hit = resolved.Unwrap().front().hitRect;
    return {.x = hit.x + hit.width * 0.5F, .y = hit.y + hit.height * 0.5F};
}

[[nodiscard]] auto CountPaneGroups(const EditorWorkspaceLayout& layout) -> std::size_t {
    std::size_t count = 0;
    for (const auto& node : layout.nodes.Nodes()) {
        const auto* group = std::get_if<EditorWorkspacePaneGroup>(&node.content);
        if (group != nullptr && !group->tabs.empty()) {
            ++count;
        }
    }
    return count;
}

TEST(EditorWorkspaceSession, DragToLeafTargetSplitsTheSourceGroupEqually) {
    auto registry = FreezeRegistry();
    auto fixture = MakeThreeUtilityAcceptedState();
    const auto sourceGroup = fixture.sourceGroup;
    auto session =
        std::move(EditorWorkspaceSession::Create(std::move(fixture.accepted), registry)).Unwrap();
    auto geometry = SolveGeometry(session, registry);
    const auto hit = DockTargetHitPoint(geometry, sourceGroup, SceneDockPlacement::Right);

    ASSERT_TRUE(session
                    .PressPaneTab({.pane = PaneKey("scene.console"),
                                   .sourcePaneGroup = sourceGroup,
                                   .pointer = {.x = hit.x - 8.0F, .y = hit.y},
                                   .dragThreshold = 6.0F,
                                   .baseRevision = 0U})
                    .IsOk());
    ASSERT_TRUE(session.MovePaneTab({.pointer = hit, .acceptedRevision = 0U}, &geometry).IsOk());
    ASSERT_TRUE(session.Feedback().IsPaneTabDragging());
    ASSERT_TRUE(session.Feedback().PaneTabGesture()->preview.has_value());
    EXPECT_EQ(session.Revision(), 0U);

    ASSERT_TRUE(
        session.ReleasePaneTab({.releasedOverSourceTab = false, .baseRevision = 0U}).IsOk());

    EXPECT_EQ(session.Revision(), 1U);
    EXPECT_EQ(CountPaneGroups(session.AcceptedState().layout), 2U);
    EXPECT_TRUE(FindPaneGroup(session.AcceptedState().layout, PaneKey("scene.console")).IsValid());
    EXPECT_EQ(FindPaneGroup(session.AcceptedState().layout, PaneKey("scene.asset_browser")),
              FindPaneGroup(session.AcceptedState().layout, PaneKey("scene.output_log")));
}

TEST(EditorWorkspaceSession, DirectionalPaneSplitCommitsAtTheCurrentEmergencyMinimum) {
    auto registry = FreezeRegistry();
    auto fixture = MakeThreeUtilityAcceptedState();
    const auto sourceGroup = fixture.sourceGroup;
    auto session =
        std::move(EditorWorkspaceSession::Create(std::move(fixture.accepted), registry)).Unwrap();
    auto geometry = SolveGeometry(session, registry, duct::ui_runtime::UiUserScale::Percent100,
                                  EditorWorkspaceSizeTier::EmergencyMinimum,
                                  {.width = 1000.0F, .height = 340.0F});
    const auto hit = DockTargetHitPoint(geometry, sourceGroup, SceneDockPlacement::Right);

    ASSERT_TRUE(session
                    .PressPaneTab({.pane = PaneKey("scene.console"),
                                   .sourcePaneGroup = sourceGroup,
                                   .pointer = {.x = hit.x - 8.0F, .y = hit.y},
                                   .dragThreshold = 6.0F,
                                   .baseRevision = 0U})
                    .IsOk());
    ASSERT_TRUE(session.MovePaneTab({.pointer = hit, .acceptedRevision = 0U}, &geometry).IsOk());
    const auto* feedback = session.Feedback().PaneTabGesture();
    ASSERT_NE(feedback, nullptr);
    ASSERT_TRUE(feedback->highlightedTarget.has_value());
    ASSERT_TRUE(feedback->preview.has_value());

    ASSERT_TRUE(
        session.ReleasePaneTab({.releasedOverSourceTab = false, .baseRevision = 0U}).IsOk());

    EXPECT_EQ(session.Revision(), 1U);
    EXPECT_EQ(CountPaneGroups(session.AcceptedState().layout), 2U);
}

TEST(EditorWorkspaceSession, DirectionalPaneSplitPreservesTheViewportContractAtScaledLayout) {
    auto registry = FreezeRegistry();
    auto fixture = MakeThreeUtilityAcceptedState();
    const auto sourceGroup = fixture.sourceGroup;
    auto session =
        std::move(EditorWorkspaceSession::Create(std::move(fixture.accepted), registry)).Unwrap();
    auto geometry =
        SolveGeometry(session, registry, duct::ui_runtime::UiUserScale::Percent150,
                      EditorWorkspaceSizeTier::UsableMinimum, {.width = 1000.0F, .height = 740.0F});
    const auto hit = DockTargetHitPoint(geometry, sourceGroup, SceneDockPlacement::Right);

    ASSERT_TRUE(session
                    .PressPaneTab({.pane = PaneKey("scene.console"),
                                   .sourcePaneGroup = sourceGroup,
                                   .pointer = {.x = hit.x - 12.0F, .y = hit.y},
                                   .dragThreshold = 9.0F,
                                   .baseRevision = 0U})
                    .IsOk());
    ASSERT_TRUE(session.MovePaneTab({.pointer = hit, .acceptedRevision = 0U}, &geometry).IsOk());
    const auto* feedback = session.Feedback().PaneTabGesture();
    ASSERT_NE(feedback, nullptr);
    ASSERT_TRUE(feedback->highlightedTarget.has_value());
    ASSERT_TRUE(feedback->preview.has_value());
    const auto previewRect = feedback->preview->incomingRect;

    ASSERT_TRUE(
        session.ReleasePaneTab({.releasedOverSourceTab = false, .baseRevision = 0U}).IsOk());

    EXPECT_EQ(session.Revision(), 1U);
    const auto committedGeometry =
        SolveGeometry(session, registry, duct::ui_runtime::UiUserScale::Percent150,
                      EditorWorkspaceSizeTier::UsableMinimum, {.width = 1000.0F, .height = 740.0F});
    const auto incomingGroup =
        FindPaneGroup(session.AcceptedState().layout, PaneKey("scene.console"));
    const auto committed = std::ranges::find(committedGeometry.tree.nodes, incomingGroup,
                                             &EditorWorkspaceNodeGeometry::nodeId);
    ASSERT_NE(committed, committedGeometry.tree.nodes.end());
    EXPECT_EQ(committed->rect, previewRect);
}

TEST(EditorWorkspaceSession, BottomStripSpanPreviewMatchesTheCommittedWorkspaceWidth) {
    auto registry = FreezeRegistry();
    auto fixture = MakeBottomStripSpanAcceptedState();
    auto session =
        std::move(EditorWorkspaceSession::Create(std::move(fixture.accepted), registry)).Unwrap();
    const auto geometry = SolveGeometry(session, registry);
    ASSERT_TRUE(geometry.scopes.bottomStripSpanGrip.has_value());
    const auto grip = *geometry.scopes.bottomStripSpanGrip;
    const EditorWorkspaceLogicalPoint press{.x = grip.x + grip.width * 0.5F,
                                            .y = grip.y + grip.height * 0.5F};
    ASSERT_TRUE(
        session
            .PressBottomStripSpanGrip({.pointer = press, .dragThreshold = 6.0F, .baseRevision = 0U})
            .IsOk());
    ASSERT_TRUE(session
                    .MoveBottomStripSpanGrip({.pointer = {.x = press.x - 10.0F, .y = press.y},
                                              .acceptedRevision = 0U,
                                              .frameDeltaSeconds = 1.0F / 60.0F},
                                             geometry)
                    .IsOk());
    const auto* feedback = session.Feedback().BottomStripSpanGesture();
    ASSERT_NE(feedback, nullptr);
    ASSERT_EQ(feedback->targets.size(), 4U);
    const EditorBottomStripSpan fullWidth{
        .left = EditorBottomStripLeftBoundary::Workspace,
        .right = EditorBottomStripRightBoundary::Workspace,
    };
    const auto fullTarget =
        std::ranges::find(feedback->targets, fullWidth, &EditorBottomStripSpanTargetGeometry::span);
    ASSERT_NE(fullTarget, feedback->targets.end());
    const EditorWorkspaceLogicalPoint targetCenter{
        .x = fullTarget->hitRect.x + fullTarget->hitRect.width * 0.5F,
        .y = fullTarget->hitRect.y + fullTarget->hitRect.height * 0.5F,
    };
    ASSERT_TRUE(session
                    .MoveBottomStripSpanGrip({.pointer = targetCenter,
                                              .acceptedRevision = 0U,
                                              .frameDeltaSeconds = 1.0F / 60.0F},
                                             geometry)
                    .IsOk());
    feedback = session.Feedback().BottomStripSpanGesture();
    ASSERT_NE(feedback, nullptr);
    ASSERT_EQ(feedback->highlightedSpan, fullWidth);
    ASSERT_TRUE(feedback->preview.has_value());
    EXPECT_EQ(feedback->preview->affectedRect, feedback->preview->incomingRect);
    const auto previewRect = feedback->preview->incomingRect;

    ASSERT_TRUE(session.ReleaseBottomStripSpanGrip({.baseRevision = 0U}).IsOk());

    EXPECT_EQ(session.Revision(), 1U);
    ASSERT_TRUE(session.AcceptedState().anchors.bottomStrip.has_value());
    EXPECT_EQ(session.AcceptedState().anchors.bottomStrip->span, fullWidth);
    const auto committed = SolveGeometry(session, registry);
    ASSERT_TRUE(committed.scopes.bottomStrip.has_value());
    EXPECT_EQ(*committed.scopes.bottomStrip, previewRect);
    EXPECT_EQ(committed.scopes.bottomStrip->width, committed.scopes.workspace.width);
}

TEST(EditorWorkspaceSession, BottomStripSpanGestureContinuesAcrossProductFrames) {
    auto registry = FreezeRegistry();
    auto fixture = MakeBottomStripSpanAcceptedState();
    auto session =
        std::move(EditorWorkspaceSession::Create(std::move(fixture.accepted), registry)).Unwrap();
    const auto geometry = SolveGeometry(session, registry);
    ASSERT_TRUE(geometry.scopes.bottomStripSpanGrip.has_value());
    const auto grip = *geometry.scopes.bottomStripSpanGrip;
    const EditorWorkspaceLogicalPoint press{.x = grip.x + grip.width * 0.5F,
                                            .y = grip.y + grip.height * 0.5F};
    ASSERT_TRUE(
        session
            .PressBottomStripSpanGrip(
                {.pointer = press, .dragThreshold = 6.0F, .baseRevision = session.Revision()})
            .IsOk());

    ASSERT_TRUE(session
                    .MoveBottomStripSpanGrip({.pointer = {.x = press.x - 10.0F, .y = press.y},
                                              .acceptedRevision = session.Revision(),
                                              .frameDeltaSeconds = 1.0F / 60.0F},
                                             geometry)
                    .IsOk());

    const auto* feedback = session.Feedback().BottomStripSpanGesture();
    ASSERT_NE(feedback, nullptr);
    EXPECT_EQ(feedback->state, EditorWorkspaceGestureState::Dragging);
    EXPECT_EQ(feedback->targets.size(), 4U);
}

TEST(EditorWorkspaceSession, BottomStripSpanGesturePublishesTargetsAfterStationaryHold) {
    auto registry = FreezeRegistry();
    auto fixture = MakeBottomStripSpanAcceptedState();
    auto session =
        std::move(EditorWorkspaceSession::Create(std::move(fixture.accepted), registry)).Unwrap();
    const auto geometry = SolveGeometry(session, registry);
    ASSERT_TRUE(geometry.scopes.bottomStripSpanGrip.has_value());
    const auto grip = *geometry.scopes.bottomStripSpanGrip;
    const EditorWorkspaceLogicalPoint pointer{.x = grip.x + grip.width * 0.5F,
                                              .y = grip.y + grip.height * 0.5F};
    ASSERT_TRUE(
        session
            .PressBottomStripSpanGrip(
                {.pointer = pointer, .dragThreshold = 6.0F, .baseRevision = session.Revision()})
            .IsOk());
    ASSERT_TRUE(session
                    .MoveBottomStripSpanGrip({.pointer = pointer,
                                              .acceptedRevision = session.Revision(),
                                              .frameDeltaSeconds = 0.20F},
                                             geometry)
                    .IsOk());
    const auto* feedback = session.Feedback().BottomStripSpanGesture();
    ASSERT_NE(feedback, nullptr);
    EXPECT_EQ(feedback->state, EditorWorkspaceGestureState::Pressed);
    EXPECT_TRUE(feedback->targets.empty());

    ASSERT_TRUE(session
                    .MoveBottomStripSpanGrip({.pointer = pointer,
                                              .acceptedRevision = session.Revision(),
                                              .frameDeltaSeconds = 0.06F},
                                             geometry)
                    .IsOk());

    feedback = session.Feedback().BottomStripSpanGesture();
    ASSERT_NE(feedback, nullptr);
    EXPECT_EQ(feedback->state, EditorWorkspaceGestureState::Dragging);
    EXPECT_EQ(feedback->targets.size(), 4U);
}

TEST(EditorWorkspaceSession, BottomStripSpanGesturePublishesAllTargetsAtPercent125) {
    auto registry = FreezeRegistry();
    auto fixture = MakeBottomStripSpanAcceptedState();
    auto session =
        std::move(EditorWorkspaceSession::Create(std::move(fixture.accepted), registry)).Unwrap();
    const auto geometry =
        SolveGeometry(session, registry, duct::ui_runtime::UiUserScale::Percent125);
    ASSERT_TRUE(geometry.scopes.bottomStripSpanGrip.has_value());
    const auto grip = *geometry.scopes.bottomStripSpanGrip;
    const EditorWorkspaceLogicalPoint press{.x = grip.x + grip.width * 0.5F,
                                            .y = grip.y + grip.height * 0.5F};
    ASSERT_TRUE(
        session
            .PressBottomStripSpanGrip(
                {.pointer = press, .dragThreshold = 7.5F, .baseRevision = session.Revision()})
            .IsOk());
    ASSERT_TRUE(session
                    .MoveBottomStripSpanGrip({.pointer = {.x = press.x - 10.0F, .y = press.y},
                                              .acceptedRevision = session.Revision(),
                                              .frameDeltaSeconds = 1.0F / 60.0F},
                                             geometry)
                    .IsOk());

    const auto* feedback = session.Feedback().BottomStripSpanGesture();
    ASSERT_NE(feedback, nullptr);
    EXPECT_EQ(feedback->targets.size(), 4U);
}

TEST(EditorWorkspaceSession, BottomStripSpanGestureHonorsEmergencyMinimumAtPercent150) {
    auto registry = FreezeRegistry();
    auto fixture = MakeBottomStripSpanAcceptedState();
    auto session =
        std::move(EditorWorkspaceSession::Create(std::move(fixture.accepted), registry)).Unwrap();
    const auto geometry =
        SolveGeometry(session, registry, duct::ui_runtime::UiUserScale::Percent150,
                      EditorWorkspaceSizeTier::EmergencyMinimum);
    ASSERT_TRUE(geometry.scopes.bottomStripSpanGrip.has_value());
    const auto grip = *geometry.scopes.bottomStripSpanGrip;
    const EditorWorkspaceLogicalPoint press{.x = grip.x + grip.width * 0.5F,
                                            .y = grip.y + grip.height * 0.5F};
    ASSERT_TRUE(
        session
            .PressBottomStripSpanGrip(
                {.pointer = press, .dragThreshold = 9.0F, .baseRevision = session.Revision()})
            .IsOk());
    ASSERT_TRUE(session
                    .MoveBottomStripSpanGrip({.pointer = {.x = press.x - 10.0F, .y = press.y},
                                              .acceptedRevision = session.Revision(),
                                              .frameDeltaSeconds = 1.0F / 60.0F},
                                             geometry)
                    .IsOk());

    const auto* feedback = session.Feedback().BottomStripSpanGesture();
    ASSERT_NE(feedback, nullptr);
    EXPECT_EQ(feedback->targets.size(), 4U);
}

TEST(EditorWorkspaceSession, SecondAlignedInsertEqualizesThreeRegions) {
    auto registry = FreezeRegistry();
    auto fixture = MakeThreeUtilityAcceptedState();
    const auto sourceGroup = fixture.sourceGroup;
    auto session =
        std::move(EditorWorkspaceSession::Create(std::move(fixture.accepted), registry)).Unwrap();
    auto geometry = SolveGeometry(session, registry);
    auto firstHit = DockTargetHitPoint(geometry, sourceGroup, SceneDockPlacement::Right);
    ASSERT_TRUE(session
                    .PressPaneTab({.pane = PaneKey("scene.console"),
                                   .sourcePaneGroup = sourceGroup,
                                   .pointer = {.x = firstHit.x - 8.0F, .y = firstHit.y},
                                   .dragThreshold = 6.0F,
                                   .baseRevision = 0U})
                    .IsOk());
    ASSERT_TRUE(
        session.MovePaneTab({.pointer = firstHit, .acceptedRevision = 0U}, &geometry).IsOk());
    ASSERT_TRUE(
        session.ReleasePaneTab({.releasedOverSourceTab = false, .baseRevision = 0U}).IsOk());

    geometry = SolveGeometry(session, registry);
    const auto remainingGroup =
        FindPaneGroup(session.AcceptedState().layout, PaneKey("scene.asset_browser"));
    const auto consoleGroup =
        FindPaneGroup(session.AcceptedState().layout, PaneKey("scene.console"));
    ASSERT_TRUE(remainingGroup.IsValid());
    ASSERT_TRUE(consoleGroup.IsValid());
    auto middleHit = DockTargetHitPoint(geometry, remainingGroup, SceneDockPlacement::Right);
    ASSERT_TRUE(session
                    .PressPaneTab({.pane = PaneKey("scene.output_log"),
                                   .sourcePaneGroup = remainingGroup,
                                   .pointer = {.x = middleHit.x - 8.0F, .y = middleHit.y},
                                   .dragThreshold = 6.0F,
                                   .baseRevision = 1U})
                    .IsOk());
    ASSERT_TRUE(
        session.MovePaneTab({.pointer = middleHit, .acceptedRevision = 1U}, &geometry).IsOk());
    ASSERT_TRUE(session.Feedback().PaneTabGesture()->preview.has_value());
    EXPECT_EQ(session.Feedback().PaneTabGesture()->preview->neighborRects.size(), 2U);
    ASSERT_TRUE(
        session.ReleasePaneTab({.releasedOverSourceTab = false, .baseRevision = 1U}).IsOk());

    EXPECT_EQ(session.Revision(), 2U);
    EXPECT_EQ(CountPaneGroups(session.AcceptedState().layout), 3U);
    const auto committed = SolveGeometry(session, registry);
    float widths[3]{};
    std::size_t widthCount = 0;
    for (const auto& key :
         {PaneKey("scene.asset_browser"), PaneKey("scene.output_log"), PaneKey("scene.console")}) {
        const auto group = FindPaneGroup(session.AcceptedState().layout, key);
        const auto found =
            std::ranges::find(committed.tree.nodes, group, &EditorWorkspaceNodeGeometry::nodeId);
        ASSERT_NE(found, committed.tree.nodes.end());
        widths[widthCount++] = found->rect.width;
    }
    EXPECT_NEAR(widths[0], widths[1], 1.0F);
    EXPECT_NEAR(widths[1], widths[2], 1.0F);
}

TEST(EditorWorkspaceSession, BottomPlacementSplitsBottomStripTheSameAsTop) {
    auto registry = FreezeRegistry();
    auto fixture = MakeThreeUtilityAcceptedState();
    const auto sourceGroup = fixture.sourceGroup;
    auto session =
        std::move(EditorWorkspaceSession::Create(std::move(fixture.accepted), registry)).Unwrap();
    auto geometry = SolveGeometry(session, registry);
    auto bottomHit = DockTargetHitPoint(geometry, sourceGroup, SceneDockPlacement::Bottom);
    ASSERT_TRUE(session
                    .PressPaneTab({.pane = PaneKey("scene.console"),
                                   .sourcePaneGroup = sourceGroup,
                                   .pointer = {.x = bottomHit.x, .y = bottomHit.y + 8.0F},
                                   .dragThreshold = 6.0F,
                                   .baseRevision = 0U})
                    .IsOk());
    ASSERT_TRUE(
        session.MovePaneTab({.pointer = bottomHit, .acceptedRevision = 0U}, &geometry).IsOk());
    ASSERT_TRUE(session.Feedback().PaneTabGesture()->preview.has_value());
    ASSERT_TRUE(
        session.ReleasePaneTab({.releasedOverSourceTab = false, .baseRevision = 0U}).IsOk());

    EXPECT_EQ(session.Revision(), 1U);
    EXPECT_EQ(CountPaneGroups(session.AcceptedState().layout), 2U);
    ASSERT_TRUE(session.AcceptedState().anchors.bottomStrip.has_value());
    EXPECT_TRUE(ValidateEditorWorkspaceAcceptedState(session.AcceptedState(), registry).IsOk());
}

TEST(EditorWorkspaceSession, PerpendicularHitSplitsOnlyTheLeaf) {
    auto registry = FreezeRegistry();
    auto fixture = MakeThreeUtilityAcceptedState();
    const auto sourceGroup = fixture.sourceGroup;
    auto session =
        std::move(EditorWorkspaceSession::Create(std::move(fixture.accepted), registry)).Unwrap();
    auto geometry = SolveGeometry(session, registry);
    auto rightHit = DockTargetHitPoint(geometry, sourceGroup, SceneDockPlacement::Right);
    ASSERT_TRUE(session
                    .PressPaneTab({.pane = PaneKey("scene.console"),
                                   .sourcePaneGroup = sourceGroup,
                                   .pointer = {.x = rightHit.x - 8.0F, .y = rightHit.y},
                                   .dragThreshold = 6.0F,
                                   .baseRevision = 0U})
                    .IsOk());
    ASSERT_TRUE(
        session.MovePaneTab({.pointer = rightHit, .acceptedRevision = 0U}, &geometry).IsOk());
    ASSERT_TRUE(
        session.ReleasePaneTab({.releasedOverSourceTab = false, .baseRevision = 0U}).IsOk());

    geometry = SolveGeometry(session, registry);
    const auto remainingGroup =
        FindPaneGroup(session.AcceptedState().layout, PaneKey("scene.asset_browser"));
    const auto consoleGroup =
        FindPaneGroup(session.AcceptedState().layout, PaneKey("scene.console"));
    const auto consoleWidth =
        std::ranges::find(geometry.tree.nodes, consoleGroup, &EditorWorkspaceNodeGeometry::nodeId)
            ->rect.width;
    auto topHit = DockTargetHitPoint(geometry, remainingGroup, SceneDockPlacement::Top);
    ASSERT_TRUE(session
                    .PressPaneTab({.pane = PaneKey("scene.output_log"),
                                   .sourcePaneGroup = remainingGroup,
                                   .pointer = {.x = topHit.x, .y = topHit.y + 8.0F},
                                   .dragThreshold = 6.0F,
                                   .baseRevision = 1U})
                    .IsOk());
    ASSERT_TRUE(session.MovePaneTab({.pointer = topHit, .acceptedRevision = 1U}, &geometry).IsOk());
    ASSERT_TRUE(
        session.ReleasePaneTab({.releasedOverSourceTab = false, .baseRevision = 1U}).IsOk());

    const auto committed = SolveGeometry(session, registry);
    const auto consoleAfter =
        std::ranges::find(committed.tree.nodes,
                          FindPaneGroup(session.AcceptedState().layout, PaneKey("scene.console")),
                          &EditorWorkspaceNodeGeometry::nodeId);
    ASSERT_NE(consoleAfter, committed.tree.nodes.end());
    EXPECT_NEAR(consoleAfter->rect.width, consoleWidth, 1.0F);
    EXPECT_EQ(CountPaneGroups(session.AcceptedState().layout), 3U);
}

TEST(EditorWorkspaceSession, DragReleaseWithoutDockTargetKeepsAcceptedLayout) {
    auto registry = FreezeRegistry();
    auto fixture = MakeThreeUtilityAcceptedState();
    const auto sourceGroup = fixture.sourceGroup;
    auto session =
        std::move(EditorWorkspaceSession::Create(std::move(fixture.accepted), registry)).Unwrap();
    auto geometry = SolveGeometry(session, registry);

    ASSERT_TRUE(session
                    .PressPaneTab({.pane = PaneKey("scene.console"),
                                   .sourcePaneGroup = sourceGroup,
                                   .pointer = {.x = 20.0F, .y = 20.0F},
                                   .dragThreshold = 6.0F,
                                   .baseRevision = 0U})
                    .IsOk());
    ASSERT_TRUE(
        session
            .MovePaneTab({.pointer = {.x = 400.0F, .y = 40.0F}, .acceptedRevision = 0U}, &geometry)
            .IsOk());
    ASSERT_TRUE(
        session.ReleasePaneTab({.releasedOverSourceTab = false, .baseRevision = 0U}).IsOk());

    EXPECT_EQ(session.Revision(), 0U);
    EXPECT_EQ(CountPaneGroups(session.AcceptedState().layout), 1U);
}

TEST(EditorWorkspaceSession, InsertsTransferredPaneAtEachDestinationIndex) {
    auto registry = FreezeRegistry();
    auto fixture = MakeThreeUtilityAcceptedState();
    const auto sourceGroup = fixture.sourceGroup;
    auto session =
        std::move(EditorWorkspaceSession::Create(std::move(fixture.accepted), registry)).Unwrap();
    auto geometry = SolveGeometry(session, registry);
    auto rightHit = DockTargetHitPoint(geometry, sourceGroup, SceneDockPlacement::Right);
    ASSERT_TRUE(session
                    .PressPaneTab({.pane = PaneKey("scene.console"),
                                   .sourcePaneGroup = sourceGroup,
                                   .pointer = {.x = rightHit.x - 8.0F, .y = rightHit.y},
                                   .dragThreshold = 6.0F,
                                   .baseRevision = 0U})
                    .IsOk());
    ASSERT_TRUE(
        session.MovePaneTab({.pointer = rightHit, .acceptedRevision = 0U}, &geometry).IsOk());
    ASSERT_TRUE(
        session.ReleasePaneTab({.releasedOverSourceTab = false, .baseRevision = 0U}).IsOk());

    geometry = SolveGeometry(session, registry);
    const auto remainingGroup =
        FindPaneGroup(session.AcceptedState().layout, PaneKey("scene.asset_browser"));
    const auto consoleGroup =
        FindPaneGroup(session.AcceptedState().layout, PaneKey("scene.console"));
    ASSERT_TRUE(remainingGroup.IsValid());
    ASSERT_TRUE(consoleGroup.IsValid());
    ASSERT_NE(remainingGroup, consoleGroup);

    auto tabHit = DockTargetHitPoint(geometry, remainingGroup, SceneDockPlacement::Tab);
    ASSERT_TRUE(session
                    .PressPaneTab({.pane = PaneKey("scene.console"),
                                   .sourcePaneGroup = consoleGroup,
                                   .pointer = {.x = tabHit.x - 18.0F, .y = tabHit.y + 8.0F},
                                   .dragThreshold = 6.0F,
                                   .baseRevision = 1U})
                    .IsOk());
    ASSERT_TRUE(session
                    .MovePaneTab(
                        {.pointer = {.x = tabHit.x - 18.0F, .y = tabHit.y}, .acceptedRevision = 1U},
                        &geometry)
                    .IsOk());
    ASSERT_TRUE(session.Feedback().PaneTabGesture()->destinationPaneGroup.has_value());
    ASSERT_TRUE(
        session.ReleasePaneTab({.releasedOverSourceTab = false, .baseRevision = 1U}).IsOk());

    EXPECT_EQ(session.Revision(), 2U);
    EXPECT_EQ(CountPaneGroups(session.AcceptedState().layout), 1U);
    const auto merged =
        FindPaneGroup(session.AcceptedState().layout, PaneKey("scene.asset_browser"));
    ASSERT_TRUE(merged.IsValid());
    const auto groupNode = std::ranges::find(session.AcceptedState().layout.nodes.Nodes(), merged,
                                             &EditorWorkspaceNode::id);
    ASSERT_NE(groupNode, session.AcceptedState().layout.nodes.Nodes().end());
    const auto* group = std::get_if<EditorWorkspacePaneGroup>(&groupNode->content);
    ASSERT_NE(group, nullptr);
    ASSERT_EQ(group->tabs.size(), 3U);
    EXPECT_EQ(group->tabs[0], PaneKey("scene.console"));
    EXPECT_EQ(group->activePane, PaneKey("scene.console"));
}

TEST(EditorWorkspaceSession, InsertsTransferredPaneAfterExistingTabs) {
    auto registry = FreezeRegistry();
    auto fixture = MakeThreeUtilityAcceptedState();
    const auto sourceGroup = fixture.sourceGroup;
    auto session =
        std::move(EditorWorkspaceSession::Create(std::move(fixture.accepted), registry)).Unwrap();
    auto geometry = SolveGeometry(session, registry);
    auto rightHit = DockTargetHitPoint(geometry, sourceGroup, SceneDockPlacement::Right);
    ASSERT_TRUE(session
                    .PressPaneTab({.pane = PaneKey("scene.console"),
                                   .sourcePaneGroup = sourceGroup,
                                   .pointer = {.x = rightHit.x - 8.0F, .y = rightHit.y},
                                   .dragThreshold = 6.0F,
                                   .baseRevision = 0U})
                    .IsOk());
    ASSERT_TRUE(
        session.MovePaneTab({.pointer = rightHit, .acceptedRevision = 0U}, &geometry).IsOk());
    ASSERT_TRUE(
        session.ReleasePaneTab({.releasedOverSourceTab = false, .baseRevision = 0U}).IsOk());

    geometry = SolveGeometry(session, registry);
    const auto remainingGroup =
        FindPaneGroup(session.AcceptedState().layout, PaneKey("scene.asset_browser"));
    const auto consoleGroup =
        FindPaneGroup(session.AcceptedState().layout, PaneKey("scene.console"));
    ASSERT_TRUE(session
                    .PressPaneTab({.pane = PaneKey("scene.console"),
                                   .sourcePaneGroup = consoleGroup,
                                   .pointer = {.x = 20.0F, .y = 20.0F},
                                   .dragThreshold = 6.0F,
                                   .baseRevision = 1U})
                    .IsOk());
    ASSERT_TRUE(session
                    .MovePaneTab({.pointer = {.x = 40.0F, .y = 20.0F},
                                  .destinationIndex = 2U,
                                  .destinationPaneGroup = remainingGroup,
                                  .acceptedRevision = 1U},
                                 &geometry)
                    .IsOk());
    ASSERT_TRUE(
        session.ReleasePaneTab({.releasedOverSourceTab = false, .baseRevision = 1U}).IsOk());

    const auto merged =
        FindPaneGroup(session.AcceptedState().layout, PaneKey("scene.asset_browser"));
    const auto groupNode = std::ranges::find(session.AcceptedState().layout.nodes.Nodes(), merged,
                                             &EditorWorkspaceNode::id);
    ASSERT_NE(groupNode, session.AcceptedState().layout.nodes.Nodes().end());
    const auto* group = std::get_if<EditorWorkspacePaneGroup>(&groupNode->content);
    ASSERT_NE(group, nullptr);
    ASSERT_EQ(group->tabs.size(), 3U);
    EXPECT_EQ(group->tabs.back(), PaneKey("scene.console"));
}

TEST(EditorWorkspaceSession, RejectsCrossCategoryTabInsertWithoutMutation) {
    auto registry = FreezeRegistry();
    EditorWorkspaceNodeArena nodes;
    const auto viewport = AddNode(nodes, EditorWorkspaceViewportLeaf{});
    const auto hierarchy = PaneKey("scene.hierarchy");
    const auto panelGroup =
        AddNode(nodes, EditorWorkspacePaneGroup{.tabs = {hierarchy}, .activePane = hierarchy});
    const auto asset = PaneKey("scene.asset_browser");
    const auto console = PaneKey("scene.console");
    const auto utilityGroup =
        AddNode(nodes, EditorWorkspacePaneGroup{.tabs = {asset, console}, .activePane = asset});
    const auto column = AddNode(nodes, EditorWorkspaceBinarySplit{
                                           .axis = EditorWorkspaceSplitAxis::LeftRight,
                                           .first = viewport,
                                           .second = panelGroup,
                                           .ratio = 0.7F,
                                       });
    const auto root = AddNode(nodes, EditorWorkspaceBinarySplit{
                                         .axis = EditorWorkspaceSplitAxis::TopBottom,
                                         .first = column,
                                         .second = utilityGroup,
                                         .ratio = 0.55F,
                                     });
    EditorWorkspaceAcceptedState accepted{
        .layout = {.primaryRoot = root, .nodes = std::move(nodes)},
        .anchors = {.viewportLeaf = viewport,
                    .mainWorkAreaRoot = viewport,
                    .bottomStrip =
                        SceneWorkspaceBottomStrip{
                            .root = utilityGroup,
                            .span = {.right = EditorBottomStripRightBoundary::Workspace}}},
        .toolStation =
            {
                .placement = EditorWorkspaceDockedToolStationPlacement{},
                .visible = false,
            },
    };
    auto session =
        std::move(EditorWorkspaceSession::Create(std::move(accepted), registry)).Unwrap();
    auto geometry = SolveGeometry(session, registry);

    ASSERT_TRUE(session
                    .PressPaneTab({.pane = console,
                                   .sourcePaneGroup = utilityGroup,
                                   .pointer = {.x = 20.0F, .y = 20.0F},
                                   .dragThreshold = 6.0F,
                                   .baseRevision = 0U})
                    .IsOk());
    ASSERT_TRUE(session
                    .MovePaneTab({.pointer = {.x = 40.0F, .y = 20.0F},
                                  .destinationIndex = 0U,
                                  .destinationPaneGroup = panelGroup,
                                  .acceptedRevision = 0U},
                                 &geometry)
                    .IsOk());
    EXPECT_FALSE(session.Feedback().PaneTabGesture()->destinationPaneGroup.has_value());
    ASSERT_TRUE(
        session.ReleasePaneTab({.releasedOverSourceTab = false, .baseRevision = 0U}).IsOk());
    EXPECT_EQ(session.Revision(), 0U);
    EXPECT_TRUE(FindPaneGroup(session.AcceptedState().layout, console).IsValid());
    EXPECT_EQ(FindPaneGroup(session.AcceptedState().layout, asset),
              FindPaneGroup(session.AcceptedState().layout, console));
}

TEST(EditorWorkspaceSession, GroupDragPressBelowThresholdDoesNotMutateAcceptedState) {
    auto registry = FreezeRegistry();
    auto fixture = MakeMultiTabAcceptedState();
    auto session =
        std::move(EditorWorkspaceSession::Create(std::move(fixture.accepted), registry)).Unwrap();
    ASSERT_TRUE(session
                    .PressPaneGroupDrag({.sourcePaneGroup = fixture.sourceGroup,
                                         .pointer = {.x = 20.0F, .y = 20.0F},
                                         .dragThreshold = 6.0F,
                                         .baseRevision = 0U})
                    .IsOk());
    EXPECT_TRUE(session.Feedback().IsPaneGroupDragGestureActive());
    ASSERT_TRUE(
        session.MovePaneGroupDrag({.pointer = {.x = 22.0F, .y = 20.0F}, .acceptedRevision = 0U})
            .IsOk());
    EXPECT_FALSE(session.Feedback().IsPaneGroupDragDragging());
    ASSERT_TRUE(session.ReleasePaneGroupDrag({.baseRevision = 0U}).IsOk());
    EXPECT_EQ(session.Revision(), 0U);
    EXPECT_FALSE(session.Feedback().IsWorkspaceGestureActive());
}

TEST(EditorWorkspaceSession, GroupDragMergeKeepsSourceActivePane) {
    auto registry = FreezeRegistry();
    EditorWorkspaceNodeArena nodes;
    const auto viewport = AddNode(nodes, EditorWorkspaceViewportLeaf{});
    const auto asset = PaneKey("scene.asset_browser");
    const auto console = PaneKey("scene.console");
    const auto sourceGroup =
        AddNode(nodes, EditorWorkspacePaneGroup{.tabs = {asset, console}, .activePane = console});
    const auto output = PaneKey("scene.output_log");
    const auto metrics = PaneKey("plugin.metrics");
    const auto destinationGroup =
        AddNode(nodes, EditorWorkspacePaneGroup{.tabs = {output, metrics}, .activePane = output});
    const auto split = AddNode(nodes, EditorWorkspaceBinarySplit{
                                          .axis = EditorWorkspaceSplitAxis::LeftRight,
                                          .first = sourceGroup,
                                          .second = destinationGroup,
                                          .ratio = 0.5F,
                                      });
    const auto root = AddNode(nodes, EditorWorkspaceBinarySplit{
                                         .axis = EditorWorkspaceSplitAxis::TopBottom,
                                         .first = viewport,
                                         .second = split,
                                         .ratio = 0.7F,
                                     });
    EditorWorkspaceAcceptedState accepted{
        .layout = {.primaryRoot = root, .nodes = std::move(nodes)},
        .anchors = {.viewportLeaf = viewport, .mainWorkAreaRoot = viewport},
        .toolStation = {.placement = EditorWorkspaceDockedToolStationPlacement{}, .visible = false},
    };
    auto session =
        std::move(EditorWorkspaceSession::Create(std::move(accepted), registry)).Unwrap();
    ASSERT_TRUE(session
                    .PressPaneGroupDrag({.sourcePaneGroup = sourceGroup,
                                         .pointer = {.x = 20.0F, .y = 20.0F},
                                         .dragThreshold = 6.0F,
                                         .baseRevision = 0U})
                    .IsOk());
    ASSERT_TRUE(session
                    .MovePaneGroupDrag({.pointer = {.x = 80.0F, .y = 20.0F},
                                        .destinationIndex = 1U,
                                        .destinationPaneGroup = destinationGroup,
                                        .acceptedRevision = 0U})
                    .IsOk());
    ASSERT_TRUE(session.Feedback().IsPaneGroupDragDragging());
    ASSERT_TRUE(session.Feedback().PaneGroupDragGesture()->destinationPaneGroup.has_value());
    ASSERT_TRUE(session.ReleasePaneGroupDrag({.baseRevision = 0U}).IsOk());
    EXPECT_EQ(session.Revision(), 1U);
    const auto dest = FindPaneGroup(session.AcceptedState().layout, console);
    EXPECT_TRUE(dest.IsValid());
    const auto* destNode = [&]() -> const EditorWorkspacePaneGroup* {
        for (const auto& node : session.AcceptedState().layout.nodes.Nodes()) {
            if (node.id != dest) {
                continue;
            }
            return std::get_if<EditorWorkspacePaneGroup>(&node.content);
        }
        return nullptr;
    }();
    ASSERT_NE(destNode, nullptr);
    EXPECT_EQ(destNode->activePane, console);
}

TEST(EditorWorkspaceSession, CollapsesAndExpandsBottomStripWhilePreservingTabs) {
    auto registry = FreezeRegistry();
    auto fixture = MakeBottomStripAcceptedState();
    auto session =
        std::move(EditorWorkspaceSession::Create(std::move(fixture.accepted), registry)).Unwrap();
    const auto geometry = SolveGeometry(session, registry);
    ASSERT_TRUE(geometry.scopes.bottomStrip.has_value());
    const float expandedHeight = geometry.scopes.bottomStrip->height;
    ASSERT_GT(expandedHeight, 19.0F);

    ASSERT_TRUE(session
                    .SetBottomStripCollapsed(
                        {.collapsed = true, .baseRevision = 0U, .geometryGeneration = 1U}, geometry)
                    .IsOk());
    ASSERT_TRUE(session.AcceptedState().anchors.bottomStrip.has_value());
    EXPECT_TRUE(session.AcceptedState().anchors.bottomStrip->collapsed);
    EXPECT_NEAR(session.AcceptedState().anchors.bottomStrip->rememberedHeight,
                expandedHeight / geometry.uiScale.Value(), 0.01F);
    EXPECT_EQ(session.Revision(), 1U);

    const auto collapsedGeometry = SolveGeometry(session, registry);
    ASSERT_TRUE(collapsedGeometry.scopes.bottomStrip.has_value());
    EXPECT_FLOAT_EQ(collapsedGeometry.scopes.bottomStrip->height, 19.0F);
    EXPECT_TRUE(collapsedGeometry.tree.splitters.empty());

    ASSERT_TRUE(session
                    .SetBottomStripCollapsed(
                        {.collapsed = false, .baseRevision = 1U, .geometryGeneration = 1U},
                        collapsedGeometry)
                    .IsOk());
    ASSERT_TRUE(session.AcceptedState().anchors.bottomStrip.has_value());
    EXPECT_FALSE(session.AcceptedState().anchors.bottomStrip->collapsed);
    const auto restored = SolveGeometry(session, registry);
    ASSERT_TRUE(restored.scopes.bottomStrip.has_value());
    EXPECT_NEAR(restored.scopes.bottomStrip->height, expandedHeight, 0.5F);
    const auto* group = [&]() -> const EditorWorkspacePaneGroup* {
        for (const auto& node : session.AcceptedState().layout.nodes.Nodes()) {
            if (node.id != fixture.sourceGroup) {
                continue;
            }
            return std::get_if<EditorWorkspacePaneGroup>(&node.content);
        }
        return nullptr;
    }();
    ASSERT_NE(group, nullptr);
    ASSERT_EQ(group->tabs.size(), 1U);
    EXPECT_EQ(group->tabs.front(), PaneKey("scene.console"));
}

TEST(EditorWorkspaceSession, CollapsedBottomStripTabClickExpandsAndActivates) {
    auto registry = FreezeRegistry();
    auto fixture = MakeThreeUtilityAcceptedState();
    auto session =
        std::move(EditorWorkspaceSession::Create(std::move(fixture.accepted), registry)).Unwrap();
    const auto geometry = SolveGeometry(session, registry);
    ASSERT_TRUE(session
                    .SetBottomStripCollapsed(
                        {.collapsed = true, .baseRevision = 0U, .geometryGeneration = 1U}, geometry)
                    .IsOk());
    const auto collapsedGeometry = SolveGeometry(session, registry);
    ASSERT_TRUE(session
                    .PressPaneTab({.pane = PaneKey("scene.console"),
                                   .sourcePaneGroup = fixture.sourceGroup,
                                   .pointer = {.x = 20.0F, .y = 20.0F},
                                   .dragThreshold = 6.0F,
                                   .baseRevision = 1U})
                    .IsOk());
    ASSERT_TRUE(
        session
            .ReleasePaneTab({.releasedOverSourceTab = true, .baseRevision = 1U}, &collapsedGeometry)
            .IsOk());
    ASSERT_TRUE(session.AcceptedState().anchors.bottomStrip.has_value());
    EXPECT_FALSE(session.AcceptedState().anchors.bottomStrip->collapsed);
    const auto* group = [&]() -> const EditorWorkspacePaneGroup* {
        for (const auto& node : session.AcceptedState().layout.nodes.Nodes()) {
            if (node.id != fixture.sourceGroup) {
                continue;
            }
            return std::get_if<EditorWorkspacePaneGroup>(&node.content);
        }
        return nullptr;
    }();
    ASSERT_NE(group, nullptr);
    EXPECT_EQ(group->activePane, PaneKey("scene.console"));
}

} // namespace
