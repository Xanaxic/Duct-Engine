#include "engine/ui/dgui/dgui_controls.h"

#include "engine/core/error/error_code.h"
#include "engine/ui/dgui/dgui_frame.h"
#include "engine/ui/dgui/internal/dgui_context_internal.h"
#include "engine/ui/dgui/internal/dgui_native_font.h"
#include "engine/ui/dgui/internal/dgui_native_interaction.h"
#include "engine/ui/dgui/internal/dgui_native_style.h"
#include "engine/ui/dgui/internal/dgui_native_window.h"
#include "engine/ui/ui_theme/ui_theme.h"

#include <imgui.h>
#include <imgui_internal.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <exception>
#include <optional>
#include <string>
#include <utility>

namespace duct::dgui {

namespace {
struct ResolvedControlFont {
    ui_theme::UiFontBinding binding{};
    ImFont* nativeFont = nullptr;
};

[[nodiscard]] auto ValidateContext(const DguiContext& context, bool requireWindow) -> Result<void> {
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

[[nodiscard]] auto ValidateTreeNodeDesc(const DguiTreeNodeDesc& desc) -> Result<void> {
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

[[nodiscard]] auto ValidateDguiId(DguiId id, std::string_view owner) -> Result<void> {
    if (!id.IsValid()) {
        return Result<void>::Err(ErrorCode::InvalidData, std::string(owner) + " requires an ID",
                                 duct::ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto ValidateTextInputFont(const DguiTextInputFontSource& source,
                                         std::string_view owner) -> Result<void> {
    if (const auto* role = std::get_if<ui_theme::UiFontRole>(&source)) {
        if (static_cast<std::size_t>(*role) >= ui_theme::kUiFontRoleCount) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     std::string(owner) + " font role is out of range",
                                     duct::ErrorSubsystem::Editor);
        }
        return Result<void>::Ok();
    }
    if (const auto* binding = std::get_if<ui_theme::UiFontBinding>(&source)) {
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

[[nodiscard]] auto ValidateTextInputDesc(const DguiTextInputDesc& desc) -> Result<void> {
    auto id = ValidateDguiId(desc.id, "DGUI text input");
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

[[nodiscard]] auto ValidateTextInputDesc(const DguiDynamicTextInputDesc& desc) -> Result<void> {
    auto id = ValidateDguiId(desc.id, "DGUI dynamic text input");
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

[[nodiscard]] auto ResolveControlFont(const DguiContext& context, ui_theme::UiFontRole role,
                                      std::string_view owner) -> Result<ResolvedControlFont> {
    const auto* ui = detail::DguiContextAccess::DrawContext(context);
    if (ui == nullptr || ui->theme == nullptr) {
        return Result<ResolvedControlFont>::Err(ErrorCode::InvalidData,
                                                std::string(owner) + " requires a theme store",
                                                duct::ErrorSubsystem::Editor);
    }
    auto font = ui_theme::TryFont(*ui->theme, role);
    if (font.IsErr()) {
        return Result<ResolvedControlFont>::Err(std::move(font).TakeError());
    }
    const ui_theme::UiFontBinding binding = font.Unwrap();
    if (!binding.handle.IsValid() || binding.sizePx <= 0.0F || !std::isfinite(binding.sizePx)) {
        return Result<ResolvedControlFont>::Err(
            ErrorCode::InvalidData, std::string(owner) + " resolved an invalid font binding",
            duct::ErrorSubsystem::Editor);
    }
    auto nativeFont = detail::ResolveNativeFont(binding.handle, owner);
    if (nativeFont.IsErr()) {
        return Result<ResolvedControlFont>::Err(std::move(nativeFont).TakeError());
    }
    return Result<ResolvedControlFont>::Ok(ResolvedControlFont{
        .binding = binding,
        .nativeFont = nativeFont.Unwrap(),
    });
}

[[nodiscard]] auto ResolveTextInputFont(const DguiContext& context,
                                        const DguiTextInputFontSource& source,
                                        std::string_view owner) -> Result<ResolvedControlFont> {
    if (const auto* role = std::get_if<ui_theme::UiFontRole>(&source)) {
        return ResolveControlFont(context, *role, owner);
    }
    if (const auto* binding = std::get_if<ui_theme::UiFontBinding>(&source)) {
        auto nativeFont = detail::ResolveNativeFont(binding->handle, owner);
        if (nativeFont.IsErr()) {
            return Result<ResolvedControlFont>::Err(std::move(nativeFont).TakeError());
        }
        return Result<ResolvedControlFont>::Ok(ResolvedControlFont{
            .binding = *binding,
            .nativeFont = nativeFont.Unwrap(),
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

[[nodiscard]] auto ValidateChildDesc(const DguiChildDesc& desc) -> Result<void> {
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

[[nodiscard]] auto ResolveVerticalScrollbarThumb() -> std::optional<DguiRect> {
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

    return DguiRect{
        .min = DguiVec2{trackRect.Min.x, trackRect.Min.y + thumbOffset},
        .max = DguiVec2{trackRect.Max.x, trackRect.Min.y + thumbOffset + thumbHeight},
    };
}

[[nodiscard]] auto ValidateEditIdentity(DguiId id, std::string_view label, std::string_view owner)
    -> Result<void> {
    auto validId = ValidateDguiId(id, owner);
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

[[nodiscard]] auto ToImVec2(DguiVec2 value) noexcept -> ImVec2 {
    return ImVec2{value.x, value.y};
}

[[nodiscard]] auto ValidateFiniteNonNegativeVec2(DguiVec2 value, std::string_view owner)
    -> Result<void> {
    if (!std::isfinite(value.x) || !std::isfinite(value.y) || value.x < 0.0F || value.y < 0.0F) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 std::string(owner) + " must be finite and non-negative",
                                 duct::ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto ValidatePopupDesc(const DguiPopupDesc& desc) -> Result<void> {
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
    return Result<void>::Ok();
}

[[nodiscard]] auto NativePopupLabel(const DguiPopupDesc& desc) -> std::string {
    if (desc.title.empty()) {
        return std::string(desc.stableId);
    }
    return std::string(desc.title) + "###" + std::string(desc.stableId);
}

[[noreturn]] void TerminateScopeViolation() noexcept {
    std::terminate();
}
} // namespace

auto HasActiveWindow(const DguiContext& context) noexcept -> bool {
    return context.IsActive() && ImGui::GetCurrentContext() != nullptr &&
           detail::HasActiveNativeWindow();
}

auto CursorScreenPosition(const DguiContext& context) -> Result<DguiVec2> {
    auto valid = ValidateContext(context, true);
    if (valid.IsErr())
        return Result<DguiVec2>::Err(std::move(valid).TakeError());
    const ImVec2 value = ImGui::GetCursorScreenPos();
    return Result<DguiVec2>::Ok(DguiVec2{value.x, value.y});
}

auto ContentRegionAvailable(const DguiContext& context) -> Result<DguiVec2> {
    auto valid = ValidateContext(context, true);
    if (valid.IsErr())
        return Result<DguiVec2>::Err(std::move(valid).TakeError());
    const ImVec2 value = ImGui::GetContentRegionAvail();
    return Result<DguiVec2>::Ok(DguiVec2{value.x, value.y});
}

auto LastItemRect(const DguiContext& context) -> Result<DguiRect> {
    auto valid = ValidateContext(context, true);
    if (valid.IsErr())
        return Result<DguiRect>::Err(std::move(valid).TakeError());
    const ImVec2 min = ImGui::GetItemRectMin();
    const ImVec2 max = ImGui::GetItemRectMax();
    return Result<DguiRect>::Ok(DguiRect{{min.x, min.y}, {max.x, max.y}});
}

auto CurrentFramebufferScale(const DguiContext& context) -> Result<float> {
    auto valid = ValidateContext(context, false);
    if (valid.IsErr())
        return Result<float>::Err(std::move(valid).TakeError());
    const auto* ui = detail::DguiContextAccess::DrawContext(context);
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

auto ItemHovered(const DguiContext& context) noexcept -> bool {
    return HasActiveWindow(context) && detail::NativeItemHovered();
}
auto ItemActive(const DguiContext& context) noexcept -> bool {
    return HasActiveWindow(context) && detail::NativeItemActive();
}
auto ItemActivated(const DguiContext& context) noexcept -> bool {
    return HasActiveWindow(context) && detail::NativeItemActivated();
}
auto ItemEdited(const DguiContext& context) noexcept -> bool {
    return HasActiveWindow(context) && detail::NativeItemEdited();
}
auto ItemId(const DguiContext& context) noexcept -> std::uint32_t {
    return HasActiveWindow(context) ? detail::NativeItemId() : 0;
}

auto Dummy(const DguiContext& context, DguiVec2 size) -> Result<void> {
    auto valid = ValidateContext(context, true);
    if (valid.IsErr())
        return valid;
    auto sizeValid = ValidateFiniteNonNegativeVec2(size, "DGUI dummy item size");
    if (sizeValid.IsErr())
        return sizeValid;
    ImGui::Dummy(ImVec2{size.x, size.y});
    return Result<void>::Ok();
}
auto Spacing(const DguiContext& context) -> Result<void> {
    auto valid = ValidateContext(context, true);
    if (valid.IsErr())
        return valid;
    ImGui::Spacing();
    return Result<void>::Ok();
}
auto NextInlineItem(const DguiContext& context) -> Result<void> {
    auto valid = ValidateContext(context, true);
    if (valid.IsErr())
        return valid;
    ImGui::SameLine();
    return Result<void>::Ok();
}
auto SetNextItemWidth(const DguiContext& context, float width) -> Result<void> {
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
auto SetNextWindowPosition(const DguiContext& context, DguiVec2 position) -> Result<void> {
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
auto SetNextWindowSize(const DguiContext& context, DguiVec2 size) -> Result<void> {
    auto valid = ValidateContext(context, true);
    if (valid.IsErr())
        return valid;
    auto sizeValid = ValidateFiniteNonNegativeVec2(size, "DGUI next window size");
    if (sizeValid.IsErr())
        return sizeValid;
    ImGui::SetNextWindowSize(ToImVec2(size), ImGuiCond_Always);
    return Result<void>::Ok();
}
auto SetItemDefaultFocus(const DguiContext& context) -> Result<void> {
    auto valid = ValidateContext(context, true);
    if (valid.IsErr())
        return valid;
    ImGui::SetItemDefaultFocus();
    return Result<void>::Ok();
}
auto SetCursorScreenPosition(const DguiContext& context, DguiVec2 position) -> Result<void> {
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

auto SetPointerCursorShape(const DguiContext& context, DguiPointerCursorShape shape)
    -> Result<void> {
    auto valid = ValidateContext(context, false);
    if (valid.IsErr()) {
        return valid;
    }

    ImGuiMouseCursor nativeShape = ImGuiMouseCursor_Arrow;
    switch (shape) {
    case DguiPointerCursorShape::Arrow:
        break;
    case DguiPointerCursorShape::ResizeNorthSouth:
        nativeShape = ImGuiMouseCursor_ResizeNS;
        break;
    case DguiPointerCursorShape::ResizeEastWest:
        nativeShape = ImGuiMouseCursor_ResizeEW;
        break;
    default:
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DGUI pointer cursor shape is out of range",
                                 duct::ErrorSubsystem::Editor);
    }
    ImGui::SetMouseCursor(nativeShape);
    return Result<void>::Ok();
}

auto TextLabel(const DguiContext& context, std::string_view text) -> Result<void> {
    auto valid = ValidateContext(context, true);
    if (valid.IsErr())
        return valid;
    ImGui::TextUnformatted(text.data(), text.data() + text.size());
    return Result<void>::Ok();
}
auto TextDisabled(const DguiContext& context, std::string_view text) -> Result<void> {
    auto valid = ValidateContext(context, true);
    if (valid.IsErr())
        return valid;
    ImGui::TextDisabled("%.*s", static_cast<int>(text.size()), text.data());
    return Result<void>::Ok();
}
auto TextWrapped(const DguiContext& context, std::string_view text, ui_theme::UiFontRole fontRole)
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
auto Separator(const DguiContext& context) -> Result<void> {
    auto valid = ValidateContext(context, true);
    if (valid.IsErr())
        return valid;
    ImGui::Separator();
    return Result<void>::Ok();
}
auto SeparatorText(const DguiContext& context, std::string_view text) -> Result<void> {
    auto valid = ValidateContext(context, true);
    if (valid.IsErr())
        return valid;
    ImGui::SeparatorText(std::string(text).c_str());
    return Result<void>::Ok();
}
auto LabelValue(const DguiContext& context, std::string_view label, std::string_view value)
    -> Result<void> {
    auto valid = ValidateContext(context, true);
    if (valid.IsErr())
        return valid;
    ImGui::LabelText(std::string(label).c_str(), "%.*s", static_cast<int>(value.size()),
                     value.data());
    return Result<void>::Ok();
}

DguiGroupScope::~DguiGroupScope() {
    if (!active_)
        return;
    if (context_ != nullptr && !context_->IsActive()) {
        context_ = nullptr;
        scopeId_ = 0;
        active_ = false;
        return;
    }
    auto ended = End();
    if (ended.IsErr())
        TerminateScopeViolation();
}
DguiGroupScope::DguiGroupScope(DguiGroupScope&& other) noexcept
    : context_(other.context_), scopeId_(other.scopeId_), active_(other.active_) {
    other.context_ = nullptr;
    other.scopeId_ = 0;
    other.active_ = false;
}
auto DguiGroupScope::operator=(DguiGroupScope&& other) noexcept -> DguiGroupScope& {
    if (this == &other)
        return *this;
    if (active_) {
        auto ended = End();
        if (ended.IsErr())
            TerminateScopeViolation();
    }
    context_ = other.context_;
    scopeId_ = other.scopeId_;
    active_ = other.active_;
    other.context_ = nullptr;
    other.scopeId_ = 0;
    other.active_ = false;
    return *this;
}
auto DguiGroupScope::Begin(const DguiContext& context) -> Result<DguiGroupScope> {
    auto valid = ValidateContext(context, true);
    if (valid.IsErr()) {
        return Result<DguiGroupScope>::Err(std::move(valid).TakeError());
    }
    auto scopeId = context.RegisterSemanticScope(DguiSemanticScopeKind::Group, true);
    if (scopeId.IsErr()) {
        return Result<DguiGroupScope>::Err(std::move(scopeId).TakeError());
    }
    ImGui::BeginGroup();
    DguiGroupScope scope;
    scope.context_ = &context;
    scope.scopeId_ = scopeId.Unwrap();
    scope.active_ = true;
    return Result<DguiGroupScope>::Ok(std::move(scope));
}
auto DguiGroupScope::End() -> Result<void> {
    if (!active_ || context_ == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DguiGroupScope::End called without an active scope",
                                 duct::ErrorSubsystem::Editor);
    }
    auto valid = ValidateContext(*context_, true);
    if (valid.IsErr())
        return valid;
    auto closed = context_->CloseSemanticScope(scopeId_, DguiSemanticScopeKind::Group, true);
    if (closed.IsErr())
        return closed;
    active_ = false;
    context_ = nullptr;
    scopeId_ = 0;
    return Result<void>::Ok();
}

DguiDisabledScope::~DguiDisabledScope() {
    if (!active_)
        return;
    if (context_ != nullptr && !context_->IsActive()) {
        context_ = nullptr;
        scopeId_ = 0;
        active_ = false;
        return;
    }
    auto ended = End();
    if (ended.IsErr())
        TerminateScopeViolation();
}
DguiDisabledScope::DguiDisabledScope(DguiDisabledScope&& other) noexcept
    : context_(other.context_), scopeId_(other.scopeId_), active_(other.active_) {
    other.context_ = nullptr;
    other.scopeId_ = 0;
    other.active_ = false;
}
auto DguiDisabledScope::operator=(DguiDisabledScope&& other) noexcept -> DguiDisabledScope& {
    if (this == &other)
        return *this;
    if (active_) {
        auto ended = End();
        if (ended.IsErr())
            TerminateScopeViolation();
    }
    context_ = other.context_;
    scopeId_ = other.scopeId_;
    active_ = other.active_;
    other.context_ = nullptr;
    other.scopeId_ = 0;
    other.active_ = false;
    return *this;
}
auto DguiDisabledScope::Begin(const DguiContext& context) -> Result<DguiDisabledScope> {
    auto valid = ValidateContext(context, true);
    if (valid.IsErr()) {
        return Result<DguiDisabledScope>::Err(std::move(valid).TakeError());
    }
    auto scopeId = context.RegisterSemanticScope(DguiSemanticScopeKind::Disabled, true);
    if (scopeId.IsErr()) {
        return Result<DguiDisabledScope>::Err(std::move(scopeId).TakeError());
    }
    ImGui::BeginDisabled();
    DguiDisabledScope scope;
    scope.context_ = &context;
    scope.scopeId_ = scopeId.Unwrap();
    scope.active_ = true;
    return Result<DguiDisabledScope>::Ok(std::move(scope));
}
auto DguiDisabledScope::End() -> Result<void> {
    if (!active_ || context_ == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DguiDisabledScope::End called without an active scope",
                                 duct::ErrorSubsystem::Editor);
    }
    auto valid = ValidateContext(*context_, true);
    if (valid.IsErr())
        return valid;
    auto closed = context_->CloseSemanticScope(scopeId_, DguiSemanticScopeKind::Disabled, true);
    if (closed.IsErr())
        return closed;
    active_ = false;
    context_ = nullptr;
    scopeId_ = 0;
    return Result<void>::Ok();
}

DguiStyleScope::~DguiStyleScope() {
    if (!active_)
        return;
    if (context_ != nullptr && !context_->IsActive()) {
        context_ = nullptr;
        scopeId_ = 0;
        active_ = false;
        return;
    }
    auto ended = End();
    if (ended.IsErr())
        TerminateScopeViolation();
}
DguiStyleScope::DguiStyleScope(DguiStyleScope&& other) noexcept
    : context_(other.context_), nativeStyleToken_(other.nativeStyleToken_),
      scopeId_(other.scopeId_), active_(other.active_) {
    other.context_ = nullptr;
    other.nativeStyleToken_ = 0;
    other.scopeId_ = 0;
    other.active_ = false;
}
auto DguiStyleScope::operator=(DguiStyleScope&& other) noexcept -> DguiStyleScope& {
    if (this == &other)
        return *this;
    if (active_) {
        auto ended = End();
        if (ended.IsErr())
            TerminateScopeViolation();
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
auto DguiStyleScope::Begin(const DguiContext& context, const DguiStyleScopeDesc& desc)
    -> Result<DguiStyleScope> {
    auto valid = ValidateContext(context, true);
    if (valid.IsErr()) {
        return Result<DguiStyleScope>::Err(std::move(valid).TakeError());
    }
    auto nativeStyle = detail::PushNativeStylePreset(context, desc);
    if (nativeStyle.IsErr()) {
        return Result<DguiStyleScope>::Err(std::move(nativeStyle).TakeError());
    }
    const std::uint8_t nativeStyleToken = nativeStyle.Unwrap();
    auto scopeId =
        context.RegisterSemanticScope(DguiSemanticScopeKind::Style, true, nativeStyleToken);
    if (scopeId.IsErr()) {
        detail::PopNativeStyle(nativeStyleToken);
        return Result<DguiStyleScope>::Err(std::move(scopeId).TakeError());
    }
    DguiStyleScope scope;
    scope.context_ = &context;
    scope.nativeStyleToken_ = nativeStyleToken;
    scope.scopeId_ = scopeId.Unwrap();
    scope.active_ = true;
    return Result<DguiStyleScope>::Ok(std::move(scope));
}
auto DguiStyleScope::End() -> Result<void> {
    if (!active_ || context_ == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DguiStyleScope::End called without an active scope",
                                 duct::ErrorSubsystem::Editor);
    }
    auto valid = ValidateContext(*context_, true);
    if (valid.IsErr())
        return valid;
    auto closed = context_->CloseSemanticScope(scopeId_, DguiSemanticScopeKind::Style, true,
                                               nativeStyleToken_);
    if (closed.IsErr())
        return closed;
    context_ = nullptr;
    nativeStyleToken_ = 0;
    scopeId_ = 0;
    active_ = false;
    return Result<void>::Ok();
}

DguiPopupScope::~DguiPopupScope() {
    if (!active_)
        return;
    if (context_ != nullptr && !context_->IsActive()) {
        context_ = nullptr;
        scopeId_ = 0;
        active_ = false;
        interaction_ = {};
        return;
    }
    auto ended = End();
    if (ended.IsErr())
        TerminateScopeViolation();
}
DguiPopupScope::DguiPopupScope(DguiPopupScope&& other) noexcept
    : context_(other.context_), scopeId_(other.scopeId_), active_(other.active_),
      scopeKind_(other.scopeKind_), scopeVariant_(other.scopeVariant_),
      interaction_(other.interaction_) {
    other.context_ = nullptr;
    other.scopeId_ = 0;
    other.active_ = false;
    other.scopeKind_ = DguiSemanticScopeKind::Popup;
    other.scopeVariant_ = 0;
    other.interaction_ = {};
}
auto DguiPopupScope::operator=(DguiPopupScope&& other) noexcept -> DguiPopupScope& {
    if (this == &other)
        return *this;
    if (active_) {
        auto ended = End();
        if (ended.IsErr())
            TerminateScopeViolation();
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
    other.scopeKind_ = DguiSemanticScopeKind::Popup;
    other.scopeVariant_ = 0;
    other.interaction_ = {};
    return *this;
}
auto DguiPopupScope::Begin(const DguiContext& context, const DguiPopupDesc& desc)
    -> Result<DguiPopupScope> {
    auto validId = ValidateStableId(desc.stableId, "DGUI popup scope");
    if (validId.IsErr()) {
        return Result<DguiPopupScope>::Err(std::move(validId).TakeError());
    }
    auto validDesc = ValidatePopupDesc(desc);
    if (validDesc.IsErr()) {
        return Result<DguiPopupScope>::Err(std::move(validDesc).TakeError());
    }
    auto valid = ValidateContext(context, true);
    if (valid.IsErr()) {
        return Result<DguiPopupScope>::Err(std::move(valid).TakeError());
    }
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
    if (desc.initialSize.x > 0.0F) {
        ImGui::SetNextWindowSize(ToImVec2(desc.initialSize), ImGuiCond_Appearing);
    }
    DguiPopupScope scope;
    scope.context_ = &context;
    scope.interaction_.visible = ImGui::BeginPopup(std::string(desc.stableId).c_str(), flags);
    if (scope.interaction_.visible) {
        auto scopeId = context.RegisterSemanticScope(DguiSemanticScopeKind::Popup, true);
        if (scopeId.IsErr()) {
            ImGui::EndPopup();
            return Result<DguiPopupScope>::Err(std::move(scopeId).TakeError());
        }
        scope.scopeId_ = scopeId.Unwrap();
        scope.active_ = true;
    }
    return Result<DguiPopupScope>::Ok(std::move(scope));
}
auto DguiPopupScope::BeginModal(const DguiContext& context, const DguiPopupDesc& desc)
    -> Result<DguiPopupScope> {
    auto validId = ValidateStableId(desc.stableId, "DGUI modal popup scope");
    if (validId.IsErr()) {
        return Result<DguiPopupScope>::Err(std::move(validId).TakeError());
    }
    auto validDesc = ValidatePopupDesc(desc);
    if (validDesc.IsErr()) {
        return Result<DguiPopupScope>::Err(std::move(validDesc).TakeError());
    }
    auto valid = ValidateContext(context, true);
    if (valid.IsErr()) {
        return Result<DguiPopupScope>::Err(std::move(valid).TakeError());
    }
    auto allowed = context.ValidatePopupOpenRequest(desc.stableId);
    if (allowed.IsErr()) {
        return Result<DguiPopupScope>::Err(std::move(allowed).TakeError());
    }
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
    if (desc.initialSize.x > 0.0F) {
        ImGui::SetNextWindowSize(ToImVec2(desc.initialSize), ImGuiCond_Appearing);
    }
    std::uint8_t nativeStyleToken = 0;
    if (desc.applyDefaultModalStyle) {
        auto pushedStyle = detail::PushNativeModalPopupStyle(context);
        if (pushedStyle.IsErr()) {
            return Result<DguiPopupScope>::Err(std::move(pushedStyle).TakeError());
        }
        nativeStyleToken = pushedStyle.Unwrap();
    }
    const std::string label = NativePopupLabel(desc);
    const std::string stableId = std::string(desc.stableId);
    DguiPopupScope scope;
    scope.context_ = &context;
    scope.scopeKind_ = DguiSemanticScopeKind::ModalPopup;
    scope.scopeVariant_ = nativeStyleToken;
    scope.interaction_.visible = ImGui::BeginPopupModal(label.c_str(), nullptr, flags);
    if (scope.interaction_.visible) {
        auto registered = context.RegisterVisibleModal(
            desc.stableId, static_cast<std::uint32_t>(ImGui::GetID(stableId.c_str())));
        if (registered.IsErr()) {
            ImGui::EndPopup();
            detail::PopNativeStyle(nativeStyleToken);
            return Result<DguiPopupScope>::Err(std::move(registered).TakeError());
        }
        auto scopeId = context.RegisterSemanticScope(DguiSemanticScopeKind::ModalPopup, true,
                                                     scope.scopeVariant_);
        if (scopeId.IsErr()) {
            ImGui::EndPopup();
            detail::PopNativeStyle(nativeStyleToken);
            return Result<DguiPopupScope>::Err(std::move(scopeId).TakeError());
        }
        scope.scopeId_ = scopeId.Unwrap();
        scope.active_ = true;
        scope.interaction_.escapePressed =
            desc.closeOnEscape && ImGui::IsKeyPressed(ImGuiKey_Escape);
        scope.interaction_.enterPressed =
            desc.activateDefaultActionOnEnter &&
            (ImGui::IsKeyPressed(ImGuiKey_Enter) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter));
        if (scope.interaction_.escapePressed) {
            ImGui::CloseCurrentPopup();
        }
    } else {
        detail::PopNativeStyle(nativeStyleToken);
    }
    return Result<DguiPopupScope>::Ok(std::move(scope));
}
auto DguiPopupScope::End() -> Result<void> {
    if (!active_ || context_ == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DguiPopupScope::End called without an active scope",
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
    scopeKind_ = DguiSemanticScopeKind::Popup;
    scopeVariant_ = 0;
    interaction_ = {};
    return Result<void>::Ok();
}

DguiChildScope::~DguiChildScope() {
    if (!active_)
        return;
    if (context_ != nullptr && !context_->IsActive()) {
        context_ = nullptr;
        scopeId_ = 0;
        active_ = false;
        visible_ = false;
        return;
    }
    auto ended = End();
    if (ended.IsErr())
        TerminateScopeViolation();
}
DguiChildScope::DguiChildScope(DguiChildScope&& other) noexcept
    : context_(other.context_), scopeId_(other.scopeId_), active_(other.active_),
      visible_(other.visible_) {
    other.context_ = nullptr;
    other.scopeId_ = 0;
    other.active_ = false;
    other.visible_ = false;
}
auto DguiChildScope::operator=(DguiChildScope&& other) noexcept -> DguiChildScope& {
    if (this == &other)
        return *this;
    if (active_) {
        auto ended = End();
        if (ended.IsErr())
            TerminateScopeViolation();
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
auto DguiChildScope::Begin(const DguiContext& context, const DguiChildDesc& desc)
    -> Result<DguiChildScope> {
    auto validDesc = ValidateChildDesc(desc);
    if (validDesc.IsErr()) {
        return Result<DguiChildScope>::Err(std::move(validDesc).TakeError());
    }
    auto valid = ValidateContext(context, true);
    if (valid.IsErr()) {
        return Result<DguiChildScope>::Err(std::move(valid).TakeError());
    }
    auto scopeId = context.RegisterSemanticScope(DguiSemanticScopeKind::Child, true);
    if (scopeId.IsErr()) {
        return Result<DguiChildScope>::Err(std::move(scopeId).TakeError());
    }
    ImGuiWindowFlags flags =
        desc.noScrollbar ? ImGuiWindowFlags_NoScrollbar : ImGuiWindowFlags_None;
    if (desc.resetScrollToTop) {
        ImGui::SetNextWindowScroll(ImVec2{-1.0F, 0.0F});
    }
    DguiChildScope scope;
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
                desc.verticalScrollbarSemanticTarget,
                DguiSemanticTargetKind::VerticalScrollbarThumb, *scrollbarThumb);
        }
    }
    if (recordedScrollbar.IsErr()) {
        ImGui::EndChild();
        auto closed =
            context.CloseSemanticScope(scope.scopeId_, DguiSemanticScopeKind::Child, true);
        scope.context_ = nullptr;
        scope.scopeId_ = 0;
        scope.active_ = false;
        scope.visible_ = false;
        if (closed.IsErr()) {
            return Result<DguiChildScope>::Err(std::move(closed).TakeError());
        }
        return Result<DguiChildScope>::Err(std::move(recordedScrollbar).TakeError());
    }
    return Result<DguiChildScope>::Ok(std::move(scope));
}
auto DguiChildScope::End() -> Result<void> {
    if (!active_ || context_ == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DguiChildScope::End called without an active scope",
                                 duct::ErrorSubsystem::Editor);
    }
    auto valid = ValidateContext(*context_, true);
    if (valid.IsErr())
        return valid;
    auto closed = context_->CloseSemanticScope(scopeId_, DguiSemanticScopeKind::Child, true);
    if (closed.IsErr())
        return closed;
    context_ = nullptr;
    scopeId_ = 0;
    active_ = false;
    visible_ = false;
    return Result<void>::Ok();
}

DguiMenuBarScope::~DguiMenuBarScope() {
    if (!active_)
        return;
    if (context_ != nullptr && !context_->IsActive()) {
        context_ = nullptr;
        scopeId_ = 0;
        active_ = false;
        visible_ = false;
        return;
    }
    auto ended = End();
    if (ended.IsErr())
        TerminateScopeViolation();
}

DguiMenuBarScope::DguiMenuBarScope(DguiMenuBarScope&& other) noexcept
    : context_(other.context_), scopeId_(other.scopeId_), active_(other.active_),
      visible_(other.visible_) {
    other.context_ = nullptr;
    other.scopeId_ = 0;
    other.active_ = false;
    other.visible_ = false;
}

auto DguiMenuBarScope::operator=(DguiMenuBarScope&& other) noexcept -> DguiMenuBarScope& {
    if (this == &other)
        return *this;
    if (active_) {
        auto ended = End();
        if (ended.IsErr())
            TerminateScopeViolation();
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

auto DguiMenuBarScope::Begin(const DguiContext& context) -> Result<DguiMenuBarScope> {
    auto valid = ValidateContext(context, true);
    if (valid.IsErr()) {
        return Result<DguiMenuBarScope>::Err(std::move(valid).TakeError());
    }

    DguiMenuBarScope scope;
    scope.context_ = &context;
    scope.visible_ = ImGui::BeginMenuBar();
    if (scope.visible_) {
        auto scopeId = context.RegisterSemanticScope(DguiSemanticScopeKind::MenuBar, true);
        if (scopeId.IsErr()) {
            ImGui::EndMenuBar();
            return Result<DguiMenuBarScope>::Err(std::move(scopeId).TakeError());
        }
        scope.scopeId_ = scopeId.Unwrap();
        scope.active_ = true;
    }
    return Result<DguiMenuBarScope>::Ok(std::move(scope));
}

auto DguiMenuBarScope::End() -> Result<void> {
    if (!active_ || context_ == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DguiMenuBarScope::End called without an active scope",
                                 duct::ErrorSubsystem::Editor);
    }
    auto valid = ValidateContext(*context_, true);
    if (valid.IsErr())
        return valid;
    auto closed = context_->CloseSemanticScope(scopeId_, DguiSemanticScopeKind::MenuBar, true);
    if (closed.IsErr())
        return closed;
    active_ = false;
    visible_ = false;
    context_ = nullptr;
    scopeId_ = 0;
    return Result<void>::Ok();
}

DguiMenuScope::~DguiMenuScope() {
    if (!active_)
        return;
    if (context_ != nullptr && !context_->IsActive()) {
        context_ = nullptr;
        scopeId_ = 0;
        active_ = false;
        visible_ = false;
        return;
    }
    auto ended = End();
    if (ended.IsErr())
        TerminateScopeViolation();
}

DguiMenuScope::DguiMenuScope(DguiMenuScope&& other) noexcept
    : context_(other.context_), scopeId_(other.scopeId_), active_(other.active_),
      visible_(other.visible_) {
    other.context_ = nullptr;
    other.scopeId_ = 0;
    other.active_ = false;
    other.visible_ = false;
}

auto DguiMenuScope::operator=(DguiMenuScope&& other) noexcept -> DguiMenuScope& {
    if (this == &other)
        return *this;
    if (active_) {
        auto ended = End();
        if (ended.IsErr())
            TerminateScopeViolation();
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

auto DguiMenuScope::Begin(const DguiContext& context, std::string_view label,
                          ui_theme::UiFontRole fontRole) -> Result<DguiMenuScope> {
    auto validLabel = ValidateMenuLabel(label, "DGUI menu");
    if (validLabel.IsErr()) {
        return Result<DguiMenuScope>::Err(std::move(validLabel).TakeError());
    }
    auto valid = ValidateContext(context, true);
    if (valid.IsErr()) {
        return Result<DguiMenuScope>::Err(std::move(valid).TakeError());
    }
    auto font = ResolveControlFont(context, fontRole, "DGUI menu");
    if (font.IsErr()) {
        return Result<DguiMenuScope>::Err(std::move(font).TakeError());
    }
    const auto resolvedFont = font.Unwrap();
    const ScopedControlFont activeFont{resolvedFont.nativeFont, resolvedFont.binding.sizePx};

    DguiMenuScope scope;
    scope.context_ = &context;
    scope.visible_ = ImGui::BeginMenu(std::string(label).c_str());
    if (scope.visible_) {
        auto scopeId = context.RegisterSemanticScope(DguiSemanticScopeKind::Menu, true);
        if (scopeId.IsErr()) {
            ImGui::EndMenu();
            return Result<DguiMenuScope>::Err(std::move(scopeId).TakeError());
        }
        scope.scopeId_ = scopeId.Unwrap();
        scope.active_ = true;
    }
    return Result<DguiMenuScope>::Ok(std::move(scope));
}

auto DguiMenuScope::End() -> Result<void> {
    if (!active_ || context_ == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DguiMenuScope::End called without an active scope",
                                 duct::ErrorSubsystem::Editor);
    }
    auto valid = ValidateContext(*context_, true);
    if (valid.IsErr())
        return valid;
    auto closed = context_->CloseSemanticScope(scopeId_, DguiSemanticScopeKind::Menu, true);
    if (closed.IsErr())
        return closed;
    active_ = false;
    visible_ = false;
    context_ = nullptr;
    scopeId_ = 0;
    return Result<void>::Ok();
}

auto MenuItem(const DguiContext& context, const DguiMenuItemDesc& desc)
    -> Result<DguiMenuItemResult> {
    auto validLabel = ValidateMenuLabel(desc.label, "DGUI menu item");
    if (validLabel.IsErr()) {
        return Result<DguiMenuItemResult>::Err(std::move(validLabel).TakeError());
    }
    auto valid = ValidateContext(context, true);
    if (valid.IsErr()) {
        return Result<DguiMenuItemResult>::Err(std::move(valid).TakeError());
    }
    auto font = ResolveControlFont(context, desc.fontRole, "DGUI menu item");
    if (font.IsErr()) {
        return Result<DguiMenuItemResult>::Err(std::move(font).TakeError());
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
    return Result<DguiMenuItemResult>::Ok(DguiMenuItemResult{
        .activated = !desc.disabled && activated,
    });
}

auto TextInput(const DguiContext& context, const DguiTextInputDesc& desc)
    -> Result<DguiTextInputResult> {
    // Known ImGui host lock: selection, clipboard, IME, and cursor state stay native; see dgui.md.
    auto validDesc = ValidateTextInputDesc(desc);
    if (validDesc.IsErr()) {
        return Result<DguiTextInputResult>::Err(std::move(validDesc).TakeError());
    }
    auto valid = ValidateContext(context, true);
    if (valid.IsErr()) {
        return Result<DguiTextInputResult>::Err(std::move(valid).TakeError());
    }
    auto idScope = DguiIdScope::Begin(context, desc.id);
    if (idScope.IsErr()) {
        return Result<DguiTextInputResult>::Err(std::move(idScope).TakeError());
    }
    auto activeIdScope = std::move(idScope).Unwrap();
    if (desc.width > 0.0F) {
        ImGui::SetNextItemWidth(desc.width);
    }
    auto font = ResolveTextInputFont(context, desc.font, "DGUI text input");
    if (font.IsErr()) {
        return Result<DguiTextInputResult>::Err(std::move(font).TakeError());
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
    const DguiInteractionResult interaction = detail::CaptureActivatedNativeInteraction(changed);
    auto closed = activeIdScope.End();
    if (closed.IsErr()) {
        return Result<DguiTextInputResult>::Err(std::move(closed).TakeError());
    }
    return Result<DguiTextInputResult>::Ok(interaction);
}

auto TextInput(const DguiContext& context, const DguiDynamicTextInputDesc& desc)
    -> Result<DguiTextInputResult> {
    auto validDesc = ValidateTextInputDesc(desc);
    if (validDesc.IsErr()) {
        return Result<DguiTextInputResult>::Err(std::move(validDesc).TakeError());
    }
    auto valid = ValidateContext(context, true);
    if (valid.IsErr()) {
        return Result<DguiTextInputResult>::Err(std::move(valid).TakeError());
    }
    auto idScope = DguiIdScope::Begin(context, desc.id);
    if (idScope.IsErr()) {
        return Result<DguiTextInputResult>::Err(std::move(idScope).TakeError());
    }
    auto activeIdScope = std::move(idScope).Unwrap();
    if (desc.width > 0.0F) {
        ImGui::SetNextItemWidth(desc.width);
    }
    auto font = ResolveTextInputFont(context, desc.font, "DGUI dynamic text input");
    if (font.IsErr()) {
        return Result<DguiTextInputResult>::Err(std::move(font).TakeError());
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
    const bool changed =
        desc.placeholder.empty()
            ? ImGui::InputText("##dgui.dynamic_text_input", desc.value->data(),
                               desc.value->capacity() + 1U, flags, ResizeDynamicTextInput,
                               &callbackData)
            : ImGui::InputTextWithHint("##dgui.dynamic_text_input",
                                       std::string(desc.placeholder).c_str(), desc.value->data(),
                                       desc.value->capacity() + 1U, flags, ResizeDynamicTextInput,
                                       &callbackData);
    const DguiInteractionResult interaction = detail::CaptureActivatedNativeInteraction(changed);
    auto closed = activeIdScope.End();
    if (closed.IsErr()) {
        return Result<DguiTextInputResult>::Err(std::move(closed).TakeError());
    }
    return Result<DguiTextInputResult>::Ok(interaction);
}

auto SelectOption(const DguiContext& context, const DguiSelectOptionDesc& desc)
    -> Result<DguiSelectOptionResult> {
    auto validId = ValidateDguiId(desc.id, "DGUI select option");
    if (validId.IsErr()) {
        return Result<DguiSelectOptionResult>::Err(std::move(validId).TakeError());
    }
    if (desc.label.empty()) {
        return Result<DguiSelectOptionResult>::Err(ErrorCode::InvalidData,
                                                   "DGUI select option requires a display label",
                                                   duct::ErrorSubsystem::Editor);
    }
    if (static_cast<std::size_t>(desc.fontRole) >= ui_theme::kUiFontRoleCount) {
        return Result<DguiSelectOptionResult>::Err(ErrorCode::InvalidData,
                                                   "DGUI select option font role is out of range",
                                                   duct::ErrorSubsystem::Editor);
    }
    auto valid = ValidateContext(context, true);
    if (valid.IsErr()) {
        return Result<DguiSelectOptionResult>::Err(std::move(valid).TakeError());
    }
    auto idScope = DguiIdScope::Begin(context, desc.id);
    if (idScope.IsErr()) {
        return Result<DguiSelectOptionResult>::Err(std::move(idScope).TakeError());
    }
    auto activeIdScope = std::move(idScope).Unwrap();
    auto font = ResolveControlFont(context, desc.fontRole, "DGUI select option");
    if (font.IsErr()) {
        return Result<DguiSelectOptionResult>::Err(std::move(font).TakeError());
    }
    const auto resolvedFont = font.Unwrap();
    ScopedControlFont scopedFont(resolvedFont.nativeFont, resolvedFont.binding.sizePx);
    const std::string nativeLabel = NativeLabel(desc.label, "dgui.select_option");
    const bool pressed = ImGui::Selectable(nativeLabel.c_str(), desc.selected);
    const DguiInteractionResult interaction = detail::CaptureNativeInteraction(pressed);
    auto closed = activeIdScope.End();
    if (closed.IsErr()) {
        return Result<DguiSelectOptionResult>::Err(std::move(closed).TakeError());
    }
    return Result<DguiSelectOptionResult>::Ok(DguiSelectOptionResult{
        .interaction = interaction,
        .selected = desc.selected,
    });
}

auto KeyPressed(const DguiContext& context, DguiKey key, bool repeat)
    -> Result<DguiKeyPressResult> {
    auto valid = ValidateContext(context, true);
    if (valid.IsErr()) {
        return Result<DguiKeyPressResult>::Err(std::move(valid).TakeError());
    }
    ImGuiKey nativeKey = ImGuiKey_None;
    switch (key) {
    case DguiKey::Escape:
        nativeKey = ImGuiKey_Escape;
        break;
    case DguiKey::A:
        nativeKey = ImGuiKey_A;
        break;
    case DguiKey::E:
        nativeKey = ImGuiKey_E;
        break;
    case DguiKey::N:
        nativeKey = ImGuiKey_N;
        break;
    case DguiKey::Q:
        nativeKey = ImGuiKey_Q;
        break;
    case DguiKey::R:
        nativeKey = ImGuiKey_R;
        break;
    case DguiKey::T:
        nativeKey = ImGuiKey_T;
        break;
    case DguiKey::W:
        nativeKey = ImGuiKey_W;
        break;
    case DguiKey::Insert:
        nativeKey = ImGuiKey_Insert;
        break;
    case DguiKey::Enter:
        return Result<DguiKeyPressResult>::Ok(
            DguiKeyPressResult{.pressed = ImGui::IsKeyPressed(ImGuiKey_Enter, repeat) ||
                                          ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, repeat)});
    case DguiKey::Tab:
        nativeKey = ImGuiKey_Tab;
        break;
    case DguiKey::Backspace:
        nativeKey = ImGuiKey_Backspace;
        break;
    case DguiKey::Delete:
        nativeKey = ImGuiKey_Delete;
        break;
    case DguiKey::F2:
        nativeKey = ImGuiKey_F2;
        break;
    case DguiKey::UpArrow:
        nativeKey = ImGuiKey_UpArrow;
        break;
    case DguiKey::DownArrow:
        nativeKey = ImGuiKey_DownArrow;
        break;
    default:
        return Result<DguiKeyPressResult>::Err(ErrorCode::InvalidData,
                                               "DGUI key query received an unknown key",
                                               duct::ErrorSubsystem::Editor);
    }
    return Result<DguiKeyPressResult>::Ok(
        DguiKeyPressResult{.pressed = ImGui::IsKeyPressed(nativeKey, repeat)});
}

auto QueryInputState(const DguiContext& context) -> Result<DguiInputState> {
    auto valid = ValidateContext(context, true);
    if (valid.IsErr()) {
        return Result<DguiInputState>::Err(std::move(valid).TakeError());
    }
    const ImGuiIO& io = ImGui::GetIO();
    return Result<DguiInputState>::Ok(DguiInputState{
        .textInputActive = io.WantTextInput,
        .shiftDown = io.KeyShift,
        .ctrlDown = io.KeyCtrl,
        .primaryPointerDown = ImGui::IsMouseDown(ImGuiMouseButton_Left),
        .primaryPointerPressed = ImGui::IsMouseClicked(ImGuiMouseButton_Left),
        .primaryPointerReleased = ImGui::IsMouseReleased(ImGuiMouseButton_Left),
        .pointerPosition = {.x = io.MousePos.x, .y = io.MousePos.y},
        .pointerDelta = {.x = io.MouseDelta.x, .y = io.MouseDelta.y},
        .scrollDelta = {.x = io.MouseWheelH, .y = io.MouseWheel},
        .pointerViewport = DguiPlatformViewportId{io.MouseHoveredViewport},
    });
}

auto OpenPopup(const DguiContext& context, std::string_view id) -> Result<void> {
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

auto ClosePopup(const DguiContext& context, std::string_view id) -> Result<void> {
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

auto CloseCurrentPopup(const DguiContext& context) -> Result<void> {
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

auto IsPopupOpen(const DguiContext& context, std::string_view id) -> Result<bool> {
    auto validId = ValidateStableId(id, "DGUI popup");
    if (validId.IsErr()) {
        return Result<bool>::Err(std::move(validId).TakeError());
    }
    auto valid = ValidateContext(context, true);
    if (valid.IsErr()) {
        return Result<bool>::Err(std::move(valid).TakeError());
    }
    return Result<bool>::Ok(ImGui::IsPopupOpen(std::string(id).c_str()));
}

auto BoolEdit(const DguiContext& context, const DguiBoolEditDesc& desc)
    -> Result<DguiEditResult<bool>> {
    auto identity = ValidateEditIdentity(desc.id, desc.label, "DGUI bool edit");
    if (identity.IsErr()) {
        return Result<DguiEditResult<bool>>::Err(std::move(identity).TakeError());
    }
    auto valid = ValidateContext(context, true);
    if (valid.IsErr()) {
        return Result<DguiEditResult<bool>>::Err(std::move(valid).TakeError());
    }
    auto idScope = DguiIdScope::Begin(context, desc.id);
    if (idScope.IsErr()) {
        return Result<DguiEditResult<bool>>::Err(std::move(idScope).TakeError());
    }
    auto activeIdScope = std::move(idScope).Unwrap();
    bool value = desc.value;
    const bool changed = ImGui::Checkbox(NativeLabel(desc.label, "dgui.bool_edit").c_str(), &value);
    const DguiInteractionResult interaction = detail::CaptureActivatedNativeInteraction(changed);
    auto closed = activeIdScope.End();
    if (closed.IsErr()) {
        return Result<DguiEditResult<bool>>::Err(std::move(closed).TakeError());
    }
    return Result<DguiEditResult<bool>>::Ok(DguiEditResult<bool>{
        .interaction = interaction,
        .value = value,
    });
}

auto Int32Edit(const DguiContext& context, const DguiInt32EditDesc& desc)
    -> Result<DguiEditResult<std::int32_t>> {
    auto identity = ValidateEditIdentity(desc.id, desc.label, "DGUI int32 edit");
    if (identity.IsErr()) {
        return Result<DguiEditResult<std::int32_t>>::Err(std::move(identity).TakeError());
    }
    auto valid = ValidateContext(context, true);
    if (valid.IsErr()) {
        return Result<DguiEditResult<std::int32_t>>::Err(std::move(valid).TakeError());
    }
    auto idScope = DguiIdScope::Begin(context, desc.id);
    if (idScope.IsErr()) {
        return Result<DguiEditResult<std::int32_t>>::Err(std::move(idScope).TakeError());
    }
    auto activeIdScope = std::move(idScope).Unwrap();
    int value = desc.value;
    const bool changed =
        ImGui::InputInt(NativeLabel(desc.label, "dgui.int32_edit").c_str(), &value);
    const DguiInteractionResult interaction = detail::CaptureActivatedNativeInteraction(changed);
    auto closed = activeIdScope.End();
    if (closed.IsErr()) {
        return Result<DguiEditResult<std::int32_t>>::Err(std::move(closed).TakeError());
    }
    return Result<DguiEditResult<std::int32_t>>::Ok(DguiEditResult<std::int32_t>{
        .interaction = interaction,
        .value = static_cast<std::int32_t>(value),
    });
}

auto FloatEdit(const DguiContext& context, const DguiFloatEditDesc& desc)
    -> Result<DguiEditResult<float>> {
    auto identity = ValidateEditIdentity(desc.id, desc.label, "DGUI float edit");
    if (identity.IsErr()) {
        return Result<DguiEditResult<float>>::Err(std::move(identity).TakeError());
    }
    auto valid = ValidateContext(context, true);
    if (valid.IsErr()) {
        return Result<DguiEditResult<float>>::Err(std::move(valid).TakeError());
    }
    auto idScope = DguiIdScope::Begin(context, desc.id);
    if (idScope.IsErr()) {
        return Result<DguiEditResult<float>>::Err(std::move(idScope).TakeError());
    }
    auto activeIdScope = std::move(idScope).Unwrap();
    float value = desc.value;
    const bool changed =
        ImGui::InputFloat(NativeLabel(desc.label, "dgui.float_edit").c_str(), &value);
    const DguiInteractionResult interaction = detail::CaptureActivatedNativeInteraction(changed);
    auto closed = activeIdScope.End();
    if (closed.IsErr()) {
        return Result<DguiEditResult<float>>::Err(std::move(closed).TakeError());
    }
    return Result<DguiEditResult<float>>::Ok(DguiEditResult<float>{
        .interaction = interaction,
        .value = value,
    });
}

auto Float3Edit(const DguiContext& context, const DguiFloat3EditDesc& desc)
    -> Result<DguiEditResult<math::float3>> {
    auto identity = ValidateEditIdentity(desc.id, desc.label, "DGUI float3 edit");
    if (identity.IsErr()) {
        return Result<DguiEditResult<math::float3>>::Err(std::move(identity).TakeError());
    }
    auto valid = ValidateContext(context, true);
    if (valid.IsErr()) {
        return Result<DguiEditResult<math::float3>>::Err(std::move(valid).TakeError());
    }
    auto idScope = DguiIdScope::Begin(context, desc.id);
    if (idScope.IsErr()) {
        return Result<DguiEditResult<math::float3>>::Err(std::move(idScope).TakeError());
    }
    auto activeIdScope = std::move(idScope).Unwrap();
    float value[3] = {desc.value.x, desc.value.y, desc.value.z};
    const bool changed =
        ImGui::InputFloat3(NativeLabel(desc.label, "dgui.float3_edit").c_str(), value);
    const DguiInteractionResult interaction = detail::CaptureActivatedNativeInteraction(changed);
    auto closed = activeIdScope.End();
    if (closed.IsErr()) {
        return Result<DguiEditResult<math::float3>>::Err(std::move(closed).TakeError());
    }
    return Result<DguiEditResult<math::float3>>::Ok(DguiEditResult<math::float3>{
        .interaction = interaction,
        .value = math::float3{value[0], value[1], value[2]},
    });
}

DguiTreeNodeScope::~DguiTreeNodeScope() {
    if (!active_)
        return;
    if (context_ != nullptr && !context_->IsActive()) {
        context_ = nullptr;
        scopeId_ = 0;
        active_ = false;
        open_ = false;
        clicked_ = false;
        popRequired_ = false;
        return;
    }
    auto ended = End();
    if (ended.IsErr())
        TerminateScopeViolation();
}

DguiTreeNodeScope::DguiTreeNodeScope(DguiTreeNodeScope&& other) noexcept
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

auto DguiTreeNodeScope::operator=(DguiTreeNodeScope&& other) noexcept -> DguiTreeNodeScope& {
    if (this == &other)
        return *this;
    if (active_) {
        auto ended = End();
        if (ended.IsErr())
            TerminateScopeViolation();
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

auto DguiTreeNodeScope::Begin(const DguiContext& context, const DguiTreeNodeDesc& desc)
    -> Result<DguiTreeNodeScope> {
    auto validDesc = ValidateTreeNodeDesc(desc);
    if (validDesc.IsErr()) {
        return Result<DguiTreeNodeScope>::Err(std::move(validDesc).TakeError());
    }
    auto valid = ValidateContext(context, true);
    if (valid.IsErr()) {
        return Result<DguiTreeNodeScope>::Err(std::move(valid).TakeError());
    }

    ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_SpanAvailWidth;
    if (desc.leaf)
        flags |= ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen;
    if (desc.selected)
        flags |= ImGuiTreeNodeFlags_Selected;
    if (desc.defaultOpen)
        flags |= ImGuiTreeNodeFlags_DefaultOpen;

    auto idScope = DguiIdScope::Begin(context, desc.id);
    if (idScope.IsErr()) {
        return Result<DguiTreeNodeScope>::Err(std::move(idScope).TakeError());
    }

    const std::string nativeLabel = NativeLabel(desc.label, "dgui.tree_node");
    DguiTreeNodeScope scope;
    scope.context_ = &context;
    scope.idScope_ = std::move(idScope).Unwrap();
    scope.open_ = ImGui::TreeNodeEx(nativeLabel.c_str(), flags);
    scope.clicked_ = ImGui::IsItemClicked();
    scope.popRequired_ = scope.open_ && !desc.leaf;
    auto scopeId =
        context.RegisterSemanticScope(DguiSemanticScopeKind::TreeNode, scope.popRequired_);
    if (scopeId.IsErr()) {
        if (scope.popRequired_) {
            ImGui::TreePop();
        }
        auto closedId = scope.idScope_.End();
        if (closedId.IsErr()) {
            return Result<DguiTreeNodeScope>::Err(std::move(closedId).TakeError());
        }
        return Result<DguiTreeNodeScope>::Err(std::move(scopeId).TakeError());
    }
    scope.scopeId_ = scopeId.Unwrap();
    scope.active_ = true;
    return Result<DguiTreeNodeScope>::Ok(std::move(scope));
}

auto DguiTreeNodeScope::End() -> Result<void> {
    if (!active_ || context_ == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DguiTreeNodeScope::End called without an active scope",
                                 duct::ErrorSubsystem::Editor);
    }
    auto valid = ValidateContext(*context_, true);
    if (valid.IsErr())
        return valid;
    auto closed =
        context_->CloseSemanticScope(scopeId_, DguiSemanticScopeKind::TreeNode, popRequired_);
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
