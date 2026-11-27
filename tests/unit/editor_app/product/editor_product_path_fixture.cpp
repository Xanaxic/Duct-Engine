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

[[nodiscard]] auto TestScenePreview() noexcept -> render_runtime::Instance* {
    return reinterpret_cast<render_runtime::Instance*>(static_cast<std::uintptr_t>(1U));
}

auto ProductInputWindow::QueryPlatformViewport(dgui::PlatformViewportId viewport) const
    -> Result<dgui::PlatformViewportInfo> {
    return Result<dgui::PlatformViewportInfo>::Ok({.id = viewport,
                                                   .windowId = window,
                                                   .logicalWidth = 1280,
                                                   .logicalHeight = 720,
                                                   .dpiScale = 1,
                                                   .active = true,
                                                   .focused = true});
}

auto ProductInputWindow::SetRelativePointerMode(platform::WindowId target,
                                                platform::WindowRelativePointerMode mode)
    -> Result<void> {
    pointerModeRequests.emplace_back(target, mode);
    if (failPointerMode == mode) {
        if (!failPointerModePersistently)
            failPointerMode.reset();
        return Result<void>::Err(ErrorCode::PlatformFailure, "injected pointer mode failure",
                                 ErrorSubsystem::Platform);
    }
    pointerModeWindow = target;
    pointerMode = mode;
    ++pointerModeChanges;
    return Result<void>::Ok();
}

void EditorProductPathTest::SetUp() {
    auto fixtureInitialized = fixture.Initialize();
    ASSERT_TRUE(fixtureInitialized.IsOk()) << fixtureInitialized.GetError().Message();
    auto createdPlatform = platform::Platform::Create({.appName = "Duct Editor product path"});
    if (createdPlatform.IsErr()) {
        GTEST_SKIP() << "No display service for product path: "
                     << createdPlatform.GetError().Message();
    }
    platform.emplace(std::move(createdPlatform).Unwrap());
    auto createdWindow =
        platform->CreateWindow({.title = "Duct Editor product path",
                                .width = 1280,
                                .height = 720,
                                .surfaceIntent = platform::WindowSurfaceIntent::NativeHandleOnly,
                                .initialVisibility = platform::WindowInitialVisibility::Deferred});
    ASSERT_TRUE(createdWindow.IsOk()) << createdWindow.GetError().Message();
    window.emplace(std::move(createdWindow).Unwrap());
    engine = {.platform = &*platform,
              .window = &*window,
              .primaryWindowId = window->Id(),
              .world = &world,
              .sceneWorld = &sceneWorld};
    ASSERT_TRUE(editorBox.Initialize().IsOk());
    editorBox.Bind(engine);
    auto temporary = tests::TempDir::Create("editor_input_product");
    ASSERT_TRUE(temporary.IsOk());
    directory.emplace(std::move(temporary).Unwrap());
    project = {.id = core::GenerateProjectIdV4(),
               .name = "Input",
               .projectPath = directory->Subpath("Input.ductproj"),
               .projectRoot = directory->Path(),
               .contentRoot = directory->Subpath("Content"),
               .defaultScene = "Main.ductscene",
               .engineConfigPath = directory->Subpath("engine.toml")};
    ASSERT_TRUE(std::filesystem::create_directories(project.contentRoot / "Meshes"));
    ASSERT_TRUE(jobs.Initialize({.singleThread = true}).IsOk());
    ASSERT_TRUE(editorBox.vfs.Mount({"/project", project.contentRoot}).IsOk());
    engine.project = &project;
    engine.jobSystem = &jobs;
    engine.rhiDevice = &rhiDevice;
}

auto EditorProductPathTest::PrepareViews(Workbench& workbench, bool wireframeSupported)
    -> Result<std::vector<render_runtime::ViewRequest>> {
    dgui::test::ImGuiWindowScope native{"prepare viewport requests", 1280, 720};
    DUCT_TRY_ASSIGN(auto frame, dgui::test::BeginFrame(dguiRuntime, fixture.ui));
    DUCT_TRY(workbench.BeginFrame(
        engine,
        {.dguiFrame = &frame, .theme = &fixture.theme, .scenePreview = TestScenePreview()}));
    auto views = workbench.PrepareScenePreviewViews(engine, 640, 480, wireframeSupported);
    DUCT_TRY(workbench.AbortFrame(engine));
    DUCT_TRY_ASSIGN(auto completed, frame.End());
    (void)completed;
    return views;
}

void EditorWorkbenchProductPathTest::SetUp() {
    EditorProductPathTest::SetUp();
    if (IsSkipped() || HasFatalFailure()) {
        return;
    }
    auto initialized = workbench.Initialize(engine, {.settings = &settings});
    ASSERT_TRUE(initialized.IsOk()) << initialized.GetError().Message();
    workbenchInitialized = true;
    managedWindow.window = window->Id();
    ASSERT_TRUE(nativeInput.Initialize(ImGui::GetCurrentContext()).IsOk());
    workbench.SetInputCaptureState({.imguiInitialized = true});
    auto loaded = workbench.LoadWorkspaceIfNeeded(*window, kTestPaneTabHeight);
    ASSERT_TRUE(loaded.IsOk()) << loaded.GetError().Message();
}

void EditorWorkbenchProductPathTest::TearDown() {
    if (workbenchInitialized) {
        workbench.Shutdown(engine, WorkbenchShutdownPolicy::DiscardTransientState);
    }
    nativeInput.Shutdown();
    EditorProductPathTest::TearDown();
}

void EditorWorkbenchProductPathTest::RunFrame(bool commit, std::string_view observeTarget,
                                              bool requireTarget) {
    const auto batch = nativeInput.TakeInputBatch();
    for (std::size_t i = 0; i < batch.size(); ++i) {
        auto source = batch[i];
        source.popupOpen = !GImGui->OpenPopupStack.empty();
        source.primaryWindowFocused = primaryWindowFocused;
        const auto delivery = workbench.PrepareInputEvent(engine, source);
        ASSERT_TRUE(delivery.IsOk()) << delivery.GetError().Message();
        if (delivery.Unwrap() == imgui_backend::InputDelivery::Deferred) {
            nativeInput.DeferInputBatch(std::span{batch}.subspan(i));
            break;
        }
        ASSERT_TRUE(nativeInput.SubmitEvent(source, delivery.Unwrap()).IsOk());
    }
    dgui::test::BeginNativeFrame();
    nativeInput.CollectProcessedEvents();
    auto dguiFrame = dgui::test::BeginFrame(dguiRuntime, fixture.ui);
    ASSERT_TRUE(dguiFrame.IsOk()) << dguiFrame.GetError().Message();
    observedTarget.reset();
    if (!observeTarget.empty()) {
        ASSERT_TRUE(dguiFrame.Unwrap().ObserveSemanticTarget(observeTarget).IsOk());
    }
    auto begun = workbench.BeginFrame(engine, {.dguiFrame = &dguiFrame.Unwrap(),
                                               .theme = &fixture.theme,
                                               .scenePreview = TestScenePreview()});
    ASSERT_TRUE(begun.IsOk()) << begun.GetError().Message();
    const auto frameServices = workbench.Services();
    ASSERT_TRUE(frameServices.IsOk());
    canUndo = frameServices.Unwrap().editContext->commandStack.CanUndo();
    documentDirty = frameServices.Unwrap().documents->GetActiveDocument()->IsDirty();
    activeToolName = frameServices.Unwrap().activeToolName;
    if (!selectionToInstall.empty()) {
        std::vector<ecs::EntityHandle> handles;
        for (const auto id : selectionToInstall) {
            const auto entity = engine.sceneWorld->FindBySceneId(id);
            ASSERT_TRUE(entity.has_value());
            handles.push_back(*entity);
        }
        auto services = workbench.Services();
        ASSERT_TRUE(services.IsOk());
        services.Unwrap().editContext->selection.primary = handles.back();
        services.Unwrap().editContext->selection.selected = std::move(handles);
        selectionToInstall.clear();
    }
    WorkbenchDrawContext draw{.scenePreview = TestScenePreview(), .managedWindows = &managedWindow};
    if (viewportTextureAvailable)
        draw.viewportTextures.fill(
            ui_runtime::UiTextureHandle::Unpack(tests::ui_draw::kDefaultTextureHandleBase));
    auto drawn = workbench.Draw(engine, draw);
    ASSERT_TRUE(drawn.IsOk()) << drawn.GetError().Message();
    auto requests = workbench.PrepareScenePreviewViews(engine, 640, 480, false);
    ASSERT_TRUE(requests.IsOk()) << requests.GetError().Message();
    preparedViews = std::move(requests).Unwrap();
    auto grids = workbench.BuildAnalyticGridOverlayConfigs();
    ASSERT_TRUE(grids.IsOk()) << grids.GetError().Message();
    preparedGrids = std::move(grids).Unwrap();
    auto volumeBounds = workbench.BuildWorldLineOverlayConfigs();
    ASSERT_TRUE(volumeBounds.IsOk()) << volumeBounds.GetError().Message();
    preparedVolumeBounds = std::move(volumeBounds).Unwrap();
    if (!observeTarget.empty()) {
        const auto target = dguiFrame.Unwrap().ObservedSemanticTarget();
        if (requireTarget)
            EXPECT_TRUE(target.IsOk()) << observeTarget << ": " << target.GetError().Message();
        if (target.IsOk())
            observedTarget = target.Unwrap().logicalRect;
    }
    ASSERT_TRUE(dguiFrame.Unwrap().End().IsOk());
    dgui::test::EndNativeFrame();
    nativeInput.CaptureKeyboardClaims();
    for (const auto& source : nativeInput.ProcessedEvents())
        processedInput.push_back(source);
    const auto completed = commit ? workbench.EndFrame(engine, nativeInput.ProcessedEvents(),
                                                       dguiRuntime.InputObservations())
                                  : workbench.AbortFrame(engine);
    ASSERT_TRUE(completed.IsOk()) << completed.GetError().Message();
}

void EditorWorkbenchProductPathTest::Queue(platform::Event event) {
    event.windowId = window->Id();
    auto routed = workbench.HandleEvent(engine, event);
    ASSERT_TRUE(routed.IsOk());
    if (routed.Unwrap().deliverToUi)
        nativeInput.QueueEvent(event);
}

auto EditorWorkbenchProductPathTest::ContentRect(std::string_view scope) -> dgui::Rect {
    dgui::Rect result;
    for (const auto& observation : dguiRuntime.InputObservations()) {
        if (observation.scope == scope && observation.rect.Height() > result.Height())
            result = observation.rect;
    }
    return result;
}

void EditorWorkbenchProductPathTest::Click(dgui::Vec2 point) {
    platform::Event event;
    event.type = platform::EventType::MouseButtonDown;
    event.data.mouseButton.button = static_cast<std::uint8_t>(platform::MouseButton::Left);
    event.data.mouseButton.position = {.local = {point.x, point.y},
                                       .desktop = {point.x, point.y},
                                       .hasLocal = true,
                                       .hasDesktop = true};
    Queue(event);
    event.type = platform::EventType::MouseButtonUp;
    Queue(event);
}

void EditorWorkbenchProductPathTest::Navigate(bool pressed) {
    const auto viewport = ContentRect("editor.viewport");
    ASSERT_GT(viewport.Width(), 0);
    platform::Event event;
    event.type =
        pressed ? platform::EventType::MouseButtonDown : platform::EventType::MouseButtonUp;
    event.data.mouseButton.button = static_cast<std::uint8_t>(platform::MouseButton::Right);
    const auto point = dgui::Vec2{viewport.min.x + 20, viewport.min.y + 35};
    event.data.mouseButton.position = {.local = {point.x, point.y},
                                       .desktop = {point.x, point.y},
                                       .hasLocal = true,
                                       .hasDesktop = true};
    Queue(event);
}

void EditorWorkbenchProductPathTest::Key(platform::KeyCode key, bool pressed) {
    platform::Event event;
    event.type = pressed ? platform::EventType::KeyDown : platform::EventType::KeyUp;
    event.data.key.key = static_cast<int>(key);
    Queue(event);
}

auto EditorWorkbenchProductPathTest::CameraPosition() -> math::float3 {
    return std::get<render_runtime::ViewExternalCamera>(preparedViews.at(0).camera)
        .view.cameraPosition;
}

void EditorWorkbenchProductPathTest::SettleInput() {
    for (int i = 0; i < 12; ++i)
        RunFrame(true);
}

auto EditorWorkbenchProductPathTest::BeginHierarchyRename() -> ecs::EntityHandle {
    RunFrame(true);
    const auto panel = ContentRect("scene.hierarchy");
    EXPECT_GT(panel.Width(), 0);
    Click({panel.min.x + 20, panel.min.y + 130});
    SettleInput();
    const auto entity = sceneWorld.CreateEntity().Unwrap();
    EXPECT_TRUE(sceneWorld.SetName(entity, "Original").IsOk());
    selectionToInstall = {*sceneWorld.GetSceneId(entity)};
    RunFrame(true);
    RunFrame(true);
    Key(platform::KeyCode::F2, true);
    Key(platform::KeyCode::F2, false);
    return entity;
}

void EditorWorkbenchProductPathTest::Text(std::string_view text) {
    platform::Event event;
    event.type = platform::EventType::TextInput;
    ASSERT_LE(text.size(), platform::TextInputData::kMaxUtf8Bytes);
    std::ranges::copy(text, event.data.textInput.utf8);
    event.data.textInput.length = static_cast<std::uint8_t>(text.size());
    Queue(event);
}

void EditorWorkbenchProductPathTest::HistoryShortcut(platform::KeyCode key) {
    platform::Event event;
    event.type = platform::EventType::KeyDown;
    event.data.key.key = static_cast<int>(key);
    event.data.key.modifiers = platform::KeyModifierFlags{} | platform::KeyModifier::Ctrl;
    Queue(event);
    event.type = platform::EventType::KeyUp;
    Queue(event);
    SettleInput();
}

} // namespace duct::editor::product_test
