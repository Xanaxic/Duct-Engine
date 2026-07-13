#include "engine/ui/editor_widgets/duct_project_widgets.h"

#include "engine/core/error/error_code.h"
#include "engine/ui/dgui/dgui_controls.h"
#include "engine/ui/dgui/dgui_widgets.h"
#include "engine/ui/editor_widgets/duct_widget_internal.h"

#include <string>

namespace duct::editor_widgets {

namespace {

[[nodiscard]] auto ValidateProjectState(DuctProjectRowState state) -> Result<void> {
    switch (state) {
    case DuctProjectRowState::Valid:
    case DuctProjectRowState::Missing:
    case DuctProjectRowState::Corrupt:
        return Result<void>::Ok();
    }
    return Result<void>::Err(ErrorCode::InvalidData, "DuctProjectRow state is invalid",
                             duct::ErrorSubsystem::Editor);
}

[[nodiscard]] auto ProjectStatusText(DuctProjectRowState state) noexcept -> const char* {
    switch (state) {
    case DuctProjectRowState::Missing:
        return "Missing";
    case DuctProjectRowState::Corrupt:
        return "Corrupt";
    case DuctProjectRowState::Valid:
        break;
    }
    return "Ready";
}

[[nodiscard]] auto FavoriteLabel(bool favorite) noexcept -> const char* {
    return favorite ? "Unpin" : "Pin";
}

} // namespace

auto DuctProjectRow(const dgui::DguiContext& context, const DuctProjectRowDesc& desc)
    -> Result<DuctProjectRowResult> {
    auto name = detail::ValidateStableLabel(desc.displayName, "DuctProjectRow");
    if (name.IsErr()) {
        return Result<DuctProjectRowResult>::Err(name.GetError());
    }
    auto path = detail::ValidateStableLabel(desc.path, "DuctProjectRow");
    if (path.IsErr()) {
        return Result<DuctProjectRowResult>::Err(path.GetError());
    }
    auto state = ValidateProjectState(desc.state);
    if (state.IsErr()) {
        return Result<DuctProjectRowResult>::Err(state.GetError());
    }
    auto size = detail::ValidateNonNegativeSize(desc.width, "DuctProjectRow");
    if (size.IsErr()) {
        return Result<DuctProjectRowResult>::Err(size.GetError());
    }
    auto validContext = detail::ValidateContext(context, "DuctProjectRow");
    if (validContext.IsErr()) {
        return Result<DuctProjectRowResult>::Err(validContext.GetError());
    }
    if (!desc.id.IsValid()) {
        return Result<DuctProjectRowResult>::Err(ErrorCode::InvalidData,
                                                 "DuctProjectRow requires a stable DGUI id",
                                                 duct::ErrorSubsystem::Editor);
    }

    auto rowScope = dgui::DguiIdScope::Begin(context, desc.id);
    if (rowScope.IsErr()) {
        return Result<DuctProjectRowResult>::Err(rowScope.GetError());
    }
    auto scope = std::move(rowScope).Unwrap();

    const char* detailText = desc.lastOpenedText != nullptr && desc.lastOpenedText[0] != '\0'
                                 ? desc.lastOpenedText
                                 : desc.path;
    auto row = dgui::DenseRow(context, dgui::DguiDenseRowDesc{
                                           .id = dgui::DguiId{.value = "row"},
                                           .label = desc.displayName,
                                           .detail = detailText,
                                           .status = ProjectStatusText(desc.state),
                                           .selected = desc.selected,
                                           .disabled = desc.disabled,
                                           .width = desc.width,
                                           .height = context.Style().metrics.rowHeight * 1.35F,
                                       });
    if (row.IsErr()) {
        return Result<DuctProjectRowResult>::Err(row.GetError());
    }

    DuctWidgetActionId clickedAction{};
    if (IsValid(desc.favoriteActionId)) {
        auto sameLine = dgui::NextInlineItem(context);
        if (sameLine.IsErr()) {
            return Result<DuctProjectRowResult>::Err(sameLine.GetError());
        }
        DuctWidgetActionDesc favoriteAction{
            .actionId = desc.favoriteActionId,
            .label = FavoriteLabel(desc.favorite),
            .disabled = desc.disabled,
        };
        auto favorite = detail::DrawActionButton(context, favoriteAction, "DuctProjectRow");
        if (favorite.IsErr()) {
            return Result<DuctProjectRowResult>::Err(favorite.GetError());
        }
        if (favorite.Unwrap()) {
            clickedAction = desc.favoriteActionId;
        }
    }

    auto closed = scope.End();
    if (closed.IsErr()) {
        return Result<DuctProjectRowResult>::Err(closed.GetError());
    }

    return Result<DuctProjectRowResult>::Ok(DuctProjectRowResult{
        .clicked = row.Unwrap().pressed,
        .doublePressed = row.Unwrap().doublePressed,
        .hovered = row.Unwrap().hovered,
        .active = row.Unwrap().active,
        .clickedActionId = clickedAction,
    });
}

} // namespace duct::editor_widgets
