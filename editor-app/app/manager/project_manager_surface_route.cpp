#include "project_manager_surface_route.h"

#include "editor-app/app/manager/project_manager/mock/project_manager_mock_catalog.h"

#include "engine/application/engine_context.h"
#include "engine/core/error/error_code.h"
#include "engine/platform/window.h"
#include "engine/platform/window_chrome.h"
#include "engine/ui/editor_framework/editor_chrome_controller.h"
#include "engine/ui/editor_surfaces/project_manager_surface.h"
#include "engine/ui/editor_surfaces/project_manager_surface_layout.h"
#include "engine/ui/editor_widgets/duct_window_chrome.h"

#include <string>
#include <utility>

namespace duct::editor {

void detail::MakeProjectManagerMaximizeClientOwned(
    platform::WindowHitTestProvider& provider) noexcept {
    for (auto& region : provider.regions) {
        if (region.region == platform::WindowHitTestRegion::MaximizeButton) {
            region.region = platform::WindowHitTestRegion::Client;
        }
    }
}

namespace {

[[nodiscard]] auto
ValidateStartupError(const std::optional<ProjectManagerStartupError>& startupError)
    -> Result<void> {
    if (startupError.has_value() && startupError->summary.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ProjectManager surface route startup error requires a summary",
                                 duct::ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

} // namespace

auto ProjectManagerSurfaceRoute::CreatePreview(
    ProjectManagerPreviewScenario scenario, std::optional<ProjectManagerStartupError> startupError)
    -> Result<ProjectManagerSurfaceRoute> {
    if (auto valid = ValidateStartupError(startupError); valid.IsErr()) {
        return Result<ProjectManagerSurfaceRoute>::Err(std::move(valid).TakeError());
    }

    ProjectManagerSurfaceRoute route;
    auto initialized = InitializeProjectManagerPreviewScenario(scenario, route.state_);
    if (initialized.IsErr()) {
        return Result<ProjectManagerSurfaceRoute>::Err(std::move(initialized).TakeError());
    }
    route.mode_ = PreviewMode{.scenario = scenario};
    route.startupError_ = std::move(startupError);
    route.state_.startupErrorOpen = route.startupError_.has_value();
    return Result<ProjectManagerSurfaceRoute>::Ok(std::move(route));
}

auto ProjectManagerSurfaceRoute::CreateFormal(
    std::filesystem::path indexPath, std::optional<ProjectManagerStartupError> startupError)
    -> Result<ProjectManagerSurfaceRoute> {
    if (auto valid = ValidateStartupError(startupError); valid.IsErr()) {
        return Result<ProjectManagerSurfaceRoute>::Err(std::move(valid).TakeError());
    }
    auto session = ProjectManagerProductSession::Create(std::move(indexPath));
    if (session.IsErr()) {
        return Result<ProjectManagerSurfaceRoute>::Err(std::move(session).TakeError());
    }

    ProjectManagerSurfaceRoute route;
    route.state_.settingsProjectLocation[0] = '\0';
    route.state_.newProjectLocation[0] = '\0';
    auto productSession = std::move(session).Unwrap();
    route.state_.operationFeedbackOpen = productSession.OperationFeedbackView().has_value();
    route.mode_ = std::move(productSession);
    route.startupError_ = std::move(startupError);
    route.state_.startupErrorOpen = route.startupError_.has_value();
    return Result<ProjectManagerSurfaceRoute>::Ok(std::move(route));
}

auto ProjectManagerSurfaceRoute::Draw(app::EngineContext& engine, dgui::DguiFrame& frame,
                                      EditorChromeController& chromeController, float chromeHeight)
    -> Result<void> {
    const auto* ui = frame.Context().Ui();
    if (ui == nullptr || ui->theme == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ProjectManager surface route requires an active theme",
                                 duct::ErrorSubsystem::Editor);
    }
    auto fontsResult = ResolveProjectManagerSurfaceFonts(*ui->theme);
    if (fontsResult.IsErr()) {
        return duct::PropagateError(std::move(fontsResult).TakeError(),
                                    "ProjectManager surface route fonts");
    }
    const auto fonts = fontsResult.Unwrap();

    if (engine.window != nullptr && chromeController.IsInitialized() &&
        chromeController.ChromeMode() == platform::WindowChromeMode::CustomEditorChrome) {
        auto logicalSize = engine.window->GetLogicalSize();
        if (logicalSize.IsErr()) {
            return duct::PropagateError(std::move(logicalSize).TakeError(),
                                        "ProjectManager surface chrome logical size");
        }
        const auto [width, height] = logicalSize.Unwrap();
        if (width == 0 || height == 0) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "ProjectManager surface chrome requires a non-zero window",
                                     duct::ErrorSubsystem::Editor);
        }
        auto maximized = engine.window->IsMaximized();
        if (maximized.IsErr()) {
            return duct::PropagateError(std::move(maximized).TakeError(),
                                        "ProjectManager surface chrome maximized state");
        }

        const auto& tokens = chromeController.LayoutTokens();
        auto strip = editor_widgets::DuctWindowChromeButtonStrip(
            editor_widgets::DuctWindowChromeButtonStripDesc{
                .logicalWidth = width,
                .titleBarHeight = tokens.titleBarHeight,
                .buttonWidth = tokens.buttonWidth,
                .isMaximized = maximized.Unwrap(),
            });
        if (strip.IsErr()) {
            return duct::PropagateError(std::move(strip).TakeError(),
                                        "ProjectManager surface chrome button strip");
        }
        auto provider = chromeController.BuildHitTestProvider(width, strip.Unwrap());
        if (provider.IsErr()) {
            return duct::PropagateError(std::move(provider).TakeError(),
                                        "ProjectManager surface chrome hit testing");
        }
        auto hitTestProvider = std::move(provider).Unwrap();
        // HTMAXBUTTON lets Windows draw native caption visuals over this product-owned DGUI
        // button. Keep the region client-owned so one chrome owner controls both look and click.
        detail::MakeProjectManagerMaximizeClientOwned(hitTestProvider);
        auto submitted =
            chromeController.SubmitHitTestProvider(*engine.window, std::move(hitTestProvider));
        if (submitted.IsErr()) {
            return submitted;
        }

        auto chrome = DrawProjectManagerChrome(
            frame, fonts,
            ProjectManagerChromeDesc{.height = chromeHeight, .maximized = maximized.Unwrap()});
        if (chrome.IsErr()) {
            return Result<void>::Err(std::move(chrome).TakeError());
        }
        const auto actions = chrome.Unwrap();
        Result<void> chromeAction = Result<void>::Ok();
        if (actions.minimize) {
            chromeAction = chromeController.Minimize(*engine.window);
        } else if (actions.maximizeOrRestore) {
            chromeAction = chromeController.MaximizeOrRestore(*engine.window);
        } else if (actions.close) {
            chromeAction = chromeController.RequestClose(*engine.window);
        }
        if (chromeAction.IsErr()) {
            return chromeAction;
        }
    }

    auto* preview = std::get_if<PreviewMode>(&mode_);
    auto* formal = std::get_if<ProjectManagerProductSession>(&mode_);
    ProjectManagerContentView content;
    if (preview != nullptr) {
        auto previewContent = ProjectManagerPreviewContentView(preview->scenario);
        if (previewContent.IsErr()) {
            return Result<void>::Err(std::move(previewContent).TakeError());
        }
        content = std::move(previewContent).Unwrap();
    } else {
        content = formal->ContentView();
    }
    std::optional<ProjectManagerStartupErrorView> startupErrorView;
    if (startupError_.has_value()) {
        startupErrorView = ProjectManagerStartupErrorView{
            .summary = startupError_->summary,
            .detail = startupError_->detail,
        };
    }
    std::optional<ProjectManagerOperationFeedbackView> operationFeedbackView;
    if (preview != nullptr &&
        preview->scenario == ProjectManagerPreviewScenario::RecentIndexError) {
        operationFeedbackView = ProjectManagerOperationFeedbackView{
            .title = "Recent Projects List Is Unavailable",
            .summary = "Duct couldn't read the recent projects list.",
            .detail = "recent_projects.toml\nThe file contains invalid data.",
            .recovery = ProjectManagerRecoveryAction::ResetRecentProjects,
        };
    } else if (formal != nullptr) {
        operationFeedbackView = formal->OperationFeedbackView();
    }
    auto surface = DrawProjectManagerSurface(frame, fonts, content, state_, startupErrorView,
                                             chromeHeight, operationFeedbackView);
    if (surface.IsErr()) {
        return Result<void>::Err(std::move(surface).TakeError());
    }
    auto surfaceResult = std::move(surface).Unwrap();
    for (auto& intent : surfaceResult.intents) {
        if (preview != nullptr) {
            static_cast<void>(preview->intentHandler.Handle(std::move(intent)));
        } else {
            formal->RecordUnavailable(std::move(intent));
            state_.operationFeedbackOpen = formal->OperationFeedbackView().has_value();
        }
    }
    return Result<void>::Ok();
}

} // namespace duct::editor
