#include "application.h"
#include "create_render_path.h"
#include "engine/application/internal/application_internal.h"
#include "engine_resources.h"
#include "game_loop.h"
#include "scene_preview_render_path.h"
#include "textured_quad_render_path.h"
#include "triangle_render_path.h"

#include "engine/core/config/engine_config.h"
#include "engine/core/config/project_config.h"
#include "engine/core/error/error_code.h"
#include "engine/core/io/vfs.h"
#include "engine/core/log/log.h"
#include "engine/core/profiler/profiler.h"
#include "engine/jobs/job_system.h"
#include "engine/platform/event.h"
#include "engine/platform/input.h"
#include "engine/platform/platform.h"
#include "engine/platform/timer.h"
#include "engine/platform/window.h"
#include "engine/rendering/gpu_bridge/gpu_resource_bridge.h"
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
                        platform::Window window,
                        std::optional<config::Project> project,
                        std::unique_ptr<rhi::RHIDevice> rhiDevice,
                        std::unique_ptr<ApplicationRuntimeState> runtimeState,
                        std::unique_ptr<IRenderPath> renderPath)
    : config_(std::move(config)), project_(std::move(project)), platform_(std::move(platform)),
      window_(std::move(window)), rhiDevice_(std::move(rhiDevice)),
      runtimeState_(std::move(runtimeState)), renderPath_(std::move(renderPath)) {}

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
        .gpuBridge = runtimeState_->gpuBridge.get(),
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
        return Result<void>::Err(mountResult.GetError(), "Failed to mount engine resource root: " +
                                                             std::string(mountResult.GetMessage()));
    }

    auto registerBrdfResult = assetRegistry.RegisterAsset(
        scene_renderer::kBrdfLutAssetId, scene_renderer::kBrdfLutVfsPath,
        resource::ResourceTraits<resource::TextureResource>::GetTypeHash());
    if (registerBrdfResult.IsErr()) {
        return Result<void>::Err(registerBrdfResult.GetError(),
                                 "Failed to register BRDF LUT builtin asset: " +
                                     std::string(registerBrdfResult.GetMessage()));
    }

    auto registerEnvironmentResult = assetRegistry.RegisterAsset(
        scene_renderer::kDefaultEnvironmentAssetId, scene_renderer::kDefaultEnvironmentVfsPath,
        resource::ResourceTraits<resource::EnvironmentResource>::GetTypeHash());
    if (registerEnvironmentResult.IsErr()) {
        return Result<void>::Err(registerEnvironmentResult.GetError(),
                                 "Failed to register default environment builtin asset: " +
                                     std::string(registerEnvironmentResult.GetMessage()));
    }

    auto registerPreviewMeshResult = assetRegistry.RegisterAsset(
        scene_renderer::kPreviewMeshAssetId, scene_renderer::kPreviewMeshVfsPath,
        resource::ResourceTraits<resource::MeshResource>::GetTypeHash());
    if (registerPreviewMeshResult.IsErr()) {
        return Result<void>::Err(registerPreviewMeshResult.GetError(),
                                 "Failed to register preview mesh builtin asset: " +
                                     std::string(registerPreviewMeshResult.GetMessage()));
    }

    auto registerPreviewTextureResult = assetRegistry.RegisterAsset(
        scene_renderer::kPreviewTextureAssetId, scene_renderer::kPreviewTextureVfsPath,
        resource::ResourceTraits<resource::TextureResource>::GetTypeHash());
    if (registerPreviewTextureResult.IsErr()) {
        return Result<void>::Err(registerPreviewTextureResult.GetError(),
                                 "Failed to register preview texture builtin asset: " +
                                     std::string(registerPreviewTextureResult.GetMessage()));
    }

    auto registerPreviewMaterialResult = assetRegistry.RegisterAsset(
        scene_renderer::kPreviewMaterialAssetId, scene_renderer::kPreviewMaterialVfsPath,
        resource::ResourceTraits<resource::MaterialResource>::GetTypeHash());
    if (registerPreviewMaterialResult.IsErr()) {
        return Result<void>::Err(registerPreviewMaterialResult.GetError(),
                                 "Failed to register preview material builtin asset: " +
                                     std::string(registerPreviewMaterialResult.GetMessage()));
    }

    return Result<void>::Ok();
}

[[nodiscard]] auto ResolvePathAgainstConfig(const std::string& configPath,
                                            std::filesystem::path path)
    -> Result<std::filesystem::path> {
    if (path.is_absolute()) {
        return Result<std::filesystem::path>::Ok(std::move(path));
    }
    if (!configPath.empty()) {
        std::error_code ec;
        const auto configAbsolute = std::filesystem::absolute(configPath, ec);
        if (ec) {
            return Result<std::filesystem::path>::Err(ErrorCode::InvalidPath,
                                                      "Failed to resolve engine config path '" +
                                                          configPath + "': " + ec.message());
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
                                                      path.string() + "': " + ec.message());
    }

    auto status = std::filesystem::status(canonical, ec);
    if (ec) {
        return Result<std::filesystem::path>::Err(ErrorCode::InvalidPath,
                                                  "Failed to query engine resource root '" +
                                                      canonical.string() + "': " + ec.message());
    }
    if (!std::filesystem::is_directory(status)) {
        return Result<std::filesystem::path>::Err(ErrorCode::InvalidPath,
                                                  "Engine resource root is not a directory: " +
                                                      canonical.string());
    }
    return Result<std::filesystem::path>::Ok(std::move(canonical));
}

auto ResolveEngineResourceRoot(const ApplicationDesc& desc, const config::EngineConfig& config,
                               const std::filesystem::path& configPath)
    -> Result<std::filesystem::path> {
    if (desc.engineResourceRoot != nullptr && std::string_view(desc.engineResourceRoot).empty()) {
        return Result<std::filesystem::path>::Err(ErrorCode::InvalidPath,
                                                  "ApplicationDesc::engineResourceRoot is empty");
    }
    if (desc.engineResourceRoot != nullptr) {
        return ValidateEngineResourceRoot(std::filesystem::path{desc.engineResourceRoot});
    }

    if (config.resources.engineResourceDir.empty()) {
        return Result<std::filesystem::path>::Err(
            ErrorCode::InvalidPath,
            "Engine resource root is not configured. Set [resources] engine_resource_dir in "
            "engine.toml or ApplicationDesc::engineResourceRoot.");
    }

    auto resolvedPathResult = ResolvePathAgainstConfig(
        configPath.string(), std::filesystem::path{config.resources.engineResourceDir});
    if (resolvedPathResult.IsErr()) {
        return Result<std::filesystem::path>::Err(resolvedPathResult.GetError(),
                                                  std::string(resolvedPathResult.GetMessage()));
    }

    return ValidateEngineResourceRoot(std::move(resolvedPathResult).Unwrap());
}

auto BuiltInRenderPathRequiresEngineResources(std::string_view mode) -> Result<bool> {
    if (mode == "clear" || mode == "triangle" || mode == "textured_quad") {
        return Result<bool>::Ok(false);
    }
    if (mode == "scene") {
        return Result<bool>::Ok(true);
    }
    return Result<bool>::Err(ErrorCode::InvalidData,
                             "Unknown render path mode '" + std::string(mode) +
                                 "'. Cannot determine engine resource requirement.");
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
    -> Result<std::unique_ptr<IRenderPath>> {
    if (mode == "clear") {
        // Explicit clear-only mode: returns nullptr so the game loop uses ClearAndPresent.
        return Result<std::unique_ptr<IRenderPath>>::Ok(nullptr);
    }
    if (mode == "triangle") {
        auto result = TriangleRenderPath::Create(context, shaderDir);
        if (result.IsErr()) {
            return Result<std::unique_ptr<IRenderPath>>::Err(result.GetError(),
                                                             std::string(result.GetMessage()));
        }
        return Result<std::unique_ptr<IRenderPath>>::Ok(std::move(result).Unwrap());
    }
    if (mode == "textured_quad") {
        auto result = TexturedQuadRenderPath::Create(context, shaderDir);
        if (result.IsErr()) {
            return Result<std::unique_ptr<IRenderPath>>::Err(result.GetError(),
                                                             std::string(result.GetMessage()));
        }
        return Result<std::unique_ptr<IRenderPath>>::Ok(std::move(result).Unwrap());
    }
    if (mode == "scene") {
        auto result =
            ScenePreviewRenderPath::Create(context, shaderDir, ScenePreviewCreateOptions{});
        if (result.IsErr()) {
            return Result<std::unique_ptr<IRenderPath>>::Err(result.GetError(),
                                                             std::string(result.GetMessage()));
        }
        return Result<std::unique_ptr<IRenderPath>>::Ok(std::move(result).Unwrap());
    }
    // Unknown mode is an explicit error — no silent clear-only fallback.
    return Result<std::unique_ptr<IRenderPath>>::Err(
        ErrorCode::InvalidData,
        "Unknown render path mode '" + std::string(mode) +
            "'. Valid built-in modes: clear, triangle, textured_quad, scene.");
}

auto ResolveRenderPath(const RenderPathFactory& factory, std::string_view builtinMode,
                       EngineContext& ctx, const std::string& shaderDir)
    -> Result<std::unique_ptr<IRenderPath>> {
    if (factory) {
        // External factory: caller is responsible for providing a valid render path.
        auto factoryResult = factory(ctx, shaderDir);
        if (factoryResult.IsErr()) {
            return Result<std::unique_ptr<IRenderPath>>::Err(
                factoryResult.GetError(), std::string(factoryResult.GetMessage()));
        }
        auto path = std::move(factoryResult).Unwrap();
        if (!path) {
            // Ok(nullptr) from external factory is an explicit configuration error.
            return Result<std::unique_ptr<IRenderPath>>::Err(
                ErrorCode::InvalidData,
                "Render path factory returned Ok(nullptr). "
                "External factories must return a valid render path or Err.");
        }
        return Result<std::unique_ptr<IRenderPath>>::Ok(std::move(path));
    }
    // No external factory: use built-in config-driven mode.
    return CreateRenderPath(builtinMode, ctx, shaderDir);
}

auto Application::Create(const ApplicationDesc& desc) -> Result<Application> {
    std::optional<config::Project> project;
    std::string configPath;
    if (desc.projectPath != nullptr) {
        auto projectResult = config::LoadProject(desc.projectPath);
        if (projectResult.IsErr()) {
            return Result<Application>::Err(projectResult.GetError(),
                                            "Failed to load project: " +
                                                std::string(projectResult.GetMessage()));
        }
        project = std::move(projectResult).Unwrap();
        configPath = project->engineConfigPath.string();
        DUCT_LOG_INFO(kLogCategory, "Creating application (project: %s, config: %s)",
                      project->projectPath.string().c_str(), configPath.c_str());
    } else {
        configPath = desc.configPath != nullptr ? desc.configPath : "";
        DUCT_LOG_INFO(kLogCategory, "Creating application (config: %s)", configPath.c_str());
    }

    // 1. Load config. Missing files return defaults from LoadEngineConfig(); malformed files are
    // fatal. Project mode validates engine_config during LoadProject(), so it cannot silently
    // fall back to defaults.
    auto configResult = config::LoadEngineConfig(configPath.c_str());
    config::EngineConfig config;
    if (configResult.IsOk()) {
        config = std::move(configResult).Unwrap();
        DUCT_LOG_INFO(kLogCategory, "Config loaded from %s", configPath.c_str());
    } else {
        DUCT_LOG_ERROR(kLogCategory, "Failed to load config from %s: %s", configPath.c_str(),
                       std::string(configResult.GetMessage()).c_str());
        return Result<Application>::Err(configResult.GetError(),
                                        "Failed to load engine config: " +
                                            std::string(configResult.GetMessage()));
    }

    auto engineResourcesRequiredResult =
        ApplicationRequiresEngineResources(desc, config.rendering.mode);
    if (engineResourcesRequiredResult.IsErr()) {
        return Result<Application>::Err(engineResourcesRequiredResult.GetError(),
                                        std::string(engineResourcesRequiredResult.GetMessage()));
    }
    const bool engineResourcesRequired = engineResourcesRequiredResult.Unwrap();
    std::optional<std::filesystem::path> engineResourceRoot;
    if (engineResourcesRequired) {
        auto engineResourceRootResult = ResolveEngineResourceRoot(desc, config, configPath);
        if (engineResourceRootResult.IsErr()) {
            return Result<Application>::Err(engineResourceRootResult.GetError(),
                                            std::string(engineResourceRootResult.GetMessage()));
        }
        engineResourceRoot = std::move(engineResourceRootResult).Unwrap();
    }

    // 2. Init profiler (no-op if disabled at compile time)
    auto profilerResult = profiler::Init();
    if (profilerResult.IsErr()) {
        DUCT_LOG_WARN(kLogCategory, "Profiler init failed - continuing without profiling");
    }

    // 3. Create Platform
    auto platformResult = platform::Platform::Create(
        platform::PlatformInitDesc{.appName = config.window.title.c_str()});
    if (platformResult.IsErr()) {
        return Result<Application>::Err(platformResult.GetError(), "Failed to create platform");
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
    });
    if (windowResult.IsErr()) {
        return Result<Application>::Err(windowResult.GetError(), "Failed to create window");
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
        };

        auto deviceResult = rhi::CreateRHIDevice(rhiConfig, window);
        if (deviceResult.IsOk()) {
            rhiDevice = std::move(deviceResult).Unwrap();
            DUCT_LOG_INFO(kLogCategory, "RHI device created");
        } else {
            DUCT_LOG_ERROR(kLogCategory, "RHI device creation failed: %s",
                           std::string(deviceResult.GetMessage()).c_str());
            return Result<Application>::Err(deviceResult.GetError(),
                                            "Failed to create RHI device: " +
                                                std::string(deviceResult.GetMessage()));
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
            return Result<Application>::Err(engineMountResult.GetError(),
                                            std::string(engineMountResult.GetMessage()));
        }
    }

    if (project) {
        io::MountDesc mountDesc;
        mountDesc.virtualRoot = "/project";
        mountDesc.physicalRoot = project->contentRoot;
        mountDesc.priority = 100;
        auto mountResult = runtimeState->vfs.Mount(mountDesc);
        if (mountResult.IsErr()) {
            return Result<Application>::Err(mountResult.GetError(),
                                            "Failed to mount project content root: " +
                                                std::string(mountResult.GetMessage()));
        }
    }

    auto jobInitResult = runtimeState->jobSystem.Initialize(jobs::JobSystemDesc{});
    if (jobInitResult.IsErr()) {
        return Result<Application>::Err(jobInitResult.GetError(),
                                        "Failed to initialize JobSystem: " +
                                            std::string(jobInitResult.GetMessage()));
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
        return Result<Application>::Err(buildResult.GetError(),
                                        "Simulation domain build failed: " +
                                            std::string(buildResult.GetMessage()));
    }

    std::unique_ptr<IRenderPath> renderPath;

    if (rhiDevice) {
        auto bridgeResult = gpu::GPUResourceBridge::Create(*rhiDevice);
        if (bridgeResult.IsErr()) {
            return Result<Application>::Err(bridgeResult.GetError(),
                                            "Failed to create GPU bridge: " +
                                                std::string(bridgeResult.GetMessage()));
        }
        runtimeState->gpuBridge = std::move(bridgeResult).Unwrap();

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
            .gpuBridge = runtimeState->gpuBridge.get(),
            .jobSystem = &runtimeState->jobSystem,
        };

        auto pathResult =
            ResolveRenderPath(desc.renderPathFactory, config.rendering.mode, context, shaderDir);
        if (pathResult.IsErr()) {
            DUCT_LOG_ERROR(kLogCategory, "Render path creation failed: %s",
                           std::string(pathResult.GetMessage()).c_str());
            return Result<Application>::Err(pathResult.GetError(),
                                            "Failed to create render path: " +
                                                std::string(pathResult.GetMessage()));
        }
        renderPath = std::move(pathResult).Unwrap();
        if (renderPath) {
            DUCT_LOG_INFO(kLogCategory, "Render path '%s' created",
                          std::string(renderPath->Name()).c_str());
        }
    }

    auto impl = std::make_unique<Impl>(std::move(config), std::move(plat),
                                       std::move(window), std::move(project), std::move(rhiDevice),
                                       std::move(runtimeState), std::move(renderPath));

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
        if (impl_->renderPath_) {
            impl_->renderPath_->Shutdown(context);
            impl_->renderPath_.reset();
        }
        impl_->runtimeState_->gpuBridge.reset();
        impl_->rhiDevice_.reset();
        DUCT_LOG_INFO(kLogCategory, "RHI device shut down");
    }

    // Shut down JobSystem unconditionally: it is initialized before the RHI block,
    // so it must be shut down after the render path (and any CullingSystem) is gone.
    auto jobShutdownResult = impl_->runtimeState_->jobSystem.Shutdown();
    if (jobShutdownResult.IsErr()) {
        DUCT_LOG_ERROR(kLogCategory, "JobSystem shutdown reported error: %s",
                       std::string(jobShutdownResult.GetMessage()).c_str());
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
        return Result<void>::Err(ErrorCode::Unknown, "Application not initialized");
    }
    return game_loop::Run(*this);
}

// RequestQuit

void Application::RequestQuit() {
    if (impl_) {
        impl_->RequestQuit();
    }
}

} // namespace duct::app
