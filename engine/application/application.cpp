#include "application.h"
#include "app_scene_render_path_adapter.h"
#include "create_render_path.h"
#include "engine/application/internal/application_internal.h"
#include "engine/application/rendering_backend_selection.h"
#include "engine_resources.h"
#include "game_loop.h"

#include "engine/core/config/engine_config.h"
#include "engine/core/config/project_config.h"
#include "engine/core/error/error_code.h"
#include "engine/core/io/path_codec.h"
#include "engine/core/io/vfs.h"
#include "engine/core/log/log.h"
#include "engine/core/profiler/profiler.h"
#include "engine/jobs/job_system.h"
#include "engine/platform/event.h"
#include "engine/platform/input.h"
#include "engine/platform/platform.h"
#include "engine/platform/timer.h"
#include "engine/platform/window.h"
#include "engine/rendering/gpu_runtime/gpu_runtime.h"
#include "engine/rendering/rhi/rhi_device.h"
#include "engine/rendering/scene_renderer/builtin_assets.h"
#include "engine/resource/resource_registry.h"
#include "engine/resource/resource_traits.h"
#include "engine/resource/resource_types/environment_resource.h"
#include "engine/resource/resource_types/material_resource.h"
#include "engine/resource/resource_types/mesh_resource.h"
#include "engine/resource/resource_types/texture_resource.h"
#include "engine/scene/scene_world.h"
#include "engine/scene/systems/compute_world_transforms.h"

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>

#ifndef DUCT_SHADER_DIR
#define DUCT_SHADER_DIR "shaders"
#endif

namespace duct::app {

static constexpr log::Category kLogCategory{"Application"};

Application::Impl::Impl(config::EngineConfig config, platform::Platform platform,
                        platform::Window window, std::optional<config::Project> project,
                        std::unique_ptr<rhi::RHIDevice> rhiDevice,
                        std::unique_ptr<ApplicationRuntimeState> runtimeState,
                        std::optional<RenderPathRuntimeContract> renderPathRuntime)
    : config_(std::move(config)), project_(std::move(project)), platform_(std::move(platform)),
      window_(std::move(window)), rhiDevice_(std::move(rhiDevice)),
      runtimeState_(std::move(runtimeState)), renderPathRuntime_(std::move(renderPathRuntime)) {}

auto Application::Impl::BuildEngineContext() -> EngineContext {
    return EngineContext{
        .applicationControl = this,
        .window = &window_,
        .input = &input_,
        .rhiDevice = rhiDevice_.get(),
        .vfs = &runtimeState_->vfs,
        .assetRegistry = &runtimeState_->assetRegistry,
        .resourceRegistry = runtimeState_->resourceRegistry.get(),
        .project = project_ ? &*project_ : nullptr,
        .world = &runtimeState_->world,
        .sceneWorld = runtimeState_->sceneWorld.get(),
        .computeWorldTransforms = runtimeState_->computeWorldTransforms.get(),
        .cameraSystem = runtimeState_->cameraSystem.get(),
        .gpuRuntime = runtimeState_->gpuRuntime.get(),
        .jobSystem = &runtimeState_->jobSystem,
    };
}

void Application::Impl::RequestQuit() {
    shouldQuit_ = true;
}

namespace {

[[nodiscard]] auto ToPlatformVsync(std::string_view value) -> platform::VsyncMode {
    if (value == "off")
        return platform::VsyncMode::Off;
    if (value == "on")
        return platform::VsyncMode::On;
    if (value == "adaptive")
        return platform::VsyncMode::Adaptive;
    return platform::VsyncMode::Mailbox;
}

[[nodiscard]] auto ToRhiPresentMode(std::string_view value) -> rhi::PresentMode {
    if (value == "off")
        return rhi::PresentMode::Immediate;
    if (value == "on")
        return rhi::PresentMode::Fifo;
    return rhi::PresentMode::Mailbox;
}

} // namespace

auto MountEngineResourcesAndRegisterBuiltinAssets(resource::AssetRegistry& assetRegistry,
                                                  io::VFS& vfs,
                                                  const std::filesystem::path& engineResourceRoot)
    -> Result<void> {
    io::MountDesc mountDesc;
    mountDesc.virtualRoot = "/engine";
    mountDesc.physicalRoot = engineResourceRoot;
    mountDesc.priority = 200;
    auto mountResult = vfs.Mount(mountDesc);
    if (mountResult.IsErr()) {
        return duct::PropagateError(std::move(mountResult).TakeError(),
                                    "Failed to mount engine resource root");
    }

    auto registerBrdfResult = assetRegistry.RegisterAsset(
        scene_renderer::kBrdfLutAssetId, scene_renderer::kBrdfLutVfsPath,
        resource::ResourceTraits<resource::TextureResource>::GetTypeHash());
    if (registerBrdfResult.IsErr()) {
        return duct::PropagateError(std::move(registerBrdfResult).TakeError(),
                                    "Failed to register BRDF LUT builtin asset");
    }

    auto registerEnvironmentResult = assetRegistry.RegisterAsset(
        scene_renderer::kDefaultEnvironmentAssetId, scene_renderer::kDefaultEnvironmentVfsPath,
        resource::ResourceTraits<resource::EnvironmentResource>::GetTypeHash());
    if (registerEnvironmentResult.IsErr()) {
        return duct::PropagateError(std::move(registerEnvironmentResult).TakeError(),
                                    "Failed to register default environment builtin asset");
    }

    auto registerPreviewMeshResult = assetRegistry.RegisterAsset(
        scene_renderer::kPreviewMeshAssetId, scene_renderer::kPreviewMeshVfsPath,
        resource::ResourceTraits<resource::MeshResource>::GetTypeHash());
    if (registerPreviewMeshResult.IsErr()) {
        return duct::PropagateError(std::move(registerPreviewMeshResult).TakeError(),
                                    "Failed to register preview mesh builtin asset");
    }

    auto registerPreviewTextureResult = assetRegistry.RegisterAsset(
        scene_renderer::kPreviewTextureAssetId, scene_renderer::kPreviewTextureVfsPath,
        resource::ResourceTraits<resource::TextureResource>::GetTypeHash());
    if (registerPreviewTextureResult.IsErr()) {
        return duct::PropagateError(std::move(registerPreviewTextureResult).TakeError(),
                                    "Failed to register preview texture builtin asset");
    }

    auto registerPreviewMaterialResult = assetRegistry.RegisterAsset(
        scene_renderer::kPreviewMaterialAssetId, scene_renderer::kPreviewMaterialVfsPath,
        resource::ResourceTraits<resource::MaterialResource>::GetTypeHash());
    if (registerPreviewMaterialResult.IsErr()) {
        return duct::PropagateError(std::move(registerPreviewMaterialResult).TakeError(),
                                    "Failed to register preview material builtin asset");
    }

    return Result<void>::Ok();
}

[[nodiscard]] auto ResolvePathAgainstConfig(const std::filesystem::path& configPath,
                                            std::filesystem::path path)
    -> Result<std::filesystem::path> {
    if (path.is_absolute()) {
        return Result<std::filesystem::path>::Ok(std::move(path));
    }
    if (!configPath.empty()) {
        std::error_code ec;
        const auto configAbsolute = std::filesystem::absolute(configPath, ec);
        if (ec) {
            return Result<std::filesystem::path>::Err(
                ErrorCode::InvalidPath, "Failed to resolve engine config path: " + ec.message(),
                duct::ErrorSubsystem::Application);
        }
        return Result<std::filesystem::path>::Ok(configAbsolute.parent_path() / path);
    }
    return Result<std::filesystem::path>::Ok(std::move(path));
}

[[nodiscard]] auto ValidateEngineResourceRoot(std::filesystem::path path)
    -> Result<std::filesystem::path> {
    std::error_code ec;
    auto canonical = std::filesystem::weakly_canonical(path, ec);
    if (ec) {
        return Result<std::filesystem::path>::Err(ErrorCode::InvalidPath,
                                                  "Failed to resolve engine resource root '" +
                                                      path.string() + "': " + ec.message(),
                                                  duct::ErrorSubsystem::Application);
    }

    auto status = std::filesystem::status(canonical, ec);
    if (ec) {
        return Result<std::filesystem::path>::Err(ErrorCode::InvalidPath,
                                                  "Failed to query engine resource root '" +
                                                      canonical.string() + "': " + ec.message(),
                                                  duct::ErrorSubsystem::Application);
    }
    if (!std::filesystem::is_directory(status)) {
        return Result<std::filesystem::path>::Err(ErrorCode::InvalidPath,
                                                  "Engine resource root is not a directory: " +
                                                      canonical.string(),
                                                  duct::ErrorSubsystem::Application);
    }
    return Result<std::filesystem::path>::Ok(std::move(canonical));
}

auto ResolveEngineResourceRoot(const ApplicationDesc& desc, const config::EngineConfig& config,
                               const std::filesystem::path& configPath)
    -> Result<std::filesystem::path> {
    if (desc.engineResourceRoot.has_value() && desc.engineResourceRoot->empty()) {
        return Result<std::filesystem::path>::Err(ErrorCode::InvalidPath,
                                                  "ApplicationDesc::engineResourceRoot is empty",
                                                  duct::ErrorSubsystem::Application);
    }
    if (desc.engineResourceRoot.has_value()) {
        return ValidateEngineResourceRoot(*desc.engineResourceRoot);
    }

    if (config.resources.engineResourceDir.empty()) {
        return Result<std::filesystem::path>::Err(
            ErrorCode::InvalidPath,
            "Engine resource root is not configured. Set [resources] engine_resource_dir in "
            "engine.toml or ApplicationDesc::engineResourceRoot.",
            duct::ErrorSubsystem::Application);
    }

    auto configuredRoot = io::PathFromUtf8(config.resources.engineResourceDir);
    if (configuredRoot.IsErr()) {
        return Result<std::filesystem::path>::Err(std::move(configuredRoot).TakeError());
    }
    auto resolvedPathResult =
        ResolvePathAgainstConfig(configPath, std::move(configuredRoot).Unwrap());
    if (resolvedPathResult.IsErr()) {
        return Result<std::filesystem::path>::Err(std::move(resolvedPathResult).TakeError());
    }

    return ValidateEngineResourceRoot(std::move(resolvedPathResult).Unwrap());
}

auto BuiltInRenderPathRequiresEngineResources(std::string_view mode) -> Result<bool> {
    if (mode == "scene") {
        return Result<bool>::Ok(true);
    }
    return Result<bool>::Err(ErrorCode::InvalidData,
                             "Unknown render path mode '" + std::string(mode) +
                                 "'. Cannot determine engine resource requirement.",
                             duct::ErrorSubsystem::Application);
}

[[nodiscard]] auto ApplicationRequiresEngineResources(const ApplicationDesc& desc,
                                                      std::string_view builtinMode)
    -> Result<bool> {
    if (!desc.enableRendering) {
        return Result<bool>::Ok(false);
    }
    if (desc.renderPathFactory) {
        return Result<bool>::Ok(desc.renderPathRequiresEngineResources);
    }
    return BuiltInRenderPathRequiresEngineResources(builtinMode);
}

auto CreateRenderPath(std::string_view mode, EngineContext& context, const std::string& shaderDir)
    -> Result<RenderPathRuntimeContract> {
    if (mode == "scene") {
        auto result = AppSceneRenderPathAdapter::Create(context, shaderDir);
        if (result.IsErr()) {
            return Result<RenderPathRuntimeContract>::Err(std::move(result).TakeError());
        }
        return RenderPathRuntimeContract::CreateManagedPhysicalized(std::move(result).Unwrap());
    }
    // Unknown mode is an explicit error — no silent clear-only fallback.
    return Result<RenderPathRuntimeContract>::Err(ErrorCode::InvalidData,
                                                  "Unknown render path mode '" + std::string(mode) +
                                                      "'. Valid built-in modes: scene.",
                                                  duct::ErrorSubsystem::Application);
}

auto ResolveRenderPath(const RenderPathFactory& factory, std::string_view builtinMode,
                       EngineContext& ctx, const std::string& shaderDir)
    -> Result<RenderPathRuntimeContract> {
    if (factory) {
        return factory(ctx, shaderDir);
    }
    // No external factory: use built-in config-driven mode.
    return CreateRenderPath(builtinMode, ctx, shaderDir);
}

auto Application::Create(const ApplicationDesc& desc) -> Result<Application> {
    if (desc.expectedProjectId.has_value() && !desc.projectPath.has_value()) {
        return Result<Application>::Err(
            ErrorCode::InvalidData,
            "Application expected ProjectId requires ApplicationDesc::projectPath",
            duct::ErrorSubsystem::Application);
    }
    if (desc.expectedProjectId.has_value() && desc.expectedProjectId->IsNull()) {
        return Result<Application>::Err(ErrorCode::InvalidData,
                                        "Application expected ProjectId must not be Null",
                                        duct::ErrorSubsystem::Application);
    }

    std::optional<config::Project> project;
    std::filesystem::path configPath;
    if (desc.projectPath.has_value()) {
        auto projectResult = config::LoadProject(*desc.projectPath);
        if (projectResult.IsErr()) {
            return duct::PropagateError(std::move(projectResult).TakeError(),
                                        "Failed to load project");
        }
        project = std::move(projectResult).Unwrap();
        if (desc.expectedProjectId.has_value() && project->id != *desc.expectedProjectId) {
            std::string message = "Application project identity mismatch: expected ";
            message += core::FormatGuid(*desc.expectedProjectId);
            message += ", loaded ";
            message += core::FormatGuid(project->id);
            return Result<Application>::Err(ErrorCode::InvalidData, std::move(message),
                                            duct::ErrorSubsystem::Application);
        }
        configPath = project->engineConfigPath;
    } else {
        auto decodedConfigPath =
            io::PathFromUtf8(desc.configPath != nullptr ? desc.configPath : "");
        if (decodedConfigPath.IsErr()) {
            return Result<Application>::Err(std::move(decodedConfigPath).TakeError());
        }
        configPath = std::move(decodedConfigPath).Unwrap();
    }

    auto configPathText = io::PathToUtf8(configPath);
    if (configPathText.IsErr()) {
        return Result<Application>::Err(std::move(configPathText).TakeError());
    }
    if (project.has_value()) {
        auto projectPathText = io::PathToUtf8(project->projectPath);
        if (projectPathText.IsErr()) {
            return Result<Application>::Err(std::move(projectPathText).TakeError());
        }
        DUCT_LOG_INFO(kLogCategory, "Creating application (project: %s, config: %s)",
                      projectPathText.Unwrap().c_str(), configPathText.Unwrap().c_str());
    } else {
        DUCT_LOG_INFO(kLogCategory, "Creating application (config: %s)",
                      configPathText.Unwrap().c_str());
    }

    // 1. Load config. Missing files return defaults from LoadEngineConfig(); malformed files are
    // fatal. Project mode validates engine_config during LoadProject(), so it cannot silently
    // fall back to defaults.
    auto configResult = config::LoadEngineConfig(configPath);
    config::EngineConfig config;
    if (configResult.IsOk()) {
        config = std::move(configResult).Unwrap();
        DUCT_LOG_INFO(kLogCategory, "Config loaded from %s", configPathText.Unwrap().c_str());
    } else {
        DUCT_LOG_ERROR(kLogCategory, "Failed to load config from %s: %s",
                       configPathText.Unwrap().c_str(),
                       std::string(configResult.GetError().Message()).c_str());
        return duct::PropagateError(std::move(configResult).TakeError(),
                                    "Failed to load engine config");
    }

    auto backendSelectionResult =
        detail::ResolveRenderingBackendSelection(config.rendering.backend);
    if (backendSelectionResult.IsErr()) {
        return Result<Application>::Err(std::move(backendSelectionResult).TakeError());
    }
    const detail::RenderingBackendSelection backendSelection = backendSelectionResult.Unwrap();

    auto engineResourcesRequiredResult =
        ApplicationRequiresEngineResources(desc, config.rendering.mode);
    if (engineResourcesRequiredResult.IsErr()) {
        return Result<Application>::Err(std::move(engineResourcesRequiredResult).TakeError());
    }
    const bool engineResourcesRequired = engineResourcesRequiredResult.Unwrap();
    std::optional<std::filesystem::path> engineResourceRoot;
    if (engineResourcesRequired) {
        auto engineResourceRootResult = ResolveEngineResourceRoot(desc, config, configPath);
        if (engineResourceRootResult.IsErr()) {
            return Result<Application>::Err(std::move(engineResourceRootResult).TakeError());
        }
        engineResourceRoot = std::move(engineResourceRootResult).Unwrap();
    }

    // 2. Init profiler (no-op if disabled at compile time)
    auto profilerResult = profiler::Init();
    if (profilerResult.IsErr()) {
        DUCT_LOG_WARN(kLogCategory, "Profiler init failed - continuing without profiling");
    }

    // 3. Create Platform
    auto platformResult = platform::Platform::Create(platform::PlatformInitDesc{
        .appName = config.window.title.c_str(),
        .windowSystemPreference = desc.windowSystemPreference,
    });
    if (platformResult.IsErr()) {
        return Result<Application>::Err(std::move(platformResult).TakeError().Code(),
                                        "Failed to create platform",
                                        duct::ErrorSubsystem::Application);
    }
    auto plat = std::move(platformResult).Unwrap();

    // 4. Create Window
    auto windowResult = plat.CreateWindow(platform::WindowDesc{
        .title = config.window.title.c_str(),
        .width = static_cast<std::uint32_t>(config.window.width),
        .height = static_cast<std::uint32_t>(config.window.height),
        .vsync = ToPlatformVsync(config.rendering.vsync),
        .resizable = config.window.resizable,
        .highDpi = config.window.highDpi,
        .surfaceIntent = backendSelection.windowSurfaceIntent,
        .chromeMode = desc.windowChromeMode,
        .sizeConstraints = desc.windowSizeConstraints,
    });
    if (windowResult.IsErr()) {
        return Result<Application>::Err(std::move(windowResult).TakeError().Code(),
                                        "Failed to create window",
                                        duct::ErrorSubsystem::Application);
    }
    auto window = std::move(windowResult).Unwrap();

    // 5. Create RHI Device (if rendering enabled)
    std::unique_ptr<rhi::RHIDevice> rhiDevice;
    if (desc.enableRendering) {
        rhi::RHIConfig rhiConfig{
            .enableValidation = config.rendering.validation,
            .enableDebugLabels = config.rendering.validation,
            .maxFramesInFlight = 2,
            .preferredPresentMode = ToRhiPresentMode(config.rendering.vsync),
            .preferredBackend = backendSelection.rhiBackend,
        };

        auto deviceResult = rhi::CreateRHIDevice(rhiConfig, window);
        if (deviceResult.IsOk()) {
            rhiDevice = std::move(deviceResult).Unwrap();
            if (rhiDevice->GetBackend() != backendSelection.rhiBackend) {
                return Result<Application>::Err(
                    ErrorCode::BackendFailure,
                    "RHI device backend does not match the configured rendering backend",
                    duct::ErrorSubsystem::Application);
            }
            DUCT_LOG_INFO(kLogCategory, "RHI device created (backend: %s)",
                          rhi::BackendName(rhiDevice->GetBackend()));
        } else {
            DUCT_LOG_ERROR(kLogCategory, "RHI device creation failed: %s",
                           std::string(deviceResult.GetError().Message()).c_str());
            return duct::PropagateError(std::move(deviceResult).TakeError(),
                                        "Failed to create RHI device");
        }
    }

    // Resolve shader directory.
    std::string shaderDir = config.rendering.shaderDir;
    if (shaderDir.empty() || shaderDir == "shaders") {
        shaderDir = DUCT_SHADER_DIR;
    }

    auto runtimeState = std::make_unique<ApplicationRuntimeState>();
    if (engineResourceRoot.has_value()) {
        auto engineMountResult = MountEngineResourcesAndRegisterBuiltinAssets(
            runtimeState->assetRegistry, runtimeState->vfs, *engineResourceRoot);
        if (engineMountResult.IsErr()) {
            return Result<Application>::Err(std::move(engineMountResult).TakeError());
        }
    }

    if (project) {
        io::MountDesc mountDesc;
        mountDesc.virtualRoot = "/project";
        mountDesc.physicalRoot = project->contentRoot;
        mountDesc.priority = 100;
        auto mountResult = runtimeState->vfs.Mount(mountDesc);
        if (mountResult.IsErr()) {
            return duct::PropagateError(std::move(mountResult).TakeError(),
                                        "Failed to mount project content root");
        }
    }

    auto jobInitResult = runtimeState->jobSystem.Initialize(jobs::JobSystemDesc{});
    if (jobInitResult.IsErr()) {
        return duct::PropagateError(std::move(jobInitResult).TakeError(),
                                    "Failed to initialize JobSystem");
    }
    runtimeState->resourceRegistry =
        std::make_unique<resource::ResourceRegistry>(runtimeState->vfs);
    runtimeState->sceneWorld = std::make_unique<scene::SceneWorld>(runtimeState->world);
    runtimeState->computeWorldTransforms =
        std::make_unique<scene::ComputeWorldTransforms>(runtimeState->world);
    runtimeState->cameraSystem = std::make_unique<camera::CameraSystem>(runtimeState->world);

    runtimeState->velocityIntegrator =
        std::make_unique<scene::VelocityIntegrator>(runtimeState->world);
    runtimeState->simulationDomain = std::make_unique<ecs::SimulationDomain>(runtimeState->world);
    const ecs::SystemId velocityIntegratorId = runtimeState->simulationDomain->RegisterSystem(
        ecs::Stage::Update, *runtimeState->velocityIntegrator);
    (void)velocityIntegratorId;
    if (auto buildResult = runtimeState->simulationDomain->Build(); buildResult.IsErr()) {
        return duct::PropagateError(std::move(buildResult).TakeError(),
                                    "Simulation domain build failed");
    }

    std::optional<RenderPathRuntimeContract> renderPathRuntime;

    if (rhiDevice) {
        auto runtimeResult = gpu_runtime::GpuRuntime::Create(gpu_runtime::GpuRuntimeCreateDesc{
            .device = rhiDevice.get(),
            .debugName = "application_gpu_runtime",
        });
        if (runtimeResult.IsErr()) {
            return duct::PropagateError(std::move(runtimeResult).TakeError(),
                                        "Failed to create GpuRuntime");
        }
        runtimeState->gpuRuntime =
            std::make_unique<gpu_runtime::GpuRuntime>(std::move(runtimeResult).Unwrap());

        EngineContext context{
            .applicationControl = nullptr,
            .window = &window,
            .rhiDevice = rhiDevice.get(),
            .vfs = &runtimeState->vfs,
            .assetRegistry = &runtimeState->assetRegistry,
            .resourceRegistry = runtimeState->resourceRegistry.get(),
            .project = project ? &*project : nullptr,
            .world = &runtimeState->world,
            .sceneWorld = runtimeState->sceneWorld.get(),
            .computeWorldTransforms = runtimeState->computeWorldTransforms.get(),
            .cameraSystem = runtimeState->cameraSystem.get(),
            .gpuRuntime = runtimeState->gpuRuntime.get(),
            .jobSystem = &runtimeState->jobSystem,
        };

        auto pathResult =
            ResolveRenderPath(desc.renderPathFactory, config.rendering.mode, context, shaderDir);
        if (pathResult.IsErr()) {
            DUCT_LOG_ERROR(kLogCategory, "Render path creation failed: %s",
                           std::string(pathResult.GetError().Message()).c_str());
            return duct::PropagateError(std::move(pathResult).TakeError(),
                                        "Failed to create render path");
        }
        renderPathRuntime = std::move(pathResult).Unwrap();
        DUCT_LOG_INFO(kLogCategory, "Render path '%s' created",
                      std::string(renderPathRuntime->Path().Name()).c_str());
    }

    auto impl = std::make_unique<Impl>(std::move(config), std::move(plat), std::move(window),
                                       std::move(project), std::move(rhiDevice),
                                       std::move(runtimeState), std::move(renderPathRuntime));

    DUCT_LOG_INFO(kLogCategory, "Application created successfully");
    return Result<Application>::Ok(Application(std::move(impl)));
}

// Move operations

Application::Application(Application&& other) noexcept : impl_(std::move(other.impl_)) {}

auto Application::operator=(Application&& other) noexcept -> Application& {
    if (this != &other) {
        impl_ = std::move(other.impl_);
    }
    return *this;
}

// Constructor / Destructor

Application::Application(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}

Application::~Application() {
    if (!impl_)
        return;

    DUCT_LOG_INFO(kLogCategory, "Shutting down application");

    // Shutdown order: reverse of init
    // 1. Wait for GPU work, then destroy resources that borrow the RHI device.
    if (impl_->rhiDevice_) {
        impl_->rhiDevice_->WaitIdle();
        auto context = impl_->BuildEngineContext();
        if (impl_->renderPathRuntime_) {
            impl_->renderPathRuntime_->Path().Shutdown(RenderPathShutdownContext{
                context,
                impl_->renderPathShutdownDisposition_,
            });
            impl_->renderPathRuntime_.reset();
        }
        impl_->runtimeState_->gpuRuntime.reset();
        impl_->rhiDevice_.reset();
        DUCT_LOG_INFO(kLogCategory, "RHI device shut down");
    }

    // Shut down JobSystem unconditionally: it is initialized before the RHI block,
    // so it must be shut down after the render path (and any CullingSystem) is gone.
    auto jobShutdownResult = impl_->runtimeState_->jobSystem.Shutdown();
    if (jobShutdownResult.IsErr()) {
        DUCT_LOG_ERROR(kLogCategory, "JobSystem shutdown reported error: %s",
                       std::string(jobShutdownResult.GetError().Message()).c_str());
    }

    // 2. Window + Platform destroyed via unique_ptr members
    //    (Platform destructor calls SDL_Quit)

    // 3. Profiler shutdown
    profiler::Shutdown();

    DUCT_LOG_INFO(kLogCategory, "Application destroyed");
}

// Run

auto Application::Run() -> Result<void> {
    if (!impl_) {
        return Result<void>::Err(ErrorCode::NotInitialized, "Application not initialized",
                                 duct::ErrorSubsystem::Application);
    }
    // Runtime failure remains the fail-closed teardown default until the loop proves a normal
    // return. Startup-aware ownership may refine this to StartupFailed before destruction.
    impl_->renderPathShutdownDisposition_ = RenderPathShutdownDisposition::RuntimeFailure;
    auto runResult = game_loop::Run(*this);
    if (runResult.IsOk()) {
        impl_->renderPathShutdownDisposition_ = RenderPathShutdownDisposition::NormalExit;
    }
    return runResult;
}

// RequestQuit

void Application::RequestQuit() {
    if (impl_) {
        impl_->RequestQuit();
    }
}

} // namespace duct::app
