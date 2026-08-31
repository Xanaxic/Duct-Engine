#include "tests/unit/dgui/dgui_test_frame.h"

#include "engine/ui/dgui/dgui_dock_runtime.h"
#include "engine/ui/ui_runtime/generated/editor_icon_manifest.generated.h"
#include "engine/ui/ui_runtime/ui_icon_registry.h"
#include "engine/ui/ui_runtime/ui_texture_policy.h"

#include <gtest/gtest.h>

#include <imgui.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>

namespace {

using namespace duct::dgui;

class FontResolver final : public duct::ui_theme::IUiFontResolver {
  public:
    auto ResolveFont(const duct::ui_theme::UiFontSpec& spec)
        -> duct::Result<duct::ui_theme::UiFontBinding> override {
        return duct::Result<duct::ui_theme::UiFontBinding>::Ok(
            {.handle = {.slot = 1, .generation = 1}, .sizePx = spec.sizePx});
    }
};

struct DockFixture {
    duct::ui_theme::UiThemeRuntimeStore theme;
    duct::ui_runtime::UiIconRegistry icons;
    duct::ui_runtime::UiTexturePolicy texturePolicy;
    duct::ui_runtime::UiDrawContext draw;

    DockFixture() {
        ImGui::GetIO().ConfigFlags |= ImGuiConfigFlags_DockingEnable;
        FontResolver fonts;
        auto source = duct::ui_theme::MakeThemeSource(duct::ui_theme::UiThemeId::EditorGraphite);
        EXPECT_TRUE(source.IsOk()) << source.GetError().Message();
        auto tokens = duct::ui_theme::ResolveThemeTokens(source.Unwrap(), fonts, 1.0F, 1.0F);
        EXPECT_TRUE(tokens.IsOk()) << tokens.GetError().Message();
        EXPECT_TRUE(theme.Apply(tokens.Unwrap()).IsOk());

        std::array<duct::ui_runtime::UiIconAtlasDesc,
                   duct::ui_runtime::kGeneratedEditorIconAtlasLayouts.size()>
            atlases{};
        for (std::size_t index = 0; index < atlases.size(); ++index) {
            const auto& layout = duct::ui_runtime::kGeneratedEditorIconAtlasLayouts[index];
            atlases[index] = {
                .texture = duct::ui_runtime::UiTextureHandle::Unpack(0x0000000200000001ULL + index),
                .width = layout.width,
                .height = layout.height,
            };
        }
        EXPECT_TRUE(
            icons.ApplyAtlases(atlases, duct::ui_runtime::GeneratedEditorIconManifest()).IsOk());
        const duct::ui_runtime::UiTextureRoleAvailabilityDesc availability{
            .role = duct::ui_runtime::UiTextureRole::IconAtlas,
            .availableSlots = 1,
        };
        duct::ui_runtime::UiTexturePolicyDesc policy;
        policy.availability = &availability;
        policy.availabilityCount = 1;
        EXPECT_TRUE(texturePolicy.Initialize(policy).IsOk());
        draw = {.theme = &theme, .icons = &icons, .texturePolicy = &texturePolicy};
    }
};

constexpr auto Host(std::uint64_t value) -> DguiDockHostId {
    return DguiDockHostId{value};
}

constexpr auto Pane(std::uint64_t value) -> DguiDockPaneId {
    return DguiDockPaneId{value};
}

constexpr auto Node(std::uint64_t value) -> DguiDockSemanticNodeId {
    return DguiDockSemanticNodeId{value};
}

auto HostATopology() -> DguiDockTopologySnapshot {
    return {
        .host = Host(1),
        .root = Node(10),
        .nodes =
            {
                {.id = Node(10),
                 .content = DguiDockSplitNode{.axis = DguiDockSplitAxis::Horizontal,
                                              .firstChild = Node(11),
                                              .secondChild = Node(12),
                                              .splitRatio = 0.6F}},
                {.id = Node(11),
                 .content = DguiDockLeafNode{.tabs = {Pane(101)},
                                             .activeTab = Pane(101),
                                             .persistent = false}},
                {.id = Node(12),
                 .content =
                     DguiDockLeafNode{.tabs = {}, .activeTab = std::nullopt, .persistent = true}},
            },
        .panes = {{.id = Pane(101), .semanticNode = Node(11), .docked = true}},
    };
}

auto HostBTopology() -> DguiDockTopologySnapshot {
    return {
        .host = Host(2),
        .root = Node(20),
        .nodes = {{.id = Node(20),
                   .content = DguiDockLeafNode{.tabs = {Pane(201)},
                                               .activeTab = Pane(201),
                                               .persistent = true}}},
        .panes = {{.id = Pane(201), .semanticNode = Node(20), .docked = true}},
    };
}

auto HostCTopology() -> DguiDockTopologySnapshot {
    return {
        .host = Host(3),
        .root = Node(30),
        .nodes = {{.id = Node(30),
                   .content = DguiDockLeafNode{.tabs = {Pane(301)},
                                               .activeTab = Pane(301),
                                               .persistent = true}}},
        .panes = {{.id = Pane(301), .semanticNode = Node(30), .docked = true}},
    };
}

void BeginNativeWindow(ImVec2 windowSize = {640.0F, 400.0F}) {
    ImGui::NewFrame();
    ImGui::SetNextWindowPos({0.0F, 0.0F});
    ImGui::SetNextWindowSize(windowSize);
    ImGui::Begin("Scoped dock fixture");
}

void EndNativeWindow() {
    ImGui::End();
    ImGui::Render();
}

void SubmitHost(DguiRuntime& frames, DockFixture& fixture, DguiDockRuntime& docks,
                const DguiDockTopologySnapshot& topology, std::string_view hostStableId,
                DguiDockPaneId paneId, DguiDockSemanticNodeId nodeId, std::string_view paneStableId,
                DguiVec2 hostSize = {600.0F, 360.0F}, ImVec2 windowSize = {640.0F, 400.0F},
                DguiDockHostCapability capabilities = DguiDockHostCapability::None) {
    BeginNativeWindow(windowSize);
    auto frameResult = duct::dgui::test::BeginFrame(frames, fixture.draw);
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetError().Message();
    auto frame = std::move(frameResult).Unwrap();
    auto host = docks.BeginHost(frame.Context(), {.id = topology.host,
                                                  .stableId = hostStableId,
                                                  .size = hostSize,
                                                  .topology = topology,
                                                  .capabilities = capabilities});
    ASSERT_TRUE(host.IsOk()) << host.GetError().Message();
    auto pane = docks.BeginPane(frame.Context(), {.host = topology.host,
                                                  .id = paneId,
                                                  .semanticNode = nodeId,
                                                  .title = "Pane",
                                                  .stableWindowId = paneStableId});
    ASSERT_TRUE(pane.IsOk()) << pane.GetError().Message();
    ASSERT_TRUE(pane.Unwrap().End().IsOk());
    ASSERT_TRUE(host.Unwrap().End().IsOk());
    ASSERT_TRUE(frame.End().IsOk());
    EndNativeWindow();
}

TEST(DguiScopedDockLayout, CapturesOnlyRequestedHostSubtreeAndPaneWindows) {
    duct::dgui::test::ImGuiContextGuard guard(640.0F, 400.0F);
    DockFixture fixture;
    DguiRuntime frames;
    DguiDockRuntime docks;
    SubmitHost(frames, fixture, docks, HostATopology(), "duct.test.host.a", Pane(101), Node(11),
               "duct.test.host.a.pane");
    SubmitHost(frames, fixture, docks, HostBTopology(), "duct.test.host.b", Pane(201), Node(20),
               "duct.test.host.b.pane");

    auto first = docks.CaptureLayout(Host(1));
    auto second = docks.CaptureLayout(Host(2));

    ASSERT_TRUE(first.IsOk()) << first.GetError().Message();
    ASSERT_TRUE(second.IsOk()) << second.GetError().Message();
    EXPECT_EQ(first.Unwrap().hostStableId, "duct.test.host.a");
    EXPECT_NE(first.Unwrap().nativePayload.find("duct.test.host.a.pane"), std::string::npos);
    EXPECT_EQ(first.Unwrap().nativePayload.find("duct.test.host.b.pane"), std::string::npos);
    EXPECT_NE(first.Unwrap().nativePayload.find("[Window][duct.test.host.a.pane]"),
              std::string::npos);
    EXPECT_NE(second.Unwrap().nativePayload.find("duct.test.host.b.pane"), std::string::npos);
    EXPECT_EQ(second.Unwrap().nativePayload.find("duct.test.host.a.pane"), std::string::npos);
    EXPECT_NE(second.Unwrap().nativePayload.find("[Window][duct.test.host.b.pane]"),
              std::string::npos);
    EXPECT_TRUE(ValidateDguiScopedDockLayoutBlob(first.Unwrap()).IsOk());
    EXPECT_TRUE(ValidateDguiScopedDockLayoutBlob(second.Unwrap()).IsOk());
}

TEST(DguiScopedDockLayout, RestoresSemanticMappingAndEmptyCentralNodeAcrossNativeContext) {
    DguiScopedDockLayoutBlob saved;
    {
        duct::dgui::test::ImGuiContextGuard guard(640.0F, 400.0F);
        DockFixture fixture;
        DguiRuntime frames;
        DguiDockRuntime docks;
        SubmitHost(frames, fixture, docks, HostATopology(), "duct.test.host.a", Pane(101), Node(11),
                   "duct.test.host.a.pane");
        auto captured = docks.CaptureLayout(Host(1));
        ASSERT_TRUE(captured.IsOk()) << captured.GetError().Message();
        saved = std::move(captured).Unwrap();
    }

    duct::dgui::test::ImGuiContextGuard guard(640.0F, 400.0F);
    DockFixture fixture;
    DguiRuntime frames;
    DguiDockRuntime docks;
    auto restored = docks.RestoreLayout(Host(1), saved);
    ASSERT_TRUE(restored.IsOk()) << restored.GetError().Message();
    SubmitHost(frames, fixture, docks, HostATopology(), "duct.test.host.a", Pane(101), Node(11),
               "duct.test.host.a.pane");

    auto topology = docks.Topology(Host(1));
    ASSERT_TRUE(topology.IsOk()) << topology.GetError().Message();
    EXPECT_EQ(topology.Unwrap().root, Node(10));
    const auto central =
        std::ranges::find(topology.Unwrap().nodes, Node(12), &DguiDockSemanticNode::id);
    ASSERT_NE(central, topology.Unwrap().nodes.end());
    const auto* leaf = std::get_if<DguiDockLeafNode>(&central->content);
    ASSERT_NE(leaf, nullptr);
    EXPECT_TRUE(leaf->persistent);
    EXPECT_TRUE(leaf->tabs.empty());
}

TEST(DguiScopedDockLayout, RestoredHostBindsCurrentCapabilitiesOnFirstBegin) {
    DguiScopedDockLayoutBlob saved;
    {
        duct::dgui::test::ImGuiContextGuard guard(640.0F, 400.0F);
        DockFixture fixture;
        DguiRuntime frames;
        DguiDockRuntime docks;
        SubmitHost(frames, fixture, docks, HostATopology(), "duct.test.host.a", Pane(101), Node(11),
                   "duct.test.host.a.pane", {600.0F, 360.0F}, {640.0F, 400.0F},
                   DguiDockHostCapability::UserSplit);
        auto captured = docks.CaptureLayout(Host(1));
        ASSERT_TRUE(captured.IsOk()) << captured.GetError().Message();
        saved = std::move(captured).Unwrap();
    }

    duct::dgui::test::ImGuiContextGuard guard(640.0F, 400.0F);
    DockFixture fixture;
    DguiRuntime frames;
    DguiDockRuntime docks;
    ASSERT_TRUE(docks.RestoreLayout(Host(1), saved).IsOk());
    SubmitHost(frames, fixture, docks, HostATopology(), "duct.test.host.a", Pane(101), Node(11),
               "duct.test.host.a.pane", {600.0F, 360.0F}, {640.0F, 400.0F},
               DguiDockHostCapability::UserSplit);
}

TEST(DguiScopedDockLayout, RestoredHostRejectsCapabilitiesChangeAfterFirstBegin) {
    DguiScopedDockLayoutBlob saved;
    {
        duct::dgui::test::ImGuiContextGuard guard(640.0F, 400.0F);
        DockFixture fixture;
        DguiRuntime frames;
        DguiDockRuntime docks;
        SubmitHost(frames, fixture, docks, HostATopology(), "duct.test.host.a", Pane(101), Node(11),
                   "duct.test.host.a.pane", {600.0F, 360.0F}, {640.0F, 400.0F},
                   DguiDockHostCapability::UserSplit);
        auto captured = docks.CaptureLayout(Host(1));
        ASSERT_TRUE(captured.IsOk()) << captured.GetError().Message();
        saved = std::move(captured).Unwrap();
    }

    duct::dgui::test::ImGuiContextGuard guard(640.0F, 400.0F);
    DockFixture fixture;
    DguiRuntime frames;
    DguiDockRuntime docks;
    ASSERT_TRUE(docks.RestoreLayout(Host(1), saved).IsOk());
    SubmitHost(frames, fixture, docks, HostATopology(), "duct.test.host.a", Pane(101), Node(11),
               "duct.test.host.a.pane", {600.0F, 360.0F}, {640.0F, 400.0F},
               DguiDockHostCapability::UserSplit);

    BeginNativeWindow();
    auto frameResult = duct::dgui::test::BeginFrame(frames, fixture.draw);
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetError().Message();
    auto frame = std::move(frameResult).Unwrap();
    auto changed = docks.BeginHost(frame.Context(), {.id = Host(1),
                                                     .stableId = "duct.test.host.a",
                                                     .size = {600.0F, 360.0F},
                                                     .topology = HostATopology(),
                                                     .capabilities = DguiDockHostCapability::None});
    ASSERT_TRUE(changed.IsErr());
    EXPECT_EQ(changed.GetError().Code(), duct::ErrorCode::InvalidData);
    EXPECT_EQ(changed.GetError().Message(),
              "DGUI dock host capabilities changed for an existing typed host");
    ASSERT_TRUE(frame.End().IsOk());
    EndNativeWindow();
}

TEST(DguiScopedDockLayout, RestoredHostUsesCurrentExtentInsteadOfCapturedExtent) {
    DguiScopedDockLayoutBlob saved;
    {
        duct::dgui::test::ImGuiContextGuard guard(1200.0F, 800.0F);
        DockFixture fixture;
        DguiRuntime frames;
        DguiDockRuntime docks;
        SubmitHost(frames, fixture, docks, HostATopology(), "duct.test.host.a", Pane(101), Node(11),
                   "duct.test.host.a.pane", {1160.0F, 760.0F}, {1200.0F, 800.0F});
        auto captured = docks.CaptureLayout(Host(1));
        ASSERT_TRUE(captured.IsOk()) << captured.GetError().Message();
        saved = std::move(captured).Unwrap();
    }

    duct::dgui::test::ImGuiContextGuard guard(640.0F, 400.0F);
    DockFixture fixture;
    DguiRuntime frames;
    DguiDockRuntime docks;
    ASSERT_TRUE(docks.RestoreLayout(Host(1), saved).IsOk());
    SubmitHost(frames, fixture, docks, HostATopology(), "duct.test.host.a", Pane(101), Node(11),
               "duct.test.host.a.pane", {600.0F, 360.0F}, {640.0F, 400.0F});

    auto topology = docks.Topology(Host(1));
    ASSERT_TRUE(topology.IsOk()) << topology.GetError().Message();
    const auto root = std::ranges::find(topology.Unwrap().nodes, topology.Unwrap().root,
                                        &DguiDockSemanticNode::id);
    ASSERT_NE(root, topology.Unwrap().nodes.end());
    EXPECT_NEAR(root->rect.Width(), 600.0F, 1.0F);
    EXPECT_NEAR(root->rect.Height(), 360.0F, 1.0F);
    ASSERT_EQ(topology.Unwrap().panes.size(), 1U);
    EXPECT_TRUE(topology.Unwrap().panes.front().docked);
    EXPECT_FALSE(topology.Unwrap().panes.front().rawFloating);
}

TEST(DguiScopedDockLayout, RestoresMultipleScopedHostsWithoutOverwritingEarlierHost) {
    DguiScopedDockLayoutBlob firstSaved;
    DguiScopedDockLayoutBlob secondSaved;
    {
        duct::dgui::test::ImGuiContextGuard guard(640.0F, 400.0F);
        DockFixture fixture;
        DguiRuntime frames;
        DguiDockRuntime docks;
        SubmitHost(frames, fixture, docks, HostATopology(), "duct.test.host.a", Pane(101), Node(11),
                   "duct.test.host.a.pane");
        SubmitHost(frames, fixture, docks, HostBTopology(), "duct.test.host.b", Pane(201), Node(20),
                   "duct.test.host.b.pane");
        auto first = docks.CaptureLayout(Host(1));
        auto second = docks.CaptureLayout(Host(2));
        ASSERT_TRUE(first.IsOk()) << first.GetError().Message();
        ASSERT_TRUE(second.IsOk()) << second.GetError().Message();
        firstSaved = std::move(first).Unwrap();
        secondSaved = std::move(second).Unwrap();
    }

    duct::dgui::test::ImGuiContextGuard guard(640.0F, 400.0F);
    DockFixture fixture;
    DguiRuntime frames;
    DguiDockRuntime docks;
    ASSERT_TRUE(docks.RestoreLayout(Host(1), firstSaved).IsOk());
    ASSERT_TRUE(docks.RestoreLayout(Host(2), secondSaved).IsOk());
    SubmitHost(frames, fixture, docks, HostATopology(), "duct.test.host.a", Pane(101), Node(11),
               "duct.test.host.a.pane");
    SubmitHost(frames, fixture, docks, HostBTopology(), "duct.test.host.b", Pane(201), Node(20),
               "duct.test.host.b.pane");

    const ImGuiWindow* firstWindow = ImGui::FindWindowByName("Pane###duct.test.host.a.pane");
    const ImGuiWindow* secondWindow = ImGui::FindWindowByName("Pane###duct.test.host.b.pane");
    ASSERT_NE(firstWindow, nullptr);
    ASSERT_NE(secondWindow, nullptr);
    EXPECT_NE(firstWindow->DockNode, nullptr);
    EXPECT_NE(firstWindow->DockId, 0U);
    EXPECT_NE(secondWindow->DockNode, nullptr);
    EXPECT_NE(secondWindow->DockId, 0U);

    auto firstTopology = docks.Topology(Host(1));
    auto secondTopology = docks.Topology(Host(2));
    ASSERT_TRUE(firstTopology.IsOk()) << firstTopology.GetError().Message();
    ASSERT_TRUE(secondTopology.IsOk()) << secondTopology.GetError().Message();
    EXPECT_EQ(firstTopology.Unwrap().root, Node(10));
    EXPECT_EQ(secondTopology.Unwrap().root, Node(20));
}

TEST(DguiScopedDockLayout, RestoredHostsRemainDockedAcrossScaleSizedContextCycle) {
    std::array<DguiScopedDockLayoutBlob, 3> saved;
    bool hasSavedLayout = false;
    constexpr std::array<float, 4> kScaleCycle = {1.0F, 1.25F, 1.5F, 1.0F};

    for (const float scale : kScaleCycle) {
        const float windowWidth = 640.0F * scale;
        const float windowHeight = 400.0F * scale;
        const DguiVec2 hostSize{600.0F * scale, 360.0F * scale};
        duct::dgui::test::ImGuiContextGuard guard(windowWidth, windowHeight);
        DockFixture fixture;
        DguiRuntime frames;
        DguiDockRuntime docks;
        if (hasSavedLayout) {
            ASSERT_TRUE(docks.RestoreLayout(Host(1), saved[0]).IsOk());
            ASSERT_TRUE(docks.RestoreLayout(Host(2), saved[1]).IsOk());
            ASSERT_TRUE(docks.RestoreLayout(Host(3), saved[2]).IsOk());
        }

        SubmitHost(frames, fixture, docks, HostATopology(), "duct.test.host.a", Pane(101), Node(11),
                   "duct.test.host.a.pane", hostSize, {windowWidth, windowHeight});
        SubmitHost(frames, fixture, docks, HostBTopology(), "duct.test.host.b", Pane(201), Node(20),
                   "duct.test.host.b.pane", hostSize, {windowWidth, windowHeight});
        SubmitHost(frames, fixture, docks, HostCTopology(), "duct.test.host.c", Pane(301), Node(30),
                   "duct.test.host.c.pane", hostSize, {windowWidth, windowHeight});

        for (const std::string_view stableId : {"duct.test.host.a.pane",
                                                "duct.test.host.b.pane",
                                                "duct.test.host.c.pane"}) {
            const std::string nativeName = "Pane###" + std::string(stableId);
            const ImGuiWindow* window = ImGui::FindWindowByName(nativeName.c_str());
            ASSERT_NE(window, nullptr);
            EXPECT_NE(window->DockNode, nullptr);
            EXPECT_NE(window->DockId, 0U);
        }

        for (std::size_t index = 0; index < saved.size(); ++index) {
            auto captured = docks.CaptureLayout(Host(index + 1));
            ASSERT_TRUE(captured.IsOk()) << captured.GetError().Message();
            saved[index] = std::move(captured).Unwrap();
        }
        hasSavedLayout = true;
    }
}

TEST(DguiScopedDockLayout, RejectsCorruptPayloadBeforeNativeRestore) {
    duct::dgui::test::ImGuiContextGuard guard;
    ImGui::GetIO().ConfigFlags |= ImGuiConfigFlags_DockingEnable;
    DguiDockRuntime docks;
    const DguiScopedDockLayoutBlob corrupt{
        .hostStableId = "duct.test.corrupt",
        .nativePayload = "duct.dgui.scoped-dock-layout\nversion=1\nroot=55\nini_size=4\nbad!",
    };

    auto restored = docks.RestoreLayout(Host(55), corrupt);

    EXPECT_TRUE(restored.IsErr());
    EXPECT_EQ(restored.GetError().Code(), duct::ErrorCode::InvalidData);
}

} // namespace
