#include "engine/application/application.h"
#include "engine/application/engine_context.h"
#include "engine/application/render_path.h"
#include "engine/application/render_path_runtime_contract.h"
#include "engine/application/startup_gates.h"
#include "engine/application/startup_transaction.h"
#include "engine/core/config/project_config.h"
#include "engine/core/error/result_macros.h"
#include "engine/core/identity/project_id.h"
#include "engine/core/io/path_codec.h"
#include "engine/platform/platform.h"
#include "engine/platform/window.h"
#include "engine/rendering/frame_graph/frame_graph.h"
#include "engine/rendering/rhi/rhi_command_list.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/rhi/rhi_rendering.h"
#include "tests/shared/rendering/required_validation_diagnostics_guard.h"
#include "tests/shared/temp_dir.h"

#include <SDL3/SDL_video.h>
#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

auto BuildPresentationClearGraph(duct::app::RenderPathFrameContext& context) -> duct::Result<void> {
    if (!context.renderFrameResource) {
        return duct::Result<void>::Err(duct::ErrorCode::InvalidState,
                                       "Presentation clear requires frame resource context",
                                       duct::ErrorSubsystem::Rendering);
    }
    auto& builder = context.frameGraph.GetBuilder();
    const duct::rhi::FrameResourceContext frame{
        .frameSlot = context.renderFrameResource->frameSlot,
        .framesInFlight = context.renderFrameResource->framesInFlight,
        .frameSerial = context.renderFrameResource->frameSerial};
    std::uint32_t targetIndex = 0;
    for (const auto& acquired : context.acquiredPresentationTargets) {
        const auto suffix = std::to_string(targetIndex++);
        DUCT_TRY_ASSIGN(auto backbuffer, builder.ImportPresentationTarget(
                                             ("application_loop.target." + suffix).c_str(),
                                             acquired.target, acquired.info, frame));
        DUCT_TRY(builder.BeginPass(
            "application_loop.clear." + suffix, duct::frame_graph::PassType::Graphics,
            [backbuffer, info = acquired.info](
                duct::frame_graph::ExecuteContext& execute) -> duct::Result<void> {
                DUCT_TRY_ASSIGN(auto target,
                                execute.ResolvePresentationTarget(
                                    backbuffer, duct::frame_graph::FrameAccessIntent::Write));
                duct::rhi::RenderingInfo rendering;
                rendering.colorAttachment.target.kind =
                    duct::rhi::RenderingAttachmentTargetKind::PresentationTarget;
                rendering.colorAttachment.target.presentationTarget = target;
                rendering.colorAttachment.format = info.colorFormat;
                rendering.colorAttachment.clearColor = {0.12F, 0.18F, 0.25F, 1.0F};
                rendering.colorAttachment.loadOp = duct::rhi::LoadOp::Clear;
                rendering.colorAttachment.storeOp = duct::rhi::StoreOp::Store;
                rendering.colorAttachment.finalState = duct::rhi::ResourceState::Present;
                rendering.renderWidth = info.width;
                rendering.renderHeight = info.height;
                rendering.transitionPolicy = duct::rhi::RenderingTransitionPolicy::External;
                DUCT_TRY(execute.commandList.BeginRendering(rendering));
                return execute.commandList.EndRendering();
            }));
        DUCT_TRY(builder.SetColorAttachment(backbuffer, duct::rhi::LoadOp::Clear,
                                            duct::rhi::StoreOp::Store));
    }
    return duct::Result<void>::Ok();
}

struct StartupHandoffObservation final {
    bool factoryCalled = false;
    duct::rhi::Backend actualBackend = duct::rhi::Backend::Vulkan;
    duct::rhi::ValidationDiagnosticsHandle validationDiagnostics;
    bool sdlWindowDeclaresVulkan = false;
    bool initialWindowVisible = true;
    std::optional<bool> firstTickVisible;
    bool visibleWhenQuitRequested = false;
    bool quitRequested = false;
    bool resizeInjected = false;
    bool nativeRevealInjected = false;
    bool observedRunningAfterResizeDrift = false;
    std::uint32_t tickCount = 0;
    std::uint32_t resizeInjectedAtTick = 0;
    std::size_t terminalCalls = 0;
    std::optional<duct::app::StartupTransactionState> terminalState;
    std::optional<std::pair<std::uint32_t, std::uint32_t>> finalFramebufferExtent;
    std::vector<std::pair<std::uint32_t, std::uint32_t>> acquiredExtents;
};

struct StartupHandoffScenario final {
    bool injectNativeRevealBeforeFirstPresentedFrame = false;
    bool injectRevealExtentDrift = false;
    std::uint32_t driftWidth = 384;
    std::uint32_t driftHeight = 240;
};

class RecordingStartupObserver final : public duct::app::IStartupProgressObserver {
  public:
    explicit RecordingStartupObserver(StartupHandoffObservation& observation)
        : observation_(observation) {}

    auto OnStartupProgress(const duct::app::StartupProgressSnapshot&)
        -> duct::Result<void> override {
        return duct::Result<void>::Ok();
    }

    auto OnStartupTerminal(const duct::app::StartupCompletionReport& report)
        -> duct::Result<void> override {
        ++observation_.terminalCalls;
        observation_.terminalState = report.finalProgress.transactionState;
        return duct::Result<void>::Ok();
    }

  private:
    StartupHandoffObservation& observation_;
};

class StartupHandoffRenderPath final : public duct::app::IRenderPath {
  public:
    StartupHandoffRenderPath(StartupHandoffObservation& observation,
                             StartupHandoffScenario scenario)
        : observation_(observation), scenario_(scenario) {}

    [[nodiscard]] auto Name() const noexcept -> std::string_view override {
        return "StartupHandoffRenderPath";
    }

    auto Tick(duct::app::EngineContext& context) -> duct::Result<void> override {
        if (context.window == nullptr) {
            return duct::Result<void>::Err(
                duct::ErrorCode::NotInitialized,
                "Startup handoff GPU test requires the Application-owned window",
                duct::ErrorSubsystem::Application);
        }

        ++observation_.tickCount;
        auto visible = context.window->IsVisible();
        if (visible.IsErr()) {
            return duct::Result<void>::Err(std::move(visible).TakeError());
        }
        if (!observation_.firstTickVisible.has_value()) {
            observation_.firstTickVisible = visible.Unwrap();
        }

        if (scenario_.injectNativeRevealBeforeFirstPresentedFrame &&
            !observation_.nativeRevealInjected) {
            if (visible.Unwrap()) {
                return duct::Result<void>::Err(
                    duct::ErrorCode::InvalidState,
                    "Startup handoff native-reveal injection requires a deferred first tick",
                    duct::ErrorSubsystem::Application);
            }
            auto nativeHandle = context.window->GetNativeHandle();
            if (nativeHandle.IsErr()) {
                return duct::Result<void>::Err(std::move(nativeHandle).TakeError());
            }
            auto* nativeWindow = static_cast<SDL_Window*>(nativeHandle.Unwrap());
            if (nativeWindow == nullptr || !SDL_ShowWindow(nativeWindow)) {
                return duct::Result<void>::Err(
                    duct::ErrorCode::PlatformFailure,
                    std::string("Startup handoff native-reveal injection failed: ") +
                        SDL_GetError(),
                    duct::ErrorSubsystem::Platform);
            }
            observation_.nativeRevealInjected = true;
        }

        if (scenario_.injectRevealExtentDrift && visible.Unwrap() && !observation_.resizeInjected) {
            auto placement = context.window->GetPlacement();
            if (placement.IsErr()) {
                return duct::Result<void>::Err(std::move(placement).TakeError());
            }
            auto resizedPlacement = placement.Unwrap();
            resizedPlacement.width = scenario_.driftWidth;
            resizedPlacement.height = scenario_.driftHeight;
            resizedPlacement.maximized = false;
            auto resized = context.window->SetPlacement(resizedPlacement);
            if (resized.IsErr()) {
                return duct::PropagateError(std::move(resized).TakeError(),
                                            "Startup handoff extent-drift injection failed");
            }
            observation_.resizeInjected = true;
            observation_.resizeInjectedAtTick = observation_.tickCount;
        } else if (observation_.resizeInjected &&
                   observation_.tickCount > observation_.resizeInjectedAtTick &&
                   !observation_.terminalState.has_value()) {
            observation_.observedRunningAfterResizeDrift = true;
        }

        if (observation_.terminalState == duct::app::StartupTransactionState::Ready &&
            !observation_.quitRequested) {
            if (context.applicationControl == nullptr) {
                return duct::Result<void>::Err(
                    duct::ErrorCode::NotInitialized,
                    "Startup handoff GPU test requires Application control after Ready",
                    duct::ErrorSubsystem::Application);
            }
            observation_.visibleWhenQuitRequested = visible.Unwrap();
            auto framebuffer = context.window->GetFramebufferSize();
            if (framebuffer.IsErr()) {
                return duct::Result<void>::Err(std::move(framebuffer).TakeError());
            }
            observation_.finalFramebufferExtent = framebuffer.Unwrap();
            observation_.quitRequested = true;
            context.applicationControl->RequestQuit();
        }

        if (observation_.tickCount > 240U) {
            return duct::Result<void>::Err(
                duct::ErrorCode::InvalidState,
                "Startup handoff GPU test did not reach Ready within 240 rendered frames",
                duct::ErrorSubsystem::Application);
        }
        return duct::Result<void>::Ok();
    }

    auto BuildFrameGraph(duct::app::RenderPathFrameContext& context)
        -> duct::Result<void> override {
        const auto* primary =
            context.FindAcquiredPresentationTarget(context.engine.primaryPresentationTarget);
        if (primary == nullptr) {
            return duct::Result<void>::Err(duct::ErrorCode::InvalidState,
                                           "Startup handoff requires an acquired primary target",
                                           duct::ErrorSubsystem::Application);
        }
        observation_.acquiredExtents.emplace_back(primary->info.width, primary->info.height);
        return BuildPresentationClearGraph(context);
    }

    void OnFramebufferResized(duct::app::EngineContext&, std::uint32_t, std::uint32_t) override {}
    void Shutdown(duct::app::RenderPathShutdownContext) override {}

  private:
    StartupHandoffObservation& observation_;
    StartupHandoffScenario scenario_;
};

[[nodiscard]] auto CreateRenderPathFactory(StartupHandoffObservation& observation,
                                           duct::app::StartupGateSpec renderPathGate,
                                           StartupHandoffScenario scenario)
    -> duct::app::RenderPathFactory {
    return [&observation, renderPathGate = std::move(renderPathGate),
            scenario](duct::app::RenderPathCreateContext createContext)
               -> duct::Result<duct::app::RenderPathRuntimeContract> {
        if (!createContext.startupGates.has_value()) {
            return duct::Result<duct::app::RenderPathRuntimeContract>::Err(
                duct::ErrorCode::InvalidState,
                "Startup handoff GPU test requires its render-path gate writer",
                duct::ErrorSubsystem::Application);
        }
        auto begun = createContext.startupGates->BeginGate(renderPathGate.id);
        if (begun.IsErr()) {
            return duct::Result<duct::app::RenderPathRuntimeContract>::Err(
                std::move(begun).TakeError());
        }
        if (createContext.engine.window == nullptr || createContext.engine.rhiDevice == nullptr) {
            return duct::Result<duct::app::RenderPathRuntimeContract>::Err(
                duct::ErrorCode::NotInitialized,
                "Startup handoff GPU test requires Application Window and RHI device",
                duct::ErrorSubsystem::Application);
        }
        auto nativeHandle = createContext.engine.window->GetNativeHandle();
        if (nativeHandle.IsErr()) {
            return duct::Result<duct::app::RenderPathRuntimeContract>::Err(
                std::move(nativeHandle).TakeError());
        }
        auto* sdlWindow = static_cast<SDL_Window*>(nativeHandle.Unwrap());
        if (sdlWindow == nullptr) {
            return duct::Result<duct::app::RenderPathRuntimeContract>::Err(
                duct::ErrorCode::InvalidData, "Startup handoff GPU test received a null SDL window",
                duct::ErrorSubsystem::Application);
        }
        auto visible = createContext.engine.window->IsVisible();
        if (visible.IsErr()) {
            return duct::Result<duct::app::RenderPathRuntimeContract>::Err(
                std::move(visible).TakeError());
        }

        observation.factoryCalled = true;
        observation.actualBackend = createContext.engine.rhiDevice->GetBackend();
        observation.validationDiagnostics =
            createContext.engine.rhiDevice->GetValidationDiagnostics();
        observation.sdlWindowDeclaresVulkan =
            (SDL_GetWindowFlags(sdlWindow) & SDL_WINDOW_VULKAN) != 0;
        observation.initialWindowVisible = visible.Unwrap();
        auto runtime = duct::app::RenderPathRuntimeContract::CreateLabOrTest(
            std::make_unique<StartupHandoffRenderPath>(observation, scenario));
        if (runtime.IsErr()) {
            return runtime;
        }
        auto completed = createContext.startupGates->CompleteGate();
        if (completed.IsErr()) {
            return duct::Result<duct::app::RenderPathRuntimeContract>::Err(
                std::move(completed).TakeError());
        }
        return runtime;
    };
}

[[nodiscard]] auto WriteBackendConfig(duct::tests::TempDir& tempDir, std::string_view backend)
    -> duct::Result<std::filesystem::path> {
    const std::filesystem::path configPath = tempDir.Subpath("engine.toml");
    std::ofstream output(configPath, std::ios::binary | std::ios::trunc);
    if (!output.is_open()) {
        return duct::Result<std::filesystem::path>::Err(
            duct::ErrorCode::PermissionDenied, "Failed to create startup handoff engine config",
            duct::ErrorSubsystem::Application);
    }
    output << "[window]\n"
              "title = \"Application Startup Handoff GPU Test\"\n"
              "width = 1280\n"
              "height = 720\n"
              "resizable = true\n"
              "high_dpi = true\n\n"
              "[rendering]\n"
              "backend = \""
           << backend
           << "\"\n"
              "validation = \"required\"\n"
              "vsync = \"off\"\n"
              "mode = \"scene\"\n";
    output.close();
    if (!output) {
        return duct::Result<std::filesystem::path>::Err(
            duct::ErrorCode::DiskFull, "Failed to write startup handoff engine config",
            duct::ErrorSubsystem::Application);
    }
    return duct::Result<std::filesystem::path>::Ok(configPath);
}

struct StartupHandoffFixture final {
    duct::tests::TempDir tempDir;
    duct::app::Application application;
    std::shared_ptr<duct::app::StartupTransaction> transaction;
};

[[nodiscard]] auto CreateStartupHandoffFixture(std::string_view backend,
                                               StartupHandoffObservation& observation,
                                               StartupHandoffScenario scenario)
    -> duct::Result<StartupHandoffFixture> {
    auto tempDirResult = duct::tests::TempDir::Create("application_startup_handoff_gpu");
    if (tempDirResult.IsErr()) {
        return duct::Result<StartupHandoffFixture>::Err(std::move(tempDirResult).TakeError());
    }
    auto tempDir = std::move(tempDirResult).Unwrap();
    auto configPathResult = WriteBackendConfig(tempDir, backend);
    if (configPathResult.IsErr()) {
        return duct::Result<StartupHandoffFixture>::Err(std::move(configPathResult).TakeError());
    }
    const std::filesystem::path configPath = std::move(configPathResult).Unwrap();
    const std::filesystem::path contentRoot = tempDir.Subpath("Content");
    std::error_code directoryError;
    std::filesystem::create_directories(contentRoot, directoryError);
    if (directoryError) {
        return duct::Result<StartupHandoffFixture>::Err(
            duct::ErrorCode::PermissionDenied,
            "Failed to create startup handoff project content directory",
            duct::ErrorSubsystem::Application);
    }

    const std::filesystem::path manifestPath = tempDir.Subpath("StartupHandoff.ductproj");
    const duct::core::ProjectId projectId = duct::core::GenerateProjectIdV4();
    const duct::config::Project project{
        .id = projectId,
        .name = "ApplicationStartupHandoffGpu",
        .projectPath = manifestPath,
        .projectRoot = tempDir.Path(),
        .contentRoot = contentRoot,
        .defaultScene = "Scenes/start.ductscene",
        .engineConfigPath = configPath,
    };
    auto saved = duct::config::WriteProjectManifestAtomic(project, manifestPath);
    if (saved.IsErr()) {
        return duct::Result<StartupHandoffFixture>::Err(std::move(saved).TakeError());
    }

    const duct::app::StartupGateSpec renderPathGate{
        .id = duct::app::StartupGateId::Parse("test.create_handoff_render_path").Unwrap(),
    };
    std::vector<duct::app::StartupGateSpec> plan;
    const auto applicationGates = duct::app::CreateStartupGates();
    plan.insert(plan.end(), applicationGates.begin(), applicationGates.end());
    plan.push_back(renderPathGate);
    plan.push_back(duct::app::StartupHandoffGate());
    auto transactionResult = duct::app::StartupTransaction::Create(
        std::move(plan), std::make_shared<RecordingStartupObserver>(observation));
    if (transactionResult.IsErr()) {
        return duct::Result<StartupHandoffFixture>::Err(std::move(transactionResult).TakeError());
    }
    auto transaction = std::move(transactionResult).Unwrap();

    const std::array renderPathSegment{renderPathGate};
    duct::app::ApplicationDesc desc;
    desc.projectPath = manifestPath;
    desc.expectedProjectId = projectId;
    desc.renderPathFactory = CreateRenderPathFactory(observation, renderPathGate, scenario);
    desc.initialFramePolicy =
        duct::app::ApplicationInitialFramePolicy::ShowAfterFirstPresentedFrame;
#if defined(_WIN32)
    desc.windowChromeMode = duct::platform::WindowChromeMode::CustomEditorChrome;
#endif
    desc.startupTransaction = transaction;
    desc.startupRenderPathGates = renderPathSegment;
    return duct::app::Application::Create(desc).Map([&](auto application) {
        return StartupHandoffFixture{
            .tempDir = std::move(tempDir),
            .application = std::move(application),
            .transaction = std::move(transaction),
        };
    });
}

void VerifyStartupHandoff(std::string_view backend, duct::rhi::Backend expectedBackend,
                          bool expectsVulkanWindow, StartupHandoffScenario scenario = {}) {
    StartupHandoffObservation observation;
    duct::tests::rendering::RequiredValidationDiagnosticsGuard validationDiagnostics;
    auto fixtureResult = CreateStartupHandoffFixture(backend, observation, scenario);
    ASSERT_TRUE(fixtureResult.IsOk()) << fixtureResult.GetError().Message();
    auto fixture = std::move(fixtureResult).Unwrap();

    auto run = fixture.application.Run();

    ASSERT_TRUE(run.IsOk()) << run.GetError().Message();
    EXPECT_TRUE(observation.factoryCalled);
    EXPECT_EQ(observation.actualBackend, expectedBackend);
    EXPECT_EQ(observation.sdlWindowDeclaresVulkan, expectsVulkanWindow);
    EXPECT_FALSE(observation.initialWindowVisible);
    ASSERT_TRUE(observation.firstTickVisible.has_value());
    EXPECT_FALSE(*observation.firstTickVisible);
    EXPECT_TRUE(observation.quitRequested);
    EXPECT_TRUE(observation.visibleWhenQuitRequested);
    EXPECT_GE(observation.tickCount, 3U);
    EXPECT_EQ(observation.terminalCalls, 1U);
    ASSERT_TRUE(observation.terminalState.has_value());
    EXPECT_EQ(*observation.terminalState, duct::app::StartupTransactionState::Ready);
    EXPECT_EQ(fixture.transaction->State(), duct::app::StartupTransactionState::Ready);
    validationDiagnostics.Arm(observation.validationDiagnostics, expectedBackend);

    if (scenario.injectNativeRevealBeforeFirstPresentedFrame) {
        EXPECT_TRUE(observation.nativeRevealInjected);
    }

    if (scenario.injectRevealExtentDrift) {
        EXPECT_TRUE(observation.resizeInjected);
        EXPECT_TRUE(observation.observedRunningAfterResizeDrift);
        EXPECT_GE(observation.tickCount, 4U);
        ASSERT_TRUE(observation.finalFramebufferExtent.has_value());
        EXPECT_EQ(observation.finalFramebufferExtent->first, scenario.driftWidth);
        EXPECT_EQ(observation.finalFramebufferExtent->second, scenario.driftHeight);
        const auto acquiredResizedExtent =
            std::find(observation.acquiredExtents.begin(), observation.acquiredExtents.end(),
                      std::pair{scenario.driftWidth, scenario.driftHeight});
        EXPECT_NE(acquiredResizedExtent, observation.acquiredExtents.end());
    }
}

struct LoopObservation {
    std::uint32_t floatingPresentsWhilePrimaryMinimized = 0;
    std::uint32_t inactiveFrames = 0;
    std::uint32_t shutdownCalls = 0;
    std::chrono::steady_clock::duration inactiveDuration{};
};

class WindowLoopRenderPath final : public duct::app::IRenderPath,
                                   public duct::app::ISupplementalPresentationPath {
  public:
    WindowLoopRenderPath(LoopObservation& observation, duct::platform::Window window,
                         duct::rhi::PresentationTargetHandle target)
        : observation_(observation), window_(std::move(window)), target_(target) {}

    auto Name() const noexcept -> std::string_view override { return "WindowLoopRenderPath"; }

    auto Tick(duct::app::EngineContext& engine) -> duct::Result<void> override {
        if (++ticks_ > 480) {
            return duct::Result<void>::Err(duct::ErrorCode::InvalidState,
                                           "Application loop did not finish its minimize sequence",
                                           duct::ErrorSubsystem::Application);
        }
        if (ticks_ == 2) {
            DUCT_TRY(engine.window->Minimize());
        }
        if (observation_.floatingPresentsWhilePrimaryMinimized >= 8 && !floatingMinimized_) {
            DUCT_TRY(window_.Minimize());
            floatingMinimized_ = true;
        }
        if (observation_.inactiveFrames >= 32) {
            observation_.inactiveDuration = std::chrono::steady_clock::now() - inactiveStart_;
            engine.applicationControl->RequestQuit();
        }
        return duct::Result<void>::Ok();
    }

    auto BuildFrameGraph(duct::app::RenderPathFrameContext& context)
        -> duct::Result<void> override {
        return BuildPresentationClearGraph(context);
    }
    void OnFramebufferResized(duct::app::EngineContext&, std::uint32_t width,
                              std::uint32_t height) override {
        EXPECT_GT(width, 0U);
        EXPECT_GT(height, 0U);
    }

    auto OwnsSupplementalWindow(duct::platform::WindowId id) const noexcept -> bool override {
        return window_.Id() == id;
    }
    auto CollectPresentationTargets(duct::app::EngineContext& engine)
        -> duct::Result<std::vector<duct::rhi::PresentationTargetHandle>> override {
        DUCT_TRY_ASSIGN(auto extent, window_.GetFramebufferSize());
        DUCT_TRY_ASSIGN(auto minimized, window_.IsMinimized());
        DUCT_TRY(engine.rhiDevice->NotifyPresentationTargetExtentChanged(
            target_, minimized ? 0 : extent.first, minimized ? 0 : extent.second));
        return duct::Result<std::vector<duct::rhi::PresentationTargetHandle>>::Ok({target_});
    }
    auto OnSupplementalFrameOutcome(duct::app::EngineContext& engine,
                                    const duct::app::SupplementalFrameOutcome& outcome)
        -> duct::Result<void> override {
        DUCT_TRY_ASSIGN(auto primaryMinimized, engine.window->IsMinimized());
        if (const auto* submitted = std::get_if<duct::app::SupplementalFrameSubmitted>(&outcome)) {
            for (const auto& result : submitted->outcomes) {
                if (primaryMinimized &&
                    std::holds_alternative<duct::rhi::PresentedTarget>(result)) {
                    ++observation_.floatingPresentsWhilePrimaryMinimized;
                }
            }
        } else if (primaryMinimized && floatingMinimized_) {
            if (observation_.inactiveFrames++ == 0) {
                inactiveStart_ = std::chrono::steady_clock::now();
            }
        }
        return duct::Result<void>::Ok();
    }
    auto ServiceSupplementalRetirements(duct::app::EngineContext&) -> duct::Result<void> override {
        return duct::Result<void>::Ok();
    }
    void Shutdown(duct::app::RenderPathShutdownContext context) override {
        ++observation_.shutdownCalls;
        auto released = context.engine.rhiDevice->ReleasePresentationTarget(target_);
        EXPECT_TRUE(released.IsOk()) << released.GetError().Message();
        auto drained = context.engine.rhiDevice->ServicePresentationRetirements(
            duct::rhi::PresentationRetirementServiceMode::AllowPresentQueueDrain);
        EXPECT_TRUE(drained.IsOk()) << drained.GetError().Message();
    }

  private:
    LoopObservation& observation_;
    duct::platform::Window window_;
    duct::rhi::PresentationTargetHandle target_;
    std::uint32_t ticks_ = 0;
    bool floatingMinimized_ = false;
    std::chrono::steady_clock::time_point inactiveStart_{};
};

void VerifyMinimizedApplicationLoop(std::string_view backend, duct::rhi::Backend expectedBackend) {
    auto temporary = duct::tests::TempDir::Create("application_minimized_loop");
    ASSERT_TRUE(temporary.IsOk());
    auto tempDir = std::move(temporary).Unwrap();
    auto written = WriteBackendConfig(tempDir, backend);
    ASSERT_TRUE(written.IsOk());
    auto encoded = duct::io::PathToUtf8(written.Unwrap());
    ASSERT_TRUE(encoded.IsOk());
    const auto config = std::move(encoded).Unwrap();
    LoopObservation observation;
    duct::tests::rendering::RequiredValidationDiagnosticsGuard diagnostics;
    {
        duct::app::ApplicationDesc desc;
        desc.configPath = config.c_str();
        desc.renderPathFactory = [&](duct::app::RenderPathCreateContext create)
            -> duct::Result<duct::app::RenderPathRuntimeContract> {
            auto& engine = create.engine;
            diagnostics.Arm(*engine.rhiDevice, expectedBackend);
            DUCT_TRY_ASSIGN(
                auto floating,
                engine.platform->CreateWindow(
                    {.title = "Application loop floating target",
                     .width = 160,
                     .height = 120,
                     .surfaceIntent = expectedBackend == duct::rhi::Backend::D3D12
                                          ? duct::platform::WindowSurfaceIntent::NativeHandleOnly
                                          : duct::platform::WindowSurfaceIntent::VulkanSurface}));
            DUCT_TRY_ASSIGN(auto target, engine.rhiDevice->CreatePresentationTarget(floating, {}));
            return duct::app::RenderPathRuntimeContract::CreateLabOrTest(
                std::make_unique<WindowLoopRenderPath>(observation, std::move(floating), target));
        };
        auto created = duct::app::Application::Create(desc);
        ASSERT_TRUE(created.IsOk()) << created.GetError().Message();
        auto application = std::move(created).Unwrap();
        auto run = application.Run();
        EXPECT_TRUE(run.IsOk()) << run.GetError().Message();
    }
    EXPECT_GE(observation.floatingPresentsWhilePrimaryMinimized, 8U);
    EXPECT_GE(observation.inactiveFrames, 32U);
    EXPECT_EQ(observation.shutdownCalls, 1U);
    // Integration evidence only: OS events may wake a wait early. The generous lower bound
    // detects a busy loop on this run without asserting a precise 16 ms scheduling cadence.
    EXPECT_GE(observation.inactiveDuration, std::chrono::milliseconds(100));
}

TEST(ApplicationLoopGpu, VulkanKeepsFloatingTargetLiveThenWaitsWhenBothAreMinimized) {
    VerifyMinimizedApplicationLoop("vulkan", duct::rhi::Backend::Vulkan);
}
#if defined(DUCT_TEST_APPLICATION_D3D12_PRESENT_READY)
TEST(ApplicationLoopGpu, D3D12KeepsFloatingTargetLiveThenWaitsWhenBothAreMinimized) {
    VerifyMinimizedApplicationLoop("d3d12", duct::rhi::Backend::D3D12);
}
#endif

TEST(ApplicationStartupHandoffGpu, VulkanReachesReadyOnlyAfterVisiblePresent) {
    VerifyStartupHandoff("vulkan", duct::rhi::Backend::Vulkan, true);
}

TEST(ApplicationStartupHandoffGpu, VulkanHandlesNativeRevealBeforeFirstPresentedFrame) {
    VerifyStartupHandoff(
        "vulkan", duct::rhi::Backend::Vulkan, true,
        StartupHandoffScenario{.injectNativeRevealBeforeFirstPresentedFrame = true});
}

TEST(ApplicationStartupHandoffGpu, VulkanWaitsForRecreatedExtentAfterRevealDrift) {
    VerifyStartupHandoff("vulkan", duct::rhi::Backend::Vulkan, true,
                         StartupHandoffScenario{.injectRevealExtentDrift = true});
}

#if defined(DUCT_TEST_APPLICATION_D3D12_PRESENT_READY)
TEST(ApplicationStartupHandoffGpu, D3D12ReachesReadyOnlyAfterVisiblePresent) {
    VerifyStartupHandoff("d3d12", duct::rhi::Backend::D3D12, false);
}

TEST(ApplicationStartupHandoffGpu, D3D12HandlesNativeRevealBeforeFirstPresentedFrame) {
    VerifyStartupHandoff(
        "d3d12", duct::rhi::Backend::D3D12, false,
        StartupHandoffScenario{.injectNativeRevealBeforeFirstPresentedFrame = true});
}

TEST(ApplicationStartupHandoffGpu, D3D12WaitsForRecreatedExtentAfterRevealDrift) {
    VerifyStartupHandoff("d3d12", duct::rhi::Backend::D3D12, false,
                         StartupHandoffScenario{.injectRevealExtentDrift = true});
}
#endif

} // namespace
