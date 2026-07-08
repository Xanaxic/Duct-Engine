#include "engine/ui/editor_widgets/duct_feedback.h"

#include "engine/core/error/error_code.h"
#include "engine/ui/dgui/dgui_widgets.h"
#include "engine/ui/editor_widgets/duct_widget_internal.h"

#include <imgui.h>

#include <algorithm>
#include <cstddef>
#include <string>

namespace duct::editor_widgets {

namespace {

class ImGuiGroupScope {
  public:
    ImGuiGroupScope() { ImGui::BeginGroup(); }
    ~ImGuiGroupScope() { ImGui::EndGroup(); }

    ImGuiGroupScope(const ImGuiGroupScope&) = delete;
    auto operator=(const ImGuiGroupScope&) -> ImGuiGroupScope& = delete;
};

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
    const float sameLineSpacing = ImGui::GetStyle().ItemSpacing.x;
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
DrawOptionalActions(const ui_runtime::UiDrawContext& ui, const DuctWidgetActionDesc* primary,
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
            ImGui::SameLine();
        }
        auto result = detail::DrawActionButton(ui, *entry.action, owner);
        if (result.IsErr()) {
            return Result<DuctWidgetActionId>::Err(result.GetError(),
                                                   std::string(result.GetMessage()));
        }
        if (entry.slot == defaultFocusedAction) {
            ImGui::SetItemDefaultFocus();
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

auto DuctFeedbackBanner(const ui_runtime::UiDrawContext& ui, const DuctFeedbackBannerDesc& desc)
    -> Result<DuctFeedbackBannerResult> {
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
        auto action = detail::ValidateAction(ui, *desc.action, "DuctFeedbackBanner");
        if (action.IsErr()) {
            return Result<DuctFeedbackBannerResult>::Err(action.GetError(),
                                                         std::string(action.GetMessage()));
        }
    }

    auto context = detail::MakeDguiContext(ui, "DuctFeedbackBanner");
    if (context.IsErr()) {
        return Result<DuctFeedbackBannerResult>::Err(context.GetError(),
                                                     std::string(context.GetMessage()));
    }
    const dgui::DguiContext& dguiContext = context.Unwrap();
    const float baseWidth =
        desc.width > 0.0F ? desc.width : std::max(1.0F, ImGui::GetContentRegionAvail().x);
    auto railWidth = FeedbackRailWidth(dguiContext, severityLabel, desc.action);
    if (railWidth.IsErr()) {
        return Result<DuctFeedbackBannerResult>::Err(railWidth.GetError(),
                                                     std::string(railWidth.GetMessage()));
    }
    const float rowWidth = std::max(1.0F, baseWidth - railWidth.Unwrap());

    const ImGuiGroupScope group;
    auto row = dgui::DenseRow(dguiContext, dgui::DguiDenseRowDesc{
                                               .label = desc.message,
                                               .status = " ",
                                               .width = rowWidth,
                                           });
    if (row.IsErr()) {
        return Result<DuctFeedbackBannerResult>::Err(row.GetError(), std::string(row.GetMessage()));
    }
    ImGui::SameLine();
    auto badge = dgui::StatusBadge(dguiContext, dgui::DguiStatusBadgeDesc{
                                                    .label = severityLabel,
                                                    .kind = ToStatusKind(desc.kind),
                                                });
    if (badge.IsErr()) {
        return Result<DuctFeedbackBannerResult>::Err(badge.GetError(),
                                                     std::string(badge.GetMessage()));
    }

    DuctWidgetActionId clicked{};
    if (desc.action != nullptr) {
        ImGui::SameLine();
        auto action = detail::DrawActionButton(ui, *desc.action, "DuctFeedbackBanner");
        if (action.IsErr()) {
            return Result<DuctFeedbackBannerResult>::Err(action.GetError(),
                                                         std::string(action.GetMessage()));
        }
        if (action.Unwrap()) {
            clicked = desc.action->actionId;
        }
    }

    return Result<DuctFeedbackBannerResult>::Ok(
        DuctFeedbackBannerResult{.clickedActionId = clicked});
}

auto DuctToastStack(const ui_runtime::UiDrawContext& ui, const DuctToastStackDesc& desc)
    -> Result<void> {
    auto size = detail::ValidateNonNegativeSize(desc.width, "DuctToastStack");
    if (size.IsErr()) {
        return size;
    }
    auto context = detail::MakeDguiContext(ui, "DuctToastStack");
    if (context.IsErr()) {
        return Result<void>::Err(context.GetError(), std::string(context.GetMessage()));
    }
    for (const DuctToastDesc& toast : desc.toasts) {
        auto kind = ValidateFeedbackKind(toast.kind);
        if (kind.IsErr()) {
            return kind;
        }
        auto message = detail::ValidateStableLabel(toast.message, "DuctToastStack");
        if (message.IsErr()) {
            return message;
        }
        auto card =
            dgui::Card(context.Unwrap(), dgui::DguiCardDesc{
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

auto DuctModalSurface(const ui_runtime::UiDrawContext& ui, const DuctModalSurfaceDesc& desc)
    -> Result<DuctModalSurfaceResult> {
    auto title = detail::ValidateStableLabel(desc.title, "DuctModalSurface");
    if (title.IsErr()) {
        return Result<DuctModalSurfaceResult>::Err(title.GetError(),
                                                   std::string(title.GetMessage()));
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
        auto valid = detail::ValidateAction(ui, *desc.primaryAction, "DuctModalSurface");
        if (valid.IsErr()) {
            return Result<DuctModalSurfaceResult>::Err(valid.GetError(),
                                                       std::string(valid.GetMessage()));
        }
    }
    if (desc.secondaryAction != nullptr) {
        auto valid = detail::ValidateAction(ui, *desc.secondaryAction, "DuctModalSurface");
        if (valid.IsErr()) {
            return Result<DuctModalSurfaceResult>::Err(valid.GetError(),
                                                       std::string(valid.GetMessage()));
        }
    }
    if (desc.tertiaryAction != nullptr) {
        auto valid = detail::ValidateAction(ui, *desc.tertiaryAction, "DuctModalSurface");
        if (valid.IsErr()) {
            return Result<DuctModalSurfaceResult>::Err(valid.GetError(),
                                                       std::string(valid.GetMessage()));
        }
    }

    auto context = detail::MakeDguiContext(ui, "DuctModalSurface");
    if (context.IsErr()) {
        return Result<DuctModalSurfaceResult>::Err(context.GetError(),
                                                   std::string(context.GetMessage()));
    }
    auto card =
        dgui::Card(context.Unwrap(), dgui::DguiCardDesc{
                                         .label = desc.title,
                                         .detail = desc.message,
                                         .selected = desc.danger,
                                         .width = desc.width,
                                         .height = context.Unwrap().style.metrics.rowHeight * 2.8F,
                                     });
    if (card.IsErr()) {
        return Result<DuctModalSurfaceResult>::Err(card.GetError(), std::string(card.GetMessage()));
    }

    auto actions =
        DrawOptionalActions(ui, desc.primaryAction, desc.secondaryAction, desc.tertiaryAction,
                            desc.defaultFocusedAction, "DuctModalSurface");
    if (actions.IsErr()) {
        return Result<DuctModalSurfaceResult>::Err(actions.GetError(),
                                                   std::string(actions.GetMessage()));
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
