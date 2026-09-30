#include "tests/unit/dgui/dgui_dock_test_support.h"

namespace {

using namespace duct::dgui;
using namespace duct::dgui::test_support;

struct MaterializedHosts {
    ImGuiWindow* documentWindow = nullptr;
    ImGuiWindow* documentPeerWindow = nullptr;
    ImGuiWindow* utilityWindow = nullptr;
    ImGuiWindow* unclassedWindow = nullptr;
    ImGuiDockNode* documentRoot = nullptr;
    ImGuiDockNode* utilityRoot = nullptr;
};

[[nodiscard]] auto NativeRoot(const ImGuiDockNode* node) noexcept -> const ImGuiDockNode* {
    while (node != nullptr && node->ParentNode != nullptr) {
        node = node->ParentNode;
    }
    return node;
}

[[nodiscard]] auto DrawHosts(Runtime& frameRuntime, DockRuntime& dockRuntime,
                             NativeDockFixture& fixture) -> duct::Result<MaterializedHosts> {
    const auto documentsHost = HostId(20);
    const auto utilitiesHost = HostId(21);
    const auto firstDocument = PaneId(201);
    const auto secondDocument = PaneId(202);
    const auto utilityPane = PaneId(211);
    const auto documentRoot = NodeId(200);
    const auto firstLeaf = NodeId(2010);
    const auto secondLeaf = NodeId(2020);
    const auto utilityLeaf = NodeId(210);
    const DockTopologySnapshot documents{
        .host = documentsHost,
        .root = documentRoot,
        .nodes = {Split(200, firstLeaf, secondLeaf, 0.5F, DockSplitAxis::Horizontal),
                  Leaf(2010, {firstDocument}, firstDocument, true),
                  Leaf(2020, {secondDocument}, secondDocument)},
        .panes = {Pane(201, 2010, true), Pane(202, 2020, true)},
    };
    const auto utilities = SinglePaneTopology(utilitiesHost, utilityPane, utilityLeaf);

    BeginNativeDockWindow();
    DUCT_TRY_ASSIGN(auto frame, duct::dgui::test::BeginFrame(frameRuntime, fixture.ui));
    DUCT_TRY_ASSIGN(
        auto documentHost,
        dockRuntime.BeginHost(frame.Context(),
                              {.id = documentsHost,
                               .stableId = "duct.test.documents-host",
                               .size = {720.0F, 250.0F},
                               .topology = documents,
                               .capabilities = DockHostCapability::UserSplit |
                                               DockHostCapability::NativeTabExtraction}));
    DUCT_TRY_ASSIGN(const auto documentOne,
                    SubmitPane(dockRuntime, frame.Context(), documentsHost, firstDocument,
                               firstLeaf, "Document One", "duct.test.document-one"));
    DUCT_TRY_ASSIGN(const auto documentTwo,
                    SubmitPane(dockRuntime, frame.Context(), documentsHost, secondDocument,
                               secondLeaf, "Document Two", "duct.test.document-two"));
    static_cast<void>(documentOne);
    static_cast<void>(documentTwo);
    DUCT_TRY(documentHost.End());

    DUCT_TRY_ASSIGN(
        auto utilityHost,
        dockRuntime.BeginHost(frame.Context(), {.id = utilitiesHost,
                                                .stableId = "duct.test.utilities-host",
                                                .size = {720.0F, 180.0F},
                                                .topology = utilities,
                                                .capabilities = DockHostCapability::None}));
    DUCT_TRY_ASSIGN(const auto utility,
                    SubmitPane(dockRuntime, frame.Context(), utilitiesHost, utilityPane,
                               utilityLeaf, "Utility", "duct.test.utility"));
    static_cast<void>(utility);
    DUCT_TRY(utilityHost.End());

    ImGui::SetNextWindowPos(ImVec2{30.0F, 480.0F}, ImGuiCond_Always);
    ImGui::SetNextWindowSize(ImVec2{180.0F, 80.0F}, ImGuiCond_Always);
    ImGui::Begin("Unclassed payload", nullptr,
                 ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoCollapse);
    ImGui::TextUnformatted("Unclassed");
    ImGui::End();

    MaterializedHosts result{
        .documentWindow = ImGui::FindWindowByName("Document One###duct.test.document-one"),
        .documentPeerWindow = ImGui::FindWindowByName("Document Two###duct.test.document-two"),
        .utilityWindow = ImGui::FindWindowByName("Utility###duct.test.utility"),
        .unclassedWindow = ImGui::FindWindowByName("Unclassed payload"),
        .documentRoot = ImGui::DockBuilderGetNode(ImGui::GetID("duct.test.documents-host")),
        .utilityRoot = ImGui::DockBuilderGetNode(ImGui::GetID("duct.test.utilities-host")),
    };
    DUCT_TRY_ASSIGN(const auto frameStats, frame.End());
    static_cast<void>(frameStats);
    EndNativeDockWindow();
    return duct::Result<MaterializedHosts>::Ok(result);
}

TEST(DguiDockRuntimeHostIsolation, TypedHostsUseDistinctStrictCompatibilityClasses) {
    duct::dgui::test::ImGuiContextGuard guard(800.0F, 600.0F);
    NativeDockFixture fixture;
    auto fixtureInitialized = fixture.Initialize();
    ASSERT_TRUE(fixtureInitialized.IsOk()) << fixtureInitialized.GetError().Message();
    Runtime frameRuntime;
    DockRuntime dockRuntime;
    MaterializedHosts materialized;
    for (int index = 0; index < 2; ++index) {
        auto drawn = DrawHosts(frameRuntime, dockRuntime, fixture);
        ASSERT_TRUE(drawn.IsOk()) << drawn.GetError().Message();
        materialized = drawn.Unwrap();
    }
    ASSERT_NE(materialized.documentWindow, nullptr);
    ASSERT_NE(materialized.documentPeerWindow, nullptr);
    ASSERT_NE(materialized.utilityWindow, nullptr);
    ASSERT_NE(materialized.documentRoot, nullptr);
    ASSERT_NE(materialized.utilityRoot, nullptr);

    EXPECT_NE(materialized.documentWindow->WindowClass.ClassId, 0U);
    EXPECT_EQ(materialized.documentWindow->WindowClass.ClassId,
              materialized.documentPeerWindow->WindowClass.ClassId);
    EXPECT_NE(materialized.documentWindow->WindowClass.ClassId,
              materialized.utilityWindow->WindowClass.ClassId);
    EXPECT_FALSE(materialized.documentWindow->WindowClass.DockingAllowUnclassed);
    EXPECT_FALSE(materialized.utilityWindow->WindowClass.DockingAllowUnclassed);
    EXPECT_EQ(materialized.documentRoot->WindowClass.ClassId,
              materialized.documentWindow->WindowClass.ClassId);
    EXPECT_EQ(materialized.utilityRoot->WindowClass.ClassId,
              materialized.utilityWindow->WindowClass.ClassId);
}

TEST(DguiDockRuntimeHostIsolation, NativeDragRejectsTypedCrossHostPayload) {
    duct::dgui::test::ImGuiContextGuard guard(800.0F, 600.0F);
    NativeDockFixture fixture;
    auto fixtureInitialized = fixture.Initialize();
    ASSERT_TRUE(fixtureInitialized.IsOk()) << fixtureInitialized.GetError().Message();
    Runtime frameRuntime;
    DockRuntime dockRuntime;
    MaterializedHosts materialized;
    for (int index = 0; index < 2; ++index) {
        auto drawn = DrawHosts(frameRuntime, dockRuntime, fixture);
        ASSERT_TRUE(drawn.IsOk()) << drawn.GetError().Message();
        materialized = drawn.Unwrap();
    }
    ASSERT_NE(materialized.documentWindow, nullptr);
    ASSERT_NE(materialized.documentPeerWindow, nullptr);
    ASSERT_NE(materialized.utilityWindow, nullptr);
    ASSERT_NE(materialized.documentWindow->DockNode, nullptr);
    ASSERT_NE(materialized.utilityWindow->DockNode, nullptr);

    const ImVec2 utilityTarget = materialized.utilityWindow->DockNode->Rect().GetCenter();
    const ImVec2 typedSource = materialized.documentWindow->DC.DockTabItemRect.GetCenter();
    const auto inputFrame = [&](ImVec2 position, std::optional<bool> primaryDown) {
        ImGui::GetIO().AddMousePosEvent(position.x, position.y);
        if (primaryDown.has_value()) {
            ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, *primaryDown);
        }
        auto drawn = DrawHosts(frameRuntime, dockRuntime, fixture);
        ASSERT_TRUE(drawn.IsOk()) << drawn.GetError().Message();
        materialized = drawn.Unwrap();
    };
    inputFrame(typedSource, false);
    inputFrame(typedSource, true);
    inputFrame(utilityTarget, std::nullopt);
    inputFrame(utilityTarget, std::nullopt);
    ASSERT_NE(materialized.documentWindow, nullptr);
    EXPECT_NE(NativeRoot(materialized.documentWindow->DockNode), materialized.documentRoot);
    inputFrame(utilityTarget, false);
    inputFrame(utilityTarget, std::nullopt);

    ASSERT_NE(materialized.documentWindow, nullptr);
    ASSERT_NE(materialized.utilityWindow, nullptr);
    EXPECT_NE(materialized.documentWindow->WindowClass.ClassId,
              materialized.utilityWindow->WindowClass.ClassId);
    EXPECT_NE(materialized.documentWindow->DockNode, materialized.utilityWindow->DockNode);
}

TEST(DguiDockRuntimeHostIsolation, CapabilitiesSeparateSplitExtractionAndUtilityReorderPolicy) {
    duct::dgui::test::ImGuiContextGuard guard(800.0F, 600.0F);
    NativeDockFixture fixture;
    auto fixtureInitialized = fixture.Initialize();
    ASSERT_TRUE(fixtureInitialized.IsOk()) << fixtureInitialized.GetError().Message();
    Runtime frameRuntime;
    DockRuntime dockRuntime;
    MaterializedHosts materialized;
    for (int index = 0; index < 2; ++index) {
        auto drawn = DrawHosts(frameRuntime, dockRuntime, fixture);
        ASSERT_TRUE(drawn.IsOk()) << drawn.GetError().Message();
        materialized = drawn.Unwrap();
    }
    ASSERT_NE(materialized.documentRoot, nullptr);
    ASSERT_NE(materialized.utilityRoot, nullptr);
    EXPECT_EQ(materialized.documentRoot->MergedFlags & ImGuiDockNodeFlags_NoDockingSplit, 0);
    EXPECT_EQ(materialized.documentRoot->MergedFlags & ImGuiDockNodeFlags_NoUndocking, 0);
    EXPECT_NE(materialized.utilityRoot->MergedFlags & ImGuiDockNodeFlags_NoDockingSplit, 0);
    EXPECT_NE(materialized.utilityRoot->MergedFlags & ImGuiDockNodeFlags_NoUndocking, 0);
}

} // namespace
