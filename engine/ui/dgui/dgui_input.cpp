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

auto QueryDwell(const Context& context, Id id, bool hovered, bool focused, double seconds)
    -> Result<bool> {
    if (!context.IsActive() || !id.IsValid() || !HasActiveWindow(context)) {
        return Result<bool>::Err(ErrorCode::InvalidState, "DGUI dwell requires a target and window",
                                 ErrorSubsystem::Editor);
    }
    return detail::ContextAccess::Dwell(context, id, hovered, focused, seconds);
}

auto detail::ContextAccess::Dwell(const Context& context, Id id, bool hovered, bool focused,
                                  double seconds) -> Result<bool> {
    DUCT_TRY_ASSIGN(const auto input, QueryInputState(context));
    const auto& native = *ImGui::GetCurrentContext();
    auto& dwell = context.runtime_->dwell_;
    const auto key =
        ImGui::GetCurrentWindow()->GetID(id.value.data(), id.value.data() + id.value.size());
    const bool keyboard = focused && native.NavHighlightItemUnderNav;
    const bool keyboardOwnsDwell =
        native.NavHighlightItemUnderNav && dwell.keyboard && native.FrameCount - dwell.frame <= 1;
    const bool eligible = keyboard ? !input.textInputActive
                                   : !keyboardOwnsDwell && hovered && input.pointerHoverAllowed &&
                                         input.pointerPositionValid;
    if (!eligible || !input.applicationFocused || input.primaryPointerDown ||
        input.middlePointerDown || input.secondaryPointerDown || input.primaryPointerPressed ||
        input.middlePointerPressed || input.secondaryPointerPressed || input.scrollDelta.x != 0 ||
        input.scrollDelta.y != 0 ||
        (!input.textInputActive && native.ActiveIdSource == ImGuiInputSource_Mouse &&
         native.ActiveId != 0)) {
        if (dwell.id == key)
            dwell = {};
        return Result<bool>::Ok(false);
    }
    const bool continuous =
        dwell.id == key && native.FrameCount - dwell.frame <= 1 && dwell.keyboard == keyboard;
    if (!continuous)
        dwell = {.id = key,
                 .startPointer = input.pointerPosition,
                 .since = native.Time,
                 .keyboard = keyboard};
    dwell.frame = native.FrameCount;
    for (const ImGuiInputEvent& event : native.InputEventsTrail) {
        if (event.Type == ImGuiInputEventType_Key && event.Key.Down &&
            ImGui::IsKeyboardKey(event.Key.Key)) {
            dwell.dismissed |= event.Key.Key == ImGuiKey_Escape;
            dwell.ready = false;
            dwell.since = native.Time;
        }
    }
    const float dx = input.pointerPosition.x - dwell.startPointer.x;
    const float dy = input.pointerPosition.y - dwell.startPointer.y;
    if (!keyboard && !dwell.ready && dx * dx + dy * dy > 4.0F) {
        dwell.startPointer = input.pointerPosition;
        dwell.since = native.Time;
    }
    dwell.ready = !dwell.dismissed && native.Time - dwell.since >= seconds;
    return Result<bool>::Ok(dwell.ready);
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
    case Key::RightArrow:
        native = ImGuiKey_RightArrow;
        break;
    case Key::L:
        native = ImGuiKey_L;
        break;
    case Key::R:
        native = ImGuiKey_R;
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
