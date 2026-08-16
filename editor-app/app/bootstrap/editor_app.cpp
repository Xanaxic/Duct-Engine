#include "editor_app.h"
#include "editor_app_internal.h"

#include "editor-app/app/bootstrap/editor_settings_session.h"
#include "editor-app/app/bootstrap/editor_startup_gates.h"
#include "editor-app/app/manager/project_manager_render_path.h"
#include "editor-app/app/render/editor_render_path.h"
#include "editor-app/app/render/editor_ui_scale_policy.h"
#include "engine/application/application.h"
#include "engine/application/engine_context.h"
#include "engine/application/engine_resources.h"
#include "engine/application/render_path.h"
#include "engine/core/config/engine_config.h"
#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/core/log/log.h"
#include "engine/platform/window_chrome.h"

#include <memory>
#include <string>
#include <utility>

namespace duct::editor {

namespace {

[[nodiscard]] auto ValidateWorkspaceLaunchOrigin(ProjectManagerWorkspaceLaunchOrigin origin)
    -> Result<void> {
    switch (origin) {
    case ProjectManagerWorkspaceLaunchOrigin::RecentProjectOpen:
    case ProjectManagerWorkspaceLaunchOrigin::ProjectCreation:
        return Result<void>::Ok();
    }
    return Result<void>::Err(ErrorCode::InvalidData,
                             "Project Manager workspace launch origin is invalid",
                             ErrorSubsystem::Editor);
}

} // namespace

auto ValidateProjectManagerWorkspaceLaunchRequest(
    const ProjectManagerWorkspaceLaunchRequest& request) -> Result<void> {
    if (request.projectId.IsNull()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Project Manager workspace launch requires ProjectId",
                                 ErrorSubsystem::Editor);
    }
    if (request.canonicalProjectPath.empty()) {
        return Result<void>::Err(ErrorCode::InvalidPath,
                                 "Project Manager workspace launch path is empty",
                                 ErrorSubsystem::Editor);
    }
    return ValidateWorkspaceLaunchOrigin(request.origin);
}

auto ValidateProjectManagerWorkspaceLaunchRecovery(
    const ProjectManagerWorkspaceLaunchRecovery& recovery) -> Result<void> {
    if (recovery.projectId.IsNull()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Project Manager workspace recovery requires ProjectId",
                                 ErrorSubsystem::Editor);
    }
    return ValidateWorkspaceLaunchOrigin(recovery.origin);
}

auto ProjectManagerLaunchRequestSink::ValidateWorkspaceRequestAvailability() const -> Result<void> {
    if (requestedWorkspace_.has_value()) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "Project Manager workspace launch was already requested",
                                 ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

auto ProjectManagerLaunchRequestSink::RequestWorkspace(ProjectManagerWorkspaceLaunchRequest request)
    -> Result<void> {
    auto valid = ValidateProjectManagerWorkspaceLaunchRequest(request);
    if (valid.IsErr()) {
        return valid;
    }
    auto available = ValidateWorkspaceRequestAvailability();
    if (available.IsErr()) {
        return available;
    }
    requestedWorkspace_ = std::move(request);
    return Result<void>::Ok();
}

auto ProjectManagerLaunchRequestSink::RequestWorkspace(std::filesystem::path projectPath)
    -> Result<void> {
    if (projectPath.empty()) {
        return Result<void>::Err(ErrorCode::InvalidPath,
                                 "Project Manager workspace launch path is empty",
                                 ErrorSubsystem::Editor);
    }
    auto available = ValidateWorkspaceRequestAvailability();
    if (available.IsErr()) {
        return available;
    }
    requestedWorkspace_ = ProjectManagerOpenWorkspace{.projectPath = std::move(projectPath)};
    return Result<void>::Ok();
}

auto ProjectManagerLaunchRequestSink::TakeRunResult() -> ProjectManagerRunResult {
    if (!requestedWorkspace_.has_value()) {
        return ProjectManagerUserExit{};
    }
    auto request = std::move(*requestedWorkspace_);
    requestedWorkspace_.reset();
    return std::visit(
        [](auto&& value) -> ProjectManagerRunResult {
            return ProjectManagerRunResult{std::forward<decltype(value)>(value)};
        },
        std::move(request));
}

auto ResolveEditorProductResourceRoot(std::optional<std::filesystem::path> explicitRoot,
                                      std::filesystem::path productConfigPath)
    -> Result<std::filesystem::path> {
    config::EngineConfig productConfig;
    if (!explicitRoot.has_value()) {
        auto configResult = config::LoadEngineConfig(productConfigPath);
        if (configResult.IsErr()) {
            return duct::PropagateError(std::move(configResult).TakeError(),
                                        "Editor product engine resource config");
        }
        productConfig = std::move(configResult).Unwrap();
    }

    app::ApplicationDesc resourceDesc;
    resourceDesc.engineResourceRoot = std::move(explicitRoot);
    return app::ResolveEngineResourceRoot(resourceDesc, productConfig, productConfigPath);
}

namespace {
constexpr log::Category kLogCategory{"EditorApp"};

[[nodiscard]] auto DefaultEditorWindowChromeMode() noexcept -> platform::WindowChromeMode {
#if defined(DUCT_PLATFORM_WINDOWS)
    return platform::WindowChromeMode::CustomEditorChrome;
#else
    return platform::WindowChromeMode::NativeDecorated;
#endif
}

[[nodiscard]] auto DefaultProjectManagerWindowChromeMode() noexcept -> platform::WindowChromeMode {
#if defined(DUCT_PLATFORM_WINDOWS) || defined(DUCT_PLATFORM_LINUX)
    return platform::WindowChromeMode::CustomEditorChrome;
#else
    return platform::WindowChromeMode::NativeDecorated;
#endif
}

[[nodiscard]] auto DefaultProjectManagerWindowSystemPreference() noexcept
    -> platform::WindowSystemPreference {
#if defined(DUCT_PLATFORM_LINUX)
    return platform::WindowSystemPreference::PreferWayland;
#else
    return platform::WindowSystemPreference::Automatic;
#endif
}
} // namespace

auto detail::ResolveSuccessfulEditorRunOutcome(
    const std::shared_ptr<app::StartupTransaction>& startupTransaction)
    -> Result<EditorWorkspaceRunOutcome> {
    if (startupTransaction == nullptr) {
        return Result<EditorWorkspaceRunOutcome>::Ok(EditorWorkspaceUserExit{});
    }

    switch (startupTransaction->State()) {
    case app::StartupTransactionState::Ready:
    case app::StartupTransactionState::Aborted:
        return Result<EditorWorkspaceRunOutcome>::Ok(EditorWorkspaceUserExit{});
    case app::StartupTransactionState::Planned:
        if (startupTransaction->PendingAbortReason().has_value()) {
            return Result<EditorWorkspaceRunOutcome>::Ok(EditorWorkspaceUserExit{});
        }
        return Result<EditorWorkspaceRunOutcome>::Err(
            ErrorCode::InvalidState,
            "Editor application returned success while startup was still Planned",
            ErrorSubsystem::Editor);
    case app::StartupTransactionState::Running:
        if (startupTransaction->PendingAbortReason().has_value()) {
            return Result<EditorWorkspaceRunOutcome>::Ok(EditorWorkspaceUserExit{});
        }
        return Result<EditorWorkspaceRunOutcome>::Err(
            ErrorCode::InvalidState,
            "Editor application returned success while startup was still Running",
            ErrorSubsystem::Editor);
    case app::StartupTransactionState::Failed:
        return Result<EditorWorkspaceRunOutcome>::Err(
            ErrorCode::InvalidState, "Editor application returned success after startup had Failed",
            ErrorSubsystem::Editor);
    }

    return Result<EditorWorkspaceRunOutcome>::Err(
        ErrorCode::InvalidData, "Editor application returned an unknown startup transaction state",
        ErrorSubsystem::Editor);
}

auto RunEditor(const EditorLaunchDesc& launchDesc) -> duct::Result<EditorWorkspaceRunOutcome> {
    if (launchDesc.settings == nullptr) {
        return Result<EditorWorkspaceRunOutcome>::Err(
            ErrorCode::InvalidData, "Editor launch requires the bootstrap settings session",
            ErrorSubsystem::Editor);
    }
    app::ApplicationDesc desc;
    desc.projectPath = launchDesc.projectPath;
    desc.expectedProjectId = launchDesc.expectedProjectId;
    desc.engineResourceRoot = launchDesc.engineResourceRoot;
    desc.renderPathRequiresEngineResources = true;
    desc.windowChromeMode = DefaultEditorWindowChromeMode();
    desc.pointerRoutingPolicy = platform::PointerRoutingPolicy::CrossWindowDrag;
    DUCT_TRY_ASSIGN(desc.windowSizeConstraints,
                    ResolveEditorWindowSizeConstraints(launchDesc.settings->Settings().uiScale));
#if defined(DUCT_PLATFORM_WINDOWS)
    desc.initialFramePolicy = launchDesc.startupTransaction != nullptr
                                  ? app::ApplicationInitialFramePolicy::ShowAfterFirstPresentedFrame
                                  : app::ApplicationInitialFramePolicy::Immediate;
#else
    desc.initialFramePolicy = app::ApplicationInitialFramePolicy::Immediate;
#endif
    desc.startupTransaction = launchDesc.startupTransaction;
    desc.startupRenderPathGates = launchDesc.startupTransaction != nullptr
                                      ? EditorRenderPathStartupGates()
                                      : std::span<const app::StartupGateSpec>{};
    desc.renderPathFactory =
        [consoleVisualReview = launchDesc.consoleVisualReview,
         sceneVisualReview = launchDesc.sceneVisualReview,
         assetBrowserVisualReview = launchDesc.assetBrowserVisualReview,
         settings = launchDesc.settings](
            app::RenderPathCreateContext context) -> Result<app::RenderPathRuntimeContract> {
        auto pathResult = EditorRenderPath::Create(
            std::move(context), {.consoleVisualReview = consoleVisualReview,
                                 .sceneVisualReview = sceneVisualReview,
                                 .assetBrowserVisualReview = assetBrowserVisualReview,
                                 .settings = settings});
        if (pathResult.IsErr()) {
            return Result<app::RenderPathRuntimeContract>::Err(std::move(pathResult).TakeError());
        }
        return app::RenderPathRuntimeContract::CreateManagedPhysicalized(
            std::move(pathResult).Unwrap());
    };

    DUCT_LOG_INFO(kLogCategory, "Creating editor application");

    auto appResult = app::Application::Create(desc);
    if (appResult.IsErr()) {
        if (launchDesc.startupTransaction != nullptr &&
            appResult.GetError().Code() == ErrorCode::OperationCancelled &&
            launchDesc.startupTransaction->PendingAbortReason().has_value()) {
            return Result<EditorWorkspaceRunOutcome>::Ok(EditorWorkspaceUserExit{});
        }
        if (launchDesc.startupTransaction != nullptr) {
            auto activeGate = launchDesc.startupTransaction->ActiveGateId();
            if (activeGate.has_value()) {
                return Result<EditorWorkspaceRunOutcome>::Ok(EditorWorkspaceStartupFailed{
                    .gateId = std::move(*activeGate),
                    .failure = std::move(appResult).TakeError(),
                });
            }
        }
        return Result<EditorWorkspaceRunOutcome>::Err(std::move(appResult).TakeError());
    }
    auto application = std::move(appResult).Unwrap();
    auto runResult = application.Run();
    if (runResult.IsErr()) {
        if (launchDesc.startupTransaction != nullptr &&
            runResult.GetError().Code() == ErrorCode::OperationCancelled &&
            launchDesc.startupTransaction->PendingAbortReason().has_value()) {
            return Result<EditorWorkspaceRunOutcome>::Ok(EditorWorkspaceUserExit{});
        }
        if (launchDesc.startupTransaction != nullptr) {
            auto activeGate = launchDesc.startupTransaction->ActiveGateId();
            if (activeGate.has_value()) {
                return Result<EditorWorkspaceRunOutcome>::Ok(EditorWorkspaceStartupFailed{
                    .gateId = std::move(*activeGate),
                    .failure = std::move(runResult).TakeError(),
                });
            }
        }
        return Result<EditorWorkspaceRunOutcome>::Err(std::move(runResult).TakeError());
    }
    return detail::ResolveSuccessfulEditorRunOutcome(launchDesc.startupTransaction);
}

auto RunProjectManager(const EditorProjectManagerLaunchDesc& launchDesc)
    -> duct::Result<ProjectManagerRunResult> {
    if (launchDesc.settings == nullptr) {
        return Result<ProjectManagerRunResult>::Err(
            ErrorCode::InvalidData,
            "Project Manager launch requires the bootstrap settings session",
            ErrorSubsystem::Editor);
    }
    ProjectManagerLaunchRequestSink launchRequestSink;
    {
        const platform::WindowChromeMode windowChromeMode = DefaultProjectManagerWindowChromeMode();
        app::ApplicationDesc desc;
        desc.configPath = "config/project_manager.toml";
        desc.projectPath.reset();
        desc.engineResourceRoot = launchDesc.engineResourceRoot;
        desc.renderPathRequiresEngineResources = true;
        desc.windowChromeMode = windowChromeMode;
        desc.windowSystemPreference = DefaultProjectManagerWindowSystemPreference();
        DUCT_TRY_ASSIGN(desc.windowSizeConstraints, ResolveProjectManagerWindowSizeConstraints(
                                                        launchDesc.settings->Settings().uiScale));
        desc.renderPathFactory =
            [launchDesc, &launchRequestSink, windowChromeMode](
                app::RenderPathCreateContext context) -> Result<app::RenderPathRuntimeContract> {
            ProjectManagerRenderPathDesc pathDesc{
                .startupError = launchDesc.startupError,
                .workspaceRecovery = launchDesc.workspaceRecovery,
                .visualPreview = launchDesc.visualPreview,
                .visualPreviewCaptureSync = launchDesc.visualPreviewCaptureSync,
                .visualPreviewScenario = launchDesc.visualPreviewScenario,
                .visualPreviewTarget = launchDesc.visualPreviewTarget,
                .launchRequestSink = launchDesc.visualPreview ? nullptr : &launchRequestSink,
                .windowChromeMode = windowChromeMode,
                .settings = launchDesc.settings,
            };
            auto pathResult = ProjectManagerRenderPath::Create(
                context.engine, std::string(context.shaderDirectory), std::move(pathDesc));
            if (pathResult.IsErr()) {
                return Result<app::RenderPathRuntimeContract>::Err(
                    std::move(pathResult).TakeError());
            }
            return app::RenderPathRuntimeContract::CreateManagedImported(
                std::move(pathResult).Unwrap());
        };

        DUCT_LOG_INFO(kLogCategory, "Creating project manager application");

        auto appResult = app::Application::Create(desc);
        if (appResult.IsErr()) {
            return Result<ProjectManagerRunResult>::Err(std::move(appResult).TakeError());
        }
        auto application = std::move(appResult).Unwrap();
        auto runResult = application.Run();
        if (runResult.IsErr()) {
            return Result<ProjectManagerRunResult>::Err(std::move(runResult).TakeError());
        }
    }

    return Result<ProjectManagerRunResult>::Ok(launchRequestSink.TakeRunResult());
}

} // namespace duct::editor
