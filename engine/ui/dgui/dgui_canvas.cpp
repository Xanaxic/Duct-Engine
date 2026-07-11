#include "engine/ui/dgui/dgui_canvas.h"

#include "engine/core/error/error_code.h"
#include "engine/ui/dgui/dgui_frame.h"
#include "engine/ui/dgui/internal/dgui_native_window.h"

#include <imgui.h>

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <string>
#include <utility>

namespace duct::dgui {

namespace {

[[nodiscard]] auto ToImVec2(DguiVec2 value) noexcept -> ImVec2 {
    return ImVec2{value.x, value.y};
}

[[nodiscard]] auto ToDguiVec2(ImVec2 value) noexcept -> DguiVec2 {
    return DguiVec2{.x = value.x, .y = value.y};
}

[[nodiscard]] auto ToImVec4(DguiColor color) noexcept -> ImVec4 {
    return ImGui::ColorConvertU32ToFloat4(color);
}

[[nodiscard]] auto ResolveFont(const ui_theme::UiFontBinding& binding) -> ImFont* {
    if (!binding.handle.IsValid() || ImGui::GetIO().Fonts == nullptr || binding.handle.value == 0 ||
        binding.handle.value > static_cast<std::uint64_t>(ImGui::GetIO().Fonts->Fonts.Size)) {
        return nullptr;
    }
    return ImGui::GetIO().Fonts->Fonts[static_cast<int>(binding.handle.value - 1)];
}

[[nodiscard]] auto NativeTexture(ui_runtime::UiTextureHandle texture) noexcept -> ImTextureID {
    return static_cast<ImTextureID>(texture.Pack());
}

[[nodiscard]] auto ValidateHitTarget(const DguiHitTargetDesc& desc) -> Result<void> {
    if (desc.stableId.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData, "DGUI hit target requires a stable ID");
    }
    if (!std::isfinite(desc.rect.min.x) || !std::isfinite(desc.rect.min.y) ||
        !std::isfinite(desc.rect.max.x) || !std::isfinite(desc.rect.max.y) ||
        desc.rect.Width() <= 0.0F || desc.rect.Height() <= 0.0F) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DGUI hit target requires a finite non-empty rectangle");
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto ValidateStableScopeId(std::string_view stableId, std::string_view operation)
    -> Result<void> {
    if (stableId.empty()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 std::string(operation) + " requires a stable ID");
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto ValidateTextInputDesc(const DguiCanvasTextInputDesc& desc) -> Result<void> {
    auto id = ValidateStableScopeId(desc.stableId, "DGUI text input");
    if (id.IsErr()) {
        return id;
    }
    if (desc.buffer == nullptr || desc.bufferSize == 0U) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DGUI text input requires a writable buffer");
    }
    if (!std::isfinite(desc.width) || desc.width < 0.0F) {
        return Result<void>::Err(ErrorCode::InvalidData, "DGUI text input requires a finite width");
    }
    if (desc.multiline &&
        (!std::isfinite(desc.multilineSize.x) || !std::isfinite(desc.multilineSize.y) ||
         desc.multilineSize.x <= 0.0F || desc.multilineSize.y <= 0.0F)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DGUI multiline text input requires a finite non-empty size");
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto ValidateClipScopeDesc(const DguiCanvasClipScopeDesc& desc) -> Result<void> {
    if (!std::isfinite(desc.min.x) || !std::isfinite(desc.min.y) || !std::isfinite(desc.max.x) ||
        !std::isfinite(desc.max.y) || desc.max.x <= desc.min.x || desc.max.y <= desc.min.y) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DGUI canvas clip scope requires a finite non-empty rectangle");
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto ValidateFiniteVec2(DguiVec2 value, std::string_view operation) -> Result<void> {
    if (!std::isfinite(value.x) || !std::isfinite(value.y)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 std::string(operation) + " requires finite coordinates");
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto ValidateFiniteNonNegativeVec2(DguiVec2 value, std::string_view operation)
    -> Result<void> {
    if (!std::isfinite(value.x) || !std::isfinite(value.y) || value.x < 0.0F || value.y < 0.0F) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 std::string(operation) + " requires a finite non-negative size");
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto ValidateFiniteNonNegativeFloat(float value, std::string_view operation)
    -> Result<void> {
    if (!std::isfinite(value) || value < 0.0F) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 std::string(operation) + " requires a finite non-negative value");
    }
    return Result<void>::Ok();
}

} // namespace

DguiCanvasStyleScope::DguiCanvasStyleScope(DguiCanvas& canvas,
                                           DguiCanvasStylePreset preset) noexcept
    : canvas_(&canvas), preset_(preset) {}

DguiCanvasStyleScope::~DguiCanvasStyleScope() {
    Reset();
}

DguiCanvasStyleScope::DguiCanvasStyleScope(DguiCanvasStyleScope&& other) noexcept
    : canvas_(std::exchange(other.canvas_, nullptr)), preset_(other.preset_) {}

auto DguiCanvasStyleScope::operator=(DguiCanvasStyleScope&& other) noexcept
    -> DguiCanvasStyleScope& {
    if (this != &other) {
        Reset();
        canvas_ = std::exchange(other.canvas_, nullptr);
        preset_ = other.preset_;
    }
    return *this;
}

void DguiCanvasStyleScope::Reset() noexcept {
    if (canvas_ != nullptr) {
        canvas_->PopStylePresetNative(preset_);
        canvas_ = nullptr;
    }
}

DguiCanvasPopupScope::DguiCanvasPopupScope(DguiCanvas& canvas, bool visible) noexcept
    : canvas_(visible ? &canvas : nullptr), visible_(visible) {}

DguiCanvasPopupScope::~DguiCanvasPopupScope() {
    Reset();
}

DguiCanvasPopupScope::DguiCanvasPopupScope(DguiCanvasPopupScope&& other) noexcept
    : canvas_(std::exchange(other.canvas_, nullptr)),
      visible_(std::exchange(other.visible_, false)) {}

auto DguiCanvasPopupScope::operator=(DguiCanvasPopupScope&& other) noexcept
    -> DguiCanvasPopupScope& {
    if (this != &other) {
        Reset();
        canvas_ = std::exchange(other.canvas_, nullptr);
        visible_ = std::exchange(other.visible_, false);
    }
    return *this;
}

void DguiCanvasPopupScope::Reset() noexcept {
    if (canvas_ != nullptr && visible_) {
        canvas_->EndPopupNative();
    }
    canvas_ = nullptr;
    visible_ = false;
}

DguiCanvasChildScope::DguiCanvasChildScope(DguiCanvas& canvas, bool visible) noexcept
    : canvas_(&canvas), visible_(visible) {}

DguiCanvasChildScope::~DguiCanvasChildScope() {
    Reset();
}

DguiCanvasChildScope::DguiCanvasChildScope(DguiCanvasChildScope&& other) noexcept
    : canvas_(std::exchange(other.canvas_, nullptr)),
      visible_(std::exchange(other.visible_, false)) {}

auto DguiCanvasChildScope::operator=(DguiCanvasChildScope&& other) noexcept
    -> DguiCanvasChildScope& {
    if (this != &other) {
        Reset();
        canvas_ = std::exchange(other.canvas_, nullptr);
        visible_ = std::exchange(other.visible_, false);
    }
    return *this;
}

void DguiCanvasChildScope::Reset() noexcept {
    if (canvas_ != nullptr) {
        canvas_->EndChildNative();
    }
    canvas_ = nullptr;
    visible_ = false;
}

DguiCanvasClipScope::DguiCanvasClipScope(DguiCanvas& canvas) noexcept : canvas_(&canvas) {}

DguiCanvasClipScope::~DguiCanvasClipScope() {
    Reset();
}

DguiCanvasClipScope::DguiCanvasClipScope(DguiCanvasClipScope&& other) noexcept
    : canvas_(std::exchange(other.canvas_, nullptr)) {}

auto DguiCanvasClipScope::operator=(DguiCanvasClipScope&& other) noexcept -> DguiCanvasClipScope& {
    if (this != &other) {
        Reset();
        canvas_ = std::exchange(other.canvas_, nullptr);
    }
    return *this;
}

void DguiCanvasClipScope::Reset() noexcept {
    if (canvas_ != nullptr) {
        canvas_->PopClipRectNative();
        canvas_ = nullptr;
    }
}

auto DguiCanvas::Create(DguiFrame& frame) -> Result<DguiCanvas> {
    const DguiContext& context = frame.Context();
    if (!frame.IsActive() || !context.IsActive() || context.Ui() == nullptr) {
        return Result<DguiCanvas>::Err(ErrorCode::InvalidData,
                                       "DguiCanvas requires an active DguiFrame");
    }
    if (ImGui::GetCurrentContext() == nullptr || !detail::HasActiveNativeWindow()) {
        return Result<DguiCanvas>::Err(ErrorCode::InvalidData,
                                       "DguiCanvas requires an active DGUI window");
    }
    DguiCanvas canvas;
    canvas.frame_ = &frame;
    canvas.hostFrameSerial_ = context.HostFrameSerial();
    return Result<DguiCanvas>::Ok(std::move(canvas));
}

auto DguiCanvas::ValidateActiveCanvas(std::string_view operation) const -> Result<void> {
    if (frame_ == nullptr || !frame_->IsActive() || ImGui::GetCurrentContext() == nullptr ||
        !detail::HasActiveNativeWindow()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 std::string(operation) +
                                     " requires an active DGUI frame and window");
    }
    return Result<void>::Ok();
}

auto DguiCanvas::MeasureText(const ui_theme::UiFontBinding& font, std::string_view text) const
    -> DguiVec2 {
    ImFont* nativeFont = ResolveFont(font);
    if (nativeFont == nullptr) {
        return {};
    }
    return ToDguiVec2(nativeFont->CalcTextSizeA(font.sizePx, FLT_MAX, 0.0F, text.data(),
                                                text.data() + text.size()));
}

auto DguiCanvas::FramebufferScale() const noexcept -> float {
    const float scale = ImGui::GetIO().DisplayFramebufferScale.x;
    return std::isfinite(scale) && scale > 0.0F ? scale : 1.0F;
}

auto DguiCanvas::CursorScreenPosition() const noexcept -> DguiVec2 {
    return ToDguiVec2(ImGui::GetCursorScreenPos());
}

auto DguiCanvas::ContentRegionAvailable() const noexcept -> DguiVec2 {
    return ToDguiVec2(ImGui::GetContentRegionAvail());
}

auto DguiCanvas::WindowPosition() const noexcept -> DguiVec2 {
    return ToDguiVec2(ImGui::GetWindowPos());
}

auto DguiCanvas::WindowSize() const noexcept -> DguiVec2 {
    return ToDguiVec2(ImGui::GetWindowSize());
}

auto DguiCanvas::ItemSpacingX() const noexcept -> float {
    return ImGui::GetStyle().ItemSpacing.x;
}

auto DguiCanvas::HitTarget(const DguiHitTargetDesc& desc) -> Result<DguiHitTargetResult> {
    auto valid = ValidateHitTarget(desc);
    if (valid.IsErr()) {
        return Result<DguiHitTargetResult>::Err(valid.GetError(), std::string(valid.GetMessage()));
    }
    if (frame_ == nullptr || !frame_->IsActive() || ImGui::GetCurrentContext() == nullptr ||
        !detail::HasActiveNativeWindow()) {
        return Result<DguiHitTargetResult>::Err(
            ErrorCode::InvalidData, "DGUI hit target requires an active frame and window");
    }

    ImGui::SetCursorScreenPos(ToImVec2(desc.rect.min));
    if (desc.disabled) {
        ImGui::BeginDisabled();
    }
    const bool pressed =
        ImGui::InvisibleButton(std::string(desc.stableId).c_str(),
                               ToImVec2(DguiVec2{.x = desc.rect.Width(), .y = desc.rect.Height()}));
    const bool hovered = ImGui::IsItemHovered();
    const bool active = ImGui::IsItemActive();
    if (desc.disabled) {
        ImGui::EndDisabled();
    }
    return Result<DguiHitTargetResult>::Ok(DguiHitTargetResult{
        .pressed = !desc.disabled && pressed,
        .hovered = hovered,
        .active = active,
    });
}

auto DguiCanvas::TextInput(const DguiCanvasTextInputDesc& desc)
    -> Result<DguiCanvasTextInputResult> {
    auto valid = ValidateTextInputDesc(desc);
    if (valid.IsErr()) {
        return Result<DguiCanvasTextInputResult>::Err(valid.GetError(),
                                                      std::string(valid.GetMessage()));
    }
    auto active = ValidateActiveCanvas("DGUI text input");
    if (active.IsErr()) {
        return Result<DguiCanvasTextInputResult>::Err(active.GetError(),
                                                      std::string(active.GetMessage()));
    }
    if (desc.width > 0.0F) {
        ImGui::SetNextItemWidth(desc.width);
    }

    const std::string nativeId = std::string("##") + std::string(desc.stableId);
    bool changed = false;
    if (desc.multiline) {
        changed = ImGui::InputTextMultiline(nativeId.c_str(), desc.buffer, desc.bufferSize,
                                            ToImVec2(desc.multilineSize));
    } else if (!desc.placeholder.empty()) {
        changed = ImGui::InputTextWithHint(nativeId.c_str(), std::string(desc.placeholder).c_str(),
                                           desc.buffer, desc.bufferSize);
    } else {
        changed = ImGui::InputText(nativeId.c_str(), desc.buffer, desc.bufferSize);
    }

    return Result<DguiCanvasTextInputResult>::Ok(DguiCanvasTextInputResult{
        .changed = changed,
        .hovered = ImGui::IsItemHovered(),
        .active = ImGui::IsItemActive(),
        .edited = ImGui::IsItemEdited(),
    });
}

auto DguiCanvas::SelectOption(const DguiCanvasSelectOptionDesc& desc)
    -> Result<DguiCanvasSelectOptionResult> {
    auto valid = ValidateStableScopeId(desc.stableId, "DGUI select option");
    if (valid.IsErr()) {
        return Result<DguiCanvasSelectOptionResult>::Err(valid.GetError(),
                                                         std::string(valid.GetMessage()));
    }
    if (desc.label.empty()) {
        return Result<DguiCanvasSelectOptionResult>::Err(
            ErrorCode::InvalidData, "DGUI select option requires a display label");
    }
    auto active = ValidateActiveCanvas("DGUI select option");
    if (active.IsErr()) {
        return Result<DguiCanvasSelectOptionResult>::Err(active.GetError(),
                                                         std::string(active.GetMessage()));
    }
    const std::string nativeLabel = std::string(desc.label) + "##" + std::string(desc.stableId);
    const bool pressed = ImGui::Selectable(nativeLabel.c_str(), desc.selected);
    return Result<DguiCanvasSelectOptionResult>::Ok(DguiCanvasSelectOptionResult{
        .pressed = pressed,
        .hovered = ImGui::IsItemHovered(),
        .active = ImGui::IsItemActive(),
        .selected = desc.selected,
    });
}

auto DguiCanvas::BeginStyleScope(const DguiCanvasStyleScopeDesc& desc)
    -> Result<DguiCanvasStyleScope> {
    auto active = ValidateActiveCanvas("DGUI style scope");
    if (active.IsErr()) {
        return Result<DguiCanvasStyleScope>::Err(active.GetError(),
                                                 std::string(active.GetMessage()));
    }
    PushStylePresetNative(desc);
    return Result<DguiCanvasStyleScope>::Ok(DguiCanvasStyleScope(*this, desc.preset));
}

auto DguiCanvas::BeginPopupScope(const DguiCanvasPopupDesc& desc) -> Result<DguiCanvasPopupScope> {
    auto valid = ValidateStableScopeId(desc.stableId, "DGUI popup scope");
    if (valid.IsErr()) {
        return Result<DguiCanvasPopupScope>::Err(valid.GetError(), std::string(valid.GetMessage()));
    }
    auto active = ValidateActiveCanvas("DGUI popup scope");
    if (active.IsErr()) {
        return Result<DguiCanvasPopupScope>::Err(active.GetError(),
                                                 std::string(active.GetMessage()));
    }
    return Result<DguiCanvasPopupScope>::Ok(
        DguiCanvasPopupScope(*this, BeginPopupNative(desc.stableId)));
}

auto DguiCanvas::BeginModalPopupScope(const DguiCanvasPopupDesc& desc)
    -> Result<DguiCanvasPopupScope> {
    auto valid = ValidateStableScopeId(desc.stableId, "DGUI modal popup scope");
    if (valid.IsErr()) {
        return Result<DguiCanvasPopupScope>::Err(valid.GetError(), std::string(valid.GetMessage()));
    }
    auto active = ValidateActiveCanvas("DGUI modal popup scope");
    if (active.IsErr()) {
        return Result<DguiCanvasPopupScope>::Err(active.GetError(),
                                                 std::string(active.GetMessage()));
    }
    return Result<DguiCanvasPopupScope>::Ok(DguiCanvasPopupScope(
        *this, BeginPopupModalNative(desc.stableId, desc.noCollapse, desc.autoResize)));
}

auto DguiCanvas::BeginChildScope(const DguiCanvasChildDesc& desc) -> Result<DguiCanvasChildScope> {
    auto valid = ValidateStableScopeId(desc.stableId, "DGUI child scope");
    if (valid.IsErr()) {
        return Result<DguiCanvasChildScope>::Err(valid.GetError(), std::string(valid.GetMessage()));
    }
    if (!std::isfinite(desc.size.x) || !std::isfinite(desc.size.y) || desc.size.x <= 0.0F ||
        desc.size.y <= 0.0F) {
        return Result<DguiCanvasChildScope>::Err(
            ErrorCode::InvalidData, "DGUI child scope requires a finite non-empty size");
    }
    auto active = ValidateActiveCanvas("DGUI child scope");
    if (active.IsErr()) {
        return Result<DguiCanvasChildScope>::Err(active.GetError(),
                                                 std::string(active.GetMessage()));
    }
    return Result<DguiCanvasChildScope>::Ok(DguiCanvasChildScope(
        *this, BeginChildNative(desc.stableId, desc.size, desc.border, desc.noScrollbar)));
}

auto DguiCanvas::BeginClipScope(const DguiCanvasClipScopeDesc& desc)
    -> Result<DguiCanvasClipScope> {
    auto valid = ValidateClipScopeDesc(desc);
    if (valid.IsErr()) {
        return Result<DguiCanvasClipScope>::Err(valid.GetError(), std::string(valid.GetMessage()));
    }
    auto active = ValidateActiveCanvas("DGUI canvas clip scope");
    if (active.IsErr()) {
        return Result<DguiCanvasClipScope>::Err(active.GetError(),
                                                std::string(active.GetMessage()));
    }
    PushClipRectNative(desc.min, desc.max, desc.intersect);
    return Result<DguiCanvasClipScope>::Ok(DguiCanvasClipScope(*this));
}

auto DguiCanvas::AddRectFilled(DguiVec2 min, DguiVec2 max, DguiColor color, float rounding)
    -> Result<void> {
    auto active = ValidateActiveCanvas("DGUI canvas filled rectangle");
    if (active.IsErr()) {
        return active;
    }
    ImGui::GetWindowDrawList()->AddRectFilled(ToImVec2(min), ToImVec2(max), color, rounding);
    return Result<void>::Ok();
}

auto DguiCanvas::AddRect(DguiVec2 min, DguiVec2 max, DguiColor color, float rounding,
                         float thickness) -> Result<void> {
    auto active = ValidateActiveCanvas("DGUI canvas rectangle");
    if (active.IsErr()) {
        return active;
    }
    ImGui::GetWindowDrawList()->AddRect(ToImVec2(min), ToImVec2(max), color, rounding, 0,
                                        thickness);
    return Result<void>::Ok();
}

auto DguiCanvas::AddLine(DguiVec2 start, DguiVec2 end, DguiColor color, float thickness)
    -> Result<void> {
    auto active = ValidateActiveCanvas("DGUI canvas line");
    if (active.IsErr()) {
        return active;
    }
    ImGui::GetWindowDrawList()->AddLine(ToImVec2(start), ToImVec2(end), color, thickness);
    return Result<void>::Ok();
}

auto DguiCanvas::AddCircleFilled(DguiVec2 center, float radius, DguiColor color) -> Result<void> {
    auto active = ValidateActiveCanvas("DGUI canvas filled circle");
    if (active.IsErr()) {
        return active;
    }
    ImGui::GetWindowDrawList()->AddCircleFilled(ToImVec2(center), radius, color);
    return Result<void>::Ok();
}

auto DguiCanvas::AddText(const ui_theme::UiFontBinding& font, DguiVec2 position, DguiColor color,
                         std::string_view text) -> Result<void> {
    auto active = ValidateActiveCanvas("DGUI canvas text");
    if (active.IsErr()) {
        return active;
    }
    ImFont* resolved = ResolveFont(font);
    if (resolved == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DGUI canvas text font binding is invalid");
    }
    ImGui::GetWindowDrawList()->AddText(resolved, font.sizePx, ToImVec2(position), color,
                                        text.data(), text.data() + text.size());
    return Result<void>::Ok();
}

auto DguiCanvas::AddTextClipped(const ui_theme::UiFontBinding& font, DguiVec2 position,
                                DguiColor color, std::string_view text, DguiVec2 clipMin,
                                DguiVec2 clipMax) -> Result<void> {
    auto active = ValidateActiveCanvas("DGUI canvas clipped text");
    if (active.IsErr()) {
        return active;
    }
    ImDrawList* drawList = ImGui::GetWindowDrawList();
    drawList->PushClipRect(ToImVec2(clipMin), ToImVec2(clipMax), true);
    auto result = AddText(font, position, color, text);
    drawList->PopClipRect();
    return result;
}

auto DguiCanvas::AddImage(ui_runtime::UiTextureHandle texture, DguiVec2 min, DguiVec2 max,
                          DguiUvRect uv, DguiColor tint) -> Result<void> {
    auto active = ValidateActiveCanvas("DGUI canvas image");
    if (active.IsErr()) {
        return active;
    }
    if (!texture.IsValid()) {
        return Result<void>::Err(ErrorCode::InvalidData, "DGUI canvas image texture is invalid");
    }
    ImGui::GetWindowDrawList()->AddImage(NativeTexture(texture), ToImVec2(min), ToImVec2(max),
                                         ImVec2{uv.u0, uv.v0}, ImVec2{uv.u1, uv.v1}, tint);
    return Result<void>::Ok();
}

auto DguiCanvas::AddImageQuad(ui_runtime::UiTextureHandle texture, DguiVec2 p0, DguiVec2 p1,
                              DguiVec2 p2, DguiVec2 p3, DguiUvRect uv, DguiColor tint)
    -> Result<void> {
    auto active = ValidateActiveCanvas("DGUI canvas image quad");
    if (active.IsErr()) {
        return active;
    }
    if (!texture.IsValid()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DGUI canvas image quad texture is invalid");
    }
    ImGui::GetWindowDrawList()->AddImageQuad(NativeTexture(texture), ToImVec2(p0), ToImVec2(p1),
                                             ToImVec2(p2), ToImVec2(p3), ImVec2{uv.u0, uv.v0},
                                             ImVec2{uv.u1, uv.v0}, ImVec2{uv.u1, uv.v1},
                                             ImVec2{uv.u0, uv.v1}, tint);
    return Result<void>::Ok();
}

void DguiCanvas::PushClipRectNative(DguiVec2 min, DguiVec2 max, bool intersect) {
    ImGui::GetWindowDrawList()->PushClipRect(ToImVec2(min), ToImVec2(max), intersect);
}

void DguiCanvas::PopClipRectNative() {
    ImGui::GetWindowDrawList()->PopClipRect();
}

auto DguiCanvas::SetCursorScreenPosition(DguiVec2 position) -> Result<void> {
    auto active = ValidateActiveCanvas("DGUI canvas cursor positioning");
    if (active.IsErr()) {
        return active;
    }
    auto valid = ValidateFiniteVec2(position, "DGUI canvas cursor positioning");
    if (valid.IsErr()) {
        return valid;
    }
    ImGui::SetCursorScreenPos(ToImVec2(position));
    return Result<void>::Ok();
}

auto DguiCanvas::SetNextItemWidth(float width) -> Result<void> {
    auto active = ValidateActiveCanvas("DGUI canvas item width");
    if (active.IsErr()) {
        return active;
    }
    auto valid = ValidateFiniteNonNegativeFloat(width, "DGUI canvas item width");
    if (valid.IsErr()) {
        return valid;
    }
    ImGui::SetNextItemWidth(width);
    return Result<void>::Ok();
}

auto DguiCanvas::SetNextWindowPosition(DguiVec2 position) -> Result<void> {
    auto active = ValidateActiveCanvas("DGUI canvas next window position");
    if (active.IsErr()) {
        return active;
    }
    auto valid = ValidateFiniteVec2(position, "DGUI canvas next window position");
    if (valid.IsErr()) {
        return valid;
    }
    ImGui::SetNextWindowPos(ToImVec2(position), ImGuiCond_Always);
    return Result<void>::Ok();
}

auto DguiCanvas::SetNextWindowSize(DguiVec2 size) -> Result<void> {
    auto active = ValidateActiveCanvas("DGUI canvas next window size");
    if (active.IsErr()) {
        return active;
    }
    auto valid = ValidateFiniteNonNegativeVec2(size, "DGUI canvas next window size");
    if (valid.IsErr()) {
        return valid;
    }
    ImGui::SetNextWindowSize(ToImVec2(size), ImGuiCond_Always);
    return Result<void>::Ok();
}

auto DguiCanvas::Spacing() -> Result<void> {
    auto active = ValidateActiveCanvas("DGUI canvas spacing");
    if (active.IsErr()) {
        return active;
    }
    ImGui::Spacing();
    return Result<void>::Ok();
}

auto DguiCanvas::KeyPressed(DguiCanvasKey key) const -> Result<DguiCanvasKeyPressResult> {
    auto active = ValidateActiveCanvas("DGUI canvas key query");
    if (active.IsErr()) {
        return Result<DguiCanvasKeyPressResult>::Err(active.GetError(),
                                                     std::string(active.GetMessage()));
    }

    ImGuiKey nativeKey = ImGuiKey_None;
    switch (key) {
    case DguiCanvasKey::Escape:
        nativeKey = ImGuiKey_Escape;
        break;
    }
    return Result<DguiCanvasKeyPressResult>::Ok(
        DguiCanvasKeyPressResult{.pressed = ImGui::IsKeyPressed(nativeKey)});
}

auto DguiCanvas::OpenPopup(std::string_view id) -> Result<void> {
    auto valid = ValidateStableScopeId(id, "DGUI popup");
    if (valid.IsErr()) {
        return valid;
    }
    auto active = ValidateActiveCanvas("DGUI open popup");
    if (active.IsErr()) {
        return active;
    }
    ImGui::OpenPopup(std::string(id).c_str());
    return Result<void>::Ok();
}

auto DguiCanvas::CloseCurrentPopup() -> Result<void> {
    auto active = ValidateActiveCanvas("DGUI close current popup");
    if (active.IsErr()) {
        return active;
    }
    ImGui::CloseCurrentPopup();
    return Result<void>::Ok();
}

auto DguiCanvas::IsPopupOpen(std::string_view id) const -> Result<bool> {
    auto valid = ValidateStableScopeId(id, "DGUI popup");
    if (valid.IsErr()) {
        return Result<bool>::Err(valid.GetError(), std::string(valid.GetMessage()));
    }
    auto active = ValidateActiveCanvas("DGUI popup query");
    if (active.IsErr()) {
        return Result<bool>::Err(active.GetError(), std::string(active.GetMessage()));
    }
    return Result<bool>::Ok(ImGui::IsPopupOpen(std::string(id).c_str()));
}

auto DguiCanvas::BeginPopupNative(std::string_view id) -> bool {
    return ImGui::BeginPopup(std::string(id).c_str());
}

auto DguiCanvas::BeginPopupModalNative(std::string_view id, bool noCollapse, bool autoResize)
    -> bool {
    ImGuiWindowFlags flags = ImGuiWindowFlags_None;
    if (noCollapse) {
        flags |= ImGuiWindowFlags_NoCollapse;
    }
    if (autoResize) {
        flags |= ImGuiWindowFlags_AlwaysAutoResize;
    }
    return ImGui::BeginPopupModal(std::string(id).c_str(), nullptr, flags);
}

void DguiCanvas::EndPopupNative() {
    ImGui::EndPopup();
}

auto DguiCanvas::BeginChildNative(std::string_view id, DguiVec2 size, bool border, bool noScrollbar)
    -> bool {
    ImGuiWindowFlags flags = noScrollbar ? ImGuiWindowFlags_NoScrollbar : ImGuiWindowFlags_None;
    return ImGui::BeginChild(std::string(id).c_str(), ToImVec2(size), border, flags);
}

void DguiCanvas::EndChildNative() {
    ImGui::EndChild();
}

auto DguiCanvas::Dummy(DguiVec2 size) -> Result<void> {
    auto active = ValidateActiveCanvas("DGUI canvas dummy item");
    if (active.IsErr()) {
        return active;
    }
    auto valid = ValidateFiniteNonNegativeVec2(size, "DGUI canvas dummy item");
    if (valid.IsErr()) {
        return valid;
    }
    ImGui::Dummy(ToImVec2(size));
    return Result<void>::Ok();
}

void DguiCanvas::PushStylePresetNative(const DguiCanvasStyleScopeDesc& desc) {
    switch (desc.preset) {
    case DguiCanvasStylePreset::TransparentInput:
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ToImVec2(desc.padding));
        ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0.0F);
        ImGui::PushStyleColor(ImGuiCol_FrameBg, ToImVec4(desc.firstColor));
        ImGui::PushStyleColor(ImGuiCol_FrameBgHovered, ToImVec4(desc.firstColor));
        ImGui::PushStyleColor(ImGuiCol_FrameBgActive, ToImVec4(desc.firstColor));
        break;
    case DguiCanvasStylePreset::Popup:
    case DguiCanvasStylePreset::ModalPopup:
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ToImVec2(desc.padding));
        ImGui::PushStyleVar(ImGuiStyleVar_PopupRounding, 4.0F);
        ImGui::PushStyleColor(ImGuiCol_PopupBg, ToImVec4(desc.firstColor));
        ImGui::PushStyleColor(ImGuiCol_Border, ToImVec4(desc.secondColor));
        if (desc.preset == DguiCanvasStylePreset::ModalPopup) {
            ImGui::PushStyleColor(ImGuiCol_ModalWindowDimBg, ToImVec4(desc.thirdColor));
        }
        break;
    case DguiCanvasStylePreset::ChildList:
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ToImVec2(desc.padding));
        ImGui::PushStyleVar(ImGuiStyleVar_ScrollbarSize, 10.0F);
        ImGui::PushStyleVar(ImGuiStyleVar_ScrollbarRounding, 6.0F);
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing,
                            ImVec2{ImGui::GetStyle().ItemSpacing.x, 0.0F});
        ImGui::PushStyleColor(ImGuiCol_ChildBg, ToImVec4(desc.firstColor));
        ImGui::PushStyleColor(ImGuiCol_ScrollbarBg, ToImVec4(desc.secondColor));
        ImGui::PushStyleColor(ImGuiCol_ScrollbarGrab, ToImVec4(desc.thirdColor));
        ImGui::PushStyleColor(ImGuiCol_ScrollbarGrabHovered, ToImVec4(desc.fourthColor));
        break;
    }
}

void DguiCanvas::PopStylePresetNative(DguiCanvasStylePreset preset) {
    switch (preset) {
    case DguiCanvasStylePreset::TransparentInput:
        ImGui::PopStyleColor(3);
        ImGui::PopStyleVar(2);
        break;
    case DguiCanvasStylePreset::Popup:
        ImGui::PopStyleColor(2);
        ImGui::PopStyleVar(2);
        break;
    case DguiCanvasStylePreset::ModalPopup:
        ImGui::PopStyleColor(3);
        ImGui::PopStyleVar(2);
        break;
    case DguiCanvasStylePreset::ChildList:
        ImGui::PopStyleColor(4);
        ImGui::PopStyleVar(4);
        break;
    }
}

auto MeasureText(const ui_theme::UiFontBinding& font, std::string_view text) -> Result<DguiVec2> {
    if (ImGui::GetCurrentContext() == nullptr || !detail::HasActiveNativeWindow()) {
        return Result<DguiVec2>::Err(ErrorCode::InvalidData,
                                     "DGUI text measurement requires an active window");
    }
    ImFont* resolved = ResolveFont(font);
    if (resolved == nullptr) {
        return Result<DguiVec2>::Err(ErrorCode::InvalidData,
                                     "DGUI text measurement font binding is invalid");
    }
    return Result<DguiVec2>::Ok(ToDguiVec2(resolved->CalcTextSizeA(
        font.sizePx, FLT_MAX, 0.0F, text.data(), text.data() + text.size())));
}

} // namespace duct::dgui
