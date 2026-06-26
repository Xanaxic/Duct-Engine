#include "engine/ui/editor_widgets/duct_project_widgets.h"

#include "engine/core/error/error_code.h"
#include "engine/ui/dgui/dgui_widgets.h"
#include "engine/ui/editor_widgets/duct_widget_internal.h"

#include <imgui.h>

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
    return Result<void>::Err(ErrorCode::InvalidData, "DuctProjectRow state is invalid");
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

auto DuctProjectRow(const ui_runtime::UiDrawContext& ui, const DuctProjectRowDesc& desc)
    -> Result<DuctProjectRowResult> {
    auto name = detail::ValidateStableLabel(desc.displayName, "DuctProjectRow");
    if (name.IsErr()) {
        return Result<DuctProjectRowResult>::Err(name.GetError(), std::string(name.GetMessage()));
    }
    auto path = detail::ValidateStableLabel(desc.path, "DuctProjectRow");
    if (path.IsErr()) {
        return Result<DuctProjectRowResult>::Err(path.GetError(), std::string(path.GetMessage()));
    }
    auto state = ValidateProjectState(desc.state);
    if (state.IsErr()) {
        return Result<DuctProjectRowResult>::Err(state.GetError(), std::string(state.GetMessage()));
    }
    auto size = detail::ValidateNonNegativeSize(desc.width, "DuctProjectRow");
    if (size.IsErr()) {
        return Result<DuctProjectRowResult>::Err(size.GetError(), std::string(size.GetMessage()));
    }
    if (IsValid(desc.favoriteActionId)) {
        auto icon =
            detail::ValidateIconRole(ui, imgui_theme::EditorIconRole::Pin, "DuctProjectRow");
        if (icon.IsErr()) {
            return Result<DuctProjectRowResult>::Err(icon.GetError(),
                                                     std::string(icon.GetMessage()));
        }
    }

    auto context = detail::MakeDguiContext(ui, "DuctProjectRow");
    if (context.IsErr()) {
        return Result<DuctProjectRowResult>::Err(context.GetError(),
                                                 std::string(context.GetMessage()));
    }

    const char* detailText = desc.lastOpenedText != nullptr && desc.lastOpenedText[0] != '\0'
                                 ? desc.lastOpenedText
                                 : desc.path;
    auto row = dgui::DenseRow(context.Unwrap(),
                              dgui::DguiDenseRowDesc{
                                  .label = desc.displayName,
                                  .detail = detailText,
                                  .status = ProjectStatusText(desc.state),
                                  .selected = desc.selected,
                                  .disabled = desc.disabled,
                                  .width = desc.width,
                                  .height = context.Unwrap().style.metrics.rowHeight * 1.35F,
                              });
    if (row.IsErr()) {
        return Result<DuctProjectRowResult>::Err(row.GetError(), std::string(row.GetMessage()));
    }

    DuctWidgetActionId clickedAction{};
    if (IsValid(desc.favoriteActionId)) {
        ImGui::SameLine();
        DuctWidgetActionDesc favoriteAction{
            .actionId = desc.favoriteActionId,
            .label = FavoriteLabel(desc.favorite),
            .disabled = desc.disabled,
            .iconOnly = true,
            .hasIcon = true,
            .iconRole = imgui_theme::EditorIconRole::Pin,
        };
        auto favorite = detail::DrawActionButton(ui, favoriteAction, "DuctProjectRow");
        if (favorite.IsErr()) {
            return Result<DuctProjectRowResult>::Err(favorite.GetError(),
                                                     std::string(favorite.GetMessage()));
        }
        if (favorite.Unwrap()) {
            clickedAction = desc.favoriteActionId;
        }
    }

    return Result<DuctProjectRowResult>::Ok(DuctProjectRowResult{
        .clicked = row.Unwrap().clicked,
        .hovered = row.Unwrap().hovered,
        .active = row.Unwrap().active,
        .clickedActionId = clickedAction,
    });
}

} // namespace duct::editor_widgets
