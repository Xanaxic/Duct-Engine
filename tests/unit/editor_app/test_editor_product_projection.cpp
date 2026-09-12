#include "tests/unit/dgui/dgui_dock_test_support.h"

#include "editor-app/app/bootstrap/editor_settings_session.h"
#include "editor-app/app/product/editor_domain_session.h"
#include "editor-app/app/product/editor_product_frame_snapshot.h"
#include "editor-app/app/workbench/editor_workbench.h"
#include "tests/unit/editor_app/editor_box_resource_test_support.h"

#include "engine/application/engine_context.h"
#include "engine/ecs/world.h"
#include "engine/platform/platform.h"
#include "engine/platform/window.h"
#include "engine/scene/scene_world.h"

#include <gtest/gtest.h>

#include <array>
#include <cstdint>
#include <optional>
#include <string>

namespace duct::editor {
namespace {

constexpr float kTestPaneTabHeight = 28.0F;

[[nodiscard]] auto TestScenePreview() noexcept -> render_runtime::Instance* {
    return reinterpret_cast<render_runtime::Instance*>(
        static_cast<std::uintptr_t>(1U));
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

class EditorWorkbenchProductPathTest : public ::testing::Test {
  protected:
    void SetUp() override {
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
        auto initialized = workbench.Initialize(engine, {.settings = &settings});
        ASSERT_TRUE(initialized.IsOk()) << initialized.GetError().Message();
        workbenchInitialized = true;
        auto loaded = workbench.LoadWorkspaceIfNeeded(*window, kTestPaneTabHeight);
        ASSERT_TRUE(loaded.IsOk()) << loaded.GetError().Message();
    }

    void TearDown() override {
        if (workbenchInitialized) {
            workbench.Shutdown(engine, WorkbenchShutdownPolicy::DiscardTransientState);
        }
    }

    void RunFrame(bool commit) {
        dgui::test::BeginNativeFrame();
        auto dguiFrame = dgui::test::BeginFrame(dguiRuntime, fixture.draw);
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
        const auto completed =
            commit ? workbench.EndFrame(engine) : workbench.AbortFrame(engine);
        ASSERT_TRUE(completed.IsOk()) << completed.GetError().Message();
    }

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
};

TEST_F(EditorWorkbenchProductPathTest, KeepsOneWorkspaceAcrossUiRuntimeResetAndFrameAbort) {
    RunFrame(true);
    dguiRuntime.Reset();
    ASSERT_TRUE(workbench.LoadWorkspaceIfNeeded(*window, kTestPaneTabHeight).IsOk());
    RunFrame(false);
    EXPECT_TRUE(workbench.UiScale().IsOk());
}

TEST_F(EditorWorkbenchProductPathTest, AbortAfterEndAllowsTheNextFrameToBegin) {
    RunFrame(true);
    ASSERT_TRUE(workbench.AbortFrame(engine).IsOk());
    RunFrame(true);
    EXPECT_TRUE(workbench.UiScale().IsOk());
}

TEST_F(EditorWorkbenchProductPathTest, RepeatedAbortDoesNotStickTheWorkbenchFrame) {
    RunFrame(false);
    ASSERT_TRUE(workbench.AbortFrame(engine).IsOk());
    RunFrame(true);
    EXPECT_TRUE(workbench.UiScale().IsOk());
}

TEST_F(EditorWorkbenchProductPathTest, FailedCommitAllowsTheNextDrawWithoutAbort) {
    dgui::test::BeginNativeFrame();
    auto dguiFrame = dgui::test::BeginFrame(dguiRuntime, fixture.draw);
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
