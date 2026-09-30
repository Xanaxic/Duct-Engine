#include "tests/unit/dgui/dgui_dock_test_support.h"

#include "editor-app/app/bootstrap/editor_settings_session.h"
#include "editor-app/app/product/editor_domain_session.h"
#include "editor-app/app/product/editor_product_frame_snapshot.h"
#include "editor-app/app/workbench/editor_workbench.h"
#include "tests/unit/editor_app/editor_box_resource_test_support.h"

#include "engine/application/engine_context.h"
#include "engine/core/config/project_config.h"
#include "engine/ecs/world.h"
#include "engine/jobs/job_system.h"
#include "engine/platform/input.h"
#include "engine/platform/platform.h"
#include "engine/platform/window.h"
#include "engine/scene/scene_world.h"
#include "engine/ui/editor_framework/editor_chrome_controller.h"
#include "engine/ui/imgui_backend/imgui_platform_input.h"
#include "tests/shared/temp_dir.h"
#include <algorithm>

#include <gtest/gtest.h>

#include <array>
#include <cstdint>
#include <optional>
#include <string>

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
};

class EditorWorkbenchProductPathTest : public ::testing::Test {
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
        EXPECT_TRUE(jobs.Shutdown().IsOk());
    }

    void RunFrame(bool commit) {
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
        auto begun = workbench.BeginFrame(engine, {.dguiFrame = &dguiFrame.Unwrap(),
                                                   .theme = &fixture.theme,
                                                   .scenePreview = TestScenePreview()});
        ASSERT_TRUE(begun.IsOk()) << begun.GetError().Message();
        if (selectionToInstall) {
            const auto entity = sceneWorld.FindBySceneId(*selectionToInstall);
            ASSERT_TRUE(entity);
            auto services = workbench.Services();
            ASSERT_TRUE(services.IsOk());
            services.Unwrap().editContext->selection.primary = *entity;
            services.Unwrap().editContext->selection.selected = {*entity};
            selectionToInstall.reset();
        }
        WorkbenchDrawContext draw{.scenePreview = TestScenePreview(),
                                  .managedWindows = &managedWindow};
        auto drawn = workbench.Draw(engine, draw);
        ASSERT_TRUE(drawn.IsOk()) << drawn.GetError().Message();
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
        const auto camera = workbench.SubmitScenePreviewCamera();
        EXPECT_TRUE(camera.IsOk());
        return camera.IsOk() ? camera.Unwrap().cameraPosition : math::float3{};
    }

    void SettleInput() {
        for (int i = 0; i < 12; ++i)
            RunFrame(true);
    }

    std::optional<tests::TempDir> directory;
    config::Project project;
    jobs::JobSystem jobs;
    std::optional<core::SceneEntityId> selectionToInstall;
    imgui_backend::ImGuiPlatformInput nativeInput;
    ProductInputWindow managedWindow;
    dgui::test::ImGuiContextGuard contextGuard{1280.0F, 720.0F};
    dgui::test_support::NativeDockFixture fixture;
    dgui::Runtime dguiRuntime;
    std::optional<platform::Platform> platform;
    std::optional<platform::Window> window;
    ecs::World world;
    scene::World sceneWorld{world};
    test_support::BoxResourceHarness editorBox;
    app::EngineContext engine{};
    SettingsSession settings;
    Workbench workbench;
    bool workbenchInitialized = false;
    // Native platform focus seam; logical Pane focus still comes from actual DGUI interactions.
    bool primaryWindowFocused = true;
    std::vector<imgui_backend::InputEvent> processedInput;
};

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
        selectionToInstall = id;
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

TEST_F(EditorWorkbenchProductPathTest, KeepsOneWorkspaceAcrossUiRuntimeResetAndFrameAbort) {
    RunFrame(true);
    dguiRuntime.Reset();
    ASSERT_TRUE(workbench.LoadWorkspaceIfNeeded(*window, kTestPaneTabHeight).IsOk());
    RunFrame(false);
    EXPECT_TRUE(workbench.UiScale().IsOk());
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
    selectionToInstall = id;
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

} // namespace
} // namespace duct::editor
