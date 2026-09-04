#include "editor_dirty_document_dialog.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/ui/dgui/dgui_canvas.h"
#include "engine/ui/dgui/dgui_controls.h"
#include "engine/ui/dgui/dgui_frame.h"
#include "engine/ui/editor_widgets/duct_action.h"
#include "engine/ui/editor_widgets/duct_button.h"
#include "engine/ui/editor_widgets/duct_structured_modal.h"
#include "engine/ui/ui_theme/ui_theme_tokens.h"

#include <string_view>
#include <utility>

namespace duct::editor {

namespace {

constexpr std::string_view kDirtyDocumentModalId{"editor.pending_close.modal"};
constexpr float kModalWidth = 420.0F;
constexpr float kHeaderHeight = 48.0F;
constexpr float kFooterHeight = 56.0F;
constexpr float kBodyHeight = 88.0F;
constexpr float kErrorExtraHeight = 28.0F;
constexpr float kContentPadding = 20.0F;
constexpr float kIconSize = 20.0F;
constexpr float kIconTextGap = 12.0F;
constexpr float kDocumentToPromptGap = 8.0F;
constexpr float kPromptToErrorGap = 12.0F;
constexpr float kButtonWidth = 88.0F;
constexpr float kDiscardButtonWidth = 96.0F;
constexpr float kButtonHeight = 32.0F;
constexpr float kButtonGap = 8.0F;

[[nodiscard]] auto ToDguiRect(float x, float y, float width, float height) noexcept
    -> dgui::DguiRect {
    return {
        .min = {.x = x, .y = y},
        .max = {.x = x + width, .y = y + height},
    };
}

} // namespace

auto DrawEditorDirtyDocumentDialog(const EditorDirtyDocumentDialogDesc& desc)
    -> Result<EditorDirtyDocumentDialogResult> {
    if (desc.frame == nullptr) {
        return Result<EditorDirtyDocumentDialogResult>::Err(
            ErrorCode::InvalidData, "Dirty document dialog requires the active DGUI frame",
            ErrorSubsystem::Editor);
    }
    if (desc.title.empty() || desc.prompt.empty()) {
        return Result<EditorDirtyDocumentDialogResult>::Err(
            ErrorCode::InvalidData, "Dirty document dialog requires a title and prompt",
            ErrorSubsystem::Editor);
    }

    auto& frame = *desc.frame;
    DUCT_TRY_ASSIGN(const auto layoutScale, frame.Context().LayoutScale());
    const float uiScale = layoutScale.Value();
    const float bodyHeight =
        (kBodyHeight + (desc.errorMessage.empty() ? 0.0F : kErrorExtraHeight)) * uiScale;
    const float width = kModalWidth * uiScale;
    const float headerHeight = kHeaderHeight * uiScale;
    const float footerHeight = kFooterHeight * uiScale;
    const float height = headerHeight + bodyHeight + footerHeight;

    DUCT_TRY(dgui::OpenPopup(frame.Context(), kDirtyDocumentModalId));
    DUCT_TRY_ASSIGN(auto popup, dgui::DguiPopupScope::BeginModal(
                                    frame.Context(), {.stableId = kDirtyDocumentModalId,
                                                      .title = desc.title,
                                                      .initialSize = {.x = width, .y = height},
                                                      .noResize = true,
                                                      .noMove = false,
                                                      .noScrollbar = true,
                                                      .noScrollWithMouse = true,
                                                      .autoResize = false,
                                                      .closeOnEscape = true,
                                                      .activateDefaultActionOnEnter = true}));
    EditorDirtyDocumentDialogResult result;
    if (!popup.IsVisible()) {
        return Result<EditorDirtyDocumentDialogResult>::Ok(result);
    }

    DUCT_TRY_ASSIGN(auto canvas, dgui::DguiCanvas::Create(frame));
    const auto origin = canvas.WindowPosition();
    const dgui::DguiRect modalRect = ToDguiRect(origin.x, origin.y, width, height);
    DUCT_TRY_ASSIGN(const auto regions, editor_widgets::ResolveDuctStructuredModalRegions(
                                            modalRect, headerHeight, footerHeight));
    DUCT_TRY_ASSIGN(auto shell, editor_widgets::DuctStructuredModal(
                                    frame.Context(), canvas,
                                    {.id = {.value = "editor.pending_close.modal.shell"},
                                     .title = desc.title,
                                     .titleFontRole = ui_theme::UiFontRole::PanelTitleStrong,
                                     .modalRect = modalRect,
                                     .headerRect = regions.headerRect,
                                     .bodyRect = regions.bodyRect,
                                     .footerRect = regions.footerRect}));

    DUCT_TRY_ASSIGN(const auto warning,
                    frame.Context().ResolveColor(ui_theme::UiColorRole::Warning));
    DUCT_TRY_ASSIGN(const auto textPrimary,
                    frame.Context().ResolveColor(ui_theme::UiColorRole::TextPrimary));
    DUCT_TRY_ASSIGN(const auto textSecondary,
                    frame.Context().ResolveColor(ui_theme::UiColorRole::TextSecondary));
    DUCT_TRY_ASSIGN(const auto errorColor,
                    frame.Context().ResolveColor(ui_theme::UiColorRole::Error));
    DUCT_TRY_ASSIGN(const auto bodyFont, frame.Context().ResolveFont(ui_theme::UiFontRole::Body));
    DUCT_TRY_ASSIGN(const auto annotationFont,
                    frame.Context().ResolveFont(ui_theme::UiFontRole::Annotation));

    const float padding = kContentPadding * uiScale;
    const float iconSize = kIconSize * uiScale;
    const float iconTextGap = kIconTextGap * uiScale;
    DUCT_TRY_ASSIGN(const auto nameSize, canvas.MeasureText(bodyFont, desc.documentName));
    DUCT_TRY_ASSIGN(const auto promptSize, canvas.MeasureText(bodyFont, desc.prompt));
    float textHeight = promptSize.y;
    if (!desc.documentName.empty()) {
        textHeight = nameSize.y + kDocumentToPromptGap * uiScale + promptSize.y;
    }
    dgui::DguiVec2 errorSize{};
    if (!desc.errorMessage.empty()) {
        DUCT_TRY_ASSIGN(errorSize, canvas.MeasureText(annotationFont, desc.errorMessage));
        textHeight += kPromptToErrorGap * uiScale + errorSize.y;
    }
    const float clusterHeight = iconSize > textHeight ? iconSize : textHeight;
    const float contentTop =
        regions.bodyRect.min.y + (regions.bodyRect.Height() - clusterHeight) * 0.5F;
    const dgui::DguiVec2 iconMin{.x = regions.bodyRect.min.x + padding,
                                 .y = contentTop + (clusterHeight - iconSize) * 0.5F};
    const dgui::DguiVec2 iconMax{.x = iconMin.x + iconSize, .y = iconMin.y + iconSize};
    DUCT_TRY(canvas.AddIcon(ui_theme::EditorIconRole::EditorWarning, iconMin, iconMax, warning));

    const float textLeft = iconMax.x + iconTextGap;
    const float textRight = regions.bodyRect.max.x - padding;
    const dgui::DguiVec2 clipMin{.x = textLeft, .y = regions.bodyRect.min.y};
    const dgui::DguiVec2 clipMax{.x = textRight, .y = regions.bodyRect.max.y};
    float textTop = contentTop;
    if (!desc.documentName.empty()) {
        DUCT_TRY(canvas.AddTextClipped(bodyFont, {.x = textLeft, .y = textTop}, textSecondary,
                                       desc.documentName, clipMin, clipMax));
        textTop += nameSize.y + kDocumentToPromptGap * uiScale;
    }
    DUCT_TRY(canvas.AddTextClipped(bodyFont, {.x = textLeft, .y = textTop}, textPrimary,
                                   desc.prompt, clipMin, clipMax));
    if (!desc.errorMessage.empty()) {
        const float errorTop = textTop + promptSize.y + kPromptToErrorGap * uiScale;
        DUCT_TRY(canvas.AddTextClipped(annotationFont, {.x = textLeft, .y = errorTop}, errorColor,
                                       desc.errorMessage, clipMin, clipMax));
    }

    const float buttonWidth = kButtonWidth * uiScale;
    const float discardWidth = kDiscardButtonWidth * uiScale;
    const float buttonHeight = kButtonHeight * uiScale;
    const float buttonGap = kButtonGap * uiScale;
    const float buttonY =
        regions.footerRect.min.y + (regions.footerRect.Height() - buttonHeight) * 0.5F;
    const dgui::DguiRect saveRect{
        .min = {.x = regions.footerRect.max.x - padding - buttonWidth, .y = buttonY},
        .max = {.x = regions.footerRect.max.x - padding, .y = buttonY + buttonHeight}};
    const dgui::DguiRect discardRect{
        .min = {.x = saveRect.min.x - buttonGap - discardWidth, .y = buttonY},
        .max = {.x = saveRect.min.x - buttonGap, .y = buttonY + buttonHeight}};
    const dgui::DguiRect cancelRect{
        .min = {.x = discardRect.min.x - buttonGap - buttonWidth, .y = buttonY},
        .max = {.x = discardRect.min.x - buttonGap, .y = buttonY + buttonHeight}};

    DUCT_TRY_ASSIGN(auto cancel,
                    editor_widgets::DuctButton(
                        frame.Context(), canvas,
                        {.id = {.value = "editor.pending_close.cancel"},
                         .rect = cancelRect,
                         .kind = editor_widgets::DuctButtonKind::Dialog,
                         .semantics = {.role = editor_widgets::DuctActionRole::Secondary},
                         .label = "Cancel",
                         .fontRole = ui_theme::UiFontRole::Body,
                         .scale = layoutScale}));
    DUCT_TRY_ASSIGN(
        auto discard,
        editor_widgets::DuctButton(
            frame.Context(), canvas,
            {.id = {.value = "editor.pending_close.discard"},
             .rect = discardRect,
             .kind = editor_widgets::DuctButtonKind::Dialog,
             .semantics = {.role = editor_widgets::DuctActionRole::Secondary,
                           .effect = editor_widgets::DuctActionEffect::DestructiveCommit},
             .label = "Discard",
             .fontRole = ui_theme::UiFontRole::Body,
             .scale = layoutScale}));
    DUCT_TRY_ASSIGN(auto save, editor_widgets::DuctButton(
                                   frame.Context(), canvas,
                                   {.id = {.value = "editor.pending_close.save"},
                                    .rect = saveRect,
                                    .kind = editor_widgets::DuctButtonKind::Dialog,
                                    .semantics = {.role = editor_widgets::DuctActionRole::Primary},
                                    .label = "Save",
                                    .fontRole = ui_theme::UiFontRole::Body,
                                    .scale = layoutScale}));

    if (save.clicked) {
        result.action = EditorDirtyDecisionAction::SaveAndContinue;
    } else if (discard.clicked) {
        result.action = EditorDirtyDecisionAction::DiscardChanges;
    } else if (cancel.clicked || shell.closeClicked || popup.Interaction().escapePressed) {
        result.action = EditorDirtyDecisionAction::Cancel;
    } else if (popup.Interaction().enterPressed) {
        result.action = EditorDirtyDecisionAction::SaveAndContinue;
    }

    DUCT_TRY(popup.End());
    return Result<EditorDirtyDocumentDialogResult>::Ok(result);
}

} // namespace duct::editor
