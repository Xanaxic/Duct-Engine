#include "tests/unit/dgui/dgui_test_frame.h"

#include "engine/ui/dgui/dgui_dock_host.h"
#include "engine/ui/dgui/dgui_dock_pane.h"
#include "engine/ui/dgui/dgui_dock_runtime.h"
#include "engine/ui/dgui/dgui_dock_topology.h"
#include "engine/ui/ui_runtime/generated/editor_icon_manifest.generated.h"
#include "engine/ui/ui_runtime/ui_icon_registry.h"
#include "engine/ui/ui_runtime/ui_texture_policy.h"
#include "engine/ui/ui_theme/ui_theme.h"

#include <gtest/gtest.h>

#include <imgui.h>
#include <imgui_internal.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <tuple>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

namespace {

using namespace duct::dgui;

class FontResolver final : public duct::ui_theme::IUiFontResolver {
  public:
    auto ResolveFont(const duct::ui_theme::UiFontSpec& spec)
        -> duct::Result<duct::ui_theme::UiFontBinding> override {
        return duct::Result<duct::ui_theme::UiFontBinding>::Ok({
            .handle = {.slot = 1, .generation = 1},
            .sizePx = spec.sizePx,
        });
    }
};

struct NativeDockFixture {
    duct::ui_theme::UiThemeRuntimeStore theme;
    duct::ui_runtime::UiIconRegistry icons;
    duct::ui_runtime::UiTexturePolicy texturePolicy;
    duct::ui_runtime::UiDrawContext draw;

    NativeDockFixture() {
        ImGui::GetIO().ConfigFlags |= ImGuiConfigFlags_DockingEnable;
        FontResolver fonts;
        auto source = duct::ui_theme::MakeThemeSource(duct::ui_theme::UiThemeId::PreviewGraphite);
        EXPECT_TRUE(source.IsOk()) << source.GetError().Message();
        auto tokens = duct::ui_theme::ResolveThemeTokens(source.Unwrap(), fonts, 1.0F);
        EXPECT_TRUE(tokens.IsOk()) << tokens.GetError().Message();
        EXPECT_TRUE(theme.Apply(tokens.Unwrap()).IsOk());

        std::array<duct::ui_runtime::UiIconAtlasDesc,
                   duct::ui_runtime::kGeneratedEditorIconAtlasLayouts.size()>
            atlases{};
        for (std::size_t index = 0; index < atlases.size(); ++index) {
            const auto& layout = duct::ui_runtime::kGeneratedEditorIconAtlasLayouts[index];
            atlases[index] = duct::ui_runtime::UiIconAtlasDesc{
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
        duct::ui_runtime::UiTexturePolicyDesc policy{};
        policy.availability = &availability;
        policy.availabilityCount = 1;
        EXPECT_TRUE(texturePolicy.Initialize(policy).IsOk());
        draw = {.theme = &theme, .icons = &icons, .texturePolicy = &texturePolicy};
    }
};

void BeginNativeDockWindow() {
    ImGui::NewFrame();
    ImGui::SetNextWindowPos(ImVec2{0.0F, 0.0F});
    ImGui::SetNextWindowSize(ImVec2{480.0F, 320.0F});
    ImGui::Begin("DGUI typed dock runtime");
}

void EndNativeDockWindow() {
    ImGui::End();
    ImGui::Render();
}

void ExpectColorNear(const ImVec4& actual, const duct::math::float4& expected) {
    EXPECT_FLOAT_EQ(actual.x, expected.x);
    EXPECT_FLOAT_EQ(actual.y, expected.y);
    EXPECT_FLOAT_EQ(actual.z, expected.z);
    EXPECT_FLOAT_EQ(actual.w, expected.w);
}

static_assert(!std::is_convertible_v<DguiDockHostId, DguiDockPaneId>);
static_assert(!std::is_convertible_v<DguiDockPaneId, DguiDockSemanticNodeId>);
static_assert(std::is_move_constructible_v<DguiDockHostScope>);
static_assert(!std::is_copy_constructible_v<DguiDockHostScope>);
static_assert(std::is_move_constructible_v<DguiDockPaneScope>);
static_assert(!std::is_copy_constructible_v<DguiDockPaneScope>);

constexpr auto HostId(std::uint64_t value) -> DguiDockHostId {
    return DguiDockHostId{value};
}

constexpr auto PaneId(std::uint64_t value) -> DguiDockPaneId {
    return DguiDockPaneId{value};
}

constexpr auto NodeId(std::uint64_t value) -> DguiDockSemanticNodeId {
    return DguiDockSemanticNodeId{value};
}

auto Leaf(std::uint64_t id, std::vector<DguiDockPaneId> tabs, std::optional<DguiDockPaneId> active,
          bool persistent = false) -> DguiDockSemanticNode {
    return DguiDockSemanticNode{
        .id = NodeId(id),
        .content = DguiDockLeafNode{.tabs = std::move(tabs),
                                    .activeTab = active,
                                    .persistent = persistent},
    };
}

auto Pane(std::uint64_t id, std::optional<std::uint64_t> node, bool docked,
          bool rawFloating = false) -> DguiDockPaneTopology {
    return DguiDockPaneTopology{
        .id = PaneId(id),
        .semanticNode =
            node.has_value() ? std::optional<DguiDockSemanticNodeId>{NodeId(*node)} : std::nullopt,
        .docked = docked,
        .rawFloating = rawFloating,
    };
}

auto HasEvent(const std::vector<DguiDockTopologyEvent>& events, DguiDockTopologyEventKind kind)
    -> bool {
    for (const auto& event : events) {
        if (event.kind == kind) {
            return true;
        }
    }
    return false;
}

TEST(DguiDockRuntime, PublicPaneResultUsesTypedGeometryAndViewportIdentity) {
    const DguiDockPaneResult result{};

    EXPECT_FALSE(result.visible);
    EXPECT_FALSE(result.focused);
    EXPECT_FALSE(result.hovered);
    EXPECT_FALSE(result.docked);
    EXPECT_FALSE(result.rawFloating);
    EXPECT_FLOAT_EQ(result.contentRect.Width(), 0.0F);
    EXPECT_FALSE(result.platformViewport.IsValid());
    EXPECT_FLOAT_EQ(result.dpiScale, 1.0F);
}

TEST(DguiDockRuntime, ExtractsPaneReorderAndActiveTabEvents) {
    const DguiDockTopologySnapshot before{
        .host = HostId(1),
        .root = NodeId(10),
        .nodes = {Leaf(10, {PaneId(101), PaneId(102)}, PaneId(101))},
        .panes = {Pane(101, 10, true), Pane(102, 10, true)},
    };
    const DguiDockTopologySnapshot after{
        .host = HostId(1),
        .root = NodeId(10),
        .nodes = {Leaf(10, {PaneId(102), PaneId(101)}, PaneId(102))},
        .panes = {Pane(101, 10, true), Pane(102, 10, true)},
    };

    auto events = DiffDguiDockTopology(before, after);

    ASSERT_TRUE(events.IsOk()) << events.GetError().Message();
    EXPECT_TRUE(HasEvent(events.Unwrap(), DguiDockTopologyEventKind::PaneTabReordered));
    EXPECT_TRUE(HasEvent(events.Unwrap(), DguiDockTopologyEventKind::ActiveTabChanged));
}

TEST(DguiDockRuntime, ExtractsDockUndockAndRawFloatingEvents) {
    const DguiDockTopologySnapshot before{
        .host = HostId(1),
        .root = NodeId(10),
        .nodes = {Leaf(10, {PaneId(101)}, PaneId(101))},
        .panes = {Pane(101, 10, true)},
    };
    const DguiDockTopologySnapshot floating{
        .host = HostId(1),
        .root = NodeId(10),
        .nodes = {Leaf(10, {}, std::nullopt)},
        .panes = {Pane(101, 10, false, true)},
    };

    auto undocked = DiffDguiDockTopology(before, floating);
    auto docked = DiffDguiDockTopology(floating, before);

    ASSERT_TRUE(undocked.IsOk()) << undocked.GetError().Message();
    EXPECT_TRUE(HasEvent(undocked.Unwrap(), DguiDockTopologyEventKind::PaneUndocked));
    EXPECT_TRUE(HasEvent(undocked.Unwrap(), DguiDockTopologyEventKind::PaneBecameRawFloating));
    ASSERT_TRUE(docked.IsOk()) << docked.GetError().Message();
    EXPECT_TRUE(HasEvent(docked.Unwrap(), DguiDockTopologyEventKind::PaneDocked));
}

TEST(DguiDockRuntime, ExtractsNodeCollapseAndHostEmptyEvents) {
    const DguiDockTopologySnapshot before{
        .host = HostId(1),
        .root = NodeId(10),
        .nodes = {DguiDockSemanticNode{.id = NodeId(10),
                                       .content =
                                           DguiDockSplitNode{.axis = DguiDockSplitAxis::Horizontal,
                                                             .firstChild = NodeId(11),
                                                             .secondChild = NodeId(12),
                                                             .splitRatio = 0.5F}},
                  Leaf(11, {PaneId(101)}, PaneId(101)), Leaf(12, {}, std::nullopt, true)},
        .panes = {Pane(101, 11, true)},
    };
    const DguiDockTopologySnapshot after{
        .host = HostId(1),
        .root = NodeId(12),
        .nodes = {Leaf(12, {}, std::nullopt, true)},
    };

    auto events = DiffDguiDockTopology(before, after);

    ASSERT_TRUE(events.IsOk()) << events.GetError().Message();
    EXPECT_TRUE(HasEvent(events.Unwrap(), DguiDockTopologyEventKind::DockNodeCollapsed));
    EXPECT_TRUE(HasEvent(events.Unwrap(), DguiDockTopologyEventKind::HostBecameEmpty));
}

TEST(DguiDockRuntime, RequestedActiveTabSurvivesNativeSubmissionOrder) {
    duct::dgui::test::ImGuiContextGuard guard(480.0F, 320.0F);
    NativeDockFixture fixture;
    DguiRuntime frameRuntime;
    DguiDockRuntime dockRuntime;
    const auto hostId = HostId(6);
    const auto firstPaneId = PaneId(601);
    const auto secondPaneId = PaneId(602);
    const auto nodeId = NodeId(60);
    const DguiDockTopologySnapshot topology{
        .host = hostId,
        .root = nodeId,
        .nodes = {Leaf(60, {firstPaneId, secondPaneId}, firstPaneId, true)},
        .panes = {Pane(601, 60, true), Pane(602, 60, true)},
    };

    BeginNativeDockWindow();
    auto frameResult = duct::dgui::test::BeginFrame(frameRuntime, fixture.draw);
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetError().Message();
    auto frame = std::move(frameResult).Unwrap();
    auto host = dockRuntime.BeginHost(frame.Context(), DguiDockHostDesc{
                                                           .id = hostId,
                                                           .stableId = "duct.test.active-tab-host",
                                                           .size = {.x = 440.0F, .y = 280.0F},
                                                           .topology = topology,
                                                       });
    ASSERT_TRUE(host.IsOk()) << host.GetError().Message();
    for (const auto [paneId, title, stableId] :
         std::array{std::tuple{firstPaneId, "First", "duct.test.active-tab.first"},
                    std::tuple{secondPaneId, "Second", "duct.test.active-tab.second"}}) {
        auto pane = dockRuntime.BeginPane(frame.Context(), DguiDockPaneDesc{
                                                               .host = hostId,
                                                               .id = paneId,
                                                               .semanticNode = nodeId,
                                                               .title = title,
                                                               .stableWindowId = stableId,
                                                           });
        ASSERT_TRUE(pane.IsOk()) << pane.GetError().Message();
        auto ended = pane.Unwrap().End();
        ASSERT_TRUE(ended.IsOk()) << ended.GetError().Message();
    }
    auto hostEnded = host.Unwrap().End();
    ASSERT_TRUE(hostEnded.IsOk()) << hostEnded.GetError().Message();
    auto observed = dockRuntime.Topology(hostId);
    ASSERT_TRUE(observed.IsOk()) << observed.GetError().Message();
    const auto* leaf = std::get_if<DguiDockLeafNode>(&observed.Unwrap().nodes.front().content);
    ASSERT_NE(leaf, nullptr);
    EXPECT_EQ(leaf->activeTab, firstPaneId);
    auto frameEnded = frame.End();
    ASSERT_TRUE(frameEnded.IsOk()) << frameEnded.GetError().Message();
    EndNativeDockWindow();

    BeginNativeDockWindow();
    auto nextFrameResult = duct::dgui::test::BeginFrame(frameRuntime, fixture.draw);
    ASSERT_TRUE(nextFrameResult.IsOk()) << nextFrameResult.GetError().Message();
    auto nextFrame = std::move(nextFrameResult).Unwrap();
    auto nextHost =
        dockRuntime.BeginHost(nextFrame.Context(), DguiDockHostDesc{
                                                       .id = hostId,
                                                       .stableId = "duct.test.active-tab-host",
                                                       .size = {.x = 440.0F, .y = 280.0F},
                                                       .topology = topology,
                                                   });
    ASSERT_TRUE(nextHost.IsOk()) << nextHost.GetError().Message();
    std::array<bool, 2> visible{};
    std::size_t paneIndex = 0;
    for (const auto [paneId, title, stableId] :
         std::array{std::tuple{firstPaneId, "First", "duct.test.active-tab.first"},
                    std::tuple{secondPaneId, "Second", "duct.test.active-tab.second"}}) {
        auto pane = dockRuntime.BeginPane(nextFrame.Context(), DguiDockPaneDesc{
                                                                   .host = hostId,
                                                                   .id = paneId,
                                                                   .semanticNode = nodeId,
                                                                   .title = title,
                                                                   .stableWindowId = stableId,
                                                               });
        ASSERT_TRUE(pane.IsOk()) << pane.GetError().Message();
        visible[paneIndex++] = pane.Unwrap().FrameResult().visible;
        auto ended = pane.Unwrap().End();
        ASSERT_TRUE(ended.IsOk()) << ended.GetError().Message();
    }
    EXPECT_TRUE(visible[0]);
    EXPECT_FALSE(visible[1]);
    auto nextHostEnded = nextHost.Unwrap().End();
    ASSERT_TRUE(nextHostEnded.IsOk()) << nextHostEnded.GetError().Message();
    auto nextFrameEnded = nextFrame.End();
    ASSERT_TRUE(nextFrameEnded.IsOk()) << nextFrameEnded.GetError().Message();
    EndNativeDockWindow();
}

TEST(DguiDockRuntime, SinglePaneRetainsVisibleDuctStyledDragTab) {
    duct::dgui::test::ImGuiContextGuard guard(480.0F, 320.0F);
    NativeDockFixture fixture;
    DguiRuntime frameRuntime;
    DguiDockRuntime dockRuntime;
    const auto hostId = HostId(7);
    const auto paneId = PaneId(701);
    const auto nodeId = NodeId(70);
    const DguiDockTopologySnapshot topology{
        .host = hostId,
        .root = nodeId,
        .nodes = {Leaf(70, {paneId}, paneId, true)},
        .panes = {Pane(701, 70, true)},
    };
    const ImGuiStyle styleBefore = ImGui::GetStyle();

    BeginNativeDockWindow();
    auto frameResult = duct::dgui::test::BeginFrame(frameRuntime, fixture.draw);
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetError().Message();
    auto frame = std::move(frameResult).Unwrap();
    auto host = dockRuntime.BeginHost(frame.Context(), DguiDockHostDesc{
                                                           .id = hostId,
                                                           .stableId = "duct.test.single-tab-host",
                                                           .size = {.x = 440.0F, .y = 280.0F},
                                                           .topology = topology,
                                                       });
    ASSERT_TRUE(host.IsOk()) << host.GetError().Message();
    auto pane = dockRuntime.BeginPane(frame.Context(),
                                      DguiDockPaneDesc{
                                          .host = hostId,
                                          .id = paneId,
                                          .semanticNode = nodeId,
                                          .title = "Single Pane",
                                          .stableWindowId = "duct.test.single-pane",
                                          .iconRole = duct::ui_theme::EditorIconRole::EditorScene,
                                      });
    ASSERT_TRUE(pane.IsOk()) << pane.GetError().Message();

    ImGuiWindow* nativeWindow = ImGui::FindWindowByName("Single Pane###duct.test.single-pane");
    ASSERT_NE(nativeWindow, nullptr);
    ASSERT_NE(nativeWindow->DockNode, nullptr);
    EXPECT_EQ(nativeWindow->DockNode->MergedFlags & ImGuiDockNodeFlags_AutoHideTabBar, 0);
    EXPECT_EQ(nativeWindow->DockNode->MergedFlags & ImGuiDockNodeFlags_NoTabBar, 0);
    EXPECT_EQ(nativeWindow->DockNode->MergedFlags & ImGuiDockNodeFlags_HiddenTabBar, 0);
    EXPECT_NE(nativeWindow->DockNode->MergedFlags & ImGuiDockNodeFlags_NoWindowMenuButton, 0);
    ASSERT_NE(nativeWindow->DockNode->TabBar, nullptr);
    ASSERT_EQ(nativeWindow->DockNode->TabBar->Tabs.Size, 1);
    EXPECT_FLOAT_EQ(nativeWindow->WindowBorderSize, 0.0F);
    EXPECT_FLOAT_EQ(nativeWindow->WindowPadding.x, 0.0F);
    EXPECT_FLOAT_EQ(nativeWindow->WindowPadding.y, 0.0F);
    EXPECT_FLOAT_EQ(ImGui::GetStyle().TabBarOverlineSize, 0.0F);
    ASSERT_NE(fixture.theme.Current(), nullptr);
    const auto& tokens = *fixture.theme.Current();
    ExpectColorNear(
        ImGui::GetStyle().Colors[ImGuiCol_TabSelected],
        tokens.colors[static_cast<std::size_t>(duct::ui_theme::UiColorRole::SurfaceActive)]);
    ExpectColorNear(
        ImGui::GetStyle().Colors[ImGuiCol_TabSelectedOverline],
        tokens.colors[static_cast<std::size_t>(duct::ui_theme::UiColorRole::OverlayTransparent)]);
    EXPECT_EQ(ImGui::GetFont(), ImGui::GetIO().Fonts->Fonts[0]);

    auto paneEnded = pane.Unwrap().End();
    ASSERT_TRUE(paneEnded.IsOk()) << paneEnded.GetError().Message();
    EXPECT_FLOAT_EQ(ImGui::GetStyle().WindowBorderSize, styleBefore.WindowBorderSize);
    EXPECT_FLOAT_EQ(ImGui::GetStyle().TabBarOverlineSize, styleBefore.TabBarOverlineSize);
    auto hostEnded = host.Unwrap().End();
    ASSERT_TRUE(hostEnded.IsOk()) << hostEnded.GetError().Message();
    auto frameEnded = frame.End();
    ASSERT_TRUE(frameEnded.IsOk()) << frameEnded.GetError().Message();
    EndNativeDockWindow();

    BeginNativeDockWindow();
    auto nextFrameResult = duct::dgui::test::BeginFrame(frameRuntime, fixture.draw);
    ASSERT_TRUE(nextFrameResult.IsOk()) << nextFrameResult.GetError().Message();
    auto nextFrame = std::move(nextFrameResult).Unwrap();
    auto nextHost =
        dockRuntime.BeginHost(nextFrame.Context(), DguiDockHostDesc{
                                                       .id = hostId,
                                                       .stableId = "duct.test.single-tab-host",
                                                       .size = {.x = 440.0F, .y = 280.0F},
                                                       .topology = topology,
                                                   });
    ASSERT_TRUE(nextHost.IsOk()) << nextHost.GetError().Message();
    auto nextPane = dockRuntime.BeginPane(
        nextFrame.Context(), DguiDockPaneDesc{
                                 .host = hostId,
                                 .id = paneId,
                                 .semanticNode = nodeId,
                                 .title = "Single Pane",
                                 .stableWindowId = "duct.test.single-pane",
                                 .iconRole = duct::ui_theme::EditorIconRole::EditorScene,
                             });
    ASSERT_TRUE(nextPane.IsOk()) << nextPane.GetError().Message();
    nativeWindow = ImGui::FindWindowByName("Single Pane###duct.test.single-pane");
    ASSERT_NE(nativeWindow, nullptr);
    ASSERT_NE(nativeWindow->DockNode, nullptr);
    ASSERT_NE(nativeWindow->DockNode->TabBar, nullptr);
    EXPECT_GT(nativeWindow->DockNode->TabBar->BarRect.GetHeight(), 0.0F);
    ASSERT_EQ(nativeWindow->DockNode->TabBar->Tabs.Size, 1);
    EXPECT_GT(nativeWindow->DockNode->TabBar->Tabs[0].Width, 0.0F);
    auto expectedIcon = fixture.icons.Icon(duct::ui_theme::EditorIconRole::EditorScene);
    ASSERT_TRUE(expectedIcon.IsOk()) << expectedIcon.GetError().Message();
    const ImTextureID expectedTexture =
        static_cast<ImTextureID>(expectedIcon.Unwrap().texture.Pack());
    bool foundTabIcon = false;
    for (const ImDrawCmd& command : nativeWindow->DockNode->TabBar->Window->DrawList->CmdBuffer) {
        if (command.ElemCount > 0 && command.GetTexID() == expectedTexture) {
            foundTabIcon = true;
            break;
        }
    }
    EXPECT_TRUE(foundTabIcon);
    auto nextPaneEnded = nextPane.Unwrap().End();
    ASSERT_TRUE(nextPaneEnded.IsOk()) << nextPaneEnded.GetError().Message();
    auto nextHostEnded = nextHost.Unwrap().End();
    ASSERT_TRUE(nextHostEnded.IsOk()) << nextHostEnded.GetError().Message();
    auto nextFrameEnded = nextFrame.End();
    ASSERT_TRUE(nextFrameEnded.IsOk()) << nextFrameEnded.GetError().Message();
    EndNativeDockWindow();
}

} // namespace
