#include "engine/ui/editor_surfaces/project_manager/project_manager_surface_internal.h"

#include "engine/ui/editor_surfaces/project_manager_surface_actions_internal.h"

#include "engine/core/error/result_macros.h"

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

namespace duct::editor::project_manager {

[[nodiscard]] auto DrawConfirmationModal(const DrawContext& context, const dgui::Vec2& origin,
                                         const dgui::Vec2& canvasSize, const ContentView& content,
                                         SurfaceState& state, SurfaceResult& surfaceResult)
    -> Result<void> {
    const bool removeProject = state.pendingConfirmation == Confirmation::RemoveProject;
    const bool deleteTemplate = state.pendingConfirmation == Confirmation::DeleteCustomTemplate;
    const bool resetRecent = state.pendingConfirmation == Confirmation::ResetRecentProjects;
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

    const float confirmationHorizontalPadding = Scaled(context, 20.0F);
    const float textButtonHorizontalPadding = Scaled(context, 5.0F);
    const float footerButtonGap = Scaled(context, 8.0F);
    std::array<std::string_view, 3> descriptionLines{};
    std::size_t descriptionLineCount = 0;
    float descriptionTopOffset = Scaled(context, 45.0F);
    if (removeProject) {
        descriptionLines = {
            "The project files will remain on disk.", "You can add the project again later.", {}};
        descriptionLineCount = 2;
        descriptionTopOffset = Scaled(context, 49.0F);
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

    DUCT_TRY_ASSIGN(const float cancelWidth,
                    ResolveTextButtonWidth(Scaled(context, 88.0F),
                                           TextSize(context.fonts.ui, "Cancel").x,
                                           textButtonHorizontalPadding));
    const float minimumDangerWidth = Scaled(context, removeProject || resetRecent ? 96.0F : 132.0F);
    DUCT_TRY_ASSIGN(const float dangerWidth,
                    ResolveTextButtonWidth(minimumDangerWidth,
                                           TextSize(context.fonts.ui, dangerLabel).x,
                                           textButtonHorizontalPadding));

    float preferredModalWidth =
        TextSize(context.fonts.ui, question).x + confirmationHorizontalPadding * 2.0F;
    for (std::size_t index = 0; index < descriptionLineCount; ++index) {
        preferredModalWidth =
            std::max(preferredModalWidth, TextSize(context.fonts.small, descriptionLines[index]).x +
                                              confirmationHorizontalPadding * 2.0F);
    }
    preferredModalWidth = std::max(preferredModalWidth,
                                   confirmationHorizontalPadding + cancelWidth + footerButtonGap +
                                       dangerWidth + confirmationHorizontalPadding);
    DUCT_TRY_ASSIGN(auto layoutUnscaled,
                    ResolveConfirmationModalLayout(canvasSize.x / context.uiScale.Value(),
                                                   canvasSize.y / context.uiScale.Value(),
                                                   preferredModalWidth / context.uiScale.Value()));
    const auto layout = ScaleLayout(layoutUnscaled, context.uiScale);

    const dgui::Vec2 modalPos{origin.x + layout.modal.x, origin.y + layout.modal.y};
    DUCT_TRY(SetCanvasWindowPlacement(context, modalPos,
                                      dgui::Vec2{layout.modal.width, layout.modal.height}));
    {
        DUCT_TRY_ASSIGN(
            auto modalStyle,
            dgui::StyleScope::Begin(*context.dgui, dgui::StyleScopeDesc{
                                                       .preset = dgui::StylePreset::ModalPopup,
                                                       .padding = dgui::Vec2{0.0F, 0.0F},
                                                       .firstColor = context.colors.modal,
                                                       .secondColor = context.colors.popupBorder,
                                                       .thirdColor = context.colors.dimOverlay,
                                                   }));
        (void)modalStyle;
        if (state.confirmationOpen) {
            DUCT_TRY(OpenPopup(context, kConfirmationModalId));
        }
        DUCT_TRY_ASSIGN(auto modalScope, dgui::PopupScope::BeginModal(
                                             *context.dgui, dgui::PopupDesc{
                                                                .stableId = kConfirmationModalId,
                                                                .noCollapse = true,
                                                                .autoResize = false,
                                                                .applyDefaultModalStyle = false,
                                                            }));
        if (modalScope.IsVisible()) {
            DUCT_TRY_ASSIGN(const DrawContext modalContext, BindCurrentWindow(context));

            const dgui::Vec2 min = modalContext.canvas.WindowPosition();
            const dgui::Vec2 max{min.x + layout.modal.width, min.y + layout.modal.height};
            const dgui::Vec2 headerMax{max.x, min.y + layout.header.height};
            const dgui::Vec2 footerMin{min.x, max.y - layout.footer.height};

            DUCT_TRY_ASSIGN(auto modalShell,
                            DrawStructuredModalShell(modalContext, "pm.confirmation.close_header",
                                                     title, min, max, headerMax, footerMin));

            DUCT_TRY(ClippedText(modalContext.canvas, context.fonts.ui,
                                 dgui::Vec2{min.x + confirmationHorizontalPadding,
                                            headerMax.y + Scaled(context, 17.0F)},
                                 context.colors.text, question,
                                 dgui::Vec2{min.x + confirmationHorizontalPadding, headerMax.y},
                                 dgui::Vec2{max.x - confirmationHorizontalPadding, footerMin.y}));
            for (std::size_t index = 0; index < descriptionLineCount; ++index) {
                const float textY = headerMax.y + descriptionTopOffset +
                                    static_cast<float>(index) * Scaled(context, 20.0F);
                DUCT_TRY(
                    ClippedText(modalContext.canvas, context.fonts.small,
                                dgui::Vec2{min.x + confirmationHorizontalPadding, textY},
                                context.colors.secondary, descriptionLines[index],
                                dgui::Vec2{min.x + confirmationHorizontalPadding, headerMax.y},
                                dgui::Vec2{max.x - confirmationHorizontalPadding, footerMin.y}));
            }

            const dgui::Vec2 dangerMax{max.x - Scaled(context, 20.0F),
                                       max.y - Scaled(context, 11.0F)};
            const dgui::Vec2 dangerMin{dangerMax.x - dangerWidth,
                                       dangerMax.y - Scaled(context, 42.0F)};
            const dgui::Vec2 cancelMax{dangerMin.x - footerButtonGap, dangerMax.y};
            const dgui::Vec2 cancelMin{cancelMax.x - cancelWidth, dangerMin.y};
            DUCT_TRY_ASSIGN(const bool cancelClicked,
                            TextAction(modalContext, "pm_confirmation_cancel", "Cancel", cancelMin,
                                       cancelMax, {}));
            DUCT_TRY_ASSIGN(
                const bool confirmClicked,
                TextAction(modalContext, "pm_confirmation_confirm", dangerLabel, dangerMin,
                           dangerMax, {.effect = editor_widgets::ActionEffect::DestructiveCommit}));
            DUCT_TRY_ASSIGN(auto escape, EscapePressed(context));
            DUCT_TRY(AppendConfirmationIntent(confirmClicked, content, state, surfaceResult));
            if (modalShell.closeClicked || escape.pressed || cancelClicked || confirmClicked) {
                ClearConfirmation(state);
                DUCT_TRY(CloseCurrentPopup(context));
            }
        }
    }
    DUCT_TRY_ASSIGN(const bool popupOpen, IsPopupOpen(context, kConfirmationModalId));
    if (!popupOpen) {
        state.confirmationOpen = false;
    }
    return Result<void>::Ok();
}

} // namespace duct::editor::project_manager
