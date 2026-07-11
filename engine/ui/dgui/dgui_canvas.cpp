#include "engine/ui/dgui/dgui_canvas.h"

#include "engine/core/error/error_code.h"
#include "engine/ui/dgui/dgui_controls.h"
#include "engine/ui/dgui/dgui_frame.h"
#include "engine/ui/dgui/internal/dgui_native_window.h"

#include <imgui.h>

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <exception>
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

[[nodiscard]] auto ValidateClipScopeDesc(const DguiCanvasClipScopeDesc& desc) -> Result<void> {
    if (!std::isfinite(desc.min.x) || !std::isfinite(desc.min.y) || !std::isfinite(desc.max.x) ||
        !std::isfinite(desc.max.y) || desc.max.x <= desc.min.x || desc.max.y <= desc.min.y) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DGUI canvas clip scope requires a finite non-empty rectangle");
    }
    return Result<void>::Ok();
}

} // namespace

DguiCanvasClipScope::DguiCanvasClipScope(DguiCanvas& canvas, std::uint64_t scopeId) noexcept
    : canvas_(&canvas), scopeId_(scopeId) {}

DguiCanvasClipScope::~DguiCanvasClipScope() {
    Reset();
}

DguiCanvasClipScope::DguiCanvasClipScope(DguiCanvasClipScope&& other) noexcept
    : canvas_(std::exchange(other.canvas_, nullptr)), scopeId_(std::exchange(other.scopeId_, 0)) {}

auto DguiCanvasClipScope::operator=(DguiCanvasClipScope&& other) noexcept -> DguiCanvasClipScope& {
    if (this != &other) {
        Reset();
        canvas_ = std::exchange(other.canvas_, nullptr);
        scopeId_ = std::exchange(other.scopeId_, 0);
    }
    return *this;
}

auto DguiCanvasClipScope::End() -> Result<void> {
    if (canvas_ == nullptr || scopeId_ == 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DguiCanvasClipScope::End called without an active scope");
    }
    if (canvas_->frame_ == nullptr || !canvas_->frame_->IsActive()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DguiCanvasClipScope::End requires an active DGUI frame");
    }
    auto closed =
        canvas_->frame_->Context().CloseSemanticScope(scopeId_, DguiSemanticScopeKind::Clip, true);
    if (closed.IsErr()) {
        return closed;
    }
    canvas_ = nullptr;
    scopeId_ = 0;
    return Result<void>::Ok();
}

void DguiCanvasClipScope::Reset() noexcept {
    if (canvas_ != nullptr) {
        if (canvas_->frame_ != nullptr && canvas_->frame_->IsActive()) {
            auto ended = End();
            if (ended.IsErr()) {
                std::terminate();
            }
            return;
        }
        canvas_ = nullptr;
        scopeId_ = 0;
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
    DguiDisabledScope disabledScope;
    if (desc.disabled) {
        auto disabled = DguiDisabledScope::Begin(frame_->Context());
        if (disabled.IsErr()) {
            return Result<DguiHitTargetResult>::Err(disabled.GetError(),
                                                    std::string(disabled.GetMessage()));
        }
        disabledScope = std::move(disabled).Unwrap();
    }
    const bool pressed =
        ImGui::InvisibleButton(std::string(desc.stableId).c_str(),
                               ToImVec2(DguiVec2{.x = desc.rect.Width(), .y = desc.rect.Height()}));
    const bool hovered = ImGui::IsItemHovered();
    const bool active = ImGui::IsItemActive();
    if (disabledScope.IsActive()) {
        auto enabled = disabledScope.End();
        if (enabled.IsErr()) {
            return Result<DguiHitTargetResult>::Err(enabled.GetError(),
                                                    std::string(enabled.GetMessage()));
        }
    }
    return Result<DguiHitTargetResult>::Ok(DguiHitTargetResult{
        .pressed = !desc.disabled && pressed,
        .hovered = hovered,
        .active = active,
    });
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
    auto scopeId = frame_->Context().RegisterSemanticScope(DguiSemanticScopeKind::Clip, true);
    if (scopeId.IsErr()) {
        return Result<DguiCanvasClipScope>::Err(scopeId.GetError(),
                                                std::string(scopeId.GetMessage()));
    }
    PushClipRectNative(desc.min, desc.max, desc.intersect);
    return Result<DguiCanvasClipScope>::Ok(DguiCanvasClipScope(*this, scopeId.Unwrap()));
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
