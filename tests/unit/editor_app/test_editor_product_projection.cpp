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
#include "tests/unit/editor_app/editor_box_resource_test_support.h"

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

namespace duct::editor {
namespace {

constexpr float kTestPaneTabHeight = 28.0F;

[[nodiscard]] auto TestScenePreview() noexcept -> render_runtime::Instance* {
    return reinterpret_cast<render_runtime::Instance*>(static_cast<std::uintptr_t>(1U));
}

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

class ProductInputWindow final : public IManagedWindowPlatform {
  public:
    platform::WindowId window;
    auto QueryPlatformViewport(dgui::PlatformViewportId viewport) const
        -> Result<dgui::PlatformViewportInfo> override {
        return Result<dgui::PlatformViewportInfo>::Ok({.id = viewport,
                                                       .windowId = window,
                                                       .logicalWidth = 1280,
                                                       .logicalHeight = 720,
                                                       .dpiScale = 1,
                                                       .active = true,
                                                       .focused = true});
    }
    auto ConfigureToolWindow(dgui::PlatformViewportId, const platform::WindowSizeConstraints&)
        -> Result<platform::WindowChromeCapabilities> override {
        return Result<platform::WindowChromeCapabilities>::Ok({});
    }
    auto SubmitHitTestProvider(dgui::PlatformViewportId, platform::WindowHitTestProvider)
        -> Result<void> override {
        return Result<void>::Ok();
    }
    auto Minimize(dgui::PlatformViewportId) -> Result<void> override { return Result<void>::Ok(); }
    auto ToggleMaximize(dgui::PlatformViewportId) -> Result<void> override {
        return Result<void>::Ok();
    }
    auto SetRelativePointerMode(platform::WindowId target, platform::WindowRelativePointerMode mode)
        -> Result<void> override {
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
    platform::WindowId pointerModeWindow;
    platform::WindowRelativePointerMode pointerMode = platform::WindowRelativePointerMode::Absolute;
    int pointerModeChanges = 0;
    std::optional<platform::WindowRelativePointerMode> failPointerMode;
    bool failPointerModePersistently = false;
    std::vector<std::pair<platform::WindowId, platform::WindowRelativePointerMode>>
        pointerModeRequests;
};

class EditorProductPathTest : public ::testing::Test {
  protected:
    void SetUp() override {
        auto fixtureInitialized = fixture.Initialize();
        ASSERT_TRUE(fixtureInitialized.IsOk()) << fixtureInitialized.GetError().Message();
        auto createdPlatform = platform::Platform::Create({.appName = "Duct Editor product path"});
        if (createdPlatform.IsErr()) {
            GTEST_SKIP() << "No display service for product path: "
                         << createdPlatform.GetError().Message();
        }
        platform.emplace(std::move(createdPlatform).Unwrap());
        auto createdWindow = platform->CreateWindow(
            {.title = "Duct Editor product path",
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

    void TearDown() override { EXPECT_TRUE(jobs.Shutdown().IsOk()); }

    auto PrepareViews(Workbench& workbench, bool wireframeSupported = false)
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

    dgui::test::ImGuiContextGuard contextGuard{1280.0F, 720.0F};
    dgui::test_support::NativeDockFixture fixture;
    dgui::Runtime dguiRuntime;
    std::optional<platform::Platform> platform;
    std::optional<platform::Window> window;
    std::optional<tests::TempDir> directory;
    config::Project project;
    jobs::JobSystem jobs;
    ecs::World world;
    scene::World sceneWorld{world};
    test_support::BoxResourceHarness editorBox;
    app::EngineContext engine{};
    tests::rendering::MockDevice rhiDevice;
    SettingsSession settings;
    ProductInputWindow managedWindow;
};

class EditorWorkbenchProductPathTest : public EditorProductPathTest {
  protected:
    void SetUp() override {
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

    void TearDown() override {
        if (workbenchInitialized) {
            workbench.Shutdown(engine, WorkbenchShutdownPolicy::DiscardTransientState);
        }
        nativeInput.Shutdown();
        EditorProductPathTest::TearDown();
    }

    void RunFrame(bool commit, std::string_view observeTarget = {}, bool requireTarget = true) {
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
        WorkbenchDrawContext draw{.scenePreview = TestScenePreview(),
                                  .managedWindows = &managedWindow};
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

    void Queue(platform::Event event) {
        event.windowId = window->Id();
        auto routed = workbench.HandleEvent(engine, event);
        ASSERT_TRUE(routed.IsOk());
        if (routed.Unwrap().deliverToUi)
            nativeInput.QueueEvent(event);
    }

    auto ContentRect(std::string_view scope) -> dgui::Rect {
        dgui::Rect result;
        for (const auto& observation : dguiRuntime.InputObservations()) {
            if (observation.scope == scope && observation.rect.Height() > result.Height())
                result = observation.rect;
        }
        return result;
    }

    void Click(dgui::Vec2 point) {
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

    void Navigate(bool pressed) {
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

    void Key(platform::KeyCode key, bool pressed) {
        platform::Event event;
        event.type = pressed ? platform::EventType::KeyDown : platform::EventType::KeyUp;
        event.data.key.key = static_cast<int>(key);
        Queue(event);
    }

    auto CameraPosition() -> math::float3 {
        return std::get<render_runtime::ViewExternalCamera>(preparedViews.at(0).camera)
            .view.cameraPosition;
    }

    void SettleInput() {
        for (int i = 0; i < 12; ++i)
            RunFrame(true);
    }

    auto BeginHierarchyRename() -> ecs::EntityHandle {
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

    void Text(std::string_view text) {
        platform::Event event;
        event.type = platform::EventType::TextInput;
        ASSERT_LE(text.size(), platform::TextInputData::kMaxUtf8Bytes);
        std::ranges::copy(text, event.data.textInput.utf8);
        event.data.textInput.length = static_cast<std::uint8_t>(text.size());
        Queue(event);
    }

    void HistoryShortcut(platform::KeyCode key) {
        platform::Event event;
        event.type = platform::EventType::KeyDown;
        event.data.key.key = static_cast<int>(key);
        event.data.key.modifiers = platform::KeyModifierFlags{} | platform::KeyModifier::Ctrl;
        Queue(event);
        event.type = platform::EventType::KeyUp;
        Queue(event);
        SettleInput();
    }

    std::vector<core::SceneEntityId> selectionToInstall;
    std::optional<dgui::Rect> observedTarget;
    imgui_backend::ImGuiPlatformInput nativeInput;
    Workbench workbench;
    bool workbenchInitialized = false;
    bool viewportTextureAvailable = false;
    bool canUndo = false;
    bool documentDirty = false;
    std::string activeToolName;
    // Native platform focus seam; logical Pane focus still comes from actual DGUI interactions.
    bool primaryWindowFocused = true;
    std::vector<imgui_backend::InputEvent> processedInput;
    std::vector<render_runtime::ViewRequest> preparedViews;
    std::vector<render_overlays::AnalyticGridViewConfig> preparedGrids;
    std::vector<render_overlays::WorldLineViewConfig> preparedVolumeBounds;
};

enum class GameInputReleaseTrigger { Shortcut, FocusLoss, Stop };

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

INSTANTIATE_TEST_SUITE_P(CameraSources, EditorPlaySourceTest, ::testing::Bool());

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

INSTANTIATE_TEST_SUITE_P(GameInputRelease, EditorPlayInputTest,
                         ::testing::Values(GameInputReleaseTrigger::Shortcut,
                                           GameInputReleaseTrigger::FocusLoss,
                                           GameInputReleaseTrigger::Stop));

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

INSTANTIATE_TEST_SUITE_P(UnsupportedVersions, EditorWorkspaceSchemaFallback,
                         ::testing::Values(4, 5, 6));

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
INSTANTIATE_TEST_SUITE_P(Panes, SceneClipboardFocusTest,
                         ::testing::Values("scene.hierarchy", "editor.viewport",
                                           "scene.asset_browser"));

TEST_F(EditorWorkbenchProductPathTest, SelectedVolumeBoundsReachTheRenderOutputWithThemeColor) {
    const auto entity = engine.sceneWorld->CreateEntity().Unwrap();
    ASSERT_TRUE(world.AddComponent<scene::IrradianceVolume>(entity).IsOk());
    ASSERT_TRUE(engine.sceneWorld->SetTransform(entity, {.scale = {2, 3, 4}}).IsOk());
    scene::ComputeWorldTransforms(world).OnUpdate();
    selectionToInstall = {*engine.sceneWorld->GetSceneId(entity)};
    RunFrame(true);
    ASSERT_EQ(preparedVolumeBounds.size(), 1U);
    EXPECT_EQ(preparedVolumeBounds[0].outputId, ViewportController::OutputId(0));
    ASSERT_EQ(preparedVolumeBounds[0].boxes.size(), 1U);
    const auto& box = preparedVolumeBounds[0].boxes[0];
    EXPECT_EQ(box.bounds.min, (math::float3{-1, -1.5F, -2}));
    EXPECT_EQ(box.bounds.max, (math::float3{1, 1.5F, 2}));
    auto color = ui_theme::TryColor(fixture.theme, ui_theme::ColorRole::SelectionOutline).Unwrap();
    color.w *= .4F;
    EXPECT_EQ(box.visibleColor, color);
    EXPECT_FLOAT_EQ(box.occludedColor.w, .1F);
    EXPECT_LT(box.occludedColor.x - box.occludedColor.z, color.x - color.z);
    EXPECT_FLOAT_EQ(box.lineWidthPixels, 1.0F);
    workbench.Domain().Viewport().SetIrradianceVolumesVisible(0, false);
    RunFrame(true);
    EXPECT_TRUE(preparedVolumeBounds[0].boxes.empty());
}

TEST_F(EditorWorkbenchProductPathTest, ReflectionVolumeBoundsUseDistinctOuterAndBlendColors) {
    const auto entity = engine.sceneWorld->CreateEntity().Unwrap();
    ASSERT_TRUE(world.AddComponent<scene::ReflectionProbe>(entity).IsOk());
    ASSERT_TRUE(engine.sceneWorld->SetTransform(entity, {.scale = {4, 6, 8}}).IsOk());
    scene::ComputeWorldTransforms(world).OnUpdate();
    selectionToInstall = {*engine.sceneWorld->GetSceneId(entity)};
    RunFrame(true);
    ASSERT_EQ(preparedVolumeBounds.size(), 1U);
    const auto& boxes = preparedVolumeBounds[0].boxes;
    ASSERT_EQ(boxes.size(), 2U);
    auto outer = ui_theme::TryColor(fixture.theme, ui_theme::ColorRole::SelectionOutline).Unwrap();
    auto blend = ui_theme::TryColor(fixture.theme, ui_theme::ColorRole::TextSecondary).Unwrap();
    outer.w *= .4F;
    blend.w *= .4F;
    EXPECT_EQ(boxes[0].visibleColor, outer);
    EXPECT_EQ(boxes[1].visibleColor, blend);
    EXPECT_FLOAT_EQ(boxes[1].occludedColor.x, blend.x);
    EXPECT_FLOAT_EQ(boxes[1].occludedColor.y, blend.y);
    EXPECT_FLOAT_EQ(boxes[1].occludedColor.z, blend.z);
    EXPECT_FLOAT_EQ(boxes[1].occludedColor.w, .1F);
    EXPECT_FLOAT_EQ(boxes[0].lineWidthPixels, 1.0F);
    EXPECT_FLOAT_EQ(boxes[1].lineWidthPixels, 1.0F);
}

TEST_F(EditorWorkbenchProductPathTest, LocalLightRangesUsePrimaryAndDoNotDependOnEnabled) {
    const auto point = sceneWorld.CreateEntity().Unwrap();
    const auto spot = sceneWorld.CreateEntity().Unwrap();
    ASSERT_TRUE(
        world
            .AddComponent<scene::PointLight>(point, scene::PointLight{.range = 2, .enabled = false})
            .IsOk());
    ASSERT_TRUE(world.AddComponent<scene::SpotLight>(spot, scene::SpotLight{.range = 3}).IsOk());
    ASSERT_TRUE(sceneWorld.SetTransform(point, {.position = {1, 2, 0}, .scale = {2, 3, 4}}).IsOk());
    ASSERT_TRUE(sceneWorld.SetTransform(spot, {.position = {-1, 2, 0}}).IsOk());
    scene::ComputeWorldTransforms(world).OnUpdate();
    selectionToInstall = {*sceneWorld.GetSceneId(spot), *sceneWorld.GetSceneId(point)};
    RunFrame(true);
    ASSERT_EQ(preparedVolumeBounds.size(), 1U);
    const auto& pointRange = preparedVolumeBounds.front().segments;
    ASSERT_EQ(pointRange.size(), 192U);
    EXPECT_EQ(pointRange.front().start, (math::float3{3, 2, 0}));
    EXPECT_EQ(pointRange[63].end, pointRange.front().start);
    EXPECT_FLOAT_EQ(pointRange.front().visibleColor.w, .4F);
    EXPECT_FLOAT_EQ(pointRange.front().occludedColor.w, .1F);

    selectionToInstall = {*sceneWorld.GetSceneId(spot)};
    RunFrame(true);
    const auto& spotRange = preparedVolumeBounds.front().segments;
    ASSERT_EQ(spotRange.size(), 133U);
    EXPECT_EQ(spotRange.front().start, (math::float3{-1, 2, 0}));
    EXPECT_EQ(spotRange.front().end, (math::float3{-1, 2, 3}));
    EXPECT_NE(spotRange.back().visibleColor, spotRange.front().visibleColor);
    world.TryGetComponent<scene::SpotLight>(spot)->innerHalfAngle = 0;
    RunFrame(true);
    EXPECT_EQ(preparedVolumeBounds.front().segments.size(), 69U);
    world.TryGetComponent<scene::SpotLight>(spot)->range = 0;
    RunFrame(true);
    EXPECT_TRUE(preparedVolumeBounds.front().segments.empty());
}

TEST_F(EditorWorkbenchProductPathTest, QuickLightEnabledCommitsOneUndo) {
    const auto entity = sceneWorld.CreateEntity().Unwrap();
    ASSERT_TRUE(world.AddComponent<scene::RectangleLight>(entity).IsOk());
    auto* light = world.TryGetComponent<scene::RectangleLight>(entity);
    ASSERT_TRUE(light->enabled);
    selectionToInstall = {*sceneWorld.GetSceneId(entity)};
    RunFrame(true);
    RunFrame(true, "editor.scene.quick.enabled");
    ASSERT_TRUE(observedTarget);
    const auto rect = *observedTarget;
    Click({rect.min.x + rect.Width() * 0.5F, rect.min.y + rect.Height() * 0.5F});
    SettleInput();
    EXPECT_FALSE(light->enabled);
    HistoryShortcut(platform::KeyCode::Z);
    EXPECT_TRUE(light->enabled);
    EXPECT_FALSE(canUndo);
}

TEST_F(EditorWorkbenchProductPathTest, QuickLightDragRollsBackWhenTheBarBecomesTooNarrow) {
    const auto entity = sceneWorld.CreateEntity().Unwrap();
    ASSERT_TRUE(world.AddComponent<scene::RectangleLight>(entity).IsOk());
    ASSERT_TRUE(sceneWorld.SetName(entity, "Large rectangular emitter").IsOk());
    ASSERT_TRUE(workbench.Domain().SceneEdit().RequestTool(ToolId::Move).IsOk());
    const auto* light = world.TryGetComponent<scene::RectangleLight>(entity);
    const float initial = light->width;
    selectionToInstall = {*sceneWorld.GetSceneId(entity)};
    constexpr std::string_view field = "editor.scene.quick.width";
    RunFrame(true);
    RunFrame(true, field);
    ASSERT_TRUE(observedTarget);
    const auto rect = *observedTarget;
    const auto x = rect.min.x + rect.Width() * 0.5F;
    const auto y = rect.min.y + rect.Height() * 0.5F;
    const auto pointer = [&](platform::EventType type, float at) {
        platform::Event event;
        event.type = type;
        const platform::PointerEventPositionData pos{
            .local = {at, y}, .desktop = {at, y}, .hasLocal = true, .hasDesktop = true};
        if (type == platform::EventType::MouseMove) {
            event.data.mouseMove.position = pos;
        } else {
            event.data.mouseButton.button = static_cast<std::uint8_t>(platform::MouseButton::Left);
            event.data.mouseButton.position = pos;
        }
        Queue(event);
        RunFrame(true);
        RunFrame(true);
    };
    pointer(platform::EventType::MouseMove, x);
    pointer(platform::EventType::MouseButtonDown, x);
    pointer(platform::EventType::MouseMove, x + 24);
    ASSERT_GT(light->width, initial);
    auto placement = window->GetPlacement().Unwrap();
    placement.width = 800;
    ASSERT_TRUE(window->SetPlacement(placement).IsOk());
    RunFrame(true, field, false);
    EXPECT_FALSE(observedTarget);
    pointer(platform::EventType::MouseButtonUp, x + 24);
    EXPECT_FLOAT_EQ(light->width, initial);
    EXPECT_FALSE(canUndo);
}

TEST_F(EditorWorkbenchProductPathTest, QuickLightHidesForAmbiguousSelections) {
    const auto point = sceneWorld.CreateEntity().Unwrap();
    const auto empty = sceneWorld.CreateEntity().Unwrap();
    ASSERT_TRUE(world.AddComponent<scene::PointLight>(point).IsOk());
    constexpr std::string_view field = "editor.scene.quick.range";
    selectionToInstall = {*sceneWorld.GetSceneId(empty), *sceneWorld.GetSceneId(point)};
    RunFrame(true);
    RunFrame(true, field, false);
    EXPECT_FALSE(observedTarget);
    selectionToInstall = {*sceneWorld.GetSceneId(point)};
    RunFrame(true);
    RunFrame(true, field);
    ASSERT_TRUE(observedTarget);
    ASSERT_TRUE(world.AddComponent<scene::SpotLight>(point).IsOk());
    RunFrame(true, field, false);
    EXPECT_FALSE(observedTarget);
}

TEST_F(EditorWorkbenchProductPathTest, QuickLightFollowsTheLastToolRatherThanReservingFullWidth) {
    const auto entity = sceneWorld.CreateEntity().Unwrap();
    ASSERT_TRUE(world.AddComponent<scene::RectangleLight>(entity).IsOk());
    selectionToInstall = {*sceneWorld.GetSceneId(entity)};
    RunFrame(true);
    RunFrame(true, "editor.context.scene.lock");
    ASSERT_TRUE(observedTarget);
    const float selectEnd = observedTarget->max.x;
    RunFrame(true, "editor.scene.quick.enabled");
    ASSERT_TRUE(observedTarget);
    const float selectEnabled = observedTarget->min.x;

    ASSERT_TRUE(workbench.Domain().SceneEdit().RequestTool(ToolId::Move).IsOk());
    RunFrame(true, "editor.context.scene.lock");
    ASSERT_TRUE(observedTarget);
    const float moveEnd = observedTarget->max.x;
    RunFrame(true, "editor.scene.quick.enabled");
    ASSERT_TRUE(observedTarget);
    EXPECT_GT(moveEnd, selectEnd);
    EXPECT_FLOAT_EQ(observedTarget->min.x - moveEnd, selectEnabled - selectEnd);
}

TEST_F(EditorWorkbenchProductPathTest, QuickMeshVisibilityDoesNotHideTheSelection) {
    const auto entity = sceneWorld.CreateEntity().Unwrap();
    ASSERT_TRUE(world.AddComponent<scene::MeshRenderer>(entity).IsOk());
    const auto id = *sceneWorld.GetSceneId(entity);
    auto* mesh = world.TryGetComponent<scene::MeshRenderer>(entity);
    ASSERT_TRUE(mesh->visible);
    selectionToInstall = {id};
    RunFrame(true);
    RunFrame(true, "editor.scene.quick.visible");
    ASSERT_TRUE(observedTarget);
    const auto r = *observedTarget;
    Click({r.min.x + r.Width() * 0.5F, r.min.y + r.Height() * 0.5F});
    SettleInput();
    EXPECT_FALSE(mesh->visible);
    RunFrame(true, "editor.scene.quick.visible");
    EXPECT_TRUE(observedTarget);
    EXPECT_FALSE(workbench.Domain().SceneEdit().HiddenSceneIds().contains(id));
    HistoryShortcut(platform::KeyCode::Z);
    EXPECT_TRUE(mesh->visible);
    EXPECT_FALSE(canUndo);
}

TEST_F(EditorWorkbenchProductPathTest, QuickProbePriorityUsesIntegerEditing) {
    const auto entity = sceneWorld.CreateEntity().Unwrap();
    ASSERT_TRUE(world.AddComponent<scene::ReflectionProbe>(entity).IsOk());
    const auto* probe = world.TryGetComponent<scene::ReflectionProbe>(entity);
    const auto initialPriority = probe->priority;
    selectionToInstall = {*sceneWorld.GetSceneId(entity)};
    RunFrame(true);
    RunFrame(true, "editor.scene.quick.priority");
    ASSERT_TRUE(observedTarget);
    const auto r = *observedTarget;
    Click({r.min.x + r.Width() * 0.5F, r.min.y + r.Height() * 0.5F});
    SettleInput();
    Text("12");
    Key(platform::KeyCode::Return, true);
    Key(platform::KeyCode::Return, false);
    SettleInput();
    EXPECT_EQ(probe->priority, 12);
    HistoryShortcut(platform::KeyCode::Z);
    EXPECT_EQ(probe->priority, initialPriority);
    EXPECT_FALSE(canUndo);
}

TEST_F(EditorWorkbenchProductPathTest, QuickVolumeSpacingEditsDoNotBakeAndUndoOnce) {
    const auto entity = sceneWorld.CreateEntity().Unwrap();
    ASSERT_TRUE(world.AddComponent<scene::IrradianceVolume>(entity).IsOk());
    ASSERT_TRUE(sceneWorld.SetTransform(entity, {.scale = {20, 12, 8}}).IsOk());
    scene::ComputeWorldTransforms(world).OnUpdate();
    const auto* volume = world.TryGetComponent<scene::IrradianceVolume>(entity);
    const float initialSpacing = volume->spacing;
    selectionToInstall = {*sceneWorld.GetSceneId(entity)};
    RunFrame(true);
    RunFrame(true, "editor.scene.quick.spacing");
    ASSERT_TRUE(observedTarget);
    const auto rect = *observedTarget;
    Click({rect.min.x + rect.Width() * 0.5F, rect.min.y + rect.Height() * 0.5F});
    SettleInput();
    Text("1.25");
    Key(platform::KeyCode::Return, true);
    Key(platform::KeyCode::Return, false);
    SettleInput();
    EXPECT_FLOAT_EQ(volume->spacing, 1.25F);
    EXPECT_TRUE(volume->irradiance.IsNull());
    HistoryShortcut(platform::KeyCode::Z);
    EXPECT_FLOAT_EQ(volume->spacing, initialSpacing);
    EXPECT_FALSE(canUndo);
}

TEST_F(EditorWorkbenchProductPathTest, SelectedRectangleShowsItsUnscaledEmitterOutline) {
    const auto entity = sceneWorld.CreateEntity().Unwrap();
    auto added = world.AddComponent<scene::RectangleLight>(
        entity, scene::RectangleLight{.width = 2, .height = 1, .enabled = false});
    ASSERT_TRUE(added.IsOk());
    const auto rotation = math::Quat::FromEuler(0, math::kPi / 2, 0);
    ASSERT_TRUE(
        sceneWorld
            .SetTransform(entity, {.position = {1, 2, 3}, .rotation = rotation, .scale = {3, 4, 5}})
            .IsOk());
    scene::ComputeWorldTransforms(world).OnUpdate();
    RunFrame(true);
    ASSERT_EQ(preparedVolumeBounds.size(), 1U);
    EXPECT_TRUE(preparedVolumeBounds.front().segments.empty());

    selectionToInstall = {*sceneWorld.GetSceneId(entity)};
    const auto checkOutline = [&](float halfWidth, float halfHeight) {
        RunFrame(true);
        const auto& edges = preparedVolumeBounds.front().segments;
        ASSERT_EQ(edges.size(), 4U);
        const std::array corners{
            math::float3{1, 2 - halfHeight, 3 + halfWidth},
            math::float3{1, 2 - halfHeight, 3 - halfWidth},
            math::float3{1, 2 + halfHeight, 3 - halfWidth},
            math::float3{1, 2 + halfHeight, 3 + halfWidth},
        };
        for (std::size_t i = 0; i < edges.size(); ++i) {
            EXPECT_NEAR(math::Distance(edges[i].start, corners[i]), 0, 1e-5F);
            EXPECT_EQ(edges[i].end, edges[(i + 1) % edges.size()].start);
        }
    };
    checkOutline(1, .5F);
    auto* light = world.TryGetComponent<scene::RectangleLight>(entity);
    ASSERT_NE(light, nullptr);
    std::swap(light->width, light->height);
    checkOutline(.5F, 1);
    workbench.Domain().Viewport().SetIconsVisible(0, false);
    RunFrame(true);
    EXPECT_TRUE(preparedVolumeBounds.front().segments.empty());
    workbench.Domain().Viewport().SetIconsVisible(0, true);
    light->width = 0;
    RunFrame(true);
    EXPECT_TRUE(preparedVolumeBounds.front().segments.empty());
}

class LocalLightGizmoTest : public EditorWorkbenchProductPathTest,
                            public ::testing::WithParamInterface<editor_documents::LocalLightKind> {
};

TEST_P(LocalLightGizmoTest, DragCancelsOnEscapeAndCommitsOnRelease) {
    viewportTextureAvailable = true;
    const auto entity = sceneWorld.CreateEntity().Unwrap();
    ASSERT_TRUE(sceneWorld.SetTransform(entity, {}).IsOk());
    if (GetParam() == editor_documents::LocalLightKind::Rectangle) {
        ASSERT_TRUE(world.AddComponent<scene::RectangleLight>(entity).IsOk());
    } else {
        ASSERT_TRUE(world.AddComponent<scene::PointLight>(entity).IsOk());
    }
    const auto id = *sceneWorld.GetSceneId(entity);
    scene::ComputeWorldTransforms(world).OnUpdate();
    auto camera = workbench.Domain().Viewport().ActiveCamera();
    camera.position = {0, 0, 4};
    camera.yawRadians = camera.pitchRadians = 0;
    ASSERT_TRUE(workbench.Domain().Viewport().SetCamera(0, camera).IsOk());
    RunFrame(true);
    const auto& pane = workbench.Domain().Viewport().Pane(0);
    ASSERT_TRUE(pane);
    const auto viewport = pane->geometry.imageRect;
    const dgui::Vec2 center{(viewport.min.x + viewport.max.x) * .5F,
                            (viewport.min.y + viewport.max.y) * .5F};
    Click(center);
    SettleInput();
    ASSERT_EQ(workbench.SnapshotSelectedSceneEntities().Unwrap(),
              (std::vector<core::SceneEntityId>{id}));
    Key(platform::KeyCode::W, true);
    Key(platform::KeyCode::W, false);
    SettleInput();
    ASSERT_EQ(activeToolName, "translate");
    const auto sendPointer = [&](platform::EventType type, float x) {
        platform::Event event;
        event.type = type;
        const platform::PointerEventPositionData pos{
            .local = {x, center.y}, .desktop = {x, center.y}, .hasLocal = true, .hasDesktop = true};
        if (type == platform::EventType::MouseMove) {
            event.data.mouseMove.position = pos;
        } else {
            event.data.mouseButton.button = static_cast<std::uint8_t>(platform::MouseButton::Left);
            event.data.mouseButton.position = pos;
        }
        Queue(event);
        RunFrame(true);
        RunFrame(true);
    };
    const auto& tools = workbench.Domain().Tools();
    float grip = center.x + 30;
    for (; grip <= center.x + 100; grip += 5) {
        sendPointer(platform::EventType::MouseMove, grip);
        if (tools.ViewportGizmoClaim().hovered)
            break;
    }
    ASSERT_TRUE(tools.ViewportGizmoClaim().hovered);
    sendPointer(platform::EventType::MouseButtonDown, grip);
    sendPointer(platform::EventType::MouseMove, grip + 49);
    const auto* pose = world.TryGetComponent<scene::Transform>(entity);
    ASSERT_NE(pose, nullptr);
    ASSERT_GT(std::abs(pose->position.x), 0.01F);
    ASSERT_TRUE(workbench.Domain().SceneEdit().HasActiveInteraction());
    Key(platform::KeyCode::Escape, true);
    Key(platform::KeyCode::Escape, false);
    SettleInput();
    EXPECT_EQ(pose->position, (math::float3{}));
    EXPECT_FALSE(workbench.Domain().SceneEdit().HasActiveInteraction());
    sendPointer(platform::EventType::MouseButtonUp, grip + 49);
    EXPECT_EQ(pose->position, (math::float3{}));
    EXPECT_FALSE(canUndo);
    sendPointer(platform::EventType::MouseMove, grip);
    sendPointer(platform::EventType::MouseButtonDown, grip);
    sendPointer(platform::EventType::MouseMove, grip + 49);
    sendPointer(platform::EventType::MouseButtonUp, grip + 49);
    ASSERT_GT(std::abs(pose->position.x), .01F);
    EXPECT_TRUE(canUndo);
    EXPECT_FALSE(workbench.Domain().SceneEdit().HasActiveInteraction());
}

INSTANTIATE_TEST_SUITE_P(LocalLights, LocalLightGizmoTest,
                         ::testing::Values(editor_documents::LocalLightKind::Point,
                                           editor_documents::LocalLightKind::Rectangle));

TEST_F(EditorWorkbenchProductPathTest, HierarchyTextEditingSuppressesSceneClipboardActions) {
    const auto entity = BeginHierarchyRename();
    SettleInput();
    ASSERT_NE(GImGui->InputTextState.ID, 0U);
    for (const auto key :
         {platform::KeyCode::C, platform::KeyCode::V, platform::KeyCode::X, platform::KeyCode::D}) {
        HistoryShortcut(key);
        EXPECT_EQ(sceneWorld.EntityCount(), 1U);
        EXPECT_EQ(sceneWorld.GetName(entity), "Original");
        EXPECT_FALSE(canUndo);
    }
    Key(platform::KeyCode::Escape, true);
    Key(platform::KeyCode::Escape, false);
    SettleInput();
}

TEST_F(EditorWorkbenchProductPathTest, RightClickDeadZonePreservesCameraYawAndPitch) {
    RunFrame(true);
    const auto before = std::get<render_runtime::ViewExternalCamera>(preparedViews[0].camera).view;
    Navigate(true);
    SettleInput();
    platform::Event motion;
    motion.type = platform::EventType::MouseMove;
    motion.data.mouseMove.dx = 1.8F;
    motion.data.mouseMove.dy = 2.4F; // Length is 3 logical px.
    Queue(motion);
    SettleInput();
    Navigate(false);
    SettleInput();
    const auto after = std::get<render_runtime::ViewExternalCamera>(preparedViews[0].camera).view;
    for (const auto& camera : {before, after}) {
        // Recover yaw/pitch from the public camera view; the default camera faces -Z.
        const auto inverse = camera.viewMatrix.TryInverse().Unwrap();
        EXPECT_NEAR(std::atan2(inverse.m[0][2], inverse.m[2][2]), 0.0F, 1.0e-6F);
        EXPECT_NEAR(std::asin(-inverse.m[1][2]), 0.0F, 1.0e-6F);
    }
}

TEST_F(EditorWorkbenchProductPathTest, HierarchyF2DefersQueuedTextAndCommitsUndoableTrimmedName) {
    const auto entity = BeginHierarchyRename();
    Text("  Lamp  ");
    SettleInput();
    ASSERT_NE(GImGui->ActiveId, 0U);
    EXPECT_EQ(GImGui->InputTextState.ID, GImGui->ActiveId);
    EXPECT_EQ(sceneWorld.GetName(entity), "Original");
    Key(platform::KeyCode::Return, true);
    Key(platform::KeyCode::Return, false);
    SettleInput();
    EXPECT_EQ(sceneWorld.GetName(entity), "Lamp");
    HistoryShortcut(platform::KeyCode::Z);
    EXPECT_EQ(sceneWorld.GetName(entity), "Original");
    HistoryShortcut(platform::KeyCode::Y);
    EXPECT_EQ(sceneWorld.GetName(entity), "Lamp");
}

class HierarchyNativeNoChangeTest
    : public EditorWorkbenchProductPathTest,
      public ::testing::WithParamInterface<std::pair<std::string, bool>> {};
TEST_P(HierarchyNativeNoChangeTest, NativeFinishDoesNotRenameOrCreateUndoStep) {
    const auto entity = BeginHierarchyRename();
    const auto& [draft, cancel] = GetParam();
    Text(draft);
    SettleInput();
    const auto finish = cancel ? platform::KeyCode::Escape : platform::KeyCode::Return;
    Key(finish, true);
    Key(finish, false);
    SettleInput();
    EXPECT_EQ(sceneWorld.GetName(entity), "Original");
    EXPECT_FALSE(canUndo);
}
INSTANTIATE_TEST_SUITE_P(Drafts, HierarchyNativeNoChangeTest,
                         ::testing::Values(std::pair<std::string, bool>{"Changed", true},
                                           std::pair<std::string, bool>{"   ", false},
                                           std::pair<std::string, bool>{"Original", false}));

TEST_F(EditorWorkbenchProductPathTest, OutlineSnapshotContainsWholeSelection) {
    RunFrame(true);
    const auto a = sceneWorld.CreateEntity().Unwrap();
    const auto b = sceneWorld.CreateEntity().Unwrap();
    selectionToInstall = {*sceneWorld.GetSceneId(a), *sceneWorld.GetSceneId(b)};
    RunFrame(true);
    const auto selected = workbench.SnapshotSelectedSceneEntities();
    ASSERT_TRUE(selected.IsOk());
    EXPECT_EQ(selected.Unwrap(), (std::vector<core::SceneEntityId>{*sceneWorld.GetSceneId(a),
                                                                   *sceneWorld.GetSceneId(b)}));
}

TEST_F(EditorWorkbenchProductPathTest, HideShortcutPublishesHiddenIdentityForRenderRequest) {
    RunFrame(true);
    const auto viewport = ContentRect("editor.viewport");
    ASSERT_GT(viewport.Width(), 0);
    Click({viewport.min.x + 20, viewport.min.y + 35});
    SettleInput();
    const auto entity = sceneWorld.CreateEntity().Unwrap();
    const auto id = *sceneWorld.GetSceneId(entity);
    selectionToInstall = {id};
    RunFrame(true);
    Key(platform::KeyCode::H, true);
    Key(platform::KeyCode::H, false);
    SettleInput();
    const auto hidden = workbench.SnapshotHiddenSceneEntities();
    ASSERT_TRUE(hidden.IsOk());
    EXPECT_EQ(hidden.Unwrap(), (std::vector<core::SceneEntityId>{id}));
    const auto selected = workbench.SnapshotSelectedSceneEntities();
    ASSERT_TRUE(selected.IsOk());
    EXPECT_TRUE(selected.Unwrap().empty());
}

TEST_F(EditorWorkbenchProductPathTest, DeleteAndPaneClickReachOnlyTheOriginalDomainInSourceOrder) {
    for (const bool clickFirst : {false, true}) {
        SCOPED_TRACE(clickFirst);
        RunFrame(true);
        const auto browser = ContentRect("scene.asset_browser");
        ASSERT_GT(browser.Width(), 0);
        Click({browser.min.x + 300, browser.min.y + 100});
        for (int i = 0; i < 6; ++i)
            RunFrame(true);
        const auto viewport = ContentRect("editor.viewport");
        ASSERT_GT(viewport.Width(), 0);
        Click({viewport.min.x + 20, viewport.min.y + 35});
        for (int i = 0; i < 6; ++i)
            RunFrame(true);
        const auto selected = workbench.SnapshotSelectedSceneEntities();
        ASSERT_TRUE(selected.IsOk());
        // Install a scene selection through the public services, independently of Pane focus.
        const auto entity = sceneWorld.CreateEntity().Unwrap();
        ASSERT_TRUE(sceneWorld.SetName(entity, "Input Cube").IsOk());
        const auto id = *sceneWorld.GetSceneId(entity);
        selectionToInstall = {id};
        RunFrame(true);
        RunFrame(true);
        const auto assets = ContentRect("scene.asset_browser");
        ASSERT_GT(assets.Width(), 0);
        platform::Event key;
        key.type = platform::EventType::KeyDown;
        key.data.key.key = static_cast<int>(platform::KeyCode::Delete);
        if (clickFirst)
            Click({assets.max.x - 10, assets.max.y - 10});
        Queue(key);
        key.type = platform::EventType::KeyUp;
        Queue(key);
        if (!clickFirst)
            Click({assets.max.x - 10, assets.max.y - 10});
        for (int i = 0; i < 12; ++i)
            RunFrame(true);
        EXPECT_EQ(sceneWorld.FindBySceneId(id).has_value(), clickFirst);
        if (clickFirst) {
            EXPECT_FALSE(GImGui->OpenPopupStack.empty());
            key.type = platform::EventType::KeyDown;
            key.data.key.key = static_cast<int>(platform::KeyCode::Escape);
            Queue(key);
            key.type = platform::EventType::KeyUp;
            Queue(key);
            for (int i = 0; i < 6; ++i)
                RunFrame(true);
            EXPECT_TRUE(GImGui->OpenPopupStack.empty());
            EXPECT_TRUE(sceneWorld.FindBySceneId(id));
            EXPECT_TRUE(std::filesystem::is_directory(project.contentRoot / "Meshes"));
            key.type = platform::EventType::KeyDown;
            key.data.key.key = static_cast<int>(platform::KeyCode::Delete);
            Queue(key);
            key.type = platform::EventType::KeyUp;
            Queue(key);
            for (int i = 0; i < 6; ++i)
                RunFrame(true);
            ASSERT_FALSE(GImGui->OpenPopupStack.empty());
            key.type = platform::EventType::KeyDown;
            key.data.key.key = static_cast<int>(platform::KeyCode::Return);
            Queue(key);
            key.type = platform::EventType::KeyUp;
            Queue(key);
            for (int i = 0; i < 8; ++i)
                RunFrame(true);
            // This destructive dialog requires its explicit Delete button. Enter stays in
            // the popup and must not open the folder or affect the scene underneath it.
            ASSERT_FALSE(GImGui->OpenPopupStack.empty());
            EXPECT_TRUE(std::filesystem::is_directory(project.contentRoot / "Meshes"));
            EXPECT_TRUE(sceneWorld.FindBySceneId(id));
            const auto* popup = GImGui->OpenPopupStack.back().Window;
            ASSERT_NE(popup, nullptr);
            Click({popup->Pos.x + popup->Size.x - 64, popup->Pos.y + popup->Size.y - 30});
            for (int i = 0; i < 8; ++i)
                RunFrame(true);
            EXPECT_FALSE(std::filesystem::exists(project.contentRoot / "Meshes"));
            EXPECT_TRUE(sceneWorld.FindBySceneId(id));
        } else {
            EXPECT_TRUE(std::filesystem::is_directory(project.contentRoot / "Meshes"));
        }
    }
}

TEST_F(EditorWorkbenchProductPathTest, NativeDeleteAndUndoRestoreTheEntireSelection) {
    RunFrame(true);
    const auto viewport = ContentRect("editor.viewport");
    ASSERT_GT(viewport.Width(), 0);
    Click({viewport.min.x + 20, viewport.min.y + 35});
    SettleInput();
    const auto a = sceneWorld.CreateEntity().Unwrap();
    const auto b = sceneWorld.CreateEntity().Unwrap();
    const auto aId = *sceneWorld.GetSceneId(a);
    const auto bId = *sceneWorld.GetSceneId(b);
    selectionToInstall = {aId, bId};
    RunFrame(true);
    RunFrame(true);
    Key(platform::KeyCode::Delete, true);
    Key(platform::KeyCode::Delete, false);
    SettleInput();
    ASSERT_EQ(sceneWorld.EntityCount(), 0U);
    EXPECT_FALSE(sceneWorld.FindBySceneId(aId).has_value());
    EXPECT_FALSE(sceneWorld.FindBySceneId(bId).has_value());
    platform::Event undo;
    undo.type = platform::EventType::KeyDown;
    undo.data.key.key = static_cast<int>(platform::KeyCode::Z);
    undo.data.key.modifiers = platform::KeyModifierFlags{} | platform::KeyModifier::Ctrl;
    Queue(undo);
    undo.type = platform::EventType::KeyUp;
    Queue(undo);
    SettleInput();
    EXPECT_EQ(sceneWorld.EntityCount(), 2U);
    EXPECT_TRUE(sceneWorld.FindBySceneId(aId).has_value());
    EXPECT_TRUE(sceneWorld.FindBySceneId(bId).has_value());
}

TEST_F(EditorWorkbenchProductPathTest, KeepsOneWorkspaceAcrossUiRuntimeResetAndFrameAbort) {
    RunFrame(true);
    dguiRuntime.Reset();
    ASSERT_TRUE(workbench.LoadWorkspaceIfNeeded(*window, kTestPaneTabHeight).IsOk());
    RunFrame(false);
    EXPECT_TRUE(workbench.UiScale().IsOk());
}

TEST_F(EditorWorkbenchProductPathTest, UnchangedViewportDoesNotWriteWorkspaceOnShutdown) {
    RunFrame(true);
    RunFrame(true);
    const auto resolved = ResolveUserProjectWorkspacePath(project.id);
    ASSERT_TRUE(resolved.IsOk());
    const auto path = resolved.Unwrap();
    ASSERT_FALSE(std::filesystem::exists(path));
    workbench.Shutdown(engine, WorkbenchShutdownPolicy::PersistUserState);
    workbenchInitialized = false;
    EXPECT_FALSE(std::filesystem::exists(path));
}

struct WheelBatchCase {
    bool crossView;
    bool captured;
    int firstSteps;
    int secondSteps;
};

class EditorViewportWheelBatch : public EditorWorkbenchProductPathTest,
                                 public ::testing::WithParamInterface<WheelBatchCase> {};

TEST_P(EditorViewportWheelBatch, NativeBatchPreservesEachWheelTargetAndCapture) {
    viewportTextureAvailable = true;
    RunFrame(true);
    const auto clickTarget = [&](std::string_view id) {
        RunFrame(true, id);
        ASSERT_TRUE(observedTarget);
        Click({(observedTarget->min.x + observedTarget->max.x) * 0.5F,
               (observedTarget->min.y + observedTarget->max.y) * 0.5F});
        SettleInput();
    };
    clickTarget("editor.scene_viewport.layout");
    clickTarget("editor.scene_viewport.layout.popup.option.TwoColumns");
    clickTarget("editor.scene_viewport.projection.0");
    clickTarget("editor.scene_viewport.projection.0.popup.option.Top");
    clickTarget("editor.scene_viewport.projection.1");
    clickTarget("editor.scene_viewport.projection.1.popup.option.Front");
    ASSERT_FALSE(HasFatalFailure());
    const auto viewport = ContentRect("editor.viewport");
    const dgui::Vec2 a{viewport.min.x + viewport.Width() * 0.25F,
                       viewport.min.y + viewport.Height() * 0.5F};
    const dgui::Vec2 b{viewport.min.x + viewport.Width() * 0.75F, a.y};
    if (GetParam().captured) {
        platform::Event press;
        press.type = platform::EventType::MouseButtonDown;
        press.data.mouseButton.button = static_cast<std::uint8_t>(platform::MouseButton::Right);
        press.data.mouseButton.position = {
            .local = {a.x, a.y}, .desktop = {a.x, a.y}, .hasLocal = true, .hasDesktop = true};
        Queue(press);
        RunFrame(true);
    }
    const auto heights = [&]() {
        const auto& views = preparedViews;
        EXPECT_EQ(views.size(), 2U);
        return std::array{
            2.0F / std::abs(std::get<render_runtime::ViewExternalCamera>(views[0].camera)
                                .view.projectionMatrix.m[1][1]),
            2.0F / std::abs(std::get<render_runtime::ViewExternalCamera>(views[1].camera)
                                .view.projectionMatrix.m[1][1])};
    };
    const auto before = heights();
    platform::Event wheel;
    wheel.type = platform::EventType::MouseWheel;
    wheel.data.mouseWheel.dy = 1;
    wheel.data.mouseWheel.position = {
        .local = {a.x, a.y}, .desktop = {a.x, a.y}, .hasLocal = true, .hasDesktop = true};
    Queue(wheel);
    if (GetParam().crossView) {
        platform::Event move;
        move.type = platform::EventType::MouseMove;
        move.data.mouseMove.position = {
            .local = {b.x, b.y}, .desktop = {b.x, b.y}, .hasLocal = true, .hasDesktop = true};
        Queue(move);
        wheel.data.mouseWheel.position = move.data.mouseMove.position;
    }
    Queue(wheel);
    // TakeInputBatch keeps Wheel/Move/Wheel together; no intervening click boundary.
    RunFrame(true);
    const auto after = heights();
    const float factor = settings.Settings().viewportCamera.speedAdjustFactor;
    EXPECT_NEAR(after[0], before[0] * std::pow(factor, -GetParam().firstSteps), 0.0001F);
    EXPECT_NEAR(after[1], before[1] * std::pow(factor, -GetParam().secondSteps), 0.0001F);
}

INSTANTIATE_TEST_SUITE_P(ViewTargets, EditorViewportWheelBatch,
                         ::testing::Values(WheelBatchCase{true, false, 1, 1},
                                           WheelBatchCase{false, false, 2, 0},
                                           WheelBatchCase{true, true, 2, 0}));

TEST_F(EditorWorkbenchProductPathTest, SplitterWheelAndRightPressCannotNavigateOrOpenContext) {
    viewportTextureAvailable = true;
    RunFrame(true);
    const auto clickTarget = [&](std::string_view id) {
        RunFrame(true, id);
        ASSERT_TRUE(observedTarget);
        Click({(observedTarget->min.x + observedTarget->max.x) * 0.5F,
               (observedTarget->min.y + observedTarget->max.y) * 0.5F});
        SettleInput();
    };
    clickTarget("editor.scene_viewport.layout");
    clickTarget("editor.scene_viewport.layout.popup.option.TwoColumns");
    const auto viewport = ContentRect("editor.viewport");
    const dgui::Vec2 divider{(viewport.min.x + viewport.max.x) * 0.5F,
                             viewport.min.y + viewport.Height() * 0.6F};
    const auto before = preparedViews;
    platform::Event event;
    event.type = platform::EventType::MouseWheel;
    event.data.mouseWheel.dy = 2;
    event.data.mouseWheel.position = {.local = {divider.x, divider.y},
                                      .desktop = {divider.x, divider.y},
                                      .hasLocal = true,
                                      .hasDesktop = true};
    Queue(event);
    RunFrame(true);
    event.type = platform::EventType::MouseButtonDown;
    event.data.mouseButton.button = static_cast<std::uint8_t>(platform::MouseButton::Right);
    event.data.mouseButton.position = {.local = {divider.x, divider.y},
                                       .desktop = {divider.x, divider.y},
                                       .hasLocal = true,
                                       .hasDesktop = true};
    Queue(event);
    RunFrame(true);
    Key(platform::KeyCode::W, true);
    RunFrame(true);
    Key(platform::KeyCode::W, false);
    event.type = platform::EventType::MouseButtonUp;
    Queue(event);
    SettleInput();
    const auto after = preparedViews;
    ASSERT_EQ(after.size(), before.size());
    for (std::size_t slot = 0; slot < after.size(); ++slot)
        EXPECT_EQ(
            std::get<render_runtime::ViewExternalCamera>(after[slot].camera).view.cameraPosition,
            std::get<render_runtime::ViewExternalCamera>(before[slot].camera).view.cameraPosition);
    EXPECT_TRUE(GImGui->OpenPopupStack.empty());
}

TEST_F(EditorWorkbenchProductPathTest, SplitterReleaseAndCancellationRestoreSceneInput) {
    viewportTextureAvailable = true;
    RunFrame(true);
    const auto clickTarget = [&](std::string_view id) {
        RunFrame(true, id);
        ASSERT_TRUE(observedTarget);
        Click({(observedTarget->min.x + observedTarget->max.x) * 0.5F,
               (observedTarget->min.y + observedTarget->max.y) * 0.5F});
        SettleInput();
    };
    clickTarget("editor.scene_viewport.layout");
    clickTarget("editor.scene_viewport.layout.popup.option.TwoColumns");
    const auto viewport = ContentRect("editor.viewport");
    const dgui::Vec2 divider{(viewport.min.x + viewport.max.x) * 0.5F,
                             viewport.min.y + viewport.Height() * 0.6F};
    platform::Event move;
    move.type = platform::EventType::MouseMove;
    move.data.mouseMove.position = {.local = {divider.x, divider.y},
                                    .desktop = {divider.x, divider.y},
                                    .hasLocal = true,
                                    .hasDesktop = true};
    const auto press = [&](bool down) {
        platform::Event event;
        event.type =
            down ? platform::EventType::MouseButtonDown : platform::EventType::MouseButtonUp;
        event.data.mouseButton.button = static_cast<std::uint8_t>(platform::MouseButton::Left);
        event.data.mouseButton.position = move.data.mouseMove.position;
        Queue(event);
        RunFrame(true);
    };
    Queue(move);
    RunFrame(true);
    press(true);
    press(false);

    // Start navigation immediately, before another Draw can replace the release-frame geometry.
    const auto before = CameraPosition();
    Navigate(true);
    Key(platform::KeyCode::W, true);
    RunFrame(true);
    RunFrame(true);
    EXPECT_NE(CameraPosition(), before);
    Navigate(false);
    Key(platform::KeyCode::W, false);
    SettleInput();

    // Start a fresh press after the native double-click interval.
    SettleInput();
    Queue(move);
    RunFrame(true);
    press(true);
    ASSERT_EQ(GImGui->MouseCursor, ImGuiMouseCursor_ResizeEW);
    Key(platform::KeyCode::Escape, true);
    RunFrame(true);
    Key(platform::KeyCode::Escape, false);
    RunFrame(true);
    move.data.mouseMove.position = {.local = {viewport.min.x + 40, viewport.min.y + 100},
                                    .desktop = {viewport.min.x + 40, viewport.min.y + 100},
                                    .hasLocal = true,
                                    .hasDesktop = true};
    Queue(move);
    RunFrame(true);
    ASSERT_EQ(GImGui->IO.MousePos.x, move.data.mouseMove.position.local.x);
    ASSERT_EQ(GImGui->IO.MousePos.y, move.data.mouseMove.position.local.y);
    EXPECT_EQ(GImGui->MouseCursor, ImGuiMouseCursor_Arrow);
    press(false);
    SettleInput();
}

TEST_F(EditorWorkbenchProductPathTest,
       ChangedViewportIsSavedAndReloadRespectsSchemaWithoutRewrite) {
    RunFrame(true);
    const auto before = CameraPosition();
    Navigate(true);
    Key(platform::KeyCode::W, true);
    RunFrame(true);
    RunFrame(true);
    Navigate(false);
    Key(platform::KeyCode::W, false);
    SettleInput();
    const auto changed = CameraPosition();
    ASSERT_NE(changed, before);

    const auto path = ResolveUserProjectWorkspacePath(project.id).Unwrap();
    ASSERT_FALSE(std::filesystem::exists(path));
    workbench.Shutdown(engine, WorkbenchShutdownPolicy::PersistUserState);
    workbenchInitialized = false;
    ASSERT_TRUE(std::filesystem::is_regular_file(path));

    ScenePaneFrameContext frameContext;
    PaneRegistry registry;
    ASSERT_TRUE(RegisterScenePanes(registry, frameContext).IsOk());
    auto frozen = registry.Freeze().Unwrap();
    const auto layout = ResolveProductLayout(1280, 720, duct::test::MakeLayoutScale()).Unwrap();
    auto saved =
        workspace::Load(path, {.paneRegistry = frozen,
                               .workspaceRect = layout.workspace,
                               .viewportSizeContract = layout.viewportSizeContract,
                               .splitterThickness = layout.workspaceMetrics.splitterThickness,
                               .paneTabHeight = kTestPaneTabHeight,
                               .uiScale = duct::test::MakeLayoutScale()});
    ASSERT_TRUE(saved.IsOk()) << saved.GetError().Message();
    EXPECT_EQ(saved.Unwrap().viewport.cameras[0].position, changed);

    // A sentinel timestamp detects atomic replacement without sleeps or clock-resolution guesses.
    const auto sentinel = std::filesystem::last_write_time(path) - std::chrono::hours(24);
    std::filesystem::last_write_time(path, sentinel);
    ASSERT_EQ(std::filesystem::last_write_time(path), sentinel);
    Workbench reopened;
    ASSERT_TRUE(reopened.Initialize(engine, {.settings = &settings}).IsOk());
    ASSERT_TRUE(reopened.LoadWorkspaceIfNeeded(*window, kTestPaneTabHeight).IsOk());
    auto restored = PrepareViews(reopened);
    ASSERT_TRUE(restored.IsOk());
    EXPECT_EQ(std::get<render_runtime::ViewExternalCamera>(restored.Unwrap()[0].camera)
                  .view.cameraPosition,
              changed);
    reopened.Shutdown(engine, WorkbenchShutdownPolicy::PersistUserState);
    EXPECT_EQ(std::filesystem::last_write_time(path), sentinel);

    // A current-schema file without explicit focus must take the product's default-load path.
    auto missingFocus = workspace::Encode(saved.Unwrap(), frozen).Unwrap();
    const auto focusField = missingFocus.find("\"focusDistance\"");
    ASSERT_NE(focusField, std::string::npos);
    const auto fieldBegin = missingFocus.rfind(',', focusField);
    const auto fieldEnd = missingFocus.find('\n', focusField);
    ASSERT_NE(fieldBegin, std::string::npos);
    ASSERT_NE(fieldEnd, std::string::npos);
    missingFocus.erase(fieldBegin, fieldEnd - fieldBegin);
    {
        std::ofstream file(path, std::ios::trunc);
        file << missingFocus;
        ASSERT_TRUE(file.good());
    }
    Workbench defaulted;
    ASSERT_TRUE(defaulted.Initialize(engine, {.settings = &settings}).IsOk());
    ASSERT_TRUE(defaulted.LoadWorkspaceIfNeeded(*window, kTestPaneTabHeight).IsOk());
    const auto defaultViews = PrepareViews(defaulted);
    ASSERT_TRUE(defaultViews.IsOk());
    ASSERT_EQ(defaultViews.Unwrap().size(), 1U);
    EXPECT_EQ(std::get<render_runtime::ViewExternalCamera>(defaultViews.Unwrap()[0].camera)
                  .view.cameraPosition,
              ViewportCameraState{}.position);
    defaulted.Shutdown(engine, WorkbenchShutdownPolicy::PersistUserState);
    std::ifstream retained(path);
    EXPECT_EQ((std::string{std::istreambuf_iterator<char>(retained), {}}), missingFocus);
    retained.close();
    std::filesystem::remove(path);
    std::filesystem::remove(path.parent_path());
}

TEST_F(EditorWorkbenchProductPathTest, FocusLossCancelsTabGhostAndDoesNotReplayTheDrag) {
    RunFrame(true);
    dgui::Rect tab;
    for (const auto& observation : dguiRuntime.InputObservations()) {
        if (observation.scope == "scene.asset_browser" &&
            (tab.Width() == 0 || observation.rect.Height() < tab.Height()))
            tab = observation.rect;
    }
    ASSERT_GT(tab.Width(), 0);
    platform::Event down;
    down.type = platform::EventType::MouseButtonDown;
    down.data.mouseButton.button = static_cast<std::uint8_t>(platform::MouseButton::Left);
    down.data.mouseButton.position = {.local = {tab.min.x + 10, tab.min.y + 5},
                                      .desktop = {tab.min.x + 10, tab.min.y + 5},
                                      .hasLocal = true,
                                      .hasDesktop = true};
    Queue(down);
    RunFrame(true);
    platform::Event move;
    move.type = platform::EventType::MouseMove;
    move.data.mouseMove.position = {.local = {tab.min.x + 100, tab.min.y - 60},
                                    .desktop = {tab.min.x + 100, tab.min.y - 60},
                                    .hasLocal = true,
                                    .hasDesktop = true};
    Queue(move);
    RunFrame(true);
    RunFrame(true);
    const auto ghostActive = [] {
        for (const auto* nativeWindow : GImGui->Windows) {
            if (nativeWindow->Active &&
                std::string_view(nativeWindow->Name).starts_with("Pointer Preview"))
                return true;
        }
        return false;
    };
    ASSERT_TRUE(ghostActive());
    platform::Event focus;
    focus.type = platform::EventType::WindowFocus;
    focus.data.windowFocus.gained = false;
    Queue(focus);
    RunFrame(true);
    EXPECT_FALSE(ghostActive());
    EXPECT_FALSE(ImGui::IsMousePosValid());
    focus.data.windowFocus.gained = true;
    Queue(focus);
    Queue(move);
    RunFrame(true);
    RunFrame(true);
    EXPECT_FALSE(ghostActive());
}

TEST_F(EditorWorkbenchProductPathTest, PaneTabFocusBeforeDeleteRoutesToTheFolderSelection) {
    RunFrame(true);
    const auto browser = ContentRect("scene.asset_browser");
    ASSERT_GT(browser.Width(), 0);
    Click({browser.min.x + 300, browser.min.y + 100});
    for (int i = 0; i < 6; ++i)
        RunFrame(true);
    const auto viewport = ContentRect("editor.viewport");
    Click({viewport.min.x + 20, viewport.min.y + 35});
    for (int i = 0; i < 6; ++i)
        RunFrame(true);
    const auto entity = sceneWorld.CreateEntity().Unwrap();
    const auto id = *sceneWorld.GetSceneId(entity);
    selectionToInstall = {id};
    RunFrame(true);
    RunFrame(true);
    dgui::Rect tab;
    for (const auto& observation : dguiRuntime.InputObservations()) {
        if (observation.scope == "scene.asset_browser" &&
            (tab.Width() == 0 || observation.rect.Height() < tab.Height()))
            tab = observation.rect;
    }
    ASSERT_GT(tab.Width(), 0);
    Click({tab.min.x + 10, tab.min.y + 5});
    platform::Event key;
    key.type = platform::EventType::KeyDown;
    key.data.key.key = static_cast<int>(platform::KeyCode::Delete);
    Queue(key);
    key.type = platform::EventType::KeyUp;
    Queue(key);
    for (int i = 0; i < 12; ++i)
        RunFrame(true);
    EXPECT_TRUE(sceneWorld.FindBySceneId(id));
    EXPECT_FALSE(GImGui->OpenPopupStack.empty());
    EXPECT_TRUE(std::filesystem::is_directory(project.contentRoot / "Meshes"));
}

TEST_F(EditorWorkbenchProductPathTest, FolderRenameTakesQueuedDeleteBeforeOtherDomainActions) {
    RunFrame(true);
    const auto browser = ContentRect("scene.asset_browser");
    ASSERT_GT(browser.Width(), 0);
    Click({browser.min.x + 300, browser.min.y + 100});
    for (int i = 0; i < 6; ++i)
        RunFrame(true);
    platform::Event key;
    key.type = platform::EventType::KeyDown;
    key.data.key.key = static_cast<int>(platform::KeyCode::F2);
    Queue(key);
    key.type = platform::EventType::KeyUp;
    Queue(key);
    key.type = platform::EventType::KeyDown;
    key.data.key.key = static_cast<int>(platform::KeyCode::Delete);
    Queue(key);
    key.type = platform::EventType::KeyUp;
    Queue(key);
    for (int i = 0; i < 5; ++i)
        RunFrame(true);
    EXPECT_TRUE(GImGui->OpenPopupStack.empty());
    ASSERT_NE(GImGui->ActiveId, 0U);
    EXPECT_EQ(GImGui->InputTextState.ID, GImGui->ActiveId);
    EXPECT_EQ(GImGui->InputTextState.TextLen, 0);
    EXPECT_TRUE(std::filesystem::is_directory(project.contentRoot / "Meshes"));
}

TEST_F(EditorWorkbenchProductPathTest, NavigationStartWaitsForPriorNativeInputBoundary) {
    RunFrame(true);
    const auto browser = ContentRect("scene.asset_browser");
    const auto viewport = ContentRect("editor.viewport");
    ASSERT_GT(browser.Width(), 0);
    ASSERT_GT(viewport.Width(), 0);
    // The Add click has not reached its native popup or product commit yet.
    Click({browser.min.x + 30, browser.min.y + 15});
    platform::Event navigation;
    navigation.type = platform::EventType::MouseButtonDown;
    navigation.windowId = window->Id();
    navigation.data.mouseButton.button = static_cast<std::uint8_t>(platform::MouseButton::Right);
    navigation.data.mouseButton.position = {.local = {viewport.min.x + 20, viewport.min.y + 35},
                                            .desktop = {viewport.min.x + 20, viewport.min.y + 35},
                                            .hasLocal = true,
                                            .hasDesktop = true};
    const auto routed = workbench.HandleEvent(engine, navigation);
    ASSERT_TRUE(routed.IsOk());
    EXPECT_EQ(routed.Unwrap().disposition, app::EventDisposition::Consumed);
    ASSERT_TRUE(routed.Unwrap().deliverToUi);
    nativeInput.QueueEvent(navigation);
    Key(platform::KeyCode::W, true);
    const auto before = CameraPosition();
    SettleInput();
    EXPECT_EQ(CameraPosition(), before);
    bool popupPrecededNavigation = false;
    bool keyboardDelivered = false;
    for (const auto& source : processedInput) {
        if (source.event.type == platform::EventType::MouseButtonDown &&
            source.event.data.mouseButton.button == navigation.data.mouseButton.button)
            popupPrecededNavigation = source.popupOpen;
        if (source.event.type == platform::EventType::KeyDown) {
            keyboardDelivered = true;
            EXPECT_FALSE(source.productConsumed);
        }
    }
    EXPECT_TRUE(popupPrecededNavigation);
    EXPECT_TRUE(keyboardDelivered);
}

TEST_F(EditorWorkbenchProductPathTest, NavigationMovesCameraAndKeepsTheKeyReleaseAfterCaptureEnds) {
    RunFrame(true);
    const auto before = CameraPosition();
    Navigate(true);
    Key(platform::KeyCode::W, true);
    RunFrame(true);
    EXPECT_EQ(CameraPosition(), before);
    RunFrame(true);
    EXPECT_NE(CameraPosition(), before);
    EXPECT_FALSE(ImGui::IsKeyDown(ImGuiKey_W));

    Navigate(false);
    Key(platform::KeyCode::W, false);
    SettleInput();
    const auto stopped = CameraPosition();
    Navigate(true);
    SettleInput();
    EXPECT_EQ(CameraPosition(), stopped);
    int navigationKeys = 0;
    for (const auto& source : processedInput) {
        if (source.event.type == platform::EventType::KeyDown ||
            source.event.type == platform::EventType::KeyUp) {
            EXPECT_TRUE(source.productConsumed);
            ++navigationKeys;
        }
    }
    EXPECT_EQ(navigationKeys, 2);
}

TEST_F(EditorWorkbenchProductPathTest, FocusLossStopsNavigationBeforeQueuedInputAndClearsHeldKeys) {
    RunFrame(true);
    Navigate(true);
    Key(platform::KeyCode::W, true);
    SettleInput();
    const auto stopped = CameraPosition();
    Navigate(false);
    Navigate(true);
    platform::Event focus;
    focus.type = platform::EventType::WindowFocus;
    focus.windowId = window->Id();
    focus.data.windowFocus.gained = false;
    primaryWindowFocused = false;
    ASSERT_TRUE(workbench.HandleEvent(engine, focus).IsOk());
    nativeInput.QueueEvent(focus);
    SettleInput();
    EXPECT_EQ(CameraPosition(), stopped);
    primaryWindowFocused = true;
    focus.data.windowFocus.gained = true;
    ASSERT_TRUE(workbench.HandleEvent(engine, focus).IsOk());
    nativeInput.QueueEvent(focus);
    Navigate(true);
    SettleInput();
    EXPECT_EQ(CameraPosition(), stopped);
}

TEST_F(EditorWorkbenchProductPathTest, ResizeBeginStopsNavigationBeforeAnotherUiFrame) {
    RunFrame(true);
    Navigate(true);
    Key(platform::KeyCode::W, true);
    RunFrame(true);
    RunFrame(true);
    const auto stopped = CameraPosition();
    platform::Event resize;
    resize.type = platform::EventType::WindowInteractiveResizeBegin;
    resize.windowId = window->Id();
    ASSERT_TRUE(workbench.HandleEvent(engine, resize).IsOk());
    RunFrame(true);
    EXPECT_EQ(CameraPosition(), stopped);
    // A later navigation gesture must not inherit W, even if its physical Up was filtered.
    Navigate(true);
    RunFrame(true);
    RunFrame(true);
    EXPECT_EQ(CameraPosition(), stopped);
}

TEST_F(EditorWorkbenchProductPathTest, AbortAfterEndAllowsTheNextFrameToBegin) {
    RunFrame(true);
    ASSERT_TRUE(workbench.AbortFrame(engine).IsOk());
    RunFrame(true);
    EXPECT_TRUE(workbench.UiScale().IsOk());
}

TEST_F(EditorWorkbenchProductPathTest, AbortedFrameReleasesNavigationWithoutReplayingThePress) {
    RunFrame(true);
    Navigate(true);
    Key(platform::KeyCode::W, true);
    SettleInput();
    RunFrame(false);
    const auto stopped = CameraPosition();
    SettleInput();
    EXPECT_EQ(CameraPosition(), stopped);
    Navigate(true);
    SettleInput();
    EXPECT_EQ(CameraPosition(), stopped);
}

TEST_F(EditorWorkbenchProductPathTest, RepeatedAbortDoesNotStickTheWorkbenchFrame) {
    RunFrame(false);
    ASSERT_TRUE(workbench.AbortFrame(engine).IsOk());
    RunFrame(true);
    EXPECT_TRUE(workbench.UiScale().IsOk());
}

TEST_F(EditorWorkbenchProductPathTest, FailedCommitAllowsTheNextDrawWithoutAbort) {
    dgui::test::BeginNativeFrame();
    auto dguiFrame = dgui::test::BeginFrame(dguiRuntime, fixture.ui);
    ASSERT_TRUE(dguiFrame.IsOk()) << dguiFrame.GetError().Message();
    auto begun = workbench.BeginFrame(engine, {.dguiFrame = &dguiFrame.Unwrap(),
                                               .theme = &fixture.theme,
                                               .scenePreview = TestScenePreview()});
    ASSERT_TRUE(begun.IsOk()) << begun.GetError().Message();
    WorkbenchDrawContext draw{.scenePreview = TestScenePreview()};
    auto drawn = workbench.Draw(engine, draw);
    ASSERT_TRUE(drawn.IsOk()) << drawn.GetError().Message();
    ASSERT_TRUE(dguiFrame.Unwrap().End().IsOk());
    dgui::test::EndNativeFrame();

    platform::Window* const restoredWindow = engine.window;
    engine.window = nullptr;
    auto committed = workbench.EndFrame(engine);
    engine.window = restoredWindow;
    ASSERT_TRUE(committed.IsErr());
    EXPECT_EQ(committed.GetError().Code(), ErrorCode::InvalidData);

    RunFrame(true);
    EXPECT_TRUE(workbench.UiScale().IsOk());
}

class EditorCommandMenusTest : public EditorProductPathTest {
  protected:
    void SetUp() override {
        EditorProductPathTest::SetUp();
        if (IsSkipped() || HasFatalFailure()) {
            return;
        }
        auto initialized = domain.Initialize(engine);
        ASSERT_TRUE(initialized.IsOk()) << initialized.GetError().Message();
        ASSERT_TRUE(chrome.Initialize(*window, {}).IsOk());
        managedWindow.window = window->Id();
        services = {.theme = &fixture.theme,
                    .reflection = domain.Reflection(),
                    .editContext = &domain.EditContext(),
                    .input = domain.InputSystem(),
                    .tools = &domain.Tools(),
                    .documents = &domain.Documents(),
                    .projectSession = &domain.ProjectSession(),
                    .ownerWindow = &*window};
        PaneRegistry registry;
        paneKeys = std::move(RegisterScenePanes(registry, paneFrameContext)).Unwrap();
        paneRegistry.emplace(std::move(registry.Freeze()).Unwrap());
        auto layout = ResolveProductLayout(1280, 720, test::MakeLayoutScale());
        ASSERT_TRUE(layout.IsOk());
        auto defaults = BuildDefaultSceneWorkspaceLayout(*paneRegistry, paneKeys,
                                                         layout.Unwrap().workspaceMetrics);
        ASSERT_TRUE(defaults.IsOk());
        auto session = workspace::Session::Create({.layout = std::move(defaults.Unwrap().layout),
                                                   .anchors = defaults.Unwrap().anchors,
                                                   .toolStation = {}},
                                                  *paneRegistry);
        ASSERT_TRUE(session.IsOk());
        workspaceSession.emplace(std::move(session).Unwrap());
        auto created = ProductSurface::Create({.paneRegistry = &*paneRegistry,
                                               .workspaceSession = &*workspaceSession,
                                               .paneFrameContext = &paneFrameContext,
                                               .paneKeys = paneKeys});
        ASSERT_TRUE(created.IsOk());
        surface.emplace(std::move(created).Unwrap());
    }

    void TearDown() override {
        surface.reset();
        if (domain.IsFrameActive()) {
            EXPECT_TRUE(domain.AbortFrame().IsOk());
        }
        domain.Shutdown();
        EditorProductPathTest::TearDown();
    }

    auto Build(std::string_view label) -> Result<CommandMenuTree> {
        const auto menu =
            std::ranges::find(kMainCommandMenus, label, &CommandMenuDescription::label);
        if (menu == kMainCommandMenus.end()) {
            return Result<CommandMenuTree>::Err(ErrorCode::InvalidData, "Missing menu",
                                                ErrorSubsystem::Editor);
        }
        return BuildCommandMenu(menu->children, domain.Commands(), domain.Bindings(),
                                {.services = &services});
    }

    static auto Find(const CommandMenuTree& tree, std::string_view name)
        -> const editor_widgets::CommandMenuItem* {
        const auto item = std::ranges::find(tree.items, name, &editor_widgets::CommandMenuItem::id);
        return item == tree.items.end() ? nullptr : &*item;
    }

    void RunProductFrame(std::string_view observeTarget = {}) {
        dgui::test::BeginNativeFrame();
        auto frame = dgui::test::BeginFrame(dguiRuntime, fixture.ui);
        ASSERT_TRUE(frame.IsOk()) << frame.GetError().Message();
        observedTarget.reset();
        if (!observeTarget.empty()) {
            ASSERT_TRUE(frame.Unwrap().ObserveSemanticTarget(observeTarget).IsOk());
        }
        auto begun = domain.BeginFrame(engine);
        ASSERT_TRUE(begun.IsOk()) << begun.GetError().Message();
        domain.Viewport().BeginViewportLayoutFrame();
        auto snapshot = CaptureProductFrameSnapshot(domain);
        ASSERT_TRUE(snapshot.IsOk());
        auto style =
            styleSheet.Resolve({.theme = &fixture.theme,
                                .dpiGeneration = frame.Unwrap().Context().RuntimeGeneration()});
        ASSERT_TRUE(style.IsOk()) << style.GetError().Message();
        services.dguiFrame = &frame.Unwrap();
        std::array<ui_runtime::UiTextureHandle, kViewportSlotCount> viewportTextures{};
        if (viewportTextureAvailable) {
            viewportTextures.fill(
                ui_runtime::UiTextureHandle::Unpack(tests::ui_draw::kDefaultTextureHandleBase));
        }
        auto drawn =
            surface->Draw({.engine = &engine,
                           .domain = &domain,
                           .settings = &settings,
                           .services = &services,
                           .chrome = &chrome,
                           .managedWindows = &managedWindow,
                           .dguiFrame = &frame.Unwrap(),
                           .style = &style.Unwrap().get(),
                           .frame = snapshot.Unwrap().View(),
                           .frameDeltaSeconds = 1.0F / 60.0F,
                           .viewportTextures = viewportTextures,
                           .viewportContextMenu = std::exchange(contextRequest, std::nullopt),
                           .inputSession = &inputSession});
        ASSERT_TRUE(drawn.IsOk()) << drawn.GetError().Message();
        if (!observeTarget.empty()) {
            auto target = frame.Unwrap().ObservedSemanticTarget();
            ASSERT_TRUE(target.IsOk()) << observeTarget << ": " << target.GetError().Message();
            observedTarget = target.Unwrap().logicalRect;
        }
        ASSERT_TRUE(frame.Unwrap().End().IsOk());
        dgui::test::EndNativeFrame();
        auto committed = surface->Commit({.engine = &engine,
                                          .domain = &domain,
                                          .chrome = &chrome,
                                          .managedWindows = &managedWindow,
                                          .services = &services,
                                          .settings = &settings,
                                          .requestPlayMode = {}});
        ASSERT_TRUE(committed.IsOk()) << committed.GetError().Message();
        auto published = surface->PublishInputFocus(inputSession, dguiRuntime.InputObservations(),
                                                    managedWindow, window->Id());
        ASSERT_TRUE(published.IsOk()) << published.GetError().Message();
        ASSERT_TRUE(domain.EndFrame().IsOk());
        services.dguiFrame = nullptr;
    }

    auto SpawnContextBox(math::float3 position, std::string_view name) -> ecs::EntityHandle {
        EXPECT_TRUE(domain.BeginFrame(engine).IsOk());
        EXPECT_TRUE(domain.SceneEdit().CreateBox().IsOk());
        const auto entity = *domain.EditContext().selection.primary;
        EXPECT_TRUE(sceneWorld.SetTransform(entity, {.position = position}).IsOk());
        EXPECT_TRUE(sceneWorld.SetName(entity, std::string(name)).IsOk());
        scene::ComputeWorldTransforms compute(world);
        compute.OnUpdate();
        EXPECT_TRUE(domain.EndFrame().IsOk());
        return entity;
    }

    void SelectContextEntities(std::span<const ecs::EntityHandle> entities) {
        EXPECT_TRUE(domain.BeginFrame(engine).IsOk());
        SelectionRequest request{.source = SelectionSource::Command};
        for (const auto entity : entities)
            request.targets.push_back(*sceneWorld.GetSceneId(entity));
        EXPECT_TRUE(domain.SceneEdit().RequestSelection(request).IsOk());
        EXPECT_TRUE(domain.EndFrame().IsOk());
    }

    auto ContextPointer(math::float3 point) -> dgui::Vec2 {
        const auto& geometry = domain.Viewport().ActivePane()->geometry;
        const auto size =
            ViewportController::MakeRenderSize(geometry.imageRect.Width(),
                                               geometry.imageRect.Height(), geometry.dpiScale)
                .Unwrap();
        const auto camera =
            domain.Viewport().BuildCameraView(domain.Viewport().State().activeSlot, size).Unwrap();
        const auto pixel = math::TryProjectWorldToScreen(point, camera.viewProjectionMatrix,
                                                         static_cast<float>(size.width),
                                                         static_cast<float>(size.height))
                               .Unwrap();
        return {geometry.imageRect.min.x + pixel.x * geometry.imageRect.Width() / size.width,
                geometry.imageRect.min.y + pixel.y * geometry.imageRect.Height() / size.height};
    }

    void OpenViewportContext(dgui::Vec2 position, std::string_view target = {}) {
        const auto origin = ImGui::GetMainViewport()->Pos;
        contextRequest = ViewportContextMenuRequest{
            .window = window->Id(), .position = {position.x - origin.x, position.y - origin.y}};
        RunProductFrame(target);
    }

    auto HierarchyTarget(ecs::EntityHandle entity) -> std::string {
        auto snapshot = CaptureProductFrameSnapshot(domain).Unwrap();
        const HierarchyUiState state;
        auto projection =
            HierarchyProjection::Project(
                {.sceneWorld = &sceneWorld, .frame = snapshot.View(), .uiState = &state})
                .Unwrap();
        for (const auto& row : projection.Model().rows) {
            const auto address = projection.Resolve(row.key).Unwrap();
            if (address.entity == *sceneWorld.GetSceneId(entity))
                return "editor.scene.hierarchy.row." + std::to_string(row.key.Value());
        }
        ADD_FAILURE() << "Entity missing from hierarchy projection";
        return {};
    }

    void RightClickHierarchy(ecs::EntityHandle entity) {
        HoverProductTarget(HierarchyTarget(entity));
        ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Right, true);
        RunProductFrame();
        ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Right, false);
        RunProductFrame();
    }

    void ClickProductTarget(std::string_view id) {
        HoverProductTarget(id);
        auto& io = ImGui::GetIO();
        io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
        RunProductFrame();
        io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
        RunProductFrame();
    }

    void HoverProductTarget(std::string_view id) {
        RunProductFrame(id);
        ASSERT_TRUE(observedTarget.has_value()) << id;
        const auto rect = *observedTarget;
        ImGui::GetIO().AddMousePosEvent((rect.min.x + rect.max.x) * 0.5F,
                                        (rect.min.y + rect.max.y) * 0.5F);
        RunProductFrame();
    }

    auto DrawMenu(const CommandMenuTree& tree, bool open, std::string_view observeTarget = {})
        -> Result<editor_widgets::CommandMenuResult> {
        dgui::test::ImGuiWindowScope host{"command menu product test", 1280, 720};
        DUCT_TRY_ASSIGN(auto frame, dgui::test::BeginFrame(dguiRuntime, fixture.ui));
        if (!observeTarget.empty()) {
            DUCT_TRY(frame.ObserveSemanticTarget(observeTarget));
        }
        DUCT_TRY_ASSIGN(auto canvas, dgui::Canvas::Create(frame));
        DUCT_TRY_ASSIGN(auto result,
                        editor_widgets::CommandMenu(frame.Context(), canvas,
                                                    {.popupId = "test.product.command_menu",
                                                     .origin = {80, 80},
                                                     .items = tree.items,
                                                     .openRequested = open}));
        if (!observeTarget.empty()) {
            DUCT_TRY_ASSIGN(auto target, frame.ObservedSemanticTarget());
            observedTarget = target.logicalRect;
        }
        DUCT_TRY_ASSIGN(auto stats, frame.End());
        static_cast<void>(stats);
        return Result<editor_widgets::CommandMenuResult>::Ok(result);
    }

    auto DrawImportMenu(bool open, std::string_view observeTarget = {})
        -> Result<ProductCommandMenuResult> {
        dgui::test::ImGuiWindowScope host{"import menu product test", 1280, 720};
        DUCT_TRY_ASSIGN(auto frame, dgui::test::BeginFrame(dguiRuntime, fixture.ui));
        if (!observeTarget.empty())
            DUCT_TRY(frame.ObserveSemanticTarget(observeTarget));
        DUCT_TRY_ASSIGN(auto canvas, dgui::Canvas::Create(frame));
        const auto file =
            std::ranges::find(kMainCommandMenus, "File", &CommandMenuDescription::label);
        const ProductMenuModel model{.importAsset = {.executable = true}};
        DUCT_TRY_ASSIGN(auto result,
                        DrawProductCommandMenu(frame.Context(), canvas, model,
                                               {.menu = &*file,
                                                .commands = &domain.Commands(),
                                                .bindings = &domain.Bindings(),
                                                .invokeContext = {.services = &services},
                                                .popupId = "test.product.import_menu",
                                                .popupOrigin = {80, 80},
                                                .uiScale = test::MakeLayoutScale(),
                                                .openRequested = open}));
        if (!observeTarget.empty()) {
            DUCT_TRY_ASSIGN(auto target, frame.ObservedSemanticTarget());
            observedTarget = target.logicalRect;
        }
        DUCT_TRY(frame.End().Map([](auto) {}));
        return Result<ProductCommandMenuResult>::Ok(std::move(result));
    }

    static auto IsProductPopupOpen(const char* id) -> bool {
        auto* root = ImGui::FindWindowByName("Duct Editor###duct.editor.product.surface");
        if (root == nullptr)
            return false;
        const auto nativeId = root->GetID(id);
        for (const auto& popup : GImGui->OpenPopupStack) {
            if (popup.PopupId == nativeId)
                return true;
        }
        return false;
    }

    static auto HoveredPopupDrawsTooltipToHost() -> bool {
        const auto* root = ImGui::FindWindowByName("Duct Editor###duct.editor.product.surface");
        const auto* popup = ImGui::GetCurrentContext()->HoveredWindow;
        return root != nullptr && popup != nullptr && popup != root &&
               dgui::test::WindowDrawListContainsClipRect(popup->Name, root->Pos.x, root->Pos.y,
                                                          root->Pos.x + root->Size.x,
                                                          root->Pos.y + root->Size.y);
    }

    std::optional<ViewportContextMenuRequest> contextRequest;
    InputSession inputSession;
    bool viewportTextureAvailable = false;
    DomainSession domain;
    editor_framework::Services services;
    ChromeController chrome;
    ProductStyleSheet styleSheet;
    ScenePaneFrameContext paneFrameContext;
    SceneWorkspacePaneKeys paneKeys;
    std::optional<FrozenPaneRegistry> paneRegistry;
    std::optional<workspace::Session> workspaceSession;
    std::optional<ProductSurface> surface;
    std::optional<dgui::Rect> observedTarget;
};

TEST_F(EditorCommandMenusTest, ViewportDropdownsDriveLayoutsAndPerSlotProjection) {
    viewportTextureAvailable = true;
    RunProductFrame();
    const auto layoutIcon = fixture.icons.Icon(ui_theme::EditorIconRole::ViewportLayout);
    ASSERT_TRUE(layoutIcon.IsOk()) << layoutIcon.GetError().Message();
    const auto& uv = layoutIcon.Unwrap().uv;
    const std::array choices{
        std::pair{"TwoColumns", scene_viewport::LayoutMode::TwoColumns},
        std::pair{"TwoRows", scene_viewport::LayoutMode::TwoRows},
        std::pair{"Three", scene_viewport::LayoutMode::Three},
        std::pair{"Four", scene_viewport::LayoutMode::Four},
        std::pair{"Single", scene_viewport::LayoutMode::Single},
    };
    for (const auto& [label, mode] : choices) {
        SCOPED_TRACE(label);
        ClickProductTarget("editor.scene_viewport.layout");
        ClickProductTarget("editor.scene_viewport.layout.popup.option." + std::string(label));
        EXPECT_EQ(domain.Viewport().State().layoutMode, mode);
        RunProductFrame();
        for (std::size_t slot = 0; slot < scene_viewport::VisibleCellCount(mode); ++slot) {
            ASSERT_TRUE(domain.Viewport().Pane(slot));
        }
        for (std::size_t slot = scene_viewport::VisibleCellCount(mode); slot < 4; ++slot) {
            EXPECT_FALSE(domain.Viewport().Pane(slot));
        }
        HoverProductTarget("editor.scene_viewport.layout");
        const auto* viewportWindow = ImGui::GetCurrentContext()->HoveredWindow;
        ASSERT_NE(viewportWindow, nullptr);
        const auto drawnIcon =
            dgui::test::FindWindowIconRect(viewportWindow->Name, {uv.u0, uv.v0, uv.u1, uv.v1});
        EXPECT_TRUE(drawnIcon.has_value());
        if (mode == scene_viewport::LayoutMode::Single) {
            const auto tooltip =
                dgui::test::RecordWindowLabelDrawCommands("1 View", 11.0F, viewportWindow->Name);
            EXPECT_TRUE(tooltip.empty());
        }
    }
    ClickProductTarget("editor.scene_viewport.layout");
    ClickProductTarget("editor.scene_viewport.layout.popup.option.TwoColumns");
    for (const auto& [label, projection] : {std::pair{"Left", ViewportProjection::Left},
                                            std::pair{"Right", ViewportProjection::Right}}) {
        SCOPED_TRACE(label);
        ClickProductTarget("editor.scene_viewport.projection.1");
        ClickProductTarget("editor.scene_viewport.projection.1.popup.option." + std::string(label));
        EXPECT_EQ(domain.Viewport().Camera(1).projection, projection);
    }
    EXPECT_EQ(domain.Viewport().State().activeSlot, 0U);
    EXPECT_EQ(domain.Viewport().Camera(0).projection, ViewportProjection::Perspective);

    RunProductFrame();
    const auto rect = domain.Viewport().Pane(1)->geometry.imageRect;
    auto& io = ImGui::GetIO();
    io.AddMousePosEvent((rect.min.x + rect.max.x) * 0.5F, (rect.min.y + rect.max.y) * 0.5F);
    RunProductFrame();
    RunProductFrame();
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
    RunProductFrame();
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
    RunProductFrame();
    EXPECT_EQ(domain.Viewport().State().activeSlot, 1U);
}

TEST_F(EditorCommandMenusTest, ViewportShowIconsPopupDrivesTheSessionSetting) {
    viewportTextureAvailable = true;
    RunProductFrame();
    EXPECT_TRUE(domain.Viewport().IconsVisible(0));
    ClickProductTarget("editor.scene_viewport.show.0");
    ClickProductTarget("editor.scene_viewport.show.0.popup.item.icons");
    EXPECT_FALSE(domain.Viewport().IconsVisible(0));
    ClickProductTarget("editor.scene_viewport.show.0");
    ClickProductTarget("editor.scene_viewport.show.0.popup.item.icons");
    EXPECT_TRUE(domain.Viewport().IconsVisible(0));
    const bool dirty = domain.EditContext().commandStack.IsDirty();
    const auto source = domain.EditContext().commandStack.SourceEditSequence();
    ClickProductTarget("editor.scene_viewport.show.0");
    ClickProductTarget("editor.scene_viewport.show.0.popup.item.reflection_probes");
    EXPECT_FALSE(domain.Viewport().ReflectionProbesVisible(0));
    EXPECT_TRUE(domain.Viewport().IconsVisible(0));
    ClickProductTarget("editor.scene_viewport.show.0");
    ClickProductTarget("editor.scene_viewport.show.0.popup.item.reflection_probes");
    EXPECT_TRUE(domain.Viewport().ReflectionProbesVisible(0));
    EXPECT_EQ(domain.EditContext().commandStack.IsDirty(), dirty);
    EXPECT_EQ(domain.EditContext().commandStack.SourceEditSequence(), source);
}

TEST_F(EditorCommandMenusTest, ProfilerPreviewSwitchUsesPrimarySlotAndRestoresItInScene) {
    viewportTextureAvailable = true;
    RunProductFrame();
    ClickProductTarget("editor.global_toolbar.workspace.profiler");
    domain.Viewport().SetPrimaryOnly(true);
    RunProductFrame();
    const auto icons = domain.Commands().Find("duct.command.view.show.icons").Unwrap();
    const auto availability = domain.Commands().CanExecute(icons, {}).Unwrap();
    EXPECT_FALSE(availability.executable);
    EXPECT_EQ(availability.reason, "Not available in Profiler");
    const bool dirty = domain.EditContext().commandStack.IsDirty();
    ClickProductTarget("editor.scene_viewport.show.0");
    ClickProductTarget("editor.scene_viewport.show.0.popup.item.reflection_probes");
    EXPECT_FALSE(domain.Viewport().ReflectionProbesVisible(0));
    EXPECT_TRUE(domain.Viewport().IconsVisible(0));
    ClickProductTarget("editor.global_toolbar.workspace.scene");
    domain.Viewport().SetPrimaryOnly(false);
    RunProductFrame();
    EXPECT_FALSE(domain.Viewport().ReflectionProbesVisible(0));
    EXPECT_EQ(domain.EditContext().commandStack.IsDirty(), dirty);
}

TEST_F(EditorCommandMenusTest, ShowGridMenuControlsEachViewportWithoutEditingTheScene) {
    viewportTextureAvailable = true;
    RunProductFrame();
    ClickProductTarget("editor.scene_viewport.layout");
    ClickProductTarget("editor.scene_viewport.layout.popup.option.Four");
    const auto source = domain.EditContext().commandStack.SourceEditSequence();
    const auto undo = domain.EditContext().commandStack.GetUndoCursor();
    const bool dirty = domain.EditContext().commandStack.IsDirty();
    domain.Viewport().AcknowledgePersistenceWrite();
    RunProductFrame();
    for (const auto slot : {1U, 2U}) {
        const auto pane = domain.Viewport().Pane(slot)->geometry.imageRect;
        ImGui::GetIO().AddMousePosEvent((pane.min.x + pane.max.x) * 0.5F,
                                        (pane.min.y + pane.max.y) * 0.5F);
        RunProductFrame();
        ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, true);
        RunProductFrame();
        ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, false);
        RunProductFrame();
        ASSERT_EQ(domain.Viewport().State().activeSlot, slot);
        domain.Viewport().AcknowledgePersistenceWrite();
        const auto base = "editor.scene_viewport.show." + std::to_string(slot);
        ClickProductTarget(base);
        ClickProductTarget(base + ".popup.item.grid");
        EXPECT_FALSE(domain.Viewport().PersistenceDirty());
    }
    for (std::size_t slot = 0; slot < 4; ++slot) {
        const bool expected = slot == 0 || slot == 3;
        EXPECT_EQ(domain.Viewport().GridVisible(slot), expected);
        auto config = domain.Viewport().BuildAnalyticGridOverlayConfig(slot, fixture.theme);
        ASSERT_TRUE(config.IsOk());
        EXPECT_EQ(config.Unwrap().visible, expected);
    }
    EXPECT_FALSE(domain.Viewport().PersistenceDirty());
    EXPECT_EQ(domain.EditContext().commandStack.SourceEditSequence(), source);
    EXPECT_EQ(domain.EditContext().commandStack.GetUndoCursor(), undo);
    EXPECT_EQ(domain.EditContext().commandStack.IsDirty(), dirty);
    EXPECT_TRUE(domain.Commands().Find("duct.command.view.show.gizmos").IsErr());
    ClickProductTarget("editor.global_toolbar.workspace.profiler");
    domain.Viewport().SetPrimaryOnly(true);
    RunProductFrame();
    for (const auto name : {"duct.command.view.show.icons", "duct.command.view.show.bounds"}) {
        const auto command = domain.Commands().Find(name).Unwrap();
        const auto availability = domain.Commands().CanExecute(command, {}).Unwrap();
        EXPECT_FALSE(availability.executable);
        EXPECT_EQ(availability.reason, "Not available in Profiler");
    }
    ClickProductTarget("editor.scene_viewport.show.0");
    ClickProductTarget("editor.scene_viewport.show.0.popup.item.grid");
    EXPECT_FALSE(domain.Viewport().GridVisible(0));
    ClickProductTarget("editor.global_toolbar.workspace.scene");
    domain.Viewport().SetPrimaryOnly(false);
    RunProductFrame();
    EXPECT_FALSE(domain.Viewport().GridVisible(0));
}

TEST_F(EditorCommandMenusTest, BoundsDrawsEachVisibleSelectedMeshInWorldSpace) {
    viewportTextureAvailable = true;
    const auto a = SpawnContextBox({-1, .8F, 0}, "Left mesh");
    const auto b = SpawnContextBox({1, .8F, 0}, "Right mesh");
    const auto probe = sceneWorld.CreateEntity().Unwrap();
    ASSERT_TRUE(world.AddComponent<scene::ReflectionProbe>(probe).IsOk());
    ASSERT_TRUE(sceneWorld.SetTransform(probe, {.position = {0, .8F, -1}}).IsOk());
    scene::ComputeWorldTransforms transforms(world);
    transforms.OnUpdate();
    SelectContextEntities(std::array{a, b, probe});
    domain.Viewport().SetReflectionProbesVisible(0, false);
    const auto undo = domain.EditContext().commandStack.GetUndoCursor();
    RunProductFrame();
    EXPECT_FALSE(domain.Viewport().BoundsVisible(0));
    ClickProductTarget("editor.scene_viewport.show.0");
    ClickProductTarget("editor.scene_viewport.show.0.popup.item.bounds");
    EXPECT_TRUE(domain.Viewport().BoundsVisible(0));
    EXPECT_EQ(domain.EditContext().commandStack.GetUndoCursor(), undo);
    for (const auto [yaw, pitch] : {std::pair{-.2F, .05F}, std::pair{.15F, -.1F}}) {
        auto camera = domain.Viewport().Camera(0);
        camera.position = {0, 1, 12};
        camera.yawRadians = yaw;
        camera.pitchRadians = pitch;
        ASSERT_TRUE(domain.Viewport().SetCamera(0, camera).IsOk());
        RunProductFrame();
        HoverProductTarget("editor.scene_viewport.layout");
        const auto* native = ImGui::GetCurrentContext()->HoveredWindow;
        ASSERT_NE(native, nullptr);
        const auto text = dgui::PackColor(
            fixture.theme.Current()
                ->colors[static_cast<std::size_t>(ui_theme::ColorRole::TextPrimary)]);
        for (const float center : {-1.0F, 1.0F})
            for (unsigned i = 0; i < 8; ++i) {
                const auto expected = ContextPointer(
                    {center + (i & 1 ? .5F : -.5F), i & 2 ? 1.3F : .3F, i & 4 ? .5F : -.5F});
                bool drawn = false;
                for (const auto& vertex : native->DrawList->VtxBuffer)
                    if (vertex.col == text && std::abs(vertex.pos.x - expected.x) < 2 &&
                        std::abs(vertex.pos.y - expected.y) < 2)
                        drawn = true;
                EXPECT_TRUE(drawn)
                    << "Missing mesh AABB corner at " << expected.x << ", " << expected.y;
            }
    }
    SelectContextEntities(std::array{a});
    EXPECT_TRUE(domain.BeginFrame(engine).IsOk());
    ASSERT_TRUE(domain.SceneEdit().Hide().IsOk());
    EXPECT_TRUE(domain.EndFrame().IsOk());
    // A hidden mesh selected from the hierarchy and a probe must not create mesh Bounds geometry.
    SelectContextEntities(std::array{a, probe});
    RunProductFrame();
    const auto withBounds = ImGui::GetDrawData()->TotalVtxCount;
    domain.Viewport().SetBoundsVisible(0, false);
    RunProductFrame();
    EXPECT_EQ(ImGui::GetDrawData()->TotalVtxCount, withBounds);
}

TEST_F(EditorCommandMenusTest, LightIconAndDirectionArrowTrackTheRenderedWorldAnchor) {
    viewportTextureAvailable = true;
    const auto light = sceneWorld.CreateEntity().Unwrap();
    ASSERT_TRUE(world.AddComponent<scene::DirectionalLight>(light).IsOk());
    scene::Transform pose;
    pose.position = {1, 0.8F, 0};
    pose.rotation = math::Quat::FromAxisAngle({1, 0, 0}, -math::kPi / 2);
    ASSERT_TRUE(sceneWorld.SetTransform(light, pose).IsOk());
    scene::ComputeWorldTransforms transforms(world);
    transforms.OnUpdate();
    SelectContextEntities(std::array{light});
    const auto icon = fixture.icons.Icon(ui_theme::EditorIconRole::EditorLight).Unwrap();
    for (const auto [yaw, pitch] :
         {std::pair{-0.2F, 0.05F}, std::pair{0.15F, -0.1F}, std::pair{0.0F, 0.1F}}) {
        SCOPED_TRACE(::testing::Message() << "yaw=" << yaw << " pitch=" << pitch);
        auto camera = domain.Viewport().Camera(0);
        camera.position = {0, 2, 8};
        camera.yawRadians = yaw;
        camera.pitchRadians = pitch;
        ASSERT_TRUE(domain.Viewport().SetCamera(0, camera).IsOk());
        pose.rotation =
            math::TryFromToRotation({0, 0, 1}, BuildViewportCameraAxes(camera).up).Unwrap();
        ASSERT_TRUE(sceneWorld.SetTransform(light, pose).IsOk());
        transforms.OnUpdate();
        RunProductFrame();
        HoverProductTarget("editor.scene_viewport.layout");
        const auto expected = ContextPointer(pose.position);
        const auto* native = ImGui::GetCurrentContext()->HoveredWindow;
        ASSERT_NE(native, nullptr);
        const auto imageRect = domain.Viewport().Pane(0)->geometry.imageRect;
        ASSERT_TRUE(dgui::ContainsPoint(imageRect, expected))
            << "anchor is outside the fixture viewport: " << expected.x << ", " << expected.y;
        std::optional<dgui::Rect> rect;
        const auto& vertices = native->DrawList->VtxBuffer;
        for (int index = 0; index + 3 < vertices.Size; ++index) {
            const auto& first = vertices[index];
            const auto& last = vertices[index + 2];
            const dgui::Rect candidate{{first.pos.x, first.pos.y}, {last.pos.x, last.pos.y}};
            if (first.uv.x == icon.uv.u0 && first.uv.y == icon.uv.v0 && last.uv.x == icon.uv.u1 &&
                last.uv.y == icon.uv.v1 && candidate.Width() == 36 && candidate.Height() == 36 &&
                dgui::ContainsPoint(imageRect, {(first.pos.x + last.pos.x) * 0.5F,
                                                (first.pos.y + last.pos.y) * 0.5F})) {
                ASSERT_FALSE(rect.has_value());
                rect = candidate;
            }
        }
        ASSERT_TRUE(rect);
        // Icon quads snap to physical pixels at this fixture's 1x scale.
        EXPECT_NEAR((rect->min.x + rect->max.x) * 0.5F, expected.x, 0.5F);
        EXPECT_NEAR((rect->min.y + rect->max.y) * 0.5F, expected.y, 0.5F);
        const dgui::Vec2 tip{expected.x, expected.y - 72};
        bool tipDrawn = false;
        for (const auto& vertex : native->DrawList->VtxBuffer) {
            if ((vertex.col >> 24) != 0 && std::abs(vertex.pos.x - tip.x) < 3 &&
                std::abs(vertex.pos.y - tip.y) < 3)
                tipDrawn = true;
        }
        EXPECT_TRUE(tipDrawn);
    }
}

TEST_F(EditorCommandMenusTest, LocalLightViewportSelectionOnlyChangesOutlineTint) {
    using Role = ui_theme::EditorIconRole;
    viewportTextureAvailable = true;
    auto camera = domain.Viewport().Camera(0);
    camera.position = {0, 1, 8};
    camera.yawRadians = camera.pitchRadians = 0;
    ASSERT_TRUE(domain.Viewport().SetCamera(0, camera).IsOk());
    const auto point = sceneWorld.CreateEntity().Unwrap();
    const auto spot = sceneWorld.CreateEntity().Unwrap();
    ASSERT_TRUE(
        world.AddComponent<scene::PointLight>(point, scene::PointLight{.color = {2, 0, 0}}).IsOk());
    ASSERT_TRUE(
        world.AddComponent<scene::SpotLight>(spot, scene::SpotLight{.color = {0, 0, 2}}).IsOk());
    ASSERT_TRUE(sceneWorld.SetTransform(point, {.position = {-1, 1, 0}}).IsOk());
    ASSERT_TRUE(sceneWorld.SetTransform(spot, {.position = {1, 1, 0}}).IsOk());
    scene::ComputeWorldTransforms(world).OnUpdate();

    const auto findViewportQuad = [&](const ImDrawList& draws, Role role) -> std::optional<int> {
        const auto uv = fixture.icons.Icon(role).Unwrap().uv;
        const auto& vertices = draws.VtxBuffer;
        for (int index = 0; index + 3 < vertices.Size; ++index) {
            const auto& first = vertices[index];
            const auto& opposite = vertices[index + 2];
            if (first.uv.x == uv.u0 && first.uv.y == uv.v0 && opposite.uv.x == uv.u1 &&
                opposite.uv.y == uv.v1 && opposite.pos.x - first.pos.x == 36 &&
                opposite.pos.y - first.pos.y == 36)
                return index;
        }
        return std::nullopt;
    };
    const auto checkFrame = [&](ui_theme::ColorRole outlineColor) {
        HoverProductTarget("editor.scene_viewport.layout");
        const auto* native = ImGui::GetCurrentContext()->HoveredWindow;
        ASSERT_NE(native, nullptr);
        const auto& draws = *native->DrawList;
        const auto expectedOutline =
            dgui::PackColor(ui_theme::TryColor(fixture.theme, outlineColor).Unwrap());
        for (const auto& [outlineRole, fillRole, expectedFill] :
             {std::tuple{Role::EditorPointLight, Role::EditorPointLightFill,
                         IM_COL32(255, 0, 0, 255)},
              std::tuple{Role::EditorSpotLight, Role::EditorSpotLightFill,
                         IM_COL32(0, 0, 255, 255)}}) {
            SCOPED_TRACE(static_cast<unsigned>(outlineRole));
            const auto fill = findViewportQuad(draws, fillRole);
            const auto outline = findViewportQuad(draws, outlineRole);
            ASSERT_TRUE(fill);
            ASSERT_TRUE(outline);
            EXPECT_LT(*fill, *outline);
            EXPECT_EQ(draws.VtxBuffer[*fill].col, expectedFill);
            EXPECT_EQ(draws.VtxBuffer[*outline].col, expectedOutline);
            EXPECT_FLOAT_EQ(draws.VtxBuffer[*fill].pos.x, draws.VtxBuffer[*outline].pos.x);
            EXPECT_FLOAT_EQ(draws.VtxBuffer[*fill].pos.y, draws.VtxBuffer[*outline].pos.y);
        }
    };
    RunProductFrame();
    checkFrame(ui_theme::ColorRole::TextSecondary);
    SelectContextEntities(std::array{point, spot});
    checkFrame(ui_theme::ColorRole::Accent);
}

TEST_F(EditorCommandMenusTest, ReflectionProbeBoxLeavesTheUiCanvasWhileCameraRotates) {
    viewportTextureAvailable = true;
    const auto entity = sceneWorld.CreateEntity().Unwrap();
    auto probe = world.AddComponent<scene::ReflectionProbe>(entity);
    ASSERT_TRUE(probe.IsOk()) << probe.GetError().Message();
    probe.Unwrap().get().blendDistance = 0;
    ASSERT_TRUE(
        sceneWorld.SetTransform(entity, {.position = {1, .8F, 0}, .scale = {2, 2, 2}}).IsOk());
    scene::ComputeWorldTransforms transforms(world);
    transforms.OnUpdate();
    SelectContextEntities(std::array{entity});
    for (const auto [yaw, pitch] :
         {std::pair{-.2F, .05F}, std::pair{.15F, -.1F}, std::pair{0.0F, .1F}}) {
        SCOPED_TRACE(::testing::Message() << "yaw=" << yaw << " pitch=" << pitch);
        auto camera = domain.Viewport().Camera(0);
        camera.position = {0, 1, 12};
        camera.yawRadians = yaw;
        camera.pitchRadians = pitch;
        ASSERT_TRUE(domain.Viewport().SetCamera(0, camera).IsOk());
        RunProductFrame();
        ASSERT_TRUE(domain.BeginFrame(engine).IsOk());
        const auto bounds = domain.VolumeBounds(0);
        ASSERT_EQ(bounds.size(), 1U);
        EXPECT_EQ(bounds.front().bounds.min.x, 0);
        EXPECT_FLOAT_EQ(bounds.front().bounds.min.y, -.2F);
        EXPECT_EQ(bounds.front().bounds.min.z, -1);
        EXPECT_EQ(bounds.front().bounds.max, (math::float3{2, 1.8F, 1}));
        ASSERT_TRUE(domain.EndFrame().IsOk());
        HoverProductTarget("editor.scene_viewport.layout");
        const auto* native = ImGui::GetCurrentContext()->HoveredWindow;
        ASSERT_NE(native, nullptr);
        const auto imageRect = domain.Viewport().Pane(0)->geometry.imageRect;
        for (unsigned i = 0; i < 8; ++i) {
            SCOPED_TRACE(i);
            // Known authored box corners, projected through the established scene camera path.
            const auto expected =
                ContextPointer({i & 1 ? 2.0F : 0.0F, i & 2 ? 1.8F : -.2F, i & 4 ? 1.0F : -1.0F});
            ASSERT_TRUE(dgui::ContainsPoint(imageRect, expected));
            bool drawn = false;
            for (const auto& vertex : native->DrawList->VtxBuffer) {
                if ((vertex.col >> 24) != 0 && std::abs(vertex.pos.x - expected.x) < 2 &&
                    std::abs(vertex.pos.y - expected.y) < 2)
                    drawn = true;
            }
            EXPECT_FALSE(drawn)
                << "Volume edges must be rendered with scene depth, not UI vertices";
        }
    }
}

TEST_F(EditorCommandMenusTest, ViewportContextOnUnselectedObjectReplacesSelection) {
    viewportTextureAvailable = true;
    auto camera = domain.Viewport().ActiveCamera();
    camera.position = {0, 0, 8};
    ASSERT_TRUE(domain.Viewport().SetCamera(0, camera).IsOk());
    const auto a = SpawnContextBox({-1.5F, 0, 0}, "A");
    const auto b = SpawnContextBox({1.5F, 0, 0}, "B");
    SelectContextEntities(std::array{a});
    RunProductFrame();
    OpenViewportContext(ContextPointer({1.5F, 0, 0}),
                        "editor.product.viewport.context_menu.item.duct.command.edit.delete");
    ASSERT_EQ(domain.EditContext().selection.selected, (std::vector{b}));
    EXPECT_EQ(domain.EditContext().selection.primary, b);
    EXPECT_TRUE(observedTarget.has_value());
}

TEST_F(EditorCommandMenusTest, HierarchyEmptyContextOmitsSelectedObjectTitle) {
    const auto entity = sceneWorld.CreateEntity().Unwrap();
    ASSERT_TRUE(sceneWorld.SetName(entity, "Selected object").IsOk());
    SelectContextEntities(std::array{entity});
    HoverProductTarget("editor.scene.hierarchy.empty");
    auto& io = ImGui::GetIO();
    io.AddMouseButtonEvent(ImGuiMouseButton_Right, true);
    RunProductFrame();
    io.AddMouseButtonEvent(ImGuiMouseButton_Right, false);
    RunProductFrame();
    EXPECT_EQ(domain.EditContext().selection.primary, entity);
    ASSERT_TRUE(IsProductPopupOpen("editor.product.hierarchy.empty_context_menu"));
    const auto popup = dgui::test::OpenPopupWindowName();
    ASSERT_TRUE(popup.has_value());
    const auto labels =
        dgui::test::RecordWindowLabelDrawCommands("Selected object", 11.0F, popup->c_str());
    EXPECT_EQ(labels.size(), 0U);
}

TEST_F(EditorCommandMenusTest, ViewportBlankContextPreservesMultipleSelectionAndTitle) {
    const auto a = sceneWorld.CreateEntity().Unwrap();
    const auto b = sceneWorld.CreateEntity().Unwrap();
    SelectContextEntities(std::array{a, b});
    RunProductFrame();
    const auto rect = domain.Viewport().ActivePane()->geometry.imageRect;
    OpenViewportContext({rect.min.x + 4, rect.min.y + 4},
                        "editor.product.viewport.context_menu.item.duct.command.edit.delete");
    EXPECT_EQ(domain.EditContext().selection.selected, (std::vector{a, b}));
    ASSERT_TRUE(observedTarget.has_value());
    const auto popup = dgui::test::OpenPopupWindowName();
    ASSERT_TRUE(popup.has_value());
    const auto labels =
        dgui::test::RecordWindowLabelDrawCommands("2 objects", 11.0F, popup->c_str());
    ASSERT_EQ(labels.size(), 1U);
}

TEST_F(EditorCommandMenusTest, ViewportBlankWithoutSelectionUsesEmptyMenu) {
    RunProductFrame();
    const auto rect = domain.Viewport().ActivePane()->geometry.imageRect;
    OpenViewportContext({rect.min.x + 4, rect.min.y + 4},
                        "editor.product.viewport.context_menu.item.Create");
    ASSERT_TRUE(observedTarget.has_value());
    EXPECT_TRUE(domain.EditContext().selection.selected.empty());
    auto availability = domain.Commands().CanExecute(
        domain.Commands().Find("duct.command.edit.delete").Unwrap(), {.services = &services});
    ASSERT_TRUE(availability.IsOk());
    EXPECT_FALSE(availability.Unwrap().executable);
}

TEST_F(EditorCommandMenusTest, HierarchyContextOnUnselectedRowReplacesSelection) {
    const auto a = sceneWorld.CreateEntity().Unwrap();
    const auto b = sceneWorld.CreateEntity().Unwrap();
    SelectContextEntities(std::array{a});
    RunProductFrame();
    RightClickHierarchy(b);
    EXPECT_EQ(domain.EditContext().selection.selected, (std::vector{b}));
    EXPECT_EQ(domain.EditContext().selection.primary, b);
}

TEST_F(EditorCommandMenusTest, HierarchyContextOnSelectedRowMakesItPrimary) {
    const auto a = sceneWorld.CreateEntity().Unwrap();
    const auto b = sceneWorld.CreateEntity().Unwrap();
    SelectContextEntities(std::array{a, b});
    RunProductFrame();
    RightClickHierarchy(a);
    EXPECT_EQ(domain.EditContext().selection.selected, (std::vector{a, b}));
    EXPECT_EQ(domain.EditContext().selection.primary, a);
}

TEST_F(EditorCommandMenusTest, HierarchyContextCreatesChildOfClickedRowAndUndoesOnce) {
    const auto parent = sceneWorld.CreateEntity().Unwrap();
    const auto parentId = *sceneWorld.GetSceneId(parent);
    RunProductFrame();
    RightClickHierarchy(parent);
    HoverProductTarget("editor.product.hierarchy.context_menu.item.Create");
    ClickProductTarget(
        "editor.product.hierarchy.context_menu.group.Create.item.duct.command.create.empty_child");
    ASSERT_EQ(sceneWorld.EntityCount(), 2U);
    const auto child = *domain.EditContext().selection.primary;
    ASSERT_TRUE(sceneWorld.GetParent(child).has_value());
    EXPECT_EQ(*sceneWorld.GetParent(child), parent);
    EXPECT_EQ(domain.EditContext().commandStack.GetUndoCursor(), 1U);
    ClickProductTarget("editor.product.main_menu.Edit.popup.trigger");
    ClickProductTarget("editor.product.main_menu.Edit.popup.item.duct.command.edit.undo");
    EXPECT_EQ(sceneWorld.EntityCount(), 1U);
    EXPECT_TRUE(sceneWorld.FindBySceneId(parentId).has_value());
}

TEST_F(EditorCommandMenusTest, CrossDragUpdatesGeometryWithoutPickingAndCommitsOnlyOnRelease) {
    viewportTextureAvailable = true;
    const auto box = SpawnContextBox({}, "Splitter selection");
    ASSERT_TRUE(domain.Viewport().SetLayout(scene_viewport::LayoutMode::Four).IsOk());
    ASSERT_TRUE(domain.Viewport().Activate(1).IsOk());
    domain.Viewport().AcknowledgePersistenceWrite();
    RunProductFrame();
    const auto first = domain.Viewport().Pane(0)->geometry.imageRect;
    const auto second = domain.Viewport().Pane(1)->geometry.imageRect;
    const auto third = domain.Viewport().Pane(2)->geometry.imageRect;
    const dgui::Vec2 center{(first.max.x + second.min.x) * 0.5F,
                            (first.max.y + third.min.y) * 0.5F};
    const auto camera = domain.Viewport().Camera(1);
    auto& io = ImGui::GetIO();
    io.AddMousePosEvent(center.x, center.y);
    RunProductFrame();
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
    RunProductFrame();
    ASSERT_TRUE(domain.Viewport().SplitterGesture());
    EXPECT_EQ(domain.Viewport().SplitterGesture()->axes, scene_viewport::SplitterAxes::Both);
    for (const float move : {15.0F, 30.0F, 45.0F}) {
        io.AddMousePosEvent(center.x + move, center.y + move);
        RunProductFrame();
        EXPECT_FALSE(domain.Viewport().PersistenceDirty());
        EXPECT_EQ(domain.Viewport().State().activeSlot, 1U);
        EXPECT_EQ(domain.EditContext().selection.primary, box);
        EXPECT_EQ(domain.Viewport().Camera(1).position, camera.position);
        EXPECT_GT(domain.Viewport().Pane(0)->geometry.imageRect.Width(), first.Width());
        EXPECT_GT(domain.Viewport().Pane(0)->geometry.imageRect.Height(), first.Height());
    }
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
    RunProductFrame();
    EXPECT_FALSE(domain.Viewport().SplitterGesture());
    EXPECT_TRUE(domain.Viewport().PersistenceDirty());
    EXPECT_GT(domain.Viewport().State().fourRatios.x, 0.5F);
    EXPECT_GT(domain.Viewport().State().fourRatios.y, 0.5F);
    domain.Viewport().AcknowledgePersistenceWrite();
    RunProductFrame();
    EXPECT_FALSE(domain.Viewport().PersistenceDirty());
}

TEST_F(EditorCommandMenusTest, SplitterDoubleClickResetsOnlyTheHitAxis) {
    viewportTextureAvailable = true;
    ASSERT_TRUE(domain.Viewport().SetLayout(scene_viewport::LayoutMode::Four).IsOk());
    const std::array intents{scene_viewport::Intent{scene_viewport::ResizeSplitterIntent{
        .phase = scene_viewport::SplitterPhase::Commit,
        .gesture = {.layoutMode = scene_viewport::LayoutMode::Four,
                    .axes = scene_viewport::SplitterAxes::Both,
                    .ratios = {0.3F, 0.7F}}}}};
    ASSERT_TRUE(DispatchSceneViewportIntents(domain.Viewport(), intents,
                                             {.capabilities = {.layoutControl = true}})
                    .IsOk());
    domain.Viewport().AcknowledgePersistenceWrite();
    RunProductFrame();
    const auto first = domain.Viewport().Pane(0)->geometry.imageRect;
    const auto second = domain.Viewport().Pane(1)->geometry.imageRect;
    auto& io = ImGui::GetIO();
    io.AddMousePosEvent((first.max.x + second.min.x) * 0.5F, first.min.y + 80);
    RunProductFrame();
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
    RunProductFrame();
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
    RunProductFrame();
    EXPECT_FALSE(domain.Viewport().PersistenceDirty());
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
    RunProductFrame();
    EXPECT_FLOAT_EQ(domain.Viewport().State().fourRatios.x, 0.5F);
    EXPECT_FLOAT_EQ(domain.Viewport().State().fourRatios.y, 0.7F);
    EXPECT_TRUE(domain.Viewport().PersistenceDirty());
    domain.Viewport().AcknowledgePersistenceWrite();
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
    RunProductFrame();
    EXPECT_FALSE(domain.Viewport().PersistenceDirty());
    EXPECT_FALSE(domain.Viewport().SplitterGesture());
}

TEST_F(EditorCommandMenusTest, ViewportPasteUsesFrozenPointAndMovesRootsAroundTheirMedian) {
    viewportTextureAvailable = true;
    const auto first = sceneWorld.CreateEntity().Unwrap();
    const auto second = sceneWorld.CreateEntity().Unwrap();
    const math::Quat rotation{0, 0, 0.7071067812F, 0.7071067812F};
    ASSERT_TRUE(
        sceneWorld.SetTransform(first, {.position = {10, 0, 0}, .rotation = rotation}).IsOk());
    ASSERT_TRUE(sceneWorld.SetTransform(second, {.position = {12, 0, 0}}).IsOk());
    SelectContextEntities(std::array{first, second});
    RunProductFrame();
    auto camera = domain.Viewport().ActiveCamera();
    camera.position = {0, 5, 10};
    camera.yawRadians = 0;
    camera.pitchRadians = -0.7853981634F;
    ASSERT_TRUE(domain.Viewport().SetCamera(0, camera).IsOk());
    ASSERT_TRUE(domain.BeginFrame(engine).IsOk());
    ASSERT_TRUE(domain.CommandRouter().ExecuteByName("duct.command.edit.copy", services).IsOk());
    ASSERT_TRUE(domain.EndFrame().IsOk());
    const auto rect = domain.Viewport().ActivePane()->geometry.imageRect;
    // The center ray from (0,5,10) at -45 degrees meets y=0 at (0,0,5).
    OpenViewportContext({(rect.min.x + rect.max.x) / 2, (rect.min.y + rect.max.y) / 2});
    camera.position = {20, 5, 10};
    ASSERT_TRUE(domain.Viewport().SetCamera(0, camera).IsOk());
    ClickProductTarget("editor.product.viewport.context_menu.item.edit.paste");
    const auto& copies = domain.EditContext().selection.selected;
    ASSERT_EQ(copies.size(), 2U);
    const auto* a = sceneWorld.GetWorld().TryGetComponent<scene::Transform>(copies[0]);
    const auto* b = sceneWorld.GetWorld().TryGetComponent<scene::Transform>(copies[1]);
    ASSERT_NE(a, nullptr);
    ASSERT_NE(b, nullptr);
    EXPECT_NEAR(a->position.x, -1, 1e-4F);
    EXPECT_NEAR(a->position.y, 0, 1e-4F);
    EXPECT_NEAR(a->position.z, 5, 1e-4F);
    EXPECT_NEAR(b->position.x, 1, 1e-4F);
    EXPECT_NEAR(b->position.y, 0, 1e-4F);
    EXPECT_NEAR(b->position.z, 5, 1e-4F);
    EXPECT_NEAR(a->rotation.z, 0.7071067812F, 1e-5F);
    EXPECT_NEAR(a->rotation.w, 0.7071067812F, 1e-5F);
    EXPECT_NEAR(b->rotation.z, 0, 1e-5F);
    EXPECT_NEAR(b->rotation.w, 1, 1e-5F);
    EXPECT_EQ(sceneWorld.EntityCount(), 4U);
    EXPECT_EQ(domain.EditContext().commandStack.GetUndoCursor(), 1U);
    ClickProductTarget("editor.product.main_menu.Edit.popup.trigger");
    ClickProductTarget("editor.product.main_menu.Edit.popup.item.duct.command.edit.undo");
    EXPECT_EQ(sceneWorld.EntityCount(), 2U);
    EXPECT_FALSE(domain.EditContext().commandStack.CanUndo());
}

TEST_F(EditorCommandMenusTest, ViewportPasteWithoutTargetPointPreservesCopiedWorldPosition) {
    viewportTextureAvailable = true;
    const auto first = sceneWorld.CreateEntity().Unwrap();
    const auto second = sceneWorld.CreateEntity().Unwrap();
    ASSERT_TRUE(sceneWorld.SetTransform(first, {.position = {10, 0, 0}}).IsOk());
    ASSERT_TRUE(sceneWorld.SetTransform(second, {.position = {12, 0, 0}}).IsOk());
    SelectContextEntities(std::array{first, second});
    RunProductFrame();
    auto camera = domain.Viewport().ActiveCamera();
    camera.position = {0, 5, 10};
    camera.yawRadians = 0;
    camera.pitchRadians = 0;
    ASSERT_TRUE(domain.Viewport().SetCamera(0, camera).IsOk());
    ASSERT_TRUE(domain.BeginFrame(engine).IsOk());
    ASSERT_TRUE(domain.CommandRouter().ExecuteByName("duct.command.edit.copy", services).IsOk());
    ASSERT_TRUE(domain.EndFrame().IsOk());
    const auto rect = domain.Viewport().ActivePane()->geometry.imageRect;
    // With no mesh and a horizontal center ray above y=0, there is no target point.
    OpenViewportContext({(rect.min.x + rect.max.x) / 2, (rect.min.y + rect.max.y) / 2});
    ClickProductTarget("editor.product.viewport.context_menu.item.edit.paste");
    const auto& copies = domain.EditContext().selection.selected;
    ASSERT_EQ(copies.size(), 2U);
    EXPECT_EQ(world.TryGetComponent<scene::Transform>(copies[0])->position,
              (math::float3{10, 0, 0}));
    EXPECT_EQ(world.TryGetComponent<scene::Transform>(copies[1])->position,
              (math::float3{12, 0, 0}));
    EXPECT_FALSE(sceneWorld.GetParent(copies[0]));
    EXPECT_FALSE(sceneWorld.GetParent(copies[1]));
    EXPECT_EQ(sceneWorld.EntityCount(), 4U);
    EXPECT_EQ(domain.EditContext().commandStack.GetUndoCursor(), 1U);
}

TEST_F(EditorCommandMenusTest, ViewportContextDeleteRemovesAllSelectedInOneUndoStep) {
    const auto a = sceneWorld.CreateEntity().Unwrap();
    const auto b = sceneWorld.CreateEntity().Unwrap();
    const auto aId = *sceneWorld.GetSceneId(a);
    const auto bId = *sceneWorld.GetSceneId(b);
    SelectContextEntities(std::array{a, b});
    RunProductFrame();
    const auto rect = domain.Viewport().ActivePane()->geometry.imageRect;
    OpenViewportContext({rect.min.x + 4, rect.min.y + 4});
    ClickProductTarget("editor.product.viewport.context_menu.item.duct.command.edit.delete");
    EXPECT_EQ(sceneWorld.EntityCount(), 0U);
    EXPECT_EQ(domain.EditContext().commandStack.GetUndoCursor(), 1U);
    ClickProductTarget("editor.product.main_menu.Edit.popup.trigger");
    ClickProductTarget("editor.product.main_menu.Edit.popup.item.duct.command.edit.undo");
    EXPECT_EQ(sceneWorld.EntityCount(), 2U);
    EXPECT_TRUE(sceneWorld.FindBySceneId(aId).has_value());
    EXPECT_TRUE(sceneWorld.FindBySceneId(bId).has_value());
}

TEST_F(EditorCommandMenusTest, ReservedCommandsAreExactlyTheUnregisteredEntries) {
    std::function<void(std::span<const CommandMenuDescription>)> check;
    check = [&](std::span<const CommandMenuDescription> entries) {
        for (const auto& entry : entries) {
            if (!entry.stableName.empty()) {
                const bool found = domain.Commands().Find(entry.stableName).IsOk();
                EXPECT_EQ(found, !entry.reserved) << entry.stableName;
            }
            check(entry.children);
        }
    };
    check(kMainCommandMenus);
    for (const auto* menu : kContextCommandMenus)
        check(std::span{menu, 1});
}

TEST_F(EditorCommandMenusTest, SettingsTitleDragMovesTheModalAndReopeningCentersIt) {
    ClickProductTarget("editor.global_toolbar.settings");
    RunProductFrame("editor.settings.shell");
    const auto initial = dgui::test::OpenPopupRect();
    ASSERT_TRUE(initial);
    EXPECT_FLOAT_EQ(initial->Width(), 732);
    EXPECT_FLOAT_EQ(initial->Height(), 488);
    auto& io = ImGui::GetIO();
    const float x = initial->min.x + 100, y = initial->min.y + 20;
    io.AddMousePosEvent(x, y);
    RunProductFrame();
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
    RunProductFrame();
    io.AddMousePosEvent(x + 70, y + 40);
    RunProductFrame();
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
    RunProductFrame();
    RunProductFrame();
    const auto moved = dgui::test::OpenPopupRect();
    ASSERT_TRUE(moved);
    EXPECT_NEAR(moved->min.x - initial->min.x, 70, 1);
    EXPECT_NEAR(moved->min.y - initial->min.y, 40, 1);
    ClickProductTarget("editor.settings.shell");
    ASSERT_FALSE(surface->HasModal());
    ClickProductTarget("editor.global_toolbar.settings");
    RunProductFrame();
    const auto reopened = dgui::test::OpenPopupRect();
    ASSERT_TRUE(reopened);
    EXPECT_FLOAT_EQ(reopened->min.x, initial->min.x);
    EXPECT_FLOAT_EQ(reopened->min.y, initial->min.y);
}

TEST_F(EditorCommandMenusTest, SettingsEscapeClosesTheSelectBeforeTheModal) {
    ClickProductTarget("editor.global_toolbar.settings");
    ASSERT_TRUE(surface->HasModal());
    ClickProductTarget("editor.settings.field.9");
    RunProductFrame("editor.settings.field.9.popup.option.125");
    ASSERT_TRUE(observedTarget);
    ASSERT_EQ(GImGui->OpenPopupStack.Size, 2);
    auto& io = ImGui::GetIO();
    io.AddKeyEvent(ImGuiKey_Escape, true);
    RunProductFrame();
    EXPECT_TRUE(surface->HasModal());
    EXPECT_EQ(GImGui->OpenPopupStack.Size, 1);
    io.AddKeyEvent(ImGuiKey_Escape, false);
    RunProductFrame("editor.settings.field.9");
    io.AddKeyEvent(ImGuiKey_Escape, true);
    RunProductFrame();
    EXPECT_FALSE(surface->HasModal());
    EXPECT_EQ(GImGui->OpenPopupStack.Size, 0);
}

TEST_F(EditorCommandMenusTest, SettingsCommandsOpenTheirPageAndModalBlocksTheToolbar) {
    auto file = Build("File");
    auto edit = Build("Edit");
    ASSERT_TRUE(file.IsOk());
    ASSERT_TRUE(edit.IsOk());
    const auto* projectSettings = Find(file.Unwrap(), kProjectSettingsCommand);
    const auto* preferences = Find(edit.Unwrap(), kPreferencesCommand);
    ASSERT_NE(projectSettings, nullptr);
    ASSERT_NE(preferences, nullptr);
    EXPECT_FALSE(projectSettings->disabled);
    EXPECT_FALSE(preferences->disabled);
    EXPECT_EQ(preferences->shortcut, "Ctrl+,");

    ClickProductTarget("editor.product.main_menu.File.popup.trigger");
    ClickProductTarget(
        "editor.product.main_menu.File.popup.item.duct.command.file.project_settings");
    ASSERT_TRUE(surface->HasModal());
    RunProductFrame("settings.aa.taa");
    ClickProductTarget("editor.global_toolbar.workspace.profiler");
    EXPECT_EQ(surface->ActivePage(), WorkspacePage::Scene);
    RunProductFrame("editor.settings.reset_page");
    ASSERT_TRUE(observedTarget);
    const auto modal = dgui::test::OpenPopupRect();
    ASSERT_TRUE(modal);
    EXPECT_FLOAT_EQ(modal->max.x - observedTarget->max.x, 14);
    ClickProductTarget("editor.settings.shell");
    ASSERT_FALSE(surface->HasModal());

    ClickProductTarget("editor.product.main_menu.Edit.popup.trigger");
    ClickProductTarget("editor.product.main_menu.Edit.popup.item.duct.command.edit.preferences");
    ASSERT_TRUE(surface->HasModal());
    RunProductFrame("editor.settings.field.9");
    ASSERT_TRUE(observedTarget);
    EXPECT_FLOAT_EQ(observedTarget->Width(), 180.0F);
    const float controlX = observedTarget->min.x;
    RunProductFrame("editor.settings.shell");
    ASSERT_TRUE(observedTarget);
    auto& mouse = ImGui::GetIO();
    mouse.AddMousePosEvent(observedTarget->min.x - 100.0F,
                           (observedTarget->min.y + observedTarget->max.y) * 0.5F);
    RunProductFrame();
    mouse.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
    RunProductFrame();
    mouse.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
    RunProductFrame();
    mouse.AddInputCharactersUTF8("display adaptive");
    RunProductFrame("editor.settings.field.3");
    ClickProductTarget("editor.settings.nav.3");
    RunProductFrame("editor.settings.field.10");
    ASSERT_TRUE(observedTarget);
    EXPECT_FLOAT_EQ(observedTarget->Width(), 112.0F);
    EXPECT_FLOAT_EQ(observedTarget->min.x, controlX);
    ClickProductTarget("editor.settings.shell");

    ClickProductTarget("editor.global_toolbar.settings");
    ASSERT_TRUE(surface->HasModal());
    RunProductFrame("editor.settings.field.10");
}

TEST_F(EditorCommandMenusTest, LightingOrderAndAutoPreviewCheckUseExistingCommandProjection) {
    const auto scene =
        std::ranges::find(kMainCommandMenus, "Scene", &CommandMenuDescription::label);
    ASSERT_NE(scene, kMainCommandMenus.end());
    const auto lighting =
        std::ranges::find(scene->children, "Lighting", &CommandMenuDescription::label);
    ASSERT_NE(lighting, scene->children.end());
    const std::array labels{
        "Bake", "Bake Lightmaps Only", "Rebuild All", "", "Preview", "Auto Preview",
        "",     "Cancel Bake",         "Clear Baked"};
    ASSERT_EQ(lighting->children.size(), labels.size());
    for (std::size_t i = 0; i < labels.size(); ++i)
        EXPECT_EQ(lighting->children[i].label, labels[i]) << i;
    for (const bool checked : {false, true}) {
        auto tree = BuildProductMenuCommands(*scene, {.autoPreview = checked}, domain.Commands(),
                                             domain.Bindings(), {.services = &services}, true);
        ASSERT_TRUE(tree.IsOk());
        const auto* group = Find(tree.Unwrap(), "Lighting");
        ASSERT_NE(group, nullptr);
        ASSERT_EQ(group->children.size(), labels.size());
        const auto& bake = group->children[0];
        EXPECT_EQ(bake.id, "duct.command.scene.lighting.bake");
        EXPECT_EQ(bake.label, "Bake");
        EXPECT_EQ(group->children[1].id, "duct.command.scene.lighting.bake_lightmaps");
        EXPECT_EQ(group->children[2].id, "duct.command.scene.lighting.rebuild_all");
        EXPECT_EQ(group->children[7].id, "duct.command.scene.lighting.cancel");
        const auto& preview = group->children[4];
        EXPECT_EQ(preview.id, "duct.command.scene.lighting.preview");
        EXPECT_TRUE(preview.shortcut.empty());
        const auto& automatic = group->children[5];
        EXPECT_EQ(automatic.id, "duct.command.scene.lighting.auto");
        EXPECT_EQ(automatic.checked, std::optional{checked});
        EXPECT_FALSE(automatic.disabled);
        EXPECT_TRUE(automatic.shortcut.empty());
        const auto& clear = group->children[8];
        EXPECT_EQ(clear.id, "duct.command.scene.lighting.clear");
        EXPECT_TRUE(clear.disabled);
        EXPECT_EQ(clear.disabledReason, "No baked lighting in this scene");
    }
    const auto active = domain.Documents().ActiveDocument();
    domain.Documents().SetActiveDocument({});
    const auto command = domain.Commands().Find("duct.command.scene.lighting.auto");
    ASSERT_TRUE(command.IsOk());
    const auto unavailable =
        domain.Commands().CanExecute(command.Unwrap(), {.services = &services});
    ASSERT_TRUE(unavailable.IsOk());
    EXPECT_FALSE(unavailable.Unwrap().executable);
    domain.Documents().SetActiveDocument(active);
}

TEST_F(EditorCommandMenusTest, SaveRowShowsCtrlS) {
    auto tree = Build("File");
    ASSERT_TRUE(tree.IsOk()) << tree.GetError().Message();
    const auto* save = Find(tree.Unwrap(), "duct.command.file.save");
    ASSERT_NE(save, nullptr);
    EXPECT_EQ(save->shortcut, "Ctrl+S");
}

TEST_F(EditorCommandMenusTest, ImportSlotShowsWorkspaceChordAndUnavailableReasonWithoutProjection) {
    const auto file = std::ranges::find(kMainCommandMenus, "File", &CommandMenuDescription::label);
    ASSERT_NE(file, kMainCommandMenus.end());
    auto tree = BuildProductMenuCommands(*file, {}, domain.Commands(), domain.Bindings(),
                                         {.services = &services}, true);
    ASSERT_TRUE(tree.IsOk()) << tree.GetError().Message();
    const auto* item = Find(tree.Unwrap(), CommandMenuSlotId(CommandMenuSlot::ImportAsset));
    ASSERT_NE(item, nullptr);
    EXPECT_EQ(item->kind, editor_widgets::CommandMenuItemKind::Command);
    EXPECT_EQ(item->shortcut, "Ctrl+Shift+I");
    EXPECT_TRUE(item->disabled);
    EXPECT_EQ(item->disabledReason, "Open a Content folder in the Asset Browser");
}

TEST_F(EditorCommandMenusTest, ImportSlotProjectsAvailabilityAndWorkspaceChord) {
    const auto file = std::ranges::find(kMainCommandMenus, "File", &CommandMenuDescription::label);
    ASSERT_NE(file, kMainCommandMenus.end());
    for (const bool canImport : {false, true}) {
        const ProductMenuModel model{
            .importAsset = {.executable = canImport,
                            .reason =
                                canImport ? "" : "Open a Content folder in the Asset Browser"}};
        for (const bool interactionEnabled : {false, true}) {
            auto tree = BuildProductMenuCommands(*file, model, domain.Commands(), domain.Bindings(),
                                                 {.services = &services}, interactionEnabled);
            ASSERT_TRUE(tree.IsOk()) << tree.GetError().Message();
            const auto* item = Find(tree.Unwrap(), CommandMenuSlotId(CommandMenuSlot::ImportAsset));
            ASSERT_NE(item, nullptr);
            EXPECT_EQ(item->disabled, !canImport || !interactionEnabled);
            EXPECT_EQ(item->shortcut, "Ctrl+Shift+I");
            if (item->disabled) {
                EXPECT_FALSE(item->disabledReason.empty());
            }
        }
    }
}

TEST_F(EditorCommandMenusTest, ImportSlotClickProducesOneProductSlotIntent) {
    ASSERT_TRUE(DrawImportMenu(true, "test.product.import_menu.item.file.import_asset").IsOk());
    ASSERT_TRUE(observedTarget);
    const auto rect = *observedTarget;
    auto& io = ImGui::GetIO();
    io.AddMousePosEvent((rect.min.x + rect.max.x) * 0.5F, (rect.min.y + rect.max.y) * 0.5F);
    ASSERT_TRUE(DrawImportMenu(false).IsOk());
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
    auto pressed = DrawImportMenu(false);
    ASSERT_TRUE(pressed.IsOk());
    EXPECT_TRUE(pressed.Unwrap().intents.empty());
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
    auto clicked = DrawImportMenu(false);
    ASSERT_TRUE(clicked.IsOk()) << clicked.GetError().Message();
    ASSERT_EQ(clicked.Unwrap().intents.size(), 1U);
    EXPECT_TRUE(std::holds_alternative<ImportAssetIntent>(clicked.Unwrap().intents.front()));
    auto following = DrawImportMenu(false);
    ASSERT_TRUE(following.IsOk());
    EXPECT_TRUE(following.Unwrap().intents.empty());
}

TEST_F(EditorCommandMenusTest, UndoRowShowsCtrlZ) {
    auto tree = Build("Edit");
    ASSERT_TRUE(tree.IsOk()) << tree.GetError().Message();
    const auto* undo = Find(tree.Unwrap(), "duct.command.edit.undo");
    ASSERT_NE(undo, nullptr);
    EXPECT_EQ(undo->shortcut, "Ctrl+Z");
}

TEST_F(EditorCommandMenusTest, RenameRequiresOneSelectionAndDisplaysF2) {
    const auto a = sceneWorld.CreateEntity().Unwrap();
    const auto b = sceneWorld.CreateEntity().Unwrap();
    const std::array entities{a, b};
    SelectContextEntities(entities);
    const auto ids = domain.SceneEdit().SelectedSceneIds();
    auto model = BuildProductMenuModel(*paneRegistry, workspaceSession->AcceptedState(), ids);
    ASSERT_TRUE(model.IsOk());
    const auto menu = std::ranges::find(kMainCommandMenus, "Edit", &CommandMenuDescription::label);
    ASSERT_NE(menu, kMainCommandMenus.end());
    auto tree = BuildProductMenuCommands(*menu, model.Unwrap(), domain.Commands(),
                                         domain.Bindings(), {.services = &services}, true);
    ASSERT_TRUE(tree.IsOk());
    const auto* rename = Find(tree.Unwrap(), "edit.rename_entity");
    ASSERT_NE(rename, nullptr);
    EXPECT_TRUE(rename->disabled);
    EXPECT_EQ(rename->disabledReason, "Select one object");
    EXPECT_EQ(rename->shortcut, "F2");
}

class HierarchyRenameMenuTest : public EditorCommandMenusTest,
                                public ::testing::WithParamInterface<std::string_view> {};
TEST_P(HierarchyRenameMenuTest, StartsNativeHierarchyEditorThroughProductSurface) {
    viewportTextureAvailable = true;
    const auto entity = SpawnContextBox({}, "Original");
    const std::array selected{entity};
    SelectContextEntities(selected);
    RunProductFrame();
    std::string target;
    if (GetParam() == "Edit") {
        ClickProductTarget("editor.product.main_menu.Edit.popup.trigger");
        target = "editor.product.main_menu.Edit.popup.item.edit.rename_entity";
    } else if (GetParam() == "Viewport") {
        OpenViewportContext(ContextPointer({}));
        target = "editor.product.viewport.context_menu.item.edit.rename_entity";
    } else {
        RightClickHierarchy(entity);
        target = "editor.product.hierarchy.context_menu.item.edit.rename_entity";
    }
    ClickProductTarget(target);
    EXPECT_TRUE(surface->HasPendingInputActivation());
    RunProductFrame();
    RunProductFrame();
    ASSERT_NE(GImGui->ActiveId, 0U);
    EXPECT_EQ(GImGui->InputTextState.ID, GImGui->ActiveId);
    EXPECT_EQ(GImGui->InputTextState.TextLen, 8);
    EXPECT_EQ(sceneWorld.GetName(entity), "Original");
}
INSTANTIATE_TEST_SUITE_P(Entries, HierarchyRenameMenuTest,
                         ::testing::Values(std::string_view{"Edit"}, std::string_view{"Viewport"},
                                           std::string_view{"Hierarchy"}));

TEST_F(EditorCommandMenusTest, RenameFromEditMenuRevealsSelectedChildOfCollapsedParent) {
    const auto parent = sceneWorld.CreateEntity().Unwrap();
    const auto child = sceneWorld.CreateEntity().Unwrap();
    ASSERT_TRUE(sceneWorld.SetName(parent, "Parent").IsOk());
    ASSERT_TRUE(sceneWorld.SetName(child, "Child").IsOk());
    ASSERT_TRUE(sceneWorld.SetParent(child, parent).IsOk());
    RunProductFrame();
    const auto parentTarget = HierarchyTarget(parent);
    RunProductFrame(parentTarget);
    ASSERT_TRUE(observedTarget);
    const auto parentRect = *observedTarget;
    auto& io = ImGui::GetIO();
    io.AddMousePosEvent(parentRect.min.x + 28, (parentRect.min.y + parentRect.max.y) * 0.5F);
    RunProductFrame();
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
    RunProductFrame();
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
    RunProductFrame();
    const std::array selected{child};
    SelectContextEntities(selected);
    ClickProductTarget("editor.product.main_menu.Edit.popup.trigger");
    ClickProductTarget("editor.product.main_menu.Edit.popup.item.edit.rename_entity");
    RunProductFrame();
    RunProductFrame();
    ASSERT_NE(GImGui->ActiveId, 0U);
    EXPECT_EQ(GImGui->InputTextState.ID, GImGui->ActiveId);
    EXPECT_EQ(GImGui->InputTextState.TextLen, 5);
    EXPECT_EQ(sceneWorld.GetName(child), "Child");
}

TEST_F(EditorCommandMenusTest, UndoBecomesAvailableAfterUndoableDelete) {
    auto tree = Build("Edit");
    ASSERT_TRUE(tree.IsOk());
    const auto* undo = Find(tree.Unwrap(), "duct.command.edit.undo");
    ASSERT_NE(undo, nullptr);
    EXPECT_TRUE(undo->disabled);
    EXPECT_EQ(undo->disabledReason, "Nothing to undo");
    auto begun = domain.BeginFrame(engine);
    ASSERT_TRUE(begun.IsOk()) << begun.GetError().Message();
    const auto entity = sceneWorld.CreateEntity().Unwrap();
    auto selected =
        domain.SceneEdit().RequestSelection({.targets = {*sceneWorld.GetSceneId(entity)}});
    ASSERT_TRUE(selected.IsOk()) << selected.GetError().Message();
    ASSERT_TRUE(domain.CommandRouter().ExecuteByName("duct.command.edit.delete", services).IsOk());
    auto after = Build("Edit");
    ASSERT_TRUE(after.IsOk());
    const auto* available = Find(after.Unwrap(), "duct.command.edit.undo");
    ASSERT_NE(available, nullptr);
    EXPECT_FALSE(available->disabled);
    EXPECT_TRUE(available->disabledReason.empty());
    ASSERT_TRUE(domain.EndFrame().IsOk());
}

TEST_F(EditorCommandMenusTest, ReservedRowClickProducesNoActivatedId) {
    auto tree = Build("File");
    ASSERT_TRUE(tree.IsOk());
    const auto* reserved = Find(tree.Unwrap(), "duct.command.file.new_scene");
    ASSERT_NE(reserved, nullptr);
    ASSERT_TRUE(reserved->disabled);
    ASSERT_EQ(reserved->disabledReason, "Not available yet");
    ASSERT_TRUE(
        DrawMenu(tree.Unwrap(), true, "test.product.command_menu.item." + std::string(reserved->id))
            .IsOk());
    ASSERT_TRUE(observedTarget.has_value());
    const auto rect = *observedTarget;
    const dgui::Vec2 point{(rect.min.x + rect.max.x) * 0.5F, (rect.min.y + rect.max.y) * 0.5F};
    auto& io = ImGui::GetIO();
    io.AddMousePosEvent(point.x, point.y);
    ASSERT_TRUE(DrawMenu(tree.Unwrap(), false).IsOk());
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
    ASSERT_TRUE(DrawMenu(tree.Unwrap(), false).IsOk());
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
    auto clicked = DrawMenu(tree.Unwrap(), false);
    ASSERT_TRUE(clicked.IsOk());
    EXPECT_FALSE(clicked.Unwrap().activatedId.has_value());
}

TEST_F(EditorCommandMenusTest, SaveRowClickCommitsOneAuthoredSceneSave) {
    // Warm the catalog before counting authored commits; the initial query has no receipt id.
    RunProductFrame();
    const auto before = domain.ProjectAssets().OperationReceipt().operationId;
    ClickProductTarget("editor.product.main_menu.File.popup.trigger");
    ClickProductTarget("editor.product.main_menu.File.popup.item.duct.command.file.save");
    const auto saves = domain.ProjectAssets().OperationReceipt().operationId - before;
    EXPECT_EQ(saves, 1U);
    EXPECT_TRUE(std::filesystem::exists(project.contentRoot / "Main.ductscene"));
}

TEST_F(EditorCommandMenusTest, SceneActionGroupsAreAccessibleInMainAndContextMenus) {
    const std::array cases{std::pair{"Create", "Mesh"},
                           std::pair{"Create", "Environment"},
                           std::pair{"Object", "Transform"},
                           std::pair{"Object", "Parent"},
                           std::pair{"Viewport Empty", "Create"},
                           std::pair{"Viewport Selected", "Transform"},
                           std::pair{"Viewport Selected", "Parent"},
                           std::pair{"Hierarchy Row", "Create"},
                           std::pair{"Hierarchy Row", "Parent"},
                           std::pair{"Hierarchy Empty", "Create"}};
    for (const auto& [menuLabel, groupLabel] : cases) {
        SCOPED_TRACE(menuLabel);
        SCOPED_TRACE(groupLabel);
        const CommandMenuDescription* menu = nullptr;
        const auto found =
            std::ranges::find(kMainCommandMenus, menuLabel, &CommandMenuDescription::label);
        if (found != kMainCommandMenus.end())
            menu = &*found;
        for (const auto* contextMenu : kContextCommandMenus)
            if (contextMenu->label == menuLabel)
                menu = contextMenu;
        ASSERT_NE(menu, nullptr);
        auto tree = BuildCommandMenu(menu->children, domain.Commands(), domain.Bindings(),
                                     {.services = &services});
        ASSERT_TRUE(tree.IsOk()) << tree.GetError().Message();
        const auto* group = Find(tree.Unwrap(), groupLabel);
        ASSERT_NE(group, nullptr);
        EXPECT_FALSE(group->disabled);
        EXPECT_EQ(group->kind, editor_widgets::CommandMenuItemKind::Group);
        if (menuLabel == std::string_view{"Viewport Empty"} ||
            menuLabel == std::string_view{"Hierarchy Empty"}) {
            const auto environment = std::ranges::find(group->children, "Environment",
                                                       &editor_widgets::CommandMenuItem::id);
            ASSERT_NE(environment, group->children.end());
            EXPECT_FALSE(environment->disabled);
            EXPECT_EQ(environment->kind, editor_widgets::CommandMenuItemKind::Group);
        }
    }
}

TEST_F(EditorCommandMenusTest, EnvironmentMenusCreateOrSelectWithOneUndoableEdit) {
    RunProductFrame();
    ClickProductTarget("editor.product.main_menu.Scene.popup.trigger");
    ClickProductTarget("editor.product.main_menu.Scene.popup.item.duct.command.scene.environment");
    ASSERT_EQ(sceneWorld.EntityCount(), 1U);
    const auto first = domain.EditContext().selection.primary;
    ASSERT_TRUE(first);
    const auto id = sceneWorld.GetSceneId(*first);
    ASSERT_TRUE(id);
    const auto* firstSky = world.TryGetComponent<scene::EnvironmentComponent>(*first);
    ASSERT_NE(firstSky, nullptr);
    EXPECT_EQ(firstSky->skyMode, scene::SkyMode::Physical);
    EXPECT_TRUE(firstSky->isActive);
    EXPECT_EQ(domain.EditContext().commandStack.GetUndoCursor(), 1U);

    ClickProductTarget("editor.product.main_menu.Create.popup.trigger");
    HoverProductTarget("editor.product.main_menu.Create.popup.item.Environment");
    ClickProductTarget("editor.product.main_menu.Create.popup.group.Environment.item."
                       "duct.command.create.environment.environment");
    ASSERT_EQ(sceneWorld.EntityCount(), 2U);
    const auto alternate = domain.EditContext().selection.primary;
    ASSERT_TRUE(alternate);
    EXPECT_NE(alternate, first);
    const auto* nextSky = world.TryGetComponent<scene::EnvironmentComponent>(*alternate);
    ASSERT_NE(nextSky, nullptr);
    EXPECT_FALSE(nextSky->isActive);
    EXPECT_EQ(nextSky->skyMode, scene::SkyMode::Physical);

    ClickProductTarget("editor.product.main_menu.Scene.popup.trigger");
    ClickProductTarget("editor.product.main_menu.Scene.popup.item.duct.command.scene.environment");
    EXPECT_EQ(domain.EditContext().selection.primary, first);
    EXPECT_EQ(domain.EditContext().commandStack.GetUndoCursor(), 2U);
    ClickProductTarget("editor.product.main_menu.Edit.popup.trigger");
    ClickProductTarget("editor.product.main_menu.Edit.popup.item.duct.command.edit.undo");
    EXPECT_EQ(sceneWorld.EntityCount(), 1U);
    ClickProductTarget("editor.product.main_menu.Edit.popup.trigger");
    ClickProductTarget("editor.product.main_menu.Edit.popup.item.duct.command.edit.undo");
    EXPECT_EQ(sceneWorld.EntityCount(), 0U);
    ClickProductTarget("editor.product.main_menu.Edit.popup.trigger");
    ClickProductTarget("editor.product.main_menu.Edit.popup.item.duct.command.edit.redo");
    const auto restored = sceneWorld.FindBySceneId(*id);
    ASSERT_TRUE(restored);
    const auto* restoredSky = world.TryGetComponent<scene::EnvironmentComponent>(*restored);
    ASSERT_NE(restoredSky, nullptr);
    EXPECT_EQ(restoredSky->skyMode, scene::SkyMode::Physical);
    EXPECT_TRUE(restoredSky->isActive);
}

TEST_F(EditorCommandMenusTest, IrradianceVolumeCreateSelectsDefaultBoxAndSupportsUndo) {
    RunProductFrame();
    ClickProductTarget("editor.product.main_menu.Create.popup.trigger");
    HoverProductTarget("editor.product.main_menu.Create.popup.item.Environment");
    ClickProductTarget("editor.product.main_menu.Create.popup.group.Environment.item."
                       "duct.command.create.environment.irradiance_volume");
    ASSERT_EQ(sceneWorld.EntityCount(), 1U);
    const auto entity = *domain.EditContext().selection.primary;
    EXPECT_EQ(sceneWorld.GetName(entity), "Irradiance Volume");
    ASSERT_NE(world.TryGetComponent<scene::IrradianceVolume>(entity), nullptr);
    const auto* transform = world.TryGetComponent<scene::Transform>(entity);
    ASSERT_NE(transform, nullptr);
    EXPECT_EQ(transform->scale, (math::float3{10, 4, 10}));
    EXPECT_EQ(transform->position, math::float3{});
    ClickProductTarget("editor.product.main_menu.Edit.popup.trigger");
    ClickProductTarget("editor.product.main_menu.Edit.popup.item.duct.command.edit.undo");
    EXPECT_EQ(sceneWorld.EntityCount(), 0U);
    ClickProductTarget("editor.product.main_menu.Edit.popup.trigger");
    ClickProductTarget("editor.product.main_menu.Edit.popup.item.duct.command.edit.redo");
    EXPECT_EQ(sceneWorld.EntityCount(), 1U);
}

TEST_F(EditorCommandMenusTest, IrradianceInspectorFitsRenderableBoundsAsOneUndoStep) {
    const auto mesh = SpawnContextBox({3, 7, -2}, "Architecture");
    ASSERT_TRUE(
        sceneWorld.SetTransform(mesh, {.position = {3, 7, -2}, .scale = {30, 14, 20}}).IsOk());
    RunProductFrame();
    ClickProductTarget("editor.product.main_menu.Create.popup.trigger");
    HoverProductTarget("editor.product.main_menu.Create.popup.item.Environment");
    ClickProductTarget("editor.product.main_menu.Create.popup.group.Environment.item."
                       "duct.command.create.environment.irradiance_volume");
    const auto entity = *domain.EditContext().selection.primary;
    InspectorUiState inspectorState;
    const auto projectInspector = [&] {
        scene::ComputeWorldTransforms(world).OnUpdate();
        const auto snapshot = CaptureProductFrameSnapshot(domain).Unwrap();
        const InspectorUiState state;
        return InspectorProjection::Project({.sceneWorld = &sceneWorld,
                                             .reflection = domain.Reflection(),
                                             .frame = snapshot.View(),
                                             .uiState = &state});
    };
    auto before = projectInspector();
    ASSERT_TRUE(before.IsOk()) << FormatError(before.GetError());
    const auto section = std::ranges::find(before.Unwrap().Model().sections, "Irradiance Volume",
                                           &inspector::SectionModel::title);
    ASSERT_NE(section, before.Unwrap().Model().sections.end());
    ASSERT_EQ(section->rows.size(), 6U);
    EXPECT_EQ(before.Unwrap().Model().sections.front().title, "Irradiance Volume");
    EXPECT_EQ(std::get<inspector::TextRowModel>(section->rows[0]).label, "Irradiance");
    EXPECT_EQ(std::get<inspector::TextRowModel>(section->rows[0]).value, "Not baked");
    const auto* spacing = std::get_if<inspector::FloatRowModel>(&section->rows[1]);
    ASSERT_NE(spacing, nullptr);
    EXPECT_EQ(spacing->label, "Probe Spacing");
    EXPECT_EQ(spacing->minimum, .25F);
    EXPECT_EQ(spacing->maximum, 8.0F);
    EXPECT_EQ(spacing->unit, editor_widgets::NumberUnit::Metres);
    const auto* axisScale = std::get_if<inspector::Float3RowModel>(&section->rows[2]);
    ASSERT_NE(axisScale, nullptr);
    EXPECT_EQ(axisScale->label, "Spacing Scale");
    EXPECT_EQ(axisScale->value, (math::float3{1, 1, 1}));
    EXPECT_EQ(axisScale->unit, editor_widgets::NumberUnit::None);
    EXPECT_EQ(std::get<inspector::TextRowModel>(section->rows[3]).label, "Probes");
    EXPECT_EQ(std::get<inspector::TextRowModel>(section->rows[4]).label, "Invalid Probes");
    EXPECT_EQ(std::get<inspector::TextRowModel>(section->rows[4]).value, "—");
    const auto& fit = std::get<inspector::ActionRowModel>(section->rows[5]);
    EXPECT_EQ(fit.label, "Bounds");
    const auto originalTransform = *world.TryGetComponent<scene::Transform>(entity);
    const auto undo = domain.EditContext().commandStack.GetUndoCursor();
    ASSERT_TRUE(domain.BeginFrame(engine).IsOk());
    InspectorIntentDispatcher dispatcher;
    const std::array<inspector::Intent, 1> intents{inspector::InvokeActionIntent{fit.key}};
    ASSERT_TRUE(RouteInspectorIntents({.dispatcher = &dispatcher,
                                       .state = &inspectorState,
                                       .projection = &before.Unwrap(),
                                       .sceneEdit = &domain.SceneEdit(),
                                       .intents = intents,
                                       .reflection = domain.Reflection(),
                                       .domain = &domain})
                    .IsOk());
    ASSERT_TRUE(domain.EndFrame().IsOk());
    const auto* transform = world.TryGetComponent<scene::Transform>(entity);
    ASSERT_NE(transform, nullptr);
    EXPECT_EQ(transform->position, (math::float3{3, 7, -2}));
    EXPECT_EQ(transform->scale, (math::float3{34, 18, 24}));
    EXPECT_EQ(domain.EditContext().commandStack.GetUndoCursor(), undo + 1);
    auto after = projectInspector();
    ASSERT_TRUE(after.IsOk());
    const auto fitted = std::ranges::find(after.Unwrap().Model().sections, "Irradiance Volume",
                                          &inspector::SectionModel::title);
    EXPECT_EQ(std::get<inspector::TextRowModel>(fitted->rows[3]).value, "1,836");
    world.TryGetComponent<scene::IrradianceVolume>(entity)->spacing = 3;
    EXPECT_EQ(world.TryGetComponent<scene::Transform>(entity)->scale, (math::float3{34, 18, 24}));
    ClickProductTarget("editor.product.main_menu.Edit.popup.trigger");
    ClickProductTarget("editor.product.main_menu.Edit.popup.item.duct.command.edit.undo");
    const auto* restored = world.TryGetComponent<scene::Transform>(entity);
    EXPECT_EQ(restored->position, originalTransform.position);
    EXPECT_EQ(restored->rotation, originalTransform.rotation);
    EXPECT_EQ(restored->scale, originalTransform.scale);
    world.TryGetComponent<scene::IrradianceVolume>(entity)->spacing = .25F;
    ASSERT_TRUE(sceneWorld
                    .SetTransform(entity, {.rotation = math::Quat::FromEuler(.2F, .3F, 0),
                                           .scale = {64, 64, 64}})
                    .IsOk());
    auto rejected = projectInspector();
    ASSERT_TRUE(rejected.IsOk());
    const auto invalid = std::ranges::find(rejected.Unwrap().Model().sections, "Irradiance Volume",
                                           &inspector::SectionModel::title);
    ASSERT_EQ(invalid->rows.size(), 7U);
    const auto& count = std::get<inspector::TextRowModel>(invalid->rows[3]);
    EXPECT_TRUE(count.error);
    EXPECT_EQ(count.value, "16,777,216 · Limit 32,768");
    EXPECT_EQ(std::get<inspector::TextRowModel>(invalid->rows[6]).value,
              "Rotation ignored. The volume is always axis-aligned.");
}

TEST_F(EditorCommandMenusTest, IrradianceBoxRequiresSelectionAndViewportVisibility) {
    viewportTextureAvailable = true;
    const auto entity = sceneWorld.CreateEntity().Unwrap();
    ASSERT_TRUE(world.AddComponent<scene::IrradianceVolume>(entity).IsOk());
    ASSERT_TRUE(
        sceneWorld.SetTransform(entity, {.position = {1, .8F, 0}, .scale = {2, 2, 2}}).IsOk());
    scene::ComputeWorldTransforms(world).OnUpdate();
    auto camera = domain.Viewport().Camera(0);
    camera.position = {0, 1, 12};
    camera.yawRadians = camera.pitchRadians = 0;
    ASSERT_TRUE(domain.Viewport().SetCamera(0, camera).IsOk());
    for (int phase = 0; phase < 3; ++phase) {
        SCOPED_TRACE(phase);
        if (phase == 1)
            SelectContextEntities(std::array{entity});
        if (phase == 2)
            domain.Viewport().SetIrradianceVolumesVisible(0, false);
        RunProductFrame();
        ASSERT_TRUE(domain.BeginFrame(engine).IsOk());
        const auto bounds = domain.VolumeBounds(0);
        ASSERT_EQ(bounds.size(), phase == 1 ? 1U : 0U);
        if (!bounds.empty()) {
            EXPECT_EQ(bounds.front().bounds.min.x, 0);
            EXPECT_FLOAT_EQ(bounds.front().bounds.min.y, -.2F);
            EXPECT_EQ(bounds.front().bounds.min.z, -1);
            EXPECT_EQ(bounds.front().bounds.max, (math::float3{2, 1.8F, 1}));
        }
        ASSERT_TRUE(domain.EndFrame().IsOk());
        HoverProductTarget("editor.scene_viewport.layout");
        const auto* native = ImGui::GetCurrentContext()->HoveredWindow;
        ASSERT_NE(native, nullptr);
        const auto corner = ContextPointer({2, 1.8F, 1});
        bool drawn = false;
        for (const auto& vertex : native->DrawList->VtxBuffer)
            if ((vertex.col >> 24) != 0 && std::abs(vertex.pos.x - corner.x) < 2 &&
                std::abs(vertex.pos.y - corner.y) < 2)
                drawn = true;
        EXPECT_FALSE(drawn) << "Volume edges must not bypass scene depth through the UI canvas";
    }
}

TEST_F(EditorCommandMenusTest, IrradianceRotationWarningKeepsPropertyIdentityAcrossFrames) {
    const auto entity = sceneWorld.CreateEntity().Unwrap();
    ASSERT_TRUE(world.AddComponent<scene::IrradianceVolume>(entity).IsOk());
    SelectContextEntities(std::array{entity});
    InspectorUiState state;
    const auto projectInspector = [&] {
        scene::ComputeWorldTransforms(world).OnUpdate();
        const auto snapshot = CaptureProductFrameSnapshot(domain).Unwrap();
        return InspectorProjection::Project({.sceneWorld = &sceneWorld,
                                             .reflection = domain.Reflection(),
                                             .frame = snapshot.View(),
                                             .uiState = &state});
    };
    const auto rotationKey = [](const auto& projection) {
        const auto& sections = projection.Model().sections;
        const auto section =
            std::ranges::find(sections, "Transform", &inspector::SectionModel::title);
        return std::get<inspector::RotationRowModel>(section->rows[1]).key;
    };
    auto before = projectInspector();
    ASSERT_TRUE(before.IsOk());
    const auto key = rotationKey(before.Unwrap());
    const inspector::OwnerObservation owner{
        .paneDrawn = true, .observedKey = key, .pointerInsideControl = true, .ownsEditFocus = true};
    ASSERT_TRUE(domain.BeginFrame(engine).IsOk());
    const std::array<inspector::Intent, 2> preview{
        inspector::EditPropertyIntent{key, inspector::PropertyEditPhase::Begin,
                                      math::Quat::Identity()},
        inspector::EditPropertyIntent{key, inspector::PropertyEditPhase::Update,
                                      math::Quat::FromEuler(.01F, 0, 0)}};
    ASSERT_TRUE(domain.SceneEdit()
                    .DispatchInspector(preview, owner, before.Unwrap(), *domain.Reflection())
                    .IsOk());
    ASSERT_TRUE(domain.EndFrame().IsOk());
    ASSERT_TRUE(domain.BeginFrame(engine).IsOk());
    auto during = projectInspector();
    ASSERT_TRUE(during.IsOk());
    const std::array<inspector::Intent, 1> commit{inspector::EditPropertyIntent{
        key, inspector::PropertyEditPhase::Commit, math::Quat::FromEuler(.01F, 0, 0)}};
    ASSERT_TRUE(domain.SceneEdit()
                    .DispatchInspector(commit, owner, during.Unwrap(), *domain.Reflection())
                    .IsOk());
    ASSERT_TRUE(domain.EndFrame().IsOk());
    for (int frame = 0; frame < 5; ++frame) {
        SCOPED_TRACE(frame);
        RunProductFrame();
        auto projected = projectInspector();
        ASSERT_TRUE(projected.IsOk());
        EXPECT_EQ(rotationKey(projected.Unwrap()), key);
        const auto& sections = projected.Unwrap().Model().sections;
        const auto section =
            std::ranges::find(sections, "Irradiance Volume", &inspector::SectionModel::title);
        ASSERT_NE(section, sections.end());
        ASSERT_EQ(section->rows.size(), 7U);
        EXPECT_EQ(std::get<inspector::TextRowModel>(section->rows.back()).value,
                  "Rotation ignored. The volume is always axis-aligned.");
    }
}

TEST_F(EditorCommandMenusTest, VolumeBoundsRespectSelectionAndEachViewsShowFlags) {
    const auto gi = sceneWorld.CreateEntity().Unwrap();
    const auto reflection = sceneWorld.CreateEntity().Unwrap();
    ASSERT_TRUE(world.AddComponent<scene::IrradianceVolume>(gi).IsOk());
    ASSERT_TRUE(world.AddComponent<scene::ReflectionProbe>(reflection).IsOk());
    ASSERT_TRUE(
        sceneWorld.SetTransform(reflection, {.position = {1, 2, 3}, .scale = {4, 6, 8}}).IsOk());
    scene::ComputeWorldTransforms(world).OnUpdate();
    ASSERT_TRUE(domain.Viewport().SetLayout(scene_viewport::LayoutMode::TwoColumns).IsOk());
    ASSERT_TRUE(domain.BeginFrame(engine).IsOk());
    EXPECT_TRUE(domain.VolumeBounds(0).empty());
    ASSERT_TRUE(domain.EndFrame().IsOk());
    SelectContextEntities(std::array{gi, reflection});
    ASSERT_TRUE(domain.BeginFrame(engine).IsOk());
    const auto bounds = domain.VolumeBounds(0);
    ASSERT_EQ(bounds.size(), 3U);
    EXPECT_EQ(bounds[1].bounds.min, (math::float3{-1, -1, -1}));
    EXPECT_EQ(bounds[1].bounds.max, (math::float3{3, 5, 7}));
    EXPECT_EQ(bounds[2].bounds.min, (math::float3{-.5F, -.5F, -.5F}));
    EXPECT_EQ(bounds[2].bounds.max, (math::float3{2.5F, 4.5F, 6.5F}));
    domain.Viewport().SetIrradianceVolumesVisible(0, false);
    EXPECT_EQ(domain.VolumeBounds(0).size(), 2U);
    domain.Viewport().SetReflectionProbesVisible(0, false);
    EXPECT_EQ(domain.VolumeBounds(0).size(), 2U); // Reflection Probes controls spheres, not boxes.
    EXPECT_EQ(domain.VolumeBounds(1).size(), 3U);
    ASSERT_TRUE(
        domain.SceneEdit().SetEntityVisible(*sceneWorld.GetSceneId(reflection), false).IsOk());
    EXPECT_TRUE(domain.VolumeBounds(0).empty());
    EXPECT_EQ(domain.VolumeBounds(1).size(), 1U);
    domain.Viewport().SetPrimaryOnly(true);
    EXPECT_TRUE(domain.VolumeBounds(1).empty());
    ASSERT_TRUE(domain.EndFrame().IsOk());
}

TEST_F(EditorCommandMenusTest, IrradianceShowIsPerViewportAndDoesNotEnterSceneHistory) {
    viewportTextureAvailable = true;
    RunProductFrame();
    ClickProductTarget("editor.scene_viewport.layout");
    ClickProductTarget("editor.scene_viewport.layout.popup.option.Four");
    const auto undo = domain.EditContext().commandStack.GetUndoCursor();
    const auto source = domain.EditContext().commandStack.SourceEditSequence();
    EXPECT_TRUE(domain.Viewport().IrradianceVolumesVisible(0));
    EXPECT_TRUE(domain.Viewport().IrradianceVolumesVisible(1));
    ClickProductTarget("editor.scene_viewport.show.0");
    ClickProductTarget("editor.scene_viewport.show.0.popup.item.irradiance_volumes");
    EXPECT_FALSE(domain.Viewport().IrradianceVolumesVisible(0));
    EXPECT_TRUE(domain.Viewport().IrradianceVolumesVisible(1));
    EXPECT_TRUE(domain.Viewport().ReflectionProbesVisible(0));
    EXPECT_EQ(domain.EditContext().commandStack.GetUndoCursor(), undo);
    EXPECT_EQ(domain.EditContext().commandStack.SourceEditSequence(), source);
}

TEST_F(EditorCommandMenusTest, VolumeBoundsShowIsPerViewAndSurvivesSelectionChanges) {
    viewportTextureAvailable = true;
    const auto gi = sceneWorld.CreateEntity().Unwrap();
    const auto reflection = sceneWorld.CreateEntity().Unwrap();
    ASSERT_TRUE(world.AddComponent<scene::IrradianceVolume>(gi).IsOk());
    ASSERT_TRUE(world.AddComponent<scene::ReflectionProbe>(reflection).IsOk());
    ASSERT_TRUE(sceneWorld.SetTransform(reflection, {.scale = {4, 4, 4}}).IsOk());
    scene::ComputeWorldTransforms(world).OnUpdate();
    SelectContextEntities(std::array{gi});
    RunProductFrame();
    ClickProductTarget("editor.scene_viewport.layout");
    ClickProductTarget("editor.scene_viewport.layout.popup.option.Four");
    const auto undo = domain.EditContext().commandStack.GetUndoCursor();
    const auto source = domain.EditContext().commandStack.SourceEditSequence();
    ASSERT_TRUE(domain.BeginFrame(engine).IsOk());
    EXPECT_EQ(domain.VolumeBounds(0).size(), 1U);
    ASSERT_TRUE(domain.EndFrame().IsOk());
    ClickProductTarget("editor.scene_viewport.show.0");
    ClickProductTarget("editor.scene_viewport.show.0.popup.item.volume_bounds");
    ASSERT_TRUE(domain.BeginFrame(engine).IsOk());
    EXPECT_TRUE(domain.VolumeBounds(0).empty());
    EXPECT_EQ(domain.VolumeBounds(1).size(), 1U);
    EXPECT_FALSE(domain.Viewport().BoundsVisible(0));
    ASSERT_TRUE(domain.EndFrame().IsOk());
    SelectContextEntities(std::array{reflection});
    RunProductFrame();
    ASSERT_TRUE(domain.BeginFrame(engine).IsOk());
    EXPECT_TRUE(domain.VolumeBounds(0).empty());
    EXPECT_EQ(domain.VolumeBounds(1).size(), 2U);
    ASSERT_TRUE(domain.EndFrame().IsOk());
    ClickProductTarget("editor.scene_viewport.show.0");
    ClickProductTarget("editor.scene_viewport.show.0.popup.item.volume_bounds");
    ASSERT_TRUE(domain.BeginFrame(engine).IsOk());
    EXPECT_EQ(domain.VolumeBounds(0).size(), 2U);
    EXPECT_EQ(domain.EditContext().commandStack.GetUndoCursor(), undo);
    EXPECT_EQ(domain.EditContext().commandStack.SourceEditSequence(), source);
    ASSERT_TRUE(domain.EndFrame().IsOk());
}

TEST_F(EditorCommandMenusTest, ReflectionProbeIsReachableThroughCreateEnvironmentMenu) {
    ASSERT_EQ(sceneWorld.EntityCount(), 0U);
    RunProductFrame();
    ClickProductTarget("editor.product.main_menu.Create.popup.trigger");
    HoverProductTarget("editor.product.main_menu.Create.popup.item.Environment");
    ClickProductTarget("editor.product.main_menu.Create.popup.group.Environment.item."
                       "duct.command.create.environment.reflection_probe");
    ASSERT_EQ(sceneWorld.EntityCount(), 1U);
    const auto& selection = domain.EditContext().selection;
    ASSERT_TRUE(selection.primary.has_value());
    EXPECT_NE(world.TryGetComponent<scene::ReflectionProbe>(*selection.primary), nullptr);
    const auto probe = *selection.primary;
    const auto id = *sceneWorld.GetSceneId(probe);
    ASSERT_TRUE(sceneWorld.SetName(probe, "Courtyard").IsOk());
    for (const bool hasLight : {false, true}) {
        SCOPED_TRACE(hasLight);
        if (hasLight)
            ASSERT_TRUE(world.AddComponent<scene::DirectionalLight>(probe).IsOk());
        auto snapshot = CaptureProductFrameSnapshot(domain).Unwrap();
        const HierarchyUiState state;
        auto hierarchy = HierarchyProjection::Project(
            {.sceneWorld = &sceneWorld, .frame = snapshot.View(), .uiState = &state});
        ASSERT_TRUE(hierarchy.IsOk()) << hierarchy.GetError().Message();
        bool found = false;
        for (const auto& row : hierarchy.Unwrap().Model().rows) {
            if (hierarchy.Unwrap().Resolve(row.key).Unwrap().entity == id) {
                found = true;
                EXPECT_EQ(row.kind, hasLight ? hierarchy::RowKind::Light
                                             : hierarchy::RowKind::ReflectionProbe);
            }
        }
        ASSERT_TRUE(found);
        const auto rowTarget = HierarchyTarget(probe);
        HoverProductTarget(rowTarget);
        RunProductFrame(rowTarget);
        ASSERT_TRUE(observedTarget.has_value()) << rowTarget;
        const auto* native = ImGui::GetCurrentContext()->HoveredWindow;
        ASSERT_NE(native, nullptr);
        const auto icon = fixture.icons
                              .Icon(hasLight ? ui_theme::EditorIconRole::EditorLight
                                             : ui_theme::EditorIconRole::EditorReflectionProbe)
                              .Unwrap();
        const auto drawn = dgui::test::FindWindowIconRect(
            native->Name, {icon.uv.u0, icon.uv.v0, icon.uv.u1, icon.uv.v1}, *observedTarget);
        ASSERT_TRUE(drawn.has_value()) << "Hierarchy must draw the component identity SVG";
        EXPECT_FLOAT_EQ(drawn->Width(), 15);
        EXPECT_FLOAT_EQ(drawn->Height(), 15);
    }
}

TEST_F(EditorCommandMenusTest, SceneEntityIdentityMatchesHierarchyDrawingAndInspector) {
    using Kind = hierarchy::RowKind;
    using Role = ui_theme::EditorIconRole;
    const auto created = sceneWorld.CreateEntity();
    ASSERT_TRUE(created.IsOk());
    const auto entity = created.Unwrap();
    SelectContextEntities(std::array{entity});
    const auto id = *sceneWorld.GetSceneId(entity);
    RunProductFrame();
    const auto target = HierarchyTarget(entity);
    HoverProductTarget(target);

    const auto verify = [&]<typename... Components>(Kind kind, Role role) {
        SCOPED_TRACE(static_cast<int>(kind));
        ASSERT_TRUE((world.AddComponent<Components>(entity).IsOk() && ...));
        const auto snapshot = CaptureProductFrameSnapshot(domain).Unwrap();
        const HierarchyUiState hierarchyState;
        const auto rows = HierarchyProjection::Project(
            {.sceneWorld = &sceneWorld, .frame = snapshot.View(), .uiState = &hierarchyState});
        ASSERT_TRUE(rows.IsOk()) << FormatError(rows.GetError());
        const auto& projected = rows.Unwrap();
        const auto row = std::ranges::find_if(projected.Model().rows, [&](const auto& candidate) {
            return projected.Resolve(candidate.key).Unwrap().entity == id;
        });
        ASSERT_NE(row, projected.Model().rows.end());
        EXPECT_EQ(row->kind, kind);

        const InspectorUiState inspectorState;
        const auto inspector = InspectorProjection::Project({.sceneWorld = &sceneWorld,
                                                             .reflection = domain.Reflection(),
                                                             .frame = snapshot.View(),
                                                             .uiState = &inspectorState});
        ASSERT_TRUE(inspector.IsOk()) << FormatError(inspector.GetError());
        EXPECT_EQ(inspector.Unwrap().Model().identity.icon, role);

        RunProductFrame(target);
        ASSERT_TRUE(observedTarget.has_value());
        const auto* window = ImGui::GetCurrentContext()->HoveredWindow;
        ASSERT_NE(window, nullptr);
        const auto icon = fixture.icons.Icon(role);
        ASSERT_TRUE(icon.IsOk()) << FormatError(icon.GetError());
        const auto [u0, v0, u1, v1] = icon.Unwrap().uv;
        const auto drawn =
            dgui::test::FindWindowIconRect(window->Name, {u0, v0, u1, v1}, *observedTarget);
        ASSERT_TRUE(drawn.has_value());
        EXPECT_EQ(drawn->Width(), 15.0F);
        EXPECT_EQ(drawn->Height(), 15.0F);
        ASSERT_TRUE((world.RemoveComponent<Components>(entity).IsOk() && ...));
    };
    using scene::DirectionalLight, scene::EnvironmentComponent, scene::IrradianceVolume,
        scene::MeshRenderer, scene::PointLight, scene::RectangleLight, scene::ReflectionProbe,
        scene::SpotLight;
    verify(Kind::Object, Role::EditorObject);
    verify.operator()<MeshRenderer>(Kind::Geometry, Role::EditorGeometry);
    verify.operator()<camera::CameraComponent>(Kind::Camera, Role::EditorCamera);
    verify.operator()<EnvironmentComponent>(Kind::Environment, Role::EditorEnvironment);
    verify.operator()<DirectionalLight>(Kind::Light, Role::EditorLight);
    verify.operator()<PointLight>(Kind::PointLight, Role::EditorPointLight);
    verify.operator()<SpotLight>(Kind::SpotLight, Role::EditorSpotLight);
    verify.operator()<RectangleLight>(Kind::RectangleLight, Role::EditorAreaLight);
    verify.operator()<ReflectionProbe>(Kind::ReflectionProbe, Role::EditorReflectionProbe);
    verify.operator()<IrradianceVolume>(Kind::IrradianceVolume, Role::EditorIrradianceVolume);
    verify.operator()<DirectionalLight, MeshRenderer>(Kind::Light, Role::EditorLight);
    verify.operator()<camera::CameraComponent, MeshRenderer>(Kind::Camera, Role::EditorCamera);
    verify.operator()<EnvironmentComponent, MeshRenderer>(Kind::Environment,
                                                          Role::EditorEnvironment);
    verify.operator()<ReflectionProbe, MeshRenderer>(Kind::ReflectionProbe,
                                                     Role::EditorReflectionProbe);
    verify.operator()<RectangleLight, SpotLight, PointLight, DirectionalLight>(
        Kind::RectangleLight, Role::EditorAreaLight);
}

TEST_F(EditorCommandMenusTest, CreateMeshBoxMenuSelectsOriginBoxAndUndoesOnce) {
    ASSERT_EQ(sceneWorld.EntityCount(), 0U);
    RunProductFrame();
    ClickProductTarget("editor.product.main_menu.Create.popup.trigger");
    HoverProductTarget("editor.product.main_menu.Create.popup.item.Mesh");
    ClickProductTarget(
        "editor.product.main_menu.Create.popup.group.Mesh.item.duct.command.create.mesh.box");
    ASSERT_EQ(sceneWorld.EntityCount(), 1U);
    const auto& selection = domain.EditContext().selection;
    ASSERT_TRUE(selection.primary.has_value());
    ASSERT_EQ(selection.selected.size(), 1U);
    EXPECT_EQ(selection.selected.front(), *selection.primary);
    const auto* transform = world.TryGetComponent<scene::Transform>(*selection.primary);
    ASSERT_NE(transform, nullptr);
    EXPECT_EQ(transform->position, (math::float3{0.0F, 0.0F, 0.0F}));
    EXPECT_EQ(domain.EditContext().commandStack.GetUndoCursor(), 1U);
    ClickProductTarget("editor.product.main_menu.Edit.popup.trigger");
    ClickProductTarget("editor.product.main_menu.Edit.popup.item.duct.command.edit.undo");
    EXPECT_EQ(sceneWorld.EntityCount(), 0U);
    EXPECT_EQ(domain.EditContext().commandStack.GetUndoCursor(), 0U);
}

TEST_F(EditorCommandMenusTest, TopCreatePointMakesAnEnabledRootLightAtOrigin) {
    RunProductFrame();
    const auto create = [&] {
        ClickProductTarget("editor.product.main_menu.Create.popup.trigger");
        HoverProductTarget("editor.product.main_menu.Create.popup.item.Light");
        ClickProductTarget("editor.product.main_menu.Create.popup.group.Light.item."
                           "duct.command.create.light.point");
    };
    create();
    ASSERT_TRUE(domain.EditContext().selection.primary.has_value());
    const auto entity = *domain.EditContext().selection.primary;
    EXPECT_EQ(sceneWorld.GetName(entity), "Point Light");
    EXPECT_FALSE(sceneWorld.GetParent(entity));
    const auto* light = world.TryGetComponent<scene::PointLight>(entity);
    ASSERT_NE(light, nullptr);
    EXPECT_FLOAT_EQ(light->intensity, 2.0F);
    EXPECT_FLOAT_EQ(light->range, 5.0F);
    EXPECT_EQ(light->color, (math::float3{1, 1, 1}));
    EXPECT_TRUE(light->enabled);
    const auto* pose = world.TryGetComponent<scene::Transform>(entity);
    ASSERT_NE(pose, nullptr);
    EXPECT_EQ(pose->position, (math::float3{}));
    EXPECT_EQ(domain.EditContext().commandStack.GetUndoCursor(), 1U);

    viewportTextureAvailable = true;
    auto before = domain.Viewport().ActiveCamera();
    before.position = {3, 2, 9};
    before.yawRadians = before.pitchRadians = 0;
    before.horizontalFovRadians = math::kPi / 2;
    ASSERT_TRUE(domain.Viewport().SetCamera(0, before).IsOk());
    RunProductFrame();
    create();
    ASSERT_TRUE(domain.EditContext().selection.primary);
    const auto duplicate = *domain.EditContext().selection.primary;
    const auto id = *sceneWorld.GetSceneId(duplicate);
    EXPECT_EQ(sceneWorld.GetName(duplicate), "Point Light.001");
    const auto framed = domain.Viewport().ActiveCamera();
    const auto size = domain.Viewport().ActiveCameraSize();
    ASSERT_TRUE(size);
    const float aspect = std::max(1.0F, static_cast<float>(size->width) / size->height);
    // At 90° horizontal FOV, a unit sphere requires distance sqrt(1 + aspect²).
    const float distance = std::sqrt(1.0F + aspect * aspect);
    EXPECT_NEAR(framed.focusDistance, distance, 1e-5F);
    EXPECT_NEAR(framed.position.z, distance, 1e-5F);
    EXPECT_NEAR(framed.position.x, 0, 1e-5F);
    EXPECT_NEAR(framed.position.y, 0, 1e-5F);

    ASSERT_TRUE(domain.BeginFrame(engine).IsOk());
    ASSERT_TRUE(domain.Viewport().SetCamera(0, before).IsOk());
    ASSERT_TRUE(
        domain.CommandRouter().ExecuteByName("duct.command.view.frame_selected", services).IsOk());
    EXPECT_NEAR(domain.Viewport().ActiveCamera().focusDistance, distance, 1e-5F);
    ASSERT_TRUE(domain.CommandRouter().ExecuteByName("duct.command.edit.undo", services).IsOk());
    EXPECT_FALSE(sceneWorld.FindBySceneId(id));
    ASSERT_TRUE(sceneWorld.SetName(entity, "Renamed").IsOk()); // Redo must not reclaim a name.
    ASSERT_TRUE(domain.Viewport().SetCamera(0, before).IsOk());
    ASSERT_TRUE(domain.CommandRouter().ExecuteByName("duct.command.edit.redo", services).IsOk());
    const auto redone = sceneWorld.FindBySceneId(id);
    ASSERT_TRUE(redone);
    EXPECT_EQ(sceneWorld.GetName(*redone), "Point Light.001");
    EXPECT_EQ(world.TryGetComponent<scene::Transform>(*redone)->position, (math::float3{}));
    EXPECT_EQ(domain.Viewport().ActiveCamera().position, before.position);
    ASSERT_TRUE(domain.EndFrame().IsOk());
}

TEST_F(EditorCommandMenusTest, HierarchyEmptyCreatesSpotAtOriginWithDefaultRoll) {
    RunProductFrame();
    HoverProductTarget("editor.scene.hierarchy.empty");
    ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Right, true);
    RunProductFrame();
    ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Right, false);
    RunProductFrame();
    constexpr auto createTarget = "editor.product.hierarchy.empty_context_menu.item.Create";
    constexpr auto lightTarget =
        "editor.product.hierarchy.empty_context_menu.group.Create.item.Light";
    HoverProductTarget(createTarget);
    HoverProductTarget(lightTarget);
    ClickProductTarget("editor.product.hierarchy.empty_context_menu.group.Create.group."
                       "Light.item.duct.command.create.light.spot");
    ASSERT_TRUE(domain.EditContext().selection.primary.has_value());
    const auto entity = *domain.EditContext().selection.primary;
    EXPECT_FALSE(sceneWorld.GetParent(entity));
    EXPECT_EQ(sceneWorld.GetName(entity), "Spot Light");
    const auto* light = world.TryGetComponent<scene::SpotLight>(entity);
    ASSERT_NE(light, nullptr);
    EXPECT_FLOAT_EQ(light->intensity, 2.0F);
    EXPECT_FLOAT_EQ(light->range, 5.0F);
    const auto& transform = *world.TryGetComponent<scene::Transform>(entity);
    EXPECT_EQ(transform.position, (math::float3{}));
    const float q = std::sqrt(0.5F);
    EXPECT_NEAR(std::abs(math::Dot(transform.rotation, math::Quat{q, 0, 0, q})), 1.0F, 1e-6F);
}

class RectangleOriginMenuTest : public EditorCommandMenusTest,
                                public ::testing::WithParamInterface<bool> {};

TEST_P(RectangleOriginMenuTest, CreatesRootAndUndoRedoKeepsTheIdentity) {
    RunProductFrame();
    if (GetParam()) {
        HoverProductTarget("editor.scene.hierarchy.empty");
        ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Right, true);
        RunProductFrame();
        ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Right, false);
        RunProductFrame();
        HoverProductTarget("editor.product.hierarchy.empty_context_menu.item.Create");
        HoverProductTarget("editor.product.hierarchy.empty_context_menu.group.Create.item.Light");
        ClickProductTarget("editor.product.hierarchy.empty_context_menu.group.Create.group."
                           "Light.item.duct.command.create.light.rectangle");
    } else {
        ClickProductTarget("editor.product.main_menu.Create.popup.trigger");
        HoverProductTarget("editor.product.main_menu.Create.popup.item.Light");
        ClickProductTarget("editor.product.main_menu.Create.popup.group.Light.item."
                           "duct.command.create.light.rectangle");
    }
    const auto selected = domain.EditContext().selection.primary;
    ASSERT_TRUE(selected.has_value());
    const auto id = *sceneWorld.GetSceneId(*selected);
    const auto check = [&](auto entity) {
        EXPECT_FALSE(sceneWorld.GetParent(entity));
        EXPECT_EQ(sceneWorld.GetName(entity), "Rectangle Light");
        const auto* light = world.TryGetComponent<scene::RectangleLight>(entity);
        ASSERT_NE(light, nullptr);
        EXPECT_EQ(light->color, (math::float3{1, 1, 1}));
        EXPECT_FLOAT_EQ(light->luminance, 10.0F);
        EXPECT_FLOAT_EQ(light->width, 0.6F);
        EXPECT_FLOAT_EQ(light->height, 0.3F);
        EXPECT_FLOAT_EQ(light->range, 5.0F);
        EXPECT_TRUE(light->enabled);
        const auto* transform = world.TryGetComponent<scene::Transform>(entity);
        ASSERT_NE(transform, nullptr);
        EXPECT_EQ(transform->position, (math::float3{}));
        EXPECT_NEAR(transform->rotation.RotateVector({0, 0, 1}).y, -1.0F, 1e-6F);
    };
    check(*selected);
    EXPECT_EQ(domain.EditContext().commandStack.GetUndoCursor(), 1U);
    ASSERT_TRUE(domain.BeginFrame(engine).IsOk());
    ASSERT_TRUE(domain.CommandRouter().ExecuteByName("duct.command.edit.undo", services).IsOk());
    EXPECT_FALSE(sceneWorld.FindBySceneId(id));
    ASSERT_TRUE(domain.CommandRouter().ExecuteByName("duct.command.edit.redo", services).IsOk());
    const auto redone = sceneWorld.FindBySceneId(id);
    ASSERT_TRUE(redone.has_value());
    check(*redone);
    ASSERT_TRUE(domain.EndFrame().IsOk());
}

INSTANTIATE_TEST_SUITE_P(Entrance, RectangleOriginMenuTest, ::testing::Bool());

TEST_F(EditorCommandMenusTest, LightMenuUsesTheSameVisibleCreateTreeAtFourEntrances) {
    RunProductFrame();
    ASSERT_TRUE(domain.BeginFrame(engine).IsOk());
    const auto top = std::ranges::find(kMainCommandMenus, "Create", &CommandMenuDescription::label);
    ASSERT_NE(top, kMainCommandMenus.end());
    std::vector<CommandMenuTree> menus;
    for (const auto* description :
         {&*top, &kHierarchyEmptyMenu, &kViewportEmptyMenu, &kViewportSelectedMenu}) {
        auto tree = BuildProductMenuCommands(
            *description,
            {.placeLocalLight = editor_framework::CommandAvailability{.executable = true}},
            domain.Commands(), domain.Bindings(), {.services = &services}, true);
        ASSERT_TRUE(tree.IsOk()) << FormatError(tree.GetError());
        menus.push_back(std::move(tree).Unwrap());
    }
    const auto compare = [&](auto&& self, auto a, auto b) -> void {
        ASSERT_EQ(a.size(), b.size());
        for (std::size_t i = 0; i < a.size(); ++i) {
            SCOPED_TRACE(a[i].label);
            EXPECT_EQ(a[i].label, b[i].label);
            EXPECT_EQ(a[i].kind, b[i].kind);
            EXPECT_EQ(a[i].disabled, b[i].disabled);
            self(self, a[i].children, b[i].children);
        }
    };
    for (std::size_t i = 1; i < menus.size(); ++i) {
        const auto& tree = menus[i];
        ASSERT_EQ(tree.items.front().label, "Create");
        if (i >= 2)
            EXPECT_EQ(tree.items[1].kind, editor_widgets::CommandMenuItemKind::Separator);
        compare(compare, std::span<const editor_widgets::CommandMenuItem>{menus[0].items},
                tree.items.front().children);
    }
    for (const auto* menu : {&kViewportEmptyMenu, &kViewportSelectedMenu}) {
        const auto tree = BuildProductMenuCommands(
            *menu,
            {.placeLocalLight =
                 editor_framework::CommandAvailability{.reason = "No placement point"}},
            domain.Commands(), domain.Bindings(), {.services = &services}, true);
        ASSERT_TRUE(tree.IsOk());
        auto children = tree.Unwrap().items.front().children;
        auto light = std::ranges::find(children, "Light", &editor_widgets::CommandMenuItem::label);
        ASSERT_NE(light, children.end());
        ASSERT_EQ(light->children.size(), 4U);
        EXPECT_FALSE(light->children[0].disabled);
        EXPECT_EQ(light->children[1].id, CommandMenuSlotId(CommandMenuSlot::PlacePointLight));
        EXPECT_EQ(light->children[2].id, CommandMenuSlotId(CommandMenuSlot::PlaceSpotLight));
        EXPECT_EQ(light->children[3].id, CommandMenuSlotId(CommandMenuSlot::PlaceRectangleLight));
        EXPECT_EQ(light->children[3].label, "Rectangle");
        for (const auto& item : light->children.subspan(1)) {
            EXPECT_TRUE(item.disabled);
            EXPECT_EQ(item.disabledReason, "No placement point");
        }
    }
    auto missing = BuildProductMenuCommands(kViewportSelectedMenu, {}, domain.Commands(),
                                            domain.Bindings(), {.services = &services}, true);
    EXPECT_TRUE(missing.IsErr());
    const std::array leaves{
        CommandMenuDescription{.label = "Lamp", .slot = static_cast<CommandMenuSlot>(-1)}};
    const std::array groups{CommandMenuDescription{.label = "Light", .children = leaves}};
    const auto unknown =
        BuildProductMenuCommands({.label = "Create", .children = groups}, {}, domain.Commands(),
                                 domain.Bindings(), {.services = &services}, true);
    EXPECT_TRUE(unknown.IsErr());
    ASSERT_TRUE(domain.EndFrame().IsOk());
}

using PlacementLight = editor_documents::LocalLightKind;
class ViewportLocalLightMenuTest
    : public EditorCommandMenusTest,
      public ::testing::WithParamInterface<std::tuple<bool, PlacementLight>> {};

TEST_P(ViewportLocalLightMenuTest, CreatesFromTheFrozenPointWithoutMovingTheCamera) {
    const auto [mesh, kind] = GetParam();
    const bool point = kind == PlacementLight::Point;
    const bool spot = kind == PlacementLight::Spot;
    viewportTextureAvailable = true;
    auto camera = domain.Viewport().ActiveCamera();
    camera.position = mesh ? math::float3{0, 0, 4} : math::float3{0, 5, 10};
    camera.yawRadians = 0;
    camera.pitchRadians = mesh ? 0 : -math::kPi / 4.0F;
    ASSERT_TRUE(domain.Viewport().SetCamera(0, camera).IsOk());
    if (mesh)
        SpawnContextBox({}, "Target");
    RunProductFrame();
    const auto rect = domain.Viewport().ActivePane()->geometry.imageRect;
    OpenViewportContext({(rect.min.x + rect.max.x) / 2, (rect.min.y + rect.max.y) / 2});
    EXPECT_EQ(domain.EditContext().selection.HasSelection(), mesh);
    camera.position.x = 3.0F;
    ASSERT_TRUE(domain.Viewport().SetCamera(0, camera).IsOk());
    HoverProductTarget("editor.product.viewport.context_menu.item.Create");
    HoverProductTarget("editor.product.viewport.context_menu.group.Create.item.Light");
    const auto slot = point  ? CommandMenuSlot::PlacePointLight
                      : spot ? CommandMenuSlot::PlaceSpotLight
                             : CommandMenuSlot::PlaceRectangleLight;
    ClickProductTarget(
        std::string("editor.product.viewport.context_menu.group.Create.group.Light.item.") +
        std::string(CommandMenuSlotId(slot)));
    const auto primary = domain.EditContext().selection.primary;
    ASSERT_TRUE(primary.has_value());
    EXPECT_EQ(sceneWorld.GetName(*primary), point  ? "Point Light"
                                            : spot ? "Spot Light"
                                                   : "Rectangle Light");
    EXPECT_EQ(world.HasComponent<scene::SpotLight>(*primary), spot);
    EXPECT_EQ(world.HasComponent<scene::PointLight>(*primary), point);
    EXPECT_EQ(world.HasComponent<scene::RectangleLight>(*primary), !point && !spot);
    const auto& pose = *world.TryGetComponent<scene::Transform>(*primary);
    EXPECT_NEAR(pose.position.x, 0, 1e-4F);
    EXPECT_NEAR(pose.position.y, 0, 1e-4F);
    EXPECT_NEAR(pose.position.z, mesh ? (point ? 1.25F : 0.60F) : 5.0F, 1e-4F);
    const auto axis = pose.rotation.RotateVector({0, 0, 1});
    EXPECT_NEAR(axis.y, !point && !mesh ? -1.0F : 0.0F, 1e-5F);
    EXPECT_NEAR(axis.z, !point && !mesh ? 0.0F : 1.0F, 1e-5F);
    const auto up = pose.rotation.RotateVector({0, 1, 0});
    EXPECT_NEAR(up.y, !point && !mesh ? 0.0F : 1.0F, 1e-5F);
    EXPECT_NEAR(up.z, !point && !mesh ? 1.0F : 0.0F, 1e-5F);
    EXPECT_EQ(domain.Viewport().ActiveCamera().position, camera.position);
}

INSTANTIATE_TEST_SUITE_P(EntranceAndKind, ViewportLocalLightMenuTest,
                         ::testing::Combine(::testing::Bool(),
                                            ::testing::Values(PlacementLight::Point,
                                                              PlacementLight::Spot,
                                                              PlacementLight::Rectangle)));

TEST_F(EditorCommandMenusTest, DeletedAndUndoneViewportTargetNeverRequalifiesButPasteKeepsPoint) {
    viewportTextureAvailable = true;
    const auto source = sceneWorld.CreateEntity().Unwrap();
    ASSERT_TRUE(sceneWorld.SetTransform(source, {.position = {8, 0, 0}}).IsOk());
    auto camera = domain.Viewport().ActiveCamera();
    camera.position = {0, 0, 4};
    camera.yawRadians = camera.pitchRadians = 0;
    ASSERT_TRUE(domain.Viewport().SetCamera(0, camera).IsOk());
    const auto box = SpawnContextBox({}, "Pick target");
    const auto boxId = *sceneWorld.GetSceneId(box);
    SelectContextEntities(std::array{source});
    ASSERT_TRUE(domain.BeginFrame(engine).IsOk());
    ASSERT_TRUE(domain.CommandRouter().ExecuteByName("duct.command.edit.copy", services).IsOk());
    ASSERT_TRUE(domain.EndFrame().IsOk());
    RunProductFrame();
    OpenViewportContext(ContextPointer({0, 0, 0.5F}));
    ASSERT_EQ(domain.EditContext().selection.primary, box);

    ASSERT_TRUE(domain.BeginFrame(engine).IsOk());
    ASSERT_TRUE(domain.CommandRouter().ExecuteByName("duct.command.edit.delete", services).IsOk());
    EXPECT_FALSE(sceneWorld.FindBySceneId(boxId));
    ASSERT_TRUE(domain.CommandRouter().ExecuteByName("duct.command.edit.undo", services).IsOk());
    ASSERT_TRUE(sceneWorld.FindBySceneId(boxId));
    ASSERT_TRUE(domain.EndFrame().IsOk());
    const auto undo = domain.EditContext().commandStack.GetUndoCursor();
    HoverProductTarget("editor.product.viewport.context_menu.item.Create");
    HoverProductTarget("editor.product.viewport.context_menu.group.Create.item.Light");
    ClickProductTarget("editor.product.viewport.context_menu.group.Create.group.Light.item.create."
                       "light.place_point");
    ClickProductTarget("editor.product.viewport.context_menu.group.Create.group.Light.item.create."
                       "light.place_rectangle");
    EXPECT_EQ(sceneWorld.EntityCount(), 2U);
    EXPECT_EQ(domain.EditContext().commandStack.GetUndoCursor(), undo);
    ASSERT_TRUE(IsProductPopupOpen("editor.product.viewport.context_menu"));
    ClickProductTarget("editor.product.viewport.context_menu.item.edit.paste");
    ASSERT_EQ(sceneWorld.EntityCount(), 3U);
    const auto& transform =
        *world.TryGetComponent<scene::Transform>(*domain.EditContext().selection.primary);
    EXPECT_NEAR(transform.position.x, 0.0F, 1e-4F);
    EXPECT_NEAR(transform.position.y, 0.0F, 1e-4F);
    EXPECT_NEAR(transform.position.z, 0.5F, 1e-4F);
}

TEST_F(EditorCommandMenusTest, RectangleSnapshotDoesNotRequalifyWhenViewportSlotReturns) {
    viewportTextureAvailable = true;
    auto& viewport = domain.Viewport();
    ASSERT_TRUE(viewport.SetLayout(scene_viewport::LayoutMode::TwoColumns).IsOk());
    auto camera = viewport.Camera(1);
    camera.projection = ViewportProjection::Perspective;
    camera.position = {0, 0, 4};
    camera.yawRadians = camera.pitchRadians = 0;
    ASSERT_TRUE(viewport.SetCamera(1, camera).IsOk());
    const auto box = SpawnContextBox({}, "Right viewport target");
    RunProductFrame();
    ASSERT_TRUE(viewport.Pane(1).has_value());
    const auto rect = viewport.Pane(1)->geometry.imageRect;
    const dgui::Vec2 center{(rect.min.x + rect.max.x) * .5F, (rect.min.y + rect.max.y) * .5F};
    ASSERT_TRUE(domain.BeginFrame(engine).IsOk());
    auto picked = domain.ApplyViewportContextSelection(
        {.imageRect = rect, .input = {.pointerPosition = center}, .slot = 1});
    ASSERT_TRUE(picked.IsOk()) << picked.GetError().Message();
    ASSERT_TRUE(picked.Unwrap().lightPlacement.has_value());
    ASSERT_EQ(picked.Unwrap().lightPlacement->target, box);
    ASSERT_TRUE(domain.LocalLightPlacementAvailability(picked.Unwrap().lightPlacement).executable);
    ASSERT_TRUE(viewport.SetLayout(scene_viewport::LayoutMode::Single).IsOk());
    EXPECT_EQ(domain.LocalLightPlacementAvailability(picked.Unwrap().lightPlacement).reason,
              "No placement point");
    ASSERT_TRUE(viewport.SetLayout(scene_viewport::LayoutMode::TwoColumns).IsOk());
    EXPECT_EQ(domain.LocalLightPlacementAvailability(picked.Unwrap().lightPlacement).reason,
              "No placement point");
    const auto undo = domain.EditContext().commandStack.GetUndoCursor();
    ASSERT_TRUE(domain
                    .PlaceLocalLight(editor_documents::LocalLightKind::Rectangle,
                                     picked.Unwrap().lightPlacement)
                    .IsOk());
    EXPECT_EQ(domain.EditContext().commandStack.GetUndoCursor(), undo);
    EXPECT_EQ(sceneWorld.EntityCount(), 1U);
    ASSERT_TRUE(picked.Unwrap().pastePosition.has_value());
    EXPECT_NEAR(picked.Unwrap().pastePosition->z, .5F, 1e-4F);
    ASSERT_TRUE(domain.EndFrame().IsOk());
}

TEST_F(EditorCommandMenusTest, MarkerCenterDisablesPlacementButRemainsThePastePoint) {
    viewportTextureAvailable = true;
    const auto source = sceneWorld.CreateEntity().Unwrap();
    ASSERT_TRUE(sceneWorld.SetTransform(source, {.position = {8, 0, 0}}).IsOk());
    const auto marker = sceneWorld.CreateEntity().Unwrap();
    ASSERT_TRUE(world.AddComponent<scene::DirectionalLight>(marker).IsOk());
    ASSERT_TRUE(sceneWorld.SetTransform(marker, {.position = {0, 0, 1}}).IsOk());
    scene::ComputeWorldTransforms compute(world);
    compute.OnUpdate();
    auto camera = domain.Viewport().ActiveCamera();
    camera.position = {0, 0, 4};
    camera.yawRadians = camera.pitchRadians = 0;
    ASSERT_TRUE(domain.Viewport().SetCamera(0, camera).IsOk());
    SelectContextEntities(std::array{source});
    ASSERT_TRUE(domain.BeginFrame(engine).IsOk());
    ASSERT_TRUE(domain.CommandRouter().ExecuteByName("duct.command.edit.copy", services).IsOk());
    ASSERT_TRUE(domain.EndFrame().IsOk());
    RunProductFrame();
    OpenViewportContext(ContextPointer({0, 0, 1}));
    ASSERT_EQ(domain.EditContext().selection.primary, marker);
    HoverProductTarget("editor.product.viewport.context_menu.item.Create");
    HoverProductTarget("editor.product.viewport.context_menu.group.Create.item.Light");
    constexpr auto spot = "editor.product.viewport.context_menu.group.Create.group.Light.item."
                          "create.light.place_spot";
    HoverProductTarget(spot);
    EXPECT_TRUE(HoveredPopupDrawsTooltipToHost());
    ClickProductTarget(spot);
    EXPECT_EQ(sceneWorld.EntityCount(), 2U);
    EXPECT_FALSE(domain.EditContext().commandStack.CanUndo());
    ClickProductTarget("editor.product.viewport.context_menu.item.edit.paste");
    ASSERT_EQ(sceneWorld.EntityCount(), 3U);
    const auto& pose =
        *world.TryGetComponent<scene::Transform>(*domain.EditContext().selection.primary);
    EXPECT_EQ(pose.position, (math::float3{0, 0, 1}));
}

TEST_F(EditorCommandMenusTest, ViewportEmptyParallelRayDisablesLocalLightsWithoutFallback) {
    viewportTextureAvailable = true;
    auto camera = domain.Viewport().ActiveCamera();
    camera.position = {0, 3, 4};
    camera.yawRadians = camera.pitchRadians = 0;
    ASSERT_TRUE(domain.Viewport().SetCamera(0, camera).IsOk());
    RunProductFrame();
    OpenViewportContext(ContextPointer({0, 3, 0}));
    ASSERT_FALSE(domain.EditContext().selection.HasSelection());
    HoverProductTarget("editor.product.viewport.context_menu.item.Create");
    HoverProductTarget("editor.product.viewport.context_menu.group.Create.item.Light");
    constexpr auto point = "editor.product.viewport.context_menu.group.Create.group.Light.item."
                           "create.light.place_point";
    HoverProductTarget(point);
    EXPECT_TRUE(HoveredPopupDrawsTooltipToHost());
    ClickProductTarget(point);
    EXPECT_EQ(sceneWorld.EntityCount(), 0U);
    EXPECT_FALSE(domain.EditContext().commandStack.CanUndo());
}

TEST_F(EditorCommandMenusTest, CreateDirectionalLightMenuSelectsLightAndSupportsUndoRedo) {
    ASSERT_EQ(sceneWorld.EntityCount(), 0U);
    viewportTextureAvailable = true;
    auto initialCamera = domain.Viewport().Camera(0);
    initialCamera.position = {4, 3, 9};
    initialCamera.yawRadians = 0.2F;
    initialCamera.pitchRadians = -0.1F;
    initialCamera.focusDistance = 6;
    ASSERT_TRUE(domain.Viewport().SetCamera(0, initialCamera).IsOk());
    RunProductFrame();
    ClickProductTarget("editor.product.main_menu.Create.popup.trigger");
    HoverProductTarget("editor.product.main_menu.Create.popup.item.Light");
    ClickProductTarget("editor.product.main_menu.Create.popup.group.Light.item."
                       "duct.command.create.light.directional");
    ASSERT_EQ(sceneWorld.EntityCount(), 1U);
    const auto& selection = domain.EditContext().selection;
    ASSERT_TRUE(selection.primary.has_value());
    ASSERT_EQ(selection.selected.size(), 1U);
    EXPECT_EQ(selection.selected.front(), *selection.primary);
    const auto id = *sceneWorld.GetSceneId(*selection.primary);
    EXPECT_EQ(sceneWorld.GetName(*selection.primary), "Directional Light");
    const auto* light = world.TryGetComponent<scene::DirectionalLight>(*selection.primary);
    ASSERT_NE(light, nullptr);
    EXPECT_FALSE(light->castsShadow);
    EXPECT_FLOAT_EQ(light->shadowDepthBias, 1.0F);
    EXPECT_FLOAT_EQ(light->shadowNormalOffset, 1.0F);
    const auto* pose = world.TryGetComponent<scene::Transform>(*selection.primary);
    ASSERT_NE(pose, nullptr);
    const auto frozenPosition = pose->position;
    const auto& camera = domain.Viewport().ActiveCamera();
    const auto focus =
        camera.position + BuildViewportCameraAxes(camera).forward * camera.focusDistance;
    EXPECT_EQ(frozenPosition, (math::float3{}));
    EXPECT_NEAR(focus.x, 0, 1e-5F);
    EXPECT_NEAR(focus.y, 0, 1e-5F);
    EXPECT_NEAR(focus.z, 0, 1e-5F);
    const auto emitted = pose->rotation.RotateVector({0, 0, 1});
    EXPECT_NEAR(emitted.y, -1, 1e-5F);
    auto snapshot = CaptureProductFrameSnapshot(domain).Unwrap();
    const HierarchyUiState hierarchyState;
    auto hierarchy =
        HierarchyProjection::Project(
            {.sceneWorld = &sceneWorld, .frame = snapshot.View(), .uiState = &hierarchyState})
            .Unwrap();
    bool found = false;
    for (const auto& row : hierarchy.Model().rows) {
        const auto address = hierarchy.Resolve(row.key).Unwrap();
        if (address.entity == id) {
            found = true;
            EXPECT_EQ(row.kind, hierarchy::RowKind::Light);
        }
    }
    EXPECT_TRUE(found);
    EXPECT_EQ(domain.EditContext().commandStack.GetUndoCursor(), 1U);
    ClickProductTarget("editor.product.main_menu.Edit.popup.trigger");
    ClickProductTarget("editor.product.main_menu.Edit.popup.item.duct.command.edit.undo");
    EXPECT_EQ(sceneWorld.EntityCount(), 0U);
    ClickProductTarget("editor.product.main_menu.Edit.popup.trigger");
    ClickProductTarget("editor.product.main_menu.Edit.popup.item.duct.command.edit.redo");
    const auto restored = sceneWorld.FindBySceneId(id);
    ASSERT_TRUE(restored.has_value());
    EXPECT_EQ(sceneWorld.GetName(*restored), "Directional Light");
    ASSERT_NE(world.TryGetComponent<scene::DirectionalLight>(*restored), nullptr);
    EXPECT_FALSE(world.TryGetComponent<scene::DirectionalLight>(*restored)->castsShadow);
    EXPECT_EQ(world.TryGetComponent<scene::Transform>(*restored)->position, frozenPosition);
}

TEST_F(EditorCommandMenusTest, SelectAllDeleteAndUndoUseTheAuthoredScene) {
    viewportTextureAvailable = true;
    ASSERT_EQ(sceneWorld.EntityCount(), 0U);
    const auto a = sceneWorld.CreateEntity().Unwrap();
    const auto b = sceneWorld.CreateEntity().Unwrap();
    const auto aId = *sceneWorld.GetSceneId(a);
    const auto bId = *sceneWorld.GetSceneId(b);
    RunProductFrame();
    const auto observations = dguiRuntime.InputObservations();
    const auto hierarchy =
        std::ranges::find(observations, paneKeys.hierarchy.value, &dgui::InputObservation::scope);
    ASSERT_NE(hierarchy, observations.end());
    const auto rect = hierarchy->rect;
    auto& io = ImGui::GetIO();
    io.AddMousePosEvent((rect.min.x + rect.max.x) * 0.5F, (rect.min.y + rect.max.y) * 0.5F);
    RunProductFrame();
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
    RunProductFrame();
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
    RunProductFrame();
    ASSERT_EQ(inputSession.FocusedPane(window->Id()), paneKeys.hierarchy);
    ClickProductTarget("editor.product.main_menu.Edit.popup.trigger");
    ClickProductTarget("editor.product.main_menu.Edit.popup.item.duct.command.edit.select_all");
    EXPECT_EQ(inputSession.FocusedPane(window->Id()), paneKeys.hierarchy);
    ASSERT_EQ(domain.EditContext().selection.selected.size(), 2U);
    EXPECT_EQ(domain.EditContext().commandStack.GetUndoCursor(), 0U);
    ClickProductTarget("editor.product.main_menu.Edit.popup.trigger");
    ClickProductTarget("editor.product.main_menu.Edit.popup.item.duct.command.edit.delete");
    EXPECT_EQ(inputSession.FocusedPane(window->Id()), paneKeys.hierarchy);
    ASSERT_EQ(sceneWorld.EntityCount(), 0U);
    EXPECT_FALSE(sceneWorld.FindBySceneId(aId).has_value());
    EXPECT_FALSE(sceneWorld.FindBySceneId(bId).has_value());
    EXPECT_EQ(domain.EditContext().commandStack.GetUndoCursor(), 1U);
    ClickProductTarget("editor.product.main_menu.Edit.popup.trigger");
    ClickProductTarget("editor.product.main_menu.Edit.popup.item.duct.command.edit.undo");
    EXPECT_EQ(inputSession.FocusedPane(window->Id()), paneKeys.hierarchy);
    EXPECT_EQ(sceneWorld.EntityCount(), 2U);
    EXPECT_TRUE(sceneWorld.FindBySceneId(aId).has_value());
    EXPECT_TRUE(sceneWorld.FindBySceneId(bId).has_value());
    EXPECT_EQ(domain.EditContext().commandStack.GetUndoCursor(), 0U);
}

TEST_F(EditorCommandMenusTest, HoveringAnotherChromeChipSwitchesTheOpenMenu) {
    RunProductFrame();
    ClickProductTarget("editor.product.main_menu.File.popup.trigger");
    ASSERT_TRUE(IsProductPopupOpen("editor.product.main_menu.File.popup"));
    HoverProductTarget("editor.product.main_menu.Edit.popup.trigger");
    EXPECT_FALSE(IsProductPopupOpen("editor.product.main_menu.File.popup"));
    EXPECT_TRUE(IsProductPopupOpen("editor.product.main_menu.Edit.popup"));
}

TEST_F(EditorCommandMenusTest, ResetRowOpensConfirmationWithoutChangingLayout) {
    RunProductFrame();
    const auto revision = workspaceSession->Revision();
    ClickProductTarget("editor.product.main_menu.Window.popup.trigger");
    ClickProductTarget("editor.product.main_menu.Window.popup.item.window.reset_workspace_layout");
    RunProductFrame();
    EXPECT_TRUE(surface->HasModal());
    EXPECT_NE(ImGui::GetTopMostPopupModal(), nullptr);
    EXPECT_EQ(workspaceSession->Revision(), revision);
}

TEST_F(EditorCommandMenusTest, SceneToolsProjectRegisteredAvailability) {
    ASSERT_TRUE(domain.BeginFrame(engine).IsOk());
    auto snapshot = CaptureProductFrameSnapshot(domain);
    ASSERT_TRUE(snapshot.IsOk());
    auto projected =
        ProjectSceneControls(snapshot.Unwrap().View(), {}, {}, domain.SceneEdit().ToolSettings(),
                             domain.Commands(), domain.Bindings(), {.services = &services});
    ASSERT_TRUE(projected.IsOk()) << projected.GetError().Message();
    const std::array<bool, kSceneToolCount> expected{true, true, true, true, false, false, true};
    EXPECT_EQ(projected.Unwrap().toolbox.toolEnabled, expected);
    ASSERT_TRUE(domain.EndFrame().IsOk());
}

TEST_F(EditorCommandMenusTest, DisabledSiblingHoverKeepsTheSubmenuOpen) {
    RunProductFrame();
    ClickProductTarget("editor.product.main_menu.Window.popup.trigger");
    HoverProductTarget("editor.product.main_menu.Window.popup.item.window.panels");
    RunProductFrame();
    ASSERT_EQ(GImGui->OpenPopupStack.size(), 2);
    const auto child = GImGui->OpenPopupStack.back().PopupId;
    HoverProductTarget(
        "editor.product.main_menu.Window.popup.item.duct.command.window.save_layout");
    RunProductFrame();
    EXPECT_TRUE(std::ranges::any_of(GImGui->OpenPopupStack,
                                    [child](const auto& popup) { return popup.PopupId == child; }));
}

} // namespace
} // namespace duct::editor
