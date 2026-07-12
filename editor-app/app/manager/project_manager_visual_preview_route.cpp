#include "project_manager_visual_preview_route.h"

#include "editor-app/app/render/editor_product_ui_host.h"

#include "engine/application/engine_context.h"
#include "engine/core/error/error_code.h"
#include "engine/platform/window.h"
#include "engine/ui/editor_framework/editor_chrome_controller.h"
#include "engine/ui/editor_surfaces/project_manager_visual_preview_layout.h"
#include "engine/ui/editor_surfaces/project_manager_visual_preview_surface.h"
#include "engine/ui/editor_widgets/duct_window_chrome.h"

#include <string>
#include <utility>

namespace duct::editor {

auto ProjectManagerVisualPreviewRoute::Create(ProjectManagerVisualPreviewScenario scenario)
    -> Result<ProjectManagerVisualPreviewRoute> {
    ProjectManagerVisualPreviewRoute route;
    auto initialized = InitializeProjectManagerVisualPreviewScenario(scenario, route.state_);
    if (initialized.IsErr()) {
        return Result<ProjectManagerVisualPreviewRoute>::Err(initialized.GetError(),
                                                             std::string(initialized.GetMessage()));
    }
    return Result<ProjectManagerVisualPreviewRoute>::Ok(std::move(route));
}

auto ProjectManagerVisualPreviewRoute::EnsureGeneration(EditorProductUiHost& host) -> Result<void> {
    if (!host.IsInitialized()) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "ProjectManager visual preview requires an initialized Product UI Host");
    }
    if (fontsGeneration_ == host.Generation()) {
        return Result<void>::Ok();
    }
    auto fonts = ResolveProjectManagerVisualPreviewFonts(host.FontResolver(), host.DpiScale());
    if (fonts.IsErr()) {
        return Result<void>::Err(fonts.GetError(), "ProjectManager visual preview fonts: " +
                                                       std::string(fonts.GetMessage()));
    }
    fonts_ = std::move(fonts).Unwrap();
    fontsGeneration_ = host.Generation();
    return Result<void>::Ok();
}

void ProjectManagerVisualPreviewRoute::ResetGeneration() noexcept {
    fonts_ = ProjectManagerVisualPreviewFonts{};
    fontsGeneration_ = 0;
}

auto ProjectManagerVisualPreviewRoute::Draw(app::EngineContext& engine, dgui::DguiFrame& frame,
                                            EditorChromeController& chromeController,
                                            float chromeHeight) -> Result<void> {
    if (engine.window != nullptr && chromeController.IsInitialized() &&
        chromeController.ChromeMode() == platform::WindowChromeMode::CustomEditorChrome) {
        auto logicalSize = engine.window->GetLogicalSize();
        if (logicalSize.IsErr()) {
            return Result<void>::Err(logicalSize.GetError(),
                                     "ProjectManager visual chrome logical size: " +
                                         std::string(logicalSize.GetMessage()));
        }
        const auto [width, height] = logicalSize.Unwrap();
        if (width == 0 || height == 0) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "ProjectManager visual chrome requires a non-zero window");
        }
        auto maximized = engine.window->IsMaximized();
        if (maximized.IsErr()) {
            return Result<void>::Err(maximized.GetError(),
                                     "ProjectManager visual chrome maximized state: " +
                                         std::string(maximized.GetMessage()));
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
            return Result<void>::Err(strip.GetError(),
                                     "ProjectManager visual chrome button strip: " +
                                         std::string(strip.GetMessage()));
        }
        auto provider = chromeController.BuildHitTestProvider(width, strip.Unwrap());
        if (provider.IsErr()) {
            return Result<void>::Err(provider.GetError(),
                                     "ProjectManager visual chrome hit testing: " +
                                         std::string(provider.GetMessage()));
        }
        auto hitTestProvider = std::move(provider).Unwrap();
        for (auto& region : hitTestProvider.regions) {
            if (region.region == platform::WindowHitTestRegion::MaximizeButton) {
                region.region = platform::WindowHitTestRegion::Client;
            }
        }
        auto submitted =
            chromeController.SubmitHitTestProvider(*engine.window, std::move(hitTestProvider));
        if (submitted.IsErr()) {
            return submitted;
        }

        auto chrome = DrawProjectManagerVisualChrome(
            frame, fonts_,
            ProjectManagerVisualChromeDesc{.height = chromeHeight,
                                           .maximized = maximized.Unwrap()});
        if (chrome.IsErr()) {
            return Result<void>::Err(chrome.GetError(), std::string(chrome.GetMessage()));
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

    return DrawProjectManagerVisualPreview(frame, fonts_, state_, chromeHeight);
}

} // namespace duct::editor
