#include "editor-app/app/workspace/editor_workspace_session.h"
#include "tests/support/ui_layout_scale_test_support.h"

#include "editor-app/app/workspace/editor_pane_registry.h"
#include "editor-app/app/workspace/editor_scene_pane_keys.h"
#include "editor-app/app/workspace/editor_scene_workspace_layout_defaults.h"
#include "editor-app/app/workspace/editor_workspace_layout_ops.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <memory>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <utility>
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

TEST(EditorWorkspaceSession, SecondAlignedInsertSplitsTheHitLeaf) {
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
    ASSERT_TRUE(
        session.ReleasePaneTab({.releasedOverSourceTab = false, .baseRevision = 1U}).IsOk());

    EXPECT_EQ(session.Revision(), 2U);
    EXPECT_EQ(CountPaneGroups(session.AcceptedState().layout), 3U);
    const auto assetGroup =
        FindPaneGroup(session.AcceptedState().layout, PaneKey("scene.asset_browser"));
    const auto outputGroup =
        FindPaneGroup(session.AcceptedState().layout, PaneKey("scene.output_log"));
    const auto consoleAfter =
        FindPaneGroup(session.AcceptedState().layout, PaneKey("scene.console"));
    ASSERT_TRUE(assetGroup.IsValid());
    ASSERT_TRUE(outputGroup.IsValid());
    ASSERT_TRUE(consoleAfter.IsValid());
    EXPECT_NE(assetGroup, outputGroup);
    EXPECT_NE(outputGroup, consoleAfter);
    const auto committed = SolveGeometry(session, registry);
    const auto assetRect =
        std::ranges::find(committed.tree.nodes, assetGroup, &EditorWorkspaceNodeGeometry::nodeId);
    const auto outputRect =
        std::ranges::find(committed.tree.nodes, outputGroup, &EditorWorkspaceNodeGeometry::nodeId);
    const auto consoleRect =
        std::ranges::find(committed.tree.nodes, consoleAfter, &EditorWorkspaceNodeGeometry::nodeId);
    ASSERT_NE(assetRect, committed.tree.nodes.end());
    ASSERT_NE(outputRect, committed.tree.nodes.end());
    ASSERT_NE(consoleRect, committed.tree.nodes.end());
    EXPECT_NEAR(assetRect->rect.width, outputRect->rect.width, 8.0F);
    EXPECT_GT(consoleRect->rect.width, outputRect->rect.width + 80.0F);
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

[[nodiscard]] auto MakeDefaultSceneSession(const FrozenEditorPaneRegistry& registry)
    -> EditorWorkspaceSession {
    auto fixture = MakePluginHiddenAcceptedState();
    auto session =
        std::move(EditorWorkspaceSession::Create(std::move(fixture.accepted), registry)).Unwrap();
    const auto geometry = SolveGeometry(session, registry);
    EXPECT_TRUE(session
                    .ResetWorkspace({.baseRevision = 0U, .geometryGeneration = 1U}, geometry,
                                    ScenePaneKeys(), DefaultLayoutMetrics())
                    .IsOk());
    return session;
}

[[nodiscard]] auto NodeRect(const EditorWorkspaceGeometry& geometry, EditorWorkspaceNodeId nodeId)
    -> EditorWorkspaceLogicalRect {
    const auto found =
        std::ranges::find(geometry.tree.nodes, nodeId, &EditorWorkspaceNodeGeometry::nodeId);
    EXPECT_NE(found, geometry.tree.nodes.end());
    if (found == geometry.tree.nodes.end()) {
        return {};
    }
    return found->rect;
}

[[nodiscard]] auto RectCenter(const EditorWorkspaceLogicalRect& rect)
    -> EditorWorkspaceLogicalPoint {
    return {.x = rect.x + rect.width * 0.5F, .y = rect.y + rect.height * 0.5F};
}

[[nodiscard]] auto PlacementOf(const SceneDockTarget& target) -> SceneDockPlacement {
    return std::visit([](const auto& typed) { return typed.placement; }, target);
}

[[nodiscard]] auto FindDockTarget(const std::vector<EditorWorkspaceDockTargetGeometry>& targets,
                                  const SceneDockTarget& target)
    -> const EditorWorkspaceDockTargetGeometry* {
    const auto found =
        std::ranges::find(targets, target, &EditorWorkspaceDockTargetGeometry::target);
    return found == targets.end() ? nullptr : &*found;
}

[[nodiscard]] auto StartPaneDrag(EditorWorkspaceSession& session,
                                 const EditorWorkspaceGeometry& geometry,
                                 const EditorPaneStableKey& pane) -> bool {
    const auto group = FindPaneGroup(session.AcceptedState().layout, pane);
    if (!group.IsValid()) {
        return false;
    }
    const auto press = RectCenter(NodeRect(geometry, group));
    if (session
            .PressPaneTab({.pane = pane,
                           .sourcePaneGroup = group,
                           .pointer = press,
                           .dragThreshold = 6.0F,
                           .baseRevision = session.Revision()})
            .IsErr()) {
        return false;
    }
    return session
        .MovePaneTab({.pointer = {.x = press.x + 8.0F, .y = press.y},
                      .acceptedRevision = session.Revision()},
                     &geometry)
        .IsOk();
}

[[nodiscard]] auto HasDockPlacement(const std::vector<EditorWorkspaceDockTargetGeometry>& targets,
                                    SceneDockPlacement placement) -> bool {
    return std::ranges::any_of(
        targets, [&](const auto& target) { return PlacementOf(target.target) == placement; });
}

[[nodiscard]] auto MovePaneGroupToViewport(EditorWorkspaceSession& session,
                                           const FrozenEditorPaneRegistry& registry,
                                           const EditorPaneStableKey& pane,
                                           SceneDockPlacement placement) -> bool {
    const auto geometry = SolveGeometry(session, registry);
    const auto sourceGroup = FindPaneGroup(session.AcceptedState().layout, pane);
    if (!sourceGroup.IsValid()) {
        return false;
    }
    const auto press = RectCenter(NodeRect(geometry, sourceGroup));
    if (session
            .PressPaneGroupDrag({.sourcePaneGroup = sourceGroup,
                                 .pointer = press,
                                 .dragThreshold = 6.0F,
                                 .baseRevision = session.Revision()})
            .IsErr() ||
        session
            .MovePaneGroupDrag({.pointer = {.x = press.x + 8.0F, .y = press.y},
                                .acceptedRevision = session.Revision()},
                               &geometry)
            .IsErr() ||
        session
            .MovePaneGroupDrag({.pointer = RectCenter(geometry.scopes.viewport),
                                .acceptedRevision = session.Revision()},
                               &geometry)
            .IsErr()) {
        return false;
    }

    const auto* feedback = session.Feedback().PaneGroupDragGesture();
    if (feedback == nullptr) {
        return false;
    }
    const SceneDockTarget viewportTarget{SceneDockViewportTarget{.placement = placement}};
    const auto* target = FindDockTarget(feedback->dockTargets, viewportTarget);
    if (target == nullptr ||
        session
            .MovePaneGroupDrag(
                {.pointer = RectCenter(target->hitRect), .acceptedRevision = session.Revision()},
                &geometry)
            .IsErr() ||
        session.ReleasePaneGroupDrag({.baseRevision = session.Revision()}).IsErr()) {
        return false;
    }
    return true;
}

[[nodiscard]] auto MoveBottomStripGroupToViewportLeft(EditorWorkspaceSession& session,
                                                      const FrozenEditorPaneRegistry& registry)
    -> bool {
    return MovePaneGroupToViewport(session, registry, PaneKey("scene.console"),
                                   SceneDockPlacement::Left) &&
           !session.AcceptedState().anchors.bottomStrip.has_value();
}

[[nodiscard]] auto SelectBottomStripSpan(EditorWorkspaceSession& session,
                                         const FrozenEditorPaneRegistry& registry,
                                         EditorBottomStripSpan span) -> bool {
    const auto geometry = SolveGeometry(session, registry);
    if (!geometry.scopes.bottomStripSpanGrip.has_value()) {
        return false;
    }
    const auto gripCenter = RectCenter(*geometry.scopes.bottomStripSpanGrip);
    const auto revision = session.Revision();
    if (session
            .PressBottomStripSpanGrip(
                {.pointer = gripCenter, .dragThreshold = 6.0F, .baseRevision = revision})
            .IsErr() ||
        session
            .MoveBottomStripSpanGrip({.pointer = {.x = gripCenter.x - 8.0F, .y = gripCenter.y},
                                      .acceptedRevision = revision,
                                      .frameDeltaSeconds = 1.0F / 60.0F},
                                     geometry)
            .IsErr()) {
        return false;
    }

    const auto* feedback = session.Feedback().BottomStripSpanGesture();
    if (feedback == nullptr) {
        return false;
    }
    const auto target =
        std::ranges::find(feedback->targets, span, &EditorBottomStripSpanTargetGeometry::span);
    if (target == feedback->targets.end() ||
        session
            .MoveBottomStripSpanGrip({.pointer = RectCenter(target->hitRect),
                                      .acceptedRevision = revision,
                                      .frameDeltaSeconds = 1.0F / 60.0F},
                                     geometry)
            .IsErr() ||
        session.ReleaseBottomStripSpanGrip({.baseRevision = revision}).IsErr()) {
        return false;
    }
    return session.AcceptedState().anchors.bottomStrip.has_value() &&
           session.AcceptedState().anchors.bottomStrip->span == span;
}

TEST(EditorWorkspaceSession, GroupDragDirectionalSplitPreservesThePreparedPreview) {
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
    const auto utilitySplit = AddNode(nodes, EditorWorkspaceBinarySplit{
                                                 .axis = EditorWorkspaceSplitAxis::LeftRight,
                                                 .first = sourceGroup,
                                                 .second = destinationGroup,
                                                 .ratio = 0.5F,
                                             });
    const auto root = AddNode(nodes, EditorWorkspaceBinarySplit{
                                         .axis = EditorWorkspaceSplitAxis::TopBottom,
                                         .first = viewport,
                                         .second = utilitySplit,
                                         .ratio = 0.7F,
                                     });
    EditorWorkspaceAcceptedState accepted{
        .layout = {.primaryRoot = root, .nodes = std::move(nodes)},
        .anchors = {.viewportLeaf = viewport, .mainWorkAreaRoot = viewport},
        .toolStation = {.placement = EditorWorkspaceDockedToolStationPlacement{}, .visible = false},
    };
    auto session =
        std::move(EditorWorkspaceSession::Create(std::move(accepted), registry)).Unwrap();
    const auto geometry = SolveGeometry(session, registry);
    const auto press = RectCenter(NodeRect(geometry, sourceGroup));
    ASSERT_TRUE(session
                    .PressPaneGroupDrag({.sourcePaneGroup = sourceGroup,
                                         .pointer = press,
                                         .dragThreshold = 6.0F,
                                         .baseRevision = session.Revision()})
                    .IsOk());
    ASSERT_TRUE(session
                    .MovePaneGroupDrag({.pointer = {.x = press.x + 8.0F, .y = press.y},
                                        .acceptedRevision = session.Revision()},
                                       &geometry)
                    .IsOk());
    ASSERT_TRUE(session
                    .MovePaneGroupDrag({.pointer = RectCenter(NodeRect(geometry, destinationGroup)),
                                        .acceptedRevision = session.Revision()},
                                       &geometry)
                    .IsOk());

    const auto* feedback = session.Feedback().PaneGroupDragGesture();
    ASSERT_NE(feedback, nullptr);
    const SceneDockTarget rightTarget{SceneDockPaneLeafTarget{
        .paneGroup = destinationGroup,
        .placement = SceneDockPlacement::Right,
    }};
    const auto* target = FindDockTarget(feedback->dockTargets, rightTarget);
    ASSERT_NE(target, nullptr);
    ASSERT_TRUE(session
                    .MovePaneGroupDrag({.pointer = RectCenter(target->hitRect),
                                        .acceptedRevision = session.Revision()},
                                       &geometry)
                    .IsOk());
    feedback = session.Feedback().PaneGroupDragGesture();
    ASSERT_NE(feedback, nullptr);
    EXPECT_EQ(feedback->highlightedTarget, rightTarget);
    ASSERT_TRUE(feedback->preview.has_value());
    const auto preparedPreview = *feedback->preview;

    ASSERT_TRUE(session.ReleasePaneGroupDrag({.baseRevision = session.Revision()}).IsOk());
    EXPECT_EQ(session.Revision(), 1U);
    const auto movedGroup = FindPaneGroup(session.AcceptedState().layout, asset);
    ASSERT_TRUE(movedGroup.IsValid());
    const auto committed = SolveGeometry(session, registry);
    EXPECT_EQ(NodeRect(committed, movedGroup), preparedPreview.incomingRect);
}

TEST(EditorWorkspaceSession, HierarchyViewportLeftPromotesMainWorkAreaRoot) {
    auto registry = FreezeRegistry();
    auto session = MakeDefaultSceneSession(registry);
    const EditorBottomStripSpan viewportAndRight{
        .left = EditorBottomStripLeftBoundary::Viewport,
        .right = EditorBottomStripRightBoundary::Workspace,
    };
    ASSERT_TRUE(SelectBottomStripSpan(session, registry, viewportAndRight));
    auto geometry = SolveGeometry(session, registry);
    ASSERT_TRUE(geometry.scopes.toolStation.has_value());
    ASSERT_TRUE(StartPaneDrag(session, geometry, PaneKey("scene.hierarchy")));

    const auto viewportCenter = RectCenter(geometry.scopes.viewport);
    ASSERT_TRUE(
        session
            .MovePaneTab({.pointer = viewportCenter, .acceptedRevision = session.Revision()},
                         &geometry)
            .IsOk());
    const auto* feedback = session.Feedback().PaneTabGesture();
    ASSERT_NE(feedback, nullptr);
    ASSERT_FALSE(feedback->dockTargets.empty());
    for (const auto& target : feedback->dockTargets) {
        EXPECT_TRUE(std::holds_alternative<SceneDockViewportTarget>(target.target));
        EXPECT_NE(PlacementOf(target.target), SceneDockPlacement::Bottom);
        EXPECT_NE(PlacementOf(target.target), SceneDockPlacement::Top);
        EXPECT_NE(PlacementOf(target.target), SceneDockPlacement::Tab);
    }
    const SceneDockTarget viewportLeft{
        SceneDockViewportTarget{.placement = SceneDockPlacement::Left}};
    const auto* leftTarget = FindDockTarget(feedback->dockTargets, viewportLeft);
    ASSERT_NE(leftTarget, nullptr);
    const auto hit = RectCenter(leftTarget->hitRect);
    ASSERT_TRUE(
        session.MovePaneTab({.pointer = hit, .acceptedRevision = session.Revision()}, &geometry)
            .IsOk());
    feedback = session.Feedback().PaneTabGesture();
    ASSERT_NE(feedback, nullptr);
    ASSERT_TRUE(feedback->preview.has_value());
    const auto previewIncoming = feedback->preview->incomingRect;

    ASSERT_TRUE(
        session.ReleasePaneTab({.releasedOverSourceTab = false, .baseRevision = session.Revision()})
            .IsOk());

    const auto& accepted = session.AcceptedState();
    EXPECT_NE(accepted.anchors.mainWorkAreaRoot, accepted.anchors.viewportLeaf);
    const auto incoming = FindPaneGroup(accepted.layout, PaneKey("scene.hierarchy"));
    ASSERT_TRUE(incoming.IsValid());
    auto incomingInMainWorkArea = EditorWorkspaceSubtreeContainsNode(
        accepted.layout, accepted.anchors.mainWorkAreaRoot, incoming);
    ASSERT_TRUE(incomingInMainWorkArea.IsOk());
    EXPECT_TRUE(incomingInMainWorkArea.Unwrap());
    auto viewportInMainWorkArea = EditorWorkspaceSubtreeContainsNode(
        accepted.layout, accepted.anchors.mainWorkAreaRoot, accepted.anchors.viewportLeaf);
    ASSERT_TRUE(viewportInMainWorkArea.IsOk());
    EXPECT_TRUE(viewportInMainWorkArea.Unwrap());
    const auto committed = SolveGeometry(session, registry);
    ASSERT_TRUE(committed.scopes.toolStation.has_value());
    ASSERT_TRUE(committed.scopes.bottomStrip.has_value());
    ASSERT_TRUE(accepted.anchors.bottomStrip.has_value());
    const EditorBottomStripSpan fullWidth{
        .left = EditorBottomStripLeftBoundary::Workspace,
        .right = EditorBottomStripRightBoundary::Workspace,
    };
    EXPECT_EQ(accepted.anchors.bottomStrip->span, fullWidth);
    const auto incomingRect = NodeRect(committed, incoming);
    EXPECT_EQ(incomingRect, previewIncoming);
    EXPECT_LE(committed.scopes.toolStation->x + committed.scopes.toolStation->width,
              incomingRect.x + 1.0F);
    EXPECT_NEAR(incomingRect.y + incomingRect.height + committed.splitterThickness,
                committed.scopes.bottomStrip->y, 1.0F);
}

TEST(EditorWorkspaceSession, HierarchyViewportRightPromotesMainWorkAreaRoot) {
    auto registry = FreezeRegistry();
    auto session = MakeDefaultSceneSession(registry);
    auto geometry = SolveGeometry(session, registry);
    ASSERT_TRUE(StartPaneDrag(session, geometry, PaneKey("scene.hierarchy")));

    ASSERT_TRUE(session
                    .MovePaneTab({.pointer = RectCenter(geometry.scopes.viewport),
                                  .acceptedRevision = session.Revision()},
                                 &geometry)
                    .IsOk());
    const auto* feedback = session.Feedback().PaneTabGesture();
    ASSERT_NE(feedback, nullptr);
    const SceneDockTarget viewportRight{
        SceneDockViewportTarget{.placement = SceneDockPlacement::Right}};
    const auto* rightTarget = FindDockTarget(feedback->dockTargets, viewportRight);
    ASSERT_NE(rightTarget, nullptr);
    ASSERT_TRUE(session
                    .MovePaneTab({.pointer = RectCenter(rightTarget->hitRect),
                                  .acceptedRevision = session.Revision()},
                                 &geometry)
                    .IsOk());
    feedback = session.Feedback().PaneTabGesture();
    ASSERT_NE(feedback, nullptr);
    ASSERT_EQ(feedback->highlightedTarget, viewportRight);
    ASSERT_TRUE(feedback->preview.has_value());
    const auto previewIncoming = feedback->preview->incomingRect;

    ASSERT_TRUE(
        session.ReleasePaneTab({.releasedOverSourceTab = false, .baseRevision = session.Revision()})
            .IsOk());
    const auto& accepted = session.AcceptedState();
    const auto incoming = FindPaneGroup(accepted.layout, PaneKey("scene.hierarchy"));
    ASSERT_TRUE(incoming.IsValid());
    auto viewportInMainWorkArea = EditorWorkspaceSubtreeContainsNode(
        accepted.layout, accepted.anchors.mainWorkAreaRoot, accepted.anchors.viewportLeaf);
    ASSERT_TRUE(viewportInMainWorkArea.IsOk());
    EXPECT_TRUE(viewportInMainWorkArea.Unwrap());
    auto incomingInMainWorkArea = EditorWorkspaceSubtreeContainsNode(
        accepted.layout, accepted.anchors.mainWorkAreaRoot, incoming);
    ASSERT_TRUE(incomingInMainWorkArea.IsOk());
    EXPECT_TRUE(incomingInMainWorkArea.Unwrap());
    const auto committed = SolveGeometry(session, registry);
    EXPECT_EQ(NodeRect(committed, incoming), previewIncoming);
}

TEST(EditorWorkspaceSession, PanelTabCanSplitBelowItsMergedGroup) {
    auto registry = FreezeRegistry();
    auto session = MakeDefaultSceneSession(registry);
    auto geometry = SolveGeometry(session, registry);
    const auto inspector = PaneKey("scene.inspector");
    const auto inspectorGroup = FindPaneGroup(session.AcceptedState().layout, inspector);
    const auto hierarchyGroup =
        FindPaneGroup(session.AcceptedState().layout, PaneKey("scene.hierarchy"));
    ASSERT_TRUE(inspectorGroup.IsValid());
    ASSERT_TRUE(hierarchyGroup.IsValid());
    const auto press = RectCenter(NodeRect(geometry, inspectorGroup));
    ASSERT_TRUE(session
                    .PressPaneTab({.pane = inspector,
                                   .sourcePaneGroup = inspectorGroup,
                                   .pointer = press,
                                   .dragThreshold = 6.0F,
                                   .baseRevision = session.Revision()})
                    .IsOk());
    ASSERT_TRUE(session
                    .MovePaneTab({.pointer = {.x = press.x + 8.0F, .y = press.y},
                                  .destinationIndex = 1U,
                                  .destinationPaneGroup = hierarchyGroup,
                                  .acceptedRevision = session.Revision()},
                                 &geometry)
                    .IsOk());
    ASSERT_TRUE(
        session
            .ReleasePaneTab({.releasedOverSourceTab = false, .baseRevision = session.Revision()},
                            &geometry)
            .IsOk());

    geometry = SolveGeometry(session, registry);
    const auto mergedGroup = FindPaneGroup(session.AcceptedState().layout, inspector);
    ASSERT_EQ(mergedGroup,
              FindPaneGroup(session.AcceptedState().layout, PaneKey("scene.hierarchy")));
    const auto mergedRect = NodeRect(geometry, mergedGroup);
    const auto dragPress = RectCenter(mergedRect);
    ASSERT_TRUE(session
                    .PressPaneTab({.pane = inspector,
                                   .sourcePaneGroup = mergedGroup,
                                   .pointer = dragPress,
                                   .dragThreshold = 6.0F,
                                   .baseRevision = session.Revision()})
                    .IsOk());
    ASSERT_TRUE(session
                    .MovePaneTab({.pointer = {.x = dragPress.x + 8.0F, .y = dragPress.y},
                                  .acceptedRevision = session.Revision()},
                                 &geometry)
                    .IsOk());
    const auto* feedback = session.Feedback().PaneTabGesture();
    ASSERT_NE(feedback, nullptr);
    const SceneDockTarget bottomTarget{SceneDockPaneLeafTarget{
        .paneGroup = mergedGroup,
        .placement = SceneDockPlacement::Bottom,
    }};
    const auto* bottom = FindDockTarget(feedback->dockTargets, bottomTarget);
    ASSERT_NE(bottom, nullptr);
    ASSERT_TRUE(session
                    .MovePaneTab({.pointer = RectCenter(bottom->hitRect),
                                  .acceptedRevision = session.Revision()},
                                 &geometry)
                    .IsOk());
    feedback = session.Feedback().PaneTabGesture();
    ASSERT_NE(feedback, nullptr);
    EXPECT_EQ(feedback->highlightedTarget, bottomTarget);
    EXPECT_TRUE(feedback->preview.has_value());
}

TEST(EditorWorkspaceSession, BottomStripSpanKeepsAllWidthsAfterPanelTabsMerge) {
    auto registry = FreezeRegistry();
    auto session = MakeDefaultSceneSession(registry);
    auto geometry = SolveGeometry(session, registry);
    const auto inspector = PaneKey("scene.inspector");
    const auto inspectorGroup = FindPaneGroup(session.AcceptedState().layout, inspector);
    const auto hierarchyGroup =
        FindPaneGroup(session.AcceptedState().layout, PaneKey("scene.hierarchy"));
    ASSERT_TRUE(inspectorGroup.IsValid());
    ASSERT_TRUE(hierarchyGroup.IsValid());
    const auto press = RectCenter(NodeRect(geometry, inspectorGroup));
    ASSERT_TRUE(session
                    .PressPaneTab({.pane = inspector,
                                   .sourcePaneGroup = inspectorGroup,
                                   .pointer = press,
                                   .dragThreshold = 6.0F,
                                   .baseRevision = session.Revision()})
                    .IsOk());
    ASSERT_TRUE(session
                    .MovePaneTab({.pointer = {.x = press.x + 8.0F, .y = press.y},
                                  .destinationIndex = 1U,
                                  .destinationPaneGroup = hierarchyGroup,
                                  .acceptedRevision = session.Revision()},
                                 &geometry)
                    .IsOk());
    ASSERT_TRUE(
        session
            .ReleasePaneTab({.releasedOverSourceTab = false, .baseRevision = session.Revision()},
                            &geometry)
            .IsOk());

    geometry = SolveGeometry(session, registry);
    ASSERT_TRUE(geometry.scopes.bottomStripSpanGrip.has_value());
    const auto grip = *geometry.scopes.bottomStripSpanGrip;
    const auto gripCenter = RectCenter(grip);
    ASSERT_TRUE(
        session
            .PressBottomStripSpanGrip(
                {.pointer = gripCenter, .dragThreshold = 6.0F, .baseRevision = session.Revision()})
            .IsOk());
    ASSERT_TRUE(
        session
            .MoveBottomStripSpanGrip({.pointer = {.x = gripCenter.x - 8.0F, .y = gripCenter.y},
                                      .acceptedRevision = session.Revision(),
                                      .frameDeltaSeconds = 1.0F / 60.0F},
                                     geometry)
            .IsOk());

    const auto* feedback = session.Feedback().BottomStripSpanGesture();
    ASSERT_NE(feedback, nullptr);
    EXPECT_EQ(feedback->targets.size(), 4U);
}

TEST(EditorWorkspaceSession, ViewportRightPanelExtendsBottomStripSpanAndStaysLocal) {
    auto registry = FreezeRegistry();
    auto session = MakeDefaultSceneSession(registry);
    auto geometry = SolveGeometry(session, registry);
    const auto inspector = PaneKey("scene.inspector");
    const auto hierarchy = PaneKey("scene.hierarchy");
    const auto inspectorGroup = FindPaneGroup(session.AcceptedState().layout, inspector);
    const auto hierarchyGroup = FindPaneGroup(session.AcceptedState().layout, hierarchy);
    ASSERT_TRUE(inspectorGroup.IsValid());
    ASSERT_TRUE(hierarchyGroup.IsValid());

    const auto inspectorPress = RectCenter(NodeRect(geometry, inspectorGroup));
    ASSERT_TRUE(session
                    .PressPaneTab({.pane = inspector,
                                   .sourcePaneGroup = inspectorGroup,
                                   .pointer = inspectorPress,
                                   .dragThreshold = 6.0F,
                                   .baseRevision = session.Revision()})
                    .IsOk());
    ASSERT_TRUE(session
                    .MovePaneTab({.pointer = {.x = inspectorPress.x + 8.0F, .y = inspectorPress.y},
                                  .destinationIndex = 1U,
                                  .destinationPaneGroup = hierarchyGroup,
                                  .acceptedRevision = session.Revision()},
                                 &geometry)
                    .IsOk());
    ASSERT_TRUE(
        session
            .ReleasePaneTab({.releasedOverSourceTab = false, .baseRevision = session.Revision()},
                            &geometry)
            .IsOk());

    geometry = SolveGeometry(session, registry);
    const auto mergedPanelGroup = FindPaneGroup(session.AcceptedState().layout, inspector);
    ASSERT_EQ(mergedPanelGroup, FindPaneGroup(session.AcceptedState().layout, hierarchy));
    const auto panelPress = RectCenter(NodeRect(geometry, mergedPanelGroup));
    ASSERT_TRUE(session
                    .PressPaneGroupDrag({.sourcePaneGroup = mergedPanelGroup,
                                         .pointer = panelPress,
                                         .dragThreshold = 6.0F,
                                         .baseRevision = session.Revision()})
                    .IsOk());
    ASSERT_TRUE(session
                    .MovePaneGroupDrag({.pointer = {.x = panelPress.x + 8.0F, .y = panelPress.y},
                                        .acceptedRevision = session.Revision()},
                                       &geometry)
                    .IsOk());
    ASSERT_TRUE(session
                    .MovePaneGroupDrag({.pointer = RectCenter(geometry.scopes.viewport),
                                        .acceptedRevision = session.Revision()},
                                       &geometry)
                    .IsOk());
    const auto* groupFeedback = session.Feedback().PaneGroupDragGesture();
    ASSERT_NE(groupFeedback, nullptr);
    const SceneDockTarget viewportRight{
        SceneDockViewportTarget{.placement = SceneDockPlacement::Right}};
    const auto* rightTarget = FindDockTarget(groupFeedback->dockTargets, viewportRight);
    ASSERT_NE(rightTarget, nullptr);
    ASSERT_TRUE(session
                    .MovePaneGroupDrag({.pointer = RectCenter(rightTarget->hitRect),
                                        .acceptedRevision = session.Revision()},
                                       &geometry)
                    .IsOk());
    ASSERT_TRUE(session.ReleasePaneGroupDrag({.baseRevision = session.Revision()}).IsOk());

    geometry = SolveGeometry(session, registry);
    ASSERT_TRUE(geometry.scopes.bottomStrip.has_value());
    const auto panelRect =
        NodeRect(geometry, FindPaneGroup(session.AcceptedState().layout, inspector));
    const auto bottomStripRect = *geometry.scopes.bottomStrip;
    EXPECT_NEAR(panelRect.y + panelRect.height + geometry.splitterThickness, bottomStripRect.y,
                1.0F);
    ASSERT_TRUE(geometry.scopes.toolStation.has_value());
    EXPECT_NEAR(bottomStripRect.x, geometry.scopes.workspace.x, 1.0F);
    EXPECT_NEAR(geometry.scopes.toolStation->y + geometry.scopes.toolStation->height +
                    geometry.splitterThickness,
                bottomStripRect.y, 1.0F);
    EXPECT_NEAR(bottomStripRect.x + bottomStripRect.width,
                geometry.scopes.workspace.x + geometry.scopes.workspace.width, 1.0F);
    ASSERT_TRUE(session.AcceptedState().anchors.bottomStrip.has_value());
    const EditorBottomStripSpan fullWidth{
        .left = EditorBottomStripLeftBoundary::Workspace,
        .right = EditorBottomStripRightBoundary::Workspace,
    };
    EXPECT_EQ(session.AcceptedState().anchors.bottomStrip->span, fullWidth);

    ASSERT_TRUE(geometry.scopes.bottomStripSpanGrip.has_value());
    const auto gripCenter = RectCenter(*geometry.scopes.bottomStripSpanGrip);
    ASSERT_TRUE(
        session
            .PressBottomStripSpanGrip(
                {.pointer = gripCenter, .dragThreshold = 6.0F, .baseRevision = session.Revision()})
            .IsOk());
    ASSERT_TRUE(
        session
            .MoveBottomStripSpanGrip({.pointer = {.x = gripCenter.x - 8.0F, .y = gripCenter.y},
                                      .acceptedRevision = session.Revision(),
                                      .frameDeltaSeconds = 1.0F / 60.0F},
                                     geometry)
            .IsOk());
    const auto* spanFeedback = session.Feedback().BottomStripSpanGesture();
    ASSERT_NE(spanFeedback, nullptr);
    EXPECT_EQ(spanFeedback->targets.size(), kEditorBottomStripSpans.size());
}

TEST(EditorWorkspaceSession, ViewportSideGroupsStayInsideToolStationAfterBottomStripReturns) {
    auto registry = FreezeRegistry();
    auto session = MakeDefaultSceneSession(registry);
    auto geometry = SolveGeometry(session, registry);
    const auto inspector = PaneKey("scene.inspector");
    const auto hierarchy = PaneKey("scene.hierarchy");
    const auto inspectorGroup = FindPaneGroup(session.AcceptedState().layout, inspector);
    const auto hierarchyGroup = FindPaneGroup(session.AcceptedState().layout, hierarchy);
    ASSERT_TRUE(inspectorGroup.IsValid());
    ASSERT_TRUE(hierarchyGroup.IsValid());

    const auto inspectorPress = RectCenter(NodeRect(geometry, inspectorGroup));
    ASSERT_TRUE(session
                    .PressPaneTab({.pane = inspector,
                                   .sourcePaneGroup = inspectorGroup,
                                   .pointer = inspectorPress,
                                   .dragThreshold = 6.0F,
                                   .baseRevision = session.Revision()})
                    .IsOk());
    ASSERT_TRUE(session
                    .MovePaneTab({.pointer = {.x = inspectorPress.x + 8.0F, .y = inspectorPress.y},
                                  .destinationIndex = 1U,
                                  .destinationPaneGroup = hierarchyGroup,
                                  .acceptedRevision = session.Revision()},
                                 &geometry)
                    .IsOk());
    ASSERT_TRUE(
        session
            .ReleasePaneTab({.releasedOverSourceTab = false, .baseRevision = session.Revision()},
                            &geometry)
            .IsOk());

    ASSERT_TRUE(MovePaneGroupToViewport(session, registry, hierarchy, SceneDockPlacement::Left));
    ASSERT_TRUE(MovePaneGroupToViewport(session, registry, PaneKey("scene.console"),
                                        SceneDockPlacement::Right));
    ASSERT_FALSE(session.AcceptedState().anchors.bottomStrip.has_value());
    ASSERT_TRUE(MovePaneGroupToViewport(session, registry, PaneKey("scene.console"),
                                        SceneDockPlacement::Bottom));

    geometry = SolveGeometry(session, registry);
    ASSERT_TRUE(geometry.scopes.toolStation.has_value());
    ASSERT_TRUE(geometry.scopes.bottomStrip.has_value());
    const auto panelGroup = FindPaneGroup(session.AcceptedState().layout, hierarchy);
    ASSERT_TRUE(panelGroup.IsValid());
    const auto panelRect = NodeRect(geometry, panelGroup);
    const auto& toolStation = *geometry.scopes.toolStation;
    EXPECT_LE(toolStation.x + toolStation.width, panelRect.x + 1.0F);

    const auto panelInMainWorkArea = EditorWorkspaceSubtreeContainsNode(
        session.AcceptedState().layout, session.AcceptedState().anchors.mainWorkAreaRoot,
        panelGroup);
    ASSERT_TRUE(panelInMainWorkArea.IsOk()) << panelInMainWorkArea.GetError().Message();
    EXPECT_TRUE(panelInMainWorkArea.Unwrap());
}

TEST(EditorWorkspaceSession, BottomStripSpanChangesKeepViewportSidePanelsInsideToolStation) {
    auto registry = FreezeRegistry();
    auto session = MakeDefaultSceneSession(registry);
    auto geometry = SolveGeometry(session, registry);
    const auto inspector = PaneKey("scene.inspector");
    const auto hierarchy = PaneKey("scene.hierarchy");
    const auto inspectorGroup = FindPaneGroup(session.AcceptedState().layout, inspector);
    const auto hierarchyGroup = FindPaneGroup(session.AcceptedState().layout, hierarchy);
    ASSERT_TRUE(inspectorGroup.IsValid());
    ASSERT_TRUE(hierarchyGroup.IsValid());

    const auto inspectorPress = RectCenter(NodeRect(geometry, inspectorGroup));
    ASSERT_TRUE(session
                    .PressPaneTab({.pane = inspector,
                                   .sourcePaneGroup = inspectorGroup,
                                   .pointer = inspectorPress,
                                   .dragThreshold = 6.0F,
                                   .baseRevision = session.Revision()})
                    .IsOk());
    ASSERT_TRUE(session
                    .MovePaneTab({.pointer = {.x = inspectorPress.x + 8.0F, .y = inspectorPress.y},
                                  .destinationIndex = 1U,
                                  .destinationPaneGroup = hierarchyGroup,
                                  .acceptedRevision = session.Revision()},
                                 &geometry)
                    .IsOk());
    ASSERT_TRUE(
        session
            .ReleasePaneTab({.releasedOverSourceTab = false, .baseRevision = session.Revision()},
                            &geometry)
            .IsOk());
    ASSERT_TRUE(MovePaneGroupToViewport(session, registry, hierarchy, SceneDockPlacement::Left));
    ASSERT_TRUE(MovePaneGroupToViewport(session, registry, PaneKey("scene.console"),
                                        SceneDockPlacement::Right));
    ASSERT_TRUE(MovePaneGroupToViewport(session, registry, PaneKey("scene.console"),
                                        SceneDockPlacement::Bottom));

    constexpr std::array spans{
        EditorBottomStripSpan{.left = EditorBottomStripLeftBoundary::Viewport,
                              .right = EditorBottomStripRightBoundary::Viewport},
        EditorBottomStripSpan{.left = EditorBottomStripLeftBoundary::Viewport,
                              .right = EditorBottomStripRightBoundary::Workspace},
        EditorBottomStripSpan{.left = EditorBottomStripLeftBoundary::Workspace,
                              .right = EditorBottomStripRightBoundary::Workspace},
        EditorBottomStripSpan{},
    };
    for (const auto span : spans) {
        ASSERT_TRUE(SelectBottomStripSpan(session, registry, span));
        geometry = SolveGeometry(session, registry);
        ASSERT_TRUE(geometry.scopes.toolStation.has_value());
        const auto panelGroup = FindPaneGroup(session.AcceptedState().layout, hierarchy);
        ASSERT_TRUE(panelGroup.IsValid());
        const auto panelRect = NodeRect(geometry, panelGroup);
        const auto& toolStation = *geometry.scopes.toolStation;
        EXPECT_LE(toolStation.x + toolStation.width, panelRect.x + 1.0F);
    }
}

TEST(EditorWorkspaceSession, RejectsRestoredBottomStripSpanThatLeavesPanelOutsideToolStation) {
    auto registry = FreezeRegistry();
    EditorWorkspaceNodeArena nodes;
    const auto inspector = PaneKey("scene.inspector");
    const auto hierarchy = PaneKey("scene.hierarchy");
    const auto panelGroup = AddNode(
        nodes, EditorWorkspacePaneGroup{.tabs = {inspector, hierarchy}, .activePane = inspector});
    const auto viewport = AddNode(nodes, EditorWorkspaceViewportLeaf{});
    const auto assetBrowser = PaneKey("scene.asset_browser");
    const auto console = PaneKey("scene.console");
    const auto output = PaneKey("scene.output_log");
    const auto bottomStrip =
        AddNode(nodes, EditorWorkspacePaneGroup{.tabs = {assetBrowser, console, output},
                                                .activePane = assetBrowser});
    const auto viewportColumn = AddNode(nodes, EditorWorkspaceBinarySplit{
                                                   .axis = EditorWorkspaceSplitAxis::TopBottom,
                                                   .first = viewport,
                                                   .second = bottomStrip,
                                                   .ratio = 0.64F,
                                               });
    const auto root = AddNode(nodes, EditorWorkspaceBinarySplit{
                                         .axis = EditorWorkspaceSplitAxis::LeftRight,
                                         .first = panelGroup,
                                         .second = viewportColumn,
                                         .ratio = 0.26F,
                                     });
    auto created = EditorWorkspaceSession::Create(
        {
            .layout = {.primaryRoot = root, .nodes = std::move(nodes)},
            .anchors =
                {
                    .viewportLeaf = viewport,
                    .mainWorkAreaRoot = root,
                    .bottomStrip =
                        SceneWorkspaceBottomStrip{
                            .root = bottomStrip,
                            .span = EditorBottomStripSpan{},
                        },
                },
            .toolStation =
                {
                    .placement =
                        EditorWorkspaceDockedToolStationPlacement{
                            .side = EditorWorkspaceToolStationSide::Left,
                        },
                    .visible = true,
                },
        },
        registry);
    ASSERT_TRUE(created.IsErr());
    EXPECT_EQ(created.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(EditorWorkspaceSession, ViewportDropWithoutTargetKeepsAcceptedLayout) {
    auto registry = FreezeRegistry();
    auto session = MakeDefaultSceneSession(registry);
    auto geometry = SolveGeometry(session, registry);
    const auto revision = session.Revision();
    ASSERT_TRUE(StartPaneDrag(session, geometry, PaneKey("scene.hierarchy")));
    ASSERT_TRUE(session
                    .MovePaneTab({.pointer = RectCenter(geometry.scopes.viewport),
                                  .acceptedRevision = session.Revision()},
                                 &geometry)
                    .IsOk());
    ASSERT_TRUE(
        session.ReleasePaneTab({.releasedOverSourceTab = false, .baseRevision = session.Revision()})
            .IsOk());
    EXPECT_EQ(session.Revision(), revision);
}

TEST(EditorWorkspaceSession, UtilityTabOverPanelHasNoDockTargets) {
    auto registry = FreezeRegistry();
    auto session = MakeDefaultSceneSession(registry);
    auto geometry = SolveGeometry(session, registry);
    const auto revision = session.Revision();
    ASSERT_TRUE(StartPaneDrag(session, geometry, PaneKey("scene.console")));

    const auto hierarchyGroup =
        FindPaneGroup(session.AcceptedState().layout, PaneKey("scene.hierarchy"));
    ASSERT_TRUE(hierarchyGroup.IsValid());
    ASSERT_TRUE(session
                    .MovePaneTab({.pointer = RectCenter(NodeRect(geometry, hierarchyGroup)),
                                  .acceptedRevision = session.Revision()},
                                 &geometry)
                    .IsOk());

    const auto* feedback = session.Feedback().PaneTabGesture();
    ASSERT_NE(feedback, nullptr);
    EXPECT_TRUE(feedback->dockTargets.empty());
    EXPECT_FALSE(feedback->preview.has_value());
    ASSERT_TRUE(
        session.ReleasePaneTab({.releasedOverSourceTab = false, .baseRevision = session.Revision()})
            .IsOk());
    EXPECT_EQ(session.Revision(), revision);
}

TEST(EditorWorkspaceSession, UtilityGroupOverPanelHasNoDockTargets) {
    auto registry = FreezeRegistry();
    auto session = MakeDefaultSceneSession(registry);
    auto geometry = SolveGeometry(session, registry);
    const auto sourceGroup =
        FindPaneGroup(session.AcceptedState().layout, PaneKey("scene.console"));
    const auto hierarchyGroup =
        FindPaneGroup(session.AcceptedState().layout, PaneKey("scene.hierarchy"));
    ASSERT_TRUE(sourceGroup.IsValid());
    ASSERT_TRUE(hierarchyGroup.IsValid());
    const auto revision = session.Revision();
    const auto press = RectCenter(NodeRect(geometry, sourceGroup));
    ASSERT_TRUE(session
                    .PressPaneGroupDrag({.sourcePaneGroup = sourceGroup,
                                         .pointer = press,
                                         .dragThreshold = 6.0F,
                                         .baseRevision = session.Revision()})
                    .IsOk());
    ASSERT_TRUE(session
                    .MovePaneGroupDrag({.pointer = {.x = press.x + 8.0F, .y = press.y},
                                        .acceptedRevision = session.Revision()},
                                       &geometry)
                    .IsOk());
    ASSERT_TRUE(session
                    .MovePaneGroupDrag({.pointer = RectCenter(NodeRect(geometry, hierarchyGroup)),
                                        .acceptedRevision = session.Revision()},
                                       &geometry)
                    .IsOk());

    const auto* feedback = session.Feedback().PaneGroupDragGesture();
    ASSERT_NE(feedback, nullptr);
    EXPECT_TRUE(feedback->dockTargets.empty());
    EXPECT_FALSE(feedback->preview.has_value());
    ASSERT_TRUE(session.ReleasePaneGroupDrag({.baseRevision = session.Revision()}).IsOk());
    EXPECT_EQ(session.Revision(), revision);
}

TEST(EditorWorkspaceSession, BottomStripGroupDockRemainsStableAtScaledLayout) {
    auto registry = FreezeRegistry();
    auto session = MakeDefaultSceneSession(registry);
    auto geometry = SolveGeometry(session, registry, duct::ui_runtime::UiUserScale::Percent125);
    const auto sourceGroup =
        FindPaneGroup(session.AcceptedState().layout, PaneKey("scene.console"));
    ASSERT_TRUE(sourceGroup.IsValid());
    const auto revision = session.Revision();
    const auto press = RectCenter(NodeRect(geometry, sourceGroup));
    ASSERT_TRUE(session
                    .PressPaneGroupDrag({.sourcePaneGroup = sourceGroup,
                                         .pointer = press,
                                         .dragThreshold = 7.5F,
                                         .baseRevision = revision})
                    .IsOk());
    ASSERT_TRUE(session
                    .MovePaneGroupDrag({.pointer = {.x = press.x + 10.0F, .y = press.y},
                                        .acceptedRevision = revision},
                                       &geometry)
                    .IsOk());
    const auto movedToViewport = session.MovePaneGroupDrag(
        {.pointer = RectCenter(geometry.scopes.viewport), .acceptedRevision = revision}, &geometry);
    ASSERT_TRUE(movedToViewport.IsOk()) << movedToViewport.GetError().Message();

    const auto* feedback = session.Feedback().PaneGroupDragGesture();
    ASSERT_NE(feedback, nullptr);
    const SceneDockTarget viewportLeft{
        SceneDockViewportTarget{.placement = SceneDockPlacement::Left}};
    const SceneDockTarget viewportRight{
        SceneDockViewportTarget{.placement = SceneDockPlacement::Right}};
    EXPECT_NE(FindDockTarget(feedback->dockTargets, viewportLeft), nullptr);
    const auto* rightTarget = FindDockTarget(feedback->dockTargets, viewportRight);
    ASSERT_NE(rightTarget, nullptr);
    const auto targetPoint = RectCenter(rightTarget->hitRect);
    ASSERT_TRUE(
        session.MovePaneGroupDrag({.pointer = targetPoint, .acceptedRevision = revision}, &geometry)
            .IsOk());
    feedback = session.Feedback().PaneGroupDragGesture();
    ASSERT_NE(feedback, nullptr);
    EXPECT_EQ(feedback->highlightedTarget, viewportRight);
    ASSERT_TRUE(feedback->preview.has_value());
    const auto preparedTargets = feedback->dockTargets;
    const auto preparedPreview = *feedback->preview;

    ASSERT_TRUE(
        session.MovePaneGroupDrag({.pointer = targetPoint, .acceptedRevision = revision}, &geometry)
            .IsOk());
    feedback = session.Feedback().PaneGroupDragGesture();
    ASSERT_NE(feedback, nullptr);
    ASSERT_EQ(feedback->dockTargets.size(), preparedTargets.size());
    for (std::size_t index = 0; index < preparedTargets.size(); ++index) {
        EXPECT_EQ(feedback->dockTargets[index].target, preparedTargets[index].target);
        EXPECT_EQ(feedback->dockTargets[index].visibleRect, preparedTargets[index].visibleRect);
        EXPECT_EQ(feedback->dockTargets[index].hitRect, preparedTargets[index].hitRect);
    }
    EXPECT_EQ(feedback->highlightedTarget, viewportRight);
    ASSERT_TRUE(feedback->preview.has_value());
    EXPECT_EQ(feedback->preview->affectedRect, preparedPreview.affectedRect);
    EXPECT_EQ(feedback->preview->incomingRect, preparedPreview.incomingRect);
    EXPECT_EQ(feedback->preview->neighborRects, preparedPreview.neighborRects);
    EXPECT_EQ(feedback->preview->splitterRects, preparedPreview.splitterRects);
    EXPECT_EQ(feedback->preview->splitterAxis, preparedPreview.splitterAxis);
    EXPECT_EQ(session.Revision(), revision);

    ASSERT_TRUE(session.ReleasePaneGroupDrag({.baseRevision = revision}).IsOk());
    EXPECT_EQ(session.Revision(), revision + 1U);
    const auto incoming = FindPaneGroup(session.AcceptedState().layout, PaneKey("scene.console"));
    ASSERT_TRUE(incoming.IsValid());
    const auto committed =
        SolveGeometry(session, registry, duct::ui_runtime::UiUserScale::Percent125);
    EXPECT_EQ(NodeRect(committed, incoming), preparedPreview.incomingRect);
}

TEST(EditorWorkspaceSession, ViewportWithBottomStripOmitsBottom) {
    auto registry = FreezeRegistry();
    auto session = MakeDefaultSceneSession(registry);
    auto geometry = SolveGeometry(session, registry);
    ASSERT_TRUE(session.AcceptedState().anchors.bottomStrip.has_value());
    ASSERT_TRUE(StartPaneDrag(session, geometry, PaneKey("scene.console")));
    ASSERT_TRUE(session
                    .MovePaneTab({.pointer = RectCenter(geometry.scopes.viewport),
                                  .acceptedRevision = session.Revision()},
                                 &geometry)
                    .IsOk());
    const auto* feedback = session.Feedback().PaneTabGesture();
    ASSERT_NE(feedback, nullptr);
    ASSERT_FALSE(feedback->dockTargets.empty());
    EXPECT_FALSE(HasDockPlacement(feedback->dockTargets, SceneDockPlacement::Bottom));
}

TEST(EditorWorkspaceSession, ViewportBottomRecreatesMainWorkAreaStrip) {
    auto registry = FreezeRegistry();
    auto session = MakeDefaultSceneSession(registry);
    ASSERT_TRUE(MoveBottomStripGroupToViewportLeft(session, registry));
    auto geometry = SolveGeometry(session, registry);
    const auto sourceGroup =
        FindPaneGroup(session.AcceptedState().layout, PaneKey("scene.console"));
    ASSERT_TRUE(sourceGroup.IsValid());
    const auto press = RectCenter(NodeRect(geometry, sourceGroup));
    ASSERT_TRUE(session
                    .PressPaneGroupDrag({.sourcePaneGroup = sourceGroup,
                                         .pointer = press,
                                         .dragThreshold = 6.0F,
                                         .baseRevision = session.Revision()})
                    .IsOk());
    ASSERT_TRUE(session
                    .MovePaneGroupDrag({.pointer = {.x = press.x + 8.0F, .y = press.y},
                                        .acceptedRevision = session.Revision()},
                                       &geometry)
                    .IsOk());
    ASSERT_TRUE(session
                    .MovePaneGroupDrag({.pointer = RectCenter(geometry.scopes.viewport),
                                        .acceptedRevision = session.Revision()},
                                       &geometry)
                    .IsOk());
    const auto* feedback = session.Feedback().PaneGroupDragGesture();
    ASSERT_NE(feedback, nullptr);
    const SceneDockTarget viewportBottom{
        SceneDockViewportTarget{.placement = SceneDockPlacement::Bottom}};
    const auto* bottomTarget = FindDockTarget(feedback->dockTargets, viewportBottom);
    ASSERT_NE(bottomTarget, nullptr);
    ASSERT_TRUE(session
                    .MovePaneGroupDrag({.pointer = RectCenter(bottomTarget->hitRect),
                                        .acceptedRevision = session.Revision()},
                                       &geometry)
                    .IsOk());
    feedback = session.Feedback().PaneGroupDragGesture();
    ASSERT_NE(feedback, nullptr);
    ASSERT_TRUE(feedback->preview.has_value());
    ASSERT_TRUE(session.ReleasePaneGroupDrag({.baseRevision = session.Revision()}).IsOk());

    const auto& accepted = session.AcceptedState();
    ASSERT_TRUE(accepted.anchors.bottomStrip.has_value());
    EXPECT_EQ(accepted.anchors.bottomStrip->span, EditorBottomStripSpan{});
    EXPECT_EQ(accepted.anchors.bottomStrip->root,
              FindPaneGroup(accepted.layout, PaneKey("scene.console")));
    EXPECT_TRUE(ValidateEditorWorkspaceAcceptedState(accepted, registry).IsOk());
}
TEST(EditorWorkspaceSession, LeafSplitOmitsUnequalFallbackWithoutExpandableAncestor) {
    EditorPaneRegistry registry;
    const auto output = PaneKey("scene.output_log");
    const auto console = PaneKey("scene.console");
    struct PaneRegistration {
        EditorPaneStableKey key;
        float usableWidth = 180.0F;
        float idealWidth = 260.0F;
    };
    const std::array registrations{
        PaneRegistration{.key = console, .usableWidth = 300.0F, .idealWidth = 320.0F},
        PaneRegistration{.key = output, .usableWidth = 400.0F, .idealWidth = 400.0F},
    };
    for (const auto& registration : registrations) {
        auto registered = registry.RegisterPane({
            .stableKey = registration.key,
            .title = "Pane",
            .icon = duct::ui_theme::EditorIconRole::EditorPanel,
            .category = EditorPaneCategory::Utility,
            .capabilities = EditorPaneCapabilities::Close | EditorPaneCapabilities::Tab |
                            EditorPaneCapabilities::Split | EditorPaneCapabilities::Float,
            .sizeContract =
                {
                    .ideal = {.width = registration.idealWidth, .height = 300.0F},
                    .usableMinimum = {.width = registration.usableWidth, .height = 160.0F},
                    .emergencyMinimum = {.width = 140.0F, .height = 100.0F},
                },
            .provider = std::make_unique<SessionPaneProvider>(),
        });
        ASSERT_TRUE(registered.IsOk()) << registered.GetError().Message();
    }
    auto frozen = std::move(registry.Freeze()).Unwrap();
    EditorWorkspaceNodeArena nodes;
    const auto viewport = AddNode(nodes, EditorWorkspaceViewportLeaf{});
    const auto utilityGroup =
        AddNode(nodes, EditorWorkspacePaneGroup{.tabs = {output, console}, .activePane = output});
    const auto root = AddNode(nodes, EditorWorkspaceBinarySplit{
                                         .axis = EditorWorkspaceSplitAxis::TopBottom,
                                         .first = viewport,
                                         .second = utilityGroup,
                                         .ratio = 0.45F,
                                     });
    auto created = EditorWorkspaceSession::Create(
        {
            .layout = {.primaryRoot = root, .nodes = std::move(nodes)},
            .anchors = {.viewportLeaf = viewport,
                        .mainWorkAreaRoot = viewport,
                        .bottomStrip = SceneWorkspaceBottomStrip{.root = utilityGroup}},
            .toolStation = {.placement = EditorWorkspaceDockedToolStationPlacement{},
                            .visible = false},
        },
        frozen);
    ASSERT_TRUE(created.IsOk()) << created.GetError().Message();
    auto session = std::move(created).Unwrap();
    auto geometry =
        SolveGeometry(session, frozen, duct::ui_runtime::UiUserScale::Percent100,
                      EditorWorkspaceSizeTier::UsableMinimum, {.width = 720.0F, .height = 700.0F});
    const auto groupRect = NodeRect(geometry, utilityGroup);
    const float available = groupRect.width - geometry.splitterThickness;
    ASSERT_GE(available, 300.0F + 400.0F);
    ASSERT_LT(available, 2.0F * 400.0F);
    const auto hit = DockTargetHitPoint(geometry, utilityGroup, SceneDockPlacement::Left);
    ASSERT_TRUE(session
                    .PressPaneTab({.pane = console,
                                   .sourcePaneGroup = utilityGroup,
                                   .pointer = {.x = hit.x + 8.0F, .y = hit.y},
                                   .dragThreshold = 6.0F,
                                   .baseRevision = 0U})
                    .IsOk());
    ASSERT_TRUE(session.MovePaneTab({.pointer = hit, .acceptedRevision = 0U}, &geometry).IsOk());
    ASSERT_FALSE(session.Feedback().PaneTabGesture()->preview.has_value());
}

TEST(EditorWorkspaceSession, LeafSplitExpandsNearestSiblingAndCommitsEqualColumns) {
    EditorPaneRegistry registry;
    const auto output = PaneKey("scene.output_log");
    const auto console = PaneKey("scene.console");
    const std::array panes{
        std::pair{console,
                  EditorWorkspaceSizeContract{
                      .ideal = {.width = 420.0F, .height = 300.0F},
                      .usableMinimum = {.width = 280.0F, .height = 160.0F},
                      .emergencyMinimum = {.width = 140.0F, .height = 100.0F},
                  }},
        std::pair{output,
                  EditorWorkspaceSizeContract{
                      .ideal = {.width = 520.0F, .height = 300.0F},
                      .usableMinimum = {.width = 360.0F, .height = 160.0F},
                      .emergencyMinimum = {.width = 140.0F, .height = 100.0F},
                  }},
    };
    for (const auto& [key, sizeContract] : panes) {
        auto registered = registry.RegisterPane({
            .stableKey = key,
            .title = "Pane",
            .icon = duct::ui_theme::EditorIconRole::EditorPanel,
            .category = EditorPaneCategory::Utility,
            .capabilities = EditorPaneCapabilities::Close | EditorPaneCapabilities::Tab |
                            EditorPaneCapabilities::Split | EditorPaneCapabilities::Float,
            .sizeContract = sizeContract,
            .provider = std::make_unique<SessionPaneProvider>(),
        });
        ASSERT_TRUE(registered.IsOk()) << registered.GetError().Message();
    }
    auto frozen = std::move(registry.Freeze()).Unwrap();

    EditorWorkspaceNodeArena nodes;
    const auto utilityGroup =
        AddNode(nodes, EditorWorkspacePaneGroup{.tabs = {output, console}, .activePane = output});
    const auto viewport = AddNode(nodes, EditorWorkspaceViewportLeaf{});
    const auto root = AddNode(nodes, EditorWorkspaceBinarySplit{
                                         .axis = EditorWorkspaceSplitAxis::LeftRight,
                                         .first = utilityGroup,
                                         .second = viewport,
                                         .ratio = 0.45F,
                                     });
    auto created = EditorWorkspaceSession::Create(
        {
            .layout = {.primaryRoot = root, .nodes = std::move(nodes)},
            .anchors = {.viewportLeaf = viewport, .mainWorkAreaRoot = viewport},
            .toolStation = {.placement = EditorWorkspaceDockedToolStationPlacement{},
                            .visible = false},
        },
        frozen);
    ASSERT_TRUE(created.IsOk()) << created.GetError().Message();
    auto session = std::move(created).Unwrap();
    auto geometry =
        SolveGeometry(session, frozen, duct::ui_runtime::UiUserScale::Percent100,
                      EditorWorkspaceSizeTier::UsableMinimum, {.width = 1100.0F, .height = 700.0F});
    const auto initialUtilityRect = NodeRect(geometry, utilityGroup);
    const float equalSplitWidth = 2.0F * 360.0F + geometry.splitterThickness;
    ASSERT_LT(initialUtilityRect.width, equalSplitWidth);

    const auto hit = DockTargetHitPoint(geometry, utilityGroup, SceneDockPlacement::Left);
    ASSERT_TRUE(session
                    .PressPaneTab({.pane = console,
                                   .sourcePaneGroup = utilityGroup,
                                   .pointer = {.x = hit.x + 8.0F, .y = hit.y},
                                   .dragThreshold = 6.0F,
                                   .baseRevision = session.Revision()})
                    .IsOk());
    ASSERT_TRUE(
        session.MovePaneTab({.pointer = hit, .acceptedRevision = session.Revision()}, &geometry)
            .IsOk());

    const auto* feedback = session.Feedback().PaneTabGesture();
    ASSERT_NE(feedback, nullptr);
    ASSERT_TRUE(feedback->preview.has_value());
    ASSERT_FALSE(feedback->preview->neighborRects.empty());
    EXPECT_GT(feedback->preview->affectedRect.width, initialUtilityRect.width);
    EXPECT_NEAR(feedback->preview->incomingRect.width,
                feedback->preview->neighborRects.front().width, 0.01F);
    const auto previewIncoming = feedback->preview->incomingRect;

    ASSERT_TRUE(session.ReleasePaneTab({.baseRevision = session.Revision()}).IsOk());
    const auto committed =
        SolveGeometry(session, frozen, duct::ui_runtime::UiUserScale::Percent100,
                      EditorWorkspaceSizeTier::UsableMinimum, {.width = 1100.0F, .height = 700.0F});
    const auto incoming = FindPaneGroup(session.AcceptedState().layout, console);
    const auto remaining = FindPaneGroup(session.AcceptedState().layout, output);
    ASSERT_TRUE(incoming.IsValid());
    ASSERT_TRUE(remaining.IsValid());
    EXPECT_EQ(NodeRect(committed, incoming), previewIncoming);
    EXPECT_NEAR(NodeRect(committed, incoming).width, NodeRect(committed, remaining).width, 0.01F);

    const auto* rootSplit = std::get_if<EditorWorkspaceBinarySplit>(
        &session.AcceptedState().layout.nodes.Nodes()[root.Value() - 1U].content);
    ASSERT_NE(rootSplit, nullptr);
    EXPECT_GT(rootSplit->ratio, 0.45F);
}

TEST(EditorWorkspaceSession, LeafSplitPersistsAlignedAncestorChainForEqualColumns) {
    EditorPaneRegistry registry;
    const auto console = PaneKey("scene.console");
    const auto output = PaneKey("scene.output_log");
    const auto side = PaneKey("scene.side_panel");
    struct PaneRegistration {
        EditorPaneStableKey key;
        EditorPaneCategory category = EditorPaneCategory::Utility;
        float usableWidth = 280.0F;
    };
    const std::array registrations{
        PaneRegistration{.key = console},
        PaneRegistration{.key = output, .usableWidth = 360.0F},
        PaneRegistration{.key = side, .category = EditorPaneCategory::Panel},
    };
    for (const auto& registration : registrations) {
        auto registered = registry.RegisterPane({
            .stableKey = registration.key,
            .title = "Pane",
            .icon = duct::ui_theme::EditorIconRole::EditorPanel,
            .category = registration.category,
            .capabilities = EditorPaneCapabilities::Close | EditorPaneCapabilities::Tab |
                            EditorPaneCapabilities::Split | EditorPaneCapabilities::Float,
            .sizeContract =
                {
                    .ideal = {.width = 420.0F, .height = 300.0F},
                    .usableMinimum = {.width = registration.usableWidth, .height = 160.0F},
                    .emergencyMinimum = {.width = 140.0F, .height = 100.0F},
                },
            .provider = std::make_unique<SessionPaneProvider>(),
        });
        ASSERT_TRUE(registered.IsOk()) << registered.GetError().Message();
    }
    auto frozen = std::move(registry.Freeze()).Unwrap();

    EditorWorkspaceNodeArena nodes;
    const auto viewport = AddNode(nodes, EditorWorkspaceViewportLeaf{});
    const auto utilityGroup =
        AddNode(nodes, EditorWorkspacePaneGroup{.tabs = {output, console}, .activePane = output});
    const auto sideGroup =
        AddNode(nodes, EditorWorkspacePaneGroup{.tabs = {side}, .activePane = side});
    const auto content = AddNode(nodes, EditorWorkspaceBinarySplit{
                                            .axis = EditorWorkspaceSplitAxis::LeftRight,
                                            .first = viewport,
                                            .second = utilityGroup,
                                            .ratio = 0.40F,
                                        });
    const auto root = AddNode(nodes, EditorWorkspaceBinarySplit{
                                         .axis = EditorWorkspaceSplitAxis::LeftRight,
                                         .first = content,
                                         .second = sideGroup,
                                         .ratio = 0.60F,
                                     });
    auto created = EditorWorkspaceSession::Create(
        {
            .layout = {.primaryRoot = root, .nodes = std::move(nodes)},
            .anchors = {.viewportLeaf = viewport, .mainWorkAreaRoot = root},
            .toolStation = {.placement = EditorWorkspaceDockedToolStationPlacement{},
                            .visible = false},
        },
        frozen);
    ASSERT_TRUE(created.IsOk()) << created.GetError().Message();
    auto session = std::move(created).Unwrap();
    auto geometry =
        SolveGeometry(session, frozen, duct::ui_runtime::UiUserScale::Percent100,
                      EditorWorkspaceSizeTier::UsableMinimum, {.width = 1700.0F, .height = 700.0F});
    const auto initialUtilityRect = NodeRect(geometry, utilityGroup);
    ASSERT_LT(initialUtilityRect.width, 2.0F * 360.0F + geometry.splitterThickness);

    const auto hit = DockTargetHitPoint(geometry, utilityGroup, SceneDockPlacement::Left);
    ASSERT_TRUE(session
                    .PressPaneTab({.pane = console,
                                   .sourcePaneGroup = utilityGroup,
                                   .pointer = {.x = hit.x + 8.0F, .y = hit.y},
                                   .dragThreshold = 6.0F,
                                   .baseRevision = session.Revision()})
                    .IsOk());
    ASSERT_TRUE(
        session.MovePaneTab({.pointer = hit, .acceptedRevision = session.Revision()}, &geometry)
            .IsOk());
    const auto* feedback = session.Feedback().PaneTabGesture();
    ASSERT_NE(feedback, nullptr);
    ASSERT_TRUE(feedback->preview.has_value());
    const auto previewIncoming = feedback->preview->incomingRect;

    ASSERT_TRUE(session.ReleasePaneTab({.baseRevision = session.Revision()}).IsOk());
    const auto committed =
        SolveGeometry(session, frozen, duct::ui_runtime::UiUserScale::Percent100,
                      EditorWorkspaceSizeTier::UsableMinimum, {.width = 1700.0F, .height = 700.0F});
    const auto incoming = FindPaneGroup(session.AcceptedState().layout, console);
    const auto remaining = FindPaneGroup(session.AcceptedState().layout, output);
    ASSERT_TRUE(incoming.IsValid());
    ASSERT_TRUE(remaining.IsValid());
    EXPECT_EQ(NodeRect(committed, incoming), previewIncoming);
    EXPECT_NEAR(NodeRect(committed, incoming).width, NodeRect(committed, remaining).width, 0.01F);
}

} // namespace
