#include "engine/ui/dgui/dgui_controls.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/ui/dgui/dgui_frame.h"
#include "engine/ui/dgui/dgui_layout.h"
#include "engine/ui/dgui/internal/dgui_context_internal.h"
#include "engine/ui/dgui/internal/dgui_native_font.h"
#include "engine/ui/dgui/internal/dgui_native_interaction.h"
#include "engine/ui/dgui/internal/dgui_native_style.h"
#include "engine/ui/dgui/internal/dgui_native_window.h"
#include "engine/ui/ui_theme/ui_theme.h"

#include <imgui.h>
#include <imgui_internal.h>

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <limits>
#include <optional>
#include <string>
#include <utility>

namespace duct::dgui {

namespace {
struct ResolvedControlFont {
    ui_theme::FontBinding binding{};
    ImFont* nativeFont = nullptr;
};

[[nodiscard]] auto ValidateContext(const Context& context, bool requireWindow) -> Result<void> {
    if (!context.IsActive() || ImGui::GetCurrentContext() == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DGUI control requires an active frame context",
                                 duct::ErrorSubsystem::Editor);
    }
    if (requireWindow && !detail::HasActiveNativeWindow()) {
        return Result<void>::Err(ErrorCode::InvalidState, "DGUI control requires an active window",
                                 duct::ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto ValidateMenuLabel(std::string_view label, std::string_view owner)
    -> Result<void> {
    if (label.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData, std::string(owner) + " requires a label",
                                 duct::ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto ValidateTreeNodeDesc(const TreeNodeDesc& desc) -> Result<void> {
    if (!desc.id.IsValid()) {
        return Result<void>::Err(ErrorCode::InvalidData, "DGUI tree node requires an ID",
                                 duct::ErrorSubsystem::Editor);
    }
    if (desc.label.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData, "DGUI tree node requires a label",
                                 duct::ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto ValidateStableId(std::string_view stableId, std::string_view owner)
    -> Result<void> {
    if (stableId.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 std::string(owner) + " requires a stable ID",
                                 duct::ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto ValidateId(Id id, std::string_view owner) -> Result<void> {
    if (!id.IsValid()) {
        return Result<void>::Err(ErrorCode::InvalidData, std::string(owner) + " requires an ID",
                                 duct::ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto ValidateTextInputFont(const TextInputFontSource& source, std::string_view owner)
    -> Result<void> {
    if (const auto* role = std::get_if<ui_theme::FontRole>(&source)) {
        if (static_cast<std::size_t>(*role) >= ui_theme::kFontRoleCount) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     std::string(owner) + " font role is out of range",
                                     duct::ErrorSubsystem::Editor);
        }
        return Result<void>::Ok();
    }
    if (const auto* binding = std::get_if<ui_theme::FontBinding>(&source)) {
        if (!binding->handle.IsValid() || !std::isfinite(binding->sizePx) ||
            binding->sizePx <= 0.0F) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     std::string(owner) + " font binding is invalid",
                                     duct::ErrorSubsystem::Editor);
        }
        return Result<void>::Ok();
    }
    return Result<void>::Err(ErrorCode::InvalidData, std::string(owner) + " font source is invalid",
                             duct::ErrorSubsystem::Editor);
}

[[nodiscard]] auto ValidateTextInputDesc(const TextInputDesc& desc) -> Result<void> {
    auto id = ValidateId(desc.id, "DGUI text input");
    if (id.IsErr()) {
        return id;
    }
    if (desc.buffer == nullptr || desc.bufferSize == 0U) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DGUI text input requires a writable buffer",
                                 duct::ErrorSubsystem::Editor);
    }
    if (!std::isfinite(desc.width) || desc.width < 0.0F) {
        return Result<void>::Err(ErrorCode::InvalidData, "DGUI text input width is invalid",
                                 duct::ErrorSubsystem::Editor);
    }
    if (desc.multiline &&
        (!std::isfinite(desc.multilineSize.x) || !std::isfinite(desc.multilineSize.y) ||
         desc.multilineSize.x <= 0.0F || desc.multilineSize.y <= 0.0F)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DGUI multiline text input size is invalid",
                                 duct::ErrorSubsystem::Editor);
    }
    return ValidateTextInputFont(desc.font, "DGUI text input");
}

[[nodiscard]] auto ValidateTextInputDesc(const DynamicTextInputDesc& desc) -> Result<void> {
    auto id = ValidateId(desc.id, "DGUI dynamic text input");
    if (id.IsErr()) {
        return id;
    }
    if (desc.value == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DGUI dynamic text input requires owned string storage",
                                 duct::ErrorSubsystem::Editor);
    }
    if (!std::isfinite(desc.width) || desc.width < 0.0F) {
        return Result<void>::Err(ErrorCode::InvalidData, "DGUI dynamic text input width is invalid",
                                 duct::ErrorSubsystem::Editor);
    }
    return ValidateTextInputFont(desc.font, "DGUI dynamic text input");
}

struct DynamicTextInputCallbackData {
    std::string* value = nullptr;
};

int ResizeDynamicTextInput(ImGuiInputTextCallbackData* callback) {
    auto* data = static_cast<DynamicTextInputCallbackData*>(callback->UserData);
    data->value->resize(static_cast<std::size_t>(callback->BufTextLen));
    callback->Buf = data->value->data();
    return 0;
}

[[nodiscard]] auto ResolveControlFont(const Context& context, ui_theme::FontRole role,
                                      std::string_view owner) -> Result<ResolvedControlFont> {
    const auto* ui = detail::ContextAccess::DrawContext(context);
    if (ui == nullptr || ui->theme == nullptr) {
        return Result<ResolvedControlFont>::Err(ErrorCode::InvalidData,
                                                std::string(owner) + " requires a theme store",
                                                duct::ErrorSubsystem::Editor);
    }
    auto font = ui_theme::TryFont(*ui->theme, role);
    if (font.IsErr()) {
        return Result<ResolvedControlFont>::Err(std::move(font).TakeError());
    }
    const ui_theme::FontBinding binding = font.Unwrap();
    if (!binding.handle.IsValid() || binding.sizePx <= 0.0F || !std::isfinite(binding.sizePx)) {
        return Result<ResolvedControlFont>::Err(
            ErrorCode::InvalidData, std::string(owner) + " resolved an invalid font binding",
            duct::ErrorSubsystem::Editor);
    }
    return detail::ResolveNativeFont(binding.handle, owner).Map([&](auto nativeFont) {
        return ResolvedControlFont{
            .binding = binding,
            .nativeFont = nativeFont,
        };
    });
}

[[nodiscard]] auto ResolveTextInputFont(const Context& context, const TextInputFontSource& source,
                                        std::string_view owner) -> Result<ResolvedControlFont> {
    if (const auto* role = std::get_if<ui_theme::FontRole>(&source)) {
        return ResolveControlFont(context, *role, owner);
    }
    if (const auto* binding = std::get_if<ui_theme::FontBinding>(&source)) {
        return detail::ResolveNativeFont(binding->handle, owner).Map([&](auto nativeFont) {
            return ResolvedControlFont{
                .binding = *binding,
                .nativeFont = nativeFont,
            };
        });
    }
    return Result<ResolvedControlFont>::Err(ErrorCode::InvalidData,
                                            std::string(owner) + " font source is invalid",
                                            duct::ErrorSubsystem::Editor);
}

class ScopedControlFont final {
  public:
    ScopedControlFont(ImFont* nativeFont, float sizePx) { ImGui::PushFont(nativeFont, sizePx); }
    ~ScopedControlFont() { ImGui::PopFont(); }

    ScopedControlFont(const ScopedControlFont&) = delete;
    auto operator=(const ScopedControlFont&) -> ScopedControlFont& = delete;
    ScopedControlFont(ScopedControlFont&&) = delete;
    auto operator=(ScopedControlFont&&) -> ScopedControlFont& = delete;
};

[[nodiscard]] auto ValidateChildDesc(const ChildDesc& desc) -> Result<void> {
    auto id = ValidateStableId(desc.stableId, "DGUI child scope");
    if (id.IsErr()) {
        return id;
    }
    if (!std::isfinite(desc.size.x) || !std::isfinite(desc.size.y) || desc.size.x <= 0.0F ||
        desc.size.y <= 0.0F) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DGUI child scope requires a finite non-empty size",
                                 duct::ErrorSubsystem::Editor);
    }
    if (!desc.verticalScrollbarSemanticTarget.empty()) {
        auto targetId = ValidateStableId(desc.verticalScrollbarSemanticTarget,
                                         "DGUI child vertical scrollbar semantic target");
        if (targetId.IsErr()) {
            return targetId;
        }
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto ResolveVerticalScrollbarThumb() -> std::optional<Rect> {
    ImGuiWindow* window = ImGui::GetCurrentWindow();
    if (window == nullptr || !window->ScrollbarY) {
        return std::nullopt;
    }

    const ImRect frameRect = ImGui::GetWindowScrollbarRect(window, ImGuiAxis_Y);
    const float frameWidth = frameRect.GetWidth();
    const float frameHeight = frameRect.GetHeight();
    if (frameWidth <= 0.0F || frameHeight <= 0.0F) {
        return std::nullopt;
    }

    const ImGuiStyle& style = ImGui::GetStyle();
    ImRect trackRect = frameRect;
    const float padding =
        IM_TRUNC(ImMin(style.ScrollbarPadding, ImMin(frameWidth, frameHeight) * 0.5F));
    trackRect.Expand(-padding);
    const float trackHeight = trackRect.GetHeight();
    if (trackHeight < 1.0F) {
        return std::nullopt;
    }

    const ImS64 visibleHeight =
        static_cast<ImS64>(window->InnerRect.Max.y - window->InnerRect.Min.y);
    const ImS64 contentHeight =
        static_cast<ImS64>(window->ContentSize.y + window->WindowPadding.y * 2.0F);
    const ImS64 windowHeight = ImMax(ImMax(contentHeight, visibleHeight), static_cast<ImS64>(1));
    const float thumbMinimumHeight = ImMin(trackHeight, style.GrabMinSize);
    const float thumbHeight = static_cast<float>(static_cast<int>(ImClamp(
        trackHeight * (static_cast<float>(visibleHeight) / static_cast<float>(windowHeight)),
        thumbMinimumHeight, trackHeight)));
    const ImS64 scrollMaximum = ImMax(static_cast<ImS64>(1), contentHeight - visibleHeight);
    const float scrollRatio = ImSaturate(static_cast<float>(static_cast<ImS64>(window->Scroll.y)) /
                                         static_cast<float>(scrollMaximum));
    const float thumbOffset = scrollRatio * (trackHeight - thumbHeight);

    return Rect{
        .min = Vec2{trackRect.Min.x, trackRect.Min.y + thumbOffset},
        .max = Vec2{trackRect.Max.x, trackRect.Min.y + thumbOffset + thumbHeight},
    };
}

[[nodiscard]] auto ValidateEditIdentity(Id id, std::string_view label, std::string_view owner)
    -> Result<void> {
    auto validId = ValidateId(id, owner);
    if (validId.IsErr()) {
        return validId;
    }
    if (label.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData, std::string(owner) + " requires a label",
                                 duct::ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto NativeLabel(std::string_view label, std::string_view nativeId) -> std::string {
    return std::string(label) + "###" + std::string(nativeId);
}

[[nodiscard]] auto ToImVec2(Vec2 value) noexcept -> ImVec2 {
    return ImVec2{value.x, value.y};
}

[[nodiscard]] auto ValidateFiniteNonNegativeVec2(Vec2 value, std::string_view owner)
    -> Result<void> {
    if (!std::isfinite(value.x) || !std::isfinite(value.y) || value.x < 0.0F || value.y < 0.0F) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 std::string(owner) + " must be finite and non-negative",
                                 duct::ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto ValidatePopupDesc(const PopupDesc& desc) -> Result<void> {
    if (!std::isfinite(desc.initialSize.x) || !std::isfinite(desc.initialSize.y) ||
        desc.initialSize.x < 0.0F || desc.initialSize.y < 0.0F) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DGUI popup initial size must be finite and non-negative",
                                 duct::ErrorSubsystem::Editor);
    }
    if ((desc.initialSize.x == 0.0F) != (desc.initialSize.y == 0.0F)) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "DGUI popup initial size must provide both dimensions or neither dimension",
            duct::ErrorSubsystem::Editor);
    }
    if (desc.anchor && (!IsFiniteNonEmptyRect(*desc.anchor) || desc.initialSize.x <= 0)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "Anchored popup requires finite bounds and an explicit size",
                                 ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

void ApplyPopupDefaultKeys(const PopupDesc& desc, PopupInteraction& interaction) {
    // Only the innermost popup may accept its default keys. An active native text field
    // owns its edit/submit/cancel keys and must finish before the popup can handle them.
    const bool innermost = GImGui->BeginPopupStack.Size == GImGui->OpenPopupStack.Size;
    const bool textEditing = GImGui->ActiveId != 0 && GImGui->InputTextState.ID == GImGui->ActiveId;
    const auto consume = [&](ImGuiKey key) {
        if (!innermost || textEditing ||
            !ImGui::IsKeyPressed(key, ImGuiInputFlags_None, ImGuiKeyOwner_NoOwner))
            return false;
        ImGui::SetKeyOwner(key, ImGui::GetCurrentWindow()->ID,
                           static_cast<ImGuiInputFlags>(ImGuiInputFlags_LockUntilRelease));
        return true;
    };
    interaction.escapePressed = desc.closeOnEscape && consume(ImGuiKey_Escape);
    interaction.enterPressed = desc.activateDefaultActionOnEnter &&
                               (consume(ImGuiKey_Enter) || consume(ImGuiKey_KeypadEnter));
    if (interaction.escapePressed) {
        ImGui::CloseCurrentPopup();
    }
}

void ApplyPopupPlacement(const PopupDesc& desc) {
    if (desc.anchor) {
        const auto* owner = ImGui::GetWindowViewport();
        const ImVec2 upper{owner->WorkPos.x + owner->WorkSize.x,
                           owner->WorkPos.y + owner->WorkSize.y};
        const ImVec2 size{std::min(desc.initialSize.x, owner->WorkSize.x),
                          std::min(desc.initialSize.y, owner->WorkSize.y)};
        auto position = ToImVec2(desc.anchor->min);
        position.y = desc.anchor->max.y;
        if (position.y + size.y > upper.y)
            position.y = desc.anchor->min.y - size.y;
        position.x =
            std::clamp(position.x, owner->WorkPos.x, std::max(owner->WorkPos.x, upper.x - size.x));
        position.y =
            std::clamp(position.y, owner->WorkPos.y, std::max(owner->WorkPos.y, upper.y - size.y));
        // Monitor-wide automatic popup placement can create a new OS window in multi-viewport
        // mode. Pin both ownership and position before Begin, including non-zero desktop origins.
        ImGui::SetNextWindowViewport(owner->ID);
        ImGui::SetNextWindowPos(position);
        ImGui::SetNextWindowSizeConstraints({0, 0}, owner->WorkSize);
        ImGui::SetNextWindowSize(size);
    } else if (desc.initialSize.x > 0.0F) {
        ImGui::SetNextWindowSize(ToImVec2(desc.initialSize), ImGuiCond_Appearing);
    }
}

[[nodiscard]] auto NativePopupLabel(const PopupDesc& desc) -> std::string {
    if (desc.title.empty()) {
        return std::string(desc.stableId);
    }
    return std::string(desc.title) + "###" + std::string(desc.stableId);
}

[[nodiscard]] auto ScopeFrameAlive(const Context* context) noexcept -> bool {
    return context != nullptr && context->IsActive();
}

void RecordScopeUnwindFailure(const Context* context, Result<void> ended) noexcept {
    if (ended.IsOk() || context == nullptr) {
        return;
    }
    detail::ContextAccess::RecordScopeCleanupFailure(*context, std::move(ended));
}
} // namespace

auto HasActiveWindow(const Context& context) noexcept -> bool {
    return context.IsActive() && ImGui::GetCurrentContext() != nullptr &&
           detail::HasActiveNativeWindow();
}

auto CursorScreenPosition(const Context& context) -> Result<Vec2> {
    auto valid = ValidateContext(context, true);
    if (valid.IsErr())
        return Result<Vec2>::Err(std::move(valid).TakeError());
    const ImVec2 value = ImGui::GetCursorScreenPos();
    return Result<Vec2>::Ok(Vec2{value.x, value.y});
}

auto ContentRegionAvailable(const Context& context) -> Result<Vec2> {
    auto valid = ValidateContext(context, true);
    if (valid.IsErr())
        return Result<Vec2>::Err(std::move(valid).TakeError());
    const ImVec2 value = ImGui::GetContentRegionAvail();
    return Result<Vec2>::Ok(Vec2{value.x, value.y});
}

auto LastItemRect(const Context& context) -> Result<Rect> {
    auto valid = ValidateContext(context, true);
    if (valid.IsErr())
        return Result<Rect>::Err(std::move(valid).TakeError());
    const ImVec2 min = ImGui::GetItemRectMin();
    const ImVec2 max = ImGui::GetItemRectMax();
    return Result<Rect>::Ok(Rect{{min.x, min.y}, {max.x, max.y}});
}

auto CurrentFramebufferScale(const Context& context) -> Result<float> {
    auto valid = ValidateContext(context, false);
    if (valid.IsErr())
        return Result<float>::Err(std::move(valid).TakeError());
    const auto* ui = detail::ContextAccess::DrawContext(context);
    if (ui == nullptr) {
        return Result<float>::Err(ErrorCode::InvalidState,
                                  "DGUI current framebuffer scale requires an active context",
                                  duct::ErrorSubsystem::Editor);
    }
    const float scale = ui->scale.framebufferScale;
    if (!std::isfinite(scale) || scale <= 0.0F) {
        return Result<float>::Err(ErrorCode::InvalidData,
                                  "DGUI framebuffer scale must be positive and finite",
                                  duct::ErrorSubsystem::Editor);
    }
    return Result<float>::Ok(scale);
}

auto ItemHovered(const Context& context) noexcept -> bool {
    return HasActiveWindow(context) && detail::NativeItemHovered();
}
auto ItemActive(const Context& context) noexcept -> bool {
    return HasActiveWindow(context) && detail::NativeItemActive();
}
auto ItemActivated(const Context& context) noexcept -> bool {
    return HasActiveWindow(context) && detail::NativeItemActivated();
}
auto ItemEdited(const Context& context) noexcept -> bool {
    return HasActiveWindow(context) && detail::NativeItemEdited();
}
auto ItemId(const Context& context) noexcept -> std::uint32_t {
    return HasActiveWindow(context) ? detail::NativeItemId() : 0;
}

auto Dummy(const Context& context, Vec2 size) -> Result<void> {
    auto valid = ValidateContext(context, true);
    if (valid.IsErr())
        return valid;
    auto sizeValid = ValidateFiniteNonNegativeVec2(size, "DGUI dummy item size");
    if (sizeValid.IsErr())
        return sizeValid;
    ImGui::Dummy(ImVec2{size.x, size.y});
    return Result<void>::Ok();
}
auto Spacing(const Context& context) -> Result<void> {
    auto valid = ValidateContext(context, true);
    if (valid.IsErr())
        return valid;
    ImGui::Spacing();
    return Result<void>::Ok();
}
auto NextInlineItem(const Context& context) -> Result<void> {
    auto valid = ValidateContext(context, true);
    if (valid.IsErr())
        return valid;
    ImGui::SameLine();
    return Result<void>::Ok();
}
auto SetNextItemWidth(const Context& context, float width) -> Result<void> {
    auto valid = ValidateContext(context, true);
    if (valid.IsErr())
        return valid;
    if (!std::isfinite(width) || width < 0.0F) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DGUI next item width must be finite and non-negative",
                                 duct::ErrorSubsystem::Editor);
    }
    ImGui::SetNextItemWidth(width);
    return Result<void>::Ok();
}
auto SetNextWindowPosition(const Context& context, Vec2 position) -> Result<void> {
    auto valid = ValidateContext(context, true);
    if (valid.IsErr())
        return valid;
    if (!std::isfinite(position.x) || !std::isfinite(position.y)) {
        return Result<void>::Err(ErrorCode::InvalidData, "DGUI next window position must be finite",
                                 duct::ErrorSubsystem::Editor);
    }
    ImGui::SetNextWindowPos(ToImVec2(position), ImGuiCond_Always);
    return Result<void>::Ok();
}
auto SetNextWindowSize(const Context& context, Vec2 size) -> Result<void> {
    auto valid = ValidateContext(context, true);
    if (valid.IsErr())
        return valid;
    auto sizeValid = ValidateFiniteNonNegativeVec2(size, "DGUI next window size");
    if (sizeValid.IsErr())
        return sizeValid;
    ImGui::SetNextWindowSize(ToImVec2(size), ImGuiCond_Always);
    return Result<void>::Ok();
}
auto SetItemDefaultFocus(const Context& context) -> Result<void> {
    auto valid = ValidateContext(context, true);
    if (valid.IsErr())
        return valid;
    ImGui::SetItemDefaultFocus();
    return Result<void>::Ok();
}
auto SetCursorScreenPosition(const Context& context, Vec2 position) -> Result<void> {
    auto valid = ValidateContext(context, true);
    if (valid.IsErr())
        return valid;
    if (!std::isfinite(position.x) || !std::isfinite(position.y)) {
        return Result<void>::Err(ErrorCode::InvalidData, "DGUI cursor position must be finite",
                                 duct::ErrorSubsystem::Editor);
    }
    ImGui::SetCursorScreenPos(ImVec2{position.x, position.y});
    return Result<void>::Ok();
}

auto SetPointerCursorShape(const Context& context, PointerCursorShape shape) -> Result<void> {
    auto valid = ValidateContext(context, false);
    if (valid.IsErr()) {
        return valid;
    }

    ImGuiMouseCursor nativeShape = ImGuiMouseCursor_Arrow;
    switch (shape) {
    case PointerCursorShape::Arrow:
        break;
    case PointerCursorShape::ResizeNorthSouth:
        nativeShape = ImGuiMouseCursor_ResizeNS;
        break;
    case PointerCursorShape::ResizeEastWest:
        nativeShape = ImGuiMouseCursor_ResizeEW;
        break;
    case PointerCursorShape::ResizeAll:
        nativeShape = ImGuiMouseCursor_ResizeAll;
        break;
    case PointerCursorShape::NotAllowed:
        nativeShape = ImGuiMouseCursor_NotAllowed;
        break;
    default:
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DGUI pointer cursor shape is out of range",
                                 duct::ErrorSubsystem::Editor);
    }
    ImGui::SetMouseCursor(nativeShape);
    return Result<void>::Ok();
}

auto TextLabel(const Context& context, std::string_view text) -> Result<void> {
    auto valid = ValidateContext(context, true);
    if (valid.IsErr())
        return valid;
    ImGui::TextUnformatted(text.data(), text.data() + text.size());
    return Result<void>::Ok();
}
auto TextDisabled(const Context& context, std::string_view text) -> Result<void> {
    auto valid = ValidateContext(context, true);
    if (valid.IsErr())
        return valid;
    ImGui::TextDisabled("%.*s", static_cast<int>(text.size()), text.data());
    return Result<void>::Ok();
}
auto TextWrapped(const Context& context, std::string_view text, ui_theme::FontRole fontRole)
    -> Result<void> {
    auto valid = ValidateContext(context, true);
    if (valid.IsErr())
        return valid;
    auto font = ResolveControlFont(context, fontRole, "DGUI wrapped text");
    if (font.IsErr()) {
        return Result<void>::Err(std::move(font).TakeError());
    }
    const auto resolvedFont = font.Unwrap();
    ScopedControlFont scopedFont(resolvedFont.nativeFont, resolvedFont.binding.sizePx);
    ImGui::TextWrapped("%.*s", static_cast<int>(text.size()), text.data());
    return Result<void>::Ok();
}
auto Separator(const Context& context) -> Result<void> {
    auto valid = ValidateContext(context, true);
    if (valid.IsErr())
        return valid;
    ImGui::Separator();
    return Result<void>::Ok();
}
auto SeparatorText(const Context& context, std::string_view text) -> Result<void> {
    auto valid = ValidateContext(context, true);
    if (valid.IsErr())
        return valid;
    ImGui::SeparatorText(std::string(text).c_str());
    return Result<void>::Ok();
}
auto LabelValue(const Context& context, std::string_view label, std::string_view value)
    -> Result<void> {
    auto valid = ValidateContext(context, true);
    if (valid.IsErr())
        return valid;
    ImGui::LabelText(std::string(label).c_str(), "%.*s", static_cast<int>(value.size()),
                     value.data());
    return Result<void>::Ok();
}

GroupScope::~GroupScope() {
    if (!active_)
        return;
    if (!ScopeFrameAlive(context_)) {
        context_ = nullptr;
        scopeId_ = 0;
        active_ = false;
        return;
    }
    const Context* context = context_;
    RecordScopeUnwindFailure(context, End());
}
GroupScope::GroupScope(GroupScope&& other) noexcept
    : context_(other.context_), scopeId_(other.scopeId_), active_(other.active_) {
    other.context_ = nullptr;
    other.scopeId_ = 0;
    other.active_ = false;
}
auto GroupScope::operator=(GroupScope&& other) noexcept -> GroupScope& {
    if (this == &other)
        return *this;
    if (active_) {
        if (!ScopeFrameAlive(context_)) {
            context_ = nullptr;
            scopeId_ = 0;
            active_ = false;
        } else {
            const Context* context = context_;
            RecordScopeUnwindFailure(context, End());
        }
    }
    context_ = other.context_;
    scopeId_ = other.scopeId_;
    active_ = other.active_;
    other.context_ = nullptr;
    other.scopeId_ = 0;
    other.active_ = false;
    return *this;
}
auto GroupScope::Begin(const Context& context) -> Result<GroupScope> {
    DUCT_TRY(ValidateContext(context, true));
    auto scopeId = context.RegisterSemanticScope(SemanticScopeKind::Group, true);
    if (scopeId.IsErr()) {
        return Result<GroupScope>::Err(std::move(scopeId).TakeError());
    }
    ImGui::BeginGroup();
    GroupScope scope;
    scope.context_ = &context;
    scope.scopeId_ = scopeId.Unwrap();
    scope.active_ = true;
    return Result<GroupScope>::Ok(std::move(scope));
}
auto GroupScope::End() -> Result<void> {
    if (!active_ || context_ == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "GroupScope::End called without an active scope",
                                 duct::ErrorSubsystem::Editor);
    }
    auto valid = ValidateContext(*context_, true);
    if (valid.IsErr())
        return valid;
    auto closed = context_->CloseSemanticScope(scopeId_, SemanticScopeKind::Group, true);
    if (closed.IsErr())
        return closed;
    active_ = false;
    context_ = nullptr;
    scopeId_ = 0;
    return Result<void>::Ok();
}

DisabledScope::~DisabledScope() {
    if (!active_)
        return;
    if (!ScopeFrameAlive(context_)) {
        context_ = nullptr;
        scopeId_ = 0;
        active_ = false;
        return;
    }
    const Context* context = context_;
    RecordScopeUnwindFailure(context, End());
}
DisabledScope::DisabledScope(DisabledScope&& other) noexcept
    : context_(other.context_), scopeId_(other.scopeId_), active_(other.active_) {
    other.context_ = nullptr;
    other.scopeId_ = 0;
    other.active_ = false;
}
auto DisabledScope::operator=(DisabledScope&& other) noexcept -> DisabledScope& {
    if (this == &other)
        return *this;
    if (active_) {
        if (!ScopeFrameAlive(context_)) {
            context_ = nullptr;
            scopeId_ = 0;
            active_ = false;
        } else {
            const Context* context = context_;
            RecordScopeUnwindFailure(context, End());
        }
    }
    context_ = other.context_;
    scopeId_ = other.scopeId_;
    active_ = other.active_;
    other.context_ = nullptr;
    other.scopeId_ = 0;
    other.active_ = false;
    return *this;
}
auto DisabledScope::Begin(const Context& context) -> Result<DisabledScope> {
    DUCT_TRY(ValidateContext(context, true));
    auto scopeId = context.RegisterSemanticScope(SemanticScopeKind::Disabled, true);
    if (scopeId.IsErr()) {
        return Result<DisabledScope>::Err(std::move(scopeId).TakeError());
    }
    ImGui::BeginDisabled();
    DisabledScope scope;
    scope.context_ = &context;
    scope.scopeId_ = scopeId.Unwrap();
    scope.active_ = true;
    return Result<DisabledScope>::Ok(std::move(scope));
}
auto DisabledScope::End() -> Result<void> {
    if (!active_ || context_ == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DisabledScope::End called without an active scope",
                                 duct::ErrorSubsystem::Editor);
    }
    auto valid = ValidateContext(*context_, true);
    if (valid.IsErr())
        return valid;
    auto closed = context_->CloseSemanticScope(scopeId_, SemanticScopeKind::Disabled, true);
    if (closed.IsErr())
        return closed;
    active_ = false;
    context_ = nullptr;
    scopeId_ = 0;
    return Result<void>::Ok();
}

StyleScope::~StyleScope() {
    if (!active_)
        return;
    if (!ScopeFrameAlive(context_)) {
        context_ = nullptr;
        nativeStyleToken_ = 0;
        scopeId_ = 0;
        active_ = false;
        return;
    }
    const Context* context = context_;
    RecordScopeUnwindFailure(context, End());
}
StyleScope::StyleScope(StyleScope&& other) noexcept
    : context_(other.context_), nativeStyleToken_(other.nativeStyleToken_),
      scopeId_(other.scopeId_), active_(other.active_) {
    other.context_ = nullptr;
    other.nativeStyleToken_ = 0;
    other.scopeId_ = 0;
    other.active_ = false;
}
auto StyleScope::operator=(StyleScope&& other) noexcept -> StyleScope& {
    if (this == &other)
        return *this;
    if (active_) {
        if (!ScopeFrameAlive(context_)) {
            context_ = nullptr;
            nativeStyleToken_ = 0;
            scopeId_ = 0;
            active_ = false;
        } else {
            const Context* context = context_;
            RecordScopeUnwindFailure(context, End());
        }
    }
    context_ = other.context_;
    nativeStyleToken_ = other.nativeStyleToken_;
    scopeId_ = other.scopeId_;
    active_ = other.active_;
    other.context_ = nullptr;
    other.nativeStyleToken_ = 0;
    other.scopeId_ = 0;
    other.active_ = false;
    return *this;
}
auto StyleScope::Begin(const Context& context, const StyleScopeDesc& desc) -> Result<StyleScope> {
    DUCT_TRY(ValidateContext(context, true));
    auto nativeStyle = detail::PushNativeStylePreset(context, desc);
    if (nativeStyle.IsErr()) {
        return Result<StyleScope>::Err(std::move(nativeStyle).TakeError());
    }
    const std::uint8_t nativeStyleToken = nativeStyle.Unwrap();
    auto scopeId = context.RegisterSemanticScope(SemanticScopeKind::Style, true, nativeStyleToken);
    if (scopeId.IsErr()) {
        detail::PopNativeStyle(nativeStyleToken);
        return Result<StyleScope>::Err(std::move(scopeId).TakeError());
    }
    StyleScope scope;
    scope.context_ = &context;
    scope.nativeStyleToken_ = nativeStyleToken;
    scope.scopeId_ = scopeId.Unwrap();
    scope.active_ = true;
    return Result<StyleScope>::Ok(std::move(scope));
}
auto StyleScope::End() -> Result<void> {
    if (!active_ || context_ == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "StyleScope::End called without an active scope",
                                 duct::ErrorSubsystem::Editor);
    }
    auto valid = ValidateContext(*context_, true);
    if (valid.IsErr())
        return valid;
    auto closed =
        context_->CloseSemanticScope(scopeId_, SemanticScopeKind::Style, true, nativeStyleToken_);
    if (closed.IsErr())
        return closed;
    context_ = nullptr;
    nativeStyleToken_ = 0;
    scopeId_ = 0;
    active_ = false;
    return Result<void>::Ok();
}

PopupScope::~PopupScope() {
    if (!active_)
        return;
    if (!ScopeFrameAlive(context_)) {
        context_ = nullptr;
        scopeId_ = 0;
        active_ = false;
        interaction_ = {};
        return;
    }
    const Context* context = context_;
    RecordScopeUnwindFailure(context, End());
}
PopupScope::PopupScope(PopupScope&& other) noexcept
    : context_(other.context_), scopeId_(other.scopeId_), active_(other.active_),
      scopeKind_(other.scopeKind_), scopeVariant_(other.scopeVariant_),
      interaction_(other.interaction_) {
    other.context_ = nullptr;
    other.scopeId_ = 0;
    other.active_ = false;
    other.scopeKind_ = SemanticScopeKind::Popup;
    other.scopeVariant_ = 0;
    other.interaction_ = {};
}
auto PopupScope::operator=(PopupScope&& other) noexcept -> PopupScope& {
    if (this == &other)
        return *this;
    if (active_) {
        if (!ScopeFrameAlive(context_)) {
            context_ = nullptr;
            scopeId_ = 0;
            active_ = false;
            interaction_ = {};
        } else {
            const Context* context = context_;
            RecordScopeUnwindFailure(context, End());
        }
    }
    context_ = other.context_;
    scopeId_ = other.scopeId_;
    active_ = other.active_;
    scopeKind_ = other.scopeKind_;
    scopeVariant_ = other.scopeVariant_;
    interaction_ = other.interaction_;
    other.context_ = nullptr;
    other.scopeId_ = 0;
    other.active_ = false;
    other.scopeKind_ = SemanticScopeKind::Popup;
    other.scopeVariant_ = 0;
    other.interaction_ = {};
    return *this;
}
auto PopupScope::Begin(const Context& context, const PopupDesc& desc) -> Result<PopupScope> {
    DUCT_TRY(ValidateStableId(desc.stableId, "DGUI popup scope"));
    DUCT_TRY(ValidatePopupDesc(desc));
    DUCT_TRY(ValidateContext(context, true));
    ImGuiWindowFlags flags = ImGuiWindowFlags_None;
    if (desc.noCollapse) {
        flags |= ImGuiWindowFlags_NoCollapse;
    }
    if (desc.noSavedState) {
        flags |= ImGuiWindowFlags_NoSavedSettings;
    }
    if (desc.noTitleBar) {
        flags |= ImGuiWindowFlags_NoTitleBar;
    }
    if (desc.noResize) {
        flags |= ImGuiWindowFlags_NoResize;
    }
    if (desc.noMove) {
        flags |= ImGuiWindowFlags_NoMove;
    }
    if (desc.noScrollbar) {
        flags |= ImGuiWindowFlags_NoScrollbar;
    }
    if (desc.noScrollWithMouse) {
        flags |= ImGuiWindowFlags_NoScrollWithMouse;
    }
    if (desc.autoResize) {
        flags |= ImGuiWindowFlags_AlwaysAutoResize;
    }
    ApplyPopupPlacement(desc);
    PopupScope scope;
    scope.context_ = &context;
    scope.interaction_.visible = ImGui::BeginPopup(std::string(desc.stableId).c_str(), flags);
    if (scope.interaction_.visible) {
        auto scopeId = context.RegisterSemanticScope(SemanticScopeKind::Popup, true);
        if (scopeId.IsErr()) {
            ImGui::EndPopup();
            return Result<PopupScope>::Err(std::move(scopeId).TakeError());
        }
        scope.scopeId_ = scopeId.Unwrap();
        scope.active_ = true;
        ApplyPopupDefaultKeys(desc, scope.interaction_);
    }
    return Result<PopupScope>::Ok(std::move(scope));
}
auto PopupScope::BeginModal(const Context& context, const PopupDesc& desc) -> Result<PopupScope> {
    DUCT_TRY(ValidateStableId(desc.stableId, "DGUI modal popup scope"));
    DUCT_TRY(ValidatePopupDesc(desc));
    DUCT_TRY(ValidateContext(context, true));
    DUCT_TRY(context.ValidatePopupOpenRequest(desc.stableId));
    ImGuiWindowFlags flags = ImGuiWindowFlags_None;
    if (desc.noCollapse) {
        flags |= ImGuiWindowFlags_NoCollapse;
    }
    if (desc.noSavedState) {
        flags |= ImGuiWindowFlags_NoSavedSettings;
    }
    if (desc.noResize) {
        flags |= ImGuiWindowFlags_NoResize;
    }
    if (desc.noMove) {
        flags |= ImGuiWindowFlags_NoMove;
    }
    if (desc.noScrollbar) {
        flags |= ImGuiWindowFlags_NoScrollbar;
    }
    if (desc.noScrollWithMouse) {
        flags |= ImGuiWindowFlags_NoScrollWithMouse;
    }
    if (desc.autoResize) {
        flags |= ImGuiWindowFlags_AlwaysAutoResize;
    }
    flags |= ImGuiWindowFlags_NoTitleBar;
    ApplyPopupPlacement(desc);
    std::uint8_t nativeStyleToken = 0;
    if (desc.applyDefaultModalStyle) {
        auto pushedStyle = detail::PushNativeModalPopupStyle(context);
        if (pushedStyle.IsErr()) {
            return Result<PopupScope>::Err(std::move(pushedStyle).TakeError());
        }
        nativeStyleToken = pushedStyle.Unwrap();
    }
    const std::string label = NativePopupLabel(desc);
    const std::string stableId = std::string(desc.stableId);
    PopupScope scope;
    scope.context_ = &context;
    scope.scopeKind_ = SemanticScopeKind::ModalPopup;
    scope.scopeVariant_ = nativeStyleToken;
    scope.interaction_.visible = ImGui::BeginPopupModal(label.c_str(), nullptr, flags);
    if (scope.interaction_.visible) {
        auto registered = context.RegisterVisibleModal(
            desc.stableId, static_cast<std::uint32_t>(ImGui::GetID(stableId.c_str())));
        if (registered.IsErr()) {
            ImGui::EndPopup();
            detail::PopNativeStyle(nativeStyleToken);
            return Result<PopupScope>::Err(std::move(registered).TakeError());
        }
        auto scopeId =
            context.RegisterSemanticScope(SemanticScopeKind::ModalPopup, true, scope.scopeVariant_);
        if (scopeId.IsErr()) {
            ImGui::EndPopup();
            detail::PopNativeStyle(nativeStyleToken);
            return Result<PopupScope>::Err(std::move(scopeId).TakeError());
        }
        scope.scopeId_ = scopeId.Unwrap();
        scope.active_ = true;
        ApplyPopupDefaultKeys(desc, scope.interaction_);
    } else {
        detail::PopNativeStyle(nativeStyleToken);
    }
    return Result<PopupScope>::Ok(std::move(scope));
}
auto PopupScope::End() -> Result<void> {
    if (!active_ || context_ == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "PopupScope::End called without an active scope",
                                 duct::ErrorSubsystem::Editor);
    }
    auto valid = ValidateContext(*context_, true);
    if (valid.IsErr())
        return valid;
    auto closed = context_->CloseSemanticScope(scopeId_, scopeKind_, true, scopeVariant_);
    if (closed.IsErr())
        return closed;
    context_ = nullptr;
    scopeId_ = 0;
    active_ = false;
    scopeKind_ = SemanticScopeKind::Popup;
    scopeVariant_ = 0;
    interaction_ = {};
    return Result<void>::Ok();
}

ChildScope::~ChildScope() {
    if (!active_)
        return;
    if (!ScopeFrameAlive(context_)) {
        context_ = nullptr;
        scopeId_ = 0;
        active_ = false;
        visible_ = false;
        return;
    }
    const Context* context = context_;
    RecordScopeUnwindFailure(context, End());
}
ChildScope::ChildScope(ChildScope&& other) noexcept
    : context_(other.context_), scopeId_(other.scopeId_), active_(other.active_),
      visible_(other.visible_) {
    other.context_ = nullptr;
    other.scopeId_ = 0;
    other.active_ = false;
    other.visible_ = false;
}
auto ChildScope::operator=(ChildScope&& other) noexcept -> ChildScope& {
    if (this == &other)
        return *this;
    if (active_) {
        if (!ScopeFrameAlive(context_)) {
            context_ = nullptr;
            scopeId_ = 0;
            active_ = false;
            visible_ = false;
        } else {
            const Context* context = context_;
            RecordScopeUnwindFailure(context, End());
        }
    }
    context_ = other.context_;
    scopeId_ = other.scopeId_;
    active_ = other.active_;
    visible_ = other.visible_;
    other.context_ = nullptr;
    other.scopeId_ = 0;
    other.active_ = false;
    other.visible_ = false;
    return *this;
}
auto ChildScope::Begin(const Context& context, const ChildDesc& desc) -> Result<ChildScope> {
    DUCT_TRY(ValidateChildDesc(desc));
    DUCT_TRY(ValidateContext(context, true));
    auto scopeId = context.RegisterSemanticScope(SemanticScopeKind::Child, true);
    if (scopeId.IsErr()) {
        return Result<ChildScope>::Err(std::move(scopeId).TakeError());
    }
    ImGuiWindowFlags flags =
        desc.noScrollbar ? ImGuiWindowFlags_NoScrollbar : ImGuiWindowFlags_None;
    if (desc.horizontalScrollbar) {
        flags |= ImGuiWindowFlags_HorizontalScrollbar;
    }
    if (desc.resetScrollToTop) {
        ImGui::SetNextWindowScroll(ImVec2{-1.0F, 0.0F});
    }
    ChildScope scope;
    scope.context_ = &context;
    scope.scopeId_ = scopeId.Unwrap();
    scope.visible_ = ImGui::BeginChild(std::string(desc.stableId).c_str(), ToImVec2(desc.size),
                                       desc.border, flags);
    scope.active_ = true;
    Result<void> recordedScrollbar = Result<void>::Ok();
    if (!desc.verticalScrollbarSemanticTarget.empty()) {
        auto scrollbarThumb = ResolveVerticalScrollbarThumb();
        if (scrollbarThumb.has_value()) {
            recordedScrollbar = context.RecordSemanticTarget(
                desc.verticalScrollbarSemanticTarget, SemanticTargetKind::VerticalScrollbarThumb,
                *scrollbarThumb);
        }
    }
    if (recordedScrollbar.IsErr()) {
        ImGui::EndChild();
        auto closed = context.CloseSemanticScope(scope.scopeId_, SemanticScopeKind::Child, true);
        scope.context_ = nullptr;
        scope.scopeId_ = 0;
        scope.active_ = false;
        scope.visible_ = false;
        if (closed.IsErr()) {
            return Result<ChildScope>::Err(std::move(closed).TakeError());
        }
        return Result<ChildScope>::Err(std::move(recordedScrollbar).TakeError());
    }
    return Result<ChildScope>::Ok(std::move(scope));
}
auto ChildScope::End() -> Result<void> {
    if (!active_ || context_ == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ChildScope::End called without an active scope",
                                 duct::ErrorSubsystem::Editor);
    }
    auto valid = ValidateContext(*context_, true);
    if (valid.IsErr())
        return valid;
    auto closed = context_->CloseSemanticScope(scopeId_, SemanticScopeKind::Child, true);
    if (closed.IsErr())
        return closed;
    context_ = nullptr;
    scopeId_ = 0;
    active_ = false;
    visible_ = false;
    return Result<void>::Ok();
}

MenuBarScope::~MenuBarScope() {
    if (!active_)
        return;
    if (!ScopeFrameAlive(context_)) {
        context_ = nullptr;
        scopeId_ = 0;
        active_ = false;
        visible_ = false;
        return;
    }
    const Context* context = context_;
    RecordScopeUnwindFailure(context, End());
}

MenuBarScope::MenuBarScope(MenuBarScope&& other) noexcept
    : context_(other.context_), scopeId_(other.scopeId_), active_(other.active_),
      visible_(other.visible_) {
    other.context_ = nullptr;
    other.scopeId_ = 0;
    other.active_ = false;
    other.visible_ = false;
}

auto MenuBarScope::operator=(MenuBarScope&& other) noexcept -> MenuBarScope& {
    if (this == &other)
        return *this;
    if (active_) {
        if (!ScopeFrameAlive(context_)) {
            context_ = nullptr;
            scopeId_ = 0;
            active_ = false;
            visible_ = false;
        } else {
            const Context* context = context_;
            RecordScopeUnwindFailure(context, End());
        }
    }
    context_ = other.context_;
    scopeId_ = other.scopeId_;
    active_ = other.active_;
    visible_ = other.visible_;
    other.context_ = nullptr;
    other.scopeId_ = 0;
    other.active_ = false;
    other.visible_ = false;
    return *this;
}

auto MenuBarScope::Begin(const Context& context) -> Result<MenuBarScope> {
    DUCT_TRY(ValidateContext(context, true));

    MenuBarScope scope;
    scope.context_ = &context;
    scope.visible_ = ImGui::BeginMenuBar();
    if (scope.visible_) {
        auto scopeId = context.RegisterSemanticScope(SemanticScopeKind::MenuBar, true);
        if (scopeId.IsErr()) {
            ImGui::EndMenuBar();
            return Result<MenuBarScope>::Err(std::move(scopeId).TakeError());
        }
        scope.scopeId_ = scopeId.Unwrap();
        scope.active_ = true;
    }
    return Result<MenuBarScope>::Ok(std::move(scope));
}

auto MenuBarScope::End() -> Result<void> {
    if (!active_ || context_ == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "MenuBarScope::End called without an active scope",
                                 duct::ErrorSubsystem::Editor);
    }
    auto valid = ValidateContext(*context_, true);
    if (valid.IsErr())
        return valid;
    auto closed = context_->CloseSemanticScope(scopeId_, SemanticScopeKind::MenuBar, true);
    if (closed.IsErr())
        return closed;
    active_ = false;
    visible_ = false;
    context_ = nullptr;
    scopeId_ = 0;
    return Result<void>::Ok();
}

MenuScope::~MenuScope() {
    if (!active_)
        return;
    if (!ScopeFrameAlive(context_)) {
        context_ = nullptr;
        scopeId_ = 0;
        active_ = false;
        visible_ = false;
        return;
    }
    const Context* context = context_;
    RecordScopeUnwindFailure(context, End());
}

MenuScope::MenuScope(MenuScope&& other) noexcept
    : context_(other.context_), scopeId_(other.scopeId_), active_(other.active_),
      visible_(other.visible_) {
    other.context_ = nullptr;
    other.scopeId_ = 0;
    other.active_ = false;
    other.visible_ = false;
}

auto MenuScope::operator=(MenuScope&& other) noexcept -> MenuScope& {
    if (this == &other)
        return *this;
    if (active_) {
        if (!ScopeFrameAlive(context_)) {
            context_ = nullptr;
            scopeId_ = 0;
            active_ = false;
            visible_ = false;
        } else {
            const Context* context = context_;
            RecordScopeUnwindFailure(context, End());
        }
    }
    context_ = other.context_;
    scopeId_ = other.scopeId_;
    active_ = other.active_;
    visible_ = other.visible_;
    other.context_ = nullptr;
    other.scopeId_ = 0;
    other.active_ = false;
    other.visible_ = false;
    return *this;
}

auto MenuScope::Begin(const Context& context, std::string_view label, ui_theme::FontRole fontRole)
    -> Result<MenuScope> {
    DUCT_TRY(ValidateMenuLabel(label, "DGUI menu"));
    DUCT_TRY(ValidateContext(context, true));
    auto font = ResolveControlFont(context, fontRole, "DGUI menu");
    if (font.IsErr()) {
        return Result<MenuScope>::Err(std::move(font).TakeError());
    }
    const auto resolvedFont = font.Unwrap();
    const ScopedControlFont activeFont{resolvedFont.nativeFont, resolvedFont.binding.sizePx};

    MenuScope scope;
    scope.context_ = &context;
    scope.visible_ = ImGui::BeginMenu(std::string(label).c_str());
    if (scope.visible_) {
        auto scopeId = context.RegisterSemanticScope(SemanticScopeKind::Menu, true);
        if (scopeId.IsErr()) {
            ImGui::EndMenu();
            return Result<MenuScope>::Err(std::move(scopeId).TakeError());
        }
        scope.scopeId_ = scopeId.Unwrap();
        scope.active_ = true;
    }
    return Result<MenuScope>::Ok(std::move(scope));
}

auto MenuScope::End() -> Result<void> {
    if (!active_ || context_ == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "MenuScope::End called without an active scope",
                                 duct::ErrorSubsystem::Editor);
    }
    auto valid = ValidateContext(*context_, true);
    if (valid.IsErr())
        return valid;
    auto closed = context_->CloseSemanticScope(scopeId_, SemanticScopeKind::Menu, true);
    if (closed.IsErr())
        return closed;
    active_ = false;
    visible_ = false;
    context_ = nullptr;
    scopeId_ = 0;
    return Result<void>::Ok();
}

auto MenuItem(const Context& context, const MenuItemDesc& desc) -> Result<MenuItemResult> {
    DUCT_TRY(ValidateMenuLabel(desc.label, "DGUI menu item"));
    DUCT_TRY(ValidateContext(context, true));
    auto font = ResolveControlFont(context, desc.fontRole, "DGUI menu item");
    if (font.IsErr()) {
        return Result<MenuItemResult>::Err(std::move(font).TakeError());
    }
    const auto resolvedFont = font.Unwrap();
    const ScopedControlFont activeFont{resolvedFont.nativeFont, resolvedFont.binding.sizePx};
    const std::string label{desc.label};
    const std::string shortcut{desc.shortcut};
    ImGuiWindow* window = ImGui::GetCurrentWindow();
    const bool drawSemanticCheck =
        desc.selected && window->DC.LayoutType == ImGuiLayoutType_Vertical;
    const ImVec2 itemPosition = window->DC.CursorPos;
    const float lineTextOffset = window->DC.CurrLineTextBaseOffset;
    const bool activated =
        ImGui::MenuItem(label.c_str(), shortcut.empty() ? nullptr : shortcut.c_str(),
                        drawSemanticCheck ? false : desc.selected, !desc.disabled);
    if (drawSemanticCheck && (GImGui->LastItemData.StatusFlags & ImGuiItemStatusFlags_Visible)) {
        const float labelWidth = ImGui::CalcTextSize(label.c_str()).x;
        const float shortcutWidth =
            shortcut.empty() ? 0.0F : ImGui::CalcTextSize(shortcut.c_str()).x;
        const float checkmarkWidth = IM_TRUNC(GImGui->FontSize * 1.20F);
        auto* columns = &window->DC.MenuColumns;
        const float minimumWidth =
            columns->DeclColumns(0.0F, labelWidth, shortcutWidth, checkmarkWidth);
        const float stretchWidth = std::max(0.0F, ImGui::GetContentRegionAvail().x - minimumWidth);
        const ImVec2 textPosition{itemPosition.x, itemPosition.y + lineTextOffset};
        const ImVec2 checkPosition{textPosition.x + columns->OffsetMark + stretchWidth +
                                       GImGui->FontSize * 0.40F,
                                   textPosition.y + GImGui->FontSize * 0.134F * 0.5F};
        const float alpha = desc.disabled ? ImGui::GetStyle().DisabledAlpha : 1.0F;
        ImGui::RenderCheckMark(window->DrawList, checkPosition,
                               ImGui::GetColorU32(ImGuiCol_CheckMark, alpha),
                               GImGui->FontSize * 0.866F);
    }
    return Result<MenuItemResult>::Ok(MenuItemResult{
        .activated = !desc.disabled && activated,
    });
}

auto TextInput(const Context& context, const TextInputDesc& desc) -> Result<TextInputResult> {
    // Known ImGui host lock: selection, clipboard, IME, and cursor state stay native; see dgui.md.
    auto validDesc = ValidateTextInputDesc(desc);
    if (validDesc.IsErr()) {
        return Result<TextInputResult>::Err(std::move(validDesc).TakeError());
    }
    DUCT_TRY(ValidateContext(context, true));
    DUCT_TRY_ASSIGN(auto activeIdScope, IdScope::Begin(context, desc.id));
    if (desc.width > 0.0F) {
        ImGui::SetNextItemWidth(desc.width);
    }
    auto font = ResolveTextInputFont(context, desc.font, "DGUI text input");
    if (font.IsErr()) {
        return Result<TextInputResult>::Err(std::move(font).TakeError());
    }
    const auto resolvedFont = font.Unwrap();
    ScopedControlFont scopedFont(resolvedFont.nativeFont, resolvedFont.binding.sizePx);

    bool changed = false;
    if (desc.multiline) {
        changed = ImGui::InputTextMultiline("##dgui.text_input", desc.buffer, desc.bufferSize,
                                            ToImVec2(desc.multilineSize));
    } else if (!desc.placeholder.empty()) {
        changed =
            ImGui::InputTextWithHint("##dgui.text_input", std::string(desc.placeholder).c_str(),
                                     desc.buffer, desc.bufferSize);
    } else {
        changed = ImGui::InputText("##dgui.text_input", desc.buffer, desc.bufferSize);
    }
    const InteractionResult interaction = detail::CaptureActivatedNativeInteraction(changed);
    DUCT_TRY(activeIdScope.End());
    return Result<TextInputResult>::Ok(interaction);
}

auto TextInput(const Context& context, const DynamicTextInputDesc& desc)
    -> Result<TextInputResult> {
    DUCT_TRY(ValidateTextInputDesc(desc));
    DUCT_TRY(ValidateContext(context, true));
    DUCT_TRY_ASSIGN(auto activeIdScope, IdScope::Begin(context, desc.id));
    if (desc.width > 0.0F) {
        ImGui::SetNextItemWidth(desc.width);
    }
    auto font = ResolveTextInputFont(context, desc.font, "DGUI dynamic text input");
    if (font.IsErr()) {
        return Result<TextInputResult>::Err(std::move(font).TakeError());
    }
    const auto resolvedFont = font.Unwrap();
    ScopedControlFont scopedFont(resolvedFont.nativeFont, resolvedFont.binding.sizePx);
    DynamicTextInputCallbackData callbackData{.value = desc.value};
    ImGuiInputTextFlags flags = ImGuiInputTextFlags_CallbackResize;
    if (desc.selectAll) {
        flags |= ImGuiInputTextFlags_AutoSelectAll;
    }
    if (desc.focus) {
        ImGui::SetKeyboardFocusHere();
    }
    const auto id = ImGui::GetID("##dgui.dynamic_text_input");
    const auto* previousEdit = desc.editState ? ImGui::GetInputTextState(id) : nullptr;
    const bool wasAtEnd =
        previousEdit && !previousEdit->HasSelection() &&
        static_cast<std::size_t>(previousEdit->GetCursorPos()) == desc.value->size();
    if (desc.reloadAtEnd && ImGui::GetActiveID() == id) {
        if (auto* state = ImGui::GetInputTextState(id))
            state->ReloadUserBufAndMoveToEnd();
    }
    const bool changed =
        desc.placeholder.empty()
            ? ImGui::InputText("##dgui.dynamic_text_input", desc.value->data(),
                               desc.value->capacity() + 1U, flags, ResizeDynamicTextInput,
                               &callbackData)
            : ImGui::InputTextWithHint("##dgui.dynamic_text_input",
                                       std::string(desc.placeholder).c_str(), desc.value->data(),
                                       desc.value->capacity() + 1U, flags, ResizeDynamicTextInput,
                                       &callbackData);
    const InteractionResult interaction = detail::CaptureActivatedNativeInteraction(changed);
    if (desc.editState) {
        *desc.editState = {.cursor = desc.value->size()};
        if (const auto* state = ImGui::GetInputTextState(id); state && interaction.active) {
            *desc.editState = {.cursor = static_cast<std::size_t>(state->GetCursorPos()),
                               .horizontalScroll = state->Scroll.x,
                               .hasSelection = state->HasSelection(),
                               .wasAtEnd = wasAtEnd};
        }
    }
    DUCT_TRY(activeIdScope.End());
    return Result<TextInputResult>::Ok(interaction);
}

auto KeyPressed(const Context& context, Key key, bool repeat) -> Result<KeyPressResult> {
    DUCT_TRY(ValidateContext(context, true));
    ImGuiKey nativeKey = ImGuiKey_None;
    switch (key) {
    case Key::Escape:
        nativeKey = ImGuiKey_Escape;
        break;
    case Key::A:
        nativeKey = ImGuiKey_A;
        break;
    case Key::C:
        nativeKey = ImGuiKey_C;
        break;
    case Key::L:
        nativeKey = ImGuiKey_L;
        break;
    case Key::GraveAccent:
        nativeKey = ImGuiKey_GraveAccent;
        break;
    case Key::E:
        nativeKey = ImGuiKey_E;
        break;
    case Key::N:
        nativeKey = ImGuiKey_N;
        break;
    case Key::Q:
        nativeKey = ImGuiKey_Q;
        break;
    case Key::R:
        nativeKey = ImGuiKey_R;
        break;
    case Key::T:
        nativeKey = ImGuiKey_T;
        break;
    case Key::W:
        nativeKey = ImGuiKey_W;
        break;
    case Key::Insert:
        nativeKey = ImGuiKey_Insert;
        break;
    case Key::Enter:
        return Result<KeyPressResult>::Ok(
            KeyPressResult{.pressed = ImGui::IsKeyPressed(ImGuiKey_Enter, repeat) ||
                                      ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, repeat)});
    case Key::Tab:
        nativeKey = ImGuiKey_Tab;
        break;
    case Key::Backspace:
        nativeKey = ImGuiKey_Backspace;
        break;
    case Key::Delete:
        nativeKey = ImGuiKey_Delete;
        break;
    case Key::F:
        nativeKey = ImGuiKey_F;
        break;
    case Key::Space:
        nativeKey = ImGuiKey_Space;
        break;
    case Key::LeftBracket:
        nativeKey = ImGuiKey_LeftBracket;
        break;
    case Key::RightBracket:
        nativeKey = ImGuiKey_RightBracket;
        break;
    case Key::F2:
        nativeKey = ImGuiKey_F2;
        break;
    case Key::UpArrow:
        nativeKey = ImGuiKey_UpArrow;
        break;
    case Key::DownArrow:
        nativeKey = ImGuiKey_DownArrow;
        break;
    case Key::LeftArrow:
        nativeKey = ImGuiKey_LeftArrow;
        break;
    case Key::RightArrow:
        nativeKey = ImGuiKey_RightArrow;
        break;
    default:
        return Result<KeyPressResult>::Err(ErrorCode::InvalidData,
                                           "DGUI key query received an unknown key",
                                           duct::ErrorSubsystem::Editor);
    }
    return Result<KeyPressResult>::Ok(
        KeyPressResult{.pressed = ImGui::IsKeyPressed(nativeKey, repeat)});
}

auto QueryInputState(const Context& context) -> Result<InputState> {
    DUCT_TRY(ValidateContext(context, true));
    const ImGuiIO& io = ImGui::GetIO();
    // Querying before product windows must not mark ImGui's implicit window as written.
    const bool pointerOverHost =
        (io.BackendFlags & ImGuiBackendFlags_HasMouseHoveredViewport) == 0 ||
        io.MouseHoveredViewport == detail::ActiveNativeWindow()->Viewport->ID;
    return Result<InputState>::Ok(InputState{
        .textInputActive = io.WantTextInput,
        .shiftDown = io.KeyShift,
        .ctrlDown = io.KeyCtrl,
        .primaryPointerDown = ImGui::IsMouseDown(ImGuiMouseButton_Left),
        .primaryPointerPressed = ImGui::IsMouseClicked(ImGuiMouseButton_Left),
        .primaryPointerReleased = ImGui::IsMouseReleased(ImGuiMouseButton_Left),
        .middlePointerDown = ImGui::IsMouseDown(ImGuiMouseButton_Middle),
        .middlePointerPressed = ImGui::IsMouseClicked(ImGuiMouseButton_Middle),
        .secondaryPointerDown = ImGui::IsMouseDown(ImGuiMouseButton_Right),
        .secondaryPointerPressed = ImGui::IsMouseClicked(ImGuiMouseButton_Right),
        .pointerPositionValid = ImGui::IsMousePosValid(),
        .pointerHoverAllowed =
            pointerOverHost && (GImGui->ConfigFlagsCurrFrame & ImGuiConfigFlags_NoMouse) == 0,
        .applicationFocused = !io.AppFocusLost,
        .pointerPosition = {.x = io.MousePos.x, .y = io.MousePos.y},
        .pointerDelta = {.x = io.MouseDelta.x, .y = io.MouseDelta.y},
        .scrollDelta = {.x = io.MouseWheelH, .y = io.MouseWheel},
        .pointerViewport = PlatformViewportId{io.MouseHoveredViewport},
        .altDown = io.KeyAlt,
        .frameDeltaSeconds = io.DeltaTime,
        .popupOpen =
            ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel),
    });
}

auto OpenPopup(const Context& context, std::string_view id) -> Result<void> {
    auto validId = ValidateStableId(id, "DGUI popup");
    if (validId.IsErr()) {
        return validId;
    }
    auto valid = ValidateContext(context, true);
    if (valid.IsErr()) {
        return valid;
    }
    if (ImGui::IsPopupOpen(std::string(id).c_str())) {
        return Result<void>::Ok();
    }
    ImGui::OpenPopup(std::string(id).c_str());
    return Result<void>::Ok();
}

auto ClosePopup(const Context& context, std::string_view id) -> Result<void> {
    auto validId = ValidateStableId(id, "DGUI popup");
    if (validId.IsErr()) {
        return validId;
    }
    auto valid = ValidateContext(context, true);
    if (valid.IsErr()) {
        return valid;
    }
    const std::string nativeId(id);
    const ImGuiID popupId = ImGui::GetID(nativeId.c_str());
    ImGuiContext& native = *GImGui;
    for (int index = native.OpenPopupStack.Size - 1; index >= 0; --index) {
        if (native.OpenPopupStack[index].PopupId == popupId) {
            ImGui::ClosePopupToLevel(index, true);
            break;
        }
    }
    return Result<void>::Ok();
}

auto CloseCurrentPopup(const Context& context) -> Result<void> {
    auto valid = ValidateContext(context, true);
    if (valid.IsErr()) {
        return valid;
    }
    if (GImGui->BeginPopupStack.Size > 0) {
        ImGui::CloseCurrentPopup();
        return Result<void>::Ok();
    }
    return context.CloseActiveModal();
}

auto IsPopupOpen(const Context& context, std::string_view id) -> Result<bool> {
    DUCT_TRY(ValidateStableId(id, "DGUI popup"));
    DUCT_TRY(ValidateContext(context, true));
    return Result<bool>::Ok(ImGui::IsPopupOpen(std::string(id).c_str()));
}

auto BoolEdit(const Context& context, const BoolEditDesc& desc) -> Result<EditResult<bool>> {
    DUCT_TRY(ValidateEditIdentity(desc.id, desc.label, "DGUI bool edit"));
    DUCT_TRY(ValidateContext(context, true));
    DUCT_TRY_ASSIGN(auto activeIdScope, IdScope::Begin(context, desc.id));
    bool value = desc.value;
    const bool changed = ImGui::Checkbox(NativeLabel(desc.label, "dgui.bool_edit").c_str(), &value);
    const InteractionResult interaction = detail::CaptureActivatedNativeInteraction(changed);
    DUCT_TRY(activeIdScope.End());
    return Result<EditResult<bool>>::Ok(EditResult<bool>{
        .interaction = interaction,
        .value = value,
    });
}

auto Int32Edit(const Context& context, const Int32EditDesc& desc)
    -> Result<EditResult<std::int32_t>> {
    DUCT_TRY(ValidateEditIdentity(desc.id, desc.label, "DGUI int32 edit"));
    DUCT_TRY(ValidateContext(context, true));
    DUCT_TRY_ASSIGN(auto activeIdScope, IdScope::Begin(context, desc.id));
    int value = desc.value;
    const bool changed =
        ImGui::InputInt(NativeLabel(desc.label, "dgui.int32_edit").c_str(), &value);
    const InteractionResult interaction = detail::CaptureActivatedNativeInteraction(changed);
    DUCT_TRY(activeIdScope.End());
    return Result<EditResult<std::int32_t>>::Ok(EditResult<std::int32_t>{
        .interaction = interaction,
        .value = static_cast<std::int32_t>(value),
    });
}

namespace {

auto TrimNumber(std::string_view text) noexcept -> std::string_view {
    constexpr std::string_view whitespace = " \t\r\n";
    const auto begin = text.find_first_not_of(whitespace);
    if (begin == std::string_view::npos)
        return {};
    return text.substr(begin, text.find_last_not_of(whitespace) - begin + 1);
}

auto ParseNumber(std::string_view text, std::string_view suffix) -> std::optional<double> {
    text = TrimNumber(text);
    if (!suffix.empty() && text.ends_with(suffix))
        text = TrimNumber(text.substr(0, text.size() - suffix.size()));
    // from_chars accepts hex-like prefixes and special values on some libraries. Validate the
    // decimal grammar first, independently of the native text editor and locale.
    std::size_t at = 0;
    if (at < text.size() && (text[at] == '+' || text[at] == '-'))
        ++at;
    const auto digits = [&] {
        const auto begin = at;
        while (at < text.size() && text[at] >= '0' && text[at] <= '9')
            ++at;
        return at - begin;
    };
    auto count = digits();
    if (at < text.size() && text[at] == '.') {
        ++at;
        count += digits();
    }
    if (count == 0)
        return {};
    if (at < text.size() && (text[at] == 'e' || text[at] == 'E')) {
        ++at;
        if (at < text.size() && (text[at] == '+' || text[at] == '-'))
            ++at;
        if (digits() == 0)
            return {};
    }
    if (at != text.size())
        return {};
    if (text.front() == '+')
        text.remove_prefix(1);
    double value = 0;
    const auto parsed = std::from_chars(text.data(), text.data() + text.size(), value);
    if (parsed.ec != std::errc{} || !std::isfinite(value))
        return {};
    return value;
}

auto BoundNumber(double value, const NumberEditDesc& desc) noexcept -> double {
    if (desc.integer)
        value = std::round(value);
    if (desc.minimum)
        value = std::max(value, *desc.minimum);
    if (desc.maximum)
        value = std::min(value, *desc.maximum);
    return desc.integer ? value : static_cast<double>(static_cast<float>(value));
}

} // namespace

auto NumberEdit(const Context& context, const NumberEditDesc& desc) -> Result<NumberEditResult> {
    DUCT_TRY(ValidateId(desc.id, "DGUI number edit"));
    DUCT_TRY(ValidateContext(context, true));
    if (!IsFiniteNonEmptyRect(desc.rect) || !IsFiniteNonEmptyRect(desc.textRect) ||
        !std::isfinite(desc.step) || desc.step <= 0 || !std::isfinite(desc.snapStep) ||
        desc.snapStep <= 0 || (desc.minimum && !std::isfinite(*desc.minimum)) ||
        (desc.maximum && !std::isfinite(*desc.maximum)) ||
        (desc.minimum && desc.maximum && *desc.minimum > *desc.maximum)) {
        return Result<NumberEditResult>::Err(ErrorCode::InvalidData,
                                             "Number edit requires finite bounds and steps",
                                             ErrorSubsystem::Editor);
    }
    DUCT_TRY_ASSIGN(auto font, ResolveTextInputFont(context, desc.font, "DGUI number edit"));
    DUCT_TRY_ASSIGN(auto scale, context.LayoutScale());
    const ScopedControlFont scopedFont(font.nativeFont, font.binding.sizePx);
    DUCT_TRY_ASSIGN(auto idScope, IdScope::Begin(context, desc.id));
    auto* window = ImGui::GetCurrentWindow();
    auto& g = *GImGui;
    const char* label = "##number_edit";
    const ImGuiID id = window->GetID(label);
    const ImRect bounds{ToImVec2(desc.rect.min), ToImVec2(desc.rect.max)};
    const bool disabled = desc.disabled || (g.CurrentItemFlags & ImGuiItemFlags_Disabled) != 0;
    ImGui::ItemSize(bounds);
    const bool visible = ImGui::ItemAdd(bounds, id, &bounds, ImGuiItemFlags_Inputable);
    NumberEditResult result{.value = desc.value};
    if (disabled || (!visible && g.ActiveId != id && g.InputTextDeactivatedState.ID != id)) {
        if (disabled) {
            if (g.ActiveId == id)
                ImGui::ClearActiveID();
            context.runtime_->numberEdits_.erase(id);
        }
        DUCT_TRY(idScope.End());
        return Result<NumberEditResult>::Ok(result);
    }
    const bool hovered = ImGui::ItemHoverable(bounds, id, g.LastItemData.ItemFlags);
    auto& sessions = context.runtime_->numberEdits_;
    auto session = sessions.find(id);
    if (session != sessions.end() && session->second.inputGeneration != desc.inputGeneration) {
        if (g.ActiveId == id)
            ImGui::ClearActiveID();
        if (g.TempInputId == id)
            g.TempInputId = 0;
        if (g.InputTextDeactivatedState.ID == id)
            g.InputTextDeactivatedState.ID = 0;
        sessions.erase(session);
        DUCT_TRY(idScope.End());
        return Result<NumberEditResult>::Ok(result);
    }
    const bool activeText = session != sessions.end() && session->second.textEditing;
    const bool clicked = !activeText && hovered && ImGui::IsMouseClicked(0, 0, id);
    const bool navigated = !activeText && g.NavActivateId == id;
    const bool finite = std::isfinite(desc.value);
    bool began = (clicked && finite) || navigated;
    bool discardedPress = false;
    bool startText = navigated;
    if (clicked || navigated) {
        ImGui::SetActiveID(id, window);
        ImGui::SetFocusID(id, window);
        ImGui::FocusWindow(window);
        ImGui::SetKeyOwner(ImGuiKey_MouseLeft, id);
        session = sessions
                      .insert_or_assign(
                          id, Runtime::NumberEditSession{.inputGeneration = desc.inputGeneration,
                                                         .initial = desc.value,
                                                         .raw = desc.value,
                                                         .pressX = g.IO.MousePos.x,
                                                         .previousX = g.IO.MousePos.x,
                                                         .textEditing = navigated})
                      .first;
        auto& buffer = session->second.buffer;
        const auto formatted =
            desc.integer
                ? std::to_chars(buffer.data(), buffer.data() + buffer.size() - 1, desc.value)
                : std::to_chars(buffer.data(), buffer.data() + buffer.size() - 1,
                                static_cast<float>(desc.value));
        *formatted.ptr = '\0';
        if (!finite) {
            const std::string_view value = std::isnan(desc.value) ? "NaN"
                                           : desc.value > 0       ? "Inf"
                                                                  : "-Inf";
            std::copy(value.begin(), value.end(), buffer.begin());
            buffer[value.size()] = '\0';
        }
    }
    if (session != sessions.end()) {
        auto& state = session->second;
        state.observedFrame = context.HostFrameSerial();
        if (!state.textEditing && g.ActiveId == id) {
            if (ImGui::IsKeyPressed(ImGuiKey_Escape, false) || ImGui::IsMouseClicked(1)) {
                result.cancelled = true;
                discardedPress = !std::isfinite(state.initial);
                ImGui::SetKeyOwner(ImGuiKey_Escape, id);
                ImGui::ClearActiveID();
            } else {
                const double distance = (g.IO.MousePos.x - state.pressX) / scale.Value();
                // Accumulate from press, even below the activation threshold. Shift cannot
                // retroactively rescale the motion that arrived before it was pressed.
                const double delta = (g.IO.MousePos.x - state.previousX) / scale.Value();
                if (std::isfinite(state.initial))
                    state.raw += delta * desc.step * (g.IO.KeyShift ? 0.1 : 1);
                state.dragging |= std::abs(distance) > 3;
                if (state.dragging) {
                    if (std::isfinite(state.initial))
                        result.value = BoundNumber(
                            g.IO.KeyCtrl ? std::round(state.raw / desc.snapStep) * desc.snapStep
                                         : state.raw,
                            desc);
                    result.committed = !g.IO.MouseDown[0] && std::isfinite(state.initial);
                    discardedPress = !g.IO.MouseDown[0] && !std::isfinite(state.initial);
                    if (discardedPress)
                        result.cancelled = true;
                    if (result.committed || discardedPress)
                        ImGui::ClearActiveID();
                } else if (!g.IO.MouseDown[0]) {
                    began |= !std::isfinite(state.initial);
                    state.textEditing = startText = true;
                    g.NavActivateId = id;
                    g.NavActivateFlags = ImGuiActivateFlags_PreferInput;
                }
                state.previousX = g.IO.MousePos.x;
            }
        } else if (!state.textEditing) {
            result.cancelled = true;
        }
        if (state.textEditing) {
            const bool escape = g.ActiveId == id && ImGui::IsKeyPressed(ImGuiKey_Escape, false);
            const bool tab = g.ActiveId == id && ImGui::IsKeyPressed(ImGuiKey_Tab, false);
            const ImRect textBounds{ToImVec2(desc.textRect.min), ToImVec2(desc.textRect.max)};
            constexpr ImGuiInputTextFlags flags = ImGuiInputTextFlags_EnterReturnsTrue;
            if (startText || g.ActiveId == id) {
                ImGui::TempInputText(textBounds, id, label, state.buffer.data(),
                                     state.buffer.size(), flags);
            } else {
                // Another field may be drawn first. Native input delivers the old final buffer
                // without stealing the replacement field's keyboard ownership.
                const auto cursor = window->DC.CursorPos;
                window->DC.CursorPos = textBounds.Min;
                ImGui::InputTextEx(label, nullptr, state.buffer.data(),
                                   static_cast<int>(state.buffer.size()), textBounds.GetSize(),
                                   flags | ImGuiInputTextFlags_TempInput);
                window->DC.CursorPos = cursor;
            }
            // Native Tab navigation can activate a later item in this same submission. Finish
            // this field now, before that replacement begins its own property transaction.
            if (tab && g.ActiveId == id)
                ImGui::ClearActiveID();
            result.textEditing = g.ActiveId == id;
            result.cancelled = escape;
            result.committed = !result.textEditing && !escape;
            const auto parsed = ParseNumber(state.buffer.data(), desc.suffix);
            if (parsed &&
                (!desc.rejectOutOfRangeText || ((!desc.minimum || *parsed >= *desc.minimum) &&
                                                (!desc.maximum || *parsed <= *desc.maximum)))) {
                result.value = BoundNumber(*parsed, desc);
            } else if (result.committed) {
                result.committed = false;
                result.cancelled = true;
            }
            if (escape)
                ImGui::SetKeyOwner(ImGuiKey_Escape, id);
        }
        if (result.committed && result.value == state.initial) {
            // Drop the whole preview gesture, including a drag that returned to its start value.
            result.committed = false;
            result.cancelled = true;
        }
        if (result.cancelled)
            result.value = state.initial;
        if (result.committed || result.cancelled)
            sessions.erase(session);
    }
    if (discardedPress)
        result.cancelled = false;
    const bool changed =
        std::isfinite(result.value) && result.value != desc.value && !result.cancelled;
    if (changed)
        ImGui::MarkItemEdited(id);
    result.interaction = detail::CaptureNativeInteraction(began, changed);
    result.interaction.edited = changed;
    result.interaction.hovered = hovered;
    if (finite && !result.textEditing && (hovered || g.ActiveId == id))
        ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
    DUCT_TRY(detail::RecordWidgetSemanticTarget(context, desc.id.value, desc.rect));
    DUCT_TRY(idScope.End());
    return Result<NumberEditResult>::Ok(result);
}

auto Float3Edit(const Context& context, const Float3EditDesc& desc)
    -> Result<EditResult<math::float3>> {
    DUCT_TRY(ValidateEditIdentity(desc.id, desc.label, "DGUI float3 edit"));
    DUCT_TRY(ValidateContext(context, true));
    DUCT_TRY_ASSIGN(auto activeIdScope, IdScope::Begin(context, desc.id));
    float value[3] = {desc.value.x, desc.value.y, desc.value.z};
    const bool changed =
        ImGui::InputFloat3(NativeLabel(desc.label, "dgui.float3_edit").c_str(), value);
    const InteractionResult interaction = detail::CaptureActivatedNativeInteraction(changed);
    DUCT_TRY(activeIdScope.End());
    return Result<EditResult<math::float3>>::Ok(EditResult<math::float3>{
        .interaction = interaction,
        .value = math::float3{value[0], value[1], value[2]},
    });
}

TreeNodeScope::~TreeNodeScope() {
    if (!active_)
        return;
    if (!ScopeFrameAlive(context_)) {
        context_ = nullptr;
        scopeId_ = 0;
        active_ = false;
        open_ = false;
        clicked_ = false;
        popRequired_ = false;
        return;
    }
    const Context* context = context_;
    RecordScopeUnwindFailure(context, End());
}

TreeNodeScope::TreeNodeScope(TreeNodeScope&& other) noexcept
    : context_(other.context_), scopeId_(other.scopeId_), active_(other.active_),
      open_(other.open_), clicked_(other.clicked_), popRequired_(other.popRequired_),
      idScope_(std::move(other.idScope_)) {
    other.context_ = nullptr;
    other.scopeId_ = 0;
    other.active_ = false;
    other.open_ = false;
    other.clicked_ = false;
    other.popRequired_ = false;
}

auto TreeNodeScope::operator=(TreeNodeScope&& other) noexcept -> TreeNodeScope& {
    if (this == &other)
        return *this;
    if (active_) {
        if (!ScopeFrameAlive(context_)) {
            context_ = nullptr;
            scopeId_ = 0;
            active_ = false;
            open_ = false;
            clicked_ = false;
            popRequired_ = false;
        } else {
            const Context* context = context_;
            RecordScopeUnwindFailure(context, End());
        }
    }
    context_ = other.context_;
    scopeId_ = other.scopeId_;
    active_ = other.active_;
    open_ = other.open_;
    clicked_ = other.clicked_;
    popRequired_ = other.popRequired_;
    idScope_ = std::move(other.idScope_);
    other.context_ = nullptr;
    other.scopeId_ = 0;
    other.active_ = false;
    other.open_ = false;
    other.clicked_ = false;
    other.popRequired_ = false;
    return *this;
}

auto TreeNodeScope::Begin(const Context& context, const TreeNodeDesc& desc)
    -> Result<TreeNodeScope> {
    DUCT_TRY(ValidateTreeNodeDesc(desc));
    DUCT_TRY(ValidateContext(context, true));

    ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_SpanAvailWidth;
    if (desc.leaf)
        flags |= ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen;
    if (desc.selected)
        flags |= ImGuiTreeNodeFlags_Selected;
    if (desc.defaultOpen)
        flags |= ImGuiTreeNodeFlags_DefaultOpen;

    auto idScope = IdScope::Begin(context, desc.id);
    if (idScope.IsErr()) {
        return Result<TreeNodeScope>::Err(std::move(idScope).TakeError());
    }

    const std::string nativeLabel = NativeLabel(desc.label, "dgui.tree_node");
    TreeNodeScope scope;
    scope.context_ = &context;
    scope.idScope_ = std::move(idScope).Unwrap();
    scope.open_ = ImGui::TreeNodeEx(nativeLabel.c_str(), flags);
    scope.clicked_ = ImGui::IsItemClicked();
    scope.popRequired_ = scope.open_ && !desc.leaf;
    auto scopeId = context.RegisterSemanticScope(SemanticScopeKind::TreeNode, scope.popRequired_);
    if (scopeId.IsErr()) {
        if (scope.popRequired_) {
            ImGui::TreePop();
        }
        DUCT_TRY(scope.idScope_.End());
        return Result<TreeNodeScope>::Err(std::move(scopeId).TakeError());
    }
    scope.scopeId_ = scopeId.Unwrap();
    scope.active_ = true;
    return Result<TreeNodeScope>::Ok(std::move(scope));
}

auto TreeNodeScope::End() -> Result<void> {
    if (!active_ || context_ == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "TreeNodeScope::End called without an active scope",
                                 duct::ErrorSubsystem::Editor);
    }
    auto valid = ValidateContext(*context_, true);
    if (valid.IsErr())
        return valid;
    auto closed = context_->CloseSemanticScope(scopeId_, SemanticScopeKind::TreeNode, popRequired_);
    if (closed.IsErr())
        return closed;
    auto closedId = idScope_.End();
    context_ = nullptr;
    scopeId_ = 0;
    active_ = false;
    open_ = false;
    clicked_ = false;
    popRequired_ = false;
    if (closedId.IsErr()) {
        return closedId;
    }
    return Result<void>::Ok();
}

auto PackColor(const math::float4& color) noexcept -> std::uint32_t {
    return ImGui::ColorConvertFloat4ToU32(ImVec4{color.x, color.y, color.z, color.w});
}

} // namespace duct::dgui
