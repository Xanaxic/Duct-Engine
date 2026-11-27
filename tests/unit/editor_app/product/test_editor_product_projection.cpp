#include "editor_product_path_fixture.h"

#include "tests/unit/dgui/dgui_dock_test_support.h"

#include "editor-app/app/bootstrap/editor_project_paths.h"
#include "editor-app/app/bootstrap/editor_settings_session.h"
#include "editor-app/app/product/composition/editor_command_menus.h"
#include "editor-app/app/product/composition/editor_product_layout.h"
#include "editor-app/app/product/composition/editor_product_main_menu.h"
#include "editor-app/app/product/dispatch/editor_input_ownership.h"
#include "editor-app/app/product/dispatch/editor_inspector_intent_dispatcher.h"
#include "editor-app/app/product/dispatch/editor_inspector_intent_route.h"
#include "editor-app/app/product/dispatch/editor_scene_intent_dispatcher.h"
#include "editor-app/app/product/editor_domain_session.h"
#include "editor-app/app/product/editor_product_frame_snapshot.h"
#include "editor-app/app/product/editor_product_surface.h"
#include "editor-app/app/product/editor_project_assets.h"
#include "editor-app/app/product/interaction/editor_scene_edit_coordinator.h"
#include "editor-app/app/product/projection/editor_hierarchy_projector.h"
#include "editor-app/app/product/projection/editor_inspector_projector.h"
#include "editor-app/app/product/projection/editor_scene_controls_projector.h"
#include "editor-app/app/product/projection/editor_scene_projector.h"
#include "editor-app/app/workbench/command/editor_command_router.h"
#include "editor-app/app/workbench/document/editor_scene_document.h"
#include "editor-app/app/workbench/editor_workbench.h"
#include "editor-app/app/workspace/editor_scene_pane_frame_context.h"
#include "editor-app/app/workspace/editor_scene_pane_providers.h"
#include "editor-app/app/workspace/editor_scene_workspace_layout_defaults.h"
#include "editor-app/app/workspace/editor_workspace_codec.h"
#include "editor-app/app/workspace/editor_workspace_session.h"
#include "tests/unit/editor_app/assets/editor_box_resource_test_support.h"

#include "engine/application/application_worlds.h"
#include "engine/application/engine_context.h"
#include "engine/application/event_routing.h"
#include "engine/camera/camera_component.h"
#include "engine/camera/camera_system.h"
#include "engine/core/config/project_config.h"
#include "engine/core/math/projection.h"
#include "engine/core/profiler/profiler.h"
#include "engine/ecs/world.h"
#include "engine/jobs/job_system.h"
#include "engine/platform/input.h"
#include "engine/platform/platform.h"
#include "engine/platform/timer.h"
#include "engine/platform/window.h"
#include "engine/rendering/scene_renderer/render_scene_source.h"
#include "engine/scene/components/environment.h"
#include "engine/scene/components/irradiance_volume.h"
#include "engine/scene/components/light.h"
#include "engine/scene/components/mesh_renderer.h"
#include "engine/scene/components/reflection_probe.h"
#include "engine/scene/components/transform.h"
#include "engine/scene/scene_world.h"
#include "engine/scene/systems/compute_world_transforms.h"
#include "engine/ui/dgui/dgui_layout.h"
#include "engine/ui/editor_framework/edit_context.h"
#include "engine/ui/editor_framework/editor_chrome_controller.h"
#include "engine/ui/editor_framework/editor_document_registry.h"
#include "engine/ui/editor_framework/editor_input_system.h"
#include "engine/ui/editor_framework/editor_services.h"
#include "engine/ui/editor_framework/viewport_navigation_tool.h"
#include "engine/ui/editor_surfaces/editor_scene_viewport_pane_surface.h"
#include "engine/ui/editor_tools/editor_tool_manager.h"
#include "engine/ui/imgui_backend/imgui_platform_input.h"
#include "tests/shared/application/render_path_test_support.h"
#include "tests/shared/rendering/mock_rhi_device.h"
#include "tests/shared/temp_dir.h"
#include "tests/support/ui_layout_scale_test_support.h"
#include <algorithm>

#include <gtest/gtest.h>

#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <functional>
#include <optional>
#include <ranges>
#include <string>
#include <thread>
#include <tuple>

namespace duct::editor::product_test {

TEST(EditorProductFrameSnapshot, OwnsProjectedStringsAndSelections) {
    std::string documentName = "Foundry Blockout";
    const std::array selected{core::SceneEntityId{0x10, 0x20}, core::SceneEntityId{0x30, 0x40}};
    auto captured = ProductFrameSnapshot::Capture({
        .frameSerial = 7,
        .activeDocumentName = documentName,
        .activeDocumentDirty = true,
        .selectedEntities = selected,
        .primarySelection = selected.front(),
        .activeToolName = "translate",
        .viewportCamera = {},
        .viewportSize = ViewportSize{.width = 1920, .height = 1080},
    });
    ASSERT_TRUE(captured.IsOk()) << captured.GetError().Message();
    auto snapshot = std::move(captured).Unwrap();

    documentName.assign("mutated");
    const auto view = snapshot.View();
    EXPECT_EQ(view.activeDocumentName, "Foundry Blockout");
    ASSERT_EQ(view.selectedEntities.size(), 2U);
    EXPECT_EQ(view.selectedEntities[1], selected[1]);
}

TEST(EditorProductFrameSnapshot, RejectsIncompleteViewportDiagnostics) {
    const auto captured = ProductFrameSnapshot::Capture({
        .frameSerial = 7,
        .activeDocumentName = "Foundry Blockout",
        .activeToolName = "translate",
        .viewportCamera = {},
        .viewportDiagnostic = ViewportPreviewDiagnosticState::DeviceLost,
    });
    ASSERT_TRUE(captured.IsErr());
    EXPECT_EQ(captured.GetError().Code(), ErrorCode::InvalidData);
}

TEST(EditorProductProjection, DomainSessionRejectsMissingRequiredEngineServices) {
    app::EngineContext engine{};
    DomainSession domain;
    const auto initialized = domain.Initialize(engine);
    ASSERT_TRUE(initialized.IsErr());
    EXPECT_EQ(initialized.GetError().Code(), ErrorCode::InvalidData);
}

TEST(EditorProductProjection, DomainSessionRejectsMissingBoxResourcesBeforeSceneMutation) {
    ecs::World world;
    scene::World sceneWorld{world};
    app::EngineContext engine{.world = &world, .sceneWorld = &sceneWorld};
    test_support::BoxResourceHarness editorBox;
    editorBox.Bind(engine);
    DomainSession domain;

    const auto initialized = domain.Initialize(engine);

    ASSERT_TRUE(initialized.IsErr());
    EXPECT_EQ(initialized.GetError().Code(), ErrorCode::AssetNotFound);
    EXPECT_EQ(sceneWorld.EntityCount(), 0U);
}

TEST_F(EditorWorkbenchProductPathTest, PreferencesChordOpensGeneralAndEscapeClosesSettings) {
    RunFrame(true);
    platform::Event chord{};
    chord.type = platform::EventType::KeyDown;
    chord.data.key.key = static_cast<int>(platform::KeyCode::Comma);
    chord.data.key.modifiers = platform::KeyModifierFlags{} | platform::KeyModifier::Ctrl;
    Queue(chord);
    RunFrame(true);
    chord.type = platform::EventType::KeyUp;
    Queue(chord);
    RunFrame(true, "editor.settings.field.9");
    ASSERT_TRUE(observedTarget);
    Key(platform::KeyCode::Escape, true);
    RunFrame(true);
    Key(platform::KeyCode::Escape, false);
    RunFrame(true, "editor.settings.field.9", false);
    EXPECT_FALSE(observedTarget);
}

TEST_F(EditorProductPathTest, StoredRenderModesReachRequestsWithoutCapabilityRewrite) {
    ScenePaneFrameContext frameContext;
    PaneRegistry registry;
    auto keys = RegisterScenePanes(registry, frameContext);
    ASSERT_TRUE(keys.IsOk());
    auto frozen = registry.Freeze().Unwrap();
    const auto layout = ResolveProductLayout(1280, 720, duct::test::MakeLayoutScale()).Unwrap();
    auto defaults =
        BuildDefaultSceneWorkspaceLayout(frozen, keys.Unwrap(), layout.workspaceMetrics);
    ASSERT_TRUE(defaults.IsOk());
    workspace::AcceptedState accepted{.layout = std::move(defaults.Unwrap().layout),
                                      .anchors = defaults.Unwrap().anchors,
                                      .toolStation = {}};
    ViewportWorkspaceState viewport;
    viewport.layoutMode = scene_viewport::LayoutMode::TwoColumns;
    viewport.renderModes[0] = ViewportRenderMode::Wireframe;
    viewport.renderModes[1] = ViewportRenderMode::Lit;
    const auto path = ResolveUserProjectWorkspacePath(project.id).Unwrap();
    std::filesystem::create_directories(path.parent_path());
    ASSERT_TRUE(workspace::SaveAtomic({accepted, viewport}, path, frozen).IsOk());
    Workbench workbench;
    ASSERT_TRUE(workbench.Initialize(engine, {.settings = &settings}).IsOk());
    ASSERT_TRUE(workbench.LoadWorkspaceIfNeeded(*window, kTestPaneTabHeight).IsOk());
    for (const bool supported : {false, true}) {
        auto requests = PrepareViews(workbench, supported);
        ASSERT_TRUE(requests.IsOk());
        ASSERT_EQ(requests.Unwrap().size(), 2U);
        EXPECT_EQ(std::holds_alternative<render_runtime::ViewWireframeShading>(
                      requests.Unwrap()[0].shading),
                  supported);
        EXPECT_TRUE(
            std::holds_alternative<render_runtime::ViewLitShading>(requests.Unwrap()[1].shading));
    }
    workbench.Shutdown(engine, WorkbenchShutdownPolicy::PersistUserState);
    auto saved =
        workspace::Load(path, {.paneRegistry = frozen,
                               .workspaceRect = layout.workspace,
                               .viewportSizeContract = layout.viewportSizeContract,
                               .splitterThickness = layout.workspaceMetrics.splitterThickness,
                               .paneTabHeight = kTestPaneTabHeight,
                               .uiScale = duct::test::MakeLayoutScale()});
    ASSERT_TRUE(saved.IsOk());
    EXPECT_EQ(saved.Unwrap().viewport.renderModes, viewport.renderModes);
    std::filesystem::remove(path);
    std::filesystem::remove(path.parent_path());
}

class EditorWorkspaceSchemaFallback : public EditorProductPathTest,
                                      public ::testing::WithParamInterface<int> {};

TEST_P(EditorWorkspaceSchemaFallback, FallsBackBeforeFirstFrameWithoutRewritingTheFile) {
    const auto resolved = ResolveUserProjectWorkspacePath(project.id);
    ASSERT_TRUE(resolved.IsOk());
    const auto path = resolved.Unwrap();
    ASSERT_FALSE(std::filesystem::exists(path));
    std::filesystem::create_directories(path.parent_path());
    const std::string original =
        "{\"schema\":\"duct.editor.workspace.layout\",\"version\":" + std::to_string(GetParam()) +
        "}";
    {
        std::ofstream file(path);
        file << original;
        ASSERT_TRUE(file.good());
    }
    Workbench workbench;
    ASSERT_TRUE(workbench.Initialize(engine, {.settings = &settings}).IsOk());
    auto loaded = workbench.LoadWorkspaceIfNeeded(*window, kTestPaneTabHeight);
    EXPECT_TRUE(loaded.IsOk());
    auto requests = PrepareViews(workbench);
    EXPECT_TRUE(requests.IsOk());
    if (requests.IsOk()) {
        ASSERT_EQ(requests.Unwrap().size(), 1U);
        EXPECT_EQ(requests.Unwrap()[0].outputId, ViewportController::OutputId(0));
        const auto& camera =
            std::get<render_runtime::ViewExternalCamera>(requests.Unwrap()[0].camera).view;
        EXPECT_EQ(camera.cameraPosition, ViewportCameraState{}.position);
    }
    workbench.Shutdown(engine, WorkbenchShutdownPolicy::DiscardTransientState);
    std::ifstream preserved(path);
    const std::string retained{std::istreambuf_iterator<char>(preserved), {}};
    EXPECT_EQ(retained, original);
    preserved.close();
    std::filesystem::remove(path);
    std::filesystem::remove(path.parent_path());
}

TEST(EditorViewportSplitter, PreviewIsTransientAndEachLayoutRemembersItsCommit) {
    ViewportController controller;
    ASSERT_TRUE(controller.SetLayout(scene_viewport::LayoutMode::Four).IsOk());
    controller.AcknowledgePersistenceWrite();
    const auto dispatch = [&](scene_viewport::SplitterPhase phase,
                              scene_viewport::SplitRatios ratios) {
        const std::array intents{scene_viewport::Intent{scene_viewport::ResizeSplitterIntent{
            .phase = phase,
            .gesture = {.layoutMode = scene_viewport::LayoutMode::Four,
                        .axes = scene_viewport::SplitterAxes::Both,
                        .ratios = ratios}}}};
        return DispatchSceneViewportIntents(controller, intents,
                                            {.capabilities = {.layoutControl = true}});
    };
    ASSERT_TRUE(dispatch(scene_viewport::SplitterPhase::Begin, {}).IsOk());
    for (const float ratio : {0.3F, 0.4F, 0.6F}) {
        ASSERT_TRUE(dispatch(scene_viewport::SplitterPhase::Preview, {ratio, 0.7F}).IsOk());
        EXPECT_FLOAT_EQ(controller.SplitRatios().x, ratio);
        EXPECT_FLOAT_EQ(controller.State().fourRatios.x, 0.5F);
        EXPECT_FALSE(controller.PersistenceDirty());
    }
    ASSERT_TRUE(dispatch(scene_viewport::SplitterPhase::Commit, {0.6F, 0.7F}).IsOk());
    EXPECT_TRUE(controller.PersistenceDirty());
    EXPECT_FALSE(controller.SplitterGesture());
    controller.AcknowledgePersistenceWrite();
    ASSERT_TRUE(controller.SetLayout(scene_viewport::LayoutMode::TwoColumns).IsOk());
    EXPECT_FLOAT_EQ(controller.SplitRatios().x, 0.5F);
    ASSERT_TRUE(controller.SetLayout(scene_viewport::LayoutMode::Four).IsOk());
    EXPECT_FLOAT_EQ(controller.SplitRatios().x, 0.6F);
    EXPECT_FLOAT_EQ(controller.SplitRatios().y, 0.7F);
    EXPECT_FALSE(controller.PersistenceDirty());
}

TEST(EditorViewportSplitter, NativeAssetDragCannotDeliverInsideTheSplitterHitStrip) {
    dgui::test::ImGuiContextGuard native{1200, 800};
    tests::ui_draw::Context fixture;
    ASSERT_TRUE(fixture.Initialize().IsOk());
    dgui::Runtime runtime;
    const AssetDragPayload payload{core::GenerateProjectIdV4(), 1, core::GenerateAssetIdV4()};
    const std::array cells{scene_viewport::CellModel{"left", "Perspective"},
                           scene_viewport::CellModel{"right", "Top"},
                           scene_viewport::CellModel{"unused.front", "Front"},
                           scene_viewport::CellModel{"unused.right", "Right"}};
    constexpr std::array<std::string_view, 3> kStats{"60 FPS", "12 tris", "1 draw"};
    std::optional<scene_viewport::PaneResult> result;
    const auto draw = [&] {
        dgui::test::ImGuiWindowScope window{"splitter asset drag", 1200, 800};
        auto created = dgui::test::BeginFrame(runtime, fixture.ui);
        ASSERT_TRUE(created.IsOk());
        auto frame = std::move(created).Unwrap();
        auto canvasResult = dgui::Canvas::Create(frame);
        ASSERT_TRUE(canvasResult.IsOk());
        auto canvas = std::move(canvasResult).Unwrap();
        ASSERT_TRUE(
            canvas.HitTarget({.id = {"asset source"}, .rect = {{20, 200}, {90, 300}}}).IsOk());
        ASSERT_TRUE(canvas
                        .PublishDragDropSource(kAssetDragPayloadType,
                                               std::as_bytes(std::span{&payload, 1}), "Box")
                        .IsOk());
        const auto input = dgui::QueryInputState(frame.Context());
        ASSERT_TRUE(input.IsOk());
        const auto font = frame.Context().ResolveFont(ui_theme::FontRole::Body);
        ASSERT_TRUE(font.IsOk());
        const auto texture =
            ui_runtime::UiTextureHandle::Unpack(tests::ui_draw::kDefaultTextureHandleBase);
        auto drawn = scene_viewport::DrawPane(
            canvas, {.contentRect = {{100, 100}, {1100, 700}},
                     .mode = scene_viewport::PaneMode::Product,
                     .model = {.cells = cells,
                               .activeCellId = "left",
                               .stats = kStats,
                               .toolLabel = "select",
                               .coordinateSummary = "CAMERA",
                               .layoutMode = scene_viewport::LayoutMode::TwoColumns},
                     .fonts = {.body = font.Unwrap()},
                     .textures = {{{scene_viewport::TextureState::Valid, texture},
                                   {scene_viewport::TextureState::Valid, texture}}},
                     .uiScale = test::MakeLayoutScale(),
                     .input = input.Unwrap(),
                     .context = &frame.Context()});
        ASSERT_TRUE(drawn.IsOk()) << drawn.GetError().Message();
        result = std::move(drawn).Unwrap();
        ASSERT_TRUE(frame.End().IsOk());
    };
    draw();
    dgui::test::QueueMousePosition(50, 250);
    draw();
    dgui::test::QueuePrimaryMouseButton(true);
    draw();
    dgui::test::QueueMousePosition(70, 250);
    draw();
    ASSERT_NE(ImGui::GetDragDropPayload(), nullptr);
    // The 4 px hit strip overlaps a cell by 1 px; test that part, not the empty gap.
    dgui::test::QueueMousePosition(598.5F, 450);
    draw();
    ASSERT_TRUE(result);
    EXPECT_TRUE(result->chromePointerClaimed);
    dgui::test::QueuePrimaryMouseButton(false);
    draw();
    ASSERT_TRUE(result);
    EXPECT_TRUE(result->intents.empty());
}

TEST(EditorViewportSplitter, ReturningToThePressPositionPreservesTheSavedRatioExactly) {
    dgui::test::ImGuiContextGuard native{1200, 800};
    tests::ui_draw::Context fixture;
    ASSERT_TRUE(fixture.Initialize().IsOk());
    dgui::Runtime runtime;
    ViewportController controller;
    auto state = controller.State();
    state.layoutMode = scene_viewport::LayoutMode::TwoColumns;
    state.twoColumnsX = 0.37F;
    ASSERT_TRUE(controller.RestoreState(state).IsOk());
    const std::array cells{scene_viewport::CellModel{"left", "Perspective"},
                           scene_viewport::CellModel{"right", "Top"},
                           scene_viewport::CellModel{"unused.front", "Front"},
                           scene_viewport::CellModel{"unused.right", "Right"}};
    constexpr std::array<std::string_view, 3> kStats{"60 FPS", "12 tris", "1 draw"};
    std::optional<scene_viewport::PaneResult> result;
    const auto draw = [&] {
        dgui::test::ImGuiWindowScope window{"splitter ratio", 1200, 800};
        auto frame = dgui::test::BeginFrame(runtime, fixture.ui).Unwrap();
        auto canvas = dgui::Canvas::Create(frame).Unwrap();
        auto drawn = scene_viewport::DrawPane(
            canvas,
            {.contentRect = {{100, 100}, {873, 700}},
             .splitRatios = controller.SplitRatios(),
             .splitterGesture = controller.SplitterGesture(),
             .model = {.cells = cells,
                       .activeCellId = "left",
                       .stats = kStats,
                       .toolLabel = "select",
                       .coordinateSummary = "CAMERA",
                       .layoutMode = state.layoutMode},
             .fonts = {.body = frame.Context().ResolveFont(ui_theme::FontRole::Body).Unwrap()},
             .uiScale = test::MakeLayoutScale(),
             .input = dgui::QueryInputState(frame.Context()).Unwrap(),
             .context = &frame.Context()});
        ASSERT_TRUE(drawn.IsOk()) << drawn.GetError().Message();
        result = std::move(drawn).Unwrap();
        ASSERT_TRUE(frame.End().IsOk());
        ASSERT_TRUE(DispatchSceneViewportIntents(controller, result->intents,
                                                 {.capabilities = {.layoutControl = true}})
                        .IsOk());
    };
    draw();
    ASSERT_TRUE(result);
    const auto hit = result->geometry.splitterRects[0];
    const float pressX = (hit.min.x + hit.max.x) * 0.5F;
    dgui::test::QueueMousePosition(pressX, 450);
    draw();
    dgui::test::QueuePrimaryMouseButton(true);
    draw();
    ASSERT_TRUE(controller.SplitterGesture());
    draw();
    EXPECT_EQ(controller.SplitRatios().x, state.twoColumnsX);
    EXPECT_FALSE(controller.PersistenceDirty());
    dgui::test::QueueMousePosition(pressX + 80, 450);
    draw();
    EXPECT_GT(controller.SplitRatios().x, state.twoColumnsX);
    EXPECT_FALSE(controller.PersistenceDirty());
    dgui::test::QueueMousePosition(pressX, 450);
    draw();
    EXPECT_EQ(controller.SplitRatios().x, state.twoColumnsX);
    dgui::test::QueuePrimaryMouseButton(false);
    draw();
    ASSERT_FALSE(controller.SplitterGesture());
    EXPECT_EQ(controller.State().twoColumnsX, state.twoColumnsX);
    EXPECT_FALSE(controller.PersistenceDirty());
}

TEST(EditorViewportSplitter, CancellationAndInvalidIntentPreserveTheCommittedState) {
    ViewportController controller;
    ASSERT_TRUE(controller.SetLayout(scene_viewport::LayoutMode::Three).IsOk());
    controller.AcknowledgePersistenceWrite();
    scene_viewport::ResizeSplitterIntent intent{
        .phase = scene_viewport::SplitterPhase::Begin,
        .gesture = {.layoutMode = scene_viewport::LayoutMode::Three,
                    .axes = scene_viewport::SplitterAxes::X,
                    .ratios = {0.3F, 0.5F}}};
    const auto dispatch = [&]() {
        const std::array intents{scene_viewport::Intent{intent}};
        return DispatchSceneViewportIntents(controller, intents,
                                            {.capabilities = {.layoutControl = true}});
    };
    ASSERT_TRUE(dispatch().IsOk());
    intent.phase = scene_viewport::SplitterPhase::Preview;
    intent.gesture.ratios.x = 1;
    EXPECT_TRUE(dispatch().IsErr());
    EXPECT_FLOAT_EQ(controller.SplitRatios().x, 0.3F);
    EXPECT_FALSE(controller.PersistenceDirty());
    controller.CancelSplitter();
    EXPECT_FLOAT_EQ(controller.SplitRatios().x, 0.5F);
    ASSERT_TRUE(controller.SetLayout(scene_viewport::LayoutMode::Four).IsOk());
    EXPECT_FALSE(controller.SplitterGesture());
}

class SceneClipboardFocusTest : public EditorWorkbenchProductPathTest,
                                public ::testing::WithParamInterface<std::string> {};

TEST_P(SceneClipboardFocusTest, NativeClipboardActionsRespectPaneOwnership) {
    RunFrame(true);
    const auto viewport = ContentRect("editor.viewport");
    Click({viewport.min.x + 20, viewport.min.y + 35});
    SettleInput();
    const auto source = sceneWorld.CreateEntity().Unwrap();
    ASSERT_TRUE(sceneWorld.SetName(source, "Clipboard Source").IsOk());
    ASSERT_TRUE(sceneWorld.SetTransform(source, {.position = {10, 0, -1}}).IsOk());
    const auto sourceId = *sceneWorld.GetSceneId(source);
    selectionToInstall = {sourceId};
    RunFrame(true);
    HistoryShortcut(platform::KeyCode::C);
    EXPECT_EQ(sceneWorld.EntityCount(), 1U);
    EXPECT_FALSE(canUndo);

    const auto focus = ContentRect(GetParam());
    ASSERT_GT(focus.Width(), 0);
    Click({focus.max.x - 10, focus.max.y - 10});
    SettleInput();
    selectionToInstall = {sourceId};
    RunFrame(true);
    HistoryShortcut(platform::KeyCode::D);
    const bool sceneFocus = GetParam() != "scene.asset_browser";
    EXPECT_EQ(sceneWorld.EntityCount(), sceneFocus ? 2U : 1U);
    HistoryShortcut(platform::KeyCode::X);
    EXPECT_EQ(sceneWorld.EntityCount(), 1U);
    HistoryShortcut(platform::KeyCode::V);
    EXPECT_EQ(sceneWorld.EntityCount(), sceneFocus ? 2U : 1U);
    if (sceneFocus) {
        const auto selected = workbench.SnapshotSelectedSceneEntities().Unwrap();
        ASSERT_EQ(selected.size(), 1U);
        EXPECT_EQ(sceneWorld.GetName(*sceneWorld.FindBySceneId(selected[0])),
                  "Clipboard Source.001");
        if (GetParam() == "editor.viewport") {
            EXPECT_EQ(
                world.TryGetComponent<scene::Transform>(*sceneWorld.FindBySceneId(selected[0]))
                    ->position,
                (math::float3{10, 0, -1}));
        }
    }
}

INSTANTIATE_TEST_SUITE_P(UnsupportedVersions, EditorWorkspaceSchemaFallback,
                         ::testing::Values(4, 5, 6));

INSTANTIATE_TEST_SUITE_P(Panes, SceneClipboardFocusTest,
                         ::testing::Values("scene.hierarchy", "editor.viewport",
                                           "scene.asset_browser"));

} // namespace duct::editor::product_test
