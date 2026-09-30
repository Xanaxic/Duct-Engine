#include "tests/unit/dgui/dgui_dock_test_support.h"

#include <array>
#include <tuple>

namespace {

using namespace duct::dgui;
using namespace duct::dgui::test_support;

TEST(DguiDockRuntimeTopology, ExtractsReorderAndActiveTabEvents) {
    const DockTopologySnapshot before{
        .host = HostId(10),
        .root = NodeId(100),
        .nodes = {Leaf(100, {PaneId(101), PaneId(102)}, PaneId(101))},
        .panes = {Pane(101, 100, true), Pane(102, 100, true)},
    };
    const DockTopologySnapshot after{
        .host = HostId(10),
        .root = NodeId(100),
        .nodes = {Leaf(100, {PaneId(102), PaneId(101)}, PaneId(102))},
        .panes = {Pane(101, 100, true), Pane(102, 100, true)},
    };
    auto events = DiffDockTopology(before, after);
    ASSERT_TRUE(events.IsOk()) << events.GetError().Message();
    EXPECT_TRUE(HasEvent(events.Unwrap(), DockTopologyEventKind::PaneTabReordered));
    EXPECT_TRUE(HasEvent(events.Unwrap(), DockTopologyEventKind::ActiveTabChanged));
}

TEST(DguiDockRuntimeTopology, ExtractsDockUndockFloatingCollapseAndEmptyEvents) {
    const DockTopologySnapshot before{
        .host = HostId(11),
        .root = NodeId(110),
        .nodes = {Split(110, NodeId(111), NodeId(112), 0.5F),
                  Leaf(111, {PaneId(1111)}, PaneId(1111)), Leaf(112, {}, std::nullopt, true)},
        .panes = {Pane(1111, 111, true)},
    };
    const DockTopologySnapshot floating{
        .host = HostId(11),
        .root = NodeId(112),
        .nodes = {Leaf(112, {}, std::nullopt, true)},
        .panes = {Pane(1111, std::nullopt, false, true)},
    };
    auto undocked = DiffDockTopology(before, floating);
    ASSERT_TRUE(undocked.IsOk()) << undocked.GetError().Message();
    EXPECT_TRUE(HasEvent(undocked.Unwrap(), DockTopologyEventKind::PaneUndocked));
    EXPECT_TRUE(HasEvent(undocked.Unwrap(), DockTopologyEventKind::PaneBecameRawFloating));
    EXPECT_TRUE(HasEvent(undocked.Unwrap(), DockTopologyEventKind::DockNodeCollapsed));
    auto redocked = DiffDockTopology(floating, before);
    ASSERT_TRUE(redocked.IsOk()) << redocked.GetError().Message();
    EXPECT_TRUE(HasEvent(redocked.Unwrap(), DockTopologyEventKind::PaneDocked));

    const DockTopologySnapshot empty{
        .host = HostId(11),
        .root = NodeId(112),
        .nodes = {Leaf(112, {}, std::nullopt, true)},
    };
    auto emptied = DiffDockTopology(before, empty);
    ASSERT_TRUE(emptied.IsOk()) << emptied.GetError().Message();
    EXPECT_TRUE(HasEvent(emptied.Unwrap(), DockTopologyEventKind::HostBecameEmpty));
}

TEST(DguiDockRuntimeTopology, RequestedActiveTabSurvivesNativeSubmissionOrder) {
    duct::dgui::test::ImGuiContextGuard guard(480.0F, 320.0F);
    NativeDockFixture fixture;
    auto fixtureInitialized = fixture.Initialize();
    ASSERT_TRUE(fixtureInitialized.IsOk()) << fixtureInitialized.GetError().Message();
    Runtime frameRuntime;
    DockRuntime dockRuntime;
    const auto hostId = HostId(12);
    const auto nodeId = NodeId(120);
    const auto firstPane = PaneId(121);
    const auto secondPane = PaneId(122);
    const DockTopologySnapshot topology{
        .host = hostId,
        .root = nodeId,
        .nodes = {Leaf(120, {firstPane, secondPane}, firstPane, true)},
        .panes = {Pane(121, 120, true), Pane(122, 120, true)},
    };

    std::array<bool, 2> visible{};
    for (int frameIndex = 0; frameIndex < 2; ++frameIndex) {
        BeginNativeDockWindow();
        auto frameResult = duct::dgui::test::BeginFrame(frameRuntime, fixture.ui);
        ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetError().Message();
        auto frame = std::move(frameResult).Unwrap();
        auto host = dockRuntime.BeginHost(frame.Context(), {.id = hostId,
                                                            .stableId = "duct.test.active-tab",
                                                            .size = {440.0F, 280.0F},
                                                            .topology = topology});
        ASSERT_TRUE(host.IsOk()) << host.GetError().Message();
        std::size_t index = 0;
        for (const auto& [pane, title, stable] :
             std::array{std::tuple{firstPane, "First", "duct.test.active.first"},
                        std::tuple{secondPane, "Second", "duct.test.active.second"}}) {
            auto submitted =
                SubmitPane(dockRuntime, frame.Context(), hostId, pane, nodeId, title, stable);
            ASSERT_TRUE(submitted.IsOk()) << submitted.GetError().Message();
            visible[index++] = submitted.Unwrap().visible;
        }
        ASSERT_TRUE(host.Unwrap().End().IsOk());
        ASSERT_TRUE(frame.End().IsOk());
        EndNativeDockWindow();
    }
    EXPECT_TRUE(visible[0]);
    EXPECT_FALSE(visible[1]);
    auto observed = dockRuntime.Topology(hostId);
    ASSERT_TRUE(observed.IsOk()) << observed.GetError().Message();
    const auto* leaf = std::get_if<DockLeafNode>(&observed.Unwrap().nodes.front().content);
    ASSERT_NE(leaf, nullptr);
    EXPECT_EQ(leaf->activeTab, firstPane);
}

TEST(DguiDockRuntimeTopology, FiniteTinyPaneGeometryIsNeverADataError) {
    duct::dgui::test::ImGuiContextGuard guard(80.0F, 80.0F);
    NativeDockFixture fixture;
    auto fixtureInitialized = fixture.Initialize();
    ASSERT_TRUE(fixtureInitialized.IsOk()) << fixtureInitialized.GetError().Message();
    Runtime frameRuntime;
    DockRuntime dockRuntime;
    const auto hostId = HostId(13);
    const auto paneId = PaneId(131);
    const auto nodeId = NodeId(132);
    const auto topology = SinglePaneTopology(hostId, paneId, nodeId);

    DockPanePresentationState presentation = DockPanePresentationState::Hidden;
    for (int frameIndex = 0; frameIndex < 2; ++frameIndex) {
        BeginNativeDockWindow(32.0F, 32.0F);
        auto frameResult = duct::dgui::test::BeginFrame(frameRuntime, fixture.ui);
        ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetError().Message();
        auto frame = std::move(frameResult).Unwrap();
        auto host = dockRuntime.BeginHost(frame.Context(), {.id = hostId,
                                                            .stableId = "duct.test.tiny-host",
                                                            .size = {1.0F, 1.0F},
                                                            .topology = topology});
        ASSERT_TRUE(host.IsOk()) << host.GetError().Message();
        auto pane = SubmitPane(dockRuntime, frame.Context(), hostId, paneId, nodeId, "Tiny",
                               "duct.test.tiny-pane");
        ASSERT_TRUE(pane.IsOk()) << pane.GetError().Message();
        presentation = pane.Unwrap().presentation;
        ASSERT_TRUE(host.Unwrap().End().IsOk());
        ASSERT_TRUE(frame.End().IsOk());
        EndNativeDockWindow();
    }
    EXPECT_NE(presentation, DockPanePresentationState::Transitioning);
}

} // namespace
