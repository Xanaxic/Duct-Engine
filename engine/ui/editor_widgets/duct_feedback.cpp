#include "engine/ui/editor_widgets/duct_feedback.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/ui/dgui/dgui_controls.h"
#include "engine/ui/dgui/dgui_layout.h"
#include "engine/ui/dgui/dgui_widgets.h"
#include "engine/ui/editor_widgets/duct_dialog_button_row.h"
#include "engine/ui/editor_widgets/duct_widget_internal.h"
#include "engine/ui/ui_theme/ui_theme.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <string>

namespace duct::editor_widgets {

namespace {

[[nodiscard]] auto ValidateFeedbackKind(DuctFeedbackKind kind) -> Result<void> {
    switch (kind) {
    case DuctFeedbackKind::Info:
    case DuctFeedbackKind::Warning:
    case DuctFeedbackKind::Error:
    case DuctFeedbackKind::Success:
        return Result<void>::Ok();
    }
    return Result<void>::Err(ErrorCode::InvalidData, "DuctFeedback kind is invalid",
                             duct::ErrorSubsystem::Editor);
}

[[nodiscard]] auto
DrawOptionalActions(const dgui::DguiContext& context, const DuctWidgetActionDesc* primary,
                    const DuctWidgetActionDesc* secondary, const DuctWidgetActionDesc* tertiary,
                    DuctModalSurfaceActionSlot defaultFocusedAction)
    -> Result<DuctDialogButtonRowResult> {
    struct ModalActionEntry {
        DuctModalSurfaceActionSlot slot = DuctModalSurfaceActionSlot::None;
        const DuctWidgetActionDesc* action = nullptr;
    };
    const ModalActionEntry actions[] = {
        ModalActionEntry{.slot = DuctModalSurfaceActionSlot::Primary, .action = primary},
        ModalActionEntry{.slot = DuctModalSurfaceActionSlot::Secondary, .action = secondary},
        ModalActionEntry{.slot = DuctModalSurfaceActionSlot::Tertiary, .action = tertiary},
    };
    std::array<DuctDialogButtonDesc, 3> buttons{};
    std::size_t buttonCount = 0;
    for (const auto& entry : actions) {
        if (entry.action == nullptr) {
            continue;
        }
        buttons[buttonCount++] = DuctDialogButtonDesc{
            .action = *entry.action,
            .defaultFocused = entry.slot == defaultFocusedAction,
        };
    }
    return DuctDialogButtonRow(
        context, {.id = {.value = "duct.modal.actions"},
                  .buttons = std::span<const DuctDialogButtonDesc>(buttons.data(), buttonCount)});
}

[[nodiscard]] auto ValidateModalActionSlot(DuctModalSurfaceActionSlot slot, const char* label)
    -> Result<void> {
    switch (slot) {
    case DuctModalSurfaceActionSlot::None:
    case DuctModalSurfaceActionSlot::Primary:
    case DuctModalSurfaceActionSlot::Secondary:
    case DuctModalSurfaceActionSlot::Tertiary:
        return Result<void>::Ok();
    }
    return Result<void>::Err(ErrorCode::InvalidData,
                             std::string("DuctModalSurface ") + label + " slot is invalid",
                             duct::ErrorSubsystem::Editor);
}

[[nodiscard]] auto ResolveModalActionId(DuctModalSurfaceActionSlot slot,
                                        const DuctWidgetActionDesc* primary,
                                        const DuctWidgetActionDesc* secondary,
                                        const DuctWidgetActionDesc* tertiary) noexcept
    -> DuctWidgetActionId {
    switch (slot) {
    case DuctModalSurfaceActionSlot::Primary:
        return primary != nullptr ? primary->actionId : DuctWidgetActionId{};
    case DuctModalSurfaceActionSlot::Secondary:
        return secondary != nullptr ? secondary->actionId : DuctWidgetActionId{};
    case DuctModalSurfaceActionSlot::Tertiary:
        return tertiary != nullptr ? tertiary->actionId : DuctWidgetActionId{};
    case DuctModalSurfaceActionSlot::None:
        break;
    }
    return DuctWidgetActionId{};
}

} // namespace

auto DuctFeedbackBanner(const dgui::DguiContext& context, dgui::DguiCanvas& canvas,
                        const DuctFeedbackBannerDesc& desc) -> Result<void> {
    if (!desc.id.IsValid()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DuctFeedbackBanner requires a stable DGUI id",
                                 duct::ErrorSubsystem::Editor);
    }
    if (!dgui::IsFiniteNonEmptyRect(desc.rect)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DuctFeedbackBanner requires finite non-empty geometry",
                                 duct::ErrorSubsystem::Editor);
    }
    if (desc.diagnostic.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData, "DuctFeedbackBanner requires a diagnostic",
                                 duct::ErrorSubsystem::Editor);
    }
    DUCT_TRY(detail::ValidateContext(context, "DuctFeedbackBanner"));
    if (canvas.HostFrameSerial() == 0 || canvas.HostFrameSerial() != context.HostFrameSerial()) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "DuctFeedbackBanner canvas belongs to another frame",
                                 duct::ErrorSubsystem::Editor);
    }
    if (context.Ui()->theme == nullptr || context.Ui()->theme->Current() == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DuctFeedbackBanner requires an active theme",
                                 duct::ErrorSubsystem::Editor);
    }

    const auto& theme = *context.Ui()->theme;
    DUCT_TRY_ASSIGN(auto background,
                    ui_theme::TryColor(theme, ui_theme::UiColorRole::SurfacePopup));
    DUCT_TRY_ASSIGN(auto error, ui_theme::TryColor(theme, ui_theme::UiColorRole::Error));
    DUCT_TRY_ASSIGN(auto primary, ui_theme::TryColor(theme, ui_theme::UiColorRole::TextPrimary));
    DUCT_TRY_ASSIGN(auto secondary,
                    ui_theme::TryColor(theme, ui_theme::UiColorRole::TextSecondary));
    DUCT_TRY_ASSIGN(auto heading, ui_theme::TryFont(theme, ui_theme::UiFontRole::Heading));
    DUCT_TRY_ASSIGN(auto body, ui_theme::TryFont(theme, ui_theme::UiFontRole::Ui));
    DUCT_TRY_ASSIGN(auto scope, dgui::DguiIdScope::Begin(context, desc.id));

    constexpr float kRadius = 6.0F;
    DUCT_TRY(
        canvas.AddRectFilled(desc.rect.min, desc.rect.max, dgui::PackColor(background), kRadius));
    DUCT_TRY(canvas.AddRect(desc.rect.min, desc.rect.max, dgui::PackColor(error), kRadius, 1.0F));
    DUCT_TRY(canvas.AddRectFilled(desc.rect.min, {desc.rect.min.x + 4.0F, desc.rect.max.y},
                                  dgui::PackColor(error), kRadius));
    const float contentLeft = desc.rect.min.x + 20.0F;
    const float contentRight = std::max(contentLeft, desc.rect.max.x - 20.0F);
    DUCT_TRY(canvas.AddTextClipped(heading, {contentLeft, desc.rect.min.y + 18.0F},
                                   dgui::PackColor(primary), "Editor UI frame recovered",
                                   {contentLeft, desc.rect.min.y},
                                   {contentRight, desc.rect.max.y}));
    DUCT_TRY(canvas.AddTextClipped(
        body, {contentLeft, desc.rect.min.y + 55.0F}, dgui::PackColor(secondary), desc.diagnostic,
        {contentLeft, desc.rect.min.y + 45.0F}, {contentRight, desc.rect.max.y - 16.0F}));
    return scope.End();
}

auto DuctToastStack(const dgui::DguiContext& context, const DuctToastStackDesc& desc)
    -> Result<void> {
    auto size = detail::ValidateNonNegativeSize(desc.width, "DuctToastStack");
    if (size.IsErr()) {
        return size;
    }
    auto validContext = detail::ValidateContext(context, "DuctToastStack");
    if (validContext.IsErr()) {
        return validContext;
    }
    for (const DuctToastDesc& toast : desc.toasts) {
        if (!toast.id.IsValid()) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "DuctToastStack toast requires a stable DGUI id",
                                     duct::ErrorSubsystem::Editor);
        }
        auto kind = ValidateFeedbackKind(toast.kind);
        if (kind.IsErr()) {
            return kind;
        }
        auto message = detail::ValidateStableLabel(toast.message, "DuctToastStack");
        if (message.IsErr()) {
            return message;
        }
        auto card = dgui::Card(context, dgui::DguiCardDesc{
                                            .id = toast.id,
                                            .label = toast.message,
                                            .selected = toast.kind == DuctFeedbackKind::Error,
                                            .width = desc.width,
                                        });
        if (card.IsErr()) {
            return Result<void>::Err(std::move(card).TakeError());
        }
    }
    return Result<void>::Ok();
}

auto DuctModalSurface(const dgui::DguiContext& context, const DuctModalSurfaceDesc& desc)
    -> Result<DuctModalSurfaceResult> {
    if (!desc.id.IsValid()) {
        return Result<DuctModalSurfaceResult>::Err(ErrorCode::InvalidData,
                                                   "DuctModalSurface requires a stable DGUI id",
                                                   duct::ErrorSubsystem::Editor);
    }
    auto title = detail::ValidateStableLabel(desc.title, "DuctModalSurface");
    if (title.IsErr()) {
        return Result<DuctModalSurfaceResult>::Err(std::move(title).TakeError());
    }
    auto message = detail::ValidateStableLabel(desc.message, "DuctModalSurface");
    if (message.IsErr()) {
        return Result<DuctModalSurfaceResult>::Err(std::move(message).TakeError());
    }
    auto size = detail::ValidateNonNegativeSize(desc.width, "DuctModalSurface");
    if (size.IsErr()) {
        return Result<DuctModalSurfaceResult>::Err(std::move(size).TakeError());
    }
    if (desc.activeModalDepth != 1) {
        return Result<DuctModalSurfaceResult>::Err(
            ErrorCode::InvalidData,
            "DuctModalSurface modal stacking requires an explicit product policy",
            duct::ErrorSubsystem::Editor);
    }
    if (auto slot = ValidateModalActionSlot(desc.defaultFocusedAction, "default focus");
        slot.IsErr()) {
        return Result<DuctModalSurfaceResult>::Err(std::move(slot).TakeError());
    }
    if (auto slot = ValidateModalActionSlot(desc.confirmAction, "confirm"); slot.IsErr()) {
        return Result<DuctModalSurfaceResult>::Err(std::move(slot).TakeError());
    }
    if (auto slot = ValidateModalActionSlot(desc.cancelAction, "cancel"); slot.IsErr()) {
        return Result<DuctModalSurfaceResult>::Err(std::move(slot).TakeError());
    }
    if (desc.primaryAction != nullptr) {
        auto valid = detail::ValidateAction(context, *desc.primaryAction, "DuctModalSurface");
        if (valid.IsErr()) {
            return Result<DuctModalSurfaceResult>::Err(std::move(valid).TakeError());
        }
    }
    if (desc.secondaryAction != nullptr) {
        auto valid = detail::ValidateAction(context, *desc.secondaryAction, "DuctModalSurface");
        if (valid.IsErr()) {
            return Result<DuctModalSurfaceResult>::Err(std::move(valid).TakeError());
        }
    }
    if (desc.tertiaryAction != nullptr) {
        auto valid = detail::ValidateAction(context, *desc.tertiaryAction, "DuctModalSurface");
        if (valid.IsErr()) {
            return Result<DuctModalSurfaceResult>::Err(std::move(valid).TakeError());
        }
    }

    auto validContext = detail::ValidateContext(context, "DuctModalSurface");
    if (validContext.IsErr()) {
        return Result<DuctModalSurfaceResult>::Err(std::move(validContext).TakeError());
    }
    auto idScope = dgui::DguiIdScope::Begin(context, desc.id);
    if (idScope.IsErr()) {
        return Result<DuctModalSurfaceResult>::Err(std::move(idScope).TakeError());
    }
    auto scope = std::move(idScope).Unwrap();
    auto heading = dgui::SeparatorText(context, desc.title);
    if (heading.IsErr()) {
        return Result<DuctModalSurfaceResult>::Err(std::move(heading).TakeError());
    }
    auto detail = dgui::TextWrapped(context, desc.message);
    if (detail.IsErr()) {
        return Result<DuctModalSurfaceResult>::Err(std::move(detail).TakeError());
    }
    if (desc.danger) {
        auto severity =
            dgui::TextLabel(context, "Action failed. Review the details and try again.");
        if (severity.IsErr()) {
            return Result<DuctModalSurfaceResult>::Err(std::move(severity).TakeError());
        }
    }
    auto spacing = dgui::Spacing(context);
    if (spacing.IsErr()) {
        return Result<DuctModalSurfaceResult>::Err(std::move(spacing).TakeError());
    }

    auto actions = DrawOptionalActions(context, desc.primaryAction, desc.secondaryAction,
                                       desc.tertiaryAction, desc.defaultFocusedAction);
    if (actions.IsErr()) {
        return Result<DuctModalSurfaceResult>::Err(std::move(actions).TakeError());
    }
    auto endScope = scope.End();
    if (endScope.IsErr()) {
        return Result<DuctModalSurfaceResult>::Err(std::move(endScope).TakeError());
    }
    return Result<DuctModalSurfaceResult>::Ok(DuctModalSurfaceResult{
        .clickedActionId = actions.Unwrap().clickedActionId,
        .defaultFocusedActionId =
            ResolveModalActionId(desc.defaultFocusedAction, desc.primaryAction,
                                 desc.secondaryAction, desc.tertiaryAction),
        .confirmActionId = ResolveModalActionId(desc.confirmAction, desc.primaryAction,
                                                desc.secondaryAction, desc.tertiaryAction),
        .cancelActionId = ResolveModalActionId(desc.cancelAction, desc.primaryAction,
                                               desc.secondaryAction, desc.tertiaryAction),
    });
}

} // namespace duct::editor_widgets
