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

[[nodiscard]] auto DrawFeedbackModal(const DrawContext& context, const dgui::Vec2& origin,
                                     const dgui::Vec2& canvasSize,
                                     ProjectManagerOperationFeedbackView feedback, bool startup,
                                     ProjectManagerSurfaceState& state,
                                     ProjectManagerSurfaceResult& surfaceResult) -> Result<void> {
    if (feedback.title.empty() || feedback.summary.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ProjectManager feedback modal requires a title and message",
                                 duct::ErrorSubsystem::Editor);
    }
    bool& open = startup ? state.startupErrorOpen : state.operationFeedbackOpen;
    const char* popupId = startup ? kStartupErrorModalId : kOperationFeedbackModalId;
    auto layoutResult = ResolveProjectManagerStartupErrorModalLayout(
        canvasSize.x / context.uiScale.Value(), canvasSize.y / context.uiScale.Value());
    if (layoutResult.IsErr()) {
        return Result<void>::Err(std::move(layoutResult).TakeError());
    }
    const auto layout = ScaleLayout(layoutResult.Unwrap(), context.uiScale);
    const dgui::Vec2 modalPos{origin.x + layout.modal.x, origin.y + layout.modal.y};
    auto modalPlacement = SetCanvasWindowPlacement(
        context, modalPos, dgui::Vec2{layout.modal.width, layout.modal.height});
    if (modalPlacement.IsErr()) {
        return modalPlacement;
    }
    auto modalStyleResult =
        dgui::StyleScope::Begin(*context.dgui, dgui::StyleScopeDesc{
                                                       .preset = dgui::StylePreset::ModalPopup,
                                                       .padding = dgui::Vec2{0.0F, 0.0F},
                                                       .firstColor = context.colors.modal,
                                                       .secondColor = context.colors.popupBorder,
                                                       .thirdColor = context.colors.dimOverlay,
                                                   });
    if (modalStyleResult.IsErr()) {
        return Result<void>::Err(std::move(modalStyleResult).TakeError());
    }
    auto modalStyle = std::move(modalStyleResult).Unwrap();
    if (open) {
        auto opened = OpenPopup(context, popupId);
        if (opened.IsErr()) {
            return opened;
        }
    }

    auto result = Result<void>::Ok();
    auto modalScopeResult =
        dgui::PopupScope::BeginModal(*context.dgui, dgui::PopupDesc{
                                                            .stableId = popupId,
                                                            .noCollapse = true,
                                                            .autoResize = false,
                                                            .applyDefaultModalStyle = false,
                                                        });
    if (modalScopeResult.IsErr()) {
        return Result<void>::Err(std::move(modalScopeResult).TakeError());
    }
    auto modalScope = std::move(modalScopeResult).Unwrap();
    if (modalScope.IsVisible()) {
        auto modalBound = BindDrawContextToCurrentWindow(context);
        if (modalBound.IsErr()) {
            return Result<void>::Err(std::move(modalBound).TakeError());
        }
        const DrawContext modalContext = std::move(modalBound).Unwrap();
        const dgui::Vec2 min = modalContext.canvas.WindowPosition();
        const dgui::Vec2 max{min.x + layout.modal.width, min.y + layout.modal.height};
        const dgui::Vec2 headerMax{max.x, min.y + layout.header.height};
        const dgui::Vec2 footerMin{min.x, max.y - layout.footer.height};
        auto modalShell = DrawStructuredModalShell(modalContext,
                                                   startup ? "pm.startup_error.close_header"
                                                           : "pm.operation_feedback.close_header",
                                                   feedback.title, min, max, headerMax, footerMin);
        if (modalShell.IsErr()) {
            return Result<void>::Err(std::move(modalShell).TakeError());
        }
        const dgui::Vec2 summaryPos{
            min.x + layout.summary.x - layout.modal.x,
            feedback.detail.empty() ? headerMax.y + Scaled(context, 27.0F)
                                    : min.y + layout.summary.y - layout.modal.y,
        };
        const dgui::Vec2 summaryMax{summaryPos.x + layout.summary.width,
                                        summaryPos.y + layout.summary.height};
        ClippedText(modalContext.canvas, context.fonts.ui, summaryPos, context.colors.text,
                    feedback.summary, summaryPos, summaryMax);
        if (!feedback.detail.empty()) {
            const dgui::Vec2 detailMin{min.x + layout.detail.x - layout.modal.x,
                                           min.y + layout.detail.y - layout.modal.y};
            const dgui::Vec2 detailMax{detailMin.x + layout.detail.width,
                                           detailMin.y + layout.detail.height};
            const float detailRounding = Scaled(context, 4.0F);
            const float detailPadding = Scaled(context, 10.0F);
            modalContext.canvas
                .AddRectFilled(detailMin, detailMax, context.colors.modalSidebarInset,
                               detailRounding)
                .Unwrap();
            modalContext.canvas
                .AddRect(detailMin, detailMax, context.colors.popupBorder, detailRounding)
                .Unwrap();

            auto cursor = SetCanvasCursor(
                context, dgui::Vec2{detailMin.x + detailPadding, detailMin.y + detailPadding});
            if (cursor.IsErr()) {
                return cursor;
            }
            auto detailStyleResult = dgui::StyleScope::Begin(
                *context.dgui, dgui::StyleScopeDesc{
                                   .preset = dgui::StylePreset::ChildList,
                                   .padding = dgui::Vec2{0.0F, 0.0F},
                                   .firstColor = context.colors.modalSidebarInset,
                                   .secondColor = context.colors.scrollbarTrack,
                                   .thirdColor = context.colors.scrollbarGrab,
                                   .fourthColor = context.colors.modalAccentHover,
                               });
            if (detailStyleResult.IsErr()) {
                return Result<void>::Err(std::move(detailStyleResult).TakeError());
            }
            auto detailStyle = std::move(detailStyleResult).Unwrap();
            auto detailResult = Result<void>::Ok();
            auto detailScopeResult = dgui::ChildScope::Begin(
                *context.dgui,
                dgui::ChildDesc{
                    .stableId =
                        startup ? "pm.startup_error.detail" : "pm.operation_feedback.detail",
                    .size = dgui::Vec2{layout.detail.width - detailPadding * 2.0F,
                                           layout.detail.height - detailPadding * 2.0F},
                    .border = false,
                    .resetScrollToTop = !startup && state.operationFeedbackDetailScrollResetPending,
                });
            if (detailScopeResult.IsErr()) {
                return Result<void>::Err(std::move(detailScopeResult).TakeError());
            }
            if (!startup) {
                state.operationFeedbackDetailScrollResetPending = false;
            }
            auto detailScope = std::move(detailScopeResult).Unwrap();
            if (detailScope.IsVisible()) {
                detailResult =
                    dgui::TextWrapped(*context.dgui, feedback.detail, ui_theme::UiFontRole::Ui);
            }
            CloseDguiScope(detailScope, detailResult);
            CloseDguiScope(detailStyle, detailResult);
            if (detailResult.IsErr()) {
                return detailResult;
            }
        }

        const dgui::Vec2 continueMax{max.x - Scaled(context, 20.0F),
                                         max.y - Scaled(context, 11.0F)};
        const bool canReset =
            feedback.recovery == ProjectManagerRecoveryAction::ResetRecentProjects;
        const std::string_view continueLabel =
            startup ? "Back to Projects" : (canReset ? "Reset Recent List" : "Dismiss");
        const float textButtonHorizontalPadding = Scaled(context, 12.0F);
        auto continueWidthResult = ResolveProjectManagerTextButtonWidth(
            Scaled(context, startup ? 168.0F : (canReset ? 184.0F : 96.0F)),
            TextSize(context.fonts.ui, continueLabel).x, textButtonHorizontalPadding);
        if (continueWidthResult.IsErr()) {
            return Result<void>::Err(std::move(continueWidthResult).TakeError());
        }
        const float continueWidth = continueWidthResult.Unwrap();
        const dgui::Vec2 continueMin{continueMax.x - continueWidth,
                                         continueMax.y - Scaled(context, 42.0F)};
        const editor_widgets::ActionSemantics continueSemantics =
            startup
                ? editor_widgets::ActionSemantics{.role =
                                                          editor_widgets::ActionRole::Primary}
            : canReset ? editor_widgets::ActionSemantics{.effect = editor_widgets::
                                                                 ActionEffect::DestructiveEntry}
                       : editor_widgets::ActionSemantics{};
        auto continueButton = TextAction(
            modalContext, startup ? "pm_startup_error_continue" : "pm_operation_feedback_primary",
            continueLabel, continueMin, continueMax, continueSemantics);
        if (continueButton.IsErr()) {
            return Result<void>::Err(std::move(continueButton).TakeError());
        }
        bool dismissClicked = false;
        if (!startup && canReset) {
            const dgui::Vec2 dismissMax{continueMin.x - Scaled(context, 8.0F), continueMax.y};
            auto dismissWidthResult = ResolveProjectManagerTextButtonWidth(
                Scaled(context, 88.0F), TextSize(context.fonts.ui, "Dismiss").x,
                textButtonHorizontalPadding);
            if (dismissWidthResult.IsErr()) {
                return Result<void>::Err(std::move(dismissWidthResult).TakeError());
            }
            const dgui::Vec2 dismissMin{dismissMax.x - dismissWidthResult.Unwrap(),
                                            continueMin.y};
            auto dismiss = TextAction(modalContext, "pm_operation_feedback_dismiss", "Dismiss",
                                      dismissMin, dismissMax, {});
            if (dismiss.IsErr()) {
                return Result<void>::Err(std::move(dismiss).TakeError());
            }
            dismissClicked = dismiss.Unwrap();
        }
        auto escape = EscapePressed(context);
        if (escape.IsErr()) {
            return Result<void>::Err(std::move(escape).TakeError());
        }
        if (!startup && canReset && continueButton.Unwrap()) {
            OpenConfirmationModal(state, ProjectManagerConfirmation::ResetRecentProjects, -1);
        }
        const bool closeRequested = modalShell.Unwrap().closeClicked || escape.Unwrap().pressed ||
                                    continueButton.Unwrap() || dismissClicked;
        if (closeRequested) {
            if (!startup) {
                surfaceResult.intents.emplace_back(ProjectManagerDismissOperationFeedback{});
            }
            open = false;
            auto closed = CloseCurrentPopup(context);
            if (closed.IsErr()) {
                return closed;
            }
        }
    }
    CloseDguiScope(modalScope, result);
    CloseDguiScope(modalStyle, result);
    auto popupOpen = IsPopupOpen(context, popupId);
    if (popupOpen.IsErr()) {
        return Result<void>::Err(std::move(popupOpen).TakeError());
    }
    if (!popupOpen.Unwrap()) {
        open = false;
    }
    return result;
}

} // namespace duct::editor::detail
