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

[[nodiscard]] auto ValidateDguiId(Id id, std::string_view owner) -> Result<void> {
    if (!id.IsValid()) {
        return Result<void>::Err(ErrorCode::InvalidData, std::string(owner) + " requires an ID",
                                 duct::ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto ValidateTextInputFont(const TextInputFontSource& source,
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

[[nodiscard]] auto ValidateTextInputDesc(const TextInputDesc& desc) -> Result<void> {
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

[[nodiscard]] auto ValidateTextInputDesc(const DynamicTextInputDesc& desc) -> Result<void> {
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

[[nodiscard]] auto ResolveControlFont(const Context& context, ui_theme::UiFontRole role,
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

[[nodiscard]] auto ResolveTextInputFont(const Context& context,
                                        const TextInputFontSource& source,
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
    return Result<void>::Ok();
}

[[nodiscard]] auto NativePopupLabel(const PopupDesc& desc) -> std::string {
    if (desc.title.empty()) {
        return std::string(desc.stableId);
    }
    return std::string(desc.title) + "###" + std::string(desc.stableId);
}

[[noreturn]] void TerminateScopeViolation() noexcept {
    std::terminate();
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

auto SetPointerCursorShape(const Context& context, PointerCursorShape shape)
    -> Result<void> {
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
auto TextWrapped(const Context& context, std::string_view text, ui_theme::UiFontRole fontRole)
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
auto GroupScope::Begin(const Context& context) -> Result<GroupScope> {
    auto valid = ValidateContext(context, true);
    if (valid.IsErr()) {
        return Result<GroupScope>::Err(std::move(valid).TakeError());
    }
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
auto DisabledScope::Begin(const Context& context) -> Result<DisabledScope> {
    auto valid = ValidateContext(context, true);
    if (valid.IsErr()) {
        return Result<DisabledScope>::Err(std::move(valid).TakeError());
    }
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
auto StyleScope::Begin(const Context& context, const StyleScopeDesc& desc)
    -> Result<StyleScope> {
    auto valid = ValidateContext(context, true);
    if (valid.IsErr()) {
        return Result<StyleScope>::Err(std::move(valid).TakeError());
    }
    auto nativeStyle = detail::PushNativeStylePreset(context, desc);
    if (nativeStyle.IsErr()) {
        return Result<StyleScope>::Err(std::move(nativeStyle).TakeError());
    }
    const std::uint8_t nativeStyleToken = nativeStyle.Unwrap();
    auto scopeId =
        context.RegisterSemanticScope(SemanticScopeKind::Style, true, nativeStyleToken);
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
    auto closed = context_->CloseSemanticScope(scopeId_, SemanticScopeKind::Style, true,
                                               nativeStyleToken_);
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
    other.scopeKind_ = SemanticScopeKind::Popup;
    other.scopeVariant_ = 0;
    other.interaction_ = {};
    return *this;
}
auto PopupScope::Begin(const Context& context, const PopupDesc& desc)
    -> Result<PopupScope> {
    auto validId = ValidateStableId(desc.stableId, "DGUI popup scope");
    if (validId.IsErr()) {
        return Result<PopupScope>::Err(std::move(validId).TakeError());
    }
    auto validDesc = ValidatePopupDesc(desc);
    if (validDesc.IsErr()) {
        return Result<PopupScope>::Err(std::move(validDesc).TakeError());
    }
    auto valid = ValidateContext(context, true);
    if (valid.IsErr()) {
        return Result<PopupScope>::Err(std::move(valid).TakeError());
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
    }
    return Result<PopupScope>::Ok(std::move(scope));
}
auto PopupScope::BeginModal(const Context& context, const PopupDesc& desc)
    -> Result<PopupScope> {
    auto validId = ValidateStableId(desc.stableId, "DGUI modal popup scope");
    if (validId.IsErr()) {
        return Result<PopupScope>::Err(std::move(validId).TakeError());
    }
    auto validDesc = ValidatePopupDesc(desc);
    if (validDesc.IsErr()) {
        return Result<PopupScope>::Err(std::move(validDesc).TakeError());
    }
    auto valid = ValidateContext(context, true);
    if (valid.IsErr()) {
        return Result<PopupScope>::Err(std::move(valid).TakeError());
    }
    auto allowed = context.ValidatePopupOpenRequest(desc.stableId);
    if (allowed.IsErr()) {
        return Result<PopupScope>::Err(std::move(allowed).TakeError());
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
        auto scopeId = context.RegisterSemanticScope(SemanticScopeKind::ModalPopup, true,
                                                     scope.scopeVariant_);
        if (scopeId.IsErr()) {
            ImGui::EndPopup();
            detail::PopNativeStyle(nativeStyleToken);
            return Result<PopupScope>::Err(std::move(scopeId).TakeError());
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
auto ChildScope::Begin(const Context& context, const ChildDesc& desc)
    -> Result<ChildScope> {
    auto validDesc = ValidateChildDesc(desc);
    if (validDesc.IsErr()) {
        return Result<ChildScope>::Err(std::move(validDesc).TakeError());
    }
    auto valid = ValidateContext(context, true);
    if (valid.IsErr()) {
        return Result<ChildScope>::Err(std::move(valid).TakeError());
    }
    auto scopeId = context.RegisterSemanticScope(SemanticScopeKind::Child, true);
    if (scopeId.IsErr()) {
        return Result<ChildScope>::Err(std::move(scopeId).TakeError());
    }
    ImGuiWindowFlags flags =
        desc.noScrollbar ? ImGuiWindowFlags_NoScrollbar : ImGuiWindowFlags_None;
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
                desc.verticalScrollbarSemanticTarget,
                SemanticTargetKind::VerticalScrollbarThumb, *scrollbarThumb);
        }
    }
    if (recordedScrollbar.IsErr()) {
        ImGui::EndChild();
        auto closed =
            context.CloseSemanticScope(scope.scopeId_, SemanticScopeKind::Child, true);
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

auto MenuBarScope::Begin(const Context& context) -> Result<MenuBarScope> {
    auto valid = ValidateContext(context, true);
    if (valid.IsErr()) {
        return Result<MenuBarScope>::Err(std::move(valid).TakeError());
    }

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

auto MenuScope::Begin(const Context& context, std::string_view label,
                          ui_theme::UiFontRole fontRole) -> Result<MenuScope> {
    auto validLabel = ValidateMenuLabel(label, "DGUI menu");
    if (validLabel.IsErr()) {
        return Result<MenuScope>::Err(std::move(validLabel).TakeError());
    }
    auto valid = ValidateContext(context, true);
    if (valid.IsErr()) {
        return Result<MenuScope>::Err(std::move(valid).TakeError());
    }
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

auto MenuItem(const Context& context, const MenuItemDesc& desc)
    -> Result<MenuItemResult> {
    auto validLabel = ValidateMenuLabel(desc.label, "DGUI menu item");
    if (validLabel.IsErr()) {
        return Result<MenuItemResult>::Err(std::move(validLabel).TakeError());
    }
    auto valid = ValidateContext(context, true);
    if (valid.IsErr()) {
        return Result<MenuItemResult>::Err(std::move(valid).TakeError());
    }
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

auto TextInput(const Context& context, const TextInputDesc& desc)
    -> Result<TextInputResult> {
    // Known ImGui host lock: selection, clipboard, IME, and cursor state stay native; see dgui.md.
    auto validDesc = ValidateTextInputDesc(desc);
    if (validDesc.IsErr()) {
        return Result<TextInputResult>::Err(std::move(validDesc).TakeError());
    }
    auto valid = ValidateContext(context, true);
    if (valid.IsErr()) {
        return Result<TextInputResult>::Err(std::move(valid).TakeError());
    }
    auto idScope = IdScope::Begin(context, desc.id);
    if (idScope.IsErr()) {
        return Result<TextInputResult>::Err(std::move(idScope).TakeError());
    }
    auto activeIdScope = std::move(idScope).Unwrap();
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
    auto closed = activeIdScope.End();
    if (closed.IsErr()) {
        return Result<TextInputResult>::Err(std::move(closed).TakeError());
    }
    return Result<TextInputResult>::Ok(interaction);
}

auto TextInput(const Context& context, const DynamicTextInputDesc& desc)
    -> Result<TextInputResult> {
    auto validDesc = ValidateTextInputDesc(desc);
    if (validDesc.IsErr()) {
        return Result<TextInputResult>::Err(std::move(validDesc).TakeError());
    }
    auto valid = ValidateContext(context, true);
    if (valid.IsErr()) {
        return Result<TextInputResult>::Err(std::move(valid).TakeError());
    }
    auto idScope = IdScope::Begin(context, desc.id);
    if (idScope.IsErr()) {
        return Result<TextInputResult>::Err(std::move(idScope).TakeError());
    }
    auto activeIdScope = std::move(idScope).Unwrap();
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
    auto closed = activeIdScope.End();
    if (closed.IsErr()) {
        return Result<TextInputResult>::Err(std::move(closed).TakeError());
    }
    return Result<TextInputResult>::Ok(interaction);
}

auto SelectOption(const Context& context, const SelectOptionDesc& desc)
    -> Result<SelectOptionResult> {
    auto validId = ValidateDguiId(desc.id, "DGUI select option");
    if (validId.IsErr()) {
        return Result<SelectOptionResult>::Err(std::move(validId).TakeError());
    }
    if (desc.label.empty()) {
        return Result<SelectOptionResult>::Err(ErrorCode::InvalidData,
                                                   "DGUI select option requires a display label",
                                                   duct::ErrorSubsystem::Editor);
    }
    if (static_cast<std::size_t>(desc.fontRole) >= ui_theme::kUiFontRoleCount) {
        return Result<SelectOptionResult>::Err(ErrorCode::InvalidData,
                                                   "DGUI select option font role is out of range",
                                                   duct::ErrorSubsystem::Editor);
    }
    auto valid = ValidateContext(context, true);
    if (valid.IsErr()) {
        return Result<SelectOptionResult>::Err(std::move(valid).TakeError());
    }
    auto idScope = IdScope::Begin(context, desc.id);
    if (idScope.IsErr()) {
        return Result<SelectOptionResult>::Err(std::move(idScope).TakeError());
    }
    auto activeIdScope = std::move(idScope).Unwrap();
    auto font = ResolveControlFont(context, desc.fontRole, "DGUI select option");
    if (font.IsErr()) {
        return Result<SelectOptionResult>::Err(std::move(font).TakeError());
    }
    const auto resolvedFont = font.Unwrap();
    ScopedControlFont scopedFont(resolvedFont.nativeFont, resolvedFont.binding.sizePx);
    const std::string nativeLabel = NativeLabel(desc.label, "dgui.select_option");
    const bool pressed = ImGui::Selectable(nativeLabel.c_str(), desc.selected);
    const InteractionResult interaction = detail::CaptureNativeInteraction(pressed);
    auto closed = activeIdScope.End();
    if (closed.IsErr()) {
        return Result<SelectOptionResult>::Err(std::move(closed).TakeError());
    }
    return Result<SelectOptionResult>::Ok(SelectOptionResult{
        .interaction = interaction,
        .selected = desc.selected,
    });
}

auto KeyPressed(const Context& context, Key key, bool repeat)
    -> Result<KeyPressResult> {
    auto valid = ValidateContext(context, true);
    if (valid.IsErr()) {
        return Result<KeyPressResult>::Err(std::move(valid).TakeError());
    }
    ImGuiKey nativeKey = ImGuiKey_None;
    switch (key) {
    case Key::Escape:
        nativeKey = ImGuiKey_Escape;
        break;
    case Key::A:
        nativeKey = ImGuiKey_A;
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
    case Key::F2:
        nativeKey = ImGuiKey_F2;
        break;
    case Key::UpArrow:
        nativeKey = ImGuiKey_UpArrow;
        break;
    case Key::DownArrow:
        nativeKey = ImGuiKey_DownArrow;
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
    auto valid = ValidateContext(context, true);
    if (valid.IsErr()) {
        return Result<InputState>::Err(std::move(valid).TakeError());
    }
    const ImGuiIO& io = ImGui::GetIO();
    return Result<InputState>::Ok(InputState{
        .textInputActive = io.WantTextInput,
        .shiftDown = io.KeyShift,
        .ctrlDown = io.KeyCtrl,
        .primaryPointerDown = ImGui::IsMouseDown(ImGuiMouseButton_Left),
        .primaryPointerPressed = ImGui::IsMouseClicked(ImGuiMouseButton_Left),
        .primaryPointerReleased = ImGui::IsMouseReleased(ImGuiMouseButton_Left),
        .pointerPosition = {.x = io.MousePos.x, .y = io.MousePos.y},
        .pointerDelta = {.x = io.MouseDelta.x, .y = io.MouseDelta.y},
        .scrollDelta = {.x = io.MouseWheelH, .y = io.MouseWheel},
        .pointerViewport = PlatformViewportId{io.MouseHoveredViewport},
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

auto BoolEdit(const Context& context, const BoolEditDesc& desc)
    -> Result<DguiEditResult<bool>> {
    auto identity = ValidateEditIdentity(desc.id, desc.label, "DGUI bool edit");
    if (identity.IsErr()) {
        return Result<DguiEditResult<bool>>::Err(std::move(identity).TakeError());
    }
    auto valid = ValidateContext(context, true);
    if (valid.IsErr()) {
        return Result<DguiEditResult<bool>>::Err(std::move(valid).TakeError());
    }
    auto idScope = IdScope::Begin(context, desc.id);
    if (idScope.IsErr()) {
        return Result<DguiEditResult<bool>>::Err(std::move(idScope).TakeError());
    }
    auto activeIdScope = std::move(idScope).Unwrap();
    bool value = desc.value;
    const bool changed = ImGui::Checkbox(NativeLabel(desc.label, "dgui.bool_edit").c_str(), &value);
    const InteractionResult interaction = detail::CaptureActivatedNativeInteraction(changed);
    auto closed = activeIdScope.End();
    if (closed.IsErr()) {
        return Result<DguiEditResult<bool>>::Err(std::move(closed).TakeError());
    }
    return Result<DguiEditResult<bool>>::Ok(DguiEditResult<bool>{
        .interaction = interaction,
        .value = value,
    });
}

auto Int32Edit(const Context& context, const Int32EditDesc& desc)
    -> Result<DguiEditResult<std::int32_t>> {
    auto identity = ValidateEditIdentity(desc.id, desc.label, "DGUI int32 edit");
    if (identity.IsErr()) {
        return Result<DguiEditResult<std::int32_t>>::Err(std::move(identity).TakeError());
    }
    auto valid = ValidateContext(context, true);
    if (valid.IsErr()) {
        return Result<DguiEditResult<std::int32_t>>::Err(std::move(valid).TakeError());
    }
    auto idScope = IdScope::Begin(context, desc.id);
    if (idScope.IsErr()) {
        return Result<DguiEditResult<std::int32_t>>::Err(std::move(idScope).TakeError());
    }
    auto activeIdScope = std::move(idScope).Unwrap();
    int value = desc.value;
    const bool changed =
        ImGui::InputInt(NativeLabel(desc.label, "dgui.int32_edit").c_str(), &value);
    const InteractionResult interaction = detail::CaptureActivatedNativeInteraction(changed);
    auto closed = activeIdScope.End();
    if (closed.IsErr()) {
        return Result<DguiEditResult<std::int32_t>>::Err(std::move(closed).TakeError());
    }
    return Result<DguiEditResult<std::int32_t>>::Ok(DguiEditResult<std::int32_t>{
        .interaction = interaction,
        .value = static_cast<std::int32_t>(value),
    });
}

auto FloatEdit(const Context& context, const FloatEditDesc& desc)
    -> Result<DguiEditResult<float>> {
    auto identity = ValidateEditIdentity(desc.id, desc.label, "DGUI float edit");
    if (identity.IsErr()) {
        return Result<DguiEditResult<float>>::Err(std::move(identity).TakeError());
    }
    auto valid = ValidateContext(context, true);
    if (valid.IsErr()) {
        return Result<DguiEditResult<float>>::Err(std::move(valid).TakeError());
    }
    auto idScope = IdScope::Begin(context, desc.id);
    if (idScope.IsErr()) {
        return Result<DguiEditResult<float>>::Err(std::move(idScope).TakeError());
    }
    auto activeIdScope = std::move(idScope).Unwrap();
    float value = desc.value;
    const bool changed =
        ImGui::InputFloat(NativeLabel(desc.label, "dgui.float_edit").c_str(), &value);
    const InteractionResult interaction = detail::CaptureActivatedNativeInteraction(changed);
    auto closed = activeIdScope.End();
    if (closed.IsErr()) {
        return Result<DguiEditResult<float>>::Err(std::move(closed).TakeError());
    }
    return Result<DguiEditResult<float>>::Ok(DguiEditResult<float>{
        .interaction = interaction,
        .value = value,
    });
}

auto Float3Edit(const Context& context, const Float3EditDesc& desc)
    -> Result<DguiEditResult<math::float3>> {
    auto identity = ValidateEditIdentity(desc.id, desc.label, "DGUI float3 edit");
    if (identity.IsErr()) {
        return Result<DguiEditResult<math::float3>>::Err(std::move(identity).TakeError());
    }
    auto valid = ValidateContext(context, true);
    if (valid.IsErr()) {
        return Result<DguiEditResult<math::float3>>::Err(std::move(valid).TakeError());
    }
    auto idScope = IdScope::Begin(context, desc.id);
    if (idScope.IsErr()) {
        return Result<DguiEditResult<math::float3>>::Err(std::move(idScope).TakeError());
    }
    auto activeIdScope = std::move(idScope).Unwrap();
    float value[3] = {desc.value.x, desc.value.y, desc.value.z};
    const bool changed =
        ImGui::InputFloat3(NativeLabel(desc.label, "dgui.float3_edit").c_str(), value);
    const InteractionResult interaction = detail::CaptureActivatedNativeInteraction(changed);
    auto closed = activeIdScope.End();
    if (closed.IsErr()) {
        return Result<DguiEditResult<math::float3>>::Err(std::move(closed).TakeError());
    }
    return Result<DguiEditResult<math::float3>>::Ok(DguiEditResult<math::float3>{
        .interaction = interaction,
        .value = math::float3{value[0], value[1], value[2]},
    });
}

TreeNodeScope::~TreeNodeScope() {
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

auto TreeNodeScope::Begin(const Context& context, const TreeNodeDesc& desc)
    -> Result<TreeNodeScope> {
    auto validDesc = ValidateTreeNodeDesc(desc);
    if (validDesc.IsErr()) {
        return Result<TreeNodeScope>::Err(std::move(validDesc).TakeError());
    }
    auto valid = ValidateContext(context, true);
    if (valid.IsErr()) {
        return Result<TreeNodeScope>::Err(std::move(valid).TakeError());
    }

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
    auto scopeId =
        context.RegisterSemanticScope(SemanticScopeKind::TreeNode, scope.popRequired_);
    if (scopeId.IsErr()) {
        if (scope.popRequired_) {
            ImGui::TreePop();
        }
        auto closedId = scope.idScope_.End();
        if (closedId.IsErr()) {
            return Result<TreeNodeScope>::Err(std::move(closedId).TakeError());
        }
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
    auto closed =
        context_->CloseSemanticScope(scopeId_, SemanticScopeKind::TreeNode, popRequired_);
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
