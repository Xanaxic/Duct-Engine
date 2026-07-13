#include "engine/ui/editor_widgets/duct_viewport_chrome.h"

#include "engine/ui/dgui/dgui_controls.h"
#include "engine/ui/dgui/dgui_widgets.h"
#include "engine/ui/editor_widgets/duct_widget_internal.h"

#include <cstddef>
#include <string>

namespace duct::editor_widgets {

auto DuctViewportOverlay(const dgui::DguiContext& context, const DuctViewportOverlayDesc& desc)
    -> Result<DuctViewportOverlayResult> {
    if (!desc.id.IsValid()) {
        return Result<DuctViewportOverlayResult>::Err(
            ErrorCode::InvalidData, "DuctViewportOverlay requires a stable DGUI id",
            duct::ErrorSubsystem::Editor);
    }
    auto size = detail::ValidateNonNegativeSize(desc.width, "DuctViewportOverlay");
    if (size.IsErr()) {
        return Result<DuctViewportOverlayResult>::Err(std::move(size).TakeError());
    }
    for (const DuctViewportOverlayBadgeDesc& badge : desc.badges) {
        auto valid = detail::ValidateStableLabel(badge.label, "DuctViewportOverlay badge");
        if (valid.IsErr()) {
            return Result<DuctViewportOverlayResult>::Err(std::move(valid).TakeError());
        }
    }
    for (const DuctViewportOverlayStatDesc& stat : desc.stats) {
        if (!stat.id.IsValid()) {
            return Result<DuctViewportOverlayResult>::Err(
                ErrorCode::InvalidData, "DuctViewportOverlay stat requires a stable DGUI id",
                duct::ErrorSubsystem::Editor);
        }
        auto label = detail::ValidateStableLabel(stat.label, "DuctViewportOverlay stat");
        if (label.IsErr()) {
            return Result<DuctViewportOverlayResult>::Err(std::move(label).TakeError());
        }
        auto value = detail::ValidateStableLabel(stat.value, "DuctViewportOverlay stat");
        if (value.IsErr()) {
            return Result<DuctViewportOverlayResult>::Err(std::move(value).TakeError());
        }
    }
    for (const DuctWidgetActionDesc& action : desc.actions) {
        auto valid = detail::ValidateAction(context, action, "DuctViewportOverlay");
        if (valid.IsErr()) {
            return Result<DuctViewportOverlayResult>::Err(std::move(valid).TakeError());
        }
    }

    auto validContext = detail::ValidateContext(context, "DuctViewportOverlay");
    if (validContext.IsErr()) {
        return Result<DuctViewportOverlayResult>::Err(std::move(validContext).TakeError());
    }
    auto idScope = dgui::DguiIdScope::Begin(context, desc.id);
    if (idScope.IsErr()) {
        return Result<DuctViewportOverlayResult>::Err(std::move(idScope).TakeError());
    }
    auto scope = std::move(idScope).Unwrap();

    auto groupResult = dgui::DguiGroupScope::Begin(context);
    if (groupResult.IsErr()) {
        return Result<DuctViewportOverlayResult>::Err(std::move(groupResult).TakeError());
    }
    auto group = std::move(groupResult).Unwrap();
    for (std::size_t i = 0; i < desc.badges.size(); ++i) {
        const DuctViewportOverlayBadgeDesc& badge = desc.badges[i];
        auto drawn = dgui::StatusBadge(context, dgui::DguiStatusBadgeDesc{
                                                    .label = badge.label,
                                                    .kind = dgui::DguiStatusKind::Neutral,
                                                });
        if (drawn.IsErr()) {
            return Result<DuctViewportOverlayResult>::Err(std::move(drawn).TakeError());
        }
        if (i + 1 < desc.badges.size()) {
            auto sameLine = dgui::NextInlineItem(context);
            if (sameLine.IsErr()) {
                return Result<DuctViewportOverlayResult>::Err(std::move(sameLine).TakeError());
            }
        }
    }
    for (const DuctViewportOverlayStatDesc& stat : desc.stats) {
        auto drawn = dgui::DenseRow(context, dgui::DguiDenseRowDesc{
                                                 .id = stat.id,
                                                 .label = stat.label,
                                                 .status = stat.value,
                                                 .width = desc.width,
                                             });
        if (drawn.IsErr()) {
            return Result<DuctViewportOverlayResult>::Err(std::move(drawn).TakeError());
        }
    }

    DuctWidgetActionId clicked{};
    for (std::size_t i = 0; i < desc.actions.size(); ++i) {
        const DuctWidgetActionDesc& action = desc.actions[i];
        auto actionResult = detail::DrawActionButton(context, action, "DuctViewportOverlay");
        if (actionResult.IsErr()) {
            return Result<DuctViewportOverlayResult>::Err(std::move(actionResult).TakeError());
        }
        if (actionResult.Unwrap()) {
            clicked = action.actionId;
        }
        if (i + 1 < desc.actions.size()) {
            auto sameLine = dgui::NextInlineItem(context);
            if (sameLine.IsErr()) {
                return Result<DuctViewportOverlayResult>::Err(std::move(sameLine).TakeError());
            }
        }
    }
    auto endGroup = group.End();
    if (endGroup.IsErr()) {
        return Result<DuctViewportOverlayResult>::Err(std::move(endGroup).TakeError());
    }
    auto endScope = scope.End();
    if (endScope.IsErr()) {
        return Result<DuctViewportOverlayResult>::Err(std::move(endScope).TakeError());
    }
    return Result<DuctViewportOverlayResult>::Ok(DuctViewportOverlayResult{
        .clickedActionId = clicked,
    });
}

} // namespace duct::editor_widgets
