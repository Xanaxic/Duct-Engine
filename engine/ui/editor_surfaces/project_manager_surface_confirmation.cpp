#include "engine/ui/editor_surfaces/project_manager_surface_internal.h"

#include "engine/ui/editor_surfaces/project_manager_surface_actions_internal.h"

#include <algorithm>
#include <array>
#include <cfloat>
#include <cmath>
#include <cstddef>
#include <iterator>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace duct::editor::detail {

[[nodiscard]] auto
DrawConfirmationModal(const DrawContext& context, const dgui::DguiVec2& origin,
                      const dgui::DguiVec2& canvasSize, const ProjectManagerContentView& content,
                      ProjectManagerSurfaceState& state, ProjectManagerSurfaceResult& surfaceResult)
    -> Result<void> {
    const bool removeProject =
        state.pendingConfirmation == ProjectManagerConfirmation::RemoveProject;
    const bool deleteTemplate =
        state.pendingConfirmation == ProjectManagerConfirmation::DeleteCustomTemplate;
    const bool resetRecent =
        state.pendingConfirmation == ProjectManagerConfirmation::ResetRecentProjects;
    if (!removeProject && !deleteTemplate && !resetRecent) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ProjectManager confirmation kind is invalid",
                                 duct::ErrorSubsystem::Editor);
    }
    const char* title = removeProject    ? "Remove Project"
                        : deleteTemplate ? "Delete Template"
                                         : "Reset Recent List";
    const char* dangerLabel = removeProject    ? "Remove"
                              : deleteTemplate ? "Delete Template"
                                               : "Reset";

    std::string question;
    if (removeProject) {
        const int index = std::clamp(state.pendingConfirmationIndex, 0,
                                     static_cast<int>(content.projects.size()) - 1);
        question = std::string("Remove \"") +
                   std::string(content.projects[static_cast<std::size_t>(index)].name) +
                   "\" from the project list?";
    } else if (deleteTemplate) {
        const int index = std::clamp(state.pendingConfirmationIndex, 0,
                                     static_cast<int>(content.templates.size()) - 1);
        question = std::string("Delete \"") +
                   std::string(content.templates[static_cast<std::size_t>(index)].name) + "\"?";
    } else {
        question = "Reset the recent projects list?";
    }

    constexpr float kConfirmationHorizontalPadding = 20.0F;
    constexpr float kTextButtonHorizontalPadding = 5.0F;
    constexpr float kFooterButtonGap = 8.0F;
    std::array<std::string_view, 3> descriptionLines{};
    std::size_t descriptionLineCount = 0;
    float descriptionTopOffset = 45.0F;
    if (removeProject) {
        descriptionLines = {
            "The project files will remain on disk.", "You can add the project again later.", {}};
        descriptionLineCount = 2;
        descriptionTopOffset = 49.0F;
    } else if (deleteTemplate) {
        descriptionLines = {"This removes the template and its template files.",
                            "The source project and projects created from this template",
                            "will not be affected."};
        descriptionLineCount = 3;
    } else {
        descriptionLines = {"This replaces the unreadable list with an empty recent projects list.",
                            "Project files on disk will not be changed.",
                            {}};
        descriptionLineCount = 2;
    }

    auto cancelWidthResult = ResolveProjectManagerTextButtonWidth(
        88.0F, TextSize(context.fonts.ui, "Cancel").x, kTextButtonHorizontalPadding);
    if (cancelWidthResult.IsErr()) {
        return Result<void>::Err(std::move(cancelWidthResult).TakeError());
    }
    const float minimumDangerWidth = removeProject || resetRecent ? 96.0F : 132.0F;
    auto dangerWidthResult = ResolveProjectManagerTextButtonWidth(
        minimumDangerWidth, TextSize(context.fonts.ui, dangerLabel).x,
        kTextButtonHorizontalPadding);
    if (dangerWidthResult.IsErr()) {
        return Result<void>::Err(std::move(dangerWidthResult).TakeError());
    }

    float preferredModalWidth =
        TextSize(context.fonts.ui, question).x + kConfirmationHorizontalPadding * 2.0F;
    for (std::size_t index = 0; index < descriptionLineCount; ++index) {
        preferredModalWidth =
            std::max(preferredModalWidth, TextSize(context.fonts.small, descriptionLines[index]).x +
                                              kConfirmationHorizontalPadding * 2.0F);
    }
    preferredModalWidth =
        std::max(preferredModalWidth, kConfirmationHorizontalPadding + cancelWidthResult.Unwrap() +
                                          kFooterButtonGap + dangerWidthResult.Unwrap() +
                                          kConfirmationHorizontalPadding);
    auto layoutResult = ResolveProjectManagerConfirmationModalLayout(canvasSize.x, canvasSize.y,
                                                                     preferredModalWidth);
    if (layoutResult.IsErr()) {
        return Result<void>::Err(std::move(layoutResult).TakeError());
    }
    const auto layout = layoutResult.Unwrap();

    const dgui::DguiVec2 modalPos{origin.x + layout.modal.x, origin.y + layout.modal.y};
    auto modalPlacement = SetCanvasWindowPlacement(
        context, modalPos, dgui::DguiVec2{layout.modal.width, layout.modal.height});
    if (modalPlacement.IsErr()) {
        return modalPlacement;
    }
    auto modalStyleResult =
        dgui::DguiStyleScope::Begin(*context.dgui, dgui::DguiStyleScopeDesc{
                                                       .preset = dgui::DguiStylePreset::ModalPopup,
                                                       .padding = dgui::DguiVec2{0.0F, 0.0F},
                                                       .firstColor = context.colors.modal,
                                                       .secondColor = context.colors.popupBorder,
                                                       .thirdColor = context.colors.dimOverlay,
                                                   });
    if (modalStyleResult.IsErr()) {
        return Result<void>::Err(std::move(modalStyleResult).TakeError());
    }
    auto modalStyle = std::move(modalStyleResult).Unwrap();
    if (state.confirmationOpen) {
        auto opened = OpenPopup(context, kConfirmationModalId);
        if (opened.IsErr()) {
            return opened;
        }
    }
    auto result = Result<void>::Ok();
    auto modalScopeResult =
        dgui::DguiPopupScope::BeginModal(*context.dgui, dgui::DguiPopupDesc{
                                                            .stableId = kConfirmationModalId,
                                                            .noCollapse = true,
                                                            .autoResize = false,
                                                            .applyDefaultModalStyle = false,
                                                        });
    if (modalScopeResult.IsErr()) {
        return Result<void>::Err(std::move(modalScopeResult).TakeError());
    }
    auto modalScope = std::move(modalScopeResult).Unwrap();
    if (modalScope.IsVisible()) {
        const DrawContext& modalContext = context;

        const dgui::DguiVec2 min = context.canvas.WindowPosition();
        const dgui::DguiVec2 max{min.x + layout.modal.width, min.y + layout.modal.height};
        const dgui::DguiVec2 headerMax{max.x, min.y + layout.header.height};
        const dgui::DguiVec2 footerMin{min.x, max.y - layout.footer.height};

        auto header = DrawProjectManagerModalHeader(
            Controls(modalContext), ProjectManagerModalHeaderDesc{
                                        .closeStableId = "pm.confirmation.close_header",
                                        .title = title,
                                        .min = min,
                                        .max = max,
                                        .headerMax = headerMax,
                                        .titlePos = dgui::DguiVec2{min.x + 20.0F, min.y + 17.0F},
                                    });
        if (header.IsErr()) {
            return Result<void>::Err(std::move(header).TakeError());
        }

        ClippedText(modalContext.canvas, context.fonts.ui,
                    dgui::DguiVec2{min.x + kConfirmationHorizontalPadding, headerMax.y + 17.0F},
                    context.colors.text, question,
                    dgui::DguiVec2{min.x + kConfirmationHorizontalPadding, headerMax.y},
                    dgui::DguiVec2{max.x - kConfirmationHorizontalPadding, footerMin.y});
        for (std::size_t index = 0; index < descriptionLineCount; ++index) {
            const float textY =
                headerMax.y + descriptionTopOffset + static_cast<float>(index) * 20.0F;
            ClippedText(modalContext.canvas, context.fonts.small,
                        dgui::DguiVec2{min.x + kConfirmationHorizontalPadding, textY},
                        context.colors.secondary, descriptionLines[index],
                        dgui::DguiVec2{min.x + kConfirmationHorizontalPadding, headerMax.y},
                        dgui::DguiVec2{max.x - kConfirmationHorizontalPadding, footerMin.y});
        }

        DrawProjectManagerModalFooter(Controls(modalContext), footerMin, max);
        const dgui::DguiVec2 dangerMax{max.x - 20.0F, max.y - 11.0F};
        const dgui::DguiVec2 dangerMin{dangerMax.x - dangerWidthResult.Unwrap(),
                                       dangerMax.y - 42.0F};
        const dgui::DguiVec2 cancelMax{dangerMin.x - kFooterButtonGap, dangerMax.y};
        const dgui::DguiVec2 cancelMin{cancelMax.x - cancelWidthResult.Unwrap(), dangerMin.y};
        auto cancel = TextButton(modalContext, "pm_confirmation_cancel", "Cancel", cancelMin,
                                 cancelMax, ButtonTone::Secondary);
        auto confirm = TextButton(modalContext, "pm_confirmation_confirm", dangerLabel, dangerMin,
                                  dangerMax, ButtonTone::Danger);
        if (cancel.IsErr() || confirm.IsErr()) {
            auto& error = cancel.IsErr() ? cancel : confirm;
            return Result<void>::Err(std::move(error).TakeError());
        }
        auto escape = EscapePressed(context);
        if (escape.IsErr()) {
            return Result<void>::Err(std::move(escape).TakeError());
        }
        const bool confirmClicked = confirm.Unwrap();
        auto appended =
            AppendProjectManagerConfirmationIntent(confirmClicked, content, state, surfaceResult);
        if (appended.IsErr()) {
            return appended;
        }
        if (header.Unwrap().closeClicked || escape.Unwrap().pressed || cancel.Unwrap() ||
            confirmClicked) {
            ClearConfirmation(state);
            auto closed = CloseCurrentPopup(context);
            if (closed.IsErr()) {
                return closed;
            }
        }
    }
    CloseDguiScope(modalScope, result);
    CloseDguiScope(modalStyle, result);
    auto popupOpen = IsPopupOpen(context, kConfirmationModalId);
    if (popupOpen.IsErr()) {
        return Result<void>::Err(std::move(popupOpen).TakeError());
    }
    if (!popupOpen.Unwrap()) {
        state.confirmationOpen = false;
    }
    return result;
}

} // namespace duct::editor::detail
