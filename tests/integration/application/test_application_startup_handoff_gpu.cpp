#include "engine/application/application.h"
#include "engine/application/engine_context.h"
#include "engine/application/render_path.h"
#include "engine/application/render_path_runtime_contract.h"
#include "engine/application/startup_gates.h"
#include "engine/application/startup_transaction.h"
#include "engine/core/config/project_config.h"
#include "engine/core/identity/project_id.h"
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

struct StartupHandoffObservation final {
    bool factoryCalled = false;
    duct::rhi::Backend actualBackend = duct::rhi::Backend::Vulkan;
    duct::rhi::RhiValidationDiagnosticsHandle validationDiagnostics;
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
        if (!context.renderFrameResource.has_value()) {
            return duct::Result<void>::Err(
                duct::ErrorCode::InvalidData,
                "Startup handoff GPU test requires a render frame resource context",
                duct::ErrorSubsystem::Rendering);
        }
        const auto* primaryTarget =
            context.FindAcquiredPresentationTarget(context.engine.primaryPresentationTarget);
        if (primaryTarget == nullptr) {
            return duct::Result<void>::Err(
                duct::ErrorCode::InvalidState,
                "Startup handoff GPU test requires the acquired primary presentation target",
                duct::ErrorSubsystem::Rendering);
        }

        auto& builder = context.frameGraph.GetBuilder();
        const duct::rhi::FrameResourceContext frameResource{
            .frameSlot = context.renderFrameResource->frameSlot,
            .framesInFlight = context.renderFrameResource->framesInFlight,
            .frameSerial = context.renderFrameResource->frameSerial,
        };
        auto imported =
            builder.ImportPresentationTarget("startup_handoff_gpu.primary", primaryTarget->target,
                                             primaryTarget->info, frameResource);
        if (imported.IsErr()) {
            return duct::Result<void>::Err(std::move(imported).TakeError());
        }
        const auto backbuffer = imported.Unwrap();
        const auto acquiredInfo = primaryTarget->info;
        observation_.acquiredExtents.emplace_back(acquiredInfo.width, acquiredInfo.height);
        auto pass = builder.BeginPass(
            "startup_handoff_gpu.clear", duct::frame_graph::PassType::Graphics,
            [backbuffer,
             acquiredInfo](duct::frame_graph::ExecuteContext& execute) -> duct::Result<void> {
                auto target = execute.ResolvePresentationTarget(
                    backbuffer, duct::frame_graph::FrameAccessIntent::Write);
                if (target.IsErr()) {
                    return duct::PropagateError(std::move(target).TakeError(),
                                                "Startup handoff target resolve failed");
                }

                duct::rhi::RenderingInfo renderingInfo;
                renderingInfo.colorAttachment.target.kind =
                    duct::rhi::RenderingAttachmentTargetKind::PresentationTarget;
                renderingInfo.colorAttachment.target.presentationTarget = target.Unwrap();
                renderingInfo.colorAttachment.format = acquiredInfo.colorFormat;
                renderingInfo.colorAttachment.clearColor =
                    duct::rhi::ClearColor{0.12F, 0.18F, 0.25F, 1.0F};
                renderingInfo.colorAttachment.loadOp = duct::rhi::LoadOp::Clear;
                renderingInfo.colorAttachment.storeOp = duct::rhi::StoreOp::Store;
                renderingInfo.colorAttachment.finalState = duct::rhi::ResourceState::Present;
                renderingInfo.renderWidth = acquiredInfo.width;
                renderingInfo.renderHeight = acquiredInfo.height;
                renderingInfo.transitionPolicy = duct::rhi::RenderingTransitionPolicy::External;

                auto begun = execute.commandList.BeginRendering(renderingInfo);
                if (begun.IsErr()) {
                    return duct::PropagateError(std::move(begun).TakeError(),
                                                "Startup handoff begin rendering failed");
                }
                auto ended = execute.commandList.EndRendering();
                if (ended.IsErr()) {
                    return duct::PropagateError(std::move(ended).TakeError(),
                                                "Startup handoff end rendering failed");
                }
                return duct::Result<void>::Ok();
            });
        if (pass.IsErr()) {
            return pass;
        }
        return builder.SetColorAttachment(backbuffer, duct::rhi::LoadOp::Clear,
                                          duct::rhi::StoreOp::Store);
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
    auto saved = duct::config::SaveProjectManifest(project, manifestPath);
    if (saved.IsErr()) {
        return duct::Result<StartupHandoffFixture>::Err(std::move(saved).TakeError());
    }

    const duct::app::StartupGateSpec renderPathGate{
        .id = duct::app::StartupGateId::Parse("test.create_handoff_render_path").Unwrap(),
    };
    std::vector<duct::app::StartupGateSpec> plan;
    const auto applicationGates = duct::app::ApplicationCreateStartupGates();
    plan.insert(plan.end(), applicationGates.begin(), applicationGates.end());
    plan.push_back(renderPathGate);
    plan.push_back(duct::app::ApplicationStartupHandoffGate());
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
    auto applicationResult = duct::app::Application::Create(desc);
    if (applicationResult.IsErr()) {
        return duct::Result<StartupHandoffFixture>::Err(std::move(applicationResult).TakeError());
    }
    return duct::Result<StartupHandoffFixture>::Ok(StartupHandoffFixture{
        .tempDir = std::move(tempDir),
        .application = std::move(applicationResult).Unwrap(),
        .transaction = std::move(transaction),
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
