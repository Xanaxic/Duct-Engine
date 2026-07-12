#include "engine/ui/editor_widgets/duct_feedback.h"

#include "engine/core/error/error_code.h"
#include "engine/ui/dgui/dgui_controls.h"
#include "engine/ui/dgui/dgui_widgets.h"
#include "engine/ui/editor_widgets/duct_widget_internal.h"

#include <algorithm>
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
    return Result<void>::Err(ErrorCode::InvalidData, "DuctFeedback kind is invalid");
}

[[nodiscard]] auto ToStatusKind(DuctFeedbackKind kind) noexcept -> dgui::DguiStatusKind {
    switch (kind) {
    case DuctFeedbackKind::Warning:
        return dgui::DguiStatusKind::Warning;
    case DuctFeedbackKind::Error:
        return dgui::DguiStatusKind::Error;
    case DuctFeedbackKind::Success:
        return dgui::DguiStatusKind::Success;
    case DuctFeedbackKind::Info:
        break;
    }
    return dgui::DguiStatusKind::Neutral;
}

[[nodiscard]] auto DefaultSeverityLabel(DuctFeedbackKind kind) noexcept -> const char* {
    switch (kind) {
    case DuctFeedbackKind::Warning:
        return "Warning";
    case DuctFeedbackKind::Error:
        return "Error";
    case DuctFeedbackKind::Success:
        return "Success";
    case DuctFeedbackKind::Info:
        break;
    }
    return "Info";
}

[[nodiscard]] auto FeedbackRailWidth(const dgui::DguiContext& context, const char* severityLabel,
                                     const DuctWidgetActionDesc* action) -> Result<float> {
    const float sameLineSpacing = context.Style().metrics.gapSm;
    float width = 0.0F;
    std::size_t itemCount = 0;

    auto addItem = [&](float itemWidth) {
        if (itemCount > 0) {
            width += sameLineSpacing;
        }
        width += itemWidth;
        ++itemCount;
    };

    auto badgeWidth = detail::MeasureStatusBadgeWidth(context, severityLabel);
    if (badgeWidth.IsErr()) {
        return Result<float>::Err(badgeWidth.GetError(), std::string(badgeWidth.GetMessage()));
    }
    addItem(badgeWidth.Unwrap());
    if (action != nullptr) {
        auto actionWidth = detail::MeasureActionButtonWidth(context, *action);
        if (actionWidth.IsErr()) {
            return Result<float>::Err(actionWidth.GetError(),
                                      std::string(actionWidth.GetMessage()));
        }
        addItem(actionWidth.Unwrap());
    }

    return Result<float>::Ok(itemCount > 0 ? width + sameLineSpacing : 0.0F);
}

[[nodiscard]] auto
DrawOptionalActions(const dgui::DguiContext& context, const DuctWidgetActionDesc* primary,
                    const DuctWidgetActionDesc* secondary, const DuctWidgetActionDesc* tertiary,
                    DuctModalSurfaceActionSlot defaultFocusedAction, const char* owner)
    -> Result<DuctWidgetActionId> {
    DuctWidgetActionId clicked{};
    struct ModalActionEntry {
        DuctModalSurfaceActionSlot slot = DuctModalSurfaceActionSlot::None;
        const DuctWidgetActionDesc* action = nullptr;
    };
    const ModalActionEntry actions[] = {
        ModalActionEntry{.slot = DuctModalSurfaceActionSlot::Primary, .action = primary},
        ModalActionEntry{.slot = DuctModalSurfaceActionSlot::Secondary, .action = secondary},
        ModalActionEntry{.slot = DuctModalSurfaceActionSlot::Tertiary, .action = tertiary},
    };
    bool drewAction = false;
    for (const auto& entry : actions) {
        if (entry.action == nullptr) {
            continue;
        }
        if (drewAction) {
            auto sameLine = dgui::NextInlineItem(context);
            if (sameLine.IsErr()) {
                return Result<DuctWidgetActionId>::Err(sameLine.GetError(),
                                                       std::string(sameLine.GetMessage()));
            }
        }
        auto result = detail::DrawActionButton(context, *entry.action, owner);
        if (result.IsErr()) {
            return Result<DuctWidgetActionId>::Err(result.GetError(),
                                                   std::string(result.GetMessage()));
        }
        if (entry.slot == defaultFocusedAction) {
            auto focus = dgui::SetItemDefaultFocus(context);
            if (focus.IsErr()) {
                return Result<DuctWidgetActionId>::Err(focus.GetError(),
                                                       std::string(focus.GetMessage()));
            }
        }
        if (result.Unwrap()) {
            clicked = entry.action->actionId;
        }
        drewAction = true;
    }
    return Result<DuctWidgetActionId>::Ok(clicked);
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
                             std::string("DuctModalSurface ") + label + " slot is invalid");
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

auto DuctFeedbackBanner(const dgui::DguiContext& context, const DuctFeedbackBannerDesc& desc)
    -> Result<DuctFeedbackBannerResult> {
    if (!desc.id.IsValid()) {
        return Result<DuctFeedbackBannerResult>::Err(
            ErrorCode::InvalidData, "DuctFeedbackBanner requires a stable DGUI id");
    }
    auto kind = ValidateFeedbackKind(desc.kind);
    if (kind.IsErr()) {
        return Result<DuctFeedbackBannerResult>::Err(kind.GetError(),
                                                     std::string(kind.GetMessage()));
    }
    auto message = detail::ValidateStableLabel(desc.message, "DuctFeedbackBanner");
    if (message.IsErr()) {
        return Result<DuctFeedbackBannerResult>::Err(message.GetError(),
                                                     std::string(message.GetMessage()));
    }
    const char* severityLabel =
        desc.severityLabel != nullptr ? desc.severityLabel : DefaultSeverityLabel(desc.kind);
    auto severity = detail::ValidateStableLabel(severityLabel, "DuctFeedbackBanner severity");
    if (severity.IsErr()) {
        return Result<DuctFeedbackBannerResult>::Err(severity.GetError(),
                                                     std::string(severity.GetMessage()));
    }
    auto size = detail::ValidateNonNegativeSize(desc.width, "DuctFeedbackBanner");
    if (size.IsErr()) {
        return Result<DuctFeedbackBannerResult>::Err(size.GetError(),
                                                     std::string(size.GetMessage()));
    }
    if (desc.action != nullptr) {
        auto action = detail::ValidateAction(context, *desc.action, "DuctFeedbackBanner");
        if (action.IsErr()) {
            return Result<DuctFeedbackBannerResult>::Err(action.GetError(),
                                                         std::string(action.GetMessage()));
        }
    }

    auto validContext = detail::ValidateContext(context, "DuctFeedbackBanner");
    if (validContext.IsErr()) {
        return Result<DuctFeedbackBannerResult>::Err(validContext.GetError(),
                                                     std::string(validContext.GetMessage()));
    }
    auto idScope = dgui::DguiIdScope::Begin(context, desc.id);
    if (idScope.IsErr()) {
        return Result<DuctFeedbackBannerResult>::Err(idScope.GetError(),
                                                     std::string(idScope.GetMessage()));
    }
    auto scope = std::move(idScope).Unwrap();
    auto content = dgui::ContentRegionAvailable(context);
    if (content.IsErr()) {
        return Result<DuctFeedbackBannerResult>::Err(content.GetError(),
                                                     std::string(content.GetMessage()));
    }
    const float baseWidth = desc.width > 0.0F ? desc.width : std::max(1.0F, content.Unwrap().x);
    auto railWidth = FeedbackRailWidth(context, severityLabel, desc.action);
    if (railWidth.IsErr()) {
        return Result<DuctFeedbackBannerResult>::Err(railWidth.GetError(),
                                                     std::string(railWidth.GetMessage()));
    }
    const float rowWidth = std::max(1.0F, baseWidth - railWidth.Unwrap());

    auto groupResult = dgui::DguiGroupScope::Begin(context);
    if (groupResult.IsErr()) {
        return Result<DuctFeedbackBannerResult>::Err(groupResult.GetError(),
                                                     std::string(groupResult.GetMessage()));
    }
    auto group = std::move(groupResult).Unwrap();
    auto row = dgui::DenseRow(context, dgui::DguiDenseRowDesc{
                                           .id = dgui::DguiId{.value = "row"},
                                           .label = desc.message,
                                           .status = " ",
                                           .width = rowWidth,
                                       });
    if (row.IsErr()) {
        return Result<DuctFeedbackBannerResult>::Err(row.GetError(), std::string(row.GetMessage()));
    }
    auto sameLine = dgui::NextInlineItem(context);
    if (sameLine.IsErr()) {
        return Result<DuctFeedbackBannerResult>::Err(sameLine.GetError(),
                                                     std::string(sameLine.GetMessage()));
    }
    auto badge = dgui::StatusBadge(context, dgui::DguiStatusBadgeDesc{
                                                .label = severityLabel,
                                                .kind = ToStatusKind(desc.kind),
                                            });
    if (badge.IsErr()) {
        return Result<DuctFeedbackBannerResult>::Err(badge.GetError(),
                                                     std::string(badge.GetMessage()));
    }

    DuctWidgetActionId clicked{};
    if (desc.action != nullptr) {
        auto actionSameLine = dgui::NextInlineItem(context);
        if (actionSameLine.IsErr()) {
            return Result<DuctFeedbackBannerResult>::Err(actionSameLine.GetError(),
                                                         std::string(actionSameLine.GetMessage()));
        }
        auto action = detail::DrawActionButton(context, *desc.action, "DuctFeedbackBanner");
        if (action.IsErr()) {
            return Result<DuctFeedbackBannerResult>::Err(action.GetError(),
                                                         std::string(action.GetMessage()));
        }
        if (action.Unwrap()) {
            clicked = desc.action->actionId;
        }
    }

    auto endGroup = group.End();
    if (endGroup.IsErr()) {
        return Result<DuctFeedbackBannerResult>::Err(endGroup.GetError(),
                                                     std::string(endGroup.GetMessage()));
    }
    auto endScope = scope.End();
    if (endScope.IsErr()) {
        return Result<DuctFeedbackBannerResult>::Err(endScope.GetError(),
                                                     std::string(endScope.GetMessage()));
    }
    return Result<DuctFeedbackBannerResult>::Ok(
        DuctFeedbackBannerResult{.clickedActionId = clicked});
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
                                     "DuctToastStack toast requires a stable DGUI id");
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
            return Result<void>::Err(card.GetError(), std::string(card.GetMessage()));
        }
    }
    return Result<void>::Ok();
}

auto DuctModalSurface(const dgui::DguiContext& context, const DuctModalSurfaceDesc& desc)
    -> Result<DuctModalSurfaceResult> {
    if (!desc.id.IsValid()) {
        return Result<DuctModalSurfaceResult>::Err(ErrorCode::InvalidData,
                                                   "DuctModalSurface requires a stable DGUI id");
    }
    auto title = detail::ValidateStableLabel(desc.title, "DuctModalSurface");
    if (title.IsErr()) {
        return Result<DuctModalSurfaceResult>::Err(title.GetError(),
                                                   std::string(title.GetMessage()));
    }
    auto message = detail::ValidateStableLabel(desc.message, "DuctModalSurface");
    if (message.IsErr()) {
        return Result<DuctModalSurfaceResult>::Err(message.GetError(),
                                                   std::string(message.GetMessage()));
    }
    auto size = detail::ValidateNonNegativeSize(desc.width, "DuctModalSurface");
    if (size.IsErr()) {
        return Result<DuctModalSurfaceResult>::Err(size.GetError(), std::string(size.GetMessage()));
    }
    if (desc.activeModalDepth != 1) {
        return Result<DuctModalSurfaceResult>::Err(
            ErrorCode::InvalidData,
            "DuctModalSurface modal stacking requires an explicit product policy");
    }
    if (auto slot = ValidateModalActionSlot(desc.defaultFocusedAction, "default focus");
        slot.IsErr()) {
        return Result<DuctModalSurfaceResult>::Err(slot.GetError(), std::string(slot.GetMessage()));
    }
    if (auto slot = ValidateModalActionSlot(desc.confirmAction, "confirm"); slot.IsErr()) {
        return Result<DuctModalSurfaceResult>::Err(slot.GetError(), std::string(slot.GetMessage()));
    }
    if (auto slot = ValidateModalActionSlot(desc.cancelAction, "cancel"); slot.IsErr()) {
        return Result<DuctModalSurfaceResult>::Err(slot.GetError(), std::string(slot.GetMessage()));
    }
    if (desc.primaryAction != nullptr) {
        auto valid = detail::ValidateAction(context, *desc.primaryAction, "DuctModalSurface");
        if (valid.IsErr()) {
            return Result<DuctModalSurfaceResult>::Err(valid.GetError(),
                                                       std::string(valid.GetMessage()));
        }
    }
    if (desc.secondaryAction != nullptr) {
        auto valid = detail::ValidateAction(context, *desc.secondaryAction, "DuctModalSurface");
        if (valid.IsErr()) {
            return Result<DuctModalSurfaceResult>::Err(valid.GetError(),
                                                       std::string(valid.GetMessage()));
        }
    }
    if (desc.tertiaryAction != nullptr) {
        auto valid = detail::ValidateAction(context, *desc.tertiaryAction, "DuctModalSurface");
        if (valid.IsErr()) {
            return Result<DuctModalSurfaceResult>::Err(valid.GetError(),
                                                       std::string(valid.GetMessage()));
        }
    }

    auto validContext = detail::ValidateContext(context, "DuctModalSurface");
    if (validContext.IsErr()) {
        return Result<DuctModalSurfaceResult>::Err(validContext.GetError(),
                                                   std::string(validContext.GetMessage()));
    }
    auto idScope = dgui::DguiIdScope::Begin(context, desc.id);
    if (idScope.IsErr()) {
        return Result<DuctModalSurfaceResult>::Err(idScope.GetError(),
                                                   std::string(idScope.GetMessage()));
    }
    auto scope = std::move(idScope).Unwrap();
    auto heading = dgui::SeparatorText(context, desc.title);
    if (heading.IsErr()) {
        return Result<DuctModalSurfaceResult>::Err(heading.GetError(),
                                                   std::string(heading.GetMessage()));
    }
    auto detail = dgui::TextWrapped(context, desc.message);
    if (detail.IsErr()) {
        return Result<DuctModalSurfaceResult>::Err(detail.GetError(),
                                                   std::string(detail.GetMessage()));
    }
    if (desc.danger) {
        auto severity =
            dgui::TextLabel(context, "Action failed. Review the details and try again.");
        if (severity.IsErr()) {
            return Result<DuctModalSurfaceResult>::Err(severity.GetError(),
                                                       std::string(severity.GetMessage()));
        }
    }
    auto spacing = dgui::Spacing(context);
    if (spacing.IsErr()) {
        return Result<DuctModalSurfaceResult>::Err(spacing.GetError(),
                                                   std::string(spacing.GetMessage()));
    }

    auto actions =
        DrawOptionalActions(context, desc.primaryAction, desc.secondaryAction, desc.tertiaryAction,
                            desc.defaultFocusedAction, "DuctModalSurface");
    if (actions.IsErr()) {
        return Result<DuctModalSurfaceResult>::Err(actions.GetError(),
                                                   std::string(actions.GetMessage()));
    }
    auto endScope = scope.End();
    if (endScope.IsErr()) {
        return Result<DuctModalSurfaceResult>::Err(endScope.GetError(),
                                                   std::string(endScope.GetMessage()));
    }
    return Result<DuctModalSurfaceResult>::Ok(DuctModalSurfaceResult{
        .clickedActionId = actions.Unwrap(),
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
