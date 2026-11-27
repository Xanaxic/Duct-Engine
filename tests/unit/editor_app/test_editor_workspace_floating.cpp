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

TEST(EditorWorkspaceSession, FloatingPaneRecoveryRoundTrips) {
    const auto plugin = PaneKey("test.plugin.panel");
    auto registry = MakePaneRegistry({
        {.key = "test.scene.hierarchy", .category = PaneCategory::Panel},
        {.key = "test.scene.inspector", .category = PaneCategory::Panel},
        {.key = "test.scene.asset_browser", .category = PaneCategory::Utility},
        {.key = "test.scene.console", .category = PaneCategory::Utility},
        {.key = "test.scene.output", .category = PaneCategory::Utility},
        {.key = plugin.value,
         .category = PaneCategory::Panel,
         .capabilities = PaneCapabilities::Close | PaneCapabilities::Tab | PaneCapabilities::Split |
                         PaneCapabilities::Float},
    });
    auto state = BuildDefaultWorkspace(registry);
    const auto floating =
        AddNode(state.layout.nodes,
                ::duct::editor::workspace::PaneGroup{.tabs = {plugin}, .activePane = plugin});
    state.layout.floatingRoots.push_back(
        {.root = floating,
         .logicalRect = {.x = 80.0F, .y = 80.0F, .width = 320.0F, .height = 280.0F}});
    auto geometry = SolveGeometry(state, registry);
    ASSERT_TRUE(geometry.IsOk());
    auto sessionResult = ::duct::editor::workspace::Session::Create(std::move(state), registry);
    ASSERT_TRUE(sessionResult.IsOk());
    auto session = std::move(sessionResult).Unwrap();

    ASSERT_TRUE(session
                    .ClosePane({.pane = plugin, .baseRevision = 0, .geometryGeneration = 1},
                               geometry.Unwrap())
                    .IsOk());
    EXPECT_TRUE(session.AcceptedState().layout.floatingRoots.empty());
    ASSERT_EQ(session.AcceptedState().hidden.floatingGroups.size(), 1U);

    geometry = SolveGeometry(session.AcceptedState(), registry);
    ASSERT_TRUE(geometry.IsOk());
    const auto shown =
        session.ShowPane({.pane = plugin, .baseRevision = 1, .geometryGeneration = 2},
                         geometry.Unwrap(), ScenePaneKeys());
    ASSERT_TRUE(shown.IsOk()) << shown.GetError().Message();
    EXPECT_TRUE(session.AcceptedState().hidden.floatingGroups.empty());
    ASSERT_EQ(session.AcceptedState().layout.floatingRoots.size(), 1U);
    EXPECT_TRUE(FindPaneGroupContaining(session.AcceptedState().layout, plugin).has_value());
}

TEST(EditorWorkspaceSession, NativeFloatingCloseRecoversItsSplitTreeProgressively) {
    const auto firstPane = PaneKey("test.plugin.first");
    const auto secondPane = PaneKey("test.plugin.second");
    const auto floating = PaneCapabilities::Close | PaneCapabilities::Tab |
                          PaneCapabilities::Split | PaneCapabilities::Float;
    auto registry = MakePaneRegistry({
        {.key = firstPane.value, .category = PaneCategory::Panel, .capabilities = floating},
        {.key = secondPane.value, .category = PaneCategory::Panel, .capabilities = floating},
    });
    ::duct::editor::workspace::AcceptedState state;
    state.anchors.viewportLeaf =
        AddNode(state.layout.nodes, ::duct::editor::workspace::ViewportLeaf{});
    state.anchors.mainWorkAreaRoot = state.anchors.viewportLeaf;
    state.anchors.leftSideRememberedWidth = 300.0F;
    state.anchors.rightSideRememberedWidth = 360.0F;
    state.anchors.bottomStrip.rememberedHeight = 220.0F;
    const auto firstGroup =
        AddNode(state.layout.nodes,
                ::duct::editor::workspace::PaneGroup{.tabs = {firstPane}, .activePane = firstPane});
    const auto secondGroup =
        AddNode(state.layout.nodes, ::duct::editor::workspace::PaneGroup{.tabs = {secondPane},
                                                                         .activePane = secondPane});
    const auto floatingRoot =
        AddNode(state.layout.nodes, ::duct::editor::workspace::BinarySplit{
                                        .axis = ::duct::editor::workspace::SplitAxis::LeftRight,
                                        .first = firstGroup,
                                        .second = secondGroup,
                                        .ratio = 0.4F});
    state.layout.floatingRoots = {
        {.root = floatingRoot,
         .logicalRect = {.x = 240.0F, .y = 180.0F, .width = 720.0F, .height = 420.0F}},
    };
    auto sessionResult = ::duct::editor::workspace::Session::Create(std::move(state), registry);
    ASSERT_TRUE(sessionResult.IsOk()) << sessionResult.GetError().Message();
    auto session = std::move(sessionResult).Unwrap();
    const auto window = session.AcceptedState().layout.floatingRoots.front().windowId;

    ASSERT_TRUE(session.CloseFloatingWindow({.window = window, .baseRevision = 0}).IsOk());
    ASSERT_TRUE(session.AcceptedState().layout.floatingRoots.empty());
    ASSERT_EQ(session.AcceptedState().hidden.panes.size(), 2U);
    ASSERT_EQ(session.AcceptedState().hidden.floatingGroups.size(), 1U);

    auto geometry = SolveGeometry(session.AcceptedState(), registry);
    ASSERT_TRUE(geometry.IsOk()) << geometry.GetError().Message();
    ASSERT_TRUE(session
                    .ShowPane({.pane = firstPane, .baseRevision = 1, .geometryGeneration = 1},
                              geometry.Unwrap(), ScenePaneKeys())
                    .IsOk());
    ASSERT_EQ(session.AcceptedState().layout.floatingRoots.size(), 1U);
    const auto recoveredWindow = session.AcceptedState().layout.floatingRoots.front().windowId;
    EXPECT_TRUE(recoveredWindow.IsValid());
    EXPECT_TRUE(FindPaneGroupContaining(session.AcceptedState().layout, firstPane).has_value());
    EXPECT_FALSE(FindPaneGroupContaining(session.AcceptedState().layout, secondPane).has_value());

    geometry = SolveGeometry(session.AcceptedState(), registry);
    ASSERT_TRUE(geometry.IsOk()) << geometry.GetError().Message();
    ASSERT_TRUE(session
                    .ShowPane({.pane = secondPane, .baseRevision = 2, .geometryGeneration = 2},
                              geometry.Unwrap(), ScenePaneKeys())
                    .IsOk());

    ASSERT_TRUE(session.AcceptedState().hidden.panes.empty());
    ASSERT_TRUE(session.AcceptedState().hidden.floatingGroups.empty());
    ASSERT_EQ(session.AcceptedState().layout.floatingRoots.size(), 1U);
    EXPECT_EQ(session.AcceptedState().layout.floatingRoots.front().windowId, recoveredWindow);
    const auto rootId = session.AcceptedState().layout.floatingRoots.front().root;
    const auto rootNode = std::ranges::find(session.AcceptedState().layout.nodes.Nodes(), rootId,
                                            &::duct::editor::workspace::Node::id);
    ASSERT_NE(rootNode, session.AcceptedState().layout.nodes.Nodes().end());
    const auto* split = std::get_if<::duct::editor::workspace::BinarySplit>(&rootNode->content);
    ASSERT_NE(split, nullptr);
    EXPECT_EQ(split->axis, ::duct::editor::workspace::SplitAxis::LeftRight);
    EXPECT_FLOAT_EQ(split->ratio, 0.4F);
    EXPECT_NE(FindPaneGroupContaining(session.AcceptedState().layout, firstPane),
              FindPaneGroupContaining(session.AcceptedState().layout, secondPane));
}

TEST(EditorWorkspaceSession, FloatingWindowPlacementsUpdateAtomicallyAndPersistOnlyRealChanges) {
    const auto firstPane = PaneKey("test.plugin.first");
    const auto secondPane = PaneKey("test.plugin.second");
    auto registry = MakePaneRegistry({
        {.key = firstPane.value, .category = PaneCategory::Panel},
        {.key = secondPane.value, .category = PaneCategory::Panel},
    });
    ::duct::editor::workspace::AcceptedState state;
    state.anchors.viewportLeaf =
        AddNode(state.layout.nodes, ::duct::editor::workspace::ViewportLeaf{});
    state.anchors.mainWorkAreaRoot = state.anchors.viewportLeaf;
    state.anchors.leftSideRememberedWidth = 300.0F;
    state.anchors.rightSideRememberedWidth = 360.0F;
    state.anchors.bottomStrip.rememberedHeight = 220.0F;
    const auto firstRoot =
        AddNode(state.layout.nodes,
                ::duct::editor::workspace::PaneGroup{.tabs = {firstPane}, .activePane = firstPane});
    const auto secondRoot =
        AddNode(state.layout.nodes, ::duct::editor::workspace::PaneGroup{.tabs = {secondPane},
                                                                         .activePane = secondPane});
    state.layout.floatingRoots = {
        {.root = firstRoot,
         .logicalRect = {.x = 80.0F, .y = 90.0F, .width = 320.0F, .height = 280.0F}},
        {.root = secondRoot,
         .logicalRect = {.x = 440.0F, .y = 120.0F, .width = 360.0F, .height = 300.0F}},
    };
    auto sessionResult = ::duct::editor::workspace::Session::Create(std::move(state), registry);
    ASSERT_TRUE(sessionResult.IsOk()) << sessionResult.GetError().Message();
    auto session = std::move(sessionResult).Unwrap();
    const auto firstWindow = session.AcceptedState().layout.floatingRoots[0].windowId;
    const auto secondWindow = session.AcceptedState().layout.floatingRoots[1].windowId;
    const std::array placements{
        ::duct::editor::workspace::FloatingWindowPlacement{
            .window = firstWindow,
            .logicalRect = {.x = 150.0F, .y = 160.0F, .width = 500.0F, .height = 380.0F}},
        ::duct::editor::workspace::FloatingWindowPlacement{
            .window = secondWindow,
            .logicalRect = {.x = 720.0F, .y = 180.0F, .width = 420.0F, .height = 340.0F}},
    };

    ASSERT_TRUE(session.UpdateFloatingWindowPlacements(placements).IsOk());
    EXPECT_EQ(session.Revision(), 1U);
    EXPECT_TRUE(session.PersistenceDirty());
    ExpectSameRect(session.AcceptedState().layout.floatingRoots[0].logicalRect,
                   placements[0].logicalRect);
    ExpectSameRect(session.AcceptedState().layout.floatingRoots[1].logicalRect,
                   placements[1].logicalRect);

    ASSERT_TRUE(session.UpdateFloatingWindowPlacements(placements).IsOk());
    EXPECT_EQ(session.Revision(), 1U);
    const std::array duplicated{placements[0], placements[0]};
    const auto invalid = session.UpdateFloatingWindowPlacements(duplicated);
    ASSERT_TRUE(invalid.IsErr());
    EXPECT_EQ(session.Revision(), 1U);
}

TEST(EditorWorkspaceSession, FloatingTabRedocksThroughThePrimaryPaneTarget) {
    const auto keys = ScenePaneKeys();
    const auto floating = PaneCapabilities::Close | PaneCapabilities::Tab |
                          PaneCapabilities::Split | PaneCapabilities::Float;
    auto registry = MakePaneRegistry({
        {.key = keys.hierarchy.value, .category = PaneCategory::Panel},
        {.key = keys.inspector.value, .category = PaneCategory::Panel},
        {.key = keys.assetBrowser.value,
         .category = PaneCategory::Utility,
         .capabilities = floating},
        {.key = keys.console.value, .category = PaneCategory::Utility, .capabilities = floating},
        {.key = keys.output.value, .category = PaneCategory::Utility, .capabilities = floating},
    });
    auto state = BuildUtilityWorkspace();
    auto geometry = SolveGeometry(state, registry);
    ASSERT_TRUE(geometry.IsOk()) << geometry.GetError().Message();
    const auto source = *state.anchors.bottomStrip.root;
    auto sessionResult = ::duct::editor::workspace::Session::Create(std::move(state), registry);
    ASSERT_TRUE(sessionResult.IsOk()) << sessionResult.GetError().Message();
    auto session = std::move(sessionResult).Unwrap();

    ASSERT_TRUE(session
                    .PressPaneTab({.pane = ScenePaneKeys().console,
                                   .sourcePaneGroup = source,
                                   .pointer = Center(NodeRect(geometry.Unwrap(), source)),
                                   .dragThreshold = 1.0F,
                                   .baseRevision = 0})
                    .IsOk());
    const ::duct::editor::workspace::LogicalPoint outside{.x = 1750.0F, .y = 220.0F};
    ASSERT_TRUE(session
                    .MovePaneTab({.pointer = outside,
                                  .pointerHost = ::duct::editor::workspace::HostId::Outside(),
                                  .acceptedRevision = 0},
                                 &geometry.Unwrap())
                    .IsOk());
    ASSERT_TRUE(session
                    .ReleasePaneTab({.pointer = outside,
                                     .pointerHost = ::duct::editor::workspace::HostId::Outside(),
                                     .baseRevision = 0},
                                    &geometry.Unwrap())
                    .IsOk());

    ASSERT_EQ(session.AcceptedState().layout.floatingRoots.size(), 1U);
    EXPECT_TRUE(session.AcceptedState().layout.floatingRoots.front().windowId.IsValid());
    EXPECT_NE(
        FindPaneGroupContaining(session.AcceptedState().layout, ScenePaneKeys().console),
        FindPaneGroupContaining(session.AcceptedState().layout, ScenePaneKeys().assetBrowser));

    auto detachedGeometry = SolveGeometry(session.AcceptedState(), registry);
    ASSERT_TRUE(detachedGeometry.IsOk()) << detachedGeometry.GetError().Message();
    const auto sourceGroup =
        FindPaneGroupContaining(session.AcceptedState().layout, ScenePaneKeys().console);
    const auto destinationGroup =
        FindPaneGroupContaining(session.AcceptedState().layout, ScenePaneKeys().assetBrowser);
    ASSERT_TRUE(sourceGroup.has_value());
    ASSERT_TRUE(destinationGroup.has_value());
    const auto destination =
        PaneTargetPoint(detachedGeometry.Unwrap(), *destinationGroup, SceneDockPlacement::Tab);
    ASSERT_TRUE(
        session
            .PressPaneTab({.pane = ScenePaneKeys().console,
                           .sourcePaneGroup = *sourceGroup,
                           .pointer = Center(NodeRect(detachedGeometry.Unwrap(), *sourceGroup)),
                           .dragThreshold = 1.0F,
                           .baseRevision = 1})
            .IsOk());
    ASSERT_TRUE(session
                    .MovePaneTab({.pointer = destination,
                                  .pointerHost = ::duct::editor::workspace::HostId::Primary(),
                                  .acceptedRevision = 1},
                                 &detachedGeometry.Unwrap())
                    .IsOk());
    ASSERT_TRUE(session
                    .ReleasePaneTab({.pointer = destination,
                                     .pointerHost = ::duct::editor::workspace::HostId::Primary(),
                                     .baseRevision = 1},
                                    &detachedGeometry.Unwrap())
                    .IsOk());
    EXPECT_TRUE(session.AcceptedState().layout.floatingRoots.empty());
    EXPECT_EQ(
        FindPaneGroupContaining(session.AcceptedState().layout, ScenePaneKeys().console),
        FindPaneGroupContaining(session.AcceptedState().layout, ScenePaneKeys().assetBrowser));
}

TEST(EditorWorkspaceSession, FloatingGroupRedocksThroughThePrimaryViewportTarget) {
    const auto keys = ScenePaneKeys();
    const auto floating = PaneCapabilities::Close | PaneCapabilities::Tab |
                          PaneCapabilities::Split | PaneCapabilities::Float;
    auto registry = MakePaneRegistry({
        {.key = keys.hierarchy.value, .category = PaneCategory::Panel},
        {.key = keys.inspector.value, .category = PaneCategory::Panel},
        {.key = keys.assetBrowser.value,
         .category = PaneCategory::Utility,
         .capabilities = floating},
        {.key = keys.console.value, .category = PaneCategory::Utility, .capabilities = floating},
        {.key = keys.output.value, .category = PaneCategory::Utility, .capabilities = floating},
    });
    auto state = BuildUtilityWorkspace();
    auto geometry = SolveGeometry(state, registry);
    ASSERT_TRUE(geometry.IsOk()) << geometry.GetError().Message();
    const auto source = *state.anchors.bottomStrip.root;
    auto sessionResult = ::duct::editor::workspace::Session::Create(std::move(state), registry);
    ASSERT_TRUE(sessionResult.IsOk()) << sessionResult.GetError().Message();
    auto session = std::move(sessionResult).Unwrap();

    ASSERT_TRUE(session
                    .PressPaneGroupDrag({.sourcePaneGroup = source,
                                         .pointer = Center(NodeRect(geometry.Unwrap(), source)),
                                         .dragThreshold = 1.0F,
                                         .baseRevision = 0})
                    .IsOk());
    const ::duct::editor::workspace::LogicalPoint outside{.x = 1700.0F, .y = 320.0F};
    ASSERT_TRUE(session
                    .MovePaneGroupDrag({.pointer = outside,
                                        .pointerHost = ::duct::editor::workspace::HostId::Outside(),
                                        .acceptedRevision = 0},
                                       &geometry.Unwrap())
                    .IsOk());
    ASSERT_TRUE(
        session
            .ReleasePaneGroupDrag({.pointer = outside,
                                   .pointerHost = ::duct::editor::workspace::HostId::Outside(),
                                   .baseRevision = 0},
                                  &geometry.Unwrap())
            .IsOk());
    ASSERT_EQ(session.AcceptedState().layout.floatingRoots.size(), 1U);

    auto detachedGeometry = SolveGeometry(session.AcceptedState(), registry);
    ASSERT_TRUE(detachedGeometry.IsOk()) << detachedGeometry.GetError().Message();
    const auto floatingRoot = session.AcceptedState().layout.floatingRoots.front().root;
    const auto destination =
        EdgeTargetPoint(detachedGeometry.Unwrap(), SceneDockScope::Local, SceneDockEdge::Left);
    ASSERT_TRUE(session
                    .PressPaneGroupDrag(
                        {.sourcePaneGroup = floatingRoot,
                         .pointer = Center(NodeRect(detachedGeometry.Unwrap(), floatingRoot)),
                         .dragThreshold = 1.0F,
                         .baseRevision = 1})
                    .IsOk());
    const auto move =
        session.MovePaneGroupDrag({.pointer = destination,
                                   .pointerHost = ::duct::editor::workspace::HostId::Primary(),
                                   .acceptedRevision = 1},
                                  &detachedGeometry.Unwrap());
    ASSERT_TRUE(move.IsOk()) << move.GetError().Message();
    ASSERT_TRUE(
        session
            .ReleasePaneGroupDrag({.pointer = destination,
                                   .pointerHost = ::duct::editor::workspace::HostId::Primary(),
                                   .baseRevision = 1},
                                  &detachedGeometry.Unwrap())
            .IsOk());

    EXPECT_TRUE(session.AcceptedState().layout.floatingRoots.empty());
    EXPECT_FALSE(session.AcceptedState().anchors.bottomStrip.root.has_value());
    EXPECT_NE(session.AcceptedState().anchors.mainWorkAreaRoot,
              session.AcceptedState().anchors.viewportLeaf);
}

TEST(EditorWorkspaceSession, CompactFloatingGroupUsesPostMoveMinimumsAndGrowsOnlyOnCommit) {
    namespace ws = duct::editor::workspace;
    const auto staying = PaneKey("test.hierarchy");
    const auto moving = PaneKey("test.inspector");
    const auto capabilities = PaneCapabilities::Close | PaneCapabilities::Tab |
                              PaneCapabilities::Split | PaneCapabilities::Float;
    auto registry = MakePaneRegistry({
        {.key = staying.value,
         .capabilities = capabilities,
         .sizeContract = {.ideal = {320, 320},
                          .usableMinimum = {240, 180},
                          .emergencyMinimum = {180, 100}}},
        {.key = moving.value,
         .capabilities = capabilities,
         .sizeContract = {.ideal = {340, 480},
                          .usableMinimum = {280, 260},
                          .emergencyMinimum = {220, 140}}},
    });
    for (const auto placement : {SceneDockPlacement::Left, SceneDockPlacement::Right,
                                 SceneDockPlacement::Top, SceneDockPlacement::Bottom}) {
        for (const bool commit : {false, true}) {
            SCOPED_TRACE(static_cast<int>(placement));
            SCOPED_TRACE(commit);
            const ws::LogicalRect original{.x = 1700, .y = 100, .width = 340, .height = 446};
            auto state =
                BuildFloatingWorkspace({.tabs = {staying, moving}, .activePane = moving}, original);
            const auto group = state.layout.floatingRoots.front().root;
            auto created = ws::Session::Create(std::move(state), registry);
            ASSERT_TRUE(created.IsOk()) << created.GetError().Message();
            auto session = std::move(created).Unwrap();
            const auto window = session.AcceptedState().layout.floatingRoots.front().windowId;
            auto geometry = SolveGeometry(session.AcceptedState(), registry);
            ASSERT_TRUE(geometry.IsOk()) << geometry.GetError().Message();
            geometry.Unwrap().floatingHosts.front().contentWorkArea =
                ws::LogicalRect{.x = 0, .y = 28, .width = 2040, .height = 1052};
            const auto pointer = PaneTargetPoint(geometry.Unwrap(), group, placement);
            ASSERT_TRUE(session
                            .PressPaneTab({.pane = moving,
                                           .sourcePaneGroup = group,
                                           .pointer = Center(original),
                                           .dragThreshold = 1,
                                           .baseRevision = 0})
                            .IsOk());
            ASSERT_TRUE(session
                            .MovePaneTab({.pointer = pointer,
                                          .pointerHost = ws::HostId::Floating(window),
                                          .acceptedRevision = 0},
                                         &geometry.Unwrap())
                            .IsOk());
            const auto* feedback = session.Feedback().PaneTabGesture();
            ASSERT_NE(feedback, nullptr);
            ASSERT_TRUE(feedback->highlightedTarget.has_value());
            ASSERT_TRUE(feedback->preview.has_value());
            const auto preview = *feedback->preview;
            EXPECT_EQ(session.AcceptedState().layout.floatingRoots.front().logicalRect, original);
            if (!commit) {
                session.CancelWorkspaceGesture();
                EXPECT_EQ(session.Revision(), 0U);
                EXPECT_EQ(session.AcceptedState().layout.floatingRoots.front().logicalRect,
                          original);
                continue;
            }
            ASSERT_TRUE(session
                            .ReleasePaneTab({.pointer = pointer,
                                             .pointerHost = ws::HostId::Floating(window),
                                             .baseRevision = 0},
                                            &geometry.Unwrap())
                            .IsOk());
            const auto& accepted = session.AcceptedState();
            const auto solved = SolveGeometry(accepted, registry);
            ASSERT_TRUE(solved.IsOk()) << solved.GetError().Message();
            const auto incoming = FindPaneGroupContaining(accepted.layout, moving);
            ASSERT_TRUE(incoming.has_value());
            EXPECT_EQ(NodeRect(solved.Unwrap(), *incoming), preview.incomingRect);
            const bool horizontal =
                placement == SceneDockPlacement::Left || placement == SceneDockPlacement::Right;
            const auto& rect = accepted.layout.floatingRoots.front().logicalRect;
            EXPECT_FLOAT_EQ(rect.width, horizontal ? 404.0F : 340.0F);
            EXPECT_FLOAT_EQ(rect.height, 446.0F);
            EXPECT_LE(rect.x + rect.width, 2040.0F);
            EXPECT_EQ(solved.Unwrap().sizeTier, ws::SizeTier::UsableMinimum);
            const auto* node = ws::FindNodeGeometry(solved.Unwrap(), *incoming);
            EXPECT_EQ(node->sizeTier,
                      horizontal ? ws::SizeTier::EmergencyMinimum : ws::SizeTier::UsableMinimum);
        }
    }
}

TEST(EditorWorkspaceSession, FloatingSplitRequiresEnoughMonitorSpaceAndNeverGrowsOnHover) {
    namespace ws = duct::editor::workspace;
    const auto staying = PaneKey("test.staying");
    const auto moving = PaneKey("test.moving");
    const auto caps = PaneCapabilities::Tab | PaneCapabilities::Split | PaneCapabilities::Float;
    auto registry = MakePaneRegistry({{.key = staying.value, .capabilities = caps},
                                      {.key = moving.value, .capabilities = caps}});
    const ws::LogicalRect original{.x = 0, .y = 28, .width = 300, .height = 260};
    auto state =
        BuildFloatingWorkspace({.tabs = {staying, moving}, .activePane = moving}, original);
    const auto group = state.layout.floatingRoots.front().root;
    auto created = ws::Session::Create(std::move(state), registry);
    ASSERT_TRUE(created.IsOk()) << created.GetError().Message();
    auto session = std::move(created).Unwrap();
    auto geometry = SolveGeometry(session.AcceptedState(), registry);
    ASSERT_TRUE(geometry.IsOk()) << geometry.GetError().Message();
    const auto window = session.AcceptedState().layout.floatingRoots.front().windowId;
    geometry.Unwrap().floatingHosts.front().contentWorkArea = original;
    const auto pointer = PaneTargetPoint(geometry.Unwrap(), group, SceneDockPlacement::Right);
    ASSERT_TRUE(session
                    .PressPaneTab({.pane = moving,
                                   .sourcePaneGroup = group,
                                   .pointer = Center(original),
                                   .dragThreshold = 1,
                                   .baseRevision = 0})
                    .IsOk());
    ASSERT_TRUE(session
                    .MovePaneTab({.pointer = pointer,
                                  .pointerHost = ws::HostId::Floating(window),
                                  .acceptedRevision = 0},
                                 &geometry.Unwrap())
                    .IsOk());
    ASSERT_NE(session.Feedback().PaneTabGesture(), nullptr);
    EXPECT_FALSE(session.Feedback().PaneTabGesture()->highlightedTarget.has_value());
    EXPECT_FALSE(session.Feedback().PaneTabGesture()->preview.has_value());
    EXPECT_EQ(session.AcceptedState().layout.floatingRoots.front().logicalRect, original);
}

TEST(EditorWorkspaceSession, FloatingTabMergePreviewsTheSameGrowthAsItsCommit) {
    namespace ws = duct::editor::workspace;
    const auto targetPane = PaneKey("test.target");
    const auto moving = PaneKey("test.moving");
    const auto caps = PaneCapabilities::Tab | PaneCapabilities::Split | PaneCapabilities::Float;
    auto registry = MakePaneRegistry({
        {.key = targetPane.value, .capabilities = caps},
        {.key = moving.value,
         .capabilities = caps,
         .sizeContract = {.ideal = {340, 480},
                          .usableMinimum = {280, 260},
                          .emergencyMinimum = {220, 140}}},
    });
    for (const bool tabStrip : {false, true}) {
        SCOPED_TRACE(tabStrip);
        auto state = BuildFloatingWorkspace({.tabs = {targetPane}, .activePane = targetPane},
                                            {.x = 400, .y = 100, .width = 180, .height = 180});
        const auto targetGroup = state.layout.floatingRoots.front().root;
        const auto sourceGroup =
            AddNode(state.layout.nodes, ws::PaneGroup{.tabs = {moving}, .activePane = moving});
        state.layout.floatingRoots.push_back(
            {.root = sourceGroup,
             .logicalRect = {.x = 900, .y = 100, .width = 340, .height = 480}});
        auto created = ws::Session::Create(std::move(state), registry);
        ASSERT_TRUE(created.IsOk()) << created.GetError().Message();
        auto session = std::move(created).Unwrap();
        auto geometry = SolveGeometry(session.AcceptedState(), registry);
        ASSERT_TRUE(geometry.IsOk()) << geometry.GetError().Message();
        const auto window = session.AcceptedState().layout.floatingRoots.front().windowId;
        geometry.Unwrap().floatingHosts.front().contentWorkArea = ws::LogicalRect{0, 28, 1600, 872};
        const auto pointer =
            tabStrip ? ws::LogicalPoint{440, 110}
                     : PaneTargetPoint(geometry.Unwrap(), targetGroup, SceneDockPlacement::Tab);
        ASSERT_TRUE(session
                        .PressPaneTab({.pane = moving,
                                       .sourcePaneGroup = sourceGroup,
                                       .pointer = {910, 110},
                                       .dragThreshold = 1,
                                       .baseRevision = 0})
                        .IsOk());
        ws::MovePaneTabIntent move{
            .pointer = pointer, .pointerHost = ws::HostId::Floating(window), .acceptedRevision = 0};
        if (tabStrip) {
            move.destinationPaneGroup = targetGroup;
            move.destinationIndex = 1;
        }
        ASSERT_TRUE(session.MovePaneTab(move, &geometry.Unwrap()).IsOk());
        const auto* feedback = session.Feedback().PaneTabGesture();
        ASSERT_NE(feedback, nullptr);
        ASSERT_TRUE(feedback->preview.has_value());
        const auto preview = feedback->preview->incomingRect;
        EXPECT_FLOAT_EQ(preview.width, 220);
        EXPECT_FLOAT_EQ(session.AcceptedState().layout.floatingRoots.front().logicalRect.width,
                        180);
        ASSERT_TRUE(session
                        .ReleasePaneTab({.pointer = pointer,
                                         .pointerHost = ws::HostId::Floating(window),
                                         .baseRevision = 0},
                                        &geometry.Unwrap())
                        .IsOk());
        ASSERT_EQ(session.AcceptedState().layout.floatingRoots.size(), 1U);
        EXPECT_EQ(session.AcceptedState().layout.floatingRoots.front().logicalRect, preview);
    }
}

TEST(EditorWorkspaceSession, FloatingTabRedocksIntoAnotherFloatingWindow) {
    const auto sourcePane = PaneKey("test.plugin.source");
    const auto destinationPane = PaneKey("test.plugin.destination");
    const auto floating = PaneCapabilities::Close | PaneCapabilities::Tab |
                          PaneCapabilities::Split | PaneCapabilities::Float;
    auto registry = MakePaneRegistry({
        {.key = sourcePane.value, .category = PaneCategory::Panel, .capabilities = floating},
        {.key = destinationPane.value, .category = PaneCategory::Panel, .capabilities = floating},
    });
    ::duct::editor::workspace::AcceptedState state;
    state.anchors.viewportLeaf =
        AddNode(state.layout.nodes, ::duct::editor::workspace::ViewportLeaf{});
    state.anchors.mainWorkAreaRoot = state.anchors.viewportLeaf;
    state.anchors.leftSideRememberedWidth = 300.0F;
    state.anchors.rightSideRememberedWidth = 360.0F;
    state.anchors.bottomStrip.rememberedHeight = 220.0F;
    const auto sourceGroup =
        AddNode(state.layout.nodes, ::duct::editor::workspace::PaneGroup{.tabs = {sourcePane},
                                                                         .activePane = sourcePane});
    const auto destinationGroup =
        AddNode(state.layout.nodes, ::duct::editor::workspace::PaneGroup{
                                        .tabs = {destinationPane}, .activePane = destinationPane});
    state.layout.floatingRoots = {
        {.root = sourceGroup,
         .logicalRect = {.x = 80.0F, .y = 90.0F, .width = 320.0F, .height = 280.0F}},
        {.root = destinationGroup,
         .logicalRect = {.x = 520.0F, .y = 120.0F, .width = 360.0F, .height = 300.0F}},
    };
    auto sessionResult = ::duct::editor::workspace::Session::Create(std::move(state), registry);
    ASSERT_TRUE(sessionResult.IsOk()) << sessionResult.GetError().Message();
    auto session = std::move(sessionResult).Unwrap();
    const auto destinationWindow = session.AcceptedState().layout.floatingRoots[1].windowId;
    auto geometry = SolveGeometry(session.AcceptedState(), registry);
    ASSERT_TRUE(geometry.IsOk()) << geometry.GetError().Message();
    const auto destination =
        PaneTargetPoint(geometry.Unwrap(), destinationGroup, SceneDockPlacement::Tab);

    ASSERT_TRUE(session
                    .PressPaneTab({.pane = sourcePane,
                                   .sourcePaneGroup = sourceGroup,
                                   .pointer = Center(NodeRect(geometry.Unwrap(), sourceGroup)),
                                   .dragThreshold = 1.0F,
                                   .baseRevision = 0})
                    .IsOk());
    ASSERT_TRUE(session
                    .MovePaneTab({.pointer = destination,
                                  .pointerHost = ::duct::editor::workspace::HostId::Floating(
                                      destinationWindow),
                                  .acceptedRevision = 0},
                                 &geometry.Unwrap())
                    .IsOk());
    ASSERT_TRUE(session
                    .ReleasePaneTab({.pointer = destination,
                                     .pointerHost = ::duct::editor::workspace::HostId::Floating(
                                         destinationWindow),
                                     .baseRevision = 0},
                                    &geometry.Unwrap())
                    .IsOk());

    ASSERT_EQ(session.AcceptedState().layout.floatingRoots.size(), 1U);
    EXPECT_EQ(session.AcceptedState().layout.floatingRoots.front().windowId, destinationWindow);
    EXPECT_EQ(FindPaneGroupContaining(session.AcceptedState().layout, sourcePane),
              FindPaneGroupContaining(session.AcceptedState().layout, destinationPane));
}

TEST(EditorWorkspaceSession, FloatingTabAndGroupSplitInsideAnotherFloatingWindow) {
    for (const bool groupDrag : {false, true}) {
        SCOPED_TRACE(groupDrag ? "Pane group" : "Pane tab");
        for (const auto placement : {SceneDockPlacement::Left, SceneDockPlacement::Right,
                                     SceneDockPlacement::Top, SceneDockPlacement::Bottom}) {
            SCOPED_TRACE(static_cast<int>(placement));
            const auto sourcePane = PaneKey("test.plugin.source");
            const auto sourceCompanion = PaneKey("test.plugin.source_companion");
            const auto destinationPane = PaneKey("test.plugin.destination");
            const auto floating = PaneCapabilities::Close | PaneCapabilities::Tab |
                                  PaneCapabilities::Split | PaneCapabilities::Float;
            auto registry = MakePaneRegistry({
                {.key = sourcePane.value,
                 .category = PaneCategory::Panel,
                 .capabilities = floating},
                {.key = sourceCompanion.value,
                 .category = PaneCategory::Panel,
                 .capabilities = floating},
                {.key = destinationPane.value,
                 .category = PaneCategory::Panel,
                 .capabilities = floating},
            });
            ::duct::editor::workspace::AcceptedState state;
            state.anchors.viewportLeaf =
                AddNode(state.layout.nodes, ::duct::editor::workspace::ViewportLeaf{});
            state.anchors.mainWorkAreaRoot = state.anchors.viewportLeaf;
            state.anchors.leftSideRememberedWidth = 300.0F;
            state.anchors.rightSideRememberedWidth = 360.0F;
            state.anchors.bottomStrip.rememberedHeight = 220.0F;
            const auto sourceGroup =
                AddNode(state.layout.nodes,
                        ::duct::editor::workspace::PaneGroup{.tabs = {sourcePane, sourceCompanion},
                                                             .activePane = sourcePane});
            const auto destinationGroup = AddNode(
                state.layout.nodes, ::duct::editor::workspace::PaneGroup{
                                        .tabs = {destinationPane}, .activePane = destinationPane});
            state.layout.floatingRoots = {
                {.root = sourceGroup,
                 .logicalRect = {.x = 80.0F, .y = 90.0F, .width = 320.0F, .height = 280.0F}},
                {.root = destinationGroup,
                 .logicalRect = {.x = 520.0F, .y = 120.0F, .width = 480.0F, .height = 360.0F}},
            };
            auto sessionResult =
                ::duct::editor::workspace::Session::Create(std::move(state), registry);
            ASSERT_TRUE(sessionResult.IsOk()) << sessionResult.GetError().Message();
            auto session = std::move(sessionResult).Unwrap();
            const auto destinationWindow = session.AcceptedState().layout.floatingRoots[1].windowId;
            auto geometry = SolveGeometry(session.AcceptedState(), registry);
            ASSERT_TRUE(geometry.IsOk()) << geometry.GetError().Message();
            const auto destination =
                PaneTargetPoint(geometry.Unwrap(), destinationGroup, placement);

            if (groupDrag) {
                ASSERT_TRUE(session
                                .PressPaneGroupDrag(
                                    {.sourcePaneGroup = sourceGroup,
                                     .pointer = Center(NodeRect(geometry.Unwrap(), sourceGroup)),
                                     .dragThreshold = 1.0F,
                                     .baseRevision = 0})
                                .IsOk());
                ASSERT_TRUE(session
                                .MovePaneGroupDrag(
                                    {.pointer = destination,
                                     .pointerHost = ::duct::editor::workspace::HostId::Floating(
                                         destinationWindow),
                                     .acceptedRevision = 0},
                                    &geometry.Unwrap())
                                .IsOk());
                const auto* feedback = session.Feedback().PaneGroupDragGesture();
                ASSERT_NE(feedback, nullptr);
                ASSERT_TRUE(feedback->highlightedTarget.has_value());
                ASSERT_TRUE(feedback->preview.has_value());
                ASSERT_TRUE(session
                                .ReleasePaneGroupDrag(
                                    {.pointer = destination,
                                     .pointerHost = ::duct::editor::workspace::HostId::Floating(
                                         destinationWindow),
                                     .baseRevision = 0},
                                    &geometry.Unwrap())
                                .IsOk());
            } else {
                ASSERT_TRUE(
                    session
                        .PressPaneTab({.pane = sourcePane,
                                       .sourcePaneGroup = sourceGroup,
                                       .pointer = Center(NodeRect(geometry.Unwrap(), sourceGroup)),
                                       .dragThreshold = 1.0F,
                                       .baseRevision = 0})
                        .IsOk());
                ASSERT_TRUE(
                    session
                        .MovePaneTab({.pointer = destination,
                                      .pointerHost = ::duct::editor::workspace::HostId::Floating(
                                          destinationWindow),
                                      .acceptedRevision = 0},
                                     &geometry.Unwrap())
                        .IsOk());
                const auto* feedback = session.Feedback().PaneTabGesture();
                ASSERT_NE(feedback, nullptr);
                ASSERT_TRUE(feedback->highlightedTarget.has_value());
                ASSERT_TRUE(feedback->preview.has_value());
                ASSERT_TRUE(
                    session
                        .ReleasePaneTab({.pointer = destination,
                                         .pointerHost = ::duct::editor::workspace::HostId::Floating(
                                             destinationWindow),
                                         .baseRevision = 0},
                                        &geometry.Unwrap())
                        .IsOk());
            }

            ASSERT_EQ(session.AcceptedState().layout.floatingRoots.size(), groupDrag ? 1U : 2U);
            const auto destinationRoot =
                std::ranges::find(session.AcceptedState().layout.floatingRoots, destinationWindow,
                                  &::duct::editor::workspace::FloatingRoot::windowId);
            ASSERT_NE(destinationRoot, session.AcceptedState().layout.floatingRoots.end());
            EXPECT_NE(FindPaneGroupContaining(session.AcceptedState().layout, sourcePane),
                      FindPaneGroupContaining(session.AcceptedState().layout, destinationPane));
            if (groupDrag) {
                EXPECT_EQ(FindPaneGroupContaining(session.AcceptedState().layout, sourcePane),
                          FindPaneGroupContaining(session.AcceptedState().layout, sourceCompanion));
            }
            const auto rootNode =
                std::ranges::find(session.AcceptedState().layout.nodes.Nodes(),
                                  destinationRoot->root, &::duct::editor::workspace::Node::id);
            ASSERT_NE(rootNode, session.AcceptedState().layout.nodes.Nodes().end());
            const auto* split =
                std::get_if<::duct::editor::workspace::BinarySplit>(&rootNode->content);
            ASSERT_NE(split, nullptr);
            const auto expectedAxis =
                placement == SceneDockPlacement::Left || placement == SceneDockPlacement::Right
                    ? ::duct::editor::workspace::SplitAxis::LeftRight
                    : ::duct::editor::workspace::SplitAxis::TopBottom;
            EXPECT_EQ(split->axis, expectedAxis);
        }
    }
}

TEST(EditorWorkspaceSession, FloatingChildGroupRedocksWithoutClosingItsSourceWindow) {
    const auto movingPane = PaneKey("test.plugin.moving");
    const auto movingCompanion = PaneKey("test.plugin.moving_companion");
    const auto siblingPane = PaneKey("test.plugin.sibling");
    const auto destinationPane = PaneKey("test.plugin.destination");
    const auto floating = PaneCapabilities::Close | PaneCapabilities::Tab |
                          PaneCapabilities::Split | PaneCapabilities::Float;
    auto registry = MakePaneRegistry({
        {.key = movingPane.value, .category = PaneCategory::Panel, .capabilities = floating},
        {.key = movingCompanion.value, .category = PaneCategory::Panel, .capabilities = floating},
        {.key = siblingPane.value, .category = PaneCategory::Panel, .capabilities = floating},
        {.key = destinationPane.value, .category = PaneCategory::Panel, .capabilities = floating},
    });
    ::duct::editor::workspace::AcceptedState state;
    state.anchors.viewportLeaf =
        AddNode(state.layout.nodes, ::duct::editor::workspace::ViewportLeaf{});
    state.anchors.mainWorkAreaRoot = state.anchors.viewportLeaf;
    state.anchors.leftSideRememberedWidth = 300.0F;
    state.anchors.rightSideRememberedWidth = 360.0F;
    state.anchors.bottomStrip.rememberedHeight = 220.0F;
    const auto movingGroup = AddNode(
        state.layout.nodes, ::duct::editor::workspace::PaneGroup{
                                .tabs = {movingPane, movingCompanion}, .activePane = movingPane});
    const auto siblingGroup = AddNode(
        state.layout.nodes,
        ::duct::editor::workspace::PaneGroup{.tabs = {siblingPane}, .activePane = siblingPane});
    const auto sourceRoot =
        AddNode(state.layout.nodes, ::duct::editor::workspace::BinarySplit{
                                        .axis = ::duct::editor::workspace::SplitAxis::LeftRight,
                                        .first = movingGroup,
                                        .second = siblingGroup,
                                        .ratio = 0.5F});
    const auto destinationGroup =
        AddNode(state.layout.nodes, ::duct::editor::workspace::PaneGroup{
                                        .tabs = {destinationPane}, .activePane = destinationPane});
    state.layout.floatingRoots = {
        {.root = sourceRoot,
         .logicalRect = {.x = 80.0F, .y = 90.0F, .width = 640.0F, .height = 360.0F}},
        {.root = destinationGroup,
         .logicalRect = {.x = 780.0F, .y = 120.0F, .width = 360.0F, .height = 300.0F}},
    };
    auto sessionResult = ::duct::editor::workspace::Session::Create(std::move(state), registry);
    ASSERT_TRUE(sessionResult.IsOk()) << sessionResult.GetError().Message();
    auto session = std::move(sessionResult).Unwrap();
    const auto sourceBefore =
        std::ranges::find(session.AcceptedState().layout.floatingRoots, sourceRoot,
                          &::duct::editor::workspace::FloatingRoot::root);
    const auto destinationBefore =
        std::ranges::find(session.AcceptedState().layout.floatingRoots, destinationGroup,
                          &::duct::editor::workspace::FloatingRoot::root);
    ASSERT_NE(sourceBefore, session.AcceptedState().layout.floatingRoots.end());
    ASSERT_NE(destinationBefore, session.AcceptedState().layout.floatingRoots.end());
    const auto sourceWindow = sourceBefore->windowId;
    const auto destinationWindow = destinationBefore->windowId;
    auto geometry = SolveGeometry(session.AcceptedState(), registry);
    ASSERT_TRUE(geometry.IsOk()) << geometry.GetError().Message();
    const auto destination =
        PaneTargetPoint(geometry.Unwrap(), destinationGroup, SceneDockPlacement::Tab);

    ASSERT_TRUE(
        session
            .PressPaneGroupDrag({.sourcePaneGroup = movingGroup,
                                 .pointer = Center(NodeRect(geometry.Unwrap(), movingGroup)),
                                 .dragThreshold = 1.0F,
                                 .baseRevision = 0})
            .IsOk());
    ASSERT_TRUE(session
                    .MovePaneGroupDrag({.pointer = destination,
                                        .pointerHost = ::duct::editor::workspace::HostId::Floating(
                                            destinationWindow),
                                        .acceptedRevision = 0},
                                       &geometry.Unwrap())
                    .IsOk());
    ASSERT_TRUE(
        session
            .ReleasePaneGroupDrag(
                {.pointer = destination,
                 .pointerHost = ::duct::editor::workspace::HostId::Floating(destinationWindow),
                 .baseRevision = 0},
                &geometry.Unwrap())
            .IsOk());

    ASSERT_EQ(session.AcceptedState().layout.floatingRoots.size(), 2U);
    const auto sourceAttachment =
        std::ranges::find(session.AcceptedState().layout.floatingRoots, sourceWindow,
                          &::duct::editor::workspace::FloatingRoot::windowId);
    ASSERT_NE(sourceAttachment, session.AcceptedState().layout.floatingRoots.end());
    const auto retainedSibling =
        FindPaneGroupContaining(session.AcceptedState().layout, siblingPane);
    ASSERT_TRUE(retainedSibling.has_value());
    EXPECT_EQ(sourceAttachment->root, *retainedSibling);
    EXPECT_EQ(FindPaneGroupContaining(session.AcceptedState().layout, movingPane),
              FindPaneGroupContaining(session.AcceptedState().layout, destinationPane));
    EXPECT_NE(FindPaneGroupContaining(session.AcceptedState().layout, movingPane),
              FindPaneGroupContaining(session.AcceptedState().layout, siblingPane));
}

TEST(EditorWorkspaceSession, FloatingChildGroupDetachesButSoleRootUsesTheNativeCaption) {
    const auto movingPane = PaneKey("test.plugin.moving");
    const auto movingCompanion = PaneKey("test.plugin.moving_companion");
    const auto siblingPane = PaneKey("test.plugin.sibling");
    const auto floating = PaneCapabilities::Close | PaneCapabilities::Tab |
                          PaneCapabilities::Split | PaneCapabilities::Float;
    auto registry = MakePaneRegistry({
        {.key = movingPane.value, .category = PaneCategory::Panel, .capabilities = floating},
        {.key = movingCompanion.value, .category = PaneCategory::Panel, .capabilities = floating},
        {.key = siblingPane.value, .category = PaneCategory::Panel, .capabilities = floating},
    });
    ::duct::editor::workspace::AcceptedState state;
    state.anchors.viewportLeaf =
        AddNode(state.layout.nodes, ::duct::editor::workspace::ViewportLeaf{});
    state.anchors.mainWorkAreaRoot = state.anchors.viewportLeaf;
    state.anchors.leftSideRememberedWidth = 300.0F;
    state.anchors.rightSideRememberedWidth = 360.0F;
    state.anchors.bottomStrip.rememberedHeight = 220.0F;
    const auto movingGroup = AddNode(
        state.layout.nodes, ::duct::editor::workspace::PaneGroup{
                                .tabs = {movingPane, movingCompanion}, .activePane = movingPane});
    const auto siblingGroup = AddNode(
        state.layout.nodes,
        ::duct::editor::workspace::PaneGroup{.tabs = {siblingPane}, .activePane = siblingPane});
    const auto sourceRoot =
        AddNode(state.layout.nodes, ::duct::editor::workspace::BinarySplit{
                                        .axis = ::duct::editor::workspace::SplitAxis::LeftRight,
                                        .first = movingGroup,
                                        .second = siblingGroup,
                                        .ratio = 0.5F});
    state.layout.floatingRoots = {
        {.root = sourceRoot,
         .logicalRect = {.x = 80.0F, .y = 90.0F, .width = 640.0F, .height = 360.0F}},
    };
    auto sessionResult = ::duct::editor::workspace::Session::Create(std::move(state), registry);
    ASSERT_TRUE(sessionResult.IsOk()) << sessionResult.GetError().Message();
    auto session = std::move(sessionResult).Unwrap();
    const auto sourceWindow = session.AcceptedState().layout.floatingRoots.front().windowId;
    auto geometry = SolveGeometry(session.AcceptedState(), registry);
    ASSERT_TRUE(geometry.IsOk()) << geometry.GetError().Message();
    const ::duct::editor::workspace::LogicalPoint outside{.x = 1700.0F, .y = 320.0F};

    ASSERT_TRUE(
        session
            .PressPaneGroupDrag({.sourcePaneGroup = movingGroup,
                                 .pointer = Center(NodeRect(geometry.Unwrap(), movingGroup)),
                                 .dragThreshold = 1.0F,
                                 .baseRevision = 0})
            .IsOk());
    ASSERT_TRUE(session
                    .MovePaneGroupDrag({.pointer = outside,
                                        .pointerHost = ::duct::editor::workspace::HostId::Outside(),
                                        .acceptedRevision = 0},
                                       &geometry.Unwrap())
                    .IsOk());
    ASSERT_TRUE(
        session
            .ReleasePaneGroupDrag({.pointer = outside,
                                   .pointerHost = ::duct::editor::workspace::HostId::Outside(),
                                   .baseRevision = 0},
                                  &geometry.Unwrap())
            .IsOk());

    ASSERT_EQ(session.Revision(), 1U);
    ASSERT_EQ(session.AcceptedState().layout.floatingRoots.size(), 2U);
    const auto retainedSource =
        std::ranges::find(session.AcceptedState().layout.floatingRoots, sourceWindow,
                          &::duct::editor::workspace::FloatingRoot::windowId);
    ASSERT_NE(retainedSource, session.AcceptedState().layout.floatingRoots.end());
    const auto retainedSibling =
        FindPaneGroupContaining(session.AcceptedState().layout, siblingPane);
    ASSERT_TRUE(retainedSibling.has_value());
    EXPECT_EQ(retainedSource->root, *retainedSibling);

    const auto detachedGroup = FindPaneGroupContaining(session.AcceptedState().layout, movingPane);
    ASSERT_TRUE(detachedGroup.has_value());
    std::optional<::duct::editor::workspace::FloatingWindowId> detachedWindow;
    for (const auto& floatingRoot : session.AcceptedState().layout.floatingRoots) {
        const auto contains = ::duct::editor::workspace::SubtreeContainsNode(
            session.AcceptedState().layout, floatingRoot.root, *detachedGroup);
        ASSERT_TRUE(contains.IsOk()) << contains.GetError().Message();
        if (contains.Unwrap()) {
            detachedWindow = floatingRoot.windowId;
        }
    }
    ASSERT_TRUE(detachedWindow.has_value());
    EXPECT_NE(*detachedWindow, sourceWindow);

    geometry = SolveGeometry(session.AcceptedState(), registry);
    ASSERT_TRUE(geometry.IsOk()) << geometry.GetError().Message();
    ASSERT_TRUE(
        session
            .PressPaneGroupDrag({.sourcePaneGroup = *detachedGroup,
                                 .pointer = Center(NodeRect(geometry.Unwrap(), *detachedGroup)),
                                 .dragThreshold = 1.0F,
                                 .baseRevision = 1})
            .IsOk());
    ASSERT_TRUE(session
                    .MovePaneGroupDrag({.pointer = outside,
                                        .pointerHost = ::duct::editor::workspace::HostId::Outside(),
                                        .acceptedRevision = 1},
                                       &geometry.Unwrap())
                    .IsOk());
    ASSERT_TRUE(
        session
            .ReleasePaneGroupDrag({.pointer = outside,
                                   .pointerHost = ::duct::editor::workspace::HostId::Outside(),
                                   .baseRevision = 1},
                                  &geometry.Unwrap())
            .IsOk());

    EXPECT_EQ(session.Revision(), 1U);
    EXPECT_EQ(session.AcceptedState().layout.floatingRoots.size(), 2U);
    EXPECT_FALSE(session.Feedback().IsWorkspaceGestureActive());
    EXPECT_NE(std::ranges::find(session.AcceptedState().layout.floatingRoots, sourceWindow,
                                &::duct::editor::workspace::FloatingRoot::windowId),
              session.AcceptedState().layout.floatingRoots.end());
    EXPECT_NE(std::ranges::find(session.AcceptedState().layout.floatingRoots, *detachedWindow,
                                &::duct::editor::workspace::FloatingRoot::windowId),
              session.AcceptedState().layout.floatingRoots.end());
}

TEST(EditorWorkspaceSession, GroupDetachAndNativeCloseHideTheWholeFloatingWindowAtomically) {
    const auto keys = ScenePaneKeys();
    const auto floating = PaneCapabilities::Close | PaneCapabilities::Tab |
                          PaneCapabilities::Split | PaneCapabilities::Float;
    auto registry = MakePaneRegistry({
        {.key = keys.hierarchy.value, .category = PaneCategory::Panel},
        {.key = keys.inspector.value, .category = PaneCategory::Panel},
        {.key = keys.assetBrowser.value,
         .category = PaneCategory::Utility,
         .capabilities = floating},
        {.key = keys.console.value, .category = PaneCategory::Utility, .capabilities = floating},
        {.key = keys.output.value, .category = PaneCategory::Utility, .capabilities = floating},
    });
    auto state = BuildUtilityWorkspace();
    auto geometry = SolveGeometry(state, registry);
    ASSERT_TRUE(geometry.IsOk()) << geometry.GetError().Message();
    const auto source = *state.anchors.bottomStrip.root;
    auto sessionResult = ::duct::editor::workspace::Session::Create(std::move(state), registry);
    ASSERT_TRUE(sessionResult.IsOk()) << sessionResult.GetError().Message();
    auto session = std::move(sessionResult).Unwrap();

    ASSERT_TRUE(session
                    .PressPaneGroupDrag({.sourcePaneGroup = source,
                                         .pointer = Center(NodeRect(geometry.Unwrap(), source)),
                                         .dragThreshold = 1.0F,
                                         .baseRevision = 0})
                    .IsOk());
    const ::duct::editor::workspace::LogicalPoint outside{.x = 1700.0F, .y = 320.0F};
    ASSERT_TRUE(session
                    .MovePaneGroupDrag({.pointer = outside,
                                        .pointerHost = ::duct::editor::workspace::HostId::Outside(),
                                        .acceptedRevision = 0},
                                       &geometry.Unwrap())
                    .IsOk());
    ASSERT_TRUE(
        session
            .ReleasePaneGroupDrag({.pointer = outside,
                                   .pointerHost = ::duct::editor::workspace::HostId::Outside(),
                                   .baseRevision = 0},
                                  &geometry.Unwrap())
            .IsOk());
    ASSERT_EQ(session.AcceptedState().layout.floatingRoots.size(), 1U);
    const auto window = session.AcceptedState().layout.floatingRoots.front().windowId;

    ASSERT_TRUE(session.CloseFloatingWindow({.window = window, .baseRevision = 1}).IsOk());
    EXPECT_TRUE(session.AcceptedState().layout.floatingRoots.empty());
    EXPECT_EQ(session.AcceptedState().hidden.panes.size(), 3U);
    EXPECT_FALSE(session.AcceptedState().anchors.bottomStrip.root.has_value());
}

TEST(EditorWorkspaceSession, SoleFloatingTabOutsideUsesTheNativeCaption) {
    const auto pane = PaneKey("test.plugin.only");
    const auto floating = PaneCapabilities::Close | PaneCapabilities::Tab |
                          PaneCapabilities::Split | PaneCapabilities::Float;
    auto registry = MakePaneRegistry({
        {.key = pane.value, .category = PaneCategory::Panel, .capabilities = floating},
    });
    ::duct::editor::workspace::AcceptedState state;
    state.anchors.viewportLeaf =
        AddNode(state.layout.nodes, ::duct::editor::workspace::ViewportLeaf{});
    state.anchors.mainWorkAreaRoot = state.anchors.viewportLeaf;
    state.anchors.leftSideRememberedWidth = 300.0F;
    state.anchors.rightSideRememberedWidth = 360.0F;
    state.anchors.bottomStrip.rememberedHeight = 220.0F;
    const auto group =
        AddNode(state.layout.nodes,
                ::duct::editor::workspace::PaneGroup{.tabs = {pane}, .activePane = pane});
    state.layout.floatingRoots = {
        {.root = group, .logicalRect = {.x = 80.0F, .y = 90.0F, .width = 420.0F, .height = 280.0F}},
    };
    auto geometry = SolveGeometry(state, registry);
    ASSERT_TRUE(geometry.IsOk()) << geometry.GetError().Message();
    auto sessionResult = ::duct::editor::workspace::Session::Create(std::move(state), registry);
    ASSERT_TRUE(sessionResult.IsOk()) << sessionResult.GetError().Message();
    auto session = std::move(sessionResult).Unwrap();
    const auto window = session.AcceptedState().layout.floatingRoots.front().windowId;

    ASSERT_TRUE(session
                    .PressPaneTab({.pane = pane,
                                   .sourcePaneGroup = group,
                                   .pointer = Center(NodeRect(geometry.Unwrap(), group)),
                                   .dragThreshold = 1.0F,
                                   .baseRevision = 0})
                    .IsOk());
    const ::duct::editor::workspace::LogicalPoint outside{.x = 1700.0F, .y = 320.0F};
    ASSERT_TRUE(session
                    .MovePaneTab({.pointer = outside,
                                  .pointerHost = ::duct::editor::workspace::HostId::Outside(),
                                  .acceptedRevision = 0},
                                 &geometry.Unwrap())
                    .IsOk());
    ASSERT_TRUE(session
                    .ReleasePaneTab({.pointer = outside,
                                     .pointerHost = ::duct::editor::workspace::HostId::Outside(),
                                     .baseRevision = 0},
                                    &geometry.Unwrap())
                    .IsOk());

    EXPECT_EQ(session.Revision(), 0U);
    ASSERT_EQ(session.AcceptedState().layout.floatingRoots.size(), 1U);
    EXPECT_EQ(session.AcceptedState().layout.floatingRoots.front().windowId, window);
    EXPECT_EQ(session.AcceptedState().layout.floatingRoots.front().root, group);
    EXPECT_FALSE(session.Feedback().IsWorkspaceGestureActive());
}

TEST(EditorWorkspaceSession, TabCanDetachFromAMultiTabFloatingRoot) {
    const auto stayingPane = PaneKey("test.plugin.staying");
    const auto movingPane = PaneKey("test.plugin.moving");
    const auto floating = PaneCapabilities::Close | PaneCapabilities::Tab |
                          PaneCapabilities::Split | PaneCapabilities::Float;
    auto registry = MakePaneRegistry({
        {.key = stayingPane.value, .category = PaneCategory::Panel, .capabilities = floating},
        {.key = movingPane.value, .category = PaneCategory::Panel, .capabilities = floating},
    });
    ::duct::editor::workspace::AcceptedState state;
    state.anchors.viewportLeaf =
        AddNode(state.layout.nodes, ::duct::editor::workspace::ViewportLeaf{});
    state.anchors.mainWorkAreaRoot = state.anchors.viewportLeaf;
    state.anchors.leftSideRememberedWidth = 300.0F;
    state.anchors.rightSideRememberedWidth = 360.0F;
    state.anchors.bottomStrip.rememberedHeight = 220.0F;
    const auto group = AddNode(
        state.layout.nodes, ::duct::editor::workspace::PaneGroup{.tabs = {stayingPane, movingPane},
                                                                 .activePane = movingPane});
    state.layout.floatingRoots = {
        {.root = group, .logicalRect = {.x = 80.0F, .y = 90.0F, .width = 420.0F, .height = 280.0F}},
    };
    auto geometry = SolveGeometry(state, registry);
    ASSERT_TRUE(geometry.IsOk()) << geometry.GetError().Message();
    auto sessionResult = ::duct::editor::workspace::Session::Create(std::move(state), registry);
    ASSERT_TRUE(sessionResult.IsOk()) << sessionResult.GetError().Message();
    auto session = std::move(sessionResult).Unwrap();
    const auto sourceWindow = session.AcceptedState().layout.floatingRoots.front().windowId;

    ASSERT_TRUE(session
                    .PressPaneTab({.pane = movingPane,
                                   .sourcePaneGroup = group,
                                   .pointer = Center(NodeRect(geometry.Unwrap(), group)),
                                   .dragThreshold = 1.0F,
                                   .baseRevision = 0})
                    .IsOk());
    const ::duct::editor::workspace::LogicalPoint outside{.x = 1700.0F, .y = 320.0F};
    ASSERT_TRUE(session
                    .MovePaneTab({.pointer = outside,
                                  .pointerHost = ::duct::editor::workspace::HostId::Outside(),
                                  .acceptedRevision = 0},
                                 &geometry.Unwrap())
                    .IsOk());
    ASSERT_TRUE(session
                    .ReleasePaneTab({.pointer = outside,
                                     .pointerHost = ::duct::editor::workspace::HostId::Outside(),
                                     .baseRevision = 0},
                                    &geometry.Unwrap())
                    .IsOk());

    EXPECT_EQ(session.Revision(), 1U);
    ASSERT_EQ(session.AcceptedState().layout.floatingRoots.size(), 2U);
    const auto sourceRoot =
        std::ranges::find(session.AcceptedState().layout.floatingRoots, sourceWindow,
                          &::duct::editor::workspace::FloatingRoot::windowId);
    ASSERT_NE(sourceRoot, session.AcceptedState().layout.floatingRoots.end());
    const auto* sourceGroup = FindPaneGroup(session.AcceptedState().layout, sourceRoot->root);
    ASSERT_NE(sourceGroup, nullptr);
    EXPECT_EQ(sourceGroup->tabs, std::vector{stayingPane});
    const auto movingGroup = FindPaneGroupContaining(session.AcceptedState().layout, movingPane);
    ASSERT_TRUE(movingGroup.has_value());
    EXPECT_NE(*movingGroup, sourceRoot->root);
    EXPECT_FALSE(session.Feedback().IsWorkspaceGestureActive());
}

TEST(EditorWorkspaceSession, OutsideReleaseWithoutFloatCancelsWithoutReorder) {
    auto registry = MakeScenePaneRegistry();
    auto state = BuildUtilityWorkspace();
    auto geometry = SolveGeometry(state, registry);
    ASSERT_TRUE(geometry.IsOk()) << geometry.GetError().Message();
    const auto source = *state.anchors.bottomStrip.root;
    const auto* group = FindPaneGroup(state.layout, source);
    ASSERT_NE(group, nullptr);
    const auto originalTabs = group->tabs;
    auto sessionResult = ::duct::editor::workspace::Session::Create(std::move(state), registry);
    ASSERT_TRUE(sessionResult.IsOk()) << sessionResult.GetError().Message();
    auto session = std::move(sessionResult).Unwrap();

    ASSERT_TRUE(session
                    .PressPaneTab({.pane = ScenePaneKeys().console,
                                   .sourcePaneGroup = source,
                                   .pointer = Center(NodeRect(geometry.Unwrap(), source)),
                                   .dragThreshold = 1.0F,
                                   .baseRevision = 0})
                    .IsOk());
    const ::duct::editor::workspace::LogicalPoint outside{.x = 1750.0F, .y = 220.0F};
    ASSERT_TRUE(session
                    .MovePaneTab({.pointer = outside,
                                  .pointerHost = ::duct::editor::workspace::HostId::Outside(),
                                  .acceptedRevision = 0},
                                 &geometry.Unwrap())
                    .IsOk());
    ASSERT_TRUE(session
                    .ReleasePaneTab({.pointer = outside,
                                     .pointerHost = ::duct::editor::workspace::HostId::Outside(),
                                     .baseRevision = 0},
                                    &geometry.Unwrap())
                    .IsOk());

    EXPECT_EQ(session.Revision(), 0U);
    EXPECT_TRUE(session.AcceptedState().layout.floatingRoots.empty());
    EXPECT_FALSE(session.Feedback().IsWorkspaceGestureActive());
    const auto* acceptedGroup = FindPaneGroup(session.AcceptedState().layout, source);
    ASSERT_NE(acceptedGroup, nullptr);
    EXPECT_EQ(acceptedGroup->tabs, originalTabs);
}

TEST(EditorWorkspaceSession, DetachedFloatingRectClampsSourceContentToItsSizeContract) {
    const auto keys = ScenePaneKeys();
    const auto floating = PaneCapabilities::Close | PaneCapabilities::Tab |
                          PaneCapabilities::Split | PaneCapabilities::Float;
    auto registry = MakePaneRegistry({
        {.key = keys.assetBrowser.value,
         .category = PaneCategory::Utility,
         .capabilities = floating},
        {.key = keys.console.value, .category = PaneCategory::Utility, .capabilities = floating},
        {.key = keys.output.value, .category = PaneCategory::Utility, .capabilities = floating},
    });
    auto state = BuildUtilityWorkspace();
    auto geometry = SolveGeometry(state, registry);
    ASSERT_TRUE(geometry.IsOk()) << geometry.GetError().Message();
    const auto source = *state.anchors.bottomStrip.root;
    const auto sourceRect = NodeRect(geometry.Unwrap(), source);
    const auto sourceContract =
        std::ranges::find(geometry.Unwrap().nodeSizeContracts, source,
                          &::duct::editor::workspace::NodeSizeContract::nodeId);
    ASSERT_NE(sourceContract, geometry.Unwrap().nodeSizeContracts.end());
    auto sessionResult = ::duct::editor::workspace::Session::Create(std::move(state), registry);
    ASSERT_TRUE(sessionResult.IsOk()) << sessionResult.GetError().Message();
    auto session = std::move(sessionResult).Unwrap();

    ASSERT_TRUE(session
                    .PressPaneTab({.pane = keys.console,
                                   .sourcePaneGroup = source,
                                   .pointer = Center(sourceRect),
                                   .dragThreshold = 1.0F,
                                   .baseRevision = 0})
                    .IsOk());
    const ::duct::editor::workspace::LogicalPoint outside{.x = 1750.0F, .y = 220.0F};
    ASSERT_TRUE(session
                    .MovePaneTab({.pointer = outside,
                                  .pointerHost = ::duct::editor::workspace::HostId::Outside(),
                                  .acceptedRevision = 0},
                                 &geometry.Unwrap())
                    .IsOk());
    ASSERT_TRUE(session
                    .ReleasePaneTab({.pointer = outside,
                                     .pointerHost = ::duct::editor::workspace::HostId::Outside(),
                                     .baseRevision = 0},
                                    &geometry.Unwrap())
                    .IsOk());

    ASSERT_EQ(session.AcceptedState().layout.floatingRoots.size(), 1U);
    const auto& detached = session.AcceptedState().layout.floatingRoots.front().logicalRect;
    EXPECT_FLOAT_EQ(detached.width, sourceContract->contract.ideal.width);
    EXPECT_FLOAT_EQ(detached.height,
                    std::clamp(sourceRect.height, sourceContract->contract.emergencyMinimum.height,
                               sourceContract->contract.ideal.height));
    EXPECT_LT(detached.width, sourceRect.width);
}

} // namespace duct::editor::workspace_session_test
