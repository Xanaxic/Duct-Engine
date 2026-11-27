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

[[nodiscard]] auto DrawFeedbackModal(const DrawContext& context, const dgui::Vec2& origin,
                                     const dgui::Vec2& canvasSize, OperationFeedbackView feedback,
                                     bool startup, SurfaceState& state,
                                     SurfaceResult& surfaceResult) -> Result<void> {
    if (feedback.title.empty() || feedback.summary.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ProjectManager feedback modal requires a title and message",
                                 duct::ErrorSubsystem::Editor);
    }
    bool& open = startup ? state.startupErrorOpen : state.operationFeedbackOpen;
    const char* popupId = startup ? kStartupErrorModalId : kOperationFeedbackModalId;
    DUCT_TRY_ASSIGN(auto layoutUnscaled,
                    ResolveFeedbackModalLayout(canvasSize.x / context.uiScale.Value(),
                                               canvasSize.y / context.uiScale.Value()));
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
        if (open) {
            DUCT_TRY(OpenPopup(context, popupId));
        }

        DUCT_TRY_ASSIGN(auto modalScope, dgui::PopupScope::BeginModal(
                                             *context.dgui, dgui::PopupDesc{
                                                                .stableId = popupId,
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
            DUCT_TRY_ASSIGN(auto modalShell, DrawStructuredModalShell(
                                                 modalContext,
                                                 startup ? "pm.startup_error.close_header"
                                                         : "pm.operation_feedback.close_header",
                                                 feedback.title, min, max, headerMax, footerMin));
            const dgui::Vec2 summaryPos{
                min.x + layout.summary.x - layout.modal.x,
                feedback.detail.empty() ? headerMax.y + Scaled(context, 27.0F)
                                        : min.y + layout.summary.y - layout.modal.y,
            };
            const dgui::Vec2 summaryMax{summaryPos.x + layout.summary.width,
                                        summaryPos.y + layout.summary.height};
            DUCT_TRY(ClippedText(modalContext.canvas, context.fonts.ui, summaryPos,
                                 context.colors.text, feedback.summary, summaryPos, summaryMax));
            if (!feedback.detail.empty()) {
                const dgui::Vec2 detailMin{min.x + layout.detail.x - layout.modal.x,
                                           min.y + layout.detail.y - layout.modal.y};
                const dgui::Vec2 detailMax{detailMin.x + layout.detail.width,
                                           detailMin.y + layout.detail.height};
                const float detailRounding = Scaled(context, 4.0F);
                const float detailPadding = Scaled(context, 10.0F);
                DUCT_TRY(modalContext.canvas.AddRectFilled(
                    detailMin, detailMax, context.colors.modalSidebarInset, detailRounding));
                DUCT_TRY(modalContext.canvas.AddRect(detailMin, detailMax,
                                                     context.colors.popupBorder, detailRounding));

                DUCT_TRY(SetCanvasCursor(
                    context, dgui::Vec2{detailMin.x + detailPadding, detailMin.y + detailPadding}));
                {
                    DUCT_TRY_ASSIGN(
                        auto detailStyle,
                        dgui::StyleScope::Begin(*context.dgui,
                                                dgui::StyleScopeDesc{
                                                    .preset = dgui::StylePreset::ChildList,
                                                    .padding = dgui::Vec2{0.0F, 0.0F},
                                                    .firstColor = context.colors.modalSidebarInset,
                                                    .secondColor = context.colors.scrollbarTrack,
                                                    .thirdColor = context.colors.scrollbarGrab,
                                                    .fourthColor = context.colors.modalAccentHover,
                                                }));
                    (void)detailStyle;
                    DUCT_TRY_ASSIGN(
                        auto detailScope,
                        dgui::ChildScope::Begin(
                            *context.dgui,
                            dgui::ChildDesc{
                                .stableId = startup ? "pm.startup_error.detail"
                                                    : "pm.operation_feedback.detail",
                                .size = dgui::Vec2{layout.detail.width - detailPadding * 2.0F,
                                                   layout.detail.height - detailPadding * 2.0F},
                                .border = false,
                                .resetScrollToTop =
                                    !startup && state.operationFeedbackDetailScrollResetPending,
                            }));
                    if (!startup) {
                        state.operationFeedbackDetailScrollResetPending = false;
                    }
                    if (detailScope.IsVisible()) {
                        DUCT_TRY(dgui::TextWrapped(*context.dgui, feedback.detail,
                                                   ui_theme::FontRole::Ui));
                    }
                }
            }

            const dgui::Vec2 actionMax{max.x - Scaled(context, 20.0F),
                                       max.y - Scaled(context, 11.0F)};
            const bool canReset = feedback.recovery == RecoveryAction::ResetRecentProjects;
            const std::string_view actionLabel =
                startup ? "Back to Projects" : (canReset ? "Reset Recent List" : "Dismiss");
            const float textButtonHorizontalPadding = Scaled(context, 12.0F);
            DUCT_TRY_ASSIGN(const float actionWidth,
                            ResolveTextButtonWidth(
                                Scaled(context, startup ? 168.0F : (canReset ? 184.0F : 96.0F)),
                                TextSize(context.fonts.ui, actionLabel).x,
                                textButtonHorizontalPadding));
            const dgui::Vec2 actionMin{actionMax.x - actionWidth,
                                       actionMax.y - Scaled(context, 42.0F)};
            const editor_widgets::ActionSemantics actionSemantics =
                startup
                    ? editor_widgets::ActionSemantics{.role = editor_widgets::ActionRole::Primary}
                : canReset
                    ? editor_widgets::
                          ActionSemantics{.effect = editor_widgets::ActionEffect::DestructiveEntry}
                    : editor_widgets::ActionSemantics{};
            DUCT_TRY_ASSIGN(
                const bool actionClicked,
                TextAction(modalContext,
                           startup ? "pm_startup_error_continue" : "pm_operation_feedback_primary",
                           actionLabel, actionMin, actionMax, actionSemantics));
            bool dismissClicked = false;
            if (!startup && canReset) {
                const dgui::Vec2 dismissMax{actionMin.x - Scaled(context, 8.0F), actionMax.y};
                DUCT_TRY_ASSIGN(const float dismissWidth,
                                ResolveTextButtonWidth(Scaled(context, 88.0F),
                                                       TextSize(context.fonts.ui, "Dismiss").x,
                                                       textButtonHorizontalPadding));
                const dgui::Vec2 dismissMin{dismissMax.x - dismissWidth, actionMin.y};
                DUCT_TRY_ASSIGN(dismissClicked,
                                TextAction(modalContext, "pm_operation_feedback_dismiss", "Dismiss",
                                           dismissMin, dismissMax, {}));
            }
            DUCT_TRY_ASSIGN(auto escape, EscapePressed(context));
            if (!startup && canReset && actionClicked) {
                OpenConfirmationModal(state, Confirmation::ResetRecentProjects, -1);
            }
            const bool closeRequested =
                modalShell.closeClicked || escape.pressed || actionClicked || dismissClicked;
            if (closeRequested) {
                if (!startup) {
                    surfaceResult.intents.emplace_back(DismissOperationFeedback{});
                }
                open = false;
                DUCT_TRY(CloseCurrentPopup(context));
            }
        }
    }
    DUCT_TRY_ASSIGN(const bool popupOpen, IsPopupOpen(context, popupId));
    if (!popupOpen) {
        open = false;
    }
    return Result<void>::Ok();
}

} // namespace duct::editor::project_manager
