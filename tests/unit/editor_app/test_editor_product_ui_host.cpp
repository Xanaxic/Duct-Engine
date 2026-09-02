#include "editor-app/app/bootstrap/editor_settings_session.h"
#include "editor-app/app/bootstrap/editor_startup_gates.h"
#include "editor-app/app/render/editor_product_ui_backend.h"
#include "editor-app/app/render/editor_product_ui_host.h"
#include "editor-app/app/render/editor_render_path.h"
#include "editor-app/app/workbench/editor_workbench.h"
#include "tests/unit/editor_app/editor_box_resource_test_support.h"

#include "engine/application/engine_context.h"
#include "engine/application/startup_gates.h"
#include "engine/application/startup_transaction.h"
#include "engine/core/error/error_code.h"
#include "engine/ecs/world.h"
#include "engine/platform/platform.h"
#include "engine/platform/window.h"
#include "engine/scene/scene_world.h"
#include "tests/shared/rendering/mock_rhi_device.h"

#include <gtest/gtest.h>

#include <array>
#include <utility>

namespace {

template <typename T>
concept HasPublicFontResolver = requires(T& host) { host.FontResolver(); };

static_assert(!HasPublicFontResolver<duct::editor::EditorProductUiHost>);

TEST(EditorProductUiScaleRebuildPolicy, IgnoresUnsignaledPlatformDensityChanges) {
    auto rebuild =
        duct::editor::detail::ShouldRequestEditorUiScaleRebuild(1.5F, 1.0F, 1.0F, std::nullopt);

    ASSERT_TRUE(rebuild.IsOk()) << rebuild.GetError().Message();
    EXPECT_FALSE(rebuild.Unwrap());
}

TEST(EditorProductUiScaleRebuildPolicy, IgnoresSameDisplayScaleNotification) {
    auto rebuild = duct::editor::detail::ShouldRequestEditorUiScaleRebuild(1.5F, 1.0F, 1.0F, 1.5F);

    ASSERT_TRUE(rebuild.IsOk()) << rebuild.GetError().Message();
    EXPECT_FALSE(rebuild.Unwrap());
}

TEST(EditorProductUiScaleRebuildPolicy, RebuildsForChangedDisplayScaleNotification) {
    auto rebuild = duct::editor::detail::ShouldRequestEditorUiScaleRebuild(1.5F, 1.0F, 1.0F, 1.0F);

    ASSERT_TRUE(rebuild.IsOk()) << rebuild.GetError().Message();
    EXPECT_TRUE(rebuild.Unwrap());
}

TEST(EditorProductUiScaleRebuildPolicy, RebuildsForUserScaleChangeWithoutDisplayNotification) {
    auto rebuild =
        duct::editor::detail::ShouldRequestEditorUiScaleRebuild(1.5F, 1.0F, 1.25F, std::nullopt);

    ASSERT_TRUE(rebuild.IsOk()) << rebuild.GetError().Message();
    EXPECT_TRUE(rebuild.Unwrap());
}

TEST(EditorRenderPathShutdownPolicy, StartupFailureDiscardsTransientUserState) {
    auto policy = duct::editor::ResolveEditorWorkbenchShutdownPolicy(
        duct::app::RenderPathShutdownDisposition::StartupFailed);

    ASSERT_TRUE(policy.IsOk()) << policy.GetError().Message();
    EXPECT_EQ(policy.Unwrap(), duct::editor::EditorWorkbenchShutdownPolicy::DiscardTransientState);
}

TEST(EditorRenderPathShutdownPolicy, ExistingNormalAndRuntimeFailurePersistenceIsPreserved) {
    for (const auto disposition : {duct::app::RenderPathShutdownDisposition::NormalExit,
                                   duct::app::RenderPathShutdownDisposition::RuntimeFailure}) {
        auto policy = duct::editor::ResolveEditorWorkbenchShutdownPolicy(disposition);
        ASSERT_TRUE(policy.IsOk()) << policy.GetError().Message();
        EXPECT_EQ(policy.Unwrap(), duct::editor::EditorWorkbenchShutdownPolicy::PersistUserState);
    }
}

TEST(EditorRenderPathShutdownPolicy, UnknownDispositionFailsClosed) {
    auto policy = duct::editor::ResolveEditorWorkbenchShutdownPolicy(
        static_cast<duct::app::RenderPathShutdownDisposition>(0xFF));

    ASSERT_TRUE(policy.IsErr());
    EXPECT_EQ(policy.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(EditorProductUiHost, BeginFrameBeforeInitializeIsRejected) {
    duct::editor::EditorProductUiHost host;
    duct::platform::Window window;

    EXPECT_EQ(host.State(), duct::editor::EditorUiHostState::Cold);
    EXPECT_FALSE(host.HasFinalizedFrame());

    auto frame = host.BeginFrame(window, 1.0F / 60.0F);

    ASSERT_TRUE(frame.IsErr());
    EXPECT_EQ(frame.GetError().Code(), duct::ErrorCode::InvalidState);
    EXPECT_FALSE(host.HasFinalizedFrame());
}

TEST(EditorProductUiHost, InvalidDescriptorRemainsInvalidData) {
    duct::editor::EditorProductUiHost host;
    duct::app::EngineContext missingServices;

    auto initialized = host.Initialize(missingServices, {});

    ASSERT_TRUE(initialized.IsErr());
    EXPECT_EQ(initialized.GetError().Code(), duct::ErrorCode::InvalidData);
    EXPECT_EQ(host.State(), duct::editor::EditorUiHostState::Cold);
}

TEST(EditorProductUiHost, FormalEditorDescriptorRequiresManagedToolWindows) {
    const auto defaultDesc = duct::editor::EditorProductUiHostDesc{};
    EXPECT_EQ(defaultDesc.backendOptions.multiViewportPolicy,
              duct::imgui_backend::MultiViewportPolicy::Disabled);

    const auto editorDesc = duct::editor::BuildFormalEditorProductUiHostDesc("shaders", 2);
    EXPECT_EQ(editorDesc.backendOptions.multiViewportPolicy,
              duct::imgui_backend::MultiViewportPolicy::Required);
    EXPECT_EQ(editorDesc.backendOptions.supplementalPresentMode, duct::rhi::PresentMode::Fifo);
    EXPECT_GT(editorDesc.backendOptions.multiViewportBudget.maxManagedAuxiliaryWindows, 0U);
    EXPECT_GT(editorDesc.backendOptions.multiViewportBudget.maxQueuedFaults, 0U);
}

TEST(EditorProductUiBackend, RequiredModeSuppliesCompleteSupplementalPresentationContract) {
    duct::platform::Platform platform;
    duct::platform::Window window;
    duct::tests::rendering::MockDevice device;
    device.SetBackend(duct::rhi::Backend::D3D12);
    device.SetPrimaryPresentationTarget(1280, 720, duct::rhi::Format::B8G8R8A8_UNorm);
    duct::app::EngineContext engine{
        .platform = &platform,
        .window = &window,
        .rhiDevice = &device,
        .primaryPresentationTarget = device.PrimaryPresentationTarget(),
    };
    duct::imgui_backend::ImGuiBackendDesc backendDesc;
    const duct::editor::EditorProductUiBackendOptions options{
        .multiViewportPolicy = duct::imgui_backend::MultiViewportPolicy::Required,
        .supplementalPresentMode = duct::rhi::PresentMode::Fifo,
        .multiViewportBudget =
            {
                .maxManagedAuxiliaryWindows = 7,
                .maxQueuedFaults = 11,
            },
    };

    auto configured =
        duct::editor::ConfigureEditorProductMultiViewportBackend(backendDesc, engine, options);

    ASSERT_TRUE(configured.IsOk()) << configured.GetError().Message();
    EXPECT_EQ(backendDesc.multiViewportPolicy, duct::imgui_backend::MultiViewportPolicy::Required);
    EXPECT_EQ(backendDesc.platform, &platform);
    EXPECT_EQ(backendDesc.primaryWindow, &window);
    EXPECT_EQ(backendDesc.primaryPresentationTarget, device.PrimaryPresentationTarget());
    EXPECT_EQ(backendDesc.supplementalWindowSurfaceIntent,
              duct::platform::WindowSurfaceIntent::NativeHandleOnly);
    EXPECT_EQ(backendDesc.supplementalPresentMode, duct::rhi::PresentMode::Fifo);
    EXPECT_EQ(backendDesc.multiViewportBudget.maxManagedAuxiliaryWindows, 7U);
    EXPECT_EQ(backendDesc.multiViewportBudget.maxQueuedFaults, 11U);
}

TEST(EditorProductUiHost, InitializationFailureRollsBackToRetryableColdState) {
    duct::editor::EditorProductUiHost host;
    duct::app::EngineContext missingServices;
    const duct::editor::EditorProductUiHostDesc desc{
        .shaderDir = "shaders",
        .framesInFlight = 2,
        .ownerName = "HostCpuTest",
    };

    auto first = host.Initialize(missingServices, desc);
    ASSERT_TRUE(first.IsErr());
    EXPECT_EQ(first.GetError().Code(), duct::ErrorCode::NotInitialized);
    EXPECT_EQ(host.State(), duct::editor::EditorUiHostState::Cold);
    EXPECT_FALSE(host.HasLiveGeneration());

    auto retry = host.Initialize(missingServices, desc);
    ASSERT_TRUE(retry.IsErr());
    EXPECT_EQ(retry.GetError().Code(), duct::ErrorCode::NotInitialized);
    EXPECT_EQ(host.State(), duct::editor::EditorUiHostState::Cold);
    EXPECT_FALSE(host.HasLiveGeneration());
}

TEST(EditorProductUiHost, BackendQueryBeforeInitializeIsNotInitialized) {
    duct::editor::EditorProductUiHost host;

    auto capture = host.InputCaptureState();

    ASSERT_TRUE(capture.IsErr());
    EXPECT_EQ(capture.GetError().Code(), duct::ErrorCode::NotInitialized);
}

TEST(EditorProductUiHost, InactiveResizeStatesRemainNoOp) {
    duct::editor::EditorProductUiHost host;

    auto cold = host.HandleFramebufferResized(0, 0);
    ASSERT_TRUE(cold.IsOk()) << cold.GetError().Message();

    duct::app::EngineContext missingServices;
    ASSERT_TRUE(host.ShutdownAfterDrain(missingServices).IsOk());
    auto destroyed = host.HandleFramebufferResized(0, 0);
    ASSERT_TRUE(destroyed.IsOk()) << destroyed.GetError().Message();
}

TEST(EditorProductUiHost, CleanColdHostCanShutdownAndDestructWithoutGpuServices) {
    duct::editor::EditorProductUiHost host;
    duct::app::EngineContext missingServices;

    auto shutdown = host.ShutdownAfterDrain(missingServices);

    ASSERT_TRUE(shutdown.IsOk()) << shutdown.GetError().Message();
    EXPECT_EQ(host.State(), duct::editor::EditorUiHostState::Destroyed);
    EXPECT_FALSE(host.HasLiveGeneration());

    duct::platform::Window window;
    auto frame = host.BeginFrame(window, 1.0F / 60.0F);
    ASSERT_TRUE(frame.IsErr());
    EXPECT_EQ(frame.GetError().Code(), duct::ErrorCode::InvalidState);

    auto capture = host.InputCaptureState();
    ASSERT_TRUE(capture.IsErr());
    EXPECT_EQ(capture.GetError().Code(), duct::ErrorCode::InvalidState);
}

TEST(EditorWorkbenchInitialization, DoesNotRequireFrameScopedTheme) {
    duct::ecs::World world;
    duct::scene::SceneWorld sceneWorld(world);
    duct::app::EngineContext engine{
        .world = &world,
        .sceneWorld = &sceneWorld,
    };
    duct::editor::test_support::EditorBoxResourceHarness editorBox;
    ASSERT_TRUE(editorBox.Initialize().IsOk());
    editorBox.Bind(engine);
    duct::editor::EditorWorkbench workbench;
    duct::editor::EditorSettingsSession settings;

    auto initialized = workbench.Initialize(engine, {.settings = &settings});

    ASSERT_TRUE(initialized.IsOk()) << initialized.GetError().Message();
    workbench.Shutdown(engine, duct::editor::EditorWorkbenchShutdownPolicy::PersistUserState);
}

TEST(EditorWorkbenchInitialization, ConsumesDocumentSceneAndWorkspaceStartupGatesInOrder) {
    auto planResult = duct::editor::BuildEditorProductStartupPlan();
    ASSERT_TRUE(planResult.IsOk()) << planResult.GetError().Message();
    auto plan = std::move(planResult).Unwrap();
    auto transactionResult = duct::app::StartupTransaction::Create(plan, nullptr);
    ASSERT_TRUE(transactionResult.IsOk()) << transactionResult.GetError().Message();
    auto transaction = std::move(transactionResult).Unwrap();

    const std::array bootstrapSegment{duct::editor::EditorBootstrapValidationGate()};
    auto bootstrapWriterResult = transaction->CreateGateWriter(bootstrapSegment);
    ASSERT_TRUE(bootstrapWriterResult.IsOk()) << bootstrapWriterResult.GetError().Message();
    auto bootstrapWriter = std::move(bootstrapWriterResult).Unwrap();
    ASSERT_TRUE(bootstrapWriter.BeginGate(bootstrapSegment[0].id).IsOk());
    ASSERT_TRUE(bootstrapWriter.CompleteGate().IsOk());

    auto applicationWriterResult =
        transaction->CreateGateWriter(duct::app::ApplicationCreateStartupGates());
    ASSERT_TRUE(applicationWriterResult.IsOk()) << applicationWriterResult.GetError().Message();
    auto applicationWriter = std::move(applicationWriterResult).Unwrap();
    for (const auto& gate : duct::app::ApplicationCreateStartupGates()) {
        ASSERT_TRUE(applicationWriter.BeginGate(gate.id).IsOk());
        ASSERT_TRUE(applicationWriter.CompleteGate().IsOk());
    }

    auto editorWriterResult =
        transaction->CreateGateWriter(duct::editor::EditorRenderPathStartupGates());
    ASSERT_TRUE(editorWriterResult.IsOk()) << editorWriterResult.GetError().Message();
    auto editorWriter = std::move(editorWriterResult).Unwrap();
    for (const auto& gate : duct::editor::EditorRenderPathStartupGates().first(2)) {
        ASSERT_TRUE(editorWriter.BeginGate(gate.id).IsOk());
        ASSERT_TRUE(editorWriter.CompleteGate().IsOk());
    }

    duct::ecs::World world;
    duct::scene::SceneWorld sceneWorld(world);
    duct::app::EngineContext engine{
        .world = &world,
        .sceneWorld = &sceneWorld,
    };
    duct::editor::test_support::EditorBoxResourceHarness editorBox;
    ASSERT_TRUE(editorBox.Initialize().IsOk());
    editorBox.Bind(engine);
    duct::editor::EditorWorkbench workbench;
    duct::editor::EditorSettingsSession settings;

    auto initialized = workbench.Initialize(engine, {.settings = &settings}, &editorWriter);

    ASSERT_TRUE(initialized.IsOk()) << initialized.GetError().Message();
    EXPECT_TRUE(
        transaction->ValidateGateSegmentCompleted(duct::editor::EditorRenderPathStartupGates())
            .IsOk());
    workbench.Shutdown(engine, duct::editor::EditorWorkbenchShutdownPolicy::DiscardTransientState);
}

} // namespace
