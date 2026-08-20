#include "tests/unit/dgui/dgui_dock_test_support.h"

#include "editor-app/app/bootstrap/editor_settings_session.h"
#include "editor-app/app/product/editor_domain_session.h"
#include "editor-app/app/product/editor_product_frame_snapshot.h"
#include "editor-app/app/product/editor_product_style_sheet.h"
#include "editor-app/app/product/editor_product_surface.h"
#include "editor-app/app/product/panes/editor_scene_pane_providers.h"
#include "editor-app/app/workbench/editor_workbench.h"
#include "editor-app/app/workspace/editor_pane_identity.h"

#include "engine/application/engine_context.h"
#include "engine/core/error/result_macros.h"
#include "engine/ecs/world.h"
#include "engine/platform/platform.h"
#include "engine/platform/window.h"
#include "engine/scene/scene_world.h"
#include "engine/ui/editor_framework/editor_chrome_controller.h"
#include "engine/ui/editor_framework/editor_services.h"
#include "engine/ui/editor_tools/editor_tool_manager.h"
#include "tests/unit/editor_app/editor_formal_pane_registry_test_support.h"
#include <gtest/gtest.h>

#include <array>
#include <cstdint>
#include <optional>
#include <ranges>
#include <string>

namespace duct::editor {
namespace {

using test_support::CreateFormalFrozenEditorPaneRegistry;

using ProductDrawFixture = dgui::test_support::NativeDockFixture;

enum class ProductFrameDisposition : std::uint8_t {
    Commit,
    Abort,
};

class NativeFrameGuard final {
  public:
    NativeFrameGuard() { dgui::test::BeginNativeFrame(); }
    ~NativeFrameGuard() {
        if (active_) {
            dgui::test::EndNativeFrame();
        }
    }

    NativeFrameGuard(const NativeFrameGuard&) = delete;
    auto operator=(const NativeFrameGuard&) -> NativeFrameGuard& = delete;

    void End() {
        dgui::test::EndNativeFrame();
        active_ = false;
    }

  private:
    bool active_ = true;
};

struct ProductFrameEnvironment {
    app::EngineContext& engine;
    scene::SceneWorld& sceneWorld;
    EditorDomainSession& domain;
    ProductDrawFixture& fixture;
    dgui::DguiRuntime& dguiRuntime;
    EditorChromeController& chrome;
    EditorSettingsSession& settings;
};

[[nodiscard]] auto TestScenePreview() noexcept -> render_runtime::RenderRuntimeInstance* {
    // The workbench only checks this opaque owner for identity; the test never dereferences it.
    return reinterpret_cast<render_runtime::RenderRuntimeInstance*>(
        static_cast<std::uintptr_t>(1U));
}

[[nodiscard]] auto RunProductSurfaceFrame(EditorProductSurface& surface,
                                          ProductFrameEnvironment environment,
                                          ProductFrameDisposition disposition) -> Result<void> {
    DUCT_TRY_ASSIGN(auto domainFrame, environment.domain.BeginFrame(environment.sceneWorld));
    static_cast<void>(domainFrame);
    DUCT_TRY_ASSIGN(auto paneInputs, surface.PaneFrameInputs());
    DUCT_TRY_ASSIGN(auto snapshot,
                    CaptureEditorProductFrameSnapshot(environment.domain, paneInputs));

    NativeFrameGuard nativeFrame;
    DUCT_TRY_ASSIGN(auto dguiFrame,
                    dgui::test::BeginFrame(environment.dguiRuntime, environment.fixture.draw));
    EditorProductStyleSheet styleSheet;
    DUCT_TRY_ASSIGN(auto style, styleSheet.Resolve({
                                    .theme = &environment.fixture.theme,
                                    .scale = dguiFrame.Context().Ui()->scale,
                                    .dpiGeneration = dguiFrame.Context().RuntimeGeneration(),
                                }));
    DUCT_TRY(surface.Draw({.engine = &environment.engine,
                           .domain = &environment.domain,
                           .chrome = &environment.chrome,
                           .dguiFrame = &dguiFrame,
                           .style = &style.get(),
                           .frame = snapshot.View(),
                           .interactionEnabled = false}));
    DUCT_TRY_ASSIGN(auto frameEnd, dguiFrame.End());
    static_cast<void>(frameEnd);
    nativeFrame.End();

    if (disposition == ProductFrameDisposition::Abort) {
        surface.AbortFrame();
        return environment.domain.AbortFrame();
    }

    editor_framework::EditorServices services{
        .dguiFrame = &dguiFrame,
        .theme = &environment.fixture.theme,
        .reflection = environment.domain.Reflection(),
        .editContext = &environment.domain.EditContext(),
        .input = environment.domain.InputSystem(),
        .tools = &environment.domain.Tools(),
        .activeToolName = environment.domain.Tools().ActiveToolName(),
        .documents = &environment.domain.Documents(),
        .projectSession = &environment.domain.ProjectSession(),
        .ownerWindow = environment.engine.window,
    };
    DUCT_TRY(surface.Commit({.engine = &environment.engine,
                             .domain = &environment.domain,
                             .chrome = &environment.chrome,
                             .services = &services,
                             .settings = &environment.settings}));
    return environment.domain.EndFrame();
}

[[nodiscard]] auto SerializeProductOnly(EditorWorkspaceLayoutBundle bundle) -> Result<std::string> {
    for (auto& host : bundle.dockHosts) {
        host.blob.reset();
    }
    return SerializeEditorWorkspaceLayout(bundle);
}

class FormalProductFrameTest : public ::testing::Test {
  protected:
    void SetUp() override {
        auto createdPlatform =
            platform::Platform::Create({.appName = "Duct Editor characterization"});
        if (createdPlatform.IsErr()) {
            GTEST_SKIP() << "No display service for formal product frame: "
                         << createdPlatform.GetError().Message();
        }
        platform.emplace(std::move(createdPlatform).Unwrap());
        auto createdWindow = platform->CreateWindow(
            {.title = "Duct Editor characterization",
             .width = 1280,
             .height = 720,
             .surfaceIntent = platform::WindowSurfaceIntent::NativeHandleOnly,
             .initialVisibility = platform::WindowInitialVisibility::Deferred});
        ASSERT_TRUE(createdWindow.IsOk()) << createdWindow.GetError().Message();
        window.emplace(std::move(createdWindow).Unwrap());
        engine = {
            .platform = &*platform,
            .window = &*window,
            .primaryWindowId = window->Id(),
            .world = &world,
            .sceneWorld = &sceneWorld,
        };
        auto initialized = domain.Initialize(engine);
        ASSERT_TRUE(initialized.IsOk()) << initialized.GetError().Message();
        domainInitialized = true;
    }

    void TearDown() override {
        if (domainInitialized) {
            domain.Shutdown();
        }
    }

    [[nodiscard]] auto FrameEnvironment() -> ProductFrameEnvironment {
        return {.engine = engine,
                .sceneWorld = sceneWorld,
                .domain = domain,
                .fixture = fixture,
                .dguiRuntime = dguiRuntime,
                .chrome = chrome,
                .settings = settings};
    }

    dgui::test::ImGuiContextGuard contextGuard{1280.0F, 720.0F};
    ProductDrawFixture fixture;
    std::optional<platform::Platform> platform;
    std::optional<platform::Window> window;
    ecs::World world;
    scene::SceneWorld sceneWorld{world};
    app::EngineContext engine{};
    EditorDomainSession domain;
    bool domainInitialized = false;
    dgui::DguiRuntime dguiRuntime;
    EditorChromeController chrome;
    EditorSettingsSession settings;
};

[[nodiscard]] auto MakeValidInput(std::string_view documentName,
                                  std::span<const core::SceneEntityId> selected,
                                  std::optional<core::SceneEntityId> primary,
                                  std::span<const EditorProductPaneFrameInput> panes)
    -> EditorProductFrameInput {
    return EditorProductFrameInput{
        .frameSerial = 7,
        .activeDocumentName = documentName,
        .activeDocumentType = editor_framework::EditorDocumentType::Scene,
        .activeDocumentDirty = true,
        .selectedEntities = selected,
        .primarySelection = primary,
        .activeToolName = "translate",
        .viewportCamera = {},
        .viewportSize = EditorViewportSize{.width = 1920, .height = 1080},
        .viewportDiagnostic = EditorViewportPreviewDiagnosticState::Ready,
        .panes = panes,
    };
}

TEST(EditorProductProjection, OwnsProjectedStringsAndArraysAcrossSourceMutation) {
    std::string documentName = "Foundry Blockout";
    std::string unavailableReason = "Profiler is disconnected";
    const std::array selected{
        core::SceneEntityId{0x10, 0x20},
        core::SceneEntityId{0x30, 0x40},
    };
    const std::array panes{
        EditorProductPaneFrameInput{
            .uiKey = EditorUiKey{101},
            .pane = EditorPaneInstanceId{201},
            .stableKey = MakeEditorPaneStableKey(kEditorSceneViewportStableKey),
        },
        EditorProductPaneFrameInput{
            .uiKey = EditorUiKey{102},
            .pane = EditorPaneInstanceId{202},
            .stableKey = MakeEditorPaneStableKey("profiler.hotspots"),
            .availability = EditorProductPaneAvailability::Unavailable,
            .unavailableReason = unavailableReason,
        },
    };

    auto captured = EditorProductFrameSnapshot::Capture(
        MakeValidInput(documentName, selected, selected.front(), panes));
    ASSERT_TRUE(captured.IsOk()) << captured.GetError().Message();
    auto snapshot = std::move(captured).Unwrap();

    documentName.assign("mutated");
    unavailableReason.assign("mutated");
    const auto view = snapshot.View();
    EXPECT_EQ(view.activeDocumentName, "Foundry Blockout");
    ASSERT_EQ(view.selectedEntities.size(), 2U);
    EXPECT_EQ(view.selectedEntities[1], selected[1]);
    ASSERT_EQ(view.panes.size(), 2U);
    EXPECT_EQ(view.panes[1].unavailableReason, "Profiler is disconnected");
}

TEST(EditorProductProjection, RejectsDuplicateUiKeysAndPaneIds) {
    const std::array panes{
        EditorProductPaneFrameInput{
            .uiKey = EditorUiKey{101},
            .pane = EditorPaneInstanceId{201},
            .stableKey = MakeEditorPaneStableKey(kEditorSceneViewportStableKey),
        },
        EditorProductPaneFrameInput{
            .uiKey = EditorUiKey{101},
            .pane = EditorPaneInstanceId{202},
            .stableKey = MakeEditorPaneStableKey(kEditorInspectorStableKey),
        },
    };

    const auto captured = EditorProductFrameSnapshot::Capture(
        MakeValidInput("Foundry Blockout", {}, std::nullopt, panes));
    ASSERT_TRUE(captured.IsErr());
    EXPECT_EQ(captured.GetError().Code(), ErrorCode::InvalidData);
}

TEST(EditorProductProjection, RejectsInconsistentPaneAndViewportStates) {
    const std::array panes{
        EditorProductPaneFrameInput{
            .uiKey = EditorUiKey{101},
            .pane = EditorPaneInstanceId{201},
            .stableKey = MakeEditorPaneStableKey("profiler.hotspots"),
            .availability = EditorProductPaneAvailability::Unavailable,
        },
    };
    auto input = MakeValidInput("Foundry Blockout", {}, std::nullopt, panes);
    input.viewportDiagnostic = EditorViewportPreviewDiagnosticState::DeviceLost;

    const auto captured = EditorProductFrameSnapshot::Capture(input);
    ASSERT_TRUE(captured.IsErr());
    EXPECT_EQ(captured.GetError().Code(), ErrorCode::InvalidData);
}

TEST(EditorProductProjection, DomainSessionRejectsMissingRequiredEngineServices) {
    app::EngineContext engine{};
    EditorDomainSession domain;

    const auto initialized = domain.Initialize(engine);
    ASSERT_TRUE(initialized.IsErr());
    EXPECT_EQ(initialized.GetError().Code(), ErrorCode::InvalidData);
}

TEST_F(FormalProductFrameTest, SuccessfulDrawAbortKeepsAcceptedWorkspaceStable) {
    auto created = EditorProductSurface::Create(
        {.paneRegistry = std::move(CreateFormalFrozenEditorPaneRegistry()).Unwrap()});
    ASSERT_TRUE(created.IsOk()) << created.GetError().Message();
    auto surface = std::move(created).Unwrap();

    auto before = surface.CaptureLayout();
    ASSERT_TRUE(before.IsOk()) << before.GetError().Message();
    ASSERT_EQ(before.Unwrap().product.panes.size(), 6U);
    ASSERT_EQ(before.Unwrap().dockHosts.size(), 3U);
    EXPECT_TRUE(std::ranges::none_of(before.Unwrap().dockHosts,
                                     [](const auto& host) { return host.blob.has_value(); }));
    EXPECT_FALSE(surface.HasPendingFrame());

    auto aborted =
        RunProductSurfaceFrame(surface, FrameEnvironment(), ProductFrameDisposition::Abort);
    ASSERT_TRUE(aborted.IsOk()) << aborted.GetError().Message();
    EXPECT_FALSE(surface.HasPendingFrame());

    auto after = surface.CaptureLayout();
    ASSERT_TRUE(after.IsOk()) << after.GetError().Message();
    auto serializedBefore = SerializeEditorWorkspaceLayout(before.Unwrap());
    auto serializedAfter = SerializeEditorWorkspaceLayout(after.Unwrap());
    ASSERT_TRUE(serializedBefore.IsOk()) << serializedBefore.GetError().Message();
    ASSERT_TRUE(serializedAfter.IsOk()) << serializedAfter.GetError().Message();
    EXPECT_EQ(serializedAfter.Unwrap(), serializedBefore.Unwrap());
}

TEST(EditorProductProjection, WorkbenchCaptureDelegatesToTheFormalWorkspaceOwner) {
    ecs::World world;
    scene::SceneWorld sceneWorld(world);
    app::EngineContext engine{.world = &world, .sceneWorld = &sceneWorld};
    EditorSettingsSession settings;
    EditorWorkbench workbench;
    auto initialized = workbench.Initialize(engine, {.settings = &settings});
    ASSERT_TRUE(initialized.IsOk()) << initialized.GetError().Message();

    auto captured = workbench.CaptureLayoutSnapshot();

    ASSERT_TRUE(captured.IsOk()) << captured.GetError().Message();
    EXPECT_EQ(captured.Unwrap().product.schemaVersion,
              EditorWorkspaceLayoutDocument::kSchemaVersion);
    EXPECT_EQ(captured.Unwrap().product.panes.size(), 6U);
    EXPECT_EQ(captured.Unwrap().dockHosts.size(), 3U);
    EXPECT_TRUE(std::ranges::none_of(captured.Unwrap().dockHosts,
                                     [](const auto& host) { return host.blob.has_value(); }));
    workbench.Shutdown(engine, EditorWorkbenchShutdownPolicy::DiscardTransientState);
}

TEST_F(FormalProductFrameTest, CommitCapturesAndReloadsFormalNativeV4Layout) {
    auto created = EditorProductSurface::Create(
        {.paneRegistry = std::move(CreateFormalFrozenEditorPaneRegistry()).Unwrap()});
    ASSERT_TRUE(created.IsOk()) << created.GetError().Message();
    auto surface = std::move(created).Unwrap();

    auto committed =
        RunProductSurfaceFrame(surface, FrameEnvironment(), ProductFrameDisposition::Commit);
    ASSERT_TRUE(committed.IsOk()) << committed.GetError().Message();
    EXPECT_FALSE(surface.HasPendingFrame());
    auto captured = surface.CaptureLayout();
    ASSERT_TRUE(captured.IsOk()) << captured.GetError().Message();
    EXPECT_EQ(captured.Unwrap().product.panes.size(), 6U);
    ASSERT_EQ(captured.Unwrap().dockHosts.size(), 3U);
    EXPECT_TRUE(std::ranges::all_of(captured.Unwrap().dockHosts,
                                    [](const auto& host) { return host.blob.has_value(); }));

    auto serialized = SerializeEditorWorkspaceLayout(captured.Unwrap());
    ASSERT_TRUE(serialized.IsOk()) << serialized.GetError().Message();
    auto reloaded = DeserializeEditorWorkspaceLayout(serialized.Unwrap());
    ASSERT_TRUE(reloaded.IsOk()) << reloaded.GetError().Message();
    auto restoredCreated = EditorProductSurface::Create(
        {.paneRegistry = std::move(CreateFormalFrozenEditorPaneRegistry()).Unwrap()});
    ASSERT_TRUE(restoredCreated.IsOk()) << restoredCreated.GetError().Message();
    auto restored = std::move(restoredCreated).Unwrap();
    auto restoredLayout = restored.RestoreLayout(reloaded.Unwrap());
    ASSERT_TRUE(restoredLayout.IsOk()) << restoredLayout.GetError().Message();

    auto restoredFrame =
        RunProductSurfaceFrame(restored, FrameEnvironment(), ProductFrameDisposition::Commit);
    ASSERT_TRUE(restoredFrame.IsOk()) << restoredFrame.GetError().Message();
    auto recaptured = restored.CaptureLayout();
    ASSERT_TRUE(recaptured.IsOk()) << recaptured.GetError().Message();
    EXPECT_EQ(recaptured.Unwrap().product.schemaVersion,
              EditorWorkspaceLayoutDocument::kSchemaVersion);
    auto capturedProduct = SerializeProductOnly(captured.Unwrap());
    auto recapturedProduct = SerializeProductOnly(recaptured.Unwrap());
    ASSERT_TRUE(capturedProduct.IsOk()) << capturedProduct.GetError().Message();
    ASSERT_TRUE(recapturedProduct.IsOk()) << recapturedProduct.GetError().Message();
    EXPECT_EQ(recapturedProduct.Unwrap(), capturedProduct.Unwrap());
    ASSERT_EQ(recaptured.Unwrap().dockHosts.size(), 3U);
    EXPECT_TRUE(std::ranges::all_of(recaptured.Unwrap().dockHosts,
                                    [](const auto& host) { return host.blob.has_value(); }));
}

TEST_F(FormalProductFrameTest, WorkbenchFormalFrameOwnsProductCommitAndAbort) {
    EditorWorkbench workbench;
    auto initializationEngine = engine;
    initializationEngine.window = nullptr;
    initializationEngine.primaryWindowId = {};
    auto initialized = workbench.Initialize(initializationEngine, {.settings = &settings});
    ASSERT_TRUE(initialized.IsOk()) << initialized.GetError().Message();

    {
        NativeFrameGuard nativeFrame;
        auto dguiFrame = dgui::test::BeginFrame(dguiRuntime, fixture.draw);
        ASSERT_TRUE(dguiFrame.IsOk()) << dguiFrame.GetError().Message();
        auto begun = workbench.BeginEditorFrame(engine, {.dguiFrame = &dguiFrame.Unwrap(),
                                                         .theme = &fixture.theme,
                                                         .scenePreview = TestScenePreview()});
        ASSERT_TRUE(begun.IsOk()) << begun.GetError().Message();
        EditorDrawContext draw{.scenePreview = TestScenePreview()};
        auto drawn = workbench.Draw(engine, draw);
        ASSERT_TRUE(drawn.IsOk()) << drawn.GetError().Message();
        ASSERT_TRUE(dguiFrame.Unwrap().End().IsOk());
        nativeFrame.End();
        auto ended = workbench.EndEditorFrame(engine);
        ASSERT_TRUE(ended.IsOk()) << ended.GetError().Message();
    }

    auto committed = workbench.CaptureLayoutSnapshot();
    ASSERT_TRUE(committed.IsOk()) << committed.GetError().Message();
    EXPECT_TRUE(std::ranges::all_of(committed.Unwrap().dockHosts,
                                    [](const auto& host) { return host.blob.has_value(); }));
    auto committedText = SerializeProductOnly(committed.Unwrap());
    ASSERT_TRUE(committedText.IsOk()) << committedText.GetError().Message();

    {
        NativeFrameGuard nativeFrame;
        auto dguiFrame = dgui::test::BeginFrame(dguiRuntime, fixture.draw);
        ASSERT_TRUE(dguiFrame.IsOk()) << dguiFrame.GetError().Message();
        auto begun = workbench.BeginEditorFrame(engine, {.dguiFrame = &dguiFrame.Unwrap(),
                                                         .theme = &fixture.theme,
                                                         .scenePreview = TestScenePreview()});
        ASSERT_TRUE(begun.IsOk()) << begun.GetError().Message();
        EditorDrawContext draw{.scenePreview = TestScenePreview()};
        auto drawn = workbench.Draw(engine, draw);
        ASSERT_TRUE(drawn.IsOk()) << drawn.GetError().Message();
        ASSERT_TRUE(dguiFrame.Unwrap().End().IsOk());
        nativeFrame.End();
        auto aborted = workbench.AbortEditorFrame(engine);
        ASSERT_TRUE(aborted.IsOk()) << aborted.GetError().Message();
    }

    auto afterAbort = workbench.CaptureLayoutSnapshot();
    ASSERT_TRUE(afterAbort.IsOk()) << afterAbort.GetError().Message();
    EXPECT_TRUE(std::ranges::all_of(afterAbort.Unwrap().dockHosts,
                                    [](const auto& host) { return host.blob.has_value(); }));
    auto afterAbortText = SerializeProductOnly(afterAbort.Unwrap());
    ASSERT_TRUE(afterAbortText.IsOk()) << afterAbortText.GetError().Message();
    EXPECT_EQ(afterAbortText.Unwrap(), committedText.Unwrap());
    workbench.Shutdown(engine, EditorWorkbenchShutdownPolicy::DiscardTransientState);
}

} // namespace
} // namespace duct::editor
