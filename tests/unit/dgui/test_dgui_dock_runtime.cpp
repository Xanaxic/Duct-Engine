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

#include <algorithm>
#include <array>
#include <cfloat>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>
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

void BeginNativeDockWindow(float width = 480.0F, float height = 320.0F) {
    ImGui::NewFrame();
    ImGui::SetNextWindowPos(ImVec2{0.0F, 0.0F});
    ImGui::SetNextWindowSize(ImVec2{width, height});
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

auto Split(std::uint64_t id, DguiDockSemanticNodeId first, DguiDockSemanticNodeId second,
           float ratio) -> DguiDockSemanticNode {
    return DguiDockSemanticNode{
        .id = NodeId(id),
        .content =
            DguiDockSplitNode{
                .axis = DguiDockSplitAxis::Vertical,
                .firstChild = first,
                .secondChild = second,
                .splitRatio = ratio,
            },
    };
}

auto Pane(std::uint64_t id, std::optional<std::uint64_t> node, bool docked,
          bool rawFloating = false, DguiDockPaneSizeConstraints sizeConstraints = {})
    -> DguiDockPaneTopology {
    return DguiDockPaneTopology{
        .id = PaneId(id),
        .semanticNode =
            node.has_value() ? std::optional<DguiDockSemanticNodeId>{NodeId(*node)} : std::nullopt,
        .docked = docked,
        .rawFloating = rawFloating,
        .sizeConstraints = std::move(sizeConstraints),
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

enum class NativeDockDragDirection : std::uint8_t {
    TowardMinimum,
    TowardMaximum,
};

struct NativeDockDragResult {
    float initialExtent = 0.0F;
    float constrainedExtent = 0.0F;
    float peerExtent = 0.0F;
    float availableExtent = 0.0F;
};

[[nodiscard]] auto ExerciseNativeDockSplitter(bool declareWindowConstraints,
                                              NativeDockDragDirection direction,
                                              std::string_view runId)
    -> std::optional<NativeDockDragResult> {
    constexpr ImVec2 kDockspaceSize{640.0F, 360.0F};
    constexpr float kMinimumExtent = 180.0F;
    constexpr float kMaximumExtent = 260.0F;
    duct::dgui::test::ImGuiContextGuard guard(720.0F, 440.0F);
    ImGuiIO& io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;
    io.IniFilename = nullptr;

    const std::string suffix{runId};
    const std::string hostName = "Native dock constraint host###host-" + suffix;
    const std::string constrainedName = "Constrained pane###constrained-" + suffix;
    const std::string peerName = "Peer pane###peer-" + suffix;
    const std::string dockspaceName = "Native dock constraint space###dockspace-" + suffix;
    ImGuiID dockspaceId = 0;
    ImGuiID constrainedNodeId = 0;
    ImGuiID peerNodeId = 0;
    bool topologyInitialized = false;

    const auto drawFrame = [&](std::optional<ImVec2> pointer,
                               std::optional<bool> primaryButtonDown) {
        if (pointer.has_value()) {
            io.AddMousePosEvent(pointer->x, pointer->y);
        }
        if (primaryButtonDown.has_value()) {
            io.AddMouseButtonEvent(ImGuiMouseButton_Left, *primaryButtonDown);
        }

        ImGui::NewFrame();
        ImGui::SetNextWindowPos(ImVec2{0.0F, 0.0F}, ImGuiCond_Always);
        ImGui::SetNextWindowSize(kDockspaceSize, ImGuiCond_Always);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2{0.0F, 0.0F});
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0F);
        constexpr ImGuiWindowFlags kHostFlags =
            ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoCollapse |
            ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
            ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoNavFocus |
            ImGuiWindowFlags_NoSavedSettings;
        ImGui::Begin(hostName.c_str(), nullptr, kHostFlags);
        dockspaceId = ImGui::GetID(dockspaceName.c_str());
        if (!topologyInitialized) {
            ImGui::DockBuilderRemoveNode(dockspaceId);
            ImGui::DockBuilderAddNode(dockspaceId, ImGuiDockNodeFlags_DockSpace);
            ImGui::DockBuilderSetNodeSize(dockspaceId, kDockspaceSize);
            peerNodeId = dockspaceId;
            ImGui::DockBuilderSplitNode(peerNodeId, ImGuiDir_Left, 0.5F, &constrainedNodeId,
                                        &peerNodeId);
            ImGui::DockBuilderDockWindow(constrainedName.c_str(), constrainedNodeId);
            ImGui::DockBuilderDockWindow(peerName.c_str(), peerNodeId);
            ImGui::DockBuilderFinish(dockspaceId);
            topologyInitialized = true;
        }
        ImGui::DockSpace(dockspaceId, ImVec2{0.0F, 0.0F});
        ImGui::End();
        ImGui::PopStyleVar(2);

        if (declareWindowConstraints) {
            ImGui::SetNextWindowSizeConstraints(ImVec2{kMinimumExtent, 0.0F},
                                                ImVec2{kMaximumExtent, FLT_MAX});
        }
        const ImGuiWindow* existingConstrained = ImGui::FindWindowByName(constrainedName.c_str());
        if (existingConstrained == nullptr || existingConstrained->DockNode == nullptr) {
            ImGui::SetNextWindowDockID(constrainedNodeId, ImGuiCond_Always);
        }
        ImGui::Begin(constrainedName.c_str(), nullptr, ImGuiWindowFlags_NoSavedSettings);
        ImGui::End();
        const ImGuiWindow* existingPeer = ImGui::FindWindowByName(peerName.c_str());
        if (existingPeer == nullptr || existingPeer->DockNode == nullptr) {
            ImGui::SetNextWindowDockID(peerNodeId, ImGuiCond_Always);
        }
        ImGui::Begin(peerName.c_str(), nullptr, ImGuiWindowFlags_NoSavedSettings);
        ImGui::End();
        ImGui::Render();
    };

    // The first frame creates the builder topology; the second frame materializes stable leaf
    // geometry before the real pointer interaction begins.
    drawFrame(std::nullopt, std::nullopt);
    drawFrame(std::nullopt, std::nullopt);

    ImGuiWindow* constrainedWindow = ImGui::FindWindowByName(constrainedName.c_str());
    ImGuiWindow* peerWindow = ImGui::FindWindowByName(peerName.c_str());
    ImGuiDockNode* rootNode = ImGui::DockBuilderGetNode(dockspaceId);
    if (constrainedWindow == nullptr || constrainedWindow->DockNode == nullptr ||
        peerWindow == nullptr || peerWindow->DockNode == nullptr || rootNode == nullptr ||
        rootNode->ChildNodes[0] == nullptr || rootNode->ChildNodes[1] == nullptr) {
        ADD_FAILURE()
            << "Native dock verification failed to materialize its two-pane topology: "
            << "constrainedWindow=" << (constrainedWindow != nullptr) << " constrainedDockNode="
            << (constrainedWindow != nullptr && constrainedWindow->DockNode != nullptr)
            << " constrainedDockId="
            << (constrainedWindow != nullptr ? constrainedWindow->DockId : 0)
            << " requestedConstrainedNodeId=" << constrainedNodeId
            << " peerWindow=" << (peerWindow != nullptr)
            << " peerDockNode=" << (peerWindow != nullptr && peerWindow->DockNode != nullptr)
            << " peerDockId=" << (peerWindow != nullptr ? peerWindow->DockId : 0)
            << " requestedPeerNodeId=" << peerNodeId << " dockspaceId=" << dockspaceId
            << " rootNode=" << (rootNode != nullptr)
            << " rootNodeId=" << (rootNode != nullptr ? rootNode->ID : 0) << " rootFirstChildId="
            << (rootNode != nullptr && rootNode->ChildNodes[0] != nullptr
                    ? rootNode->ChildNodes[0]->ID
                    : 0)
            << " rootSecondChildId="
            << (rootNode != nullptr && rootNode->ChildNodes[1] != nullptr
                    ? rootNode->ChildNodes[1]->ID
                    : 0)
            << " rootFirstChild=" << (rootNode != nullptr && rootNode->ChildNodes[0] != nullptr)
            << " rootSecondChild=" << (rootNode != nullptr && rootNode->ChildNodes[1] != nullptr);
        return std::nullopt;
    }

    const float initialExtent = constrainedWindow->DockNode->Size.x;
    const ImVec2 splitterPosition{
        (constrainedWindow->DockNode->Rect().Max.x + peerWindow->DockNode->Rect().Min.x) * 0.5F,
        rootNode->Pos.y + rootNode->Size.y * 0.5F,
    };
    const float targetX = direction == NativeDockDragDirection::TowardMinimum
                              ? rootNode->Pos.x - 1000.0F
                              : rootNode->Rect().Max.x + 1000.0F;
    const ImVec2 targetPosition{targetX, splitterPosition.y};

    // Exercise the splitter through public mouse input only. The hover frame makes the next frame
    // a real press on the separator; no internal splitter ID or ActiveId is synthesized.
    drawFrame(splitterPosition, false);
    drawFrame(splitterPosition, true);
    drawFrame(targetPosition, std::nullopt);
    drawFrame(targetPosition, false);

    constrainedWindow = ImGui::FindWindowByName(constrainedName.c_str());
    peerWindow = ImGui::FindWindowByName(peerName.c_str());
    rootNode = ImGui::DockBuilderGetNode(dockspaceId);
    if (constrainedWindow == nullptr || constrainedWindow->DockNode == nullptr ||
        peerWindow == nullptr || peerWindow->DockNode == nullptr || rootNode == nullptr) {
        ADD_FAILURE() << "Native dock verification lost its materialized topology after dragging";
        return std::nullopt;
    }

    return NativeDockDragResult{
        .initialExtent = initialExtent,
        .constrainedExtent = constrainedWindow->DockNode->Size.x,
        .peerExtent = peerWindow->DockNode->Size.x,
        .availableExtent =
            std::max(0.0F, rootNode->Size.x - ImGui::GetStyle().DockingSeparatorSize),
    };
}

TEST(DguiDockRuntime, NativeDockedWindowSizeConstraintsClampSplitterDrag) {
    constexpr float kMinimumExtent = 180.0F;
    constexpr float kMaximumExtent = 260.0F;
    constexpr float kGeometryEpsilon = 0.5F;

    const auto unconstrainedMinimum =
        ExerciseNativeDockSplitter(false, NativeDockDragDirection::TowardMinimum, "control-min");
    ASSERT_TRUE(unconstrainedMinimum.has_value());
    EXPECT_LT(unconstrainedMinimum->constrainedExtent, kMinimumExtent - kGeometryEpsilon);
    EXPECT_LT(unconstrainedMinimum->constrainedExtent,
              unconstrainedMinimum->initialExtent - kGeometryEpsilon);

    const auto unconstrainedMaximum =
        ExerciseNativeDockSplitter(false, NativeDockDragDirection::TowardMaximum, "control-max");
    ASSERT_TRUE(unconstrainedMaximum.has_value());
    EXPECT_GT(unconstrainedMaximum->constrainedExtent, kMaximumExtent + kGeometryEpsilon);
    EXPECT_GT(unconstrainedMaximum->constrainedExtent,
              unconstrainedMaximum->initialExtent + kGeometryEpsilon);

    const auto constrainedMinimum =
        ExerciseNativeDockSplitter(true, NativeDockDragDirection::TowardMinimum, "bounded-min");
    ASSERT_TRUE(constrainedMinimum.has_value());
    EXPECT_GE(constrainedMinimum->constrainedExtent, kMinimumExtent - kGeometryEpsilon);
    EXPECT_NEAR(constrainedMinimum->constrainedExtent + constrainedMinimum->peerExtent,
                constrainedMinimum->availableExtent, kGeometryEpsilon);
    EXPECT_TRUE(std::isfinite(constrainedMinimum->constrainedExtent));
    EXPECT_TRUE(std::isfinite(constrainedMinimum->peerExtent));
    EXPECT_GE(constrainedMinimum->constrainedExtent, 0.0F);
    EXPECT_GE(constrainedMinimum->peerExtent, 0.0F);

    const auto constrainedMaximum =
        ExerciseNativeDockSplitter(true, NativeDockDragDirection::TowardMaximum, "bounded-max");
    ASSERT_TRUE(constrainedMaximum.has_value());
    EXPECT_LE(constrainedMaximum->constrainedExtent, kMaximumExtent + kGeometryEpsilon);
    EXPECT_NEAR(constrainedMaximum->constrainedExtent + constrainedMaximum->peerExtent,
                constrainedMaximum->availableExtent, kGeometryEpsilon);
    EXPECT_TRUE(std::isfinite(constrainedMaximum->constrainedExtent));
    EXPECT_TRUE(std::isfinite(constrainedMaximum->peerExtent));
    EXPECT_GE(constrainedMaximum->constrainedExtent, 0.0F);
    EXPECT_GE(constrainedMaximum->peerExtent, 0.0F);
}

TEST(DguiDockRuntime, PublicPaneResultUsesTypedGeometryAndViewportIdentity) {
    const DguiDockPaneResult result{};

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

TEST(DguiDockRuntime, ReapplyingCollapsedBottomTabGroupKeepsEveryPaneInAValidTopology) {
    duct::dgui::test::ImGuiContextGuard guard(480.0F, 320.0F);
    NativeDockFixture fixture;
    DguiRuntime frameRuntime;
    DguiDockRuntime dockRuntime;
    const auto hostId = HostId(8);
    const auto mainNode = NodeId(81);
    const auto bottomNode = NodeId(82);
    const auto rootNode = NodeId(80);
    const std::array paneIds{PaneId(801), PaneId(802), PaneId(803), PaneId(804)};
    const auto topology = [&](float ratio) {
        return DguiDockTopologySnapshot{
            .host = hostId,
            .root = rootNode,
            .nodes = {Split(80, mainNode, bottomNode, ratio),
                      Leaf(81, {paneIds[0]}, paneIds[0], true),
                      Leaf(82, {paneIds[1], paneIds[2], paneIds[3]}, paneIds[1])},
            .panes = {Pane(801, 81, true), Pane(802, 82, true), Pane(803, 82, true),
                      Pane(804, 82, true)},
        };
    };
    const auto submit = [&](DguiFrame& frame, const DguiDockTopologySnapshot& input,
                            std::uint64_t revision) -> duct::Result<void> {
        auto host =
            dockRuntime.BeginHost(frame.Context(), DguiDockHostDesc{
                                                       .id = hostId,
                                                       .stableId = "duct.test.collapsed-bottom",
                                                       .size = {.x = 440.0F, .y = 280.0F},
                                                       .topology = input,
                                                       .topologyRevision = revision,
                                                   });
        EXPECT_TRUE(host.IsOk()) << host.GetError().Message();
        if (host.IsErr()) {
            return duct::Result<void>::Err(std::move(host).TakeError());
        }
        const std::array titles{"Main", "Assets", "Console", "Output"};
        const std::array stableIds{"duct.test.collapsed.main", "duct.test.collapsed.assets",
                                   "duct.test.collapsed.console", "duct.test.collapsed.output"};
        for (std::size_t index = 0; index < paneIds.size(); ++index) {
            const auto semanticNode = index == 0 ? mainNode : bottomNode;
            auto pane = dockRuntime.BeginPane(
                frame.Context(),
                DguiDockPaneDesc{
                    .host = hostId,
                    .id = paneIds[index],
                    .semanticNode = semanticNode,
                    .title = titles[index],
                    .stableWindowId = stableIds[index],
                    .scrollOwner = index == 0 ? DguiDockPaneScrollOwner::NativeWindow
                                              : DguiDockPaneScrollOwner::PaneContent,
                });
            EXPECT_TRUE(pane.IsOk()) << pane.GetError().Message();
            if (pane.IsErr()) {
                return duct::Result<void>::Err(std::move(pane).TakeError());
            }
            auto ended = pane.Unwrap().End();
            EXPECT_TRUE(ended.IsOk()) << ended.GetError().Message();
            if (ended.IsErr()) {
                return duct::Result<void>::Err(std::move(ended).TakeError());
            }
        }
        return host.Unwrap().End();
    };

    BeginNativeDockWindow();
    auto frameResult = duct::dgui::test::BeginFrame(frameRuntime, fixture.draw);
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetError().Message();
    auto frame = std::move(frameResult).Unwrap();
    auto expanded = submit(frame, topology(0.65F), 1);
    ASSERT_TRUE(expanded.IsOk()) << expanded.GetError().Message();
    ASSERT_TRUE(frame.End().IsOk());
    EndNativeDockWindow();

    BeginNativeDockWindow();
    auto collapsedFrameResult = duct::dgui::test::BeginFrame(frameRuntime, fixture.draw);
    ASSERT_TRUE(collapsedFrameResult.IsOk()) << collapsedFrameResult.GetError().Message();
    auto collapsedFrame = std::move(collapsedFrameResult).Unwrap();
    auto collapsed = submit(collapsedFrame, topology((280.0F - 24.0F) / 280.0F), 2);
    ASSERT_TRUE(collapsed.IsOk()) << collapsed.GetError().Message();
    auto observed = dockRuntime.Topology(hostId);
    ASSERT_TRUE(observed.IsOk()) << observed.GetError().Message();
    EXPECT_TRUE(ValidateDguiDockTopology(observed.Unwrap()).IsOk());
    ASSERT_TRUE(collapsedFrame.End().IsOk());
    EndNativeDockWindow();
}

TEST(DguiDockRuntime, ClampsPersistedExtremeSplitSizeRefsAfterDockSpace) {
    duct::dgui::test::ImGuiContextGuard guard(480.0F, 1320.0F);
    NativeDockFixture fixture;
    DguiRuntime frameRuntime;
    DguiDockRuntime dockRuntime;
    const auto hostId = HostId(10);
    const auto rootNode = NodeId(100);
    const auto mainNode = NodeId(101);
    const auto bottomNode = NodeId(102);
    const auto mainPane = PaneId(1001);
    const auto bottomPane = PaneId(1002);
    constexpr float kHostHeight = 1258.0F;
    constexpr float kBottomMaximum = kHostHeight * 0.45F;
    const DguiDockTopologySnapshot topology{
        .host = hostId,
        .root = rootNode,
        .nodes = {Split(100, mainNode, bottomNode, 274.0F / kHostHeight),
                  Leaf(101, {mainPane}, mainPane, true), Leaf(102, {bottomPane}, bottomPane)},
        .panes =
            {
                Pane(1001, 101, true, false,
                     DguiDockPaneSizeConstraints{.height = {.minimum = 300.0F}}),
                Pane(1002, 102, true, false,
                     DguiDockPaneSizeConstraints{
                         .height = {.minimum = 160.0F, .maximum = kBottomMaximum}}),
            },
    };

    BeginNativeDockWindow(480.0F, 1300.0F);
    auto frameResult = duct::dgui::test::BeginFrame(frameRuntime, fixture.draw);
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetError().Message();
    auto frame = std::move(frameResult).Unwrap();
    const ImGuiID nativeRootId = ImGui::GetID("duct.test.constrained-restore");
    auto host =
        dockRuntime.BeginHost(frame.Context(), DguiDockHostDesc{
                                                   .id = hostId,
                                                   .stableId = "duct.test.constrained-restore",
                                                   .size = {.x = 440.0F, .y = kHostHeight},
                                                   .topology = topology,
                                                   .captureTopology = false,
                                               });
    ASSERT_TRUE(host.IsOk()) << host.GetError().Message();
    const ImGuiDockNode* nativeRoot = ImGui::DockBuilderGetNode(nativeRootId);
    ASSERT_NE(nativeRoot, nullptr);
    ASSERT_NE(nativeRoot->ChildNodes[0], nullptr);
    ASSERT_NE(nativeRoot->ChildNodes[1], nullptr);
    EXPECT_GE(nativeRoot->ChildNodes[0]->SizeRef.y, 300.0F);
    EXPECT_LE(nativeRoot->ChildNodes[1]->SizeRef.y, kBottomMaximum + 0.5F);
    ASSERT_TRUE(host.Unwrap().End().IsOk());
    ASSERT_TRUE(frame.End().IsOk());
    EndNativeDockWindow();
}

TEST(DguiDockRuntime, RenormalizesConstrainedSplitBeforeShrunkenHostIsLaidOut) {
    duct::dgui::test::ImGuiContextGuard guard(480.0F, 1040.0F);
    NativeDockFixture fixture;
    DguiRuntime frameRuntime;
    DguiDockRuntime dockRuntime;
    const auto hostId = HostId(11);
    const auto rootNode = NodeId(110);
    const auto mainNode = NodeId(111);
    const auto bottomNode = NodeId(112);
    const auto mainPane = PaneId(1101);
    const auto bottomPane = PaneId(1102);
    const DguiDockTopologySnapshot topology{
        .host = hostId,
        .root = rootNode,
        .nodes = {Split(110, mainNode, bottomNode, 0.70F), Leaf(111, {mainPane}, mainPane, true),
                  Leaf(112, {bottomPane}, bottomPane)},
        .panes = {Pane(1101, 111, true), Pane(1102, 112, true)},
    };
    const auto submitPanes = [&](DguiFrame& frame) -> duct::Result<void> {
        for (const auto [paneId, nodeId, title, stableId] :
             std::array{std::tuple{mainPane, mainNode, "Main", "duct.test.resize.main"},
                        std::tuple{bottomPane, bottomNode, "Bottom", "duct.test.resize.bottom"}}) {
            auto pane = dockRuntime.BeginPane(frame.Context(), DguiDockPaneDesc{
                                                                   .host = hostId,
                                                                   .id = paneId,
                                                                   .semanticNode = nodeId,
                                                                   .title = title,
                                                                   .stableWindowId = stableId,
                                                               });
            if (pane.IsErr()) {
                return duct::Result<void>::Err(std::move(pane).TakeError());
            }
            auto ended = pane.Unwrap().End();
            if (ended.IsErr()) {
                return duct::Result<void>::Err(std::move(ended).TakeError());
            }
        }
        return duct::Result<void>::Ok();
    };
    ImGuiID nativeRootId = 0;
    const auto drawHost = [&](float hostHeight, float bottomMaximum) -> duct::Result<void> {
        auto constrainedTopology = topology;
        constrainedTopology.panes[0].sizeConstraints.height.minimum = 300.0F;
        constrainedTopology.panes[1].sizeConstraints.height = {
            .minimum = 160.0F,
            .maximum = bottomMaximum,
        };
        BeginNativeDockWindow(480.0F, hostHeight + 42.0F);
        auto frameResult = duct::dgui::test::BeginFrame(frameRuntime, fixture.draw);
        if (frameResult.IsErr()) {
            return duct::Result<void>::Err(std::move(frameResult).TakeError());
        }
        auto frame = std::move(frameResult).Unwrap();
        nativeRootId = ImGui::GetID("duct.test.constrained-resize");
        auto host =
            dockRuntime.BeginHost(frame.Context(), DguiDockHostDesc{
                                                       .id = hostId,
                                                       .stableId = "duct.test.constrained-resize",
                                                       .size = {.x = 440.0F, .y = hostHeight},
                                                       .topology = constrainedTopology,
                                                       .captureTopology = false,
                                                   });
        if (host.IsErr()) {
            return duct::Result<void>::Err(std::move(host).TakeError());
        }
        auto panes = submitPanes(frame);
        if (panes.IsErr()) {
            return panes;
        }
        auto hostEnded = host.Unwrap().End();
        if (hostEnded.IsErr()) {
            return duct::Result<void>::Err(std::move(hostEnded).TakeError());
        }
        auto frameEnded = frame.End();
        if (frameEnded.IsErr()) {
            return duct::Result<void>::Err(std::move(frameEnded).TakeError());
        }
        EndNativeDockWindow();
        return duct::Result<void>::Ok();
    };

    auto initial = drawHost(1000.0F, 450.0F);
    ASSERT_TRUE(initial.IsOk()) << initial.GetError().Message();
    auto resized = drawHost(506.0F, 506.0F * 0.45F);
    ASSERT_TRUE(resized.IsOk()) << resized.GetError().Message();
    const ImGuiDockNode* nativeRoot = ImGui::DockBuilderGetNode(nativeRootId);
    ASSERT_NE(nativeRoot, nullptr);
    ASSERT_NE(nativeRoot->ChildNodes[0], nullptr);
    ASSERT_NE(nativeRoot->ChildNodes[1], nullptr);
    EXPECT_NEAR(nativeRoot->Size.y, 506.0F, 0.5F)
        << "child sizes=" << nativeRoot->ChildNodes[0]->Size.y << ","
        << nativeRoot->ChildNodes[1]->Size.y << " refs=" << nativeRoot->ChildNodes[0]->SizeRef.y
        << "," << nativeRoot->ChildNodes[1]->SizeRef.y;
    EXPECT_GE(nativeRoot->ChildNodes[0]->Size.y, 300.0F - 0.5F);
    EXPECT_LE(nativeRoot->ChildNodes[1]->Size.y, 506.0F * 0.45F + 0.5F);
    EXPECT_GE(nativeRoot->ChildNodes[0]->SizeRef.y, 300.0F);
    EXPECT_LE(nativeRoot->ChildNodes[1]->SizeRef.y, 506.0F * 0.45F + 0.5F);
}

TEST(DguiDockRuntime, HostSmallerThanNominalMinimumsUsesProportionalEffectiveMinimums) {
    constexpr float kAvailableHeight = 230.0F;
    constexpr float kExpectedMainHeight = 150.0F;
    constexpr float kExpectedTrayHeight = 80.0F;
    duct::dgui::test::ImGuiContextGuard guard(480.0F, 360.0F);
    NativeDockFixture fixture;
    DguiRuntime frameRuntime;
    DguiDockRuntime dockRuntime;
    const auto hostId = HostId(13);
    const auto rootNode = NodeId(130);
    const auto mainNode = NodeId(131);
    const auto trayNode = NodeId(132);
    const auto mainPane = PaneId(1301);
    const auto trayPane = PaneId(1302);
    DguiDockTopologySnapshot topology{
        .host = hostId,
        .root = rootNode,
        .nodes = {Split(130, mainNode, trayNode, 0.75F), Leaf(131, {mainPane}, mainPane, true),
                  Leaf(132, {trayPane}, trayPane)},
        .panes =
            {
                Pane(1301, 131, true, false,
                     DguiDockPaneSizeConstraints{.height = {.minimum = 300.0F}}),
                Pane(1302, 132, true, false,
                     DguiDockPaneSizeConstraints{.height = {.minimum = 160.0F, .maximum = 220.0F}}),
            },
    };
    auto projected = ResolveDguiDockTopologySplitConstraints(topology, 0.0F);
    ASSERT_TRUE(projected.IsOk()) << projected.GetError().Message();
    ASSERT_EQ(projected.Unwrap().size(), 1U);
    auto resolved = ResolveDguiDockSplitExtents(kAvailableHeight, projected.Unwrap()[0].first,
                                                projected.Unwrap()[0].second);
    ASSERT_TRUE(resolved.IsOk()) << resolved.GetError().Message();
    EXPECT_TRUE(resolved.Unwrap().minimumsCompressed);
    EXPECT_FLOAT_EQ(resolved.Unwrap().firstMinimum, kExpectedMainHeight);
    EXPECT_FLOAT_EQ(resolved.Unwrap().secondMinimum, kExpectedTrayHeight);

    // DGUI's native dock style owns a zero-width separator; the host extent is therefore the
    // exact available split extent used by the shared production solver.
    const float hostHeight = kAvailableHeight;
    BeginNativeDockWindow(480.0F, hostHeight + 42.0F);
    auto frameResult = duct::dgui::test::BeginFrame(frameRuntime, fixture.draw);
    ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetError().Message();
    auto frame = std::move(frameResult).Unwrap();
    const ImGuiID nativeRootId = ImGui::GetID("duct.test.proportional-minimums");
    auto host =
        dockRuntime.BeginHost(frame.Context(), DguiDockHostDesc{
                                                   .id = hostId,
                                                   .stableId = "duct.test.proportional-minimums",
                                                   .size = {.x = 440.0F, .y = hostHeight},
                                                   .topology = topology,
                                                   .captureTopology = false,
                                               });

    ASSERT_TRUE(host.IsOk()) << host.GetError().Message();
    const ImGuiDockNode* nativeRoot = ImGui::DockBuilderGetNode(nativeRootId);
    ASSERT_NE(nativeRoot, nullptr);
    ASSERT_NE(nativeRoot->ChildNodes[0], nullptr);
    ASSERT_NE(nativeRoot->ChildNodes[1], nullptr);
    EXPECT_NEAR(nativeRoot->ChildNodes[0]->SizeRef.y, kExpectedMainHeight, 0.5F);
    EXPECT_NEAR(nativeRoot->ChildNodes[1]->SizeRef.y, kExpectedTrayHeight, 0.5F);
    EXPECT_NEAR(nativeRoot->ChildNodes[0]->SizeRef.y + nativeRoot->ChildNodes[1]->SizeRef.y,
                kAvailableHeight, 0.5F);
    ASSERT_TRUE(host.Unwrap().End().IsOk());
    ASSERT_TRUE(frame.End().IsOk());
    EndNativeDockWindow();
}

TEST(DguiDockRuntime, ActiveSplitterStopsAtConfiguredMaximumInTheSameFrame) {
    duct::dgui::test::ImGuiContextGuard guard(480.0F, 560.0F);
    NativeDockFixture fixture;
    DguiRuntime frameRuntime;
    DguiDockRuntime dockRuntime;
    const auto hostId = HostId(12);
    const auto rootNode = NodeId(120);
    const auto mainNode = NodeId(121);
    const auto bottomNode = NodeId(122);
    const auto mainPane = PaneId(1201);
    const auto bottomPane = PaneId(1202);
    DguiDockTopologySnapshot topology{
        .host = hostId,
        .root = rootNode,
        .nodes = {Split(120, mainNode, bottomNode, 0.60F), Leaf(121, {mainPane}, mainPane, true),
                  Leaf(122, {bottomPane}, bottomPane)},
        .panes =
            {
                Pane(1201, 121, true, false,
                     DguiDockPaneSizeConstraints{.height = {.minimum = 200.0F}}),
                Pane(1202, 122, true, false,
                     DguiDockPaneSizeConstraints{.height = {.minimum = 100.0F}}),
            },
    };
    topology.nodes[2].sizeConstraints.height =
        DguiDockExtentLimits{.minimum = 100.0F, .maximum = 225.0F};
    const auto submitPanes = [&](DguiFrame& frame) -> duct::Result<void> {
        for (const auto [paneId, nodeId, title, stableId] :
             std::array{std::tuple{mainPane, mainNode, "Main", "duct.test.drag.main"},
                        std::tuple{bottomPane, bottomNode, "Bottom", "duct.test.drag.bottom"}}) {
            auto pane = dockRuntime.BeginPane(frame.Context(), DguiDockPaneDesc{
                                                                   .host = hostId,
                                                                   .id = paneId,
                                                                   .semanticNode = nodeId,
                                                                   .title = title,
                                                                   .stableWindowId = stableId,
                                                               });
            if (pane.IsErr()) {
                return duct::Result<void>::Err(std::move(pane).TakeError());
            }
            auto ended = pane.Unwrap().End();
            if (ended.IsErr()) {
                return duct::Result<void>::Err(std::move(ended).TakeError());
            }
        }
        return duct::Result<void>::Ok();
    };
    ImGuiID nativeRootId = 0;
    const auto drawFrame = [&](std::optional<ImVec2> pointer,
                               std::optional<bool> primaryButtonDown) -> duct::Result<void> {
        if (pointer.has_value()) {
            duct::dgui::test::QueueMousePosition(pointer->x, pointer->y);
        }
        if (primaryButtonDown.has_value()) {
            duct::dgui::test::QueuePrimaryMouseButton(*primaryButtonDown);
        }
        BeginNativeDockWindow(480.0F, 542.0F);
        auto frameResult = duct::dgui::test::BeginFrame(frameRuntime, fixture.draw);
        if (frameResult.IsErr()) {
            return duct::Result<void>::Err(std::move(frameResult).TakeError());
        }
        auto frame = std::move(frameResult).Unwrap();
        nativeRootId = ImGui::GetID("duct.test.constrained-drag");
        auto host =
            dockRuntime.BeginHost(frame.Context(), DguiDockHostDesc{
                                                       .id = hostId,
                                                       .stableId = "duct.test.constrained-drag",
                                                       .size = {.x = 440.0F, .y = 500.0F},
                                                       .topology = topology,
                                                       .captureTopology = false,
                                                   });
        if (host.IsErr()) {
            return duct::Result<void>::Err(std::move(host).TakeError());
        }
        auto panes = submitPanes(frame);
        if (panes.IsErr()) {
            return panes;
        }
        auto hostEnded = host.Unwrap().End();
        if (hostEnded.IsErr()) {
            return hostEnded;
        }
        auto frameEnded = frame.End();
        if (frameEnded.IsErr()) {
            return duct::Result<void>::Err(std::move(frameEnded).TakeError());
        }
        EndNativeDockWindow();
        return duct::Result<void>::Ok();
    };

    for (int frame = 0; frame < 2; ++frame) {
        auto materialized = drawFrame(std::nullopt, std::nullopt);
        ASSERT_TRUE(materialized.IsOk()) << materialized.GetError().Message();
    }
    const ImGuiDockNode* nativeRoot = ImGui::DockBuilderGetNode(nativeRootId);
    ASSERT_NE(nativeRoot, nullptr);
    ASSERT_NE(nativeRoot->ChildNodes[0], nullptr);
    ASSERT_NE(nativeRoot->ChildNodes[1], nullptr);
    const ImVec2 splitterPosition{
        nativeRoot->Pos.x + nativeRoot->Size.x * 0.5F,
        (nativeRoot->ChildNodes[0]->Rect().Max.y + nativeRoot->ChildNodes[1]->Rect().Min.y) * 0.5F,
    };

    for (const auto [pointer, button] :
         std::array{std::pair{splitterPosition, std::optional<bool>{false}},
                    std::pair{splitterPosition, std::optional<bool>{true}},
                    std::pair{ImVec2{splitterPosition.x, -1000.0F}, std::optional<bool>{}},
                    std::pair{ImVec2{splitterPosition.x, -1000.0F}, std::optional<bool>{false}}}) {
        auto dragged = drawFrame(pointer, button);
        ASSERT_TRUE(dragged.IsOk()) << dragged.GetError().Message();
    }

    nativeRoot = ImGui::DockBuilderGetNode(nativeRootId);
    ASSERT_NE(nativeRoot, nullptr);
    ASSERT_NE(nativeRoot->ChildNodes[0], nullptr);
    ASSERT_NE(nativeRoot->ChildNodes[1], nullptr);
    EXPECT_GE(nativeRoot->ChildNodes[0]->Size.y, 274.0F - 0.5F);
    EXPECT_LE(nativeRoot->ChildNodes[1]->Size.y, 225.0F + 0.5F);
}

TEST(DguiDockRuntime, UndockingTheOnlyPaneFromALeafClearsItsStaleSemanticAnchor) {
    duct::dgui::test::ImGuiContextGuard guard(480.0F, 320.0F);
    NativeDockFixture fixture;
    DguiRuntime frameRuntime;
    DguiDockRuntime dockRuntime;
    const auto hostId = HostId(9);
    const auto rootNode = NodeId(90);
    const auto mainNode = NodeId(91);
    const auto panelNode = NodeId(92);
    const auto mainPane = PaneId(901);
    const auto panelPane = PaneId(902);
    const DguiDockTopologySnapshot topology{
        .host = hostId,
        .root = rootNode,
        .nodes = {Split(90, mainNode, panelNode, 0.65F), Leaf(91, {mainPane}, mainPane, true),
                  Leaf(92, {panelPane}, panelPane)},
        .panes = {Pane(901, 91, true), Pane(902, 92, true)},
    };
    const auto submitPane = [&](DguiFrame& frame, DguiDockPaneId paneId,
                                DguiDockSemanticNodeId node, std::string_view title,
                                std::string_view stableId, bool floatingCloseButton = false) {
        auto pane =
            dockRuntime.BeginPane(frame.Context(), DguiDockPaneDesc{
                                                       .host = hostId,
                                                       .id = paneId,
                                                       .semanticNode = node,
                                                       .title = title,
                                                       .stableWindowId = stableId,
                                                       .floatingCloseButton = floatingCloseButton,
                                                   });
        EXPECT_TRUE(pane.IsOk()) << pane.GetError().Message();
        if (pane.IsErr()) {
            return duct::Result<void>::Err(std::move(pane).TakeError());
        }
        auto ended = pane.Unwrap().End();
        if (ended.IsErr()) {
            return duct::Result<void>::Err(std::move(ended).TakeError());
        }
        return duct::Result<void>::Ok();
    };

    BeginNativeDockWindow();
    auto firstFrameResult = duct::dgui::test::BeginFrame(frameRuntime, fixture.draw);
    ASSERT_TRUE(firstFrameResult.IsOk()) << firstFrameResult.GetError().Message();
    auto firstFrame = std::move(firstFrameResult).Unwrap();
    auto firstHost =
        dockRuntime.BeginHost(firstFrame.Context(), DguiDockHostDesc{
                                                        .id = hostId,
                                                        .stableId = "duct.test.undock-leaf",
                                                        .size = {.x = 440.0F, .y = 280.0F},
                                                        .topology = topology,
                                                    });
    ASSERT_TRUE(firstHost.IsOk()) << firstHost.GetError().Message();
    ASSERT_TRUE(
        submitPane(firstFrame, mainPane, mainNode, "Main", "duct.test.undock-leaf.main").IsOk());
    ASSERT_TRUE(
        submitPane(firstFrame, panelPane, panelNode, "Panel", "duct.test.undock-leaf.panel", true)
            .IsOk());
    ImGuiWindow* nativePanel = ImGui::FindWindowByName("Panel###duct.test.undock-leaf.panel");
    ASSERT_NE(nativePanel, nullptr);
    EXPECT_FALSE(nativePanel->HasCloseButton);
    ASSERT_TRUE(firstHost.Unwrap().End().IsOk());
    ASSERT_TRUE(firstFrame.End().IsOk());
    EndNativeDockWindow();

    nativePanel = ImGui::FindWindowByName("Panel###duct.test.undock-leaf.panel");
    ASSERT_NE(nativePanel, nullptr);
    ASSERT_NE(nativePanel->DockNode, nullptr);
    ImGui::DockContextProcessUndockWindow(ImGui::GetCurrentContext(), nativePanel);
    ASSERT_EQ(nativePanel->DockNode, nullptr);

    BeginNativeDockWindow();
    auto nextFrameResult = duct::dgui::test::BeginFrame(frameRuntime, fixture.draw);
    ASSERT_TRUE(nextFrameResult.IsOk()) << nextFrameResult.GetError().Message();
    auto nextFrame = std::move(nextFrameResult).Unwrap();
    auto nextHost =
        dockRuntime.BeginHost(nextFrame.Context(), DguiDockHostDesc{
                                                       .id = hostId,
                                                       .stableId = "duct.test.undock-leaf",
                                                       .size = {.x = 440.0F, .y = 280.0F},
                                                       .topology = topology,
                                                   });
    ASSERT_TRUE(nextHost.IsOk()) << nextHost.GetError().Message();
    ASSERT_TRUE(
        submitPane(nextFrame, mainPane, mainNode, "Main", "duct.test.undock-leaf.main").IsOk());
    ASSERT_TRUE(
        submitPane(nextFrame, panelPane, panelNode, "Panel", "duct.test.undock-leaf.panel", true)
            .IsOk());
    nativePanel = ImGui::FindWindowByName("Panel###duct.test.undock-leaf.panel");
    ASSERT_NE(nativePanel, nullptr);
    EXPECT_TRUE(nativePanel->HasCloseButton);
    EXPECT_FLOAT_EQ(nativePanel->WindowBorderSize, 1.0F);
    ASSERT_NE(fixture.theme.Current(), nullptr);
    EXPECT_FLOAT_EQ(
        nativePanel->WindowRounding,
        fixture.theme.Current()
            ->metrics[static_cast<std::size_t>(duct::ui_theme::UiMetricRole::BorderRadius)]);
    auto ended = nextHost.Unwrap().End();
    ASSERT_TRUE(ended.IsOk()) << ended.GetError().Message();
    auto observed = dockRuntime.Topology(hostId);
    ASSERT_TRUE(observed.IsOk()) << observed.GetError().Message();
    const auto panel =
        std::ranges::find(observed.Unwrap().panes, panelPane, &DguiDockPaneTopology::id);
    ASSERT_NE(panel, observed.Unwrap().panes.end());
    EXPECT_TRUE(panel->rawFloating);
    EXPECT_FALSE(panel->semanticNode.has_value());
    ASSERT_TRUE(nextFrame.End().IsOk());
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
    ASSERT_NE(fixture.theme.Current(), nullptr);
    const auto& tokens = *fixture.theme.Current();
    auto pane = dockRuntime.BeginPane(frame.Context(),
                                      DguiDockPaneDesc{
                                          .host = hostId,
                                          .id = paneId,
                                          .semanticNode = nodeId,
                                          .title = "Single Pane",
                                          .stableWindowId = "duct.test.single-pane",
                                          .iconRole = duct::ui_theme::EditorIconRole::EditorScene,
                                          .iconOnlyWhenDocked = true,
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
    ExpectColorNear(
        ImGui::GetStyle().Colors[ImGuiCol_TabSelected],
        tokens.colors[static_cast<std::size_t>(duct::ui_theme::UiColorRole::SurfaceSelected)]);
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
                                 .iconOnlyWhenDocked = true,
                             });
    ASSERT_TRUE(nextPane.IsOk()) << nextPane.GetError().Message();
    nativeWindow = ImGui::FindWindowByName("Single Pane###duct.test.single-pane");
    ASSERT_NE(nativeWindow, nullptr);
    ASSERT_NE(nativeWindow->DockNode, nullptr);
    ASSERT_NE(nativeWindow->DockNode->TabBar, nullptr);
    EXPECT_GT(nativeWindow->DockNode->TabBar->BarRect.GetHeight(), 0.0F);
    ASSERT_EQ(nativeWindow->DockNode->TabBar->Tabs.Size, 1);
    EXPECT_GT(nativeWindow->DockNode->TabBar->Tabs[0].Width, 0.0F);
    EXPECT_NEAR(nativeWindow->DockNode->TabBar->Tabs[0].Width, nativeWindow->DockNode->Size.x,
                0.01F);
    EXPECT_FLOAT_EQ(nativeWindow->DockNode->TabBar->BarRect.Min.x, nativeWindow->DockNode->Pos.x);
    EXPECT_FLOAT_EQ(nativeWindow->DC.DockTabItemRect.Min.x, nativeWindow->DockNode->Pos.x);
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

TEST(DguiDockRuntime, TabMergeWithDisjointRangesUsesTheStrongestMinimum) {
    const auto hostId = HostId(81);
    const auto leafId = NodeId(810);
    const auto firstPane = PaneId(811);
    const auto secondPane = PaneId(812);
    const DguiDockTopologySnapshot topology{
        .host = hostId,
        .root = leafId,
        .nodes = {Leaf(810, {firstPane, secondPane}, firstPane, true)},
        .panes = {Pane(811, 810, true, false,
                       {.width = {.minimum = 100.0F, .maximum = 150.0F},
                        .height = {.minimum = 80.0F, .maximum = 120.0F}}),
                  Pane(812, 810, true, false,
                       {.width = {.minimum = 200.0F, .maximum = 260.0F},
                        .height = {.minimum = 140.0F, .maximum = 180.0F}})},
    };

    auto resolved = ResolveDguiDockLeafSizeConstraints(topology, leafId);

    ASSERT_TRUE(resolved.IsOk()) << resolved.GetError().Message();
    EXPECT_FLOAT_EQ(resolved.Unwrap().width.minimum, 200.0F);
    ASSERT_TRUE(resolved.Unwrap().width.maximum.has_value());
    EXPECT_FLOAT_EQ(*resolved.Unwrap().width.maximum, 200.0F);
    EXPECT_FLOAT_EQ(resolved.Unwrap().height.minimum, 140.0F);
    ASSERT_TRUE(resolved.Unwrap().height.maximum.has_value());
    EXPECT_FLOAT_EQ(*resolved.Unwrap().height.maximum, 140.0F);
}

TEST(DguiDockRuntime, ConstrainedTransientPaneGeometryIsPresentationStateNotError) {
    duct::dgui::test::ImGuiContextGuard guard(480.0F, 320.0F);
    NativeDockFixture fixture;
    DguiRuntime frameRuntime;
    DguiDockRuntime dockRuntime;
    const auto hostId = HostId(82);
    const auto leafId = NodeId(820);
    const auto paneId = PaneId(821);
    const DguiDockTopologySnapshot topology{
        .host = hostId,
        .root = leafId,
        .nodes = {Leaf(820, {paneId}, paneId, true)},
        .panes = {Pane(821, 820, true, false,
                       {.width = {.minimum = 300.0F}, .height = {.minimum = 200.0F}})},
    };

    bool visible = false;
    DguiDockPanePresentationState presentation = DguiDockPanePresentationState::Hidden;
    for (int frameIndex = 0; frameIndex < 2; ++frameIndex) {
        BeginNativeDockWindow();
        auto frameResult = duct::dgui::test::BeginFrame(frameRuntime, fixture.draw);
        ASSERT_TRUE(frameResult.IsOk()) << frameResult.GetError().Message();
        auto frame = std::move(frameResult).Unwrap();
        auto host = dockRuntime.BeginHost(frame.Context(), {.id = hostId,
                                                            .stableId = "duct.test.transient-pane",
                                                            .size = {.x = 120.0F, .y = 90.0F},
                                                            .topology = topology});
        ASSERT_TRUE(host.IsOk()) << host.GetError().Message();
        auto pane = dockRuntime.BeginPane(frame.Context(),
                                          {.host = hostId,
                                           .id = paneId,
                                           .semanticNode = leafId,
                                           .title = "Constrained",
                                           .stableWindowId = "duct.test.transient-pane.content"});
        ASSERT_TRUE(pane.IsOk()) << pane.GetError().Message();
        visible = pane.Unwrap().FrameResult().visible;
        presentation = pane.Unwrap().FrameResult().presentation;
        ASSERT_TRUE(pane.Unwrap().End().IsOk());
        ASSERT_TRUE(host.Unwrap().End().IsOk());
        ASSERT_TRUE(frame.End().IsOk());
        EndNativeDockWindow();
    }
    EXPECT_TRUE(visible);
    EXPECT_EQ(presentation, DguiDockPanePresentationState::Transitioning);
}

TEST(DguiDockRuntime, ImplicitDockScopeRollbackLeavesTheRuntimeReusable) {
    duct::dgui::test::ImGuiContextGuard guard(480.0F, 320.0F);
    NativeDockFixture fixture;
    DguiRuntime frameRuntime;
    DguiDockRuntime dockRuntime;
    const auto hostId = HostId(83);
    const auto leafId = NodeId(830);
    const auto paneId = PaneId(831);
    const DguiDockTopologySnapshot topology{
        .host = hostId,
        .root = leafId,
        .nodes = {Leaf(830, {paneId}, paneId, true)},
        .panes = {Pane(831, 830, true)},
    };

    const auto drawFrame = [&](bool explicitEnd) -> duct::Result<void> {
        BeginNativeDockWindow();
        auto frameResult = duct::dgui::test::BeginFrame(frameRuntime, fixture.draw);
        if (frameResult.IsErr()) {
            return duct::Result<void>::Err(std::move(frameResult).TakeError());
        }
        auto frame = std::move(frameResult).Unwrap();
        {
            auto host =
                dockRuntime.BeginHost(frame.Context(), {.id = hostId,
                                                        .stableId = "duct.test.scope-rollback",
                                                        .size = {.x = 440.0F, .y = 280.0F},
                                                        .topology = topology});
            if (host.IsErr()) {
                return duct::Result<void>::Err(std::move(host).TakeError());
            }
            auto pane = dockRuntime.BeginPane(
                frame.Context(), {.host = hostId,
                                  .id = paneId,
                                  .semanticNode = leafId,
                                  .title = "Rollback",
                                  .stableWindowId = "duct.test.scope-rollback.content"});
            if (pane.IsErr()) {
                return duct::Result<void>::Err(std::move(pane).TakeError());
            }
            if (explicitEnd) {
                auto paneEnded = pane.Unwrap().End();
                if (paneEnded.IsErr()) {
                    return duct::Result<void>::Err(std::move(paneEnded).TakeError());
                }
                auto hostEnded = host.Unwrap().End();
                if (hostEnded.IsErr()) {
                    return hostEnded;
                }
            }
        }
        auto frameEnded = frame.End();
        EndNativeDockWindow();
        if (frameEnded.IsErr()) {
            return duct::Result<void>::Err(std::move(frameEnded).TakeError());
        }
        return duct::Result<void>::Ok();
    };

    auto rolledBack = drawFrame(false);
    ASSERT_TRUE(rolledBack.IsOk()) << rolledBack.GetError().Message();
    auto reused = drawFrame(true);
    ASSERT_TRUE(reused.IsOk()) << reused.GetError().Message();
}

TEST(DguiDockRuntime, ArbitraryNativeSplitMergeUndockAndRedockRemainValid) {
    duct::dgui::test::ImGuiContextGuard guard(760.0F, 520.0F);
    NativeDockFixture fixture;
    DguiRuntime frameRuntime;
    DguiDockRuntime dockRuntime;
    const auto hostId = HostId(84);
    const auto firstPane = PaneId(841);
    const auto secondPane = PaneId(842);
    const auto thirdPane = PaneId(843);
    const auto firstLeaf = NodeId(8410);
    const auto secondLeaf = NodeId(8420);
    const auto thirdLeaf = NodeId(8430);
    const auto nestedSplit = NodeId(8440);
    const auto root = NodeId(8450);
    DguiDockTopologySnapshot topology{
        .host = hostId,
        .root = root,
        .nodes = {Split(8450, firstLeaf, nestedSplit, 0.55F),
                  Leaf(8410, {firstPane}, firstPane, true),
                  Split(8440, secondLeaf, thirdLeaf, 0.5F), Leaf(8420, {secondPane}, secondPane),
                  Leaf(8430, {thirdPane}, thirdPane)},
        .panes = {Pane(841, 8410, true, false,
                       {.width = {.minimum = 260.0F}, .height = {.minimum = 180.0F}}),
                  Pane(842, 8420, true, false,
                       {.width = {.minimum = 180.0F, .maximum = 360.0F},
                        .height = {.minimum = 140.0F}}),
                  Pane(843, 8430, true, false,
                       {.width = {.minimum = 220.0F}, .height = {.minimum = 160.0F}})},
    };
    const std::array paneIds{firstPane, secondPane, thirdPane};
    const std::array<std::string_view, 3> titles{"First", "Second", "Third"};
    const std::array<std::string_view, 3> stableIds{
        "duct.test.arbitrary.first", "duct.test.arbitrary.second", "duct.test.arbitrary.third"};

    const auto drawFrame =
        [&](const DguiDockTopologySnapshot& input) -> duct::Result<DguiDockTopologySnapshot> {
        BeginNativeDockWindow(720.0F, 480.0F);
        auto frameResult = duct::dgui::test::BeginFrame(frameRuntime, fixture.draw);
        if (frameResult.IsErr()) {
            return duct::Result<DguiDockTopologySnapshot>::Err(std::move(frameResult).TakeError());
        }
        auto frame = std::move(frameResult).Unwrap();
        auto host = dockRuntime.BeginHost(frame.Context(), {.id = hostId,
                                                            .stableId = "duct.test.arbitrary-host",
                                                            .size = {.x = 680.0F, .y = 420.0F},
                                                            .topology = input});
        if (host.IsErr()) {
            return duct::Result<DguiDockTopologySnapshot>::Err(std::move(host).TakeError());
        }
        for (std::size_t index = 0; index < paneIds.size(); ++index) {
            const auto paneInput =
                std::ranges::find(input.panes, paneIds[index], &DguiDockPaneTopology::id);
            if (paneInput == input.panes.end()) {
                return duct::Result<DguiDockTopologySnapshot>::Err(duct::ErrorCode::InvalidData,
                                                                   "Test input lost a pane",
                                                                   duct::ErrorSubsystem::Editor);
            }
            auto pane =
                dockRuntime.BeginPane(frame.Context(), {.host = hostId,
                                                        .id = paneIds[index],
                                                        .semanticNode = paneInput->semanticNode,
                                                        .title = titles[index],
                                                        .stableWindowId = stableIds[index],
                                                        .floatingCloseButton = true});
            if (pane.IsErr()) {
                return duct::Result<DguiDockTopologySnapshot>::Err(std::move(pane).TakeError());
            }
            auto paneEnded = pane.Unwrap().End();
            if (paneEnded.IsErr()) {
                return duct::Result<DguiDockTopologySnapshot>::Err(
                    std::move(paneEnded).TakeError());
            }
        }
        auto hostEnded = host.Unwrap().End();
        if (hostEnded.IsErr()) {
            return duct::Result<DguiDockTopologySnapshot>::Err(std::move(hostEnded).TakeError());
        }
        auto observed = dockRuntime.Topology(hostId);
        auto frameEnded = frame.End();
        EndNativeDockWindow();
        if (observed.IsErr()) {
            return duct::Result<DguiDockTopologySnapshot>::Err(std::move(observed).TakeError());
        }
        if (frameEnded.IsErr()) {
            return duct::Result<DguiDockTopologySnapshot>::Err(std::move(frameEnded).TakeError());
        }
        return observed;
    };

    const auto advanceFrames = [&](DguiDockTopologySnapshot input,
                                   int frameCount) -> duct::Result<DguiDockTopologySnapshot> {
        for (int frameIndex = 0; frameIndex < frameCount; ++frameIndex) {
            auto drawn = drawFrame(input);
            if (drawn.IsErr()) {
                return drawn;
            }
            input = std::move(drawn).Unwrap();
        }
        return duct::Result<DguiDockTopologySnapshot>::Ok(std::move(input));
    };

    auto materialized = advanceFrames(topology, 2);
    ASSERT_TRUE(materialized.IsOk()) << materialized.GetError().Message();
    topology = std::move(materialized).Unwrap();

    const auto findWindow = [&](std::size_t index) {
        const std::string nativeName =
            std::string(titles[index]) + "###" + std::string(stableIds[index]);
        return ImGui::FindWindowByName(nativeName.c_str());
    };
    const auto queueDock = [&](std::size_t payloadIndex, std::size_t targetIndex,
                               ImGuiDir splitDirection) {
        ImGuiWindow* payload = findWindow(payloadIndex);
        ImGuiWindow* target = findWindow(targetIndex);
        ASSERT_NE(payload, nullptr);
        ASSERT_NE(target, nullptr);
        ASSERT_NE(target->DockNode, nullptr);
        if (payload->DockNode == target->DockNode && splitDirection == ImGuiDir_None) {
            return;
        }
        ImGui::DockContextQueueDock(ImGui::GetCurrentContext(), target, target->DockNode, payload,
                                    splitDirection, 0.5F, false);
    };

    queueDock(1, 0, ImGuiDir_None);
    auto merged = advanceFrames(topology, 3);
    ASSERT_TRUE(merged.IsOk()) << merged.GetError().Message();
    topology = std::move(merged).Unwrap();
    ASSERT_TRUE(ValidateDguiDockTopology(topology).IsOk());
    const auto mergedFirst =
        std::ranges::find(topology.panes, firstPane, &DguiDockPaneTopology::id);
    const auto mergedSecond =
        std::ranges::find(topology.panes, secondPane, &DguiDockPaneTopology::id);
    ASSERT_NE(mergedFirst, topology.panes.end());
    ASSERT_NE(mergedSecond, topology.panes.end());
    EXPECT_EQ(mergedFirst->semanticNode, mergedSecond->semanticNode);

    queueDock(2, 0, ImGuiDir_Right);
    auto resplit = advanceFrames(topology, 3);
    ASSERT_TRUE(resplit.IsOk()) << resplit.GetError().Message();
    topology = std::move(resplit).Unwrap();
    ASSERT_TRUE(ValidateDguiDockTopology(topology).IsOk());
    const auto resplitFirst =
        std::ranges::find(topology.panes, firstPane, &DguiDockPaneTopology::id);
    const auto resplitThird =
        std::ranges::find(topology.panes, thirdPane, &DguiDockPaneTopology::id);
    ASSERT_NE(resplitFirst, topology.panes.end());
    ASSERT_NE(resplitThird, topology.panes.end());
    EXPECT_NE(resplitFirst->semanticNode, resplitThird->semanticNode);

    ImGuiWindow* second = findWindow(1);
    ASSERT_NE(second, nullptr);
    ASSERT_NE(second->DockNode, nullptr);
    ImGui::DockContextQueueUndockWindow(ImGui::GetCurrentContext(), second);
    auto undocked = advanceFrames(topology, 3);
    ASSERT_TRUE(undocked.IsOk()) << undocked.GetError().Message();
    topology = std::move(undocked).Unwrap();
    const auto floatingSecond =
        std::ranges::find(topology.panes, secondPane, &DguiDockPaneTopology::id);
    ASSERT_NE(floatingSecond, topology.panes.end());
    EXPECT_TRUE(floatingSecond->rawFloating);
    EXPECT_FALSE(floatingSecond->semanticNode.has_value());

    queueDock(1, 2, ImGuiDir_None);
    auto redocked = advanceFrames(topology, 3);
    ASSERT_TRUE(redocked.IsOk()) << redocked.GetError().Message();
    topology = std::move(redocked).Unwrap();
    ASSERT_TRUE(ValidateDguiDockTopology(topology).IsOk());
    for (const auto& pane : topology.panes) {
        EXPECT_TRUE(pane.docked);
        EXPECT_FALSE(pane.rawFloating);
        EXPECT_TRUE(pane.semanticNode.has_value());
    }
    const auto redockedSecond =
        std::ranges::find(topology.panes, secondPane, &DguiDockPaneTopology::id);
    const auto redockedThird =
        std::ranges::find(topology.panes, thirdPane, &DguiDockPaneTopology::id);
    ASSERT_NE(redockedSecond, topology.panes.end());
    ASSERT_NE(redockedThird, topology.panes.end());
    EXPECT_EQ(redockedSecond->semanticNode, redockedThird->semanticNode);

    // Repeat real native requests instead of mutating the semantic model directly. This covers
    // ImGui's multi-frame node cleanup and ID reuse paths, which are where stale bindings used to
    // turn legal user docking into fatal contract errors.
    constexpr int kDockOperationCycles = 24;
    for (int cycle = 0; cycle < kDockOperationCycles; ++cycle) {
        queueDock(1, 0, ImGuiDir_None);
        auto movedToFirst = advanceFrames(topology, 3);
        ASSERT_TRUE(movedToFirst.IsOk()) << movedToFirst.GetError().Message();
        topology = std::move(movedToFirst).Unwrap();
        ASSERT_TRUE(ValidateDguiDockTopology(topology).IsOk());

        queueDock(1, 2, ImGuiDir_None);
        auto movedToThird = advanceFrames(topology, 3);
        ASSERT_TRUE(movedToThird.IsOk()) << movedToThird.GetError().Message();
        topology = std::move(movedToThird).Unwrap();
        ASSERT_TRUE(ValidateDguiDockTopology(topology).IsOk());

        second = findWindow(1);
        ASSERT_NE(second, nullptr);
        ASSERT_NE(second->DockNode, nullptr);
        ImGui::DockContextQueueUndockWindow(ImGui::GetCurrentContext(), second);
        auto floated = advanceFrames(topology, 3);
        ASSERT_TRUE(floated.IsOk()) << floated.GetError().Message();
        topology = std::move(floated).Unwrap();
        const auto floatedPane =
            std::ranges::find(topology.panes, secondPane, &DguiDockPaneTopology::id);
        ASSERT_NE(floatedPane, topology.panes.end());
        EXPECT_TRUE(floatedPane->rawFloating);
        EXPECT_FALSE(floatedPane->semanticNode.has_value());

        queueDock(1, cycle % 2 == 0 ? 0 : 2, ImGuiDir_None);
        auto settled = advanceFrames(topology, 3);
        ASSERT_TRUE(settled.IsOk()) << settled.GetError().Message();
        topology = std::move(settled).Unwrap();
        ASSERT_TRUE(ValidateDguiDockTopology(topology).IsOk());
        for (const auto& pane : topology.panes) {
            EXPECT_TRUE(pane.docked);
            EXPECT_FALSE(pane.rawFloating);
            EXPECT_TRUE(pane.semanticNode.has_value());
        }
    }
}

} // namespace
