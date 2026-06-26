#include "engine/ui/editor_widgets/duct_panel_shell.h"

#include "engine/core/error/error_code.h"
#include "engine/ui/dgui/dgui_draw.h"
#include "engine/ui/dgui/dgui_widgets.h"
#include "engine/ui/editor_widgets/duct_widget_internal.h"

#include <imgui.h>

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
    return Result<void>::Err(ErrorCode::InvalidData, "DuctPanelHeader state is invalid");
}

[[nodiscard]] auto DrawActions(const ui_runtime::UiDrawContext& ui,
                               std::span<const DuctWidgetActionDesc> actions, const char* owner)
    -> Result<DuctWidgetActionId> {
    DuctWidgetActionId clicked{};
    for (const DuctWidgetActionDesc& action : actions) {
        ImGui::SameLine();
        auto actionResult = detail::DrawActionButton(ui, action, owner);
        if (actionResult.IsErr()) {
            return Result<DuctWidgetActionId>::Err(actionResult.GetError(),
                                                   std::string(actionResult.GetMessage()));
        }
        if (actionResult.Unwrap()) {
            clicked = action.actionId;
        }
    }
    return Result<DuctWidgetActionId>::Ok(clicked);
}

[[nodiscard]] auto DrawLeadingIcon(const dgui::DguiContext& context,
                                   imgui_theme::EditorIconRole role, const char* owner)
    -> Result<void> {
    const float size = context.style.metrics.rowHeight;
    const ImVec2 min = ImGui::GetCursorScreenPos();
    const dgui::DguiRect rect{
        .min = dgui::DguiVec2{.x = min.x, .y = min.y},
        .max = dgui::DguiVec2{.x = min.x + size, .y = min.y + size},
    };
    auto icon = dgui::DrawIcon(context, role, rect, dgui::DguiTextRole::Secondary);
    if (icon.IsErr()) {
        return Result<void>::Err(icon.GetError(), std::string(owner) + " icon draw failed: " +
                                                      std::string(icon.GetMessage()));
    }
    ImGui::Dummy(ImVec2{size, size});
    ImGui::SameLine();
    return Result<void>::Ok();
}

} // namespace

auto DuctPanelHeader(const ui_runtime::UiDrawContext& ui, const DuctPanelHeaderDesc& desc)
    -> Result<DuctPanelHeaderResult> {
    auto label = detail::ValidateStableLabel(desc.title, "DuctPanelHeader");
    if (label.IsErr()) {
        return Result<DuctPanelHeaderResult>::Err(label.GetError(),
                                                  std::string(label.GetMessage()));
    }
    auto size = detail::ValidateNonNegativeSize(desc.width, "DuctPanelHeader");
    if (size.IsErr()) {
        return Result<DuctPanelHeaderResult>::Err(size.GetError(), std::string(size.GetMessage()));
    }
    auto state = ValidatePanelState(desc.state);
    if (state.IsErr()) {
        return Result<DuctPanelHeaderResult>::Err(state.GetError(),
                                                  std::string(state.GetMessage()));
    }
    if (desc.hasLeadingIcon) {
        auto icon = detail::ValidateIconRole(ui, desc.leadingIconRole, "DuctPanelHeader");
        if (icon.IsErr()) {
            return Result<DuctPanelHeaderResult>::Err(icon.GetError(),
                                                      std::string(icon.GetMessage()));
        }
    }
    for (const DuctWidgetActionDesc& action : desc.actions) {
        auto actionValid = detail::ValidateAction(ui, action, "DuctPanelHeader");
        if (actionValid.IsErr()) {
            return Result<DuctPanelHeaderResult>::Err(actionValid.GetError(),
                                                      std::string(actionValid.GetMessage()));
        }
    }

    auto context = detail::MakeDguiContext(ui, "DuctPanelHeader");
    if (context.IsErr()) {
        return Result<DuctPanelHeaderResult>::Err(context.GetError(),
                                                  std::string(context.GetMessage()));
    }

    if (desc.hasLeadingIcon) {
        auto icon = DrawLeadingIcon(context.Unwrap(), desc.leadingIconRole, "DuctPanelHeader");
        if (icon.IsErr()) {
            return Result<DuctPanelHeaderResult>::Err(icon.GetError(),
                                                      std::string(icon.GetMessage()));
        }
    }
    auto row =
        dgui::DenseRow(context.Unwrap(), dgui::DguiDenseRowDesc{
                                             .label = desc.title,
                                             .detail = desc.subtitle,
                                             .status = StatusText(desc.state),
                                             .selected = desc.state == DuctPanelHeaderState::Active,
                                             .width = desc.width,
                                         });
    if (row.IsErr()) {
        return Result<DuctPanelHeaderResult>::Err(row.GetError(), std::string(row.GetMessage()));
    }

    if (desc.state != DuctPanelHeaderState::Normal) {
        ImGui::SameLine();
        auto badge = dgui::StatusBadge(context.Unwrap(), dgui::DguiStatusBadgeDesc{
                                                             .label = StatusText(desc.state),
                                                             .kind = StatusKind(desc.state),
                                                         });
        if (badge.IsErr()) {
            return Result<DuctPanelHeaderResult>::Err(badge.GetError(),
                                                      std::string(badge.GetMessage()));
        }
    }

    auto actions = DrawActions(ui, desc.actions, "DuctPanelHeader");
    if (actions.IsErr()) {
        return Result<DuctPanelHeaderResult>::Err(actions.GetError(),
                                                  std::string(actions.GetMessage()));
    }

    return Result<DuctPanelHeaderResult>::Ok(DuctPanelHeaderResult{
        .hovered = row.Unwrap().hovered,
        .clickedActionId = actions.Unwrap(),
    });
}

auto DuctEmptyState(const ui_runtime::UiDrawContext& ui, const DuctEmptyStateDesc& desc)
    -> Result<DuctEmptyStateResult> {
    auto title = detail::ValidateStableLabel(desc.title, "DuctEmptyState");
    if (title.IsErr()) {
        return Result<DuctEmptyStateResult>::Err(title.GetError(), std::string(title.GetMessage()));
    }
    auto size = detail::ValidateNonNegativeSize(desc.width, "DuctEmptyState");
    if (size.IsErr()) {
        return Result<DuctEmptyStateResult>::Err(size.GetError(), std::string(size.GetMessage()));
    }
    auto icon = detail::ValidateIconRole(ui, desc.iconRole, "DuctEmptyState");
    if (icon.IsErr()) {
        return Result<DuctEmptyStateResult>::Err(icon.GetError(), std::string(icon.GetMessage()));
    }
    if (desc.primaryAction != nullptr) {
        auto valid = detail::ValidateAction(ui, *desc.primaryAction, "DuctEmptyState");
        if (valid.IsErr()) {
            return Result<DuctEmptyStateResult>::Err(valid.GetError(),
                                                     std::string(valid.GetMessage()));
        }
    }
    if (desc.secondaryAction != nullptr) {
        auto valid = detail::ValidateAction(ui, *desc.secondaryAction, "DuctEmptyState");
        if (valid.IsErr()) {
            return Result<DuctEmptyStateResult>::Err(valid.GetError(),
                                                     std::string(valid.GetMessage()));
        }
    }

    auto context = detail::MakeDguiContext(ui, "DuctEmptyState");
    if (context.IsErr()) {
        return Result<DuctEmptyStateResult>::Err(context.GetError(),
                                                 std::string(context.GetMessage()));
    }

    auto drawnIcon = DrawLeadingIcon(context.Unwrap(), desc.iconRole, "DuctEmptyState");
    if (drawnIcon.IsErr()) {
        return Result<DuctEmptyStateResult>::Err(drawnIcon.GetError(),
                                                 std::string(drawnIcon.GetMessage()));
    }

    auto card =
        dgui::Card(context.Unwrap(), dgui::DguiCardDesc{
                                         .label = desc.title,
                                         .detail = desc.detail,
                                         .width = desc.width,
                                         .height = context.Unwrap().style.metrics.rowHeight * 2.4F,
                                     });
    if (card.IsErr()) {
        return Result<DuctEmptyStateResult>::Err(card.GetError(), std::string(card.GetMessage()));
    }

    DuctWidgetActionId clicked{};
    if (desc.primaryAction != nullptr) {
        auto primary = detail::DrawActionButton(ui, *desc.primaryAction, "DuctEmptyState");
        if (primary.IsErr()) {
            return Result<DuctEmptyStateResult>::Err(primary.GetError(),
                                                     std::string(primary.GetMessage()));
        }
        if (primary.Unwrap()) {
            clicked = desc.primaryAction->actionId;
        }
    }
    if (desc.secondaryAction != nullptr) {
        if (desc.primaryAction != nullptr) {
            ImGui::SameLine();
        }
        auto secondary = detail::DrawActionButton(ui, *desc.secondaryAction, "DuctEmptyState");
        if (secondary.IsErr()) {
            return Result<DuctEmptyStateResult>::Err(secondary.GetError(),
                                                     std::string(secondary.GetMessage()));
        }
        if (secondary.Unwrap()) {
            clicked = desc.secondaryAction->actionId;
        }
    }

    return Result<DuctEmptyStateResult>::Ok(DuctEmptyStateResult{.clickedActionId = clicked});
}

} // namespace duct::editor_widgets
