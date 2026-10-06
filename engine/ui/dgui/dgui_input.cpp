#include "engine/ui/dgui/dgui_input.h"

#include "engine/core/error/result_macros.h"
#include "engine/ui/dgui/dgui_frame.h"
#include "engine/ui/dgui/internal/dgui_context_internal.h"
#include "engine/ui/dgui/internal/dgui_native_interaction.h"

#include <imgui.h>
#include <imgui_internal.h>

#include <utility>

namespace duct::dgui {

void detail::ContextAccess::RecordInputObservation(const Context& context,
                                                   InputObservation observation) {
    context.runtime_->inputObservations_.push_back(std::move(observation));
}

namespace {

[[nodiscard]] auto PointerHovered(Rect rect) -> bool {
    auto* window = ImGui::GetCurrentWindow();
    ImRect clipped{{rect.min.x, rect.min.y}, {rect.max.x, rect.max.y}};
    clipped.ClipWith(window->ClipRect);
    return ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows |
                                  ImGuiHoveredFlags_NoPopupHierarchy |
                                  ImGuiHoveredFlags_AllowWhenBlockedByActiveItem) &&
           clipped.Contains(ImGui::GetIO().MousePos);
}

} // namespace

auto ObserveInputScope(const Context& context, const InputScope& scope) -> Result<void> {
    if (!context.IsActive() || !scope.id.IsValid() || !HasActiveWindow(context)) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "DGUI input scope requires an active frame, window and identity",
                                 ErrorSubsystem::Editor);
    }
    auto* window = ImGui::GetCurrentWindow();
    ImRect rect{{scope.rect.min.x, scope.rect.min.y}, {scope.rect.max.x, scope.rect.max.y}};
    rect.ClipWith(window->ClipRect);
    const bool pressed = (scope.focusOnRelease && ImGui::IsMouseReleased(ImGuiMouseButton_Left)) ||
                         ImGui::IsMouseClicked(ImGuiMouseButton_Left) ||
                         ImGui::IsMouseClicked(ImGuiMouseButton_Right) ||
                         ImGui::IsMouseClicked(ImGuiMouseButton_Middle);
    const bool hovered = PointerHovered(scope.rect);
    detail::ContextAccess::RecordInputObservation(
        context, {.scope = std::string(scope.id.value),
                  .viewport = PlatformViewportId{window->Viewport->ID},
                  .focusRequested = scope.enabled && pressed && hovered,
                  .rect = {{rect.Min.x, rect.Min.y}, {rect.Max.x, rect.Max.y}}});
    return Result<void>::Ok();
}

auto QueryPointerHover(const Context& context, Rect rect) -> Result<bool> {
    if (!context.IsActive() || !HasActiveWindow(context)) {
        return Result<bool>::Err(ErrorCode::InvalidState,
                                 "DGUI pointer hover requires an active frame and window",
                                 ErrorSubsystem::Editor);
    }
    return Result<bool>::Ok(PointerHovered(rect));
}

auto ConsumeItemKey(const Context& context, Key key, bool repeat) -> Result<KeyPressResult> {
    if (!context.IsActive() || !HasActiveWindow(context)) {
        return Result<KeyPressResult>::Err(ErrorCode::InvalidState,
                                           "DGUI item key requires an active item frame",
                                           ErrorSubsystem::Editor);
    }
    const auto item = detail::NativeItemId();
    const auto interaction = detail::CaptureNativeInteraction(false);
    if (item == 0 || (!interaction.active && !interaction.focused && !interaction.deactivated)) {
        return Result<KeyPressResult>::Ok({});
    }
    ImGuiKey native = ImGuiKey_None;
    switch (key) {
    case Key::Escape:
        native = ImGuiKey_Escape;
        break;
    case Key::Enter:
        native = ImGuiKey_Enter;
        break;
    case Key::Tab:
        native = ImGuiKey_Tab;
        break;
    case Key::UpArrow:
        native = ImGuiKey_UpArrow;
        break;
    case Key::DownArrow:
        native = ImGuiKey_DownArrow;
        break;
    default:
        return Result<KeyPressResult>::Err(
            ErrorCode::InvalidData, "Unsupported DGUI item command key", ErrorSubsystem::Editor);
    }
    const auto flags = repeat ? ImGuiInputFlags_Repeat : ImGuiInputFlags_None;
    bool pressed = ImGui::IsKeyPressed(native, flags, item);
    // LockUntilRelease lives in ImGui's private flags enum; convert explicitly so the owner flags
    // stay in the public flag type without mixing enums in a conditional expression.
    ImGuiInputFlags ownerFlags = ImGuiInputFlags_None;
    if (pressed) {
        ownerFlags = static_cast<ImGuiInputFlags>(ImGuiInputFlags_LockUntilRelease);
    }
    if (key == Key::Enter) {
        pressed = pressed || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, flags, item);
        ImGui::SetKeyOwner(ImGuiKey_KeypadEnter, item, ownerFlags);
    }
    ImGui::SetKeyOwner(native, item, ownerFlags);
    return Result<KeyPressResult>::Ok({.pressed = pressed});
}

} // namespace duct::dgui
