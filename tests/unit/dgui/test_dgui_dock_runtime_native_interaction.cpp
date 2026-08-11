#include "tests/unit/dgui/dgui_dock_test_support.h"

#include <array>
#include <tuple>

namespace {

using namespace duct::dgui;
using namespace duct::dgui::test_support;

TEST(DguiDockRuntimeNativeInteraction, SameHostTabsRemainVisibleAndReorderableWithNoUndocking) {
    duct::dgui::test::ImGuiContextGuard guard(600.0F, 400.0F);
    NativeDockFixture fixture;
    DguiRuntime frameRuntime;
    DguiDockRuntime dockRuntime;
    const auto hostId = HostId(30);
    const auto nodeId = NodeId(300);
    const auto firstPane = PaneId(301);
    const auto secondPane = PaneId(302);
    const DguiDockTopologySnapshot topology{
        .host = hostId,
        .root = nodeId,
        .nodes = {Leaf(300, {firstPane, secondPane}, firstPane, true)},
        .panes = {Pane(301, 300, true), Pane(302, 300, true)},
    };

    const auto drawFrame = [&] {
        BeginNativeDockWindow();
        auto frameResult = duct::dgui::test::BeginFrame(frameRuntime, fixture.draw);
        ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetError().Message();
        auto frame = std::move(frameResult).Unwrap();
        auto host = dockRuntime.BeginHost(frame.Context(),
                                          {.id = hostId,
                                           .stableId = "duct.test.tab-host",
                                           .size = {560.0F, 340.0F},
                                           .topology = topology,
                                           .capabilities = DguiDockHostCapability::UserSplit});
        ASSERT_TRUE(host.IsOk()) << host.GetError().Message();
        for (const auto& [pane, title, stable] :
             std::array{std::tuple{firstPane, "First", "duct.test.tab.first"},
                        std::tuple{secondPane, "Second", "duct.test.tab.second"}}) {
            auto submitted =
                SubmitPane(dockRuntime, frame.Context(), hostId, pane, nodeId, title, stable);
            ASSERT_TRUE(submitted.IsOk()) << submitted.GetError().Message();
        }
        ASSERT_TRUE(host.Unwrap().End().IsOk());
        ASSERT_TRUE(frame.End().IsOk());
        EndNativeDockWindow();
    };
    drawFrame();
    drawFrame();

    ImGuiWindow* first = ImGui::FindWindowByName("First###duct.test.tab.first");
    ImGuiWindow* second = ImGui::FindWindowByName("Second###duct.test.tab.second");
    ASSERT_NE(first, nullptr);
    ASSERT_NE(second, nullptr);
    ASSERT_NE(first->DockNode, nullptr);
    ASSERT_EQ(first->DockNode, second->DockNode);
    ASSERT_NE(first->DockNode->TabBar, nullptr);
    ASSERT_EQ(first->DockNode->TabBar->Tabs.Size, 2);
    EXPECT_NE(first->DockNode->MergedFlags & ImGuiDockNodeFlags_NoUndocking, 0);

    const ImRect firstTab = first->DC.DockTabItemRect;
    const ImRect secondTab = second->DC.DockTabItemRect;
    const ImVec2 secondCenter = secondTab.GetCenter();
    const ImVec2 reorderTarget{firstTab.GetCenter().x, secondCenter.y};

    duct::dgui::test::QueueMousePosition(secondCenter.x, secondCenter.y);
    drawFrame();
    duct::dgui::test::QueuePrimaryMouseButton(true);
    drawFrame();
    duct::dgui::test::QueueMousePosition(reorderTarget.x, reorderTarget.y);
    drawFrame();
    drawFrame();
    duct::dgui::test::QueuePrimaryMouseButton(false);
    drawFrame();
    drawFrame();

    first = ImGui::FindWindowByName("First###duct.test.tab.first");
    second = ImGui::FindWindowByName("Second###duct.test.tab.second");
    ASSERT_NE(first, nullptr);
    ASSERT_NE(second, nullptr);
    ASSERT_EQ(first->DockNode, second->DockNode);
    ASSERT_NE(first->DockNode->TabBar, nullptr);
    ASSERT_EQ(first->DockNode->TabBar->Tabs.Size, 2);
    EXPECT_EQ(first->DockNode->TabBar->Tabs[0].ID, second->TabId);
    EXPECT_EQ(first->DockNode->TabBar->Tabs[1].ID, first->TabId);
    EXPECT_NE(first->DockNode->MergedFlags & ImGuiDockNodeFlags_NoUndocking, 0);

    auto captured = dockRuntime.Topology(hostId);
    ASSERT_TRUE(captured.IsOk()) << captured.GetError().Message();
    ASSERT_TRUE(captured.Unwrap().root.has_value());
    const auto root = std::ranges::find(captured.Unwrap().nodes, *captured.Unwrap().root,
                                        &DguiDockSemanticNode::id);
    ASSERT_NE(root, captured.Unwrap().nodes.end());
    const auto* leaf = std::get_if<DguiDockLeafNode>(&root->content);
    ASSERT_NE(leaf, nullptr);
    EXPECT_EQ(leaf->tabs, (std::vector{secondPane, firstPane}));
}

TEST(DguiDockRuntimeNativeInteraction, ResizeAndRepeatedCaptureKeepAValidStableSnapshot) {
    duct::dgui::test::ImGuiContextGuard guard(720.0F, 520.0F);
    NativeDockFixture fixture;
    DguiRuntime frameRuntime;
    DguiDockRuntime dockRuntime;
    const auto hostId = HostId(31);
    const auto root = NodeId(310);
    const auto firstLeaf = NodeId(311);
    const auto secondLeaf = NodeId(312);
    const auto firstPane = PaneId(3111);
    const auto secondPane = PaneId(3121);
    const DguiDockTopologySnapshot topology{
        .host = hostId,
        .root = root,
        .nodes = {Split(310, firstLeaf, secondLeaf, 0.5F, DguiDockSplitAxis::Horizontal),
                  Leaf(311, {firstPane}, firstPane, true), Leaf(312, {secondPane}, secondPane)},
        .panes = {Pane(3111, 311, true), Pane(3121, 312, true)},
    };

    std::optional<DguiDockTopologySnapshot> previous;
    for (const auto size :
         std::array{DguiVec2{680.0F, 460.0F}, DguiVec2{240.0F, 120.0F}, DguiVec2{680.0F, 460.0F}}) {
        BeginNativeDockWindow(size.x + 40.0F, size.y + 40.0F);
        auto frameResult = duct::dgui::test::BeginFrame(frameRuntime, fixture.draw);
        ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetError().Message();
        auto frame = std::move(frameResult).Unwrap();
        auto host = dockRuntime.BeginHost(frame.Context(),
                                          {.id = hostId,
                                           .stableId = "duct.test.resize-host",
                                           .size = size,
                                           .topology = topology,
                                           .capabilities = DguiDockHostCapability::UserSplit});
        ASSERT_TRUE(host.IsOk()) << host.GetError().Message();
        auto first = SubmitPane(dockRuntime, frame.Context(), hostId, firstPane, firstLeaf, "First",
                                "duct.test.resize.first");
        auto second = SubmitPane(dockRuntime, frame.Context(), hostId, secondPane, secondLeaf,
                                 "Second", "duct.test.resize.second");
        ASSERT_TRUE(first.IsOk()) << first.GetError().Message();
        ASSERT_TRUE(second.IsOk()) << second.GetError().Message();
        ASSERT_TRUE(host.Unwrap().End().IsOk());
        auto captured = dockRuntime.Topology(hostId);
        ASSERT_TRUE(captured.IsOk()) << captured.GetError().Message();
        EXPECT_TRUE(ValidateDguiDockTopology(captured.Unwrap()).IsOk());
        if (previous.has_value()) {
            EXPECT_EQ(captured.Unwrap().host, previous->host);
            EXPECT_EQ(captured.Unwrap().panes.size(), previous->panes.size());
        }
        previous = captured.Unwrap();
        ASSERT_TRUE(frame.End().IsOk());
        EndNativeDockWindow();
    }
}

} // namespace
