#include "editor-app/app/product/composition/editor_product_dialogs.h"

#include "editor-app/app/product/composition/editor_product_chrome.h"

#include "editor-app/app/product/composition/editor_product_layout.h"
#include "editor-app/app/product/dispatch/editor_asset_browser_session.h"
#include "editor-app/app/product/editor_asset_browser_path_form.h"
#include "editor-app/app/product/editor_domain_session.h"
#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/ui/dgui/dgui_canvas.h"
#include "engine/ui/dgui/dgui_color.h"
#include "engine/ui/dgui/dgui_controls.h"
#include "engine/ui/dgui/dgui_frame.h"
#include "engine/ui/dgui/dgui_layout.h"
#include "engine/ui/editor_widgets/duct_button.h"
#include "engine/ui/editor_widgets/duct_structured_modal.h"

#include <string_view>

namespace duct::editor::product_surface_detail {

[[nodiscard]] auto DrawAssetPathForm(dgui::Frame& frame, AssetPathForm& form,
                                     const ProductTypography& typography,
                                     const ProductPalette& palette, ui_runtime::LayoutScale scale)
    -> Result<AssetPathFormResult> {
    constexpr std::string_view id = "editor.asset_browser.path_form";
    const std::string_view title = form.folderTrash                                ? "Delete Folder"
                                   : form.action == asset_browser::Action::Trash   ? "Delete Asset"
                                   : form.action == asset_browser::Action::Restore ? "Restore Asset"
                                                                                   : "Move Asset";
    const bool confirmation = form.action == asset_browser::Action::Trash ||
                              form.action == asset_browser::Action::Restore;
    const float modalHeight = form.folderTrash ? 360.0F : 260.0F;
    DUCT_TRY(dgui::OpenPopup(frame.Context(), id));
    DUCT_TRY_ASSIGN(auto popup, dgui::PopupScope::BeginModal(
                                    frame.Context(), {.stableId = id,
                                                      .title = title,
                                                      .initialSize = {480.0F * scale.Value(),
                                                                      modalHeight * scale.Value()},
                                                      .noResize = true,
                                                      .noScrollbar = true,
                                                      .closeOnEscape = true}));
    AssetPathFormResult result;
    if (!popup.IsVisible())
        return Result<AssetPathFormResult>::Ok(result);
    if (form.dialog.phase == AssetPathDialogPhase::Completed) {
        DUCT_TRY(dgui::CloseCurrentPopup(frame.Context()));
        DUCT_TRY(popup.End());
        result.cancelled = true;
        return Result<AssetPathFormResult>::Ok(result);
    }
    DUCT_TRY_ASSIGN(auto canvas, dgui::Canvas::Create(frame));
    const auto origin = canvas.WindowPosition();
    const float unit = scale.Value();
    const dgui::Rect rect{origin, {origin.x + 480.0F * unit, origin.y + modalHeight * unit}};
    DUCT_TRY_ASSIGN(auto regions, editor_widgets::ResolveStructuredModalRegions(rect, 52.0F * unit,
                                                                                60.0F * unit));
    DUCT_TRY_ASSIGN(auto shell,
                    editor_widgets::StructuredModal(frame.Context(), canvas,
                                                    {.id = {.value = id},
                                                     .title = title,
                                                     .modalRect = rect,
                                                     .headerRect = regions.headerRect,
                                                     .bodyRect = regions.bodyRect,
                                                     .footerRect = regions.footerRect}));
    const auto& dialog = form.dialog;
    const bool busy = AssetPathDialogBusy(dialog);
    const std::string_view listing =
        form.folderTrash ? std::string_view{dialog.listing} : std::string_view{form.value};
    const std::string_view status =
        dialog.status.empty() && dialog.phase == AssetPathDialogPhase::Executing
            ? kAssetBrowserApplyingAssetOperation
            : std::string_view{dialog.status};
    if (form.folderTrash) {
        DUCT_TRY(
            dgui::SetCursorScreenPosition(frame.Context(), {regions.bodyRect.min.x + 16.0F * unit,
                                                            regions.bodyRect.min.y + 8.0F * unit}));
        DUCT_TRY_ASSIGN(
            auto body,
            dgui::ChildScope::Begin(
                frame.Context(),
                {
                    .stableId = "editor.asset_browser.trash_listing",
                    .size = {regions.bodyRect.max.x - regions.bodyRect.min.x - 32.0F * unit,
                             regions.bodyRect.max.y - regions.bodyRect.min.y - 16.0F * unit},
                    .verticalScrollbarSemanticTarget =
                        "editor.asset_browser.trash_listing.scrollbar",
                }));
        if (!status.empty())
            DUCT_TRY(dgui::TextWrapped(frame.Context(), status, ui_theme::FontRole::Body));
        if (!dialog.error.empty())
            DUCT_TRY(dgui::TextWrapped(frame.Context(), dialog.error, ui_theme::FontRole::Body));
        if (!listing.empty())
            DUCT_TRY(dgui::TextWrapped(frame.Context(), listing, ui_theme::FontRole::Body));
        DUCT_TRY(body.End());
    } else {
        DUCT_TRY(canvas.AddText(
            typography.body, {origin.x + 20.0F * unit, origin.y + 68.0F * unit}, palette.text,
            confirmation
                ? std::string_view{form.displayName.empty() ? form.value : form.displayName}
                : "Destination path relative to Content"));
        DUCT_TRY(dgui::SetCursorScreenPosition(frame.Context(),
                                               {origin.x + 20.0F * unit, origin.y + 96.0F * unit}));
        if (!busy && !confirmation) {
            DUCT_TRY_ASSIGN(auto input,
                            dgui::TextInput(frame.Context(),
                                            dgui::DynamicTextInputDesc{
                                                .id = {.value = "editor.asset_browser.folder_name"},
                                                .value = &form.value,
                                                .font = ui_theme::FontRole::Body,
                                                .width = 440.0F * unit}));
            (void)input;
        }
        if (confirmation)
            DUCT_TRY(canvas.AddText(typography.body,
                                    {origin.x + 20.0F * unit, origin.y + 102.0F * unit},
                                    palette.textSecondary,
                                    form.action == asset_browser::Action::Trash
                                        ? "Check references and move this source to Trash?"
                                        : "Restore this source to its original location?"));
        DUCT_TRY_ASSIGN(auto clip, canvas.BeginClipScope(
                                       {.min = regions.bodyRect.min, .max = regions.bodyRect.max}));
        if (!status.empty())
            DUCT_TRY(canvas.AddText(typography.annotation,
                                    {origin.x + 20.0F * unit, origin.y + 142.0F * unit},
                                    palette.textSecondary, status));
        if (!dialog.error.empty())
            DUCT_TRY(canvas.AddText(
                typography.annotation,
                {origin.x + 20.0F * unit, origin.y + (status.empty() ? 142.0F : 166.0F) * unit},
                palette.textSecondary, dialog.error));
        DUCT_TRY(clip.End());
    }
    const float buttonTop = modalHeight - 46.0F;
    const float buttonBottom = modalHeight - 14.0F;
    auto button = [&](std::string_view buttonId, std::string_view label, float x,
                      editor_widgets::ActionRole role) -> Result<editor_widgets::ButtonResult> {
        return editor_widgets::Button(
            frame.Context(), canvas,
            {.id = {.value = buttonId},
             .rect = {{origin.x + x * unit, origin.y + buttonTop * unit},
                      {origin.x + (x + 88.0F) * unit, origin.y + buttonBottom * unit}},
             .kind = editor_widgets::ButtonKind::Dialog,
             .semantics = {.role = role,
                           .effect = form.action == asset_browser::Action::Trash &&
                                             role == editor_widgets::ActionRole::Primary &&
                                             !dialog.refreshOnly
                                         ? editor_widgets::ActionEffect::DestructiveCommit
                                         : editor_widgets::ActionEffect::Normal},
             .label = label,
             .fontRole = ui_theme::FontRole::Body,
             .disabled =
                 (role == editor_widgets::ActionRole::Primary && (busy || !dialog.canCommit)) ||
                 (role == editor_widgets::ActionRole::Secondary &&
                  dialog.phase == AssetPathDialogPhase::Executing),
             .scale = scale});
    };
    DUCT_TRY_ASSIGN(auto cancel, button("editor.asset_browser.folder_cancel", "Cancel", 276.0F,
                                        editor_widgets::ActionRole::Secondary));
    DUCT_TRY_ASSIGN(auto create, button("editor.asset_browser.path_apply",
                                        AssetPathDialogPrimaryLabel(form.action, dialog), 372.0F,
                                        editor_widgets::ActionRole::Primary));
    result.submitted = create.clicked;
    result.cancelled = dialog.phase != AssetPathDialogPhase::Executing &&
                       (cancel.clicked || shell.closeClicked || popup.Interaction().escapePressed);
    if (result.cancelled)
        DUCT_TRY(dgui::CloseCurrentPopup(frame.Context()));
    DUCT_TRY(popup.End());
    return Result<AssetPathFormResult>::Ok(result);
}

[[nodiscard]] auto DrawResetConfirmation(dgui::Frame& frame, const ProductTypography& typography,
                                         const ProductPalette& palette,
                                         ui_runtime::LayoutScale layoutScale,
                                         bool interactionEnabled)
    -> Result<ResetConfirmationResult> {
    constexpr std::string_view kPopupId = "editor.workspace.reset_confirmation";
    const float uiScale = layoutScale.Value();
    DUCT_TRY_ASSIGN(const auto initialLayout,
                    ResolveResetConfirmationLayout(0.0F, 0.0F, layoutScale));
    DUCT_TRY(dgui::OpenPopup(frame.Context(), kPopupId));
    DUCT_TRY_ASSIGN(auto popup,
                    dgui::PopupScope::BeginModal(frame.Context(),
                                                 {.stableId = kPopupId,
                                                  .title = "Reset Workspace",
                                                  .initialSize = {.x = initialLayout.modal.width,
                                                                  .y = initialLayout.modal.height},
                                                  .noResize = true,
                                                  .noMove = false,
                                                  .noScrollbar = true,
                                                  .noScrollWithMouse = true,
                                                  .autoResize = false,
                                                  .closeOnEscape = true,
                                                  .activateDefaultActionOnEnter = false}));
    ResetConfirmationResult result;
    if (!popup.IsVisible()) {
        return Result<ResetConfirmationResult>::Ok(result);
    }

    DUCT_TRY_ASSIGN(auto canvas, dgui::Canvas::Create(frame));
    const auto min = canvas.WindowPosition();
    DUCT_TRY_ASSIGN(const auto layout, ResolveResetConfirmationLayout(min.x, min.y, layoutScale));
    const dgui::Rect modalRect = ToDguiRect(layout.modal);
    const dgui::Rect headerRect = ToDguiRect(layout.header);
    const dgui::Rect bodyRect = ToDguiRect(layout.body);
    const dgui::Rect footerRect = ToDguiRect(layout.footer);
    DUCT_TRY_ASSIGN(auto shell, editor_widgets::StructuredModal(
                                    frame.Context(), canvas,
                                    {.id = {.value = "editor.workspace.reset_confirmation.shell"},
                                     .title = "Reset Workspace",
                                     .titleFontRole = ui_theme::FontRole::PanelTitleStrong,
                                     .modalRect = modalRect,
                                     .headerRect = headerRect,
                                     .bodyRect = bodyRect,
                                     .footerRect = footerRect}));
    DUCT_TRY(canvas.AddText(
        typography.body,
        {.x = bodyRect.min.x + 20.0F * uiScale, .y = bodyRect.min.y + 24.0F * uiScale},
        palette.text, "Reset the current workspace layout?"));

    const float buttonWidth = 88.0F * uiScale;
    const float buttonHeight = 32.0F * uiScale;
    const float buttonGap = 8.0F * uiScale;
    const float buttonY = footerRect.min.y + (footerRect.Height() - buttonHeight) * 0.5F;
    const dgui::Rect resetRect{
        .min = {.x = footerRect.max.x - 20.0F * uiScale - buttonWidth, .y = buttonY},
        .max = {.x = footerRect.max.x - 20.0F * uiScale, .y = buttonY + buttonHeight}};
    const dgui::Rect cancelRect{
        .min = {.x = resetRect.min.x - buttonGap - buttonWidth, .y = buttonY},
        .max = {.x = resetRect.min.x - buttonGap, .y = buttonY + buttonHeight}};
    DUCT_TRY_ASSIGN(auto cancel, editor_widgets::Button(
                                     frame.Context(), canvas,
                                     {.id = {.value = "editor.workspace.reset_confirmation.cancel"},
                                      .rect = cancelRect,
                                      .kind = editor_widgets::ButtonKind::Dialog,
                                      .semantics = {.role = editor_widgets::ActionRole::Secondary},
                                      .label = "Cancel",
                                      .fontRole = ui_theme::FontRole::Body,
                                      .disabled = !interactionEnabled,
                                      .scale = layoutScale}));
    DUCT_TRY_ASSIGN(auto reset, editor_widgets::Button(
                                    frame.Context(), canvas,
                                    {.id = {.value = "editor.workspace.reset_confirmation.reset"},
                                     .rect = resetRect,
                                     .kind = editor_widgets::ButtonKind::Dialog,
                                     .semantics = {.role = editor_widgets::ActionRole::Primary},
                                     .label = "Reset",
                                     .fontRole = ui_theme::FontRole::Body,
                                     .disabled = !interactionEnabled,
                                     .scale = layoutScale}));
    result.confirmed = reset.clicked;
    result.cancelled = cancel.clicked || shell.closeClicked || popup.Interaction().escapePressed;
    if (result.confirmed || result.cancelled) {
        DUCT_TRY(dgui::CloseCurrentPopup(frame.Context()));
    }
    DUCT_TRY(popup.End());
    return Result<ResetConfirmationResult>::Ok(result);
}

[[nodiscard]] auto DrawPlaySessionFailure(dgui::Frame& frame, const DomainSession& domain,
                                          ui_runtime::LayoutScale scale) -> Result<bool> {
    constexpr std::string_view kPopup = "editor.play_session.failure";
    const float unit = scale.Value();
    DUCT_TRY(dgui::OpenPopup(frame.Context(), kPopup));
    DUCT_TRY_ASSIGN(auto popup, dgui::PopupScope::BeginModal(
                                    frame.Context(), {.stableId = kPopup,
                                                      .title = domain.PlaySessionErrorTitle(),
                                                      .initialSize = {560.0F * unit, 256.0F * unit},
                                                      .noResize = true,
                                                      .noScrollbar = true,
                                                      .closeOnEscape = true}));
    if (!popup.IsVisible())
        return Result<bool>::Ok(false);
    DUCT_TRY_ASSIGN(auto canvas, dgui::Canvas::Create(frame));
    const auto origin = canvas.WindowPosition();
    const dgui::Rect rect{origin, {origin.x + 560.0F * unit, origin.y + 256.0F * unit}};
    DUCT_TRY_ASSIGN(const auto regions, editor_widgets::ResolveStructuredModalRegions(
                                            rect, 40.0F * unit, 60.0F * unit));
    DUCT_TRY_ASSIGN(auto shell, editor_widgets::StructuredModal(
                                    frame.Context(), canvas,
                                    {.id = {.value = "editor.play_session.failure.shell"},
                                     .title = domain.PlaySessionErrorTitle(),
                                     .titleFontRole = ui_theme::FontRole::PanelTitleStrong,
                                     .modalRect = rect,
                                     .headerRect = regions.headerRect,
                                     .bodyRect = regions.bodyRect,
                                     .footerRect = regions.footerRect}));
    DUCT_TRY(
        dgui::SetCursorScreenPosition(frame.Context(), {regions.bodyRect.min.x + 16.0F * unit,
                                                        regions.bodyRect.min.y + 8.0F * unit}));
    DUCT_TRY_ASSIGN(auto body,
                    dgui::ChildScope::Begin(frame.Context(),
                                            {.stableId = "editor.play_session.failure.body",
                                             .size = {regions.bodyRect.Width() - 32.0F * unit,
                                                      regions.bodyRect.Height() - 16.0F * unit}}));
    DUCT_TRY(dgui::TextWrapped(frame.Context(), FormatError(*domain.PlaySessionError()),
                               ui_theme::FontRole::Body));
    DUCT_TRY(body.End());
    const dgui::Rect button{{rect.max.x - 108.0F * unit, regions.footerRect.min.y + 14.0F * unit},
                            {rect.max.x - 20.0F * unit, regions.footerRect.min.y + 46.0F * unit}};
    DUCT_TRY_ASSIGN(auto close, editor_widgets::Button(
                                    frame.Context(), canvas,
                                    {.id = {.value = "editor.play_session.failure.close"},
                                     .rect = button,
                                     .kind = editor_widgets::ButtonKind::Dialog,
                                     .semantics = {.role = editor_widgets::ActionRole::Secondary,
                                                   .effect = editor_widgets::ActionEffect::Normal},
                                     .label = "Close",
                                     .fontRole = ui_theme::FontRole::Body,
                                     .scale = scale}));
    const bool dismissed = close.clicked || shell.closeClicked || popup.Interaction().escapePressed;
    if (dismissed)
        DUCT_TRY(dgui::CloseCurrentPopup(frame.Context()));
    DUCT_TRY(popup.End());
    return Result<bool>::Ok(dismissed);
}

} // namespace duct::editor::product_surface_detail
