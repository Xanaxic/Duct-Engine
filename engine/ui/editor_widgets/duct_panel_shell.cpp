#include "engine/ui/editor_widgets/duct_panel_shell.h"

#include "engine/core/error/error_code.h"
#include "engine/ui/dgui/dgui_controls.h"
#include "engine/ui/dgui/dgui_draw.h"
#include "engine/ui/dgui/dgui_widgets.h"
#include "engine/ui/editor_widgets/duct_widget_internal.h"

#include <algorithm>
#include <cstddef>
#include <string>

namespace duct::editor_widgets {

namespace {

[[nodiscard]] auto StatusText(DuctPanelHeaderState state) noexcept -> const char* {
    switch (state) {
    case DuctPanelHeaderState::Active:
        return "Active";
    case DuctPanelHeaderState::Dirty:
        return "Dirty";
    case DuctPanelHeaderState::Error:
        return "Error";
    case DuctPanelHeaderState::Normal:
        break;
    }
    return nullptr;
}

[[nodiscard]] auto StatusKind(DuctPanelHeaderState state) noexcept -> dgui::DguiStatusKind {
    switch (state) {
    case DuctPanelHeaderState::Active:
        return dgui::DguiStatusKind::Success;
    case DuctPanelHeaderState::Dirty:
        return dgui::DguiStatusKind::Warning;
    case DuctPanelHeaderState::Error:
        return dgui::DguiStatusKind::Error;
    case DuctPanelHeaderState::Normal:
        break;
    }
    return dgui::DguiStatusKind::Neutral;
}

[[nodiscard]] auto ValidatePanelState(DuctPanelHeaderState state) -> Result<void> {
    switch (state) {
    case DuctPanelHeaderState::Normal:
    case DuctPanelHeaderState::Active:
    case DuctPanelHeaderState::Dirty:
    case DuctPanelHeaderState::Error:
        return Result<void>::Ok();
    }
    return Result<void>::Err(ErrorCode::InvalidData, "DuctPanelHeader state is invalid",
                             duct::ErrorSubsystem::Editor);
}

[[nodiscard]] auto RightRailWidth(const dgui::DguiContext& context, const DuctPanelHeaderDesc& desc)
    -> Result<float> {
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

    if (desc.state != DuctPanelHeaderState::Normal) {
        auto badgeWidth = detail::MeasureStatusBadgeWidth(context, StatusText(desc.state));
        if (badgeWidth.IsErr()) {
            return Result<float>::Err(std::move(badgeWidth).TakeError());
        }
        addItem(badgeWidth.Unwrap());
    }
    for (const DuctWidgetActionDesc& action : desc.actions) {
        auto actionWidth = detail::MeasureActionButtonWidth(context, action);
        if (actionWidth.IsErr()) {
            return Result<float>::Err(std::move(actionWidth).TakeError());
        }
        addItem(actionWidth.Unwrap());
    }

    return Result<float>::Ok(itemCount > 0 ? width + sameLineSpacing : 0.0F);
}

[[nodiscard]] auto DrawActions(const dgui::DguiContext& context,
                               std::span<const DuctWidgetActionDesc> actions, const char* owner,
                               bool hasPreviousItem) -> Result<DuctWidgetActionId> {
    DuctWidgetActionId clicked{};
    bool needsSameLine = hasPreviousItem;
    for (const DuctWidgetActionDesc& action : actions) {
        if (needsSameLine) {
            auto sameLine = dgui::NextInlineItem(context);
            if (sameLine.IsErr()) {
                return Result<DuctWidgetActionId>::Err(std::move(sameLine).TakeError());
            }
        }
        auto actionResult = detail::DrawActionButton(context, action, owner);
        if (actionResult.IsErr()) {
            return Result<DuctWidgetActionId>::Err(std::move(actionResult).TakeError());
        }
        if (actionResult.Unwrap()) {
            clicked = action.actionId;
        }
        needsSameLine = true;
    }
    return Result<DuctWidgetActionId>::Ok(clicked);
}

[[nodiscard]] auto DrawLeadingIcon(const dgui::DguiContext& context, ui_theme::EditorIconRole role,
                                   const char* owner) -> Result<void> {
    const float size = context.Style().metrics.rowHeight;
    auto cursor = dgui::CursorScreenPosition(context);
    if (cursor.IsErr()) {
        return duct::PropagateError(std::move(cursor).TakeError(),
                                    std::string(owner) + " cursor query failed");
    }
    const dgui::DguiRect rect{
        .min = cursor.Unwrap(),
        .max = dgui::DguiVec2{.x = cursor.Unwrap().x + size, .y = cursor.Unwrap().y + size},
    };
    auto icon = dgui::DrawIcon(context, role, rect, dgui::DguiTextRole::Secondary);
    if (icon.IsErr()) {
        return duct::PropagateError(std::move(icon).TakeError(),
                                    std::string(owner) + " icon draw failed");
    }
    auto dummy = dgui::Dummy(context, dgui::DguiVec2{.x = size, .y = size});
    if (dummy.IsErr()) {
        return dummy;
    }
    auto sameLine = dgui::NextInlineItem(context);
    if (sameLine.IsErr()) {
        return sameLine;
    }
    return Result<void>::Ok();
}

} // namespace

auto DuctPanelHeader(const dgui::DguiContext& context, const DuctPanelHeaderDesc& desc)
    -> Result<DuctPanelHeaderResult> {
    if (!desc.id.IsValid()) {
        return Result<DuctPanelHeaderResult>::Err(ErrorCode::InvalidData,
                                                  "DuctPanelHeader requires a stable DGUI id",
                                                  duct::ErrorSubsystem::Editor);
    }
    auto label = detail::ValidateStableLabel(desc.title, "DuctPanelHeader");
    if (label.IsErr()) {
        return Result<DuctPanelHeaderResult>::Err(std::move(label).TakeError());
    }
    auto size = detail::ValidateNonNegativeSize(desc.width, "DuctPanelHeader");
    if (size.IsErr()) {
        return Result<DuctPanelHeaderResult>::Err(std::move(size).TakeError());
    }
    auto state = ValidatePanelState(desc.state);
    if (state.IsErr()) {
        return Result<DuctPanelHeaderResult>::Err(std::move(state).TakeError());
    }
    if (desc.hasLeadingIcon) {
        auto icon = detail::ValidateIconRole(context, desc.leadingIconRole, "DuctPanelHeader");
        if (icon.IsErr()) {
            return Result<DuctPanelHeaderResult>::Err(std::move(icon).TakeError());
        }
    }
    for (const DuctWidgetActionDesc& action : desc.actions) {
        auto actionValid = detail::ValidateAction(context, action, "DuctPanelHeader");
        if (actionValid.IsErr()) {
            return Result<DuctPanelHeaderResult>::Err(std::move(actionValid).TakeError());
        }
    }

    auto validContext = detail::ValidateContext(context, "DuctPanelHeader");
    if (validContext.IsErr()) {
        return Result<DuctPanelHeaderResult>::Err(std::move(validContext).TakeError());
    }
    auto idScope = dgui::DguiIdScope::Begin(context, desc.id);
    if (idScope.IsErr()) {
        return Result<DuctPanelHeaderResult>::Err(std::move(idScope).TakeError());
    }
    auto scope = std::move(idScope).Unwrap();
    auto content = dgui::ContentRegionAvailable(context);
    if (content.IsErr()) {
        return Result<DuctPanelHeaderResult>::Err(std::move(content).TakeError());
    }
    const float baseWidth = desc.width > 0.0F ? desc.width : std::max(1.0F, content.Unwrap().x);
    const float leadingWidth =
        desc.hasLeadingIcon ? context.Style().metrics.rowHeight + context.Style().metrics.gapSm
                            : 0.0F;
    auto railWidth = RightRailWidth(context, desc);
    if (railWidth.IsErr()) {
        return Result<DuctPanelHeaderResult>::Err(std::move(railWidth).TakeError());
    }
    const float rowWidth = std::max(1.0F, baseWidth - leadingWidth - railWidth.Unwrap());

    auto groupResult = dgui::DguiGroupScope::Begin(context);
    if (groupResult.IsErr()) {
        return Result<DuctPanelHeaderResult>::Err(std::move(groupResult).TakeError());
    }
    auto group = std::move(groupResult).Unwrap();
    if (desc.hasLeadingIcon) {
        auto icon = DrawLeadingIcon(context, desc.leadingIconRole, "DuctPanelHeader");
        if (icon.IsErr()) {
            return Result<DuctPanelHeaderResult>::Err(std::move(icon).TakeError());
        }
    }
    auto row = dgui::DenseRow(context, dgui::DguiDenseRowDesc{
                                           .id = dgui::DguiId{.value = "row"},
                                           .label = desc.title,
                                           .detail = desc.subtitle,
                                           .selected = desc.state == DuctPanelHeaderState::Active,
                                           .width = rowWidth,
                                       });
    if (row.IsErr()) {
        return Result<DuctPanelHeaderResult>::Err(std::move(row).TakeError());
    }

    if (desc.state != DuctPanelHeaderState::Normal) {
        auto sameLine = dgui::NextInlineItem(context);
        if (sameLine.IsErr()) {
            return Result<DuctPanelHeaderResult>::Err(std::move(sameLine).TakeError());
        }
        auto badge = dgui::StatusBadge(context, dgui::DguiStatusBadgeDesc{
                                                    .label = StatusText(desc.state),
                                                    .kind = StatusKind(desc.state),
                                                });
        if (badge.IsErr()) {
            return Result<DuctPanelHeaderResult>::Err(std::move(badge).TakeError());
        }
    }

    auto actions = DrawActions(context, desc.actions, "DuctPanelHeader", true);
    if (actions.IsErr()) {
        return Result<DuctPanelHeaderResult>::Err(std::move(actions).TakeError());
    }

    auto endGroup = group.End();
    if (endGroup.IsErr()) {
        return Result<DuctPanelHeaderResult>::Err(std::move(endGroup).TakeError());
    }
    auto endScope = scope.End();
    if (endScope.IsErr()) {
        return Result<DuctPanelHeaderResult>::Err(std::move(endScope).TakeError());
    }
    return Result<DuctPanelHeaderResult>::Ok(DuctPanelHeaderResult{
        .hovered = row.Unwrap().hovered,
        .clickedActionId = actions.Unwrap(),
    });
}

auto DuctEmptyState(const dgui::DguiContext& context, const DuctEmptyStateDesc& desc)
    -> Result<DuctEmptyStateResult> {
    if (!desc.id.IsValid()) {
        return Result<DuctEmptyStateResult>::Err(ErrorCode::InvalidData,
                                                 "DuctEmptyState requires a stable DGUI id",
                                                 duct::ErrorSubsystem::Editor);
    }
    auto title = detail::ValidateStableLabel(desc.title, "DuctEmptyState");
    if (title.IsErr()) {
        return Result<DuctEmptyStateResult>::Err(std::move(title).TakeError());
    }
    auto size = detail::ValidateNonNegativeSize(desc.width, "DuctEmptyState");
    if (size.IsErr()) {
        return Result<DuctEmptyStateResult>::Err(std::move(size).TakeError());
    }
    if (desc.hasIcon) {
        auto icon = detail::ValidateIconRole(context, desc.iconRole, "DuctEmptyState");
        if (icon.IsErr()) {
            return Result<DuctEmptyStateResult>::Err(std::move(icon).TakeError());
        }
    }
    if (desc.primaryAction != nullptr) {
        auto valid = detail::ValidateAction(context, *desc.primaryAction, "DuctEmptyState");
        if (valid.IsErr()) {
            return Result<DuctEmptyStateResult>::Err(std::move(valid).TakeError());
        }
    }
    if (desc.secondaryAction != nullptr) {
        auto valid = detail::ValidateAction(context, *desc.secondaryAction, "DuctEmptyState");
        if (valid.IsErr()) {
            return Result<DuctEmptyStateResult>::Err(std::move(valid).TakeError());
        }
    }

    auto validContext = detail::ValidateContext(context, "DuctEmptyState");
    if (validContext.IsErr()) {
        return Result<DuctEmptyStateResult>::Err(std::move(validContext).TakeError());
    }
    auto idScope = dgui::DguiIdScope::Begin(context, desc.id);
    if (idScope.IsErr()) {
        return Result<DuctEmptyStateResult>::Err(std::move(idScope).TakeError());
    }
    auto scope = std::move(idScope).Unwrap();

    if (desc.hasIcon) {
        auto drawnIcon = DrawLeadingIcon(context, desc.iconRole, "DuctEmptyState");
        if (drawnIcon.IsErr()) {
            return Result<DuctEmptyStateResult>::Err(std::move(drawnIcon).TakeError());
        }
    }

    auto card = dgui::Card(context, dgui::DguiCardDesc{
                                        .id = dgui::DguiId{.value = "card"},
                                        .label = desc.title,
                                        .detail = desc.detail,
                                        .width = desc.width,
                                        .height = context.Style().metrics.rowHeight * 2.4F,
                                    });
    if (card.IsErr()) {
        return Result<DuctEmptyStateResult>::Err(std::move(card).TakeError());
    }

    DuctWidgetActionId clicked{};
    if (desc.primaryAction != nullptr) {
        auto primary = detail::DrawActionButton(context, *desc.primaryAction, "DuctEmptyState");
        if (primary.IsErr()) {
            return Result<DuctEmptyStateResult>::Err(std::move(primary).TakeError());
        }
        if (primary.Unwrap()) {
            clicked = desc.primaryAction->actionId;
        }
    }
    if (desc.secondaryAction != nullptr) {
        if (desc.primaryAction != nullptr) {
            auto sameLine = dgui::NextInlineItem(context);
            if (sameLine.IsErr()) {
                return Result<DuctEmptyStateResult>::Err(std::move(sameLine).TakeError());
            }
        }
        auto secondary = detail::DrawActionButton(context, *desc.secondaryAction, "DuctEmptyState");
        if (secondary.IsErr()) {
            return Result<DuctEmptyStateResult>::Err(std::move(secondary).TakeError());
        }
        if (secondary.Unwrap()) {
            clicked = desc.secondaryAction->actionId;
        }
    }

    auto endScope = scope.End();
    if (endScope.IsErr()) {
        return Result<DuctEmptyStateResult>::Err(std::move(endScope).TakeError());
    }
    return Result<DuctEmptyStateResult>::Ok(DuctEmptyStateResult{.clickedActionId = clicked});
}

} // namespace duct::editor_widgets
