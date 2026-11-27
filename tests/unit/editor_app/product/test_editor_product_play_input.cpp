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

enum class GameInputReleaseTrigger { Shortcut, FocusLoss, Stop };

class EditorPlayInputHarness : public EditorWorkbenchProductPathTest {
  protected:
    class Control final : public app::IApplicationControl {
      public:
        auto GetFrameTiming() const noexcept -> std::optional<duct::app::FrameTiming> override {
            return cpuTiming;
        }
        auto GetCpuScopeTiming() const noexcept
            -> std::optional<duct::app::CpuScopeFrameTiming> override {
            return scopeTiming;
        }
        void SetCpuScopeRecordingEnabled(bool enabled) noexcept override {
            scopeRecording = enabled;
        }
        auto GetGpuFrameTiming() const noexcept -> const duct::app::GpuFrameTiming& override {
            return gpuTiming;
        }
        Control(app::ApplicationWorlds& worlds, platform::Input& input, ProductInputWindow& windows)
            : worlds(worlds), input(input), windows(windows) {}
        void RequestQuit() override { ++quitRequests; }
        auto RequestPlaySession(app::PlaySessionAction action) -> Result<void> override {
            if (action == app::PlaySessionAction::Stop) {
                releasedBeforeStop =
                    releaseCount > 0 && !input.IsKeyDown(platform::KeyCode::W) &&
                    windows.pointerMode == platform::WindowRelativePointerMode::Absolute;
            }
            return worlds.RequestPlaySession(action);
        }
        auto TakePlaySessionError() -> std::optional<Error> override {
            return worlds.TakePlaySessionError();
        }
        void ReleaseGameInput() noexcept override {
            restoredBeforeRelease =
                windows.pointerMode == platform::WindowRelativePointerMode::Absolute;
            ++releaseCount;
            input.ReleaseAllForFocusLoss();
        }
        app::ApplicationWorlds& worlds;
        platform::Input& input;
        ProductInputWindow& windows;
        int releaseCount = 0;
        bool restoredBeforeRelease = false;
        bool releasedBeforeStop = false;
        int quitRequests = 0;
        std::optional<app::FrameTiming> cpuTiming;
        std::optional<app::CpuScopeFrameTiming> scopeTiming;
        bool scopeRecording = false;
        app::GpuFrameTiming gpuTiming;
    };

    class AttachmentPath final : public tests::StubRenderPath {
      public:
        scene_renderer::RenderSceneSource* source = nullptr;
        Workbench* workbench = nullptr;
        WorkbenchInputResult lastInput{};
        auto OnCloseRequested(app::EngineContext& context, app::CloseRequestOrigin origin)
            -> Result<app::CloseDecision> override {
            return workbench->OnCloseRequested(context, origin);
        }
        auto HandleEvent(app::EngineContext& context, const platform::Event& event)
            -> Result<app::EventDisposition> override {
            auto handled = workbench->HandleEvent(context, event);
            if (handled.IsErr())
                return Result<app::EventDisposition>::Err(std::move(handled).TakeError());
            lastInput = handled.Unwrap();
            return Result<app::EventDisposition>::Ok(lastInput.disposition);
        }
        auto AttachWorld(const scene_renderer::RenderSceneWorldDesc& desc)
            -> Result<render::WorldId> override {
            return source->AttachWorld(desc);
        }
        auto DetachWorld(render::WorldId id) -> Result<void> override {
            return source->DetachWorld(id);
        }
    };

    void SetUp() override {
        EditorProductPathTest::SetUp();
        if (IsSkipped() || HasFatalFailure())
            return;
        ASSERT_TRUE(worlds.mainWorld.Initialize().IsOk());
        engine.applicationControl = nullptr;
        engine.input = &gameInput;
        engine.world = &worlds.mainWorld.world;
        engine.sceneWorld = &worlds.mainWorld.sceneWorld;
        engine.computeWorldTransforms = &worlds.mainWorld.computeWorldTransforms;
        engine.cameraSystem = &worlds.mainWorld.cameraSystem;
        const auto initialized = workbench.Initialize(engine, {.settings = &settings});
        ASSERT_TRUE(initialized.IsOk()) << initialized.GetError().Message();
        workbenchInitialized = true;
        engine.applicationControl = &control;
        managedWindow.window = window->Id();
        ASSERT_TRUE(nativeInput.Initialize(ImGui::GetCurrentContext()).IsOk());
        workbench.SetInputCaptureState({.imguiInitialized = true});
        ASSERT_TRUE(workbench.LoadWorkspaceIfNeeded(*window, kTestPaneTabHeight).IsOk());
        auto created = scene_renderer::RenderSceneSource::Create(
            {.mainWorld = {.world = engine.world,
                           .sceneWorld = engine.sceneWorld,
                           .computeWorldTransforms = engine.computeWorldTransforms,
                           .cameraSystem = engine.cameraSystem},
             .jobSystem = &jobs,
             .vfs = &editorBox.vfs,
             .assetRegistry = engine.assetRegistry,
             .resourceRegistry = engine.resourceRegistry});
        ASSERT_TRUE(created.IsOk()) << created.GetError().Message();
        source = std::move(created).Unwrap();
        attachment.source = source.get();
        attachment.workbench = &workbench;
        ASSERT_TRUE(workbench.SynchronizePlaySession(engine).IsOk());
        viewportTextureAvailable = true;
        RunFrame(true);
    }

    void Enter(PlayMode mode) {
        ASSERT_TRUE(workbench.RequestPlayMode(engine, mode).IsOk());
        ApplySessionBoundary();
        ASSERT_TRUE(engine.playWorld);
    }

    void ApplySessionBoundary() {
        ASSERT_TRUE(worlds.ApplyPlaySessionRequest(&attachment).IsOk());
        engine.playWorld = worlds.PlayWorld();
        ASSERT_TRUE(workbench.SynchronizePlaySession(engine).IsOk());
    }

    void ClickTarget(std::string_view id) {
        SCOPED_TRACE(id);
        RunFrame(true, id);
        ASSERT_TRUE(observedTarget) << id;
        Click({(observedTarget->min.x + observedTarget->max.x) * 0.5F,
               (observedTarget->min.y + observedTarget->max.y) * 0.5F});
        SettleInput();
    }

    void TwoViews() {
        ClickTarget("editor.scene_viewport.layout");
        ClickTarget("editor.scene_viewport.layout.popup.option.TwoColumns");
        ASSERT_EQ(preparedViews.size(), 2U);
    }

    void AddGameCamera() {
        auto created = worlds.mainWorld.sceneWorld.CreateEntity();
        ASSERT_TRUE(created.IsOk());
        ASSERT_TRUE(
            worlds.mainWorld.sceneWorld.SetTransform(created.Unwrap(), {.position = {0, 0, 5}})
                .IsOk());
        ASSERT_TRUE(
            worlds.mainWorld.world.AddComponent<camera::CameraComponent>(created.Unwrap()).IsOk());
        worlds.mainWorld.computeWorldTransforms.OnUpdate();
    }

    void Capture() {
        const auto rect = ContentRect("editor.viewport");
        ASSERT_GT(rect.Width(), 0.0F);
        platform::Event click;
        click.type = platform::EventType::MouseButtonDown;
        click.data.mouseButton.button = static_cast<std::uint8_t>(platform::MouseButton::Left);
        click.data.mouseButton.position = {.local = {rect.min.x + 20, rect.min.y + 60},
                                           .desktop = {rect.min.x + 20, rect.min.y + 60},
                                           .hasLocal = true,
                                           .hasDesktop = true};
        ApplyCapturedEvent(click,
                           camera::FindActiveCamera(engine.playWorld->sceneWorld.get().GetWorld())
                               ? app::EventDisposition::InputOnly
                               : app::EventDisposition::Consumed);
    }

    void ReleaseCapture() {
        platform::Event event;
        event.type = platform::EventType::KeyDown;
        event.windowId = window->Id();
        event.data.key.key = static_cast<int>(platform::KeyCode::F1);
        event.data.key.modifiers = platform::KeyModifierFlags{} | platform::KeyModifier::Shift;
        const auto routed = workbench.HandleEvent(engine, event);
        ASSERT_TRUE(routed.IsOk());
        EXPECT_FALSE(routed.Unwrap().deliverToUi);
        EXPECT_EQ(routed.Unwrap().disposition, app::EventDisposition::Consumed);
        EXPECT_EQ(managedWindow.pointerMode, platform::WindowRelativePointerMode::Absolute);
    }

    void ApplyCapturedEvent(platform::Event event,
                            app::EventDisposition expected = app::EventDisposition::InputOnly) {
        event.windowId = window->Id();
        const auto routed = workbench.HandleEvent(engine, event);
        ASSERT_TRUE(routed.IsOk()) << routed.GetError().Message();
        EXPECT_FALSE(routed.Unwrap().deliverToUi);
        ASSERT_EQ(routed.Unwrap().disposition, expected);
        if (expected == app::EventDisposition::InputOnly)
            gameInput.ApplyEvent(event);
    }

    app::ApplicationWorlds worlds;
    platform::Input gameInput;
    Control control{worlds, gameInput, managedWindow};
    AttachmentPath attachment;
    std::unique_ptr<scene_renderer::RenderSceneSource> source;
};

class EditorPlayInputTest : public EditorPlayInputHarness,
                            public ::testing::WithParamInterface<GameInputReleaseTrigger> {};

class EditorPlaySourceTest : public EditorPlayInputHarness,
                             public ::testing::WithParamInterface<bool> {};

TEST_F(EditorPlayInputHarness, BakeRequiresStopPlayForASavedSceneWithProbes) {
    const auto entity = worlds.mainWorld.sceneWorld.CreateEntity();
    ASSERT_TRUE(entity.IsOk());
    ASSERT_TRUE(
        worlds.mainWorld.world.AddComponent<scene::ReflectionProbe>(entity.Unwrap()).IsOk());
    auto* document =
        dynamic_cast<SceneDocument*>(workbench.Domain().Documents().GetActiveDocument());
    ASSERT_NE(document, nullptr);
    ASSERT_TRUE(document->SaveAs(directory->Subpath("Content/Lighting.ductscene")).IsOk());
    ASSERT_TRUE(document->SourcePath().has_value());
    auto& assets = workbench.Domain().ProjectAssets();
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (assets.IsScanning() && std::chrono::steady_clock::now() < deadline) {
        ASSERT_TRUE(assets.Poll().IsOk()) << assets.Diagnostic();
        std::this_thread::yield();
    }
    ASSERT_FALSE(assets.IsScanning());
    EXPECT_TRUE(workbench.Domain().BakeAvailability().executable);
    Enter(PlayMode::Play);
    ASSERT_FALSE(HasFatalFailure());
    EXPECT_EQ(workbench.Domain().BakeAvailability().reason, "Stop Play first");
    const auto clear = workbench.Domain().Commands().Find("duct.command.scene.lighting.clear");
    ASSERT_TRUE(clear.IsOk());
    const auto clearAvailability = workbench.Domain().Commands().CanExecute(clear.Unwrap(), {});
    ASSERT_TRUE(clearAvailability.IsOk());
    EXPECT_FALSE(clearAvailability.Unwrap().executable);
    EXPECT_EQ(clearAvailability.Unwrap().reason, "Stop Play first");
    ASSERT_TRUE(workbench.RequestPlayMode(engine, PlayMode::Edit).IsOk());
    ApplySessionBoundary();
    EXPECT_TRUE(workbench.Domain().BakeAvailability().executable);
}

TEST_F(EditorPlayInputHarness, PlayOutputHidesEnabledGridAndSelectedMeshBounds) {
    AddGameCamera();
    RunFrame(true);
    auto& domain = workbench.Domain();
    ASSERT_TRUE(domain.BeginFrame(engine).IsOk());
    ASSERT_TRUE(domain.SceneEdit().CreateBox().IsOk());
    ASSERT_TRUE(domain.EndFrame().IsOk());
    domain.Viewport().SetBoundsVisible(0, true);
    domain.Viewport().SetGridVisible(0, true);
    RunFrame(true);
    Enter(PlayMode::Play);
    ASSERT_FALSE(HasFatalFailure());
    RunFrame(true);
    ASSERT_EQ(preparedGrids.size(), 1U);
    EXPECT_FALSE(preparedGrids.front().config.visible);
    const auto withBounds = ImGui::GetDrawData()->TotalVtxCount;
    domain.Viewport().SetBoundsVisible(0, false);
    RunFrame(true);
    EXPECT_EQ(ImGui::GetDrawData()->TotalVtxCount, withBounds);
    EXPECT_TRUE(domain.Viewport().GridVisible(0));
    ASSERT_TRUE(workbench.RequestPlayMode(engine, PlayMode::Edit).IsOk());
    ApplySessionBoundary();
    RunFrame(true);
    ASSERT_EQ(preparedGrids.size(), 1U);
    EXPECT_TRUE(preparedGrids.front().config.visible);
}

TEST_F(EditorPlayInputHarness, LocalLightDisplayRoundTripsNeverChangeRenderContributions) {
    AddGameCamera();
    auto& authorWorld = worlds.mainWorld.world;
    auto& authorScene = worlds.mainWorld.sceneWorld;
    const auto point = authorScene.CreateEntity().Unwrap();
    const auto spot = authorScene.CreateEntity().Unwrap();
    const auto rectangle = authorScene.CreateEntity().Unwrap();
    const auto pointId = *authorScene.GetSceneId(point);
    const auto spotId = *authorScene.GetSceneId(spot);
    const auto rectangleId = *authorScene.GetSceneId(rectangle);
    ASSERT_TRUE(
        authorWorld.AddComponent<scene::PointLight>(point, scene::PointLight{.intensity = 2})
            .IsOk());
    ASSERT_TRUE(
        authorWorld.AddComponent<scene::SpotLight>(spot, scene::SpotLight{.intensity = 3}).IsOk());
    ASSERT_TRUE(authorWorld.AddComponent<scene::RectangleLight>(rectangle).IsOk());
    ASSERT_TRUE(authorScene.SetTransform(point, {.position = {-1, 1, 0}}).IsOk());
    ASSERT_TRUE(authorScene.SetTransform(spot, {.position = {1, 1, 0}}).IsOk());
    selectionToInstall = {pointId};
    RunFrame(true);
    ASSERT_EQ(preparedVolumeBounds.front().segments.size(), 192U);
    const bool wasDirty = documentDirty;
    const auto sourceEditSequence =
        workbench.Domain().EditContext().commandStack.SourceEditSequence();

    render::FrameSerial serial{};
    const auto capture = [&](bool running) {
        ASSERT_EQ(preparedViews.size(), 1U);
        const auto& view = preparedViews.front();
        const auto* attached = std::get_if<render_runtime::ViewAttachedWorld>(&view.world);
        ASSERT_EQ(attached != nullptr, running);
        scene_renderer::RenderSceneCameraInput camera = scene_renderer::EcsCameraRequest{};
        if (const auto* external = std::get_if<render_runtime::ViewExternalCamera>(&view.camera))
            camera = scene_renderer::ExternalCameraRequest{external->view};
        ++serial.value;
        auto captured =
            source->Capture({{.serial = serial,
                              .worldId = attached ? attached->id : source->MainWorldId(),
                              .outputId = view.outputId,
                              .frameKind = view.frameKind,
                              .extent = view.extent,
                              .camera = camera,
                              .hiddenSceneEntityIds = view.hiddenSceneEntityIds}});
        ASSERT_TRUE(captured.IsOk()) << FormatError(captured.GetError());
        const auto frame = source->ReadFrame(serial, view.outputId);
        ASSERT_TRUE(frame.IsOk()) << FormatError(frame.GetError());
        const auto& lights = frame.Unwrap().get().scene.lighting.localLights;
        ASSERT_TRUE(lights);
        ASSERT_EQ(lights->size(), 3U);
        const auto pointLight =
            std::ranges::find(*lights, pointId, &scene_renderer::RenderLocalLight::id);
        const auto spotLight =
            std::ranges::find(*lights, spotId, &scene_renderer::RenderLocalLight::id);
        const auto rectangleLight =
            std::ranges::find(*lights, rectangleId, &scene_renderer::RenderLocalLight::id);
        ASSERT_NE(pointLight, lights->end());
        ASSERT_NE(spotLight, lights->end());
        ASSERT_NE(rectangleLight, lights->end());
        EXPECT_TRUE(pointLight->enabled);
        EXPECT_TRUE(spotLight->enabled);
        EXPECT_FLOAT_EQ(pointLight->intensity, 2);
        EXPECT_FLOAT_EQ(spotLight->intensity, 3);
        EXPECT_EQ(pointLight->position, (math::float3{-1, 1, 0}));
        EXPECT_EQ(spotLight->position, (math::float3{1, 1, 0}));
        EXPECT_TRUE(rectangleLight->enabled);
        EXPECT_FLOAT_EQ(rectangleLight->intensity, 10);
    };
    capture(false);
    auto& viewport = workbench.Domain().Viewport();
    for (const auto mode : {PlayMode::Simulate, PlayMode::Play}) {
        SCOPED_TRACE(static_cast<int>(mode));
        ClickTarget("editor.scene_viewport.show.0");
        ClickTarget("editor.scene_viewport.show.0.popup.item.icons");
        const bool show = mode == PlayMode::Play;
        ASSERT_EQ(viewport.IconsVisible(0), show);
        EXPECT_EQ(preparedVolumeBounds.front().segments.size(), show ? 192U : 0U);
        capture(false);
        Enter(mode);
        ASSERT_FALSE(HasFatalFailure());
        RunFrame(true);
        ASSERT_TRUE(preparedVolumeBounds.front().segments.empty());
        capture(true);
        ASSERT_TRUE(workbench.RequestPlayMode(engine, PlayMode::Edit).IsOk());
        ApplySessionBoundary();
        RunFrame(true);
        EXPECT_EQ(viewport.IconsVisible(0), show);
        EXPECT_EQ(preparedVolumeBounds.front().segments.size(), show ? 192U : 0U);
        EXPECT_EQ(workbench.SnapshotSelectedSceneEntities().Unwrap(),
                  (std::vector<core::SceneEntityId>{pointId}));
        EXPECT_FALSE(canUndo);
        EXPECT_EQ(documentDirty, wasDirty);
        EXPECT_EQ(workbench.Domain().EditContext().commandStack.SourceEditSequence(),
                  sourceEditSequence);
        capture(false);
    }
}

TEST_F(EditorPlayInputHarness, ProfilerPassNameClickReachesStatisticsThroughProductInput) {
    ClickTarget("editor.global_toolbar.workspace.profiler");
    for (std::uint64_t serial = 1; serial <= 3; ++serial) {
        control.cpuTiming = app::FrameTiming{
            .frameSerial = serial, .startNs = serial * 8'600'000, .intervalNs = 8'600'000};
        control.gpuTiming = {.status = app::GpuTimingStatus::Ready,
                             .frameSerial = serial,
                             .frameGpuNs = 150'000,
                             .passes = {{"scene_color/editor.viewport.0", 1'000, 70'000,
                                         duct::profiler::Owner::Scene, "Scene color"}},
                             .gpuStartCpuNs = {}};
        RunFrame(true);
    }
    ClickTarget("profiler.pause");
    bool initiallyUnselected = false;
    for (const auto* nativeWindow : GImGui->Windows)
        initiallyUnselected |=
            !dgui::test::RecordWindowLabelDrawCommands("No selection", 12, nativeWindow->Name)
                 .empty();
    ASSERT_TRUE(initiallyUnselected);
    ClickTarget("profiler.pass.scene_color/editor.viewport.0");
    const auto viewport = ContentRect("editor.viewport");
    ASSERT_GT(viewport.Width(), 0);
    bool foundDetailsFrames = false;
    bool foundNoSelection = false;
    bool foundReadableTitle = false;
    for (const auto* nativeWindow : GImGui->Windows) {
        for (const auto& label :
             dgui::test::RecordWindowLabelDrawCommands("Frames", 11, nativeWindow->Name))
            foundDetailsFrames |= label.bounds[0] >= viewport.max.x;
        foundNoSelection |=
            !dgui::test::RecordWindowLabelDrawCommands("No selection", 12, nativeWindow->Name)
                 .empty();
        foundReadableTitle |=
            !dgui::test::RecordWindowLabelDrawCommands("Scene color", 12, nativeWindow->Name)
                 .empty();
    }
    EXPECT_TRUE(foundDetailsFrames);
    EXPECT_FALSE(foundNoSelection);
    EXPECT_TRUE(foundReadableTitle);
}

TEST_F(EditorPlayInputHarness, CpuScopesReachFlatStatisticsAndDetailsThroughProductInput) {
    auto recorder = duct::profiler::Recorder::Create(platform::ReadMonotonicTimeNs, 1).Unwrap();
    recorder->SetEnabled(true);
    const auto countSceneProjections = [&] {
        duct::profiler::RegisterThread(0);
        (void)recorder->BeginFrame(false);
        RunFrame(true);
        (void)recorder->BeginFrame(true);
        duct::profiler::UnregisterThread();
        const auto scopes = recorder->Latest();
        EXPECT_TRUE(scopes && !scopes->empty() && scopes->front().dropped == 0);
        return scopes && !scopes->empty()
                   ? std::ranges::count_if(scopes->front().scopes,
                                           [](const auto& scope) {
                                               return std::string_view(scope.name) ==
                                                      "Project Scene panes";
                                           })
                   : -1;
    };
    EXPECT_FALSE(control.scopeRecording);
    EXPECT_EQ(countSceneProjections(), 1);
    ClickTarget("editor.global_toolbar.workspace.profiler");
    EXPECT_TRUE(control.scopeRecording);
    EXPECT_EQ(countSceneProjections(), 0);
    EXPECT_EQ(countSceneProjections(), 0);
    std::array records{
        duct::profiler::ScopeRecord{0, 0, 0, "Render prepare", 0, duct::profiler::Owner::Scene}};
    const std::array threads{duct::profiler::ThreadScopes{2, records, 0}};
    for (std::uint64_t serial = 1; serial <= 3; ++serial) {
        control.cpuTiming = app::FrameTiming{
            .frameSerial = serial, .startNs = serial * 20'000'000, .intervalNs = 20'000'000};
        records[0].beginNs = serial * 20'000'000 + 1'000'000;
        records[0].endNs = records[0].beginNs + 2'000'000;
        control.scopeTiming = app::CpuScopeFrameTiming{serial, threads};
        RunFrame(true);
    }
    ClickTarget("profiler.pause");
    ClickTarget("profiler.cpu");
    ClickTarget("profiler.scope.2.Render prepare");
    bool foundSubtitle = false;
    bool foundNoSelection = false;
    for (const auto* nativeWindow : GImGui->Windows) {
        foundSubtitle |=
            !dgui::test::RecordWindowLabelDrawCommands("CPU · Worker 1", 11, nativeWindow->Name)
                 .empty();
        foundNoSelection |=
            !dgui::test::RecordWindowLabelDrawCommands("No selection", 12, nativeWindow->Name)
                 .empty();
    }
    EXPECT_TRUE(foundSubtitle);
    EXPECT_FALSE(foundNoSelection);
    ClickTarget("editor.global_toolbar.workspace.scene");
    EXPECT_FALSE(control.scopeRecording);
    EXPECT_EQ(countSceneProjections(), 1);
}

TEST_F(EditorPlayInputHarness, ProfilerDataFocusDoesNotDispatchSceneWorkspaceShortcuts) {
    ClickTarget("editor.global_toolbar.workspace.profiler");
    ASSERT_TRUE(workbench.SynchronizePlaySession(engine).IsOk());
    RunFrame(true);
    const auto data = ContentRect("editor.profiler");
    ASSERT_GT(data.Width(), 0);
    Click({data.min.x + 12, data.min.y + 12});
    SettleInput();
    const auto before = activeToolName;
    Key(platform::KeyCode::W, true);
    Key(platform::KeyCode::W, false);
    SettleInput();
    EXPECT_EQ(activeToolName, before);
    const auto viewport = ContentRect("editor.viewport");
    ASSERT_GT(viewport.Width(), 0);
    Click({viewport.min.x + 20, viewport.min.y + 60});
    bool viewportRequestedFocus = false;
    for (int index = 0; index < 12; ++index) {
        RunFrame(true);
        for (const auto& observation : dguiRuntime.InputObservations())
            if (observation.scope == "editor.viewport" && observation.focusRequested)
                viewportRequestedFocus = true;
    }
    EXPECT_TRUE(viewportRequestedFocus);
    Key(platform::KeyCode::W, true);
    Key(platform::KeyCode::W, false);
    SettleInput();
    EXPECT_EQ(activeToolName, "translate");
}

TEST_P(EditorPlaySourceTest, ProfilerRendersOnlyPrimaryAndRestoresSplitsWithoutStoppingSessions) {
    if (GetParam())
        AddGameCamera();
    TwoViews();
    const auto secondCamera =
        std::get<render_runtime::ViewExternalCamera>(preparedViews[1].camera).view.cameraPosition;
    const auto verifyPages = [&] {
        auto* const playWorld = engine.playWorld ? &engine.playWorld->sceneWorld.get() : nullptr;
        ClickTarget("editor.global_toolbar.workspace.profiler");
        ASSERT_TRUE(workbench.SynchronizePlaySession(engine).IsOk());
        RunFrame(true);
        ASSERT_FALSE(HasFatalFailure());
        ASSERT_EQ(preparedViews.size(), 1U);
        EXPECT_EQ(preparedViews[0].outputId, ViewportController::OutputId(0));
        EXPECT_EQ(engine.playWorld ? &engine.playWorld->sceneWorld.get() : nullptr, playWorld);
        EXPECT_GT(ContentRect("editor.profiler").Width(), 0);
        EXPECT_GT(ContentRect("editor.viewport").Width(), 0);
        ClickTarget("editor.global_toolbar.workspace.scene");
        ASSERT_TRUE(workbench.SynchronizePlaySession(engine).IsOk());
        RunFrame(true);
        ASSERT_FALSE(HasFatalFailure());
        ASSERT_EQ(preparedViews.size(), 2U);
        EXPECT_EQ(preparedViews[1].outputId, ViewportController::OutputId(1));
        EXPECT_EQ(engine.playWorld ? &engine.playWorld->sceneWorld.get() : nullptr, playWorld);
        if (!playWorld) {
            const auto restored =
                std::get<render_runtime::ViewExternalCamera>(preparedViews[1].camera)
                    .view.cameraPosition;
            EXPECT_FLOAT_EQ(restored.x, secondCamera.x);
            EXPECT_FLOAT_EQ(restored.y, secondCamera.y);
            EXPECT_FLOAT_EQ(restored.z, secondCamera.z);
        }
    };
    verifyPages();
    ASSERT_FALSE(HasFatalFailure());
    for (const auto mode : {PlayMode::Play, PlayMode::Simulate}) {
        SCOPED_TRACE(static_cast<int>(mode));
        Enter(mode);
        if (mode == PlayMode::Play)
            ReleaseCapture();
        verifyPages();
        ASSERT_FALSE(HasFatalFailure());
        ASSERT_TRUE(workbench.RequestPlayMode(engine, PlayMode::Edit).IsOk());
        ApplySessionBoundary();
        RunFrame(true);
    }
}

TEST_P(EditorPlaySourceTest, PrimaryDirtyCloseReleasesInputBeforeModalCancel) {
    if (GetParam())
        AddGameCamera();
    platform::Event create;
    create.type = platform::EventType::KeyDown;
    create.data.key.key = static_cast<int>(platform::KeyCode::N);
    create.data.key.modifiers =
        platform::KeyModifierFlags{} | platform::KeyModifier::Ctrl | platform::KeyModifier::Shift;
    Queue(create);
    create.type = platform::EventType::KeyUp;
    create.data.key.modifiers = {};
    Queue(create);
    SettleInput();
    RunFrame(true);
    ASSERT_TRUE(documentDirty);
    Enter(PlayMode::Play);
    platform::Event key;
    key.type = platform::EventType::KeyDown;
    key.data.key.key = static_cast<int>(platform::KeyCode::W);
    ApplyCapturedEvent(key, GetParam() ? app::EventDisposition::InputOnly
                                       : app::EventDisposition::Consumed);
    platform::Event close;
    close.type = platform::EventType::WindowClose;
    close.windowId = engine.primaryWindowId;
    const auto routed = app::RouteApplicationEventDecision(close, &attachment, nullptr, engine);
    ASSERT_TRUE(routed.IsOk());
    EXPECT_TRUE(routed.Unwrap().closeDeferred);
    EXPECT_FALSE(routed.Unwrap().requestQuit);
    EXPECT_EQ(managedWindow.pointerMode, platform::WindowRelativePointerMode::Absolute);
    EXPECT_FALSE(gameInput.IsKeyDown(platform::KeyCode::W));
    EXPECT_GT(control.releaseCount, 0);
    ASSERT_TRUE(workbench.PendingClose());
    SettleInput();
    ClickTarget("editor.pending_close.cancel");
    EXPECT_FALSE(workbench.PendingClose());
    EXPECT_TRUE(engine.playWorld);
    EXPECT_EQ(control.quitRequests, 0);
    EXPECT_EQ(managedWindow.pointerMode, platform::WindowRelativePointerMode::Absolute);
}

TEST_P(EditorPlaySourceTest, ReleasedGameRepeatAndKeyUpNeverReachNativeInput) {
    if (GetParam())
        AddGameCamera();
    Enter(PlayMode::Play);
    platform::Event key;
    key.type = platform::EventType::KeyDown;
    key.data.key.key = static_cast<int>(platform::KeyCode::W);
    ApplyCapturedEvent(key, GetParam() ? app::EventDisposition::InputOnly
                                       : app::EventDisposition::Consumed);
    ReleaseCapture();
    key.data.key.repeat = true;
    Queue(key);
    SettleInput();
    EXPECT_FALSE(ImGui::IsKeyDown(ImGuiKey_W));
    key.type = platform::EventType::KeyUp;
    key.data.key.repeat = false;
    Queue(key);
    SettleInput();
    EXPECT_FALSE(ImGui::IsKeyDown(ImGuiKey_W));
    EXPECT_FALSE(gameInput.IsKeyDown(platform::KeyCode::W));
    EXPECT_FALSE(canUndo);
    EXPECT_TRUE(workbench.SnapshotSelectedSceneEntities().Unwrap().empty());
}

TEST_P(EditorPlaySourceTest, PointerEntryFailureKeepsTheSessionAndUiRunning) {
    if (GetParam())
        AddGameCamera();
    managedWindow.failPointerMode = platform::WindowRelativePointerMode::Relative;
    ASSERT_TRUE(workbench.RequestPlayMode(engine, PlayMode::Play).IsOk());
    ASSERT_TRUE(worlds.ApplyPlaySessionRequest(&attachment).IsOk());
    engine.playWorld = worlds.PlayWorld();
    ASSERT_TRUE(engine.playWorld);
    const auto synchronized = workbench.SynchronizePlaySession(engine);
    ASSERT_TRUE(synchronized.IsOk()) << synchronized.GetError().Message();
    EXPECT_EQ(managedWindow.pointerMode, platform::WindowRelativePointerMode::Absolute);
    const auto changes = managedWindow.pointerModeChanges;
    RunFrame(true);
    RunFrame(true);
    EXPECT_EQ(managedWindow.pointerModeChanges, changes);
    ASSERT_NE(ImGui::GetTopMostPopupModal(), nullptr);
    ClickTarget("editor.play_session.failure.close");
    ASSERT_TRUE(workbench.RequestPlayMode(engine, PlayMode::Edit).IsOk());
    ApplySessionBoundary();
    EXPECT_FALSE(engine.playWorld);
    EXPECT_FALSE(workbench.PlayActiveOutputId());
}

TEST_P(EditorPlaySourceTest, FailedPointerReleaseKeepsItsWindowUntilConfirmation) {
    if (GetParam())
        AddGameCamera();
    Enter(PlayMode::Play);
    platform::Event key;
    key.type = platform::EventType::KeyDown;
    key.data.key.key = static_cast<int>(platform::KeyCode::W);
    ApplyCapturedEvent(key, GetParam() ? app::EventDisposition::InputOnly
                                       : app::EventDisposition::Consumed);
    managedWindow.failPointerMode = platform::WindowRelativePointerMode::Absolute;
    managedWindow.failPointerModePersistently = true;
    platform::Event release;
    release.type = platform::EventType::KeyDown;
    release.windowId = window->Id();
    release.data.key.key = static_cast<int>(platform::KeyCode::F1);
    release.data.key.modifiers = platform::KeyModifierFlags{} | platform::KeyModifier::Shift;
    ASSERT_TRUE(workbench.HandleEvent(engine, release).IsOk());
    EXPECT_FALSE(gameInput.IsKeyDown(platform::KeyCode::W));
    EXPECT_EQ(managedWindow.pointerMode, platform::WindowRelativePointerMode::Relative);
    key.type = platform::EventType::KeyUp;
    Queue(key);
    RunFrame(true);
    EXPECT_FALSE(ImGui::IsKeyDown(ImGuiKey_W));
    managedWindow.failPointerMode.reset();
    const auto calls = managedWindow.pointerModeRequests.size();
    RunFrame(true);
    ASSERT_GT(managedWindow.pointerModeRequests.size(), calls);
    EXPECT_EQ(managedWindow.pointerModeRequests.back().first, window->Id());
    EXPECT_EQ(managedWindow.pointerModeRequests.back().second,
              platform::WindowRelativePointerMode::Absolute);
    EXPECT_EQ(managedWindow.pointerMode, platform::WindowRelativePointerMode::Absolute);
    ClickTarget("editor.play_session.failure.close");
    ASSERT_TRUE(workbench.RequestPlayMode(engine, PlayMode::Edit).IsOk());
    ApplySessionBoundary();
    EXPECT_FALSE(engine.playWorld);
}

TEST_F(EditorPlayInputTest, NonActiveNavigationUsesItsOwnActionsDuringEitherSessionMode) {
    TwoViews();
    for (const auto mode : {PlayMode::Simulate, PlayMode::Play}) {
        for (const std::string_view projection : {"Perspective", "Top"}) {
            SCOPED_TRACE(static_cast<int>(mode));
            SCOPED_TRACE(projection);
            ClickTarget("editor.scene_viewport.projection.1");
            ClickTarget(std::string("editor.scene_viewport.projection.1.popup.option.") +
                        std::string{projection});
            const auto first =
                std::get<render_runtime::ViewExternalCamera>(preparedViews[0].camera).view;
            const auto second =
                std::get<render_runtime::ViewExternalCamera>(preparedViews[1].camera).view;
            Enter(mode);
            if (mode == PlayMode::Play)
                ReleaseCapture();
            const auto rect = ContentRect("editor.viewport");
            const auto point =
                dgui::Vec2{rect.min.x + rect.Width() * 0.75F, rect.min.y + rect.Height() * 0.5F};
            platform::Event button;
            button.type = platform::EventType::MouseButtonDown;
            button.data.mouseButton.button =
                static_cast<std::uint8_t>(platform::MouseButton::Right);
            button.data.mouseButton.position = {.local = {point.x, point.y},
                                                .desktop = {point.x, point.y},
                                                .hasLocal = true,
                                                .hasDesktop = true};
            Queue(button);
            RunFrame(true);
            platform::Event motion;
            motion.type = platform::EventType::MouseMove;
            motion.data.mouseMove.dx = 15;
            motion.data.mouseMove.dy = -8;
            motion.data.mouseMove.position = button.data.mouseButton.position;
            Queue(motion);
            platform::Event key;
            key.type = platform::EventType::KeyDown;
            key.data.key.key = static_cast<int>(platform::KeyCode::W);
            Queue(key);
            RunFrame(true);
            const auto moved =
                std::get<render_runtime::ViewExternalCamera>(preparedViews[1].camera).view;
            EXPECT_NE(moved.cameraPosition, second.cameraPosition);
            if (projection == "Perspective") {
                EXPECT_NE(moved.viewMatrix.TryDecompose().Unwrap().rotation,
                          second.viewMatrix.TryDecompose().Unwrap().rotation);
            }
            if (projection == "Top") {
                EXPECT_FLOAT_EQ(moved.cameraPosition.y, second.cameraPosition.y);
            }
            EXPECT_EQ(CameraPosition(), first.cameraPosition);
            EXPECT_EQ(std::get<render_runtime::ViewExternalCamera>(preparedViews[0].camera)
                          .view.viewMatrix,
                      first.viewMatrix);
            if (mode == PlayMode::Play) {
                EXPECT_EQ(workbench.PlayActiveOutputId(), preparedViews[0].outputId);
            }
            button.type = platform::EventType::MouseButtonUp;
            Queue(button);
            key.type = platform::EventType::KeyUp;
            Queue(key);
            SettleInput();
            ASSERT_TRUE(workbench.RequestPlayMode(engine, PlayMode::Edit).IsOk());
            ApplySessionBoundary();
        }
    }
}

TEST_F(EditorPlayInputTest, ToolbarStartsSessionAfterRuntimeControlBecomesAvailable) {
    auto created = worlds.mainWorld.sceneWorld.CreateEntity();
    ASSERT_TRUE(created.IsOk());
    const auto entity = created.Unwrap();
    ASSERT_TRUE(worlds.mainWorld.sceneWorld.SetName(entity, "Frozen selection").IsOk());
    selectionToInstall = {*worlds.mainWorld.sceneWorld.GetSceneId(entity)};
    RunFrame(true, "editor.global_toolbar.session.play");
    ASSERT_TRUE(observedTarget);
    Click({(observedTarget->min.x + observedTarget->max.x) * 0.5F,
           (observedTarget->min.y + observedTarget->max.y) * 0.5F});
    SettleInput();
    ASSERT_TRUE(worlds.ApplyPlaySessionRequest(&attachment).IsOk());
    engine.playWorld = worlds.PlayWorld();
    ASSERT_TRUE(engine.playWorld);
    ASSERT_TRUE(workbench.SynchronizePlaySession(engine).IsOk());
    RunFrame(true);
    ASSERT_FALSE(preparedViews.empty());
    for (const auto& view : preparedViews) {
        ASSERT_TRUE(std::holds_alternative<render_runtime::ViewAttachedWorld>(view.world));
        EXPECT_EQ(std::get<render_runtime::ViewAttachedWorld>(view.world).id,
                  *engine.playWorld->renderWorldId);
    }
}

TEST_F(EditorPlayInputTest, RejectedStartAndCloneFailureNeverCaptureThePointer) {
    ASSERT_TRUE(worlds.RequestPlaySession(app::PlaySessionAction::Start).IsOk());
    EXPECT_TRUE(workbench.RequestPlayMode(engine, PlayMode::Play).IsErr());
    EXPECT_EQ(managedWindow.pointerMode, platform::WindowRelativePointerMode::Absolute);
    struct ComponentWithoutSnapshot {
        int value = 1;
    };
    const auto entity = worlds.mainWorld.sceneWorld.CreateEntity().Unwrap();
    ASSERT_TRUE(worlds.mainWorld.world.AddComponent<ComponentWithoutSnapshot>(entity).IsOk());
    ASSERT_TRUE(worlds.ApplyPlaySessionRequest(&attachment).IsErr());
    ASSERT_TRUE(workbench.RequestPlayMode(engine, PlayMode::Play).IsOk());
    EXPECT_EQ(managedWindow.pointerMode, platform::WindowRelativePointerMode::Absolute);
    auto rejected = worlds.ApplyPlaySessionRequest(&attachment);
    ASSERT_TRUE(rejected.IsErr());
    // Application's frame boundary stores this error for its render-path consumer.
    worlds.playSessionError = std::move(rejected).TakeError();
    ASSERT_TRUE(workbench.SynchronizePlaySession(engine).IsOk());
    RunFrame(true);
    ASSERT_NE(ImGui::GetTopMostPopupModal(), nullptr);
    EXPECT_FALSE(engine.playWorld);
    EXPECT_EQ(managedWindow.pointerMode, platform::WindowRelativePointerMode::Absolute);
    EXPECT_EQ(managedWindow.pointerModeChanges, 0);
}

TEST_F(EditorPlayInputTest, SessionShortcutsToggleTheSameModesAsToolbarButtons) {
    for (const auto key : {platform::KeyCode::G, platform::KeyCode::S}) {
        platform::Event event;
        event.windowId = window->Id();
        event.type = platform::EventType::KeyDown;
        event.data.key.key = static_cast<int>(key);
        event.data.key.modifiers = platform::KeyModifierFlags{} | platform::KeyModifier::Alt;
        auto routed = workbench.HandleEvent(engine, event);
        ASSERT_TRUE(routed.IsOk());
        EXPECT_EQ(routed.Unwrap().disposition, app::EventDisposition::Consumed);
        ApplySessionBoundary();
        ASSERT_TRUE(engine.playWorld);
        EXPECT_EQ(workbench.PlayActiveOutputId().has_value(), key == platform::KeyCode::G);
        event.type = platform::EventType::KeyUp;
        ASSERT_TRUE(workbench.HandleEvent(engine, event).IsOk());
        event.type = platform::EventType::KeyDown;
        ASSERT_TRUE(workbench.HandleEvent(engine, event).IsOk());
        ApplySessionBoundary();
        EXPECT_FALSE(engine.playWorld);
        EXPECT_EQ(managedWindow.pointerMode, platform::WindowRelativePointerMode::Absolute);
        event.type = platform::EventType::KeyUp;
        ASSERT_TRUE(workbench.HandleEvent(engine, event).IsOk());
    }
}

TEST_F(EditorPlayInputTest, FailedStopReleasesCaptureBeforeShowingTheErrorAndAllowsRetry) {
    Enter(PlayMode::Play);
    ASSERT_EQ(managedWindow.pointerMode, platform::WindowRelativePointerMode::Relative);
    // Remove the real source attachment so the next frame boundary reports a failed detach.
    ASSERT_TRUE(source->DetachWorld(*engine.playWorld->renderWorldId).IsOk());
    ASSERT_TRUE(workbench.RequestPlayMode(engine, PlayMode::Edit).IsOk());
    auto failed = worlds.ApplyPlaySessionRequest(&attachment);
    ASSERT_TRUE(failed.IsErr());
    worlds.playSessionError = std::move(failed).TakeError();
    engine.playWorld = worlds.PlayWorld();
    ASSERT_TRUE(workbench.SynchronizePlaySession(engine).IsOk());
    RunFrame(true);
    EXPECT_TRUE(engine.playWorld);
    EXPECT_TRUE(workbench.PlayActiveOutputId());
    EXPECT_EQ(managedWindow.pointerMode, platform::WindowRelativePointerMode::Absolute);
    EXPECT_TRUE(control.restoredBeforeRelease);
    ASSERT_NE(ImGui::GetTopMostPopupModal(), nullptr);
    ClickTarget("editor.play_session.failure.close");
    EXPECT_TRUE(workbench.RequestPlayMode(engine, PlayMode::Edit).IsOk());
}

TEST_F(EditorPlayInputTest, DomainSpectatorUsesCapturedActionsWithoutChangingEditorCamera) {
    workbench.Shutdown(engine, WorkbenchShutdownPolicy::DiscardTransientState);
    workbenchInitialized = false;
    DomainSession domain;
    ASSERT_TRUE(domain.Initialize(engine).IsOk());
    ASSERT_TRUE(domain.SynchronizePlaySession(engine).IsOk());
    const auto slot = domain.Viewport().State().activeSlot;
    const auto original = domain.Viewport().Camera(slot);
    ASSERT_TRUE(domain.RequestPlayMode(PlayMode::Play).IsOk());
    ASSERT_TRUE(worlds.ApplyPlaySessionRequest(&attachment).IsOk());
    engine.playWorld = worlds.PlayWorld();
    ASSERT_TRUE(domain.SynchronizePlaySession(engine).IsOk());
    EXPECT_TRUE(domain.ReflectionProbePreviews(slot).Unwrap().empty());
    ASSERT_TRUE(domain.PlaySpectatorCamera());
    platform::Input input;
    platform::Event key;
    key.type = platform::EventType::KeyDown;
    key.data.key.key = static_cast<int>(platform::KeyCode::W);
    input.ApplyEvent(key);
    platform::Event motion;
    motion.type = platform::EventType::MouseMove;
    motion.data.mouseMove.dx = 12;
    motion.data.mouseMove.dy = -5;
    input.ApplyEvent(motion);
    ASSERT_TRUE(domain.BeginFrame(engine).IsOk());
    ASSERT_TRUE(domain
                    .ResolveInput(slot, input,
                                  {.textInputActive = true, .playPointerCaptured = true}, false,
                                  false)
                    .IsOk());
    ASSERT_TRUE(domain.TickViewportNavigation(slot, input, 1.0F / 60.0F, true).IsOk());
    EXPECT_NE(domain.PlaySpectatorCamera()->position, original.position);
    EXPECT_NE(domain.PlaySpectatorCamera()->yawRadians, original.yawRadians);
    EXPECT_NE(domain.PlaySpectatorCamera()->pitchRadians, original.pitchRadians);
    EXPECT_EQ(domain.Viewport().Camera(slot).position, original.position);
    EXPECT_EQ(domain.Viewport().Camera(slot).yawRadians, original.yawRadians);
    EXPECT_EQ(domain.Viewport().Camera(slot).pitchRadians, original.pitchRadians);
    EXPECT_FALSE(input.IsMouseButtonDown(platform::MouseButton::Right));
    const auto released = *domain.PlaySpectatorCamera();
    ASSERT_TRUE(domain.TickViewportNavigation(slot, input, 1.0F / 60.0F, false).IsOk());
    EXPECT_EQ(domain.PlaySpectatorCamera()->position, released.position);
    EXPECT_EQ(domain.PlaySpectatorCamera()->yawRadians, released.yawRadians);
    ASSERT_TRUE(domain.EndFrame().IsOk());
    ASSERT_TRUE(domain.RequestPlayMode(PlayMode::Edit).IsOk());
    ASSERT_TRUE(worlds.ApplyPlaySessionRequest(&attachment).IsOk());
    engine.playWorld = worlds.PlayWorld();
    ASSERT_TRUE(domain.SynchronizePlaySession(engine).IsOk());
    EXPECT_FALSE(domain.PlaySpectatorCamera());
    EXPECT_EQ(domain.Viewport().Camera(slot).position, original.position);
}

TEST_P(EditorPlayInputTest, CaptureTeardownRestoresPointerThenReleasesButtonsAndModifiers) {
    AddGameCamera();
    Enter(PlayMode::Play);
    ASSERT_EQ(managedWindow.pointerMode, platform::WindowRelativePointerMode::Relative);
    platform::Event key;
    key.type = platform::EventType::KeyDown;
    key.data.key.key = static_cast<int>(platform::KeyCode::W);
    key.data.key.modifiers = platform::KeyModifierFlags{} | platform::KeyModifier::Shift;
    key.data.key.mods = 1;
    ApplyCapturedEvent(key);
    platform::Event button;
    button.type = platform::EventType::MouseButtonDown;
    button.data.mouseButton.button = static_cast<std::uint8_t>(platform::MouseButton::Right);
    ApplyCapturedEvent(button);
    ASSERT_TRUE(gameInput.IsKeyDown(platform::KeyCode::W));
    ASSERT_TRUE(gameInput.IsMouseButtonDown(platform::MouseButton::Right));
    ASSERT_TRUE(gameInput.IsShiftDown());
    if (GetParam() == GameInputReleaseTrigger::Stop) {
        ASSERT_TRUE(workbench.RequestPlayMode(engine, PlayMode::Edit).IsOk());
        EXPECT_TRUE(control.releasedBeforeStop);
    } else {
        auto release = key;
        release.windowId = window->Id();
        if (GetParam() == GameInputReleaseTrigger::Shortcut) {
            release.data.key.key = static_cast<int>(platform::KeyCode::F1);
        } else {
            release.type = platform::EventType::WindowFocus;
            release.data.windowFocus.gained = false;
        }
        const auto routed = workbench.HandleEvent(engine, release);
        ASSERT_TRUE(routed.IsOk()) << routed.GetError().Message();
    }
    EXPECT_EQ(control.releaseCount, 1);
    EXPECT_TRUE(control.restoredBeforeRelease);
    EXPECT_EQ(managedWindow.pointerMode, platform::WindowRelativePointerMode::Absolute);
    EXPECT_FALSE(gameInput.IsKeyDown(platform::KeyCode::W));
    EXPECT_TRUE(gameInput.WasKeyReleased(platform::KeyCode::W));
    EXPECT_FALSE(gameInput.IsMouseButtonDown(platform::MouseButton::Right));
    EXPECT_TRUE(gameInput.WasMouseButtonReleased(platform::MouseButton::Right));
    EXPECT_FALSE(gameInput.IsShiftDown());
    EXPECT_EQ(gameInput.GetModifierMask(), 0);
    button.type = platform::EventType::MouseButtonUp;
    button.windowId = window->Id();
    const auto lateRelease = workbench.HandleEvent(engine, button);
    ASSERT_TRUE(lateRelease.IsOk());
    EXPECT_EQ(lateRelease.Unwrap().disposition, app::EventDisposition::Consumed);
    if (GetParam() != GameInputReleaseTrigger::FocusLoss) {
        EXPECT_FALSE(lateRelease.Unwrap().deliverToUi);
    }
    ApplySessionBoundary();
    EXPECT_EQ(engine.playWorld.has_value(), GetParam() != GameInputReleaseTrigger::Stop);
}

TEST_F(EditorPlayInputTest, SimulateNeverCapturesGameplayInput) {
    Enter(PlayMode::Simulate);
    EXPECT_EQ(managedWindow.pointerMode, platform::WindowRelativePointerMode::Absolute);
    platform::Event event;
    event.type = platform::EventType::KeyDown;
    event.windowId = window->Id();
    event.data.key.key = static_cast<int>(platform::KeyCode::W);
    const auto routed = workbench.HandleEvent(engine, event);
    ASSERT_TRUE(routed.IsOk());
    EXPECT_EQ(routed.Unwrap().disposition, app::EventDisposition::Consumed);
    EXPECT_TRUE(routed.Unwrap().deliverToUi);
    EXPECT_FALSE(gameInput.IsKeyDown(platform::KeyCode::W));
    EXPECT_EQ(control.releaseCount, 0);
}

TEST_F(EditorPlayInputTest, GameMotionReachesInputBeforeTheUiFrame) {
    AddGameCamera();
    Enter(PlayMode::Play);
    gameInput.BeginFrame();
    platform::Event motion;
    motion.type = platform::EventType::MouseMove;
    motion.data.mouseMove.dx = 7.5F;
    motion.data.mouseMove.dy = -4.0F;
    ApplyCapturedEvent(motion);
    EXPECT_FLOAT_EQ(gameInput.GetMouseDelta().first, 7.5F);
    EXPECT_FLOAT_EQ(gameInput.GetMouseDelta().second, -4.0F);
    EXPECT_EQ(managedWindow.pointerMode, platform::WindowRelativePointerMode::Relative);
}

TEST_F(EditorPlayInputTest, SpectatorAndRmbApplyTheSameMouseTravelOnceAcrossFrames) {
    const auto cameraRotation = [&] {
        return std::get<render_runtime::ViewExternalCamera>(preparedViews[0].camera)
            .view.viewMatrix.TryDecompose()
            .Unwrap()
            .rotation;
    };
    Navigate(true);
    RunFrame(true);
    platform::Event motion;
    motion.type = platform::EventType::MouseMove;
    motion.data.mouseMove.dx = 8;
    Queue(motion);
    RunFrame(true);
    ASSERT_EQ(managedWindow.pointerMode, platform::WindowRelativePointerMode::Relative);
    const auto rmbBefore = cameraRotation();
    for (int frame = 0; frame < 3; ++frame) {
        if (frame == 0)
            Key(platform::KeyCode::W, true);
        for (int event = 0; event < 4; ++event)
            Queue(motion);
        RunFrame(true);
        if (frame == 0) {
            EXPECT_NE(cameraRotation(), rmbBefore);
        }
    }
    const auto rmbAfter = cameraRotation();
    Key(platform::KeyCode::W, false);
    RunFrame(true);
    EXPECT_EQ(cameraRotation(), rmbAfter);
    Navigate(false);
    SettleInput();
    Enter(PlayMode::Play);
    RunFrame(true);
    const auto playBefore = cameraRotation();
    for (int frame = 0; frame < 3; ++frame) {
        if (frame == 0) {
            platform::Event key;
            key.type = platform::EventType::KeyDown;
            key.data.key.key = static_cast<int>(platform::KeyCode::W);
            ApplyCapturedEvent(key, app::EventDisposition::Consumed);
        }
        for (int event = 0; event < 4; ++event)
            ApplyCapturedEvent(motion, app::EventDisposition::Consumed);
        RunFrame(true);
    }
    const auto playAfter = cameraRotation();
    platform::Event release;
    release.type = platform::EventType::KeyUp;
    release.data.key.key = static_cast<int>(platform::KeyCode::W);
    ApplyCapturedEvent(release, app::EventDisposition::Consumed);
    RunFrame(true);
    EXPECT_EQ(cameraRotation(), playAfter);
    const auto rmbTurn = rmbAfter * rmbBefore.Conjugate();
    const auto playTurn = playAfter * playBefore.Conjugate();
    ASSERT_NE(rmbAfter, rmbBefore);
    EXPECT_NEAR(playTurn.x, rmbTurn.x, 0.000001F);
    EXPECT_NEAR(playTurn.y, rmbTurn.y, 0.000001F);
    EXPECT_NEAR(playTurn.z, rmbTurn.z, 0.000001F);
    EXPECT_NEAR(playTurn.w, rmbTurn.w, 0.000001F);
    ReleaseCapture();
    ASSERT_TRUE(workbench.RequestPlayMode(engine, PlayMode::Edit).IsOk());
    ApplySessionBoundary();
}

TEST_F(EditorPlayInputTest, MissingGameCameraUsesACapturedSessionSpectatorAndRestoresEditorView) {
    TwoViews();
    const auto original =
        std::get<render_runtime::ViewExternalCamera>(preparedViews[0].camera).view;
    const auto other = std::get<render_runtime::ViewExternalCamera>(preparedViews[1].camera).view;
    workbench.SetInputCaptureState({.imguiInitialized = true, .wantTextInput = true});
    Enter(PlayMode::Play);
    RunFrame(true);
    ASSERT_EQ(preparedViews.size(), 2U);
    for (const auto& view : preparedViews)
        EXPECT_TRUE(std::holds_alternative<render_runtime::ViewExternalCamera>(view.camera));
    EXPECT_EQ(CameraPosition(), original.cameraPosition);
    EXPECT_EQ(managedWindow.pointerMode, platform::WindowRelativePointerMode::Relative);
    ASSERT_EQ(preparedGrids.size(), 2U);
    EXPECT_FALSE(preparedGrids[0].config.visible);
    EXPECT_TRUE(preparedGrids[1].config.visible);
    EXPECT_EQ(workbench.PlayActiveOutputId(), preparedViews[0].outputId);
    platform::Event motion;
    motion.type = platform::EventType::MouseMove;
    motion.data.mouseMove.dx = 15;
    motion.data.mouseMove.dy = -8;
    ApplyCapturedEvent(motion, app::EventDisposition::Consumed);
    platform::Event key;
    key.type = platform::EventType::KeyDown;
    key.data.key.key = static_cast<int>(platform::KeyCode::W);
    ApplyCapturedEvent(key, app::EventDisposition::Consumed);
    RunFrame(true);
    EXPECT_NE(CameraPosition(), original.cameraPosition);
    EXPECT_FALSE(gameInput.IsKeyDown(platform::KeyCode::W));
    EXPECT_FALSE(gameInput.IsMouseButtonDown(platform::MouseButton::Right));
    EXPECT_EQ(
        std::get<render_runtime::ViewExternalCamera>(preparedViews[1].camera).view.cameraPosition,
        other.cameraPosition);
    EXPECT_EQ(control.releaseCount, 0);
    ReleaseCapture();
    const auto released = CameraPosition();
    Queue(motion);
    Queue(key);
    RunFrame(true);
    EXPECT_EQ(CameraPosition(), released);
    ASSERT_TRUE(engine.playWorld);
    ASSERT_TRUE(workbench.RequestPlayMode(engine, PlayMode::Edit).IsOk());
    ApplySessionBoundary();
    RunFrame(true);
    const auto restored =
        std::get<render_runtime::ViewExternalCamera>(preparedViews[0].camera).view;
    EXPECT_EQ(restored.cameraPosition, original.cameraPosition);
    for (std::size_t row = 0; row < 4; ++row)
        for (std::size_t column = 0; column < 4; ++column)
            EXPECT_FLOAT_EQ(restored.viewProjectionMatrix.m[row][column],
                            original.viewProjectionMatrix.m[row][column]);
}

TEST_F(EditorPlayInputTest, ClonedGameCameraCapturesOnStartAndRecapturesOnlyTheFrozenActiveView) {
    TwoViews();
    AddGameCamera();
    const auto editCamera = camera::FindActiveCamera(worlds.mainWorld.world);
    ASSERT_TRUE(editCamera);
    auto& authoredCamera =
        worlds.mainWorld.world.GetComponent<camera::CameraComponent>(*editCamera).Unwrap().get();
    authoredCamera.fovY = 1.1F;
    authoredCamera.nearPlane = 0.3F;
    authoredCamera.farPlane = 320.0F;
    authoredCamera.orthoSize = 18.0F;
    authoredCamera.priority = 9;
    const auto cameraValues = [](const camera::CameraComponent& value) {
        return std::tuple{value.projection, value.fovY,     value.nearPlane, value.farPlane,
                          value.orthoSize,  value.priority, value.active};
    };
    const auto originalCamera = cameraValues(authoredCamera);
    const auto id = worlds.mainWorld.sceneWorld.GetSceneId(*editCamera);
    ASSERT_TRUE(id);
    const auto original = *worlds.mainWorld.world.TryGetComponent<scene::Transform>(*editCamera);
    Enter(PlayMode::Play);
    RunFrame(true);
    const auto& play = engine.playWorld->sceneWorld.get();
    const auto playCamera = camera::FindActiveCamera(play.GetWorld());
    ASSERT_TRUE(playCamera);
    EXPECT_EQ(play.GetSceneId(*playCamera), id);
    const auto* clone = play.GetWorld().TryGetComponent<camera::CameraComponent>(*playCamera);
    ASSERT_NE(clone, nullptr);
    EXPECT_TRUE(clone->active);
    EXPECT_EQ(cameraValues(*clone), originalCamera);
    EXPECT_EQ(cameraValues(authoredCamera), originalCamera);
    EXPECT_EQ(worlds.mainWorld.sceneWorld.FindBySceneId(*id), editCamera);
    EXPECT_EQ(worlds.mainWorld.world.TryGetComponent<scene::Transform>(*editCamera)->position,
              original.position);
    EXPECT_TRUE(std::holds_alternative<render_runtime::ViewEcsCamera>(preparedViews[0].camera));
    EXPECT_TRUE(
        std::holds_alternative<render_runtime::ViewExternalCamera>(preparedViews[1].camera));
    ASSERT_EQ(managedWindow.pointerMode, platform::WindowRelativePointerMode::Relative);
    ReleaseCapture();
    const auto rect = ContentRect("editor.viewport");
    Click({rect.min.x + rect.Width() * 0.75F, rect.min.y + rect.Height() * 0.5F});
    SettleInput();
    EXPECT_EQ(managedWindow.pointerMode, platform::WindowRelativePointerMode::Absolute);
    EXPECT_EQ(workbench.PlayActiveOutputId(), preparedViews[0].outputId);
    Capture();
    EXPECT_EQ(managedWindow.pointerMode, platform::WindowRelativePointerMode::Relative);
}

TEST_F(EditorPlayInputTest, EscapeStopsCapturedAndUncapturedSessionsBeforeApplicationInput) {
    AddGameCamera();
    for (const bool captured : {false, true}) {
        SCOPED_TRACE(captured);
        Enter(PlayMode::Play);
        if (!captured)
            ReleaseCapture();
        platform::Event escape;
        escape.type = platform::EventType::KeyDown;
        escape.windowId = window->Id();
        escape.data.key.key = static_cast<int>(platform::KeyCode::Escape);
        const auto route = app::RouteEventDecision(escape, &attachment, engine);
        EXPECT_TRUE(route.consumed);
        EXPECT_FALSE(route.applyToInput);
        EXPECT_FALSE(route.requestQuit);
        EXPECT_FALSE(attachment.lastInput.deliverToUi);
        EXPECT_FALSE(gameInput.IsKeyDown(platform::KeyCode::Escape));
        EXPECT_EQ(managedWindow.pointerMode, platform::WindowRelativePointerMode::Absolute);
        // A second press before the boundary must not submit a duplicate Stop.
        EXPECT_FALSE(app::RouteEventDecision(escape, &attachment, engine).handleEventErrored);
        escape.type = platform::EventType::KeyUp;
        const auto released = app::RouteEventDecision(escape, &attachment, engine);
        EXPECT_TRUE(released.consumed);
        EXPECT_FALSE(released.applyToInput);
        EXPECT_FALSE(released.requestQuit);
        ApplySessionBoundary();
        EXPECT_FALSE(engine.playWorld);
        EXPECT_FALSE(workbench.PlayActiveOutputId());
    }
}

TEST_F(EditorPlayInputTest, ModalOwnsEscapeInsteadOfStoppingTheSession) {
    Enter(PlayMode::Play);
    ReleaseCapture();
    RunFrame(true);
    ClickTarget("editor.product.main_menu.Window.popup.trigger");
    ClickTarget("editor.product.main_menu.Window.popup.item.window.reset_workspace_layout");
    ASSERT_NE(ImGui::GetTopMostPopupModal(), nullptr);
    platform::Event escape;
    escape.type = platform::EventType::KeyDown;
    escape.windowId = window->Id();
    escape.data.key.key = static_cast<int>(platform::KeyCode::Escape);
    const auto routed = workbench.HandleEvent(engine, escape);
    ASSERT_TRUE(routed.IsOk());
    EXPECT_TRUE(routed.Unwrap().deliverToUi);
    ApplySessionBoundary();
    EXPECT_TRUE(engine.playWorld);
}

TEST_F(EditorPlayInputTest, SessionToolbarTogglesEitherModeAndDisablesTheOther) {
    TwoViews();
    ClickTarget("editor.global_toolbar.session.simulate");
    ApplySessionBoundary();
    ASSERT_TRUE(engine.playWorld);
    RunFrame(true);
    EXPECT_FALSE(workbench.PlayActiveOutputId());
    for (const auto& view : preparedViews)
        EXPECT_TRUE(std::holds_alternative<render_runtime::ViewExternalCamera>(view.camera));
    for (const auto& grid : preparedGrids)
        EXPECT_TRUE(grid.config.visible);
    EXPECT_EQ(managedWindow.pointerMode, platform::WindowRelativePointerMode::Absolute);
    const auto worldId = engine.playWorld->renderWorldId;
    ClickTarget("editor.global_toolbar.session.play");
    ApplySessionBoundary();
    ASSERT_TRUE(engine.playWorld);
    EXPECT_EQ(engine.playWorld->renderWorldId, worldId);
    ClickTarget("editor.global_toolbar.session.simulate");
    ApplySessionBoundary();
    EXPECT_FALSE(engine.playWorld);
    ClickTarget("editor.global_toolbar.session.play");
    ApplySessionBoundary();
    ASSERT_TRUE(engine.playWorld);
    ASSERT_EQ(managedWindow.pointerMode, platform::WindowRelativePointerMode::Relative);
    ReleaseCapture();
    const auto playWorld = engine.playWorld->renderWorldId;
    ClickTarget("editor.global_toolbar.session.simulate");
    ApplySessionBoundary();
    ASSERT_TRUE(engine.playWorld);
    EXPECT_EQ(engine.playWorld->renderWorldId, playWorld);
    ClickTarget("editor.global_toolbar.session.play");
    ApplySessionBoundary();
    EXPECT_FALSE(engine.playWorld);
}

TEST_F(EditorPlayInputTest, SessionEditsAreDisabledAndStopPreservesTheAuthoredSceneAndSelection) {
    const auto entity = worlds.mainWorld.sceneWorld.CreateEntity().Unwrap();
    const auto id = *worlds.mainWorld.sceneWorld.GetSceneId(entity);
    ASSERT_TRUE(worlds.mainWorld.sceneWorld.SetName(entity, "Authored").IsOk());
    const auto rect = ContentRect("editor.viewport");
    Click({rect.min.x + 20, rect.min.y + 60});
    SettleInput();
    selectionToInstall = {id};
    RunFrame(true);
    for (const auto mode : {PlayMode::Play, PlayMode::Simulate}) {
        SCOPED_TRACE(static_cast<int>(mode));
        Enter(mode);
        const auto runtimeEntity = worlds.playSession->runtime.sceneWorld.FindBySceneId(id);
        ASSERT_TRUE(runtimeEntity);
        if (mode == PlayMode::Play)
            ReleaseCapture();
        Key(platform::KeyCode::Delete, true);
        Key(platform::KeyCode::Delete, false);
        SettleInput();
        ClickTarget("editor.product.main_menu.Create.popup.trigger");
        ClickTarget("editor.product.main_menu.Create.popup.item.Mesh");
        ClickTarget(
            "editor.product.main_menu.Create.popup.group.Mesh.item.duct.command.create.mesh.box");
        ClickTarget("editor.global_toolbar.workspace.scene");
        Click({rect.min.x + 20, rect.min.y + 60});
        SettleInput();
        EXPECT_EQ(worlds.mainWorld.sceneWorld.EntityCount(), 1U);
        EXPECT_EQ(worlds.mainWorld.sceneWorld.GetName(entity), "Authored");
        EXPECT_EQ(workbench.SnapshotSelectedSceneEntities().Unwrap(),
                  (std::vector<core::SceneEntityId>{id}));
        EXPECT_FALSE(canUndo);
        ASSERT_TRUE(workbench.RequestPlayMode(engine, PlayMode::Edit).IsOk());
        ApplySessionBoundary();
        EXPECT_EQ(worlds.mainWorld.sceneWorld.GetName(entity), "Authored");
        EXPECT_EQ(
            worlds.mainWorld.world.GetComponent<scene::Transform>(entity).Unwrap().get().position,
            (math::float3{}));
    }
}

INSTANTIATE_TEST_SUITE_P(CameraSources, EditorPlaySourceTest, ::testing::Bool());

INSTANTIATE_TEST_SUITE_P(GameInputRelease, EditorPlayInputTest,
                         ::testing::Values(GameInputReleaseTrigger::Shortcut,
                                           GameInputReleaseTrigger::FocusLoss,
                                           GameInputReleaseTrigger::Stop));

} // namespace duct::editor::product_test
