#include "engine/ui/editor_surfaces/project_manager_surface_internal.h"

#include "engine/ui/editor_surfaces/project_list_projection_internal.h"

#include "engine/core/error/error_code.h"
#include "engine/ui/ui_theme/generated/editor_icon_roles.generated.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace duct::editor {

using namespace detail;

auto DrawProjectManagerChrome(dgui::DguiFrame& frame, const ProjectManagerSurfaceFonts& fonts,
                              const ProjectManagerChromeDesc& desc)
    -> Result<ProjectManagerChromeResult> {
    auto contextResult = MakeDrawContext(frame, fonts);
    if (contextResult.IsErr()) {
        return Result<ProjectManagerChromeResult>::Err(std::move(contextResult).TakeError());
    }
    const DrawContext context = std::move(contextResult).Unwrap();
    const dgui::DguiVec2 windowOrigin = context.canvas.WindowPosition();
    const dgui::DguiVec2 windowSize = context.canvas.WindowSize();
    auto valid = ValidateChromeDesc(desc, windowSize);
    if (valid.IsErr()) {
        return Result<ProjectManagerChromeResult>::Err(std::move(valid).TakeError());
    }

    const dgui::DguiVec2 chromeMax{windowOrigin.x + windowSize.x, windowOrigin.y + desc.height};
    context.canvas.AddRectFilled(windowOrigin, chromeMax, context.colors.chrome).Unwrap();
    context.canvas
        .AddLine(dgui::DguiVec2{windowOrigin.x, chromeMax.y},
                 dgui::DguiVec2{chromeMax.x, chromeMax.y}, context.colors.border)
        .Unwrap();

    const float brandX = windowOrigin.x + Scaled(context, kProjectManagerChromeBrandInset);
    const float logoSize = Scaled(context, kProjectManagerChromeLogoSize);
    const float logoTop = windowOrigin.y + Scaled(context, 8.0F);
    auto logo = Icon(context, ui_theme::EditorIconRole::DuctLogo, dgui::DguiVec2{brandX, logoTop},
                     dgui::DguiVec2{brandX + logoSize, logoTop + logoSize}, 0xFFFFFFFFU);
    if (logo.IsErr()) {
        return Result<ProjectManagerChromeResult>::Err(std::move(logo).TakeError());
    }
    const dgui::DguiVec2 wordmarkMin{brandX + Scaled(context, 58.0F),
                                     windowOrigin.y + Scaled(context, 22.0F)};
    auto wordmark =
        Icon(context, ui_theme::EditorIconRole::DuctWordmark, wordmarkMin,
             dgui::DguiVec2{wordmarkMin.x + Scaled(context, kProjectManagerChromeWordmarkWidth),
                            wordmarkMin.y + Scaled(context, kProjectManagerChromeWordmarkHeight)},
             0xFFFFFFFFU);
    if (wordmark.IsErr()) {
        return Result<ProjectManagerChromeResult>::Err(std::move(wordmark).TakeError());
    }
    Text(context.canvas, context.fonts.ui,
         dgui::DguiVec2{brandX + Scaled(context, 192.0F), windowOrigin.y + Scaled(context, 22.0F)},
         context.colors.secondary, "Project Manager");

    const float buttonY = windowOrigin.y;
    const float buttonWidth = Scaled(context, kProjectManagerChromeButtonWidth);
    const float closeX = windowOrigin.x + windowSize.x - buttonWidth;
    const float maximizeX = closeX - buttonWidth;
    const float minimizeX = maximizeX - buttonWidth;

    ProjectManagerChromeResult result{};
    auto minimize = DrawChromeButton(
        context, "pm.chrome.minimize", ui_theme::EditorIconRole::ChromeMinimize,
        dgui::DguiVec2{minimizeX, buttonY}, desc.height, context.colors.controlHover);
    if (minimize.IsErr()) {
        return Result<ProjectManagerChromeResult>::Err(std::move(minimize).TakeError());
    }
    result.minimize = minimize.Unwrap();

    auto maximize = DrawChromeButton(context, "pm.chrome.maximize",
                                     desc.maximized ? ui_theme::EditorIconRole::ChromeUnmaximize
                                                    : ui_theme::EditorIconRole::ChromeMaximize,
                                     dgui::DguiVec2{maximizeX, buttonY}, desc.height,
                                     context.colors.controlHover);
    if (maximize.IsErr()) {
        return Result<ProjectManagerChromeResult>::Err(std::move(maximize).TakeError());
    }
    result.maximizeOrRestore = maximize.Unwrap();

    auto close =
        DrawChromeButton(context, "pm.chrome.close", ui_theme::EditorIconRole::ChromeClose,
                         dgui::DguiVec2{closeX, buttonY}, desc.height, context.colors.dangerHover);
    if (close.IsErr()) {
        return Result<ProjectManagerChromeResult>::Err(std::move(close).TakeError());
    }
    result.close = close.Unwrap();
    return Result<ProjectManagerChromeResult>::Ok(result);
}

auto DrawProjectManagerSurface(dgui::DguiFrame& frame, const ProjectManagerSurfaceFonts& fonts,
                               const ProjectManagerContentView& content,
                               ProjectManagerSurfaceState& state,
                               std::optional<ProjectManagerStartupErrorView> startupError,
                               float contentTopInset,
                               std::optional<ProjectManagerOperationFeedbackView> operationFeedback)
    -> Result<ProjectManagerSurfaceResult> {
    if (auto validation = ValidateProjectManagerContentView(content); validation.IsErr()) {
        return Result<ProjectManagerSurfaceResult>::Err(std::move(validation).TakeError());
    }
    auto contextResult = MakeDrawContext(frame, fonts);
    if (contextResult.IsErr()) {
        return Result<ProjectManagerSurfaceResult>::Err(std::move(contextResult).TakeError());
    }
    const DrawContext context = std::move(contextResult).Unwrap();
    const dgui::DguiVec2 windowOrigin = context.canvas.WindowPosition();
    const dgui::DguiVec2 windowSize = context.canvas.WindowSize();
    if (!std::isfinite(contentTopInset) || contentTopInset < 0.0F ||
        contentTopInset >= windowSize.y) {
        return Result<ProjectManagerSurfaceResult>::Err(
            ErrorCode::InvalidData, "ProjectManager surface content inset is invalid",
            duct::ErrorSubsystem::Editor);
    }
    const dgui::DguiVec2 origin{windowOrigin.x, windowOrigin.y + contentTopInset};
    const dgui::DguiVec2 size{windowSize.x, windowSize.y - contentTopInset};
    auto layoutResult =
        ResolveProjectManagerSurfaceLayout(size.x / context.uiScale, size.y / context.uiScale);
    if (layoutResult.IsErr()) {
        return Result<ProjectManagerSurfaceResult>::Err(std::move(layoutResult).TakeError());
    }
    const auto layout = ScaleLayout(layoutResult.Unwrap(), context.uiScale);
    state.activeTab = std::clamp(state.activeTab, 0, 1);
    if (content.projects.empty()) {
        state.selectedIndex = -1;
        state.detailDrawerOpen = false;
    } else {
        state.selectedIndex =
            std::clamp(state.selectedIndex, 0, static_cast<int>(content.projects.size()) - 1);
    }
    ProjectManagerSurfaceResult surfaceResult{};

    context.canvas
        .AddRectFilled(origin, dgui::DguiVec2{origin.x + size.x, origin.y + size.y},
                       context.colors.canvas)
        .Unwrap();
    auto navigation = DrawNavigation(context, origin, layout, state);
    if (navigation.IsErr()) {
        return Result<ProjectManagerSurfaceResult>::Err(std::move(navigation).TakeError());
    }
    auto toolbar = state.activeTab == 0
                       ? DrawProjectToolbar(context, origin, layout, content, state, surfaceResult)
                       : DrawTemplateToolbar(context, origin, layout, state);
    if (toolbar.IsErr()) {
        return Result<ProjectManagerSurfaceResult>::Err(std::move(toolbar).TakeError());
    }
    if (state.activeTab == 0) {
        auto projection = ResolveProjectManagerProjectProjection(
            content.projects, state.searchBuffer, state.sortPreset, state.selectedIndex);
        if (projection.IsErr()) {
            return Result<ProjectManagerSurfaceResult>::Err(std::move(projection).TakeError());
        }
        state.selectedIndex = projection.Unwrap().selectedSourceIndex;
        auto list = DrawProjectList(context, origin, layout, content,
                                    projection.Unwrap().visibleSourceIndices, state);
        if (list.IsErr()) {
            return Result<ProjectManagerSurfaceResult>::Err(std::move(list).TakeError());
        }
        auto detail = DrawDetailPanel(context, origin, layout, content, state, surfaceResult);
        if (detail.IsErr()) {
            return Result<ProjectManagerSurfaceResult>::Err(std::move(detail).TakeError());
        }
    } else {
        auto templates = DrawTemplates(context, origin, layout, content, state, surfaceResult);
        if (templates.IsErr()) {
            return Result<ProjectManagerSurfaceResult>::Err(std::move(templates).TakeError());
        }
    }
    auto status = DrawStatusBar(context, origin, layout, content.summary, content.capabilities,
                                state, surfaceResult);
    if (status.IsErr()) {
        return Result<ProjectManagerSurfaceResult>::Err(std::move(status).TakeError());
    }
    // The DGUI modal contract deliberately allows one active modal at a time.
    // Do not probe inactive modal IDs while another one is visible: that would
    // look like a replacement request to the runtime even though no visual
    // replacement is intended.
    const bool feedbackOpenAtDispatch = state.startupErrorOpen || state.operationFeedbackOpen;
    if (state.startupErrorOpen) {
        if (!startupError.has_value()) {
            return Result<ProjectManagerSurfaceResult>::Err(
                ErrorCode::InvalidData,
                "ProjectManager startup error state requires presentation data",
                duct::ErrorSubsystem::Editor);
        }
        auto startup = DrawFeedbackModal(context, origin, size,
                                         ProjectManagerOperationFeedbackView{
                                             .title = "Project Couldn't Open",
                                             .summary = startupError->summary,
                                             .detail = startupError->detail,
                                         },
                                         true, state, surfaceResult);
        if (startup.IsErr()) {
            return Result<ProjectManagerSurfaceResult>::Err(std::move(startup).TakeError());
        }
    } else if (state.operationFeedbackOpen) {
        if (!operationFeedback.has_value()) {
            return Result<ProjectManagerSurfaceResult>::Err(
                ErrorCode::InvalidData,
                "ProjectManager operation feedback state requires presentation data",
                duct::ErrorSubsystem::Editor);
        }
        auto feedback = DrawFeedbackModal(context, origin, size, *operationFeedback, false, state,
                                          surfaceResult);
        if (feedback.IsErr()) {
            return Result<ProjectManagerSurfaceResult>::Err(std::move(feedback).TakeError());
        }
    } else if (state.settingsOpen) {
        auto settings = DrawSettingsModal(context, origin, size, state, surfaceResult);
        if (settings.IsErr()) {
            return Result<ProjectManagerSurfaceResult>::Err(std::move(settings).TakeError());
        }
    }
    if (!feedbackOpenAtDispatch && state.newProjectOpen) {
        auto newProject = DrawNewProjectModal(context, origin, size, content, state, surfaceResult);
        if (newProject.IsErr()) {
            return Result<ProjectManagerSurfaceResult>::Err(std::move(newProject).TakeError());
        }
    }
    if (!feedbackOpenAtDispatch && state.saveTemplateOpen) {
        auto saveTemplate =
            DrawSaveTemplateModal(context, origin, size, content, state, surfaceResult);
        if (saveTemplate.IsErr()) {
            return Result<ProjectManagerSurfaceResult>::Err(std::move(saveTemplate).TakeError());
        }
    }
    if (!feedbackOpenAtDispatch && state.confirmationOpen) {
        auto confirmation =
            DrawConfirmationModal(context, origin, size, content, state, surfaceResult);
        if (confirmation.IsErr()) {
            return Result<ProjectManagerSurfaceResult>::Err(std::move(confirmation).TakeError());
        }
    }
    return Result<ProjectManagerSurfaceResult>::Ok(std::move(surfaceResult));
}

} // namespace duct::editor
