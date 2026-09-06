#include "engine/ui/dgui/internal/dgui_native_interaction.h"

#include <imgui.h>

namespace duct::dgui::detail {

auto CaptureNativeInteraction(bool pressed, bool edited, bool disabled) noexcept
    -> DguiInteractionResult {
    const bool hovered = !disabled && ImGui::IsItemHovered();
    return DguiInteractionResult{
        .pressed = !disabled && pressed,
        .contextPressed = hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Right),
        .doublePressed = hovered && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left),
        .hovered = hovered,
        .active = !disabled && ImGui::IsItemActive(),
        .focused = !disabled && ImGui::IsItemFocused(),
        .edited = !disabled && (edited || ImGui::IsItemEdited()),
        .deactivated = !disabled && ImGui::IsItemDeactivated(),
        .deactivatedAfterEdit = !disabled && ImGui::IsItemDeactivatedAfterEdit(),
    };
}

auto CaptureActivatedNativeInteraction(bool edited, bool disabled) noexcept
    -> DguiInteractionResult {
    return CaptureNativeInteraction(ImGui::IsItemActivated(), edited, disabled);
}

auto SubmitNativeInvisibleButton(const char* nativeId, float width, float height,
                                 bool disabled) noexcept -> DguiInteractionResult {
    const bool pressed = ImGui::InvisibleButton(nativeId, ImVec2{width, height});
    return CaptureNativeInteraction(pressed, false, disabled);
}

auto CaptureNativePointerInteraction(bool hovered, bool disabled) noexcept
    -> DguiInteractionResult {
    const bool enabledHover = !disabled && hovered;
    return DguiInteractionResult{
        .pressed = enabledHover && ImGui::IsMouseClicked(ImGuiMouseButton_Left),
        .contextPressed = enabledHover && ImGui::IsMouseClicked(ImGuiMouseButton_Right),
        .doublePressed = enabledHover && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left),
        .hovered = enabledHover,
        .active = enabledHover && ImGui::IsMouseDown(ImGuiMouseButton_Left),
    };
}

auto NativeItemHovered() noexcept -> bool {
    return ImGui::IsItemHovered();
}

auto NativeItemActive() noexcept -> bool {
    return ImGui::IsItemActive();
}

auto NativeItemActivated() noexcept -> bool {
    return ImGui::IsItemActivated();
}

auto NativeItemEdited() noexcept -> bool {
    return ImGui::IsItemEdited();
}

auto NativeItemId() noexcept -> std::uint32_t {
    return static_cast<std::uint32_t>(ImGui::GetItemID());
}

} // namespace duct::dgui::detail
