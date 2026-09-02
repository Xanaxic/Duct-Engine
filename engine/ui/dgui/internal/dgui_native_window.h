#pragma once

#include <imgui.h>
#include <imgui_internal.h>

namespace duct::dgui::detail {

[[nodiscard]] inline auto ActiveNativeWindow() noexcept -> ImGuiWindow* {
    ImGuiContext* context = ImGui::GetCurrentContext();
    if (context == nullptr) {
        return nullptr;
    }
    return context->CurrentWindow;
}

[[nodiscard]] inline auto ActiveNativeDrawList() noexcept -> ImDrawList* {
    ImGuiWindow* window = ActiveNativeWindow();
    if (window == nullptr) {
        return nullptr;
    }
    return window->DrawList;
}

[[nodiscard]] inline auto HasActiveNativeWindow() noexcept -> bool {
    return ActiveNativeWindow() != nullptr;
}

} // namespace duct::dgui::detail
