#include "application.h"
#include "create_render_path.h"
#include "engine/application/internal/application_internal.h"
#include "engine/application/material_texture_reader.h"
#include "engine/application/memory_sampling.h"
#include "engine/application/rendering_backend_selection.h"
#include "engine/application/startup_gates.h"
#include "engine_resources.h"
#include "game_loop.h"
#include "scene_render_path_adapter.h"

#include "engine/core/config/engine_config.h"
#include "engine/core/config/project_config.h"
#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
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
#include "engine/rendering/shader_system/shader_library.h"
#include "engine/resource/resource_registry.h"
#include "engine/resource/resource_traits.h"
#include "engine/resource/resource_types/environment_resource.h"
#include "engine/resource/resource_types/material_resource.h"
#include "engine/resource/resource_types/mesh_resource.h"
#include "engine/resource/resource_types/texture_resource.h"
#include "engine/scene/scene_world.h"
#include "engine/scene/systems/compute_world_transforms.h"

#include <array>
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
                        std::unique_ptr<rhi::Device> rhiDevice,
                        rhi::PresentationTargetHandle primaryPresentationTarget,
                        std::unique_ptr<ApplicationRuntimeState> runtimeState,
                        std::optional<RenderPathRuntimeContract> renderPathRuntime,
                        std::shared_ptr<StartupTransaction> startupTransaction,
                        std::optional<StartupGateWriter> startupHandoffWriter,
                        ApplicationInitialFramePolicy initialFramePolicy)
    : config_(std::move(config)), project_(std::move(project)), platform_(std::move(platform)),
      window_(std::move(window)), rhiDevice_(std::move(rhiDevice)),
      primaryPresentationTarget_(primaryPresentationTarget), runtimeState_(std::move(runtimeState)),
      renderPathRuntime_(std::move(renderPathRuntime)),
      startupTransaction_(std::move(startupTransaction)),
      startupHandoffWriter_(std::move(startupHandoffWriter)),
      memorySampler_(memory_sampling::Sampler::FromEnvironment()) {
    if (startupTransaction_ != nullptr) {
        startupHandoff_.emplace(initialFramePolicy);
    }
}

auto Application::Impl::BuildEngineContext() -> EngineContext {
    return EngineContext{
        .applicationControl = this,
        .platform = &platform_,
        .window = &window_,
        .primaryWindowId = window_.Id(),
        .windowTitle = config_.window.title,
        .input = &input_,
        .rhiDevice = rhiDevice_.get(),
        .primaryPresentationTarget = primaryPresentationTarget_,
        .vfs = &runtimeState_->vfs,
        .assetRegistry = &runtimeState_->assetRegistry,
        .resourceRegistry = runtimeState_->resourceRegistry.get(),
        .project = project_ ? &*project_ : nullptr,
        .world = &runtimeState_->worlds.mainWorld.world,
        .sceneWorld = &runtimeState_->worlds.mainWorld.sceneWorld,
        .computeWorldTransforms = &runtimeState_->worlds.mainWorld.computeWorldTransforms,
        .cameraSystem = &runtimeState_->worlds.mainWorld.cameraSystem,
        .playWorld = runtimeState_->worlds.PlayWorld(),
        .gpuRuntime = runtimeState_->gpuRuntime.get(),
        .jobSystem = &runtimeState_->jobSystem,
        .materialTextureReader = runtimeState_->materialTextureReader.get(),
        .memorySampler = &memorySampler_,
    };
}

void Application::Impl::RequestQuit() {
    shouldQuit_ = true;
}

auto Application::Impl::RequestPlaySession(PlaySessionAction action) -> Result<void> {
    return runtimeState_->worlds.RequestPlaySession(action);
}

auto Application::Impl::TakePlaySessionError() -> std::optional<Error> {
    return runtimeState_->worlds.TakePlaySessionError();
}

void Application::Impl::ReleaseGameInput() noexcept {
    input_.ReleaseAllForFocusLoss();
}

namespace {

[[nodiscard]] auto ToRhiValidationPolicy(config::RenderingValidationPolicy policy) noexcept
    -> rhi::ValidationPolicy {
    switch (policy) {
    case config::RenderingValidationPolicy::Disabled:
        return rhi::ValidationPolicy::Disabled;
    case config::RenderingValidationPolicy::Optional:
        return rhi::ValidationPolicy::Optional;
    case config::RenderingValidationPolicy::Required:
        return rhi::ValidationPolicy::Required;
    }
    return rhi::ValidationPolicy::Disabled;
}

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
    if (value == "adaptive")
        return rhi::PresentMode::Adaptive;
    return rhi::PresentMode::Mailbox;
}

} // namespace

auto InitializeEngineResources(resource::AssetRegistry& assetRegistry, io::VFS& vfs,
                               const std::filesystem::path& engineResourceRoot) -> Result<void> {
    io::MountDesc mountDesc;
    mountDesc.virtualRoot = "/engine";
    mountDesc.physicalRoot = engineResourceRoot;
    mountDesc.priority = 200;
    DUCT_TRY(vfs.Mount(mountDesc), "Failed to mount engine resource root");

    DUCT_TRY(assetRegistry.RegisterAsset(
                 scene_renderer::kBrdfLutAssetId, scene_renderer::kBrdfLutVfsPath,
                 resource::Traits<resource::TextureResource>::GetTypeHash()),
             "Failed to register BRDF LUT builtin asset");

    DUCT_TRY(
        assetRegistry.RegisterAsset(scene_renderer::kDefaultEnvironmentAssetId,
                                    scene_renderer::kDefaultEnvironmentVfsPath,
                                    resource::Traits<resource::EnvironmentResource>::GetTypeHash()),
        "Failed to register default environment builtin asset");

    DUCT_TRY(assetRegistry.RegisterAsset(scene_renderer::kPreviewMeshAssetId,
                                         scene_renderer::kPreviewMeshVfsPath,
                                         resource::Traits<resource::MeshResource>::GetTypeHash()),
             "Failed to register preview mesh builtin asset");

    DUCT_TRY(assetRegistry.RegisterAsset(
                 scene_renderer::kPreviewTextureAssetId, scene_renderer::kPreviewTextureVfsPath,
                 resource::Traits<resource::TextureResource>::GetTypeHash()),
             "Failed to register preview texture builtin asset");

    DUCT_TRY(assetRegistry.RegisterAsset(
                 scene_renderer::kPreviewMaterialAssetId, scene_renderer::kPreviewMaterialVfsPath,
                 resource::Traits<resource::MaterialResource>::GetTypeHash()),
             "Failed to register preview material builtin asset");

    DUCT_TRY(assetRegistry.RegisterAsset(scene_renderer::kEditorBoxMeshAssetId,
                                         scene_renderer::kEditorBoxMeshVfsPath,
                                         resource::Traits<resource::MeshResource>::GetTypeHash()),
             "Failed to register editor box mesh builtin asset");

    DUCT_TRY(assetRegistry.RegisterAsset(scene_renderer::kPreviewSphereMeshAssetId,
                                         scene_renderer::kPreviewSphereMeshVfsPath,
                                         resource::Traits<resource::MeshResource>::GetTypeHash()),
             "Failed to register preview sphere builtin asset");

    DUCT_TRY(
        assetRegistry.RegisterAsset(scene_renderer::kEditorBoxMaterialAssetId,
                                    scene_renderer::kEditorBoxMaterialVfsPath,
                                    resource::Traits<resource::MaterialResource>::GetTypeHash()),
        "Failed to register editor box material builtin asset");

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
    return ResolvePathAgainstConfig(configPath, std::move(configuredRoot).Unwrap())
        .AndThen([&](auto path) { return ValidateEngineResourceRoot(std::move(path)); });
}

auto ResolveShaderDirectory(const config::EngineConfig& config,
                            const std::filesystem::path& configPath) -> Result<std::string> {
    if (config.rendering.shaderDir.empty()) {
        return Result<std::string>::Ok(DUCT_SHADER_DIR);
    }

    auto configuredDir = io::PathFromUtf8(config.rendering.shaderDir);
    if (configuredDir.IsErr()) {
        return Result<std::string>::Err(std::move(configuredDir).TakeError());
    }
    DUCT_TRY_ASSIGN(auto resolved,
                    ResolvePathAgainstConfig(configPath, std::move(configuredDir).Unwrap()));

    const std::filesystem::path manifestPath = resolved / shader::kPackageManifestName;
    std::error_code ec;
    if (!std::filesystem::is_regular_file(manifestPath, ec)) {
        return Result<std::string>::Err(
            ErrorCode::InvalidPath,
            "Shader package manifest is missing: " + manifestPath.string() +
                ". An explicit [rendering] shader_dir is resolved relative to the project config "
                "file; remove the key to fall back to the engine default shader root.",
            duct::ErrorSubsystem::Application);
    }
    return io::PathToUtf8(resolved);
}

auto RenderPathRequiresEngineResources(std::string_view mode) -> Result<bool> {
    if (mode == "scene") {
        return Result<bool>::Ok(true);
    }
    return Result<bool>::Err(ErrorCode::InvalidData,
                             "Unknown render path mode '" + std::string(mode) +
                                 "'. Cannot determine engine resource requirement.",
                             duct::ErrorSubsystem::Application);
}

[[nodiscard]] auto RequiresEngineResources(const ApplicationDesc& desc,
                                           std::string_view builtinMode) -> Result<bool> {
    if (!desc.enableRendering) {
        return Result<bool>::Ok(false);
    }
    if (desc.renderPathFactory) {
        return Result<bool>::Ok(desc.renderPathRequiresEngineResources);
    }
    return RenderPathRequiresEngineResources(builtinMode);
}

auto CreateRenderPath(std::string_view mode, RenderPathCreateContext context)
    -> Result<RenderPathRuntimeContract> {
    if (mode == "scene") {
        return SceneRenderPathAdapter::Create(context.engine, std::string(context.shaderDirectory),
                                              context.rendering.TemporalAntiAliasing())
            .AndThen([&](auto renderPath) {
                return RenderPathRuntimeContract::CreateManagedPhysicalized(std::move(renderPath));
            });
    }
    // Unknown mode is an explicit error — no silent clear-only fallback.
    return Result<RenderPathRuntimeContract>::Err(ErrorCode::InvalidData,
                                                  "Unknown render path mode '" + std::string(mode) +
                                                      "'. Valid built-in modes: scene.",
                                                  duct::ErrorSubsystem::Application);
}

auto ResolveRenderPath(const RenderPathFactory& factory, std::string_view builtinMode,
                       RenderPathCreateContext context) -> Result<RenderPathRuntimeContract> {
    if (factory) {
        return factory(std::move(context));
    }
    // No external factory: use built-in config-driven mode.
    return CreateRenderPath(builtinMode, std::move(context));
}

auto Application::Create(const ApplicationDesc& desc) -> Result<Application> {
    switch (desc.initialFramePolicy) {
    case ApplicationInitialFramePolicy::Immediate:
        break;
    case ApplicationInitialFramePolicy::ShowAfterFirstPresentedFrame:
        if (!desc.enableRendering) {
            return Result<Application>::Err(
                ErrorCode::InvalidData,
                "ShowAfterFirstPresentedFrame requires rendering to be enabled",
                duct::ErrorSubsystem::Application);
        }
        if (desc.startupTransaction == nullptr) {
            return Result<Application>::Err(
                ErrorCode::InvalidData,
                "ShowAfterFirstPresentedFrame requires a startup transaction owner",
                duct::ErrorSubsystem::Application);
        }
        break;
    default:
        return Result<Application>::Err(ErrorCode::InvalidData,
                                        "Application initial-frame policy is invalid",
                                        duct::ErrorSubsystem::Application);
    }

    if (desc.startupTransaction == nullptr && !desc.startupRenderPathGates.empty()) {
        return Result<Application>::Err(
            ErrorCode::InvalidData,
            "Application startup render-path gates require a StartupTransaction",
            duct::ErrorSubsystem::Application);
    }

    std::optional<StartupGateWriter> applicationStartupGates;
    if (desc.startupTransaction != nullptr) {
        auto writer = desc.startupTransaction->CreateGateWriter(CreateStartupGates());
        if (writer.IsErr()) {
            return Result<Application>::Err(std::move(writer).TakeError());
        }
        applicationStartupGates.emplace(std::move(writer).Unwrap());
    }

    const auto beginApplicationGate = [&](const StartupGateSpec& gate) -> Result<void> {
        if (!applicationStartupGates.has_value()) {
            return Result<void>::Ok();
        }
        return applicationStartupGates->BeginGate(gate.id);
    };
    const auto completeApplicationGate = [&]() -> Result<void> {
        if (!applicationStartupGates.has_value()) {
            return Result<void>::Ok();
        }
        return applicationStartupGates->CompleteGate();
    };

    DUCT_TRY(beginApplicationGate(LoadProjectSnapshotGate()));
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
    if (desc.startupTransaction != nullptr && !desc.projectPath.has_value()) {
        return Result<Application>::Err(
            ErrorCode::InvalidData,
            "Workspace startup transaction requires ApplicationDesc::projectPath",
            duct::ErrorSubsystem::Application);
    }
    if (desc.startupTransaction != nullptr &&
        (!desc.enableRendering || !desc.renderPathFactory || desc.startupRenderPathGates.empty())) {
        return Result<Application>::Err(
            ErrorCode::InvalidData,
            "Workspace startup transaction requires rendering, a custom render-path factory, and "
            "an owner gate segment",
            duct::ErrorSubsystem::Application);
    }

    std::optional<config::Project> project;
    std::filesystem::path configPath;
    if (desc.projectPath.has_value()) {
        DUCT_TRY_ASSIGN(project, config::LoadProject(*desc.projectPath), "Failed to load project");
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

    DUCT_TRY(completeApplicationGate());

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

    DUCT_TRY(beginApplicationGate(LoadEngineConfigGate()));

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

    DUCT_TRY(completeApplicationGate());

    DUCT_TRY(beginApplicationGate(ResolveEngineResourcesGate()));
    auto backendSelectionResult =
        detail::ResolveRenderingBackendSelection(config.rendering.backend);
    if (backendSelectionResult.IsErr()) {
        return Result<Application>::Err(std::move(backendSelectionResult).TakeError());
    }
    const detail::RenderingBackendSelection backendSelection = backendSelectionResult.Unwrap();

    auto engineResourcesRequiredResult = RequiresEngineResources(desc, config.rendering.mode);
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

    // Resolve the shader package root while the product resource-resolution gate is active.
    // Empty config selects the compile-time root; an explicit value is config-file-relative.
    std::string shaderDir;
    DUCT_TRY_ASSIGN(shaderDir, ResolveShaderDirectory(config, configPath));

    DUCT_TRY(completeApplicationGate());

    // 2. Init profiler (no-op if disabled at compile time)
    DUCT_TRY(beginApplicationGate(InitializeProfilerGate()));
    auto profilerResult = profiler::Init();
    if (profilerResult.IsErr()) {
        DUCT_LOG_WARN(kLogCategory, "Profiler init failed - continuing without profiling");
        if (applicationStartupGates.has_value()) {
            const Error profilerFailure = profilerResult.GetError();
            auto recovered = applicationStartupGates->RecoverGate(profilerFailure);
            if (recovered.IsErr()) {
                auto error = std::move(recovered).TakeError();
                error = std::move(error).WithRelated(std::move(profilerResult).TakeError());
                return Result<Application>::Err(std::move(error));
            }
        }
    } else {
        DUCT_TRY(completeApplicationGate());
    }

    // 3. Create Platform
    DUCT_TRY(beginApplicationGate(InitializePlatformGate()));
    const platform::InitDesc platformDesc{
        .appName = config.window.title.c_str(),
        .windowSystemPreference = desc.windowSystemPreference,
        .pointerRouting = desc.pointerRoutingPolicy,
    };
    DUCT_TRY_ASSIGN(auto plat, platform::Platform::Create(platformDesc),
                    "Failed to create platform");

    DUCT_TRY(completeApplicationGate());

    // 4. Create Window
    DUCT_TRY(beginApplicationGate(CreateWorkspaceWindowGate()));
    const platform::WindowDesc windowDesc{
        .title = config.window.title.c_str(),
        .width = static_cast<std::uint32_t>(config.window.width),
        .height = static_cast<std::uint32_t>(config.window.height),
        .vsync = ToPlatformVsync(config.rendering.vsync),
        .resizable = config.window.resizable,
        .highDpi = config.window.highDpi,
        .surfaceIntent = backendSelection.windowSurfaceIntent,
        .chromeMode = desc.windowChromeMode,
        .sizeConstraints = desc.windowSizeConstraints,
        .initialVisibility =
            desc.initialFramePolicy == ApplicationInitialFramePolicy::ShowAfterFirstPresentedFrame
                ? platform::WindowInitialVisibility::Deferred
                : platform::WindowInitialVisibility::Visible,
    };
    DUCT_TRY_ASSIGN(auto window, plat.CreateWindow(windowDesc),
                    "Failed to create application window");

    DUCT_TRY(completeApplicationGate());

    // 5. Create RHI Device (if rendering enabled)
    DUCT_TRY(beginApplicationGate(CreateRhiDeviceGate()));
    std::unique_ptr<rhi::Device> rhiDevice;
    std::unique_ptr<GpuFrameTimer> gpuFrameTimer;
    std::optional<PipelineCacheFile> pipelineCacheFile;
    rhi::PresentationTargetHandle primaryPresentationTarget{};
    if (desc.enableRendering) {
        rhi::Config rhiConfig{
            .validationPolicy = ToRhiValidationPolicy(config.rendering.validationPolicy),
            .enableGpuBasedValidation = config.rendering.gpuBasedValidation,
            .enableDebugLabels = config.rendering.validationPolicy !=
                                 ::duct::config::RenderingValidationPolicy::Disabled,
            .maxFramesInFlight = 2,
            .preferredPresentMode = ToRhiPresentMode(config.rendering.vsync),
            .preferredBackend = backendSelection.rhiBackend,
            .requireSwapchainTransferSrc = desc.requireSwapchainTransferSource,
            .indexedTable = rhi::IndexedTableReservation{},
            .forceSingleQueue = desc.forceSingleQueue,
            .disableCopyQueueTimestamps = desc.disableCopyQueueTimestamps,
        };

        auto deviceResult = rhi::CreateDevice(rhiConfig, window);
        if (deviceResult.IsOk()) {
            auto createdDevice = std::move(deviceResult).Unwrap();
            rhiDevice = std::move(createdDevice.device);
            primaryPresentationTarget = createdDevice.primaryPresentationTarget;
            if (rhiDevice == nullptr || !primaryPresentationTarget.IsValid()) {
                return Result<Application>::Err(
                    ErrorCode::InvalidState,
                    "RHI factory returned an invalid device/primary presentation target pair",
                    duct::ErrorSubsystem::Application);
            }
            DUCT_TRY_ASSIGN(auto primaryTargetInfo,
                            rhiDevice->GetPresentationTargetInfo(primaryPresentationTarget),
                            "Failed to query primary presentation target");
            if (primaryTargetInfo.windowId != window.Id()) {
                return Result<Application>::Err(
                    ErrorCode::InvalidState,
                    "Primary presentation target is bound to a different platform window",
                    duct::ErrorSubsystem::Application);
            }
            if (rhiDevice->GetBackend() != backendSelection.rhiBackend) {
                return Result<Application>::Err(
                    ErrorCode::BackendFailure,
                    "RHI device backend does not match the configured rendering backend",
                    duct::ErrorSubsystem::Application);
            }
            DUCT_LOG_INFO(kLogCategory, "RHI device created (backend: %s)",
                          rhi::BackendName(rhiDevice->GetBackend()));
            if (desc.pipelineDiskCache.mode != PipelineDiskCacheMode::Disabled) {
                DUCT_TRY_ASSIGN(auto packageRoot, io::PathFromUtf8(shaderDir));
                DUCT_TRY_ASSIGN(
                    pipelineCacheFile,
                    StartPipelineDiskCache(*rhiDevice, desc.pipelineDiskCache, packageRoot));
            }
            DUCT_TRY_ASSIGN(gpuFrameTimer,
                            GpuFrameTimer::Create(*rhiDevice, rhiConfig.maxFramesInFlight));
        } else {
            DUCT_LOG_ERROR(kLogCategory, "RHI device creation failed: %s",
                           std::string(deviceResult.GetError().Message()).c_str());
            return duct::PropagateError(std::move(deviceResult).TakeError(),
                                        "Failed to create RHI device");
        }
    }

    DUCT_TRY(completeApplicationGate());

    auto runtimeState = std::make_unique<ApplicationRuntimeState>();

    DUCT_TRY(beginApplicationGate(MountEngineResourcesGate()));
    if (engineResourceRoot.has_value()) {
        auto engineMountResult = InitializeEngineResources(runtimeState->assetRegistry,
                                                           runtimeState->vfs, *engineResourceRoot);
        if (engineMountResult.IsErr()) {
            return Result<Application>::Err(std::move(engineMountResult).TakeError());
        }
    }

    DUCT_TRY(completeApplicationGate());

    DUCT_TRY(beginApplicationGate(MountProjectContentGate()));
    if (project) {
        io::MountDesc mountDesc;
        mountDesc.virtualRoot = "/project";
        mountDesc.physicalRoot = project->contentRoot;
        mountDesc.priority = 100;
        DUCT_TRY(runtimeState->vfs.Mount(mountDesc), "Failed to mount project content root");
    }

    DUCT_TRY(completeApplicationGate());

    DUCT_TRY(beginApplicationGate(InitializeRuntimeServicesGate()));
    DUCT_TRY(runtimeState->jobSystem.Initialize(jobs::JobSystemDesc{}),
             "Failed to initialize JobSystem");
    runtimeState->materialTextureReader = MakeMaterialTextureReader(runtimeState->jobSystem);
    runtimeState->resourceRegistry = std::make_unique<resource::Registry>(runtimeState->vfs);
    runtimeState->worlds.simulateMainWorld = desc.simulateMainWorld;
    DUCT_TRY(runtimeState->worlds.mainWorld.Initialize(), "Application world initialization");

    DUCT_TRY(completeApplicationGate());

    std::optional<RenderPathRuntimeContract> renderPathRuntime;

    DUCT_TRY(beginApplicationGate(CreateGpuRuntimeGate()));
    if (rhiDevice) {
        // The provider borrows the Application-owned device; GpuRuntime is destroyed before
        // rhiDevice_ (explicit shutdown and member order). It runs on the render owner thread
        // from the pipeline's frame boundary. An unsupported backend budget keeps its diagnostic
        // and pressure Normal instead of fabricating heap data.
        const gpu_runtime::CreateDesc gpuRuntimeDesc{
            .device = rhiDevice.get(),
            .debugName = "application_gpu_runtime",
            .budgetProvider = [device = rhiDevice.get()] { return device->CaptureMemoryBudget(); },
        };
        DUCT_TRY_ASSIGN(auto createdRuntime, gpu_runtime::Runtime::Create(gpuRuntimeDesc),
                        "Failed to create GpuRuntime");
        runtimeState->gpuRuntime =
            std::make_unique<gpu_runtime::Runtime>(std::move(createdRuntime));

        DUCT_TRY(completeApplicationGate());

        EngineContext context{
            .applicationControl = nullptr,
            .platform = &plat,
            .window = &window,
            .primaryWindowId = window.Id(),
            .windowTitle = config.window.title,
            .rhiDevice = rhiDevice.get(),
            .primaryPresentationTarget = primaryPresentationTarget,
            .vfs = &runtimeState->vfs,
            .assetRegistry = &runtimeState->assetRegistry,
            .resourceRegistry = runtimeState->resourceRegistry.get(),
            .project = project ? &*project : nullptr,
            .world = &runtimeState->worlds.mainWorld.world,
            .sceneWorld = &runtimeState->worlds.mainWorld.sceneWorld,
            .computeWorldTransforms = &runtimeState->worlds.mainWorld.computeWorldTransforms,
            .cameraSystem = &runtimeState->worlds.mainWorld.cameraSystem,
            .gpuRuntime = runtimeState->gpuRuntime.get(),
            .jobSystem = &runtimeState->jobSystem,
            .materialTextureReader = runtimeState->materialTextureReader.get(),
        };

        if (desc.prepareMainScene) {
            DUCT_TRY(desc.prepareMainScene(context, config),
                     "Preparing the application main scene");
        }

        if (desc.startupTransaction != nullptr) {
            auto appSegmentComplete =
                desc.startupTransaction->ValidateGateSegmentCompleted(CreateStartupGates());
            if (appSegmentComplete.IsErr()) {
                return Result<Application>::Err(std::move(appSegmentComplete).TakeError());
            }
        }

        std::optional<StartupGateWriter> renderPathStartupGates;
        if (desc.startupTransaction != nullptr) {
            auto writer = desc.startupTransaction->CreateGateWriter(desc.startupRenderPathGates);
            if (writer.IsErr()) {
                return Result<Application>::Err(std::move(writer).TakeError());
            }
            renderPathStartupGates.emplace(std::move(writer).Unwrap());
        }

        auto pathResult = ResolveRenderPath(
            desc.renderPathFactory, config.rendering.mode,
            RenderPathCreateContext{.engine = context,
                                    .shaderDirectory = shaderDir,
                                    .startupGates = std::move(renderPathStartupGates),
                                    .rendering = config.rendering});
        if (pathResult.IsErr()) {
            DUCT_LOG_ERROR(kLogCategory, "Render path creation failed: %s",
                           std::string(pathResult.GetError().Message()).c_str());
            return duct::PropagateError(std::move(pathResult).TakeError(),
                                        "Failed to create render path");
        }
        renderPathRuntime = std::move(pathResult).Unwrap();
        if (desc.startupTransaction != nullptr) {
            auto exhausted =
                desc.startupTransaction->ValidateGateSegmentCompleted(desc.startupRenderPathGates);
            if (exhausted.IsErr()) {
                return Result<Application>::Err(std::move(exhausted).TakeError());
            }
        }
        DUCT_LOG_INFO(kLogCategory, "Render path '%s' created",
                      std::string(renderPathRuntime->Path().Name()).c_str());
    }

    std::optional<StartupGateWriter> startupHandoffWriter;
    if (desc.startupTransaction != nullptr) {
        const std::array handoffSegment{StartupHandoffGate()};
        auto writer = desc.startupTransaction->CreateGateWriter(handoffSegment);
        if (writer.IsErr()) {
            return Result<Application>::Err(std::move(writer).TakeError());
        }
        startupHandoffWriter.emplace(std::move(writer).Unwrap());
        auto begin = startupHandoffWriter->BeginGate(StartupHandoffGate().id,
                                                     "Waiting for a stable primary presentation");
        if (begin.IsErr()) {
            return Result<Application>::Err(std::move(begin).TakeError());
        }
    }

    auto impl = std::make_unique<Impl>(std::move(config), std::move(plat), std::move(window),
                                       std::move(project), std::move(rhiDevice),
                                       primaryPresentationTarget, std::move(runtimeState),
                                       std::move(renderPathRuntime), desc.startupTransaction,
                                       std::move(startupHandoffWriter), desc.initialFramePolicy);

    DUCT_LOG_INFO(kLogCategory, "Application created successfully");
    impl->gpuFrameTimer_ = std::move(gpuFrameTimer);
    impl->pipelineCacheFile_ = std::move(pipelineCacheFile);
    profiler::RegisterThread(0);
    auto recorder = profiler::Recorder::Create(platform::ReadMonotonicTimeNs,
                                               impl->runtimeState_->jobSystem.WorkerCount());
    if (recorder.IsOk())
        impl->cpuScopeRecorder_ = std::move(recorder).Unwrap();
    else
        DUCT_LOG_ERROR_OBJECT(kLogCategory, recorder.GetError());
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
    impl_->runtimeState_->materialTextureReader->Stop();

    // Shutdown order: reverse of init
    // 1. Wait for GPU work, then destroy resources that borrow the RHI device.
    //    A backend terminal guarantees native loss or completed GPU drain. FrameLifecycle
    //    DeviceLost is a CPU tracking terminal and does not prove the GPU is gone.
    if (impl_->rhiDevice_) {
        if (!impl_->rhiDevice_->IsDeviceLost()) {
            impl_->rhiDevice_->WaitIdle();
        }
        auto context = impl_->BuildEngineContext();
        impl_->gpuFrameTimer_.reset();
        if (impl_->renderPathRuntime_) {
            impl_->renderPathRuntime_->Path().Shutdown(RenderPathShutdownContext{
                context,
                impl_->renderPathShutdownDisposition_,
            });
            impl_->renderPathRuntime_.reset();
        }

        // Terminal runtime record: the last GPU-runtime user has stopped, so collect once more
        // before the runtime is destroyed. Re-read lost after WaitIdle: the wait itself may be
        // the first observation. Device loss makes retirement progress unobtainable; capture the
        // abandoned records instead of forcing another collection. Counts are recorded, not
        // required to reach zero.
        const bool deviceLost = impl_->rhiDevice_->IsDeviceLost();
        std::optional<gpu_runtime::LedgerSnapshot> finalLedger;
        if (auto* gpuRuntime = impl_->runtimeState_->gpuRuntime.get(); gpuRuntime != nullptr) {
            if (!deviceLost) {
                gpuRuntime->CollectRetired();
            }
            finalLedger = gpuRuntime->CaptureLedgerSnapshot();
        }
        impl_->runtimeState_->gpuRuntime.reset();

        std::string_view primaryRetirement = "no primary presentation target";
        if (impl_->primaryPresentationTarget_.IsValid()) {
            auto retirement =
                impl_->rhiDevice_->ReleasePresentationTarget(impl_->primaryPresentationTarget_);
            if (retirement.IsErr()) {
                primaryRetirement = "release failed";
                DUCT_LOG_ERROR(kLogCategory, "Primary presentation target release failed: %s",
                               std::string(retirement.GetError().Message()).c_str());
            } else {
                const auto ticket = retirement.Unwrap();
                auto serviced = impl_->rhiDevice_->ServicePresentationRetirements(
                    rhi::PresentationRetirementServiceMode::AllowPresentQueueDrain);
                if (serviced.IsErr()) {
                    primaryRetirement = "retirement service failed";
                    DUCT_LOG_ERROR(kLogCategory,
                                   "Primary presentation retirement service failed: %s",
                                   std::string(serviced.GetError().Message()).c_str());
                } else {
                    auto retired = impl_->rhiDevice_->IsPresentationTargetRetired(ticket);
                    if (retired.IsErr()) {
                        primaryRetirement = "retirement check failed";
                        DUCT_LOG_ERROR(kLogCategory,
                                       "Primary presentation target retirement incomplete: %s",
                                       std::string(retired.GetError().Message()).c_str());
                    } else if (!retired.Unwrap()) {
                        primaryRetirement = "retirement incomplete";
                        DUCT_LOG_ERROR(kLogCategory,
                                       "Primary presentation target retirement incomplete: %s",
                                       "retirement service returned before the target was retired");
                    } else {
                        primaryRetirement = "retired";
                    }
                }
            }
            impl_->primaryPresentationTarget_.Reset();
        }

        // One terminal record covering the ledger snapshot and the primary presentation
        // retirement result. Floating presentation retirement is serviced by the owning render
        // path during its Shutdown. A lost device keeps an explicit Error result (not success,
        // not Fatal, no recovery).
        const log::Level terminalLevel = deviceLost ? log::Level::Error : log::Level::Info;
        if (finalLedger.has_value()) {
            const auto& ledger = *finalLedger;
            log::WriteAt(terminalLevel, kLogCategory, __FILE__, __LINE__,
                         "GPU runtime closed (%s): allocations live=%u retiring=%u (%llu "
                         "allocation-record bytes, %llu committed RHI mirror bytes), staging "
                         "records=%u/%u (%llu in-flight bytes), upload tickets=%u, readback "
                         "tickets=%u (%llu in-flight bytes), descriptors live=%u retired=%u; "
                         "primary presentation retirement: %.*s",
                         deviceLost ? "device lost, records abandoned" : "healthy",
                         ledger.runtimeAllocationLiveCount, ledger.runtimeAllocationRetiringCount,
                         static_cast<unsigned long long>(ledger.liveRuntimeAllocationBytes),
                         static_cast<unsigned long long>(ledger.committedRhiMirrorBytes),
                         ledger.stagingRingRecordCount, ledger.stagingRingRecordCapacity,
                         static_cast<unsigned long long>(ledger.stagingRingInFlightBytes),
                         ledger.uploadTicketCount, ledger.readbackTicketCount,
                         static_cast<unsigned long long>(ledger.readbackQueueInFlightBytes),
                         ledger.descriptorLiveCount, ledger.descriptorRetiredCount,
                         static_cast<int>(primaryRetirement.size()), primaryRetirement.data());
        } else {
            log::WriteAt(terminalLevel, kLogCategory, __FILE__, __LINE__,
                         "No GPU runtime was live at shutdown (%s); primary presentation "
                         "retirement: %.*s",
                         deviceLost ? "device lost" : "healthy",
                         static_cast<int>(primaryRetirement.size()), primaryRetirement.data());
        }

        if (impl_->pipelineCacheFile_ && impl_->publishPipelineCache_ &&
            !impl_->rhiDevice_->IsDeviceLost() && primaryRetirement == "retired")
            FinishPipelineDiskCache(*impl_->rhiDevice_, *impl_->pipelineCacheFile_);
        impl_->rhiDevice_.reset();
        DUCT_LOG_INFO(kLogCategory, "RHI device shut down");
    }

    // Shut down JobSystem unconditionally: it is initialized before the RHI block,
    // so it must be shut down after the render path (and any CullingSystem) is gone.
    impl_->runtimeState_->materialTextureReader.reset();
    auto jobShutdownResult = impl_->runtimeState_->jobSystem.Shutdown();
    if (jobShutdownResult.IsErr()) {
        DUCT_LOG_ERROR(kLogCategory, "JobSystem shutdown reported error: %s",
                       std::string(jobShutdownResult.GetError().Message()).c_str());
    }

    // 2. Window + Platform destroyed via unique_ptr members
    //    (Platform destructor calls SDL_Quit)

    impl_->cpuScopeRecorder_.reset();
    profiler::UnregisterThread();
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
    impl_->publishPipelineCache_ = false;
    auto runResult = game_loop::Run(*this);
    if (runResult.IsErr()) {
        // Preserve the original frame error before render-path/resource teardown can fail.
        DUCT_LOG_ERROR_OBJECT(kLogCategory, runResult.GetError());
        const auto flushed = log::Flush();
        if (flushed.IsErr()) {
            DUCT_LOG_ERROR_OBJECT(kLogCategory, flushed.GetError());
        }
    }
    if (runResult.IsOk()) {
        impl_->renderPathShutdownDisposition_ = RenderPathShutdownDisposition::NormalExit;
        impl_->publishPipelineCache_ =
            !impl_->startupTransaction_ ||
            impl_->startupTransaction_->State() == StartupTransactionState::Ready;
    } else if (impl_->startupHandoff_.has_value()) {
        impl_->renderPathShutdownDisposition_ = RenderPathShutdownDisposition::StartupFailed;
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
