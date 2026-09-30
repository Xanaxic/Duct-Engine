#include "tests/unit/dgui/dgui_dock_test_support.h"

#include <algorithm>
#include <array>
#include <tuple>

namespace {

using namespace duct::dgui;
using namespace duct::dgui::test_support;

struct SameHostMaterialization {
    ImGuiWindow* first = nullptr;
    ImGuiWindow* second = nullptr;
};

[[nodiscard]] auto NativeRoot(ImGuiDockNode* node) noexcept -> ImGuiDockNode* {
    while (node != nullptr && node->ParentNode != nullptr) {
        node = node->ParentNode;
    }
    return node;
}

[[nodiscard]] auto NativeWindowPayload() noexcept -> ImGuiWindow* {
    const ImGuiPayload* payload = ImGui::GetDragDropPayload();
    if (payload == nullptr || !payload->IsDataType(IMGUI_PAYLOAD_TYPE_WINDOW) ||
        payload->Data == nullptr) {
        return nullptr;
    }
    return *static_cast<ImGuiWindow**>(payload->Data);
}

[[nodiscard]] auto
DrawSameHost(Runtime& frameRuntime, DockRuntime& dockRuntime, NativeDockFixture& fixture,
             const DockTopologySnapshot& topology,
             DockHostCapability capabilities = DockHostCapability::UserSplit |
                                               DockHostCapability::NativeTabExtraction,
             DockSemanticNodeId firstNode = NodeId(4010),
             DockSemanticNodeId secondNode = NodeId(4020),
             std::optional<DockSplitResizePolicy> splitResize = std::nullopt,
             Vec2 hostSize = {560.0F, 340.0F}) -> duct::Result<SameHostMaterialization> {
    BeginNativeDockWindow(hostSize.x + 40.0F, hostSize.y + 60.0F);
    DUCT_TRY_ASSIGN(auto frame, duct::dgui::test::BeginFrame(frameRuntime, fixture.ui));
    DUCT_TRY_ASSIGN(auto host, dockRuntime.BeginHost(
                                   frame.Context(), {.id = topology.host,
                                                     .stableId = "duct.test.native-extraction-host",
                                                     .size = hostSize,
                                                     .topology = topology,
                                                     .capabilities = capabilities,
                                                     .splitResize = splitResize}));
    DUCT_TRY_ASSIGN(const auto first,
                    SubmitPane(dockRuntime, frame.Context(), topology.host, PaneId(401), firstNode,
                               "First", "duct.test.native-extraction.first"));
    DUCT_TRY_ASSIGN(const auto second,
                    SubmitPane(dockRuntime, frame.Context(), topology.host, PaneId(402), secondNode,
                               "Second", "duct.test.native-extraction.second"));
    static_cast<void>(first);
    static_cast<void>(second);
    ImGuiWindow* firstWindow = ImGui::FindWindowByName("First###duct.test.native-extraction.first");
    ImGuiWindow* secondWindow =
        ImGui::FindWindowByName("Second###duct.test.native-extraction.second");
    DUCT_TRY(host.End());
    SameHostMaterialization materialized{
        .first = firstWindow,
        .second = secondWindow,
    };
    DUCT_TRY_ASSIGN(const auto stats, frame.End());
    static_cast<void>(stats);
    EndNativeDockWindow();
    return duct::Result<SameHostMaterialization>::Ok(materialized);
}

[[nodiscard]] auto ExtractionTopology() -> DockTopologySnapshot {
    return {
        .host = HostId(40),
        .root = NodeId(400),
        .nodes = {Split(400, NodeId(4010), NodeId(4020), 0.5F, DockSplitAxis::Horizontal),
                  Leaf(4010, {PaneId(401)}, PaneId(401)), Leaf(4020, {PaneId(402)}, PaneId(402))},
        .panes = {Pane(401, 4010, true), Pane(402, 4020, true)},
    };
}

TEST(DguiDockRuntimeNativeInteraction, SameHostTabsRemainVisibleAndReorderableWithNoUndocking) {
    duct::dgui::test::ImGuiContextGuard guard(600.0F, 400.0F);
    NativeDockFixture fixture;
    auto fixtureInitialized = fixture.Initialize();
    ASSERT_TRUE(fixtureInitialized.IsOk()) << fixtureInitialized.GetError().Message();
    Runtime frameRuntime;
    DockRuntime dockRuntime;
    const auto hostId = HostId(30);
    const auto nodeId = NodeId(300);
    const auto firstPane = PaneId(301);
    const auto secondPane = PaneId(302);
    const DockTopologySnapshot topology{
        .host = hostId,
        .root = nodeId,
        .nodes = {Leaf(300, {firstPane, secondPane}, firstPane, true)},
        .panes = {Pane(301, 300, true), Pane(302, 300, true)},
    };

    const auto drawFrame = [&] {
        BeginNativeDockWindow();
        auto frameResult = duct::dgui::test::BeginFrame(frameRuntime, fixture.ui);
        ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetError().Message();
        auto frame = std::move(frameResult).Unwrap();
        auto host =
            dockRuntime.BeginHost(frame.Context(), {.id = hostId,
                                                    .stableId = "duct.test.tab-host",
                                                    .size = {560.0F, 340.0F},
                                                    .topology = topology,
                                                    .capabilities = DockHostCapability::UserSplit});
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
    const auto root =
        std::ranges::find(captured.Unwrap().nodes, *captured.Unwrap().root, &DockSemanticNode::id);
    ASSERT_NE(root, captured.Unwrap().nodes.end());
    const auto* leaf = std::get_if<DockLeafNode>(&root->content);
    ASSERT_NE(leaf, nullptr);
    EXPECT_EQ(leaf->tabs, (std::vector{secondPane, firstPane}));
}

TEST(DguiDockRuntimeNativeInteraction, SplitResizeFloorStopsLiveDragAtScaledMinimum) {
    for (const float userScale : {1.0F, 1.25F, 1.5F}) {
        SCOPED_TRACE(userScale);
        duct::dgui::test::ImGuiContextGuard guard(760.0F, 660.0F);
        NativeDockFixture fixture;
        auto fixtureInitialized = fixture.Initialize({.themeFramebufferScale = userScale,
                                                      .drawScale = {.framebufferScale = 1.0F,
                                                                    .userScale = userScale,
                                                                    .fontRasterScale = userScale}});
        ASSERT_TRUE(fixtureInitialized.IsOk()) << fixtureInitialized.GetError().Message();
        ImGui::GetIO().ConfigInputTrickleEventQueue = false;
        Runtime frameRuntime;
        DockRuntime dockRuntime;
        const auto host = HostId(41);
        const auto root = NodeId(410);
        const auto firstNode = NodeId(411);
        const auto secondNode = NodeId(412);
        const DockTopologySnapshot topology{
            .host = host,
            .root = root,
            .nodes = {Split(410, firstNode, secondNode, 0.5F, DockSplitAxis::Vertical),
                      Leaf(411, {PaneId(411)}, PaneId(411), true),
                      Leaf(412, {PaneId(412)}, PaneId(412))},
            .panes = {Pane(411, 411, true), Pane(412, 412, true)},
        };
        SameHostMaterialization materialized;
        const auto drawFrame = [&] {
            auto drawn = DrawSameHost(frameRuntime, dockRuntime, fixture, topology,
                                      DockHostCapability::UserSplit, firstNode, secondNode,
                                      DockSplitResizePolicy{.axis = DockSplitAxis::Vertical,
                                                            .minimumPaneExtentLogical = 120.0F},
                                      {680.0F, 600.0F});
            ASSERT_TRUE(drawn.IsOk()) << drawn.GetError().Message();
            materialized = drawn.Unwrap();
        };
        const auto inputFrame = [&](ImVec2 position, std::optional<bool> primaryDown) {
            duct::dgui::test::QueueMousePosition(position.x, position.y);
            if (primaryDown.has_value()) {
                duct::dgui::test::QueuePrimaryMouseButton(*primaryDown);
            }
            drawFrame();
        };

        drawFrame();
        drawFrame();
        ASSERT_NE(materialized.first, nullptr);
        ASSERT_NE(materialized.first->DockNode, nullptr);
        ImGuiDockNode* nativeRoot = NativeRoot(materialized.first->DockNode);
        ASSERT_NE(nativeRoot, nullptr);
        ASSERT_NE(nativeRoot->ChildNodes[0], nullptr);
        ASSERT_NE(nativeRoot->ChildNodes[1], nullptr);
        const ImVec2 splitter{nativeRoot->Pos.x + nativeRoot->Size.x * 0.5F,
                              nativeRoot->ChildNodes[0]->Pos.y + nativeRoot->ChildNodes[0]->Size.y};
        inputFrame(splitter, false);
        inputFrame(splitter, true);
        inputFrame({splitter.x, nativeRoot->Pos.y + nativeRoot->Size.y - 1.0F}, std::nullopt);

        nativeRoot = NativeRoot(materialized.first->DockNode);
        const float expectedFloor = 120.0F * userScale;
        EXPECT_GE(nativeRoot->ChildNodes[1]->Size.y, expectedFloor - 1.0F);
        EXPECT_TRUE(ImGui::IsMouseDown(ImGuiMouseButton_Left));

        inputFrame({splitter.x, nativeRoot->Pos.y + nativeRoot->Size.y - 1.0F}, false);
        nativeRoot = NativeRoot(materialized.first->DockNode);
        EXPECT_GE(nativeRoot->ChildNodes[1]->Size.y, expectedFloor - 1.0F);
    }
}

TEST(DguiDockRuntimeNativeInteraction, DetachedNativeDockNodeIsCapturedAsRawFloating) {
    duct::dgui::test::ImGuiContextGuard guard(640.0F, 440.0F);
    NativeDockFixture fixture;
    auto fixtureInitialized = fixture.Initialize();
    ASSERT_TRUE(fixtureInitialized.IsOk()) << fixtureInitialized.GetError().Message();
    ImGui::GetIO().ConfigInputTrickleEventQueue = false;
    Runtime frameRuntime;
    DockRuntime dockRuntime;
    const auto topology = ExtractionTopology();
    SameHostMaterialization materialized;
    const auto drawFrame = [&] {
        auto drawn = DrawSameHost(frameRuntime, dockRuntime, fixture, topology,
                                  DockHostCapability::NativeTabExtraction);
        ASSERT_TRUE(drawn.IsOk()) << drawn.GetError().Message();
        materialized = drawn.Unwrap();
    };
    drawFrame();
    drawFrame();
    ASSERT_NE(materialized.first, nullptr);

    const ImVec2 source = materialized.first->DC.DockTabItemRect.GetCenter();
    duct::dgui::test::QueueMousePosition(source.x, source.y);
    duct::dgui::test::QueuePrimaryMouseButton(false);
    drawFrame();
    duct::dgui::test::QueuePrimaryMouseButton(true);
    drawFrame();
    duct::dgui::test::QueueMousePosition(source.x, 390.0F);
    drawFrame();
    drawFrame();
    drawFrame();

    const auto captured = dockRuntime.Topology(topology.host);
    ASSERT_TRUE(captured.IsOk()) << captured.GetError().Message();
    const auto first =
        std::ranges::find(captured.Unwrap().panes, PaneId(401), &DockPaneTopology::id);
    ASSERT_NE(first, captured.Unwrap().panes.end());
    EXPECT_FALSE(first->docked);
    EXPECT_TRUE(first->rawFloating);
    EXPECT_FALSE(first->semanticNode.has_value());
}

TEST(DguiDockRuntimeNativeInteraction, NativeTabExtractionCanCreateSameHostSplit) {
    duct::dgui::test::ImGuiContextGuard guard(640.0F, 440.0F);
    NativeDockFixture fixture;
    auto fixtureInitialized = fixture.Initialize();
    ASSERT_TRUE(fixtureInitialized.IsOk()) << fixtureInitialized.GetError().Message();
    ImGui::GetIO().ConfigInputTrickleEventQueue = false;
    Runtime frameRuntime;
    DockRuntime dockRuntime;
    const auto topology = ExtractionTopology();
    SameHostMaterialization materialized;
    const auto drawFrame = [&] {
        auto drawn = DrawSameHost(frameRuntime, dockRuntime, fixture, topology);
        ASSERT_TRUE(drawn.IsOk()) << drawn.GetError().Message();
        materialized = drawn.Unwrap();
    };
    drawFrame();
    drawFrame();
    ASSERT_NE(materialized.first, nullptr);
    ASSERT_NE(materialized.second, nullptr);

    const ImVec2 source = materialized.first->DC.DockTabItemRect.GetCenter();
    const auto inputFrame = [&](ImVec2 position, std::optional<bool> primaryDown) {
        duct::dgui::test::QueueMousePosition(position.x, position.y);
        if (primaryDown.has_value()) {
            duct::dgui::test::QueuePrimaryMouseButton(*primaryDown);
        }
        drawFrame();
    };
    inputFrame(source, false);
    inputFrame(source, true);
    inputFrame({source.x + 32.0F, source.y + 24.0F}, std::nullopt);
    inputFrame({source.x + 32.0F, source.y + 24.0F}, std::nullopt);
    ASSERT_NE(materialized.second, nullptr);
    ASSERT_NE(materialized.second->DockNode, nullptr);
    ASSERT_NE(materialized.second->DockNode->HostWindow, nullptr);
    ASSERT_NE(materialized.first, nullptr);
    ImGuiDockNode* targetRoot = NativeRoot(materialized.second->DockNode);
    ASSERT_NE(targetRoot, nullptr);
    ImVec2 target;
    ASSERT_TRUE(ImGui::DockContextCalcDropPosForDocking(materialized.second->DockNode->HostWindow,
                                                        targetRoot, materialized.first, nullptr,
                                                        ImGuiDir_Right, true, &target));
    inputFrame(target, std::nullopt);
    ImGuiWindow* payload = NativeWindowPayload();
    ASSERT_NE(payload, nullptr);
    ASSERT_TRUE(ImGui::DockContextCalcDropPosForDocking(
        materialized.second->DockNode->HostWindow, targetRoot, payload, payload->DockNodeAsHost,
        ImGuiDir_Right, true, &target));
    inputFrame(target, std::nullopt);
    inputFrame(target, std::nullopt);
    ASSERT_TRUE(GImGui->DragDropActive)
        << "moving=" << (GImGui->MovingWindow != nullptr ? GImGui->MovingWindow->Name : "null")
        << " hovered-under="
        << (GImGui->HoveredWindowUnderMovingWindow != nullptr
                ? GImGui->HoveredWindowUnderMovingWindow->Name
                : "null");
    ASSERT_NE(GImGui->DragDropAcceptIdCurr, 0U)
        << "hovered-under="
        << (GImGui->HoveredWindowUnderMovingWindow != nullptr
                ? GImGui->HoveredWindowUnderMovingWindow->Name
                : "null");
    inputFrame(target, false);
    for (int frame = 0; frame < 3 && GImGui->DragDropActive; ++frame) {
        inputFrame(target, std::nullopt);
    }
    EXPECT_FALSE(GImGui->DragDropActive);
    inputFrame(target, std::nullopt);
    inputFrame(target, std::nullopt);

    ASSERT_NE(materialized.first, nullptr);
    ASSERT_NE(materialized.second, nullptr);
    ASSERT_NE(materialized.first->DockNode, nullptr);
    ASSERT_NE(materialized.second->DockNode, nullptr);
    EXPECT_NE(materialized.first->DockNode, materialized.second->DockNode);
    const auto captured = dockRuntime.Topology(topology.host);
    ASSERT_TRUE(captured.IsOk()) << captured.GetError().Message();
    EXPECT_TRUE(std::ranges::any_of(captured.Unwrap().nodes, [](const auto& node) {
        return std::holds_alternative<DockSplitNode>(node.content);
    }));
    EXPECT_TRUE(std::ranges::all_of(captured.Unwrap().panes, [](const auto& pane) {
        return pane.docked && !pane.rawFloating;
    }));
}

TEST(DguiDockRuntimeNativeInteraction, NativeTabExtractionCanCreateSameHostTabGroup) {
    duct::dgui::test::ImGuiContextGuard guard(640.0F, 440.0F);
    NativeDockFixture fixture;
    auto fixtureInitialized = fixture.Initialize();
    ASSERT_TRUE(fixtureInitialized.IsOk()) << fixtureInitialized.GetError().Message();
    ImGui::GetIO().ConfigInputTrickleEventQueue = false;
    Runtime frameRuntime;
    DockRuntime dockRuntime;
    auto topology = ExtractionTopology();
    SameHostMaterialization materialized;
    const auto drawFrame = [&] {
        const auto first = std::ranges::find(topology.panes, PaneId(401), &DockPaneTopology::id);
        const auto second = std::ranges::find(topology.panes, PaneId(402), &DockPaneTopology::id);
        ASSERT_NE(first, topology.panes.end());
        ASSERT_NE(second, topology.panes.end());
        ASSERT_TRUE(first->semanticNode.has_value());
        ASSERT_TRUE(second->semanticNode.has_value());
        auto drawn = DrawSameHost(frameRuntime, dockRuntime, fixture, topology,
                                  DockHostCapability::NativeTabExtraction, *first->semanticNode,
                                  *second->semanticNode);
        ASSERT_TRUE(drawn.IsOk()) << drawn.GetError().Message();
        materialized = drawn.Unwrap();
    };
    drawFrame();
    drawFrame();
    ASSERT_NE(materialized.first, nullptr);
    ASSERT_NE(materialized.second, nullptr);

    const ImVec2 source = materialized.first->DC.DockTabItemRect.GetCenter();
    const auto inputFrame = [&](ImVec2 position, std::optional<bool> primaryDown) {
        duct::dgui::test::QueueMousePosition(position.x, position.y);
        if (primaryDown.has_value()) {
            duct::dgui::test::QueuePrimaryMouseButton(*primaryDown);
        }
        drawFrame();
    };
    inputFrame(source, false);
    inputFrame(source, true);
    inputFrame({source.x + 32.0F, source.y + 24.0F}, std::nullopt);
    inputFrame({source.x + 32.0F, source.y + 24.0F}, std::nullopt);
    ASSERT_NE(materialized.second, nullptr);
    ASSERT_NE(materialized.second->DockNode, nullptr);
    ASSERT_NE(materialized.second->DockNode->HostWindow, nullptr);
    ASSERT_NE(materialized.second->DockNode->TabBar, nullptr);
    ASSERT_NE(materialized.first, nullptr);
    ImVec2 target = materialized.second->DockNode->TabBar->BarRect.GetCenter();
    inputFrame(target, std::nullopt);
    ASSERT_NE(NativeWindowPayload(), nullptr);
    ASSERT_NE(materialized.second, nullptr);
    ASSERT_NE(materialized.second->DockNode, nullptr);
    ASSERT_NE(materialized.second->DockNode->TabBar, nullptr);
    target = materialized.second->DockNode->TabBar->BarRect.GetCenter();
    inputFrame(target, std::nullopt);
    inputFrame(target, std::nullopt);
    ASSERT_TRUE(GImGui->DragDropActive)
        << "moving=" << (GImGui->MovingWindow != nullptr ? GImGui->MovingWindow->Name : "null")
        << " hovered-under="
        << (GImGui->HoveredWindowUnderMovingWindow != nullptr
                ? GImGui->HoveredWindowUnderMovingWindow->Name
                : "null");
    ASSERT_NE(GImGui->DragDropAcceptIdCurr, 0U)
        << "hovered-under="
        << (GImGui->HoveredWindowUnderMovingWindow != nullptr
                ? GImGui->HoveredWindowUnderMovingWindow->Name
                : "null");
    inputFrame(target, false);
    for (int frame = 0; frame < 3 && GImGui->DragDropActive; ++frame) {
        inputFrame(target, std::nullopt);
    }
    EXPECT_FALSE(GImGui->DragDropActive);
    auto canonical = dockRuntime.Topology(topology.host);
    ASSERT_TRUE(canonical.IsOk()) << canonical.GetError().Message();
    for (int frame = 0;
         frame < 3 && (std::ranges::any_of(
                           canonical.Unwrap().nodes,
                           [](const auto& node) {
                               return std::holds_alternative<DockSplitNode>(node.content);
                           }) ||
                       std::ranges::any_of(
                           canonical.Unwrap().panes,
                           [](const auto& pane) {
                               return !pane.docked || pane.rawFloating ||
                                      !pane.semanticNode.has_value();
                           }));
         ++frame) {
        inputFrame(target, std::nullopt);
        canonical = dockRuntime.Topology(topology.host);
        ASSERT_TRUE(canonical.IsOk()) << canonical.GetError().Message();
    }
    EXPECT_TRUE(std::ranges::none_of(canonical.Unwrap().nodes, [](const auto& node) {
        return std::holds_alternative<DockSplitNode>(node.content);
    }));
    ASSERT_EQ(canonical.Unwrap().nodes.size(), 1U);
    EXPECT_EQ(canonical.Unwrap().root, NodeId(4020));
    EXPECT_EQ(canonical.Unwrap().nodes.front().id, NodeId(4020));
    EXPECT_TRUE(std::ranges::all_of(canonical.Unwrap().panes, [](const auto& pane) {
        return pane.docked && !pane.rawFloating && pane.semanticNode.has_value();
    }));
    topology = canonical.Unwrap();
    inputFrame(target, std::nullopt);
    inputFrame(target, std::nullopt);

    ASSERT_NE(materialized.first, nullptr);
    ASSERT_NE(materialized.second, nullptr);
    ASSERT_NE(materialized.first->DockNode, nullptr);
    EXPECT_EQ(materialized.first->DockNode, materialized.second->DockNode);
    EXPECT_TRUE(materialized.first->DockNode->IsLeafNode());
    ASSERT_NE(materialized.first->DockNode->TabBar, nullptr);
    EXPECT_EQ(materialized.first->DockNode->TabBar->Tabs.Size, 2);
    const auto captured = dockRuntime.Topology(topology.host);
    ASSERT_TRUE(captured.IsOk()) << captured.GetError().Message();
    EXPECT_TRUE(std::ranges::all_of(captured.Unwrap().panes, [](const auto& pane) {
        return pane.docked && !pane.rawFloating;
    }));
}

TEST(DguiDockRuntimeNativeInteraction, NativeTabMergePreservesOuterTargetLeafIdentity) {
    duct::dgui::test::ImGuiContextGuard guard(640.0F, 440.0F);
    NativeDockFixture fixture;
    auto fixtureInitialized = fixture.Initialize();
    ASSERT_TRUE(fixtureInitialized.IsOk()) << fixtureInitialized.GetError().Message();
    ImGui::GetIO().ConfigInputTrickleEventQueue = false;
    Runtime frameRuntime;
    DockRuntime dockRuntime;
    const auto topology = ExtractionTopology();
    SameHostMaterialization materialized;
    const auto drawFrame = [&] {
        auto drawn =
            DrawSameHost(frameRuntime, dockRuntime, fixture, topology,
                         DockHostCapability::NativeTabExtraction, NodeId(4010), NodeId(4020));
        ASSERT_TRUE(drawn.IsOk()) << drawn.GetError().Message();
        materialized = drawn.Unwrap();
    };
    const auto inputFrame = [&](ImVec2 position, std::optional<bool> primaryDown) {
        duct::dgui::test::QueueMousePosition(position.x, position.y);
        if (primaryDown.has_value()) {
            duct::dgui::test::QueuePrimaryMouseButton(*primaryDown);
        }
        drawFrame();
    };

    drawFrame();
    drawFrame();
    ASSERT_NE(materialized.first, nullptr);
    ASSERT_NE(materialized.second, nullptr);
    const ImVec2 source = materialized.second->DC.DockTabItemRect.GetCenter();
    inputFrame(source, false);
    inputFrame(source, true);
    inputFrame({source.x - 32.0F, source.y + 24.0F}, std::nullopt);
    inputFrame({source.x - 32.0F, source.y + 24.0F}, std::nullopt);
    ASSERT_NE(materialized.first, nullptr);
    ASSERT_NE(materialized.first->DockNode, nullptr);
    ASSERT_NE(materialized.first->DockNode->TabBar, nullptr);
    ImVec2 target = materialized.first->DockNode->TabBar->BarRect.GetCenter();
    inputFrame(target, std::nullopt);
    ASSERT_NE(NativeWindowPayload(), nullptr);
    target = materialized.first->DockNode->TabBar->BarRect.GetCenter();
    inputFrame(target, std::nullopt);
    inputFrame(target, std::nullopt);
    ASSERT_NE(GImGui->DragDropAcceptIdCurr, 0U);
    inputFrame(target, false);
    for (int frame = 0; frame < 3 && GImGui->DragDropActive; ++frame) {
        inputFrame(target, std::nullopt);
    }
    EXPECT_FALSE(GImGui->DragDropActive);

    auto canonical = dockRuntime.Topology(topology.host);
    ASSERT_TRUE(canonical.IsOk()) << canonical.GetError().Message();
    for (int frame = 0;
         frame < 3 &&
         std::ranges::any_of(
             canonical.Unwrap().nodes,
             [](const auto& node) { return std::holds_alternative<DockSplitNode>(node.content); });
         ++frame) {
        inputFrame(target, std::nullopt);
        canonical = dockRuntime.Topology(topology.host);
        ASSERT_TRUE(canonical.IsOk()) << canonical.GetError().Message();
    }
    ASSERT_EQ(canonical.Unwrap().nodes.size(), 1U);
    EXPECT_EQ(canonical.Unwrap().root, NodeId(4010));
    EXPECT_EQ(canonical.Unwrap().nodes.front().id, NodeId(4010));
    EXPECT_TRUE(std::ranges::all_of(canonical.Unwrap().panes, [](const auto& pane) {
        return pane.docked && !pane.rawFloating && pane.semanticNode == NodeId(4010);
    }));
}

TEST(DguiDockRuntimeNativeInteraction, ResizeAndRepeatedCaptureKeepAValidStableSnapshot) {
    duct::dgui::test::ImGuiContextGuard guard(720.0F, 520.0F);
    NativeDockFixture fixture;
    auto fixtureInitialized = fixture.Initialize();
    ASSERT_TRUE(fixtureInitialized.IsOk()) << fixtureInitialized.GetError().Message();
    Runtime frameRuntime;
    DockRuntime dockRuntime;
    const auto hostId = HostId(31);
    const auto root = NodeId(310);
    const auto firstLeaf = NodeId(311);
    const auto secondLeaf = NodeId(312);
    const auto firstPane = PaneId(3111);
    const auto secondPane = PaneId(3121);
    const DockTopologySnapshot topology{
        .host = hostId,
        .root = root,
        .nodes = {Split(310, firstLeaf, secondLeaf, 0.5F, DockSplitAxis::Horizontal),
                  Leaf(311, {firstPane}, firstPane, true), Leaf(312, {secondPane}, secondPane)},
        .panes = {Pane(3111, 311, true), Pane(3121, 312, true)},
    };

    std::optional<DockTopologySnapshot> previous;
    for (const auto size :
         std::array{Vec2{680.0F, 460.0F}, Vec2{240.0F, 120.0F}, Vec2{680.0F, 460.0F}}) {
        BeginNativeDockWindow(size.x + 40.0F, size.y + 40.0F);
        auto frameResult = duct::dgui::test::BeginFrame(frameRuntime, fixture.ui);
        ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetError().Message();
        auto frame = std::move(frameResult).Unwrap();
        auto host =
            dockRuntime.BeginHost(frame.Context(), {.id = hostId,
                                                    .stableId = "duct.test.resize-host",
                                                    .size = size,
                                                    .topology = topology,
                                                    .capabilities = DockHostCapability::UserSplit});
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
        EXPECT_TRUE(ValidateDockTopology(captured.Unwrap()).IsOk());
        if (previous.has_value()) {
            EXPECT_EQ(captured.Unwrap().host, previous->host);
            EXPECT_EQ(captured.Unwrap().panes.size(), previous->panes.size());
        }
        previous = captured.Unwrap();
        ASSERT_TRUE(frame.End().IsOk());
        EndNativeDockWindow();
    }
}

TEST(DguiDockRuntimeNativeInteraction, LeadingAccessoryDoesNotMaterializeForSingleTabLeaf) {
    duct::dgui::test::ImGuiContextGuard guard(600.0F, 400.0F);
    NativeDockFixture fixture;
    auto fixtureInitialized = fixture.Initialize();
    ASSERT_TRUE(fixtureInitialized.IsOk()) << fixtureInitialized.GetError().Message();
    Runtime frameRuntime;
    DockRuntime dockRuntime;
    const auto hostId = HostId(50);
    const auto nodeId = NodeId(500);
    const auto paneId = PaneId(501);
    const auto topology = SinglePaneTopology(hostId, paneId, nodeId);

    DockTabWellLeadingAccessoryResult accessory{};
    const auto drawFrame = [&] {
        BeginNativeDockWindow();
        auto frameResult = duct::dgui::test::BeginFrame(frameRuntime, fixture.ui);
        ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetError().Message();
        auto frame = std::move(frameResult).Unwrap();
        auto host = dockRuntime.BeginHost(frame.Context(),
                                          {.id = hostId,
                                           .stableId = "duct.test.single-tab-leading-accessory",
                                           .size = {560.0F, 340.0F},
                                           .topology = topology,
                                           .capabilities = DockHostCapability::UserSplit});
        ASSERT_TRUE(host.IsOk()) << host.GetError().Message();
        auto pane = SubmitPane(dockRuntime, frame.Context(), hostId, paneId, nodeId, "Only",
                               "duct.test.single-tab-leading-accessory.only");
        ASSERT_TRUE(pane.IsOk()) << pane.GetError().Message();
        auto submitted = dockRuntime.SubmitTabWellLeadingAccessory(
            frame.Context(), {.host = hostId,
                              .semanticNode = nodeId,
                              .id = {.value = "duct.test.single-tab-leading-accessory.control"},
                              .width = 22.0F,
                              .iconSize = 12.0F});
        ASSERT_TRUE(submitted.IsOk()) << submitted.GetError().Message();
        accessory = submitted.Unwrap();
        ASSERT_TRUE(host.Unwrap().End().IsOk());
        ASSERT_TRUE(frame.End().IsOk());
        EndNativeDockWindow();
    };

    drawFrame();
    drawFrame();

    EXPECT_FALSE(accessory.visible);
    EXPECT_FLOAT_EQ(accessory.accessoryRect.Width(), 0.0F);
}

TEST(DguiDockRuntimeNativeInteraction, LeadingAccessoryReportsInteractionWithoutTopologyEvents) {
    duct::dgui::test::ImGuiContextGuard guard(600.0F, 400.0F);
    NativeDockFixture fixture;
    auto fixtureInitialized = fixture.Initialize();
    ASSERT_TRUE(fixtureInitialized.IsOk()) << fixtureInitialized.GetError().Message();
    ImGui::GetIO().ConfigInputTrickleEventQueue = false;
    Runtime frameRuntime;
    DockRuntime dockRuntime;
    const auto hostId = HostId(51);
    const auto nodeId = NodeId(510);
    const auto firstPane = PaneId(511);
    const auto secondPane = PaneId(512);
    const DockTopologySnapshot topology{
        .host = hostId,
        .root = nodeId,
        .nodes = {Leaf(510, {firstPane, secondPane}, firstPane, true)},
        .panes = {Pane(511, 510, true), Pane(512, 510, true)},
    };

    DockTabWellLeadingAccessoryResult accessory{};
    std::vector<DockTopologyEvent> events;
    const auto drawFrame = [&] {
        BeginNativeDockWindow();
        auto frameResult = duct::dgui::test::BeginFrame(frameRuntime, fixture.ui);
        ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetError().Message();
        auto frame = std::move(frameResult).Unwrap();
        auto host = dockRuntime.BeginHost(frame.Context(),
                                          {.id = hostId,
                                           .stableId = "duct.test.multi-tab-leading-accessory",
                                           .size = {560.0F, 340.0F},
                                           .topology = topology,
                                           .capabilities = DockHostCapability::UserSplit});
        ASSERT_TRUE(host.IsOk()) << host.GetError().Message();
        auto first = SubmitPane(dockRuntime, frame.Context(), hostId, firstPane, nodeId, "First",
                                "duct.test.multi-tab-leading-accessory.first");
        auto second = SubmitPane(dockRuntime, frame.Context(), hostId, secondPane, nodeId, "Second",
                                 "duct.test.multi-tab-leading-accessory.second");
        ASSERT_TRUE(first.IsOk()) << first.GetError().Message();
        ASSERT_TRUE(second.IsOk()) << second.GetError().Message();
        auto submitted = dockRuntime.SubmitTabWellLeadingAccessory(
            frame.Context(), {.host = hostId,
                              .semanticNode = nodeId,
                              .id = {.value = "duct.test.multi-tab-leading-accessory.control"},
                              .width = 22.0F,
                              .iconSize = 12.0F});
        ASSERT_TRUE(submitted.IsOk()) << submitted.GetError().Message();
        accessory = submitted.Unwrap();
        ASSERT_TRUE(host.Unwrap().End().IsOk());
        auto consumed = dockRuntime.ConsumeTopologyEvents(hostId);
        ASSERT_TRUE(consumed.IsOk()) << consumed.GetError().Message();
        events = consumed.Unwrap();
        ASSERT_TRUE(frame.End().IsOk());
        EndNativeDockWindow();
    };

    drawFrame();
    drawFrame();
    drawFrame();
    ASSERT_TRUE(accessory.visible);
    EXPECT_NEAR(accessory.accessoryRect.Width(), 22.0F, 0.5F);
    ImGuiWindow* firstWindow =
        ImGui::FindWindowByName("First###duct.test.multi-tab-leading-accessory.first");
    ASSERT_NE(firstWindow, nullptr);
    ASSERT_NE(firstWindow->DockNode, nullptr);
    ASSERT_NE(firstWindow->DockNode->TabBar, nullptr);
    EXPECT_NEAR(accessory.accessoryRect.min.y, firstWindow->DockNode->TabBar->BarRect.Min.y, 0.01F);
    EXPECT_NEAR(accessory.accessoryRect.max.y, firstWindow->DockNode->TabBar->BarRect.Max.y, 0.01F);
    events.clear();

    const Vec2 center{
        (accessory.accessoryRect.min.x + accessory.accessoryRect.max.x) * 0.5F,
        (accessory.accessoryRect.min.y + accessory.accessoryRect.max.y) * 0.5F,
    };
    duct::dgui::test::QueueMousePosition(center.x, center.y);
    drawFrame();
    EXPECT_TRUE(accessory.interaction.hovered);
    EXPECT_TRUE(events.empty());

    duct::dgui::test::QueuePrimaryMouseButton(true);
    drawFrame();
    EXPECT_TRUE(accessory.interaction.active);
    EXPECT_TRUE(events.empty());

    duct::dgui::test::QueuePrimaryMouseButton(false);
    drawFrame();
    EXPECT_TRUE(events.empty());
}

} // namespace
