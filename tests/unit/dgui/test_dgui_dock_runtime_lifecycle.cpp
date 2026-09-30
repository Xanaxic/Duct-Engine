#include "tests/unit/dgui/dgui_dock_test_support.h"

#include <type_traits>

namespace {

using namespace duct::dgui;
using namespace duct::dgui::test_support;

static_assert(!std::is_convertible_v<DockHostId, DockPaneId>);
static_assert(!std::is_convertible_v<DockPaneId, DockSemanticNodeId>);
static_assert(std::is_move_constructible_v<DockHostScope>);
static_assert(!std::is_copy_constructible_v<DockHostScope>);
static_assert(std::is_move_constructible_v<DockPaneScope>);
static_assert(!std::is_copy_constructible_v<DockPaneScope>);

TEST(DguiDockRuntimeLifecycle, PublicPaneResultUsesTypedGeometryAndViewportIdentity) {
    const DockPaneResult result{};
    EXPECT_EQ(result.presentation, DockPanePresentationState::Hidden);
    EXPECT_FALSE(result.visible);
    EXPECT_FALSE(result.focused);
    EXPECT_FALSE(result.hovered);
    EXPECT_FALSE(result.docked);
    EXPECT_FALSE(result.rawFloating);
    EXPECT_FALSE(result.closeRequested);
    EXPECT_FLOAT_EQ(result.contentRect.Width(), 0.0F);
    EXPECT_FALSE(result.platformViewport.IsValid());
    EXPECT_FLOAT_EQ(result.dpiScale, 1.0F);
}

TEST(DguiDockRuntimeLifecycle, UnknownHostCapabilityFailsAtThePublicBoundary) {
    duct::dgui::test::ImGuiContextGuard guard(480.0F, 320.0F);
    NativeDockFixture fixture;
    auto fixtureInitialized = fixture.Initialize();
    ASSERT_TRUE(fixtureInitialized.IsOk()) << fixtureInitialized.GetError().Message();
    Runtime frameRuntime;
    DockRuntime dockRuntime;
    const auto hostId = HostId(1);
    const auto paneId = PaneId(11);
    const auto nodeId = NodeId(12);

    BeginNativeDockWindow();
    auto frameResult = duct::dgui::test::BeginFrame(frameRuntime, fixture.ui);
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetError().Message();
    auto frame = std::move(frameResult).Unwrap();
    auto host = dockRuntime.BeginHost(frame.Context(),
                                      {.id = hostId,
                                       .stableId = "duct.test.unknown-capability",
                                       .size = {.x = 440.0F, .y = 280.0F},
                                       .topology = SinglePaneTopology(hostId, paneId, nodeId),
                                       .capabilities = static_cast<DockHostCapability>(0x80U)});
    EXPECT_TRUE(host.IsErr());
    EXPECT_TRUE(frame.End().IsOk());
    EndNativeDockWindow();
}

TEST(DguiDockRuntimeLifecycle, OverlappingHostsFailAndEndedHostAllowsTheNextHost) {
    duct::dgui::test::ImGuiContextGuard guard(720.0F, 420.0F);
    NativeDockFixture fixture;
    auto fixtureInitialized = fixture.Initialize();
    ASSERT_TRUE(fixtureInitialized.IsOk()) << fixtureInitialized.GetError().Message();
    Runtime frameRuntime;
    DockRuntime dockRuntime;
    const auto firstHost = HostId(2);
    const auto secondHost = HostId(3);

    BeginNativeDockWindow();
    auto frameResult = duct::dgui::test::BeginFrame(frameRuntime, fixture.ui);
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetError().Message();
    auto frame = std::move(frameResult).Unwrap();
    auto first = dockRuntime.BeginHost(
        frame.Context(), {.id = firstHost,
                          .stableId = "duct.test.lifecycle.first",
                          .size = {.x = 300.0F, .y = 160.0F},
                          .topology = SinglePaneTopology(firstHost, PaneId(21), NodeId(22))});
    ASSERT_TRUE(first.IsOk()) << first.GetError().Message();
    auto overlap = dockRuntime.BeginHost(
        frame.Context(), {.id = secondHost,
                          .stableId = "duct.test.lifecycle.second",
                          .size = {.x = 300.0F, .y = 160.0F},
                          .topology = SinglePaneTopology(secondHost, PaneId(31), NodeId(32))});
    EXPECT_TRUE(overlap.IsErr());
    ASSERT_TRUE(first.Unwrap().End().IsOk());
    auto second = dockRuntime.BeginHost(
        frame.Context(), {.id = secondHost,
                          .stableId = "duct.test.lifecycle.second",
                          .size = {.x = 300.0F, .y = 160.0F},
                          .topology = SinglePaneTopology(secondHost, PaneId(31), NodeId(32))});
    ASSERT_TRUE(second.IsOk()) << second.GetError().Message();
    EXPECT_TRUE(second.Unwrap().End().IsOk());
    EXPECT_TRUE(frame.End().IsOk());
    EndNativeDockWindow();
}

TEST(DguiDockRuntimeLifecycle, ImplicitScopeRollbackLeavesRuntimeReusable) {
    duct::dgui::test::ImGuiContextGuard guard(480.0F, 320.0F);
    NativeDockFixture fixture;
    auto fixtureInitialized = fixture.Initialize();
    ASSERT_TRUE(fixtureInitialized.IsOk()) << fixtureInitialized.GetError().Message();
    Runtime frameRuntime;
    DockRuntime dockRuntime;
    const auto hostId = HostId(4);
    const auto paneId = PaneId(41);
    const auto nodeId = NodeId(42);
    const auto topology = SinglePaneTopology(hostId, paneId, nodeId);

    BeginNativeDockWindow();
    auto firstFrameResult = duct::dgui::test::BeginFrame(frameRuntime, fixture.ui);
    ASSERT_TRUE(firstFrameResult.IsOk()) << firstFrameResult.GetError().Message();
    auto firstFrame = std::move(firstFrameResult).Unwrap();
    {
        auto abandoned =
            dockRuntime.BeginHost(firstFrame.Context(), {.id = hostId,
                                                         .stableId = "duct.test.rollback",
                                                         .size = {440.0F, 280.0F},
                                                         .topology = topology});
        ASSERT_TRUE(abandoned.IsOk()) << abandoned.GetError().Message();
    }
    EXPECT_TRUE(firstFrame.End().IsOk());
    EndNativeDockWindow();

    BeginNativeDockWindow();
    auto secondFrameResult = duct::dgui::test::BeginFrame(frameRuntime, fixture.ui);
    ASSERT_TRUE(secondFrameResult.IsOk()) << secondFrameResult.GetError().Message();
    auto secondFrame = std::move(secondFrameResult).Unwrap();
    auto reused = dockRuntime.BeginHost(secondFrame.Context(), {.id = hostId,
                                                                .stableId = "duct.test.rollback",
                                                                .size = {440.0F, 280.0F},
                                                                .topology = topology});
    ASSERT_TRUE(reused.IsOk()) << reused.GetError().Message();
    EXPECT_TRUE(reused.Unwrap().End().IsOk());
    EXPECT_TRUE(secondFrame.End().IsOk());
    EndNativeDockWindow();
}

TEST(DguiDockRuntimeLifecycle, TypedPaneFocusRequestFocusesTheSubmittedPane) {
    duct::dgui::test::ImGuiContextGuard guard(480.0F, 320.0F);
    NativeDockFixture fixture;
    auto fixtureInitialized = fixture.Initialize();
    ASSERT_TRUE(fixtureInitialized.IsOk()) << fixtureInitialized.GetError().Message();
    Runtime frameRuntime;
    DockRuntime dockRuntime;
    const auto hostId = HostId(5);
    const auto firstPane = PaneId(51);
    const auto secondPane = PaneId(52);
    const auto nodeId = NodeId(53);
    const DockTopologySnapshot topology{
        .host = hostId,
        .root = nodeId,
        .nodes = {Leaf(nodeId.Value(), {firstPane, secondPane}, firstPane, true)},
        .panes = {Pane(firstPane.Value(), nodeId.Value(), true),
                  Pane(secondPane.Value(), nodeId.Value(), true)},
    };

    BeginNativeDockWindow();
    auto frameResult = duct::dgui::test::BeginFrame(frameRuntime, fixture.ui);
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetError().Message();
    auto frame = std::move(frameResult).Unwrap();
    auto host = dockRuntime.BeginHost(frame.Context(), {.id = hostId,
                                                        .stableId = "duct.test.focus",
                                                        .size = {440.0F, 280.0F},
                                                        .topology = topology,
                                                        .topologyRevision = 2});
    ASSERT_TRUE(host.IsOk()) << host.GetError().Message();
    ASSERT_TRUE(
        SubmitPane(dockRuntime, frame.Context(), hostId, firstPane, nodeId, "First", "focus.first")
            .IsOk());
    auto focused = dockRuntime.BeginPane(frame.Context(), {.host = hostId,
                                                           .id = secondPane,
                                                           .semanticNode = nodeId,
                                                           .title = "Second",
                                                           .stableWindowId = "focus.second",
                                                           .requestFocus = true});
    ASSERT_TRUE(focused.IsOk()) << focused.GetError().Message();
    auto focusedResult = focused.Unwrap().End();
    ASSERT_TRUE(focusedResult.IsOk()) << focusedResult.GetError().Message();
    EXPECT_TRUE(focusedResult.Unwrap().focused);
    EXPECT_TRUE(host.Unwrap().End().IsOk());
    EXPECT_TRUE(frame.End().IsOk());
    EndNativeDockWindow();
}

} // namespace
