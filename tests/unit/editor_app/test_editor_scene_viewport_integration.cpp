#include "editor-app/app/product/dispatch/editor_scene_intent_dispatcher.h"
#include "editor-app/app/product/projection/editor_scene_projector.h"
#include "editor-app/app/workbench/viewport/editor_viewport_controller.h"
#include "editor-app/app/workspace/editor_pane_identity.h"
#include "editor-app/app/workspace/editor_workspace_presets.h"
#include "editor_formal_pane_registry_test_support.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <optional>
#include <string_view>
#include <variant>
#include <vector>

namespace {

using namespace duct::editor;
using duct::editor::test_support::SharedFormalFrozenEditorPaneRegistry;

constexpr auto Pane(std::uint64_t value) -> EditorPaneInstanceId {
    return EditorPaneInstanceId{value};
}

constexpr auto Window(std::uint32_t index) -> duct::platform::WindowId {
    return {.index = index, .generation = 1};
}

constexpr auto Workspace(std::uint64_t value) -> EditorWorkspaceInstanceId {
    return EditorWorkspaceInstanceId{value};
}

constexpr auto WindowHost(std::uint64_t value) -> EditorWindowHostId {
    return EditorWindowHostId{value};
}

constexpr auto DockHost(std::uint64_t value) -> duct::dgui::DguiDockHostId {
    return duct::dgui::DguiDockHostId{value};
}

constexpr auto DockPane(std::uint64_t value) -> duct::dgui::DguiDockPaneId {
    return duct::dgui::DguiDockPaneId{value};
}

auto Geometry(float width, float height, std::uint64_t host, std::uint64_t pane,
              std::uint64_t viewport, float dpi = 1.0F) -> EditorSceneViewportPaneGeometry {
    return {
        .paneRect = {.min = {.x = 0.0F, .y = 0.0F}, .max = {.x = width, .y = height}},
        .imageRect = {.min = {.x = 0.0F, .y = 0.0F}, .max = {.x = width, .y = height}},
        .dockHost = duct::dgui::DguiDockHostId{host},
        .dockPane = duct::dgui::DguiDockPaneId{pane},
        .platformViewport = duct::dgui::DguiPlatformViewportId{viewport},
        .dpiScale = dpi,
        .visible = true,
        .paneFocused = true,
        .paneHovered = true,
        .imageFocused = true,
        .imageHovered = true,
    };
}

auto Frame() -> EditorProductFrameView {
    return {
        .frameSerial = 7,
        .activeDocumentName = "foundry_blockout.ductscene",
        .activeToolName = "Select",
        .viewportCamera = {},
        .viewportSize = EditorViewportSize{.width = 1920, .height = 1080},
    };
}

auto ScenePane(std::uint64_t value, std::string_view key) -> EditorPaneInstanceState {
    EditorDockRegion region = EditorDockRegion::Documents;
    if (key == kEditorHierarchyStableKey || key == kEditorInspectorStableKey) {
        region = EditorDockRegion::Panels;
    } else if (key == kEditorAssetBrowserStableKey || key == kEditorConsoleStableKey ||
               key == kEditorOutputLogStableKey) {
        region = EditorDockRegion::Utilities;
    }
    return {
        .id = Pane(value),
        .stableKey = MakeEditorPaneStableKey(key),
        .workspaceKind = EditorWorkspaceKind::Scene,
        .workspace = Workspace(1),
        .dockPane = DockPane(100 + value),
        .windowHost = WindowHost(10),
        .dockHost = DockHost(20 + static_cast<std::uint64_t>(region)),
        .open = true,
    };
}

auto ScenePanes() -> std::vector<EditorPaneInstanceState> {
    return {
        ScenePane(1, kEditorSceneViewportStableKey), ScenePane(2, kEditorHierarchyStableKey),
        ScenePane(3, kEditorInspectorStableKey),     ScenePane(4, kEditorAssetBrowserStableKey),
        ScenePane(5, kEditorConsoleStableKey),       ScenePane(6, kEditorOutputLogStableKey),
    };
}

void RemoveFromHost(EditorPaneInstanceState& pane) {
    pane.windowHost.reset();
    pane.dockHost.reset();
    pane.open = false;
}

auto ResolveNodeRect(const duct::dgui::DguiDockTopologySnapshot& topology,
                     duct::dgui::DguiDockSemanticNodeId current,
                     duct::dgui::DguiDockSemanticNodeId target, duct::dgui::DguiRect rect)
    -> std::optional<duct::dgui::DguiRect> {
    if (current == target) {
        return rect;
    }
    const auto found =
        std::ranges::find(topology.nodes, current, &duct::dgui::DguiDockSemanticNode::id);
    if (found == topology.nodes.end()) {
        return std::nullopt;
    }
    const auto* split = std::get_if<duct::dgui::DguiDockSplitNode>(&found->content);
    if (split == nullptr) {
        return std::nullopt;
    }
    auto first = rect;
    auto second = rect;
    if (split->axis == duct::dgui::DguiDockSplitAxis::Horizontal) {
        const float splitX = rect.min.x + rect.Width() * split->splitRatio;
        first.max.x = splitX;
        second.min.x = splitX;
    } else {
        const float splitY = rect.min.y + rect.Height() * split->splitRatio;
        first.max.y = splitY;
        second.min.y = splitY;
    }
    auto resolved = ResolveNodeRect(topology, split->firstChild, target, first);
    return resolved.has_value() ? resolved
                                : ResolveNodeRect(topology, split->secondChild, target, second);
}

auto DocumentsRect(const FrozenEditorPaneRegistry& registry,
                   const std::vector<EditorPaneInstanceState>& panes,
                   duct::dgui::DguiDockHostId host, float width, float height)
    -> duct::Result<duct::dgui::DguiRect> {
    auto topology =
        BuildEditorWorkspaceRegionPreset(registry, {.workspaceKind = EditorWorkspaceKind::Scene,
                                                    .region = EditorDockRegion::Documents,
                                                    .dockHost = host,
                                                    .panes = panes});
    if (topology.IsErr()) {
        return duct::Result<duct::dgui::DguiRect>::Err(std::move(topology).TakeError());
    }
    auto rect =
        ResolveNodeRect(topology.Unwrap(), *topology.Unwrap().root, scene_preset_nodes::Documents,
                        {.min = {}, .max = {.x = width, .y = height}});
    if (!rect.has_value()) {
        return duct::Result<duct::dgui::DguiRect>::Err(
            duct::ErrorCode::InvalidState, "Scene Documents node has no resolved geometry",
            duct::ErrorSubsystem::Editor);
    }
    return duct::Result<duct::dgui::DguiRect>::Ok(*rect);
}

TEST(EditorSceneViewportIntegration, ProjectsOnlyRealFrameAndTextureFacts) {
    auto projection = EditorSceneProjection::Project({
        .frame = Frame(),
        .texture = {.state = EditorSceneViewportTextureState::Valid,
                    .texture = {.index = 4, .generation = 2}},
    });

    ASSERT_TRUE(projection.IsOk()) << projection.GetError().Message();
    const auto view = projection.Unwrap().View();
    EXPECT_EQ(view.viewport.toolLabel, "Select");
    EXPECT_EQ(view.viewport.stats[0], "1920 × 1080");
    EXPECT_FALSE(view.viewport.layoutControlEnabled);
    EXPECT_FALSE(view.viewport.transportControlsEnabled);
    EXPECT_EQ(view.texture.state, EditorSceneViewportTextureState::Valid);

    auto lost = Frame();
    lost.viewportDiagnostic = EditorViewportPreviewDiagnosticState::DeviceLost;
    lost.viewportDiagnosticMessage = "GPU device lost";
    EXPECT_TRUE(
        EditorSceneProjection::Project({.frame = lost,
                                        .texture = {.state = EditorSceneViewportTextureState::Valid,
                                                    .texture = {.index = 4, .generation = 2}}})
            .IsErr());
    EXPECT_TRUE(
        EditorSceneProjection::Project({.frame = Frame(),
                                        .texture = {.state = EditorSceneViewportTextureState::Valid,
                                                    .texture = {.index = 4, .generation = 2},
                                                    .unavailableReason = "stale failure"}})
            .IsErr());
    auto unavailable = EditorSceneProjection::Project(
        {.frame = lost, .texture = {.state = EditorSceneViewportTextureState::Unavailable}});
    ASSERT_TRUE(unavailable.IsOk()) << unavailable.GetError().Message();
    EXPECT_EQ(unavailable.Unwrap().View().texture.unavailableReason, "GPU device lost");
}

TEST(EditorSceneViewportIntegration, DispatchesUiStateAtomicallyAndRejectsFakeTransport) {
    EditorSceneViewportUiState state{};
    const std::array valid{
        EditorSceneViewportIntent{
            EditorSetSceneViewportLayoutIntent{.mode = EditorSceneViewportLayoutMode::Quad}},
        EditorSceneViewportIntent{EditorSelectSceneViewportCellIntent{.stableId = "front"}},
    };
    ASSERT_TRUE(
        DispatchEditorSceneViewportIntents(state, valid, {.capabilities = {.layoutControl = true}})
            .IsOk());
    EXPECT_EQ(state.layoutMode, EditorSceneViewportLayoutMode::Quad);
    EXPECT_EQ(state.activeView, EditorSceneViewportView::Front);

    const auto before = state;
    const std::array invalid{
        EditorSceneViewportIntent{
            EditorSetSceneViewportLayoutIntent{.mode = EditorSceneViewportLayoutMode::Single}},
        EditorSceneViewportIntent{EditorRequestSceneViewportTransportIntent{
            .action = EditorSceneViewportTransportAction::Play}},
    };
    EXPECT_TRUE(
        DispatchEditorSceneViewportIntents(
            state, invalid, {.capabilities = {.layoutControl = true, .transportControls = true}})
            .IsErr());
    EXPECT_EQ(state.layoutMode, before.layoutMode);
    EXPECT_EQ(state.activeView, before.activeView);
}

TEST(EditorSceneViewportIntegration, RoutesInputOnlyFromTheBoundPlatformWindowAndImage) {
    const EditorSceneViewportInputBinding binding{
        .pane = Pane(2),
        .window = Window(3),
        .geometry = Geometry(800.0F, 600.0F, 10, 20, 30),
    };
    duct::platform::Event pointer;
    pointer.type = duct::platform::EventType::MouseMove;
    pointer.windowId = Window(3);
    pointer.data.mouseMove.position.hasDesktop = true;
    pointer.data.mouseMove.position.desktop = {.x = 400.0F, .y = 300.0F};
    auto targeted = ResolveEditorSceneViewportEventTarget(binding, pointer);
    ASSERT_TRUE(targeted.IsOk());
    EXPECT_EQ(targeted.Unwrap(), EditorSceneViewportEventTarget::Pointer);

    pointer.windowId = Window(4);
    auto wrongWindow = ResolveEditorSceneViewportEventTarget(binding, pointer);
    ASSERT_TRUE(wrongWindow.IsOk());
    EXPECT_EQ(wrongWindow.Unwrap(), EditorSceneViewportEventTarget::None);

    pointer.windowId = Window(3);
    pointer.data.mouseMove.position.desktop = {.x = 900.0F, .y = 300.0F};
    auto outside = ResolveEditorSceneViewportEventTarget(binding, pointer);
    ASSERT_TRUE(outside.IsOk());
    EXPECT_EQ(outside.Unwrap(), EditorSceneViewportEventTarget::None);

    duct::platform::Event key;
    key.type = duct::platform::EventType::KeyDown;
    key.windowId = Window(3);
    auto focusedKey = ResolveEditorSceneViewportEventTarget(binding, key);
    ASSERT_TRUE(focusedKey.IsOk());
    EXPECT_EQ(focusedKey.Unwrap(), EditorSceneViewportEventTarget::Keyboard);

    key.windowId = Window(4);
    auto wrongWindowKey = ResolveEditorSceneViewportEventTarget(binding, key);
    ASSERT_TRUE(wrongWindowKey.IsOk());
    EXPECT_EQ(wrongWindowKey.Unwrap(), EditorSceneViewportEventTarget::None);
}

TEST(EditorSceneViewportIntegration, DockMovementChangesExtentAndWindowWithoutDomainStateLoss) {
    EditorViewportController controller;
    controller.Camera().position = {3.0F, 4.0F, 5.0F};
    const auto cameraBefore = controller.Camera();
    const auto selectedEntity = duct::core::GenerateSceneEntityIdV4();
    const std::array selected{selectedEntity};
    auto frame = Frame();
    frame.selectedEntities = selected;

    controller.BeginViewportLayoutFrame();
    ASSERT_TRUE(
        controller.ObserveViewportPane(Pane(2), Window(1), Geometry(900.0F, 500.0F, 10, 20, 30))
            .IsOk());
    ASSERT_TRUE(controller.CurrentPane().has_value());
    EXPECT_EQ(controller.CurrentPane()->renderSize.width, 900U);

    controller.BeginViewportLayoutFrame();
    ASSERT_TRUE(
        controller
            .ObserveViewportPane(Pane(2), Window(2), Geometry(1200.0F, 700.0F, 40, 20, 50, 1.25F))
            .IsOk());
    ASSERT_TRUE(controller.CurrentPane().has_value());
    EXPECT_EQ(controller.CurrentPane()->window, Window(2));
    EXPECT_EQ(controller.CurrentPane()->geometry.platformViewport,
              duct::dgui::DguiPlatformViewportId{50});
    EXPECT_EQ(controller.CurrentPane()->renderSize.width, 1500U);
    EXPECT_EQ(controller.CurrentPane()->renderSize.height, 875U);
    EXPECT_EQ(controller.Camera().position, cameraBefore.position);
    ASSERT_EQ(frame.selectedEntities.size(), 1U);
    EXPECT_EQ(frame.selectedEntities.front(), selectedEntity);
}

TEST(EditorSceneViewportIntegration, DocumentsRegionIsIndependentFromAdjacentRegionMembership) {
    const auto& catalog = SharedFormalFrozenEditorPaneRegistry();
    auto panes = ScenePanes();
    auto initial = DocumentsRect(catalog, panes, DockHost(20), 1920.0F, 1080.0F);
    ASSERT_TRUE(initial.IsOk()) << initial.GetError().Message();

    RemoveFromHost(panes[1]);
    RemoveFromHost(panes[2]);
    auto noRight = DocumentsRect(catalog, panes, DockHost(20), 1920.0F, 1080.0F);
    ASSERT_TRUE(noRight.IsOk()) << noRight.GetError().Message();
    EXPECT_FLOAT_EQ(noRight.Unwrap().Width(), initial.Unwrap().Width());
    EXPECT_FLOAT_EQ(noRight.Unwrap().Height(), initial.Unwrap().Height());

    RemoveFromHost(panes[3]);
    RemoveFromHost(panes[4]);
    RemoveFromHost(panes[5]);
    auto noBottom = DocumentsRect(catalog, panes, DockHost(20), 1920.0F, 1080.0F);
    ASSERT_TRUE(noBottom.IsOk()) << noBottom.GetError().Message();
    EXPECT_FLOAT_EQ(noBottom.Unwrap().Width(), noRight.Unwrap().Width());
    EXPECT_FLOAT_EQ(noBottom.Unwrap().Height(), noRight.Unwrap().Height());
}

TEST(EditorSceneViewportIntegration, DocumentsPresetRejectsAViewportBoundToAnotherRegionHost) {
    const auto& catalog = SharedFormalFrozenEditorPaneRegistry();
    auto panes = ScenePanes();
    panes[0].windowHost = WindowHost(40);
    panes[0].dockHost = DockHost(50);

    auto source =
        BuildEditorWorkspaceRegionPreset(catalog, {.workspaceKind = EditorWorkspaceKind::Scene,
                                                   .region = EditorDockRegion::Documents,
                                                   .dockHost = DockHost(20),
                                                   .panes = panes});
    EXPECT_TRUE(source.IsErr());
    EXPECT_EQ(source.GetError().Code(), duct::ErrorCode::InvalidData);

    auto target = DocumentsRect(catalog, panes, DockHost(50), 1200.0F, 800.0F);
    ASSERT_TRUE(target.IsOk()) << target.GetError().Message();
    EXPECT_GT(target.Unwrap().Width(), 0.0F);
    EXPECT_GT(target.Unwrap().Height(), 0.0F);
}

} // namespace
