#include "project_manager_visual_preview_route.h"

#include "editor-app/app/manager/project_manager/mock/project_manager_visual_mock_catalog.h"

#include "engine/application/engine_context.h"
#include "engine/core/error/error_code.h"
#include "engine/platform/window.h"
#include "engine/platform/window_chrome.h"
#include "engine/ui/editor_framework/editor_chrome_controller.h"
#include "engine/ui/editor_surfaces/project_manager_visual_preview_layout.h"
#include "engine/ui/editor_surfaces/project_manager_visual_preview_surface.h"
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

auto ProjectManagerVisualPreviewRoute::Create(
    ProjectManagerVisualPreviewScenario scenario,
    std::optional<ProjectManagerStartupError> startupError)
    -> Result<ProjectManagerVisualPreviewRoute> {
    if (startupError.has_value() && startupError->summary.empty()) {
        return Result<ProjectManagerVisualPreviewRoute>::Err(
            ErrorCode::InvalidData, "ProjectManager visual route startup error requires a summary",
            duct::ErrorSubsystem::Editor);
    }

    ProjectManagerVisualPreviewRoute route;
    auto initialized = InitializeProjectManagerVisualPreviewScenario(scenario, route.state_);
    if (initialized.IsErr()) {
        return Result<ProjectManagerVisualPreviewRoute>::Err(std::move(initialized).TakeError());
    }
    route.startupError_ = std::move(startupError);
    route.state_.startupErrorOpen = route.startupError_.has_value();
    return Result<ProjectManagerVisualPreviewRoute>::Ok(std::move(route));
}

auto ProjectManagerVisualPreviewRoute::Draw(app::EngineContext& engine, dgui::DguiFrame& frame,
                                            EditorChromeController& chromeController,
                                            float chromeHeight) -> Result<void> {
    const auto* ui = frame.Context().Ui();
    if (ui == nullptr || ui->theme == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ProjectManager visual route requires an active theme",
                                 duct::ErrorSubsystem::Editor);
    }
    auto fontsResult = ResolveProjectManagerVisualPreviewFonts(*ui->theme);
    if (fontsResult.IsErr()) {
        return duct::PropagateError(std::move(fontsResult).TakeError(),
                                    "ProjectManager visual route fonts");
    }
    const auto fonts = fontsResult.Unwrap();

    if (engine.window != nullptr && chromeController.IsInitialized() &&
        chromeController.ChromeMode() == platform::WindowChromeMode::CustomEditorChrome) {
        auto logicalSize = engine.window->GetLogicalSize();
        if (logicalSize.IsErr()) {
            return duct::PropagateError(std::move(logicalSize).TakeError(),
                                        "ProjectManager visual chrome logical size");
        }
        const auto [width, height] = logicalSize.Unwrap();
        if (width == 0 || height == 0) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "ProjectManager visual chrome requires a non-zero window",
                                     duct::ErrorSubsystem::Editor);
        }
        auto maximized = engine.window->IsMaximized();
        if (maximized.IsErr()) {
            return duct::PropagateError(std::move(maximized).TakeError(),
                                        "ProjectManager visual chrome maximized state");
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
                                        "ProjectManager visual chrome button strip");
        }
        auto provider = chromeController.BuildHitTestProvider(width, strip.Unwrap());
        if (provider.IsErr()) {
            return duct::PropagateError(std::move(provider).TakeError(),
                                        "ProjectManager visual chrome hit testing");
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

        auto chrome = DrawProjectManagerVisualChrome(
            frame, fonts,
            ProjectManagerVisualChromeDesc{.height = chromeHeight,
                                           .maximized = maximized.Unwrap()});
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

    const auto content = ProjectManagerVisualMockContentView();
    std::optional<ProjectManagerVisualStartupErrorView> startupErrorView;
    if (startupError_.has_value()) {
        startupErrorView = ProjectManagerVisualStartupErrorView{
            .summary = startupError_->summary,
            .detail = startupError_->detail,
        };
    }
    auto surface = DrawProjectManagerVisualPreview(frame, fonts, content, state_, startupErrorView,
                                                   chromeHeight);
    if (surface.IsErr()) {
        return Result<void>::Err(std::move(surface).TakeError());
    }
    auto surfaceResult = std::move(surface).Unwrap();
    for (auto& intent : surfaceResult.intents) {
        static_cast<void>(intentHandler_.Handle(std::move(intent)));
    }
    return Result<void>::Ok();
}

} // namespace duct::editor
