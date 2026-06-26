#include "engine/ui/editor_widgets/duct_viewport_chrome.h"

#include "engine/ui/dgui/dgui_widgets.h"
#include "engine/ui/editor_widgets/duct_widget_internal.h"

#include <imgui.h>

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

} // namespace

auto DuctViewportOverlay(const ui_runtime::UiDrawContext& ui, const DuctViewportOverlayDesc& desc)
    -> Result<DuctViewportOverlayResult> {
    auto size = detail::ValidateNonNegativeSize(desc.width, "DuctViewportOverlay");
    if (size.IsErr()) {
        return Result<DuctViewportOverlayResult>::Err(size.GetError(),
                                                      std::string(size.GetMessage()));
    }
    for (const DuctViewportOverlayBadgeDesc& badge : desc.badges) {
        auto valid = detail::ValidateStableLabel(badge.label, "DuctViewportOverlay badge");
        if (valid.IsErr()) {
            return Result<DuctViewportOverlayResult>::Err(valid.GetError(),
                                                          std::string(valid.GetMessage()));
        }
    }
    for (const DuctViewportOverlayStatDesc& stat : desc.stats) {
        auto label = detail::ValidateStableLabel(stat.label, "DuctViewportOverlay stat");
        if (label.IsErr()) {
            return Result<DuctViewportOverlayResult>::Err(label.GetError(),
                                                          std::string(label.GetMessage()));
        }
        auto value = detail::ValidateStableLabel(stat.value, "DuctViewportOverlay stat");
        if (value.IsErr()) {
            return Result<DuctViewportOverlayResult>::Err(value.GetError(),
                                                          std::string(value.GetMessage()));
        }
    }
    for (const DuctWidgetActionDesc& action : desc.actions) {
        auto valid = detail::ValidateAction(ui, action, "DuctViewportOverlay");
        if (valid.IsErr()) {
            return Result<DuctViewportOverlayResult>::Err(valid.GetError(),
                                                          std::string(valid.GetMessage()));
        }
    }

    auto context = detail::MakeDguiContext(ui, "DuctViewportOverlay");
    if (context.IsErr()) {
        return Result<DuctViewportOverlayResult>::Err(context.GetError(),
                                                      std::string(context.GetMessage()));
    }

    const ImGuiGroupScope group;
    for (std::size_t i = 0; i < desc.badges.size(); ++i) {
        const DuctViewportOverlayBadgeDesc& badge = desc.badges[i];
        auto drawn = dgui::StatusBadge(context.Unwrap(), dgui::DguiStatusBadgeDesc{
                                                             .label = badge.label,
                                                             .kind = dgui::DguiStatusKind::Neutral,
                                                         });
        if (drawn.IsErr()) {
            return Result<DuctViewportOverlayResult>::Err(drawn.GetError(),
                                                          std::string(drawn.GetMessage()));
        }
        if (i + 1 < desc.badges.size()) {
            ImGui::SameLine();
        }
    }
    for (const DuctViewportOverlayStatDesc& stat : desc.stats) {
        auto drawn = dgui::DenseRow(context.Unwrap(), dgui::DguiDenseRowDesc{
                                                          .label = stat.label,
                                                          .status = stat.value,
                                                          .width = desc.width,
                                                      });
        if (drawn.IsErr()) {
            return Result<DuctViewportOverlayResult>::Err(drawn.GetError(),
                                                          std::string(drawn.GetMessage()));
        }
    }

    DuctWidgetActionId clicked{};
    for (std::size_t i = 0; i < desc.actions.size(); ++i) {
        const DuctWidgetActionDesc& action = desc.actions[i];
        auto actionResult = detail::DrawActionButton(ui, action, "DuctViewportOverlay");
        if (actionResult.IsErr()) {
            return Result<DuctViewportOverlayResult>::Err(actionResult.GetError(),
                                                          std::string(actionResult.GetMessage()));
        }
        if (actionResult.Unwrap()) {
            clicked = action.actionId;
        }
        if (i + 1 < desc.actions.size()) {
            ImGui::SameLine();
        }
    }
    return Result<DuctViewportOverlayResult>::Ok(DuctViewportOverlayResult{
        .clickedActionId = clicked,
    });
}

} // namespace duct::editor_widgets
