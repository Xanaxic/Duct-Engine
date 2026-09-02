#include "application.h"
#include "app_scene_render_path_adapter.h"
#include "create_render_path.h"
#include "engine/application/internal/application_internal.h"
#include "engine/application/rendering_backend_selection.h"
#include "engine/application/startup_gates.h"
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
                        std::unique_ptr<rhi::RHIDevice> rhiDevice,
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
      startupHandoffWriter_(std::move(startupHandoffWriter)) {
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
        .input = &input_,
        .rhiDevice = rhiDevice_.get(),
        .primaryPresentationTarget = primaryPresentationTarget_,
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

[[nodiscard]] auto ToRhiValidationPolicy(config::RenderingValidationPolicy policy) noexcept
    -> rhi::RHIValidationPolicy {
    switch (policy) {
    case config::RenderingValidationPolicy::Disabled:
        return rhi::RHIValidationPolicy::Disabled;
    case config::RenderingValidationPolicy::Optional:
        return rhi::RHIValidationPolicy::Optional;
    case config::RenderingValidationPolicy::Required:
        return rhi::RHIValidationPolicy::Required;
    }
    return rhi::RHIValidationPolicy::Disabled;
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

    auto registerEditorBoxMeshResult = assetRegistry.RegisterAsset(
        scene_renderer::kEditorBoxMeshAssetId, scene_renderer::kEditorBoxMeshVfsPath,
        resource::ResourceTraits<resource::MeshResource>::GetTypeHash());
    if (registerEditorBoxMeshResult.IsErr()) {
        return duct::PropagateError(std::move(registerEditorBoxMeshResult).TakeError(),
                                    "Failed to register editor box mesh builtin asset");
    }

    auto registerEditorBoxMaterialResult = assetRegistry.RegisterAsset(
        scene_renderer::kEditorBoxMaterialAssetId, scene_renderer::kEditorBoxMaterialVfsPath,
        resource::ResourceTraits<resource::MaterialResource>::GetTypeHash());
    if (registerEditorBoxMaterialResult.IsErr()) {
        return duct::PropagateError(std::move(registerEditorBoxMaterialResult).TakeError(),
                                    "Failed to register editor box material builtin asset");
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

auto CreateRenderPath(std::string_view mode, RenderPathCreateContext context)
    -> Result<RenderPathRuntimeContract> {
    if (mode == "scene") {
        auto result =
            AppSceneRenderPathAdapter::Create(context.engine, std::string(context.shaderDirectory));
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
        auto writer = desc.startupTransaction->CreateGateWriter(ApplicationCreateStartupGates());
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

    auto projectGate = beginApplicationGate(ApplicationLoadProjectSnapshotGate());
    if (projectGate.IsErr()) {
        return Result<Application>::Err(std::move(projectGate).TakeError());
    }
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

    auto projectComplete = completeApplicationGate();
    if (projectComplete.IsErr()) {
        return Result<Application>::Err(std::move(projectComplete).TakeError());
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

    auto configGate = beginApplicationGate(ApplicationLoadEngineConfigGate());
    if (configGate.IsErr()) {
        return Result<Application>::Err(std::move(configGate).TakeError());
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

    auto configComplete = completeApplicationGate();
    if (configComplete.IsErr()) {
        return Result<Application>::Err(std::move(configComplete).TakeError());
    }

    auto resourcesGate = beginApplicationGate(ApplicationResolveEngineResourcesGate());
    if (resourcesGate.IsErr()) {
        return Result<Application>::Err(std::move(resourcesGate).TakeError());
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

    // Resolve shader directory while the product resource-resolution gate is active.
    std::string shaderDir = config.rendering.shaderDir;
    if (shaderDir.empty() || shaderDir == "shaders") {
        shaderDir = DUCT_SHADER_DIR;
    }

    auto resourcesComplete = completeApplicationGate();
    if (resourcesComplete.IsErr()) {
        return Result<Application>::Err(std::move(resourcesComplete).TakeError());
    }

    // 2. Init profiler (no-op if disabled at compile time)
    auto profilerGate = beginApplicationGate(ApplicationInitializeProfilerGate());
    if (profilerGate.IsErr()) {
        return Result<Application>::Err(std::move(profilerGate).TakeError());
    }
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
        auto profilerComplete = completeApplicationGate();
        if (profilerComplete.IsErr()) {
            return Result<Application>::Err(std::move(profilerComplete).TakeError());
        }
    }

    // 3. Create Platform
    auto platformGate = beginApplicationGate(ApplicationInitializePlatformGate());
    if (platformGate.IsErr()) {
        return Result<Application>::Err(std::move(platformGate).TakeError());
    }
    auto platformResult = platform::Platform::Create(platform::PlatformInitDesc{
        .appName = config.window.title.c_str(),
        .windowSystemPreference = desc.windowSystemPreference,
        .pointerRouting = desc.pointerRoutingPolicy,
    });
    if (platformResult.IsErr()) {
        return Result<Application>::Err(std::move(platformResult).TakeError().Code(),
                                        "Failed to create platform",
                                        duct::ErrorSubsystem::Application);
    }
    auto plat = std::move(platformResult).Unwrap();

    auto platformComplete = completeApplicationGate();
    if (platformComplete.IsErr()) {
        return Result<Application>::Err(std::move(platformComplete).TakeError());
    }

    // 4. Create Window
    auto windowGate = beginApplicationGate(ApplicationCreateWorkspaceWindowGate());
    if (windowGate.IsErr()) {
        return Result<Application>::Err(std::move(windowGate).TakeError());
    }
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
        .initialVisibility =
            desc.initialFramePolicy == ApplicationInitialFramePolicy::ShowAfterFirstPresentedFrame
                ? platform::WindowInitialVisibility::Deferred
                : platform::WindowInitialVisibility::Visible,
    });
    if (windowResult.IsErr()) {
        return duct::PropagateError(std::move(windowResult).TakeError(),
                                    "Failed to create application window");
    }
    auto window = std::move(windowResult).Unwrap();

    auto windowComplete = completeApplicationGate();
    if (windowComplete.IsErr()) {
        return Result<Application>::Err(std::move(windowComplete).TakeError());
    }

    // 5. Create RHI Device (if rendering enabled)
    auto rhiGate = beginApplicationGate(ApplicationCreateRhiDeviceGate());
    if (rhiGate.IsErr()) {
        return Result<Application>::Err(std::move(rhiGate).TakeError());
    }
    std::unique_ptr<rhi::RHIDevice> rhiDevice;
    rhi::PresentationTargetHandle primaryPresentationTarget{};
    if (desc.enableRendering) {
        rhi::RHIConfig rhiConfig{
            .validationPolicy = ToRhiValidationPolicy(config.rendering.validationPolicy),
            .enableDebugLabels = config.rendering.validationPolicy !=
                                 ::duct::config::RenderingValidationPolicy::Disabled,
            .maxFramesInFlight = 2,
            .preferredPresentMode = ToRhiPresentMode(config.rendering.vsync),
            .preferredBackend = backendSelection.rhiBackend,
            .requireSwapchainTransferSrc = desc.requireSwapchainTransferSource,
        };

        auto deviceResult = rhi::CreateRHIDevice(rhiConfig, window);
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
            auto primaryTargetInfo =
                rhiDevice->GetPresentationTargetInfo(primaryPresentationTarget);
            if (primaryTargetInfo.IsErr()) {
                return duct::PropagateError(std::move(primaryTargetInfo).TakeError(),
                                            "Failed to query primary presentation target");
            }
            if (primaryTargetInfo.Unwrap().windowId != window.Id()) {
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
        } else {
            DUCT_LOG_ERROR(kLogCategory, "RHI device creation failed: %s",
                           std::string(deviceResult.GetError().Message()).c_str());
            return duct::PropagateError(std::move(deviceResult).TakeError(),
                                        "Failed to create RHI device");
        }
    }

    auto rhiComplete = completeApplicationGate();
    if (rhiComplete.IsErr()) {
        return Result<Application>::Err(std::move(rhiComplete).TakeError());
    }

    auto runtimeState = std::make_unique<ApplicationRuntimeState>();

    auto engineMountGate = beginApplicationGate(ApplicationMountEngineResourcesGate());
    if (engineMountGate.IsErr()) {
        return Result<Application>::Err(std::move(engineMountGate).TakeError());
    }
    if (engineResourceRoot.has_value()) {
        auto engineMountResult = MountEngineResourcesAndRegisterBuiltinAssets(
            runtimeState->assetRegistry, runtimeState->vfs, *engineResourceRoot);
        if (engineMountResult.IsErr()) {
            return Result<Application>::Err(std::move(engineMountResult).TakeError());
        }
    }

    auto engineMountComplete = completeApplicationGate();
    if (engineMountComplete.IsErr()) {
        return Result<Application>::Err(std::move(engineMountComplete).TakeError());
    }

    auto projectMountGate = beginApplicationGate(ApplicationMountProjectContentGate());
    if (projectMountGate.IsErr()) {
        return Result<Application>::Err(std::move(projectMountGate).TakeError());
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

    auto projectMountComplete = completeApplicationGate();
    if (projectMountComplete.IsErr()) {
        return Result<Application>::Err(std::move(projectMountComplete).TakeError());
    }

    auto runtimeServicesGate = beginApplicationGate(ApplicationInitializeRuntimeServicesGate());
    if (runtimeServicesGate.IsErr()) {
        return Result<Application>::Err(std::move(runtimeServicesGate).TakeError());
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

    auto runtimeServicesComplete = completeApplicationGate();
    if (runtimeServicesComplete.IsErr()) {
        return Result<Application>::Err(std::move(runtimeServicesComplete).TakeError());
    }

    std::optional<RenderPathRuntimeContract> renderPathRuntime;

    auto gpuRuntimeGate = beginApplicationGate(ApplicationCreateGpuRuntimeGate());
    if (gpuRuntimeGate.IsErr()) {
        return Result<Application>::Err(std::move(gpuRuntimeGate).TakeError());
    }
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

        auto gpuRuntimeComplete = completeApplicationGate();
        if (gpuRuntimeComplete.IsErr()) {
            return Result<Application>::Err(std::move(gpuRuntimeComplete).TakeError());
        }

        EngineContext context{
            .applicationControl = nullptr,
            .platform = &plat,
            .window = &window,
            .primaryWindowId = window.Id(),
            .rhiDevice = rhiDevice.get(),
            .primaryPresentationTarget = primaryPresentationTarget,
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

        if (desc.startupTransaction != nullptr) {
            auto appSegmentComplete = desc.startupTransaction->ValidateGateSegmentCompleted(
                ApplicationCreateStartupGates());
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
                                    .startupGates = std::move(renderPathStartupGates)});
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
        const std::array handoffSegment{ApplicationStartupHandoffGate()};
        auto writer = desc.startupTransaction->CreateGateWriter(handoffSegment);
        if (writer.IsErr()) {
            return Result<Application>::Err(std::move(writer).TakeError());
        }
        startupHandoffWriter.emplace(std::move(writer).Unwrap());
        auto begin = startupHandoffWriter->BeginGate(ApplicationStartupHandoffGate().id,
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
        if (impl_->primaryPresentationTarget_.IsValid()) {
            auto retirement =
                impl_->rhiDevice_->ReleasePresentationTarget(impl_->primaryPresentationTarget_);
            if (retirement.IsErr()) {
                DUCT_LOG_ERROR(kLogCategory, "Primary presentation target release failed: %s",
                               std::string(retirement.GetError().Message()).c_str());
            } else {
                const auto ticket = retirement.Unwrap();
                auto serviced = impl_->rhiDevice_->ServicePresentationTargetRetirements(
                    rhi::PresentationRetirementServiceMode::AllowPresentQueueDrain);
                if (serviced.IsErr()) {
                    DUCT_LOG_ERROR(kLogCategory,
                                   "Primary presentation retirement service failed: %s",
                                   std::string(serviced.GetError().Message()).c_str());
                } else {
                    auto retired = impl_->rhiDevice_->IsPresentationTargetRetired(ticket);
                    if (retired.IsErr() || !retired.Unwrap()) {
                        const std::string diagnostic =
                            retired.IsErr()
                                ? std::string(retired.GetError().Message())
                                : "retirement service returned before the target was retired";
                        DUCT_LOG_ERROR(kLogCategory,
                                       "Primary presentation target retirement incomplete: %s",
                                       diagnostic.c_str());
                    }
                }
            }
            impl_->primaryPresentationTarget_.Reset();
        }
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
