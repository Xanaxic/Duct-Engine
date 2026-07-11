#pragma once

#include <imgui.h>
#include <imgui_internal.h>

namespace duct::dgui::detail {

[[nodiscard]] inline auto ActiveNativeDrawList() noexcept -> ImDrawList* {
    ImGuiContext* context = ImGui::GetCurrentContext();
    if (context == nullptr || context->CurrentWindow == nullptr) {
        return nullptr;
    }
    return context->CurrentWindow->DrawList;
}

[[nodiscard]] inline auto HasActiveNativeWindow() noexcept -> bool {
    return ActiveNativeDrawList() != nullptr;
}

} // namespace duct::dgui::detail
