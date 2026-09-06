#include "engine/ui/dgui/dgui_canvas.h"

#include "engine/core/error/error_code.h"
#include "engine/core/error/result_macros.h"
#include "engine/ui/dgui/dgui_controls.h"
#include "engine/ui/dgui/dgui_frame.h"
#include "engine/ui/dgui/dgui_layout.h"
#include "engine/ui/dgui/internal/dgui_canvas_native.h"
#include "engine/ui/dgui/internal/dgui_context_internal.h"
#include "engine/ui/dgui/internal/dgui_native_font.h"
#include "engine/ui/dgui/internal/dgui_native_interaction.h"
#include "engine/ui/dgui/internal/dgui_native_window.h"
#include "engine/ui/ui_runtime/ui_icon_registry.h"

#include <imgui.h>

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <exception>
#include <limits>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace duct::dgui {

namespace {

[[nodiscard]] auto ToImVec2(DguiVec2 value) noexcept -> ImVec2 {
    return ImVec2{value.x, value.y};
}

[[nodiscard]] auto ToDguiVec2(ImVec2 value) noexcept -> DguiVec2 {
    return DguiVec2{.x = value.x, .y = value.y};
}

[[nodiscard]] auto ResolveFont(const ui_theme::UiFontBinding& binding, std::string_view owner)
    -> Result<ImFont*> {
    if (!binding.handle.IsValid() || !std::isfinite(binding.sizePx) || binding.sizePx <= 0.0F) {
        return Result<ImFont*>::Err(ErrorCode::InvalidData,
                                    std::string(owner) + ": font binding is invalid",
                                    duct::ErrorSubsystem::Editor);
    }
    return detail::ResolveNativeFont(binding.handle, owner);
}

[[nodiscard]] auto ValidateExpectedFontDrawSize(const ui_theme::UiFontBinding& binding,
                                                float expectedDrawSizePx, std::string_view owner)
    -> Result<void> {
    constexpr float kSizeEpsilon = 0.01F;
    if (!std::isfinite(expectedDrawSizePx) || expectedDrawSizePx <= 0.0F ||
        !std::isfinite(binding.sizePx) || binding.sizePx <= 0.0F ||
        std::abs(expectedDrawSizePx - binding.sizePx) > kSizeEpsilon) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            std::string(owner) + ": expected draw size must match the font binding logical size",
            duct::ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto Utf8CodePointBoundaries(std::string_view text)
    -> Result<std::vector<std::size_t>> {
    std::vector<std::size_t> boundaries;
    boundaries.reserve(text.size() + 1);
    boundaries.push_back(0);
    std::size_t offset = 0;
    while (offset < text.size()) {
        const auto lead = static_cast<unsigned char>(text[offset]);
        std::size_t length = 0;
        if (lead <= 0x7FU) {
            length = 1;
        } else if (lead >= 0xC2U && lead <= 0xDFU) {
            length = 2;
        } else if (lead >= 0xE0U && lead <= 0xEFU) {
            length = 3;
        } else if (lead >= 0xF0U && lead <= 0xF4U) {
            length = 4;
        } else {
            return Result<std::vector<std::size_t>>::Err(ErrorCode::InvalidData,
                                                         "DGUI text elision requires valid UTF-8",
                                                         duct::ErrorSubsystem::Editor);
        }
        if (offset + length > text.size()) {
            return Result<std::vector<std::size_t>>::Err(
                ErrorCode::InvalidData, "DGUI text elision requires complete UTF-8 code points",
                duct::ErrorSubsystem::Editor);
        }
        for (std::size_t continuation = 1; continuation < length; ++continuation) {
            const auto byte = static_cast<unsigned char>(text[offset + continuation]);
            if ((byte & 0xC0U) != 0x80U) {
                return Result<std::vector<std::size_t>>::Err(
                    ErrorCode::InvalidData, "DGUI text elision requires valid UTF-8 continuation",
                    duct::ErrorSubsystem::Editor);
            }
        }
        if (length >= 3) {
            const auto second = static_cast<unsigned char>(text[offset + 1]);
            if ((lead == 0xE0U && second < 0xA0U) || (lead == 0xEDU && second >= 0xA0U) ||
                (lead == 0xF0U && second < 0x90U) || (lead == 0xF4U && second > 0x8FU)) {
                return Result<std::vector<std::size_t>>::Err(
                    ErrorCode::InvalidData, "DGUI text elision requires scalar UTF-8 code points",
                    duct::ErrorSubsystem::Editor);
            }
        }
        offset += length;
        boundaries.push_back(offset);
    }
    return Result<std::vector<std::size_t>>::Ok(std::move(boundaries));
}

[[nodiscard]] auto NativeTexture(ui_runtime::UiTextureHandle texture) noexcept -> ImTextureID {
    return static_cast<ImTextureID>(texture.Pack());
}

[[nodiscard]] auto CurrentNativeDrawList(DguiCanvasLayer layer) noexcept -> ImDrawList* {
    return layer == DguiCanvasLayer::Foreground
               ? ImGui::GetForegroundDrawList(ImGui::GetWindowViewport())
               : ImGui::GetWindowDrawList();
}

[[nodiscard]] auto BoundList(const DguiCanvas& canvas) noexcept -> ImDrawList* {
    return detail::DguiCanvasAccess::BoundDrawList(canvas);
}

[[nodiscard]] auto NativeRoundedCornerFlags(DguiRectRoundedCorners roundedCorners)
    -> Result<ImDrawFlags> {
    switch (roundedCorners) {
    case DguiRectRoundedCorners::All:
        return Result<ImDrawFlags>::Ok(ImDrawFlags_RoundCornersAll);
    case DguiRectRoundedCorners::Top:
        return Result<ImDrawFlags>::Ok(ImDrawFlags_RoundCornersTop);
    default:
        return Result<ImDrawFlags>::Err(ErrorCode::InvalidData,
                                        "DGUI canvas rounded corners are invalid",
                                        duct::ErrorSubsystem::Editor);
    }
}

[[nodiscard]] auto ValidateHitTarget(const DguiHitTargetDesc& desc) -> Result<void> {
    if (!desc.id.IsValid()) {
        return Result<void>::Err(ErrorCode::InvalidData, "DGUI hit target requires an ID",
                                 duct::ErrorSubsystem::Editor);
    }
    if (!IsFiniteNonEmptyRect(desc.rect)) {
        std::string message = "DGUI hit target '";
        message.append(desc.id.value);
        message.append("' requires a finite non-empty rectangle: min=(");
        message.append(std::to_string(desc.rect.min.x));
        message.append(", ");
        message.append(std::to_string(desc.rect.min.y));
        message.append("), max=(");
        message.append(std::to_string(desc.rect.max.x));
        message.append(", ");
        message.append(std::to_string(desc.rect.max.y));
        message.push_back(')');
        return Result<void>::Err(ErrorCode::InvalidData, std::move(message),
                                 duct::ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto ValidateClipScopeDesc(const DguiCanvasClipScopeDesc& desc) -> Result<void> {
    if (!IsFiniteNonEmptyRect(DguiRect{.min = desc.min, .max = desc.max})) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DGUI canvas clip scope requires a finite non-empty rectangle",
                                 duct::ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto ValidateRect(DguiVec2 min, DguiVec2 max, std::string_view owner)
    -> Result<void> {
    if (!IsFiniteNonEmptyRect(DguiRect{.min = min, .max = max})) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 std::string(owner) + " requires a finite non-empty rectangle",
                                 duct::ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto ValidateCircle(DguiVec2 center, float radius, int segments,
                                  std::string_view owner) -> Result<void> {
    if (!std::isfinite(center.x) || !std::isfinite(center.y) || !std::isfinite(radius) ||
        radius <= 0.0F || (segments != 0 && segments < 3)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 std::string(owner) +
                                     " requires a finite center, positive radius, and zero or at "
                                     "least three segments",
                                 duct::ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto ValidateEllipse(DguiVec2 center, DguiVec2 radius, float rotation, int segments)
    -> Result<void> {
    if (!std::isfinite(center.x) || !std::isfinite(center.y) || !std::isfinite(radius.x) ||
        !std::isfinite(radius.y) || !std::isfinite(rotation) || radius.x <= 0.0F ||
        radius.y <= 0.0F || (segments != 0 && segments < 3)) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "DGUI canvas filled ellipse requires a finite center and rotation, positive radii, "
            "and zero or at least three segments",
            duct::ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto ValidateBezier(DguiVec2 start, DguiVec2 control1, DguiVec2 control2,
                                  DguiVec2 end, float thickness, int segments) -> Result<void> {
    const auto finitePoint = [](DguiVec2 point) noexcept {
        return std::isfinite(point.x) && std::isfinite(point.y);
    };
    if (!finitePoint(start) || !finitePoint(control1) || !finitePoint(control2) ||
        !finitePoint(end) || !std::isfinite(thickness) || thickness <= 0.0F || segments < 0) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "DGUI canvas cubic Bezier requires finite points, positive finite thickness, and a "
            "non-negative segment count",
            duct::ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto ValidateConvexPolygon(std::span<const DguiVec2> points) -> Result<void> {
    if (points.size() < 3 ||
        points.size() > static_cast<std::size_t>((std::numeric_limits<int>::max)())) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "DGUI canvas filled convex polygon requires at least three representable vertices",
            duct::ErrorSubsystem::Editor);
    }

    for (const DguiVec2 point : points) {
        if (!std::isfinite(point.x) || !std::isfinite(point.y)) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "DGUI canvas filled convex polygon requires finite vertices",
                                     duct::ErrorSubsystem::Editor);
        }
    }

    double winding = 0.0;
    for (std::size_t index = 0; index < points.size(); ++index) {
        const DguiVec2 a = points[index];
        const DguiVec2 b = points[(index + 1) % points.size()];
        const DguiVec2 c = points[(index + 2) % points.size()];
        const double abX = static_cast<double>(b.x) - static_cast<double>(a.x);
        const double abY = static_cast<double>(b.y) - static_cast<double>(a.y);
        const double bcX = static_cast<double>(c.x) - static_cast<double>(b.x);
        const double bcY = static_cast<double>(c.y) - static_cast<double>(b.y);
        const double cross = abX * bcY - abY * bcX;
        if (!std::isfinite(cross) || cross == 0.0 ||
            (winding != 0.0 && std::signbit(cross) != std::signbit(winding))) {
            return Result<void>::Err(
                ErrorCode::InvalidData,
                "DGUI canvas filled convex polygon requires strictly convex ordered vertices",
                duct::ErrorSubsystem::Editor);
        }
        winding = cross;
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
                                 "DguiCanvasClipScope::End called without an active scope",
                                 duct::ErrorSubsystem::Editor);
    }
    if (canvas_->frame_ == nullptr || !canvas_->frame_->IsActive()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DguiCanvasClipScope::End requires an active DGUI frame",
                                 duct::ErrorSubsystem::Editor);
    }
    auto closed = canvas_->frame_->Context().CloseSemanticScope(
        scopeId_, DguiSemanticScopeKind::Clip, true, static_cast<std::uint8_t>(canvas_->layer_));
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

auto DguiCanvas::Create(DguiFrame& frame, DguiCanvasLayer layer) -> Result<DguiCanvas> {
    const DguiContext& context = frame.Context();
    if (!frame.IsActive() || !context.IsActive()) {
        return Result<DguiCanvas>::Err(ErrorCode::InvalidData,
                                       "DguiCanvas requires an active DguiFrame",
                                       duct::ErrorSubsystem::Editor);
    }
    if (ImGui::GetCurrentContext() == nullptr || !detail::HasActiveNativeWindow()) {
        return Result<DguiCanvas>::Err(ErrorCode::InvalidData,
                                       "DguiCanvas requires an active DGUI window",
                                       duct::ErrorSubsystem::Editor);
    }
    if (layer != DguiCanvasLayer::Window && layer != DguiCanvasLayer::Foreground) {
        return Result<DguiCanvas>::Err(ErrorCode::InvalidData,
                                       "DguiCanvas requires a valid draw layer",
                                       duct::ErrorSubsystem::Editor);
    }
    ImGuiWindow* nativeWindow = detail::ActiveNativeWindow();
    ImDrawList* nativeDrawList = CurrentNativeDrawList(layer);
    if (nativeWindow == nullptr || nativeDrawList == nullptr) {
        return Result<DguiCanvas>::Err(ErrorCode::InvalidData,
                                       "DguiCanvas requires a bound native draw target",
                                       duct::ErrorSubsystem::Editor);
    }
    DguiCanvas canvas;
    canvas.frame_ = &frame;
    canvas.hostFrameSerial_ = context.HostFrameSerial();
    canvas.layer_ = layer;
    canvas.nativeWindow_ = nativeWindow;
    canvas.nativeDrawList_ = nativeDrawList;
    return Result<DguiCanvas>::Ok(std::move(canvas));
}

auto DguiCanvas::CreateForActiveWindow() const -> Result<DguiCanvas> {
    if (frame_ == nullptr) {
        return Result<DguiCanvas>::Err(ErrorCode::InvalidData,
                                       "DguiCanvas::CreateForActiveWindow requires a host frame",
                                       duct::ErrorSubsystem::Editor);
    }
    return Create(*frame_, layer_);
}

auto DguiCanvas::ValidateActiveCanvas(std::string_view operation) const -> Result<void> {
    if (frame_ == nullptr || !frame_->IsActive() || ImGui::GetCurrentContext() == nullptr ||
        !detail::HasActiveNativeWindow()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 std::string(operation) +
                                     " requires an active DGUI frame and window",
                                 duct::ErrorSubsystem::Editor);
    }
    if (frame_->Context().HostFrameSerial() != hostFrameSerial_) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 std::string(operation) + " requires the canvas host frame serial",
                                 duct::ErrorSubsystem::Editor);
    }
    if (detail::ActiveNativeWindow() != static_cast<ImGuiWindow*>(nativeWindow_)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 std::string(operation) + " requires the bound native window",
                                 duct::ErrorSubsystem::Editor);
    }
    if (CurrentNativeDrawList(layer_) != static_cast<ImDrawList*>(nativeDrawList_)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 std::string(operation) + " requires the bound native draw target",
                                 duct::ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

auto DguiCanvas::MeasureText(const ui_theme::UiFontBinding& font, std::string_view text) const
    -> Result<DguiVec2> {
    auto active = ValidateActiveCanvas("DGUI canvas text measurement");
    if (active.IsErr()) {
        return Result<DguiVec2>::Err(std::move(active).TakeError());
    }
    auto nativeFont = ResolveFont(font, "DGUI canvas text measurement");
    if (nativeFont.IsErr()) {
        return Result<DguiVec2>::Err(std::move(nativeFont).TakeError());
    }
    return Result<DguiVec2>::Ok(ToDguiVec2(nativeFont.Unwrap()->CalcTextSizeA(
        font.sizePx, FLT_MAX, 0.0F, text.data(), text.data() + text.size())));
}

auto DguiCanvas::MeasureText(const ui_theme::UiFontBinding& font, float expectedDrawSizePx,
                             std::string_view text) const -> Result<DguiVec2> {
    auto expected =
        ValidateExpectedFontDrawSize(font, expectedDrawSizePx, "DGUI canvas text measurement");
    if (expected.IsErr()) {
        return Result<DguiVec2>::Err(std::move(expected).TakeError());
    }
    return MeasureText(font, text);
}

auto DguiCanvas::ElideText(const ui_theme::UiFontBinding& font, std::string_view text,
                           float maximumWidth, DguiTextElideMode mode) const
    -> Result<DguiTextElideResult> {
    if (!std::isfinite(maximumWidth)) {
        return Result<DguiTextElideResult>::Err(ErrorCode::InvalidData,
                                                "DGUI text elision requires a finite width",
                                                duct::ErrorSubsystem::Editor);
    }
    if (mode != DguiTextElideMode::End && mode != DguiTextElideMode::Middle) {
        return Result<DguiTextElideResult>::Err(ErrorCode::InvalidData,
                                                "DGUI text elision mode is invalid",
                                                duct::ErrorSubsystem::Editor);
    }
    if (maximumWidth <= 0.0F) {
        return Result<DguiTextElideResult>::Ok({.text = {}, .elided = !text.empty()});
    }
    auto fullSize = MeasureText(font, text);
    if (fullSize.IsErr()) {
        return Result<DguiTextElideResult>::Err(std::move(fullSize).TakeError());
    }
    if (fullSize.Unwrap().x <= maximumWidth) {
        return Result<DguiTextElideResult>::Ok({.text = std::string(text), .elided = false});
    }

    constexpr std::string_view kEllipsis = "\xE2\x80\xA6";
    auto ellipsisSize = MeasureText(font, kEllipsis);
    if (ellipsisSize.IsErr()) {
        return Result<DguiTextElideResult>::Err(std::move(ellipsisSize).TakeError());
    }
    if (ellipsisSize.Unwrap().x > maximumWidth) {
        return Result<DguiTextElideResult>::Ok({.text = {}, .elided = true});
    }
    auto boundariesResult = Utf8CodePointBoundaries(text);
    if (boundariesResult.IsErr()) {
        return Result<DguiTextElideResult>::Err(std::move(boundariesResult).TakeError());
    }
    const auto& boundaries = boundariesResult.Unwrap();
    const std::size_t codePoints = boundaries.size() - 1;

    if (mode == DguiTextElideMode::End) {
        std::string best{kEllipsis};
        for (std::size_t count = 1; count < codePoints; ++count) {
            std::string candidate{text.substr(0, boundaries[count])};
            candidate.append(kEllipsis);
            auto size = MeasureText(font, candidate);
            if (size.IsErr()) {
                return Result<DguiTextElideResult>::Err(std::move(size).TakeError());
            }
            if (size.Unwrap().x <= maximumWidth) {
                best = std::move(candidate);
            }
        }
        return Result<DguiTextElideResult>::Ok({.text = std::move(best), .elided = true});
    }

    for (std::size_t kept = codePoints; kept > 0; --kept) {
        const std::size_t retained = kept - 1;
        const std::size_t prefixCount = (retained + 1) / 2;
        const std::size_t suffixCount = retained / 2;
        std::string candidate{text.substr(0, boundaries[prefixCount])};
        candidate.append(kEllipsis);
        candidate.append(text.substr(boundaries[codePoints - suffixCount]));
        auto size = MeasureText(font, candidate);
        if (size.IsErr()) {
            return Result<DguiTextElideResult>::Err(std::move(size).TakeError());
        }
        if (size.Unwrap().x <= maximumWidth) {
            return Result<DguiTextElideResult>::Ok({.text = std::move(candidate), .elided = true});
        }
    }
    return Result<DguiTextElideResult>::Ok({.text = std::string(kEllipsis), .elided = true});
}

auto DguiCanvas::FramebufferScale() const noexcept -> float {
    const ui_runtime::UiDrawContext* ui =
        frame_ != nullptr ? detail::DguiContextAccess::DrawContext(frame_->Context()) : nullptr;
    const float scale = ui != nullptr ? ui->scale.framebufferScale : 1.0F;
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
    return frame_->Context().Style().metrics.gapSm;
}

auto DguiCanvas::HitTarget(const DguiHitTargetDesc& desc) -> Result<DguiHitTargetResult> {
    auto valid = ValidateHitTarget(desc);
    if (valid.IsErr()) {
        return Result<DguiHitTargetResult>::Err(std::move(valid).TakeError());
    }
    if (layer_ != DguiCanvasLayer::Window) {
        return Result<DguiHitTargetResult>::Err(ErrorCode::InvalidState,
                                                "DGUI foreground canvas is draw-only",
                                                duct::ErrorSubsystem::Editor);
    }
    auto active = ValidateActiveCanvas("DGUI hit target");
    if (active.IsErr()) {
        return Result<DguiHitTargetResult>::Err(std::move(active).TakeError());
    }

    auto recorded =
        frame_->RecordSemanticTarget(desc.id.value, DguiSemanticTargetKind::HitTarget, desc.rect);
    if (recorded.IsErr()) {
        return Result<DguiHitTargetResult>::Err(std::move(recorded).TakeError());
    }

    ImGui::SetCursorScreenPos(ToImVec2(desc.rect.min));
    DguiDisabledScope disabledScope;
    if (desc.disabled) {
        auto disabled = DguiDisabledScope::Begin(frame_->Context());
        if (disabled.IsErr()) {
            return Result<DguiHitTargetResult>::Err(std::move(disabled).TakeError());
        }
        disabledScope = std::move(disabled).Unwrap();
    }
    auto idScope = DguiIdScope::Begin(frame_->Context(), desc.id);
    if (idScope.IsErr()) {
        return Result<DguiHitTargetResult>::Err(std::move(idScope).TakeError());
    }
    auto activeIdScope = std::move(idScope).Unwrap();
    if (desc.allowOverlap) {
        ImGui::SetNextItemAllowOverlap();
    }
    const DguiInteractionResult interaction = detail::SubmitNativeInvisibleButton(
        "##dgui.hit_target", desc.rect.Width(), desc.rect.Height(), desc.disabled);
    auto closedId = activeIdScope.End();
    if (closedId.IsErr()) {
        return Result<DguiHitTargetResult>::Err(std::move(closedId).TakeError());
    }
    if (disabledScope.IsActive()) {
        auto enabled = disabledScope.End();
        if (enabled.IsErr()) {
            return Result<DguiHitTargetResult>::Err(std::move(enabled).TakeError());
        }
    }
    return Result<DguiHitTargetResult>::Ok(interaction);
}

auto DguiCanvas::PublishDragDropSource(std::string_view type, std::span<const std::byte> bytes,
                                       std::string_view preview) -> Result<bool> {
    DUCT_TRY(ValidateActiveCanvas("DGUI drag source"));
    if (layer_ != DguiCanvasLayer::Window || type.empty() || type.size() > 31 ||
        type.find('\0') != std::string_view::npos || bytes.empty() || bytes.size() > 4096)
        return Result<bool>::Err(ErrorCode::InvalidData, "DGUI drag payload is invalid",
                                 ErrorSubsystem::Editor);
    const auto& context = frame_->Context();
    DUCT_TRY_ASSIGN(auto binding, context.ResolveFont(ui_theme::UiFontRole::Body));
    DUCT_TRY_ASSIGN(auto font, ResolveFont(binding, "DGUI drag preview"));
    DUCT_TRY_ASSIGN(auto textColor, context.ResolveColor(ui_theme::UiColorRole::TextSecondary));
    DUCT_TRY_ASSIGN(auto background, context.ResolveColor(ui_theme::UiColorRole::SurfaceChrome));
    DUCT_TRY_ASSIGN(auto border, context.ResolveColor(ui_theme::UiColorRole::Border));
    DUCT_TRY_ASSIGN(auto scale, context.LayoutScale());
    DUCT_TRY_ASSIGN(auto label,
                    ElideText(binding, preview, 240.0F * scale.Value(), DguiTextElideMode::Middle));
    ImGui::PushFont(font, binding.sizePx);
    ImGui::PushStyleColor(ImGuiCol_Text, textColor);
    ImGui::PushStyleColor(ImGuiCol_PopupBg, background);
    ImGui::PushStyleColor(ImGuiCol_Border, border);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding,
                        ImVec2(6.0F * scale.Value(), 4.0F * scale.Value()));
    ImGui::PushStyleVar(ImGuiStyleVar_PopupRounding, 3.0F * scale.Value());
    ImGui::PushStyleVar(ImGuiStyleVar_PopupBorderSize, scale.Value());
    const bool dragging = ImGui::BeginDragDropSource();
    if (dragging) {
        const std::string payloadType(type);
        ImGui::SetDragDropPayload(payloadType.c_str(), bytes.data(), bytes.size(), ImGuiCond_Once);
        ImGui::TextUnformatted(label.text.data(), label.text.data() + label.text.size());
        ImGui::EndDragDropSource();
    }
    ImGui::PopStyleVar(3);
    ImGui::PopStyleColor(3);
    ImGui::PopFont();
    return Result<bool>::Ok(dragging);
}

auto DguiCanvas::AcceptDragDrop(DguiId id, DguiRect rect, std::string_view type)
    -> Result<std::optional<DguiDragDropPayload>> {
    DUCT_TRY(ValidateActiveCanvas("DGUI drag target"));
    DUCT_TRY(ValidateHitTarget({.id = id, .rect = rect}));
    if (layer_ != DguiCanvasLayer::Window || type.empty() || type.size() > 31 ||
        type.find('\0') != std::string_view::npos)
        return Result<std::optional<DguiDragDropPayload>>::Err(
            ErrorCode::InvalidData, "DGUI drag target is invalid", ErrorSubsystem::Editor);
    const std::string targetId(id.value), payloadType(type);
    std::optional<DguiDragDropPayload> result;
    if (ImGui::BeginDragDropTargetCustom(ImRect(ToImVec2(rect.min), ToImVec2(rect.max)),
                                         ImGui::GetID(targetId.c_str()))) {
        auto accent = frame_->Context().ResolveColor(ui_theme::UiColorRole::Accent);
        if (accent.IsErr()) {
            ImGui::EndDragDropTarget();
            return Result<std::optional<DguiDragDropPayload>>::Err(std::move(accent).TakeError());
        }
        ImGui::PushStyleColor(ImGuiCol_DragDropTarget, accent.Unwrap());
        const auto* payload = ImGui::AcceptDragDropPayload(payloadType.c_str());
        ImGui::PopStyleColor();
        if (payload && payload->IsDelivery()) {
            if (payload->DataSize <= 0 || payload->DataSize > 4096) {
                ImGui::EndDragDropTarget();
                return Result<std::optional<DguiDragDropPayload>>::Err(
                    ErrorCode::InvalidData, "DGUI delivered payload is invalid",
                    ErrorSubsystem::Editor);
            }
            const auto* begin = static_cast<const std::byte*>(payload->Data);
            const auto pointer = ImGui::GetMousePos();
            result =
                DguiDragDropPayload{{begin, begin + payload->DataSize}, {pointer.x, pointer.y}};
        }
        ImGui::EndDragDropTarget();
    }
    return Result<std::optional<DguiDragDropPayload>>::Ok(std::move(result));
}

auto DguiCanvas::BeginClipScope(const DguiCanvasClipScopeDesc& desc)
    -> Result<DguiCanvasClipScope> {
    auto valid = ValidateClipScopeDesc(desc);
    if (valid.IsErr()) {
        return Result<DguiCanvasClipScope>::Err(std::move(valid).TakeError());
    }
    auto active = ValidateActiveCanvas("DGUI canvas clip scope");
    if (active.IsErr()) {
        return Result<DguiCanvasClipScope>::Err(std::move(active).TakeError());
    }
    auto scopeId = frame_->Context().RegisterSemanticScope(
        DguiSemanticScopeKind::Clip, true, static_cast<std::uint8_t>(layer_), BoundList(*this));
    if (scopeId.IsErr()) {
        return Result<DguiCanvasClipScope>::Err(std::move(scopeId).TakeError());
    }
    PushClipRectNative(desc.min, desc.max, desc.intersect);
    return Result<DguiCanvasClipScope>::Ok(DguiCanvasClipScope(*this, scopeId.Unwrap()));
}

auto DguiCanvas::AddRectFilled(DguiVec2 min, DguiVec2 max, DguiColor color, float rounding,
                               DguiRectRoundedCorners roundedCorners) -> Result<void> {
    auto active = ValidateActiveCanvas("DGUI canvas filled rectangle");
    if (active.IsErr()) {
        return active;
    }
    DUCT_TRY_ASSIGN(auto flags, NativeRoundedCornerFlags(roundedCorners));
    BoundList(*this)->AddRectFilled(ToImVec2(min), ToImVec2(max), color, rounding, flags);
    return Result<void>::Ok();
}

auto DguiCanvas::AddRectFilledMultiColor(DguiVec2 min, DguiVec2 max, DguiColor upperLeft,
                                         DguiColor upperRight, DguiColor lowerRight,
                                         DguiColor lowerLeft) -> Result<void> {
    auto rect = ValidateRect(min, max, "DGUI canvas multicolor rectangle");
    if (rect.IsErr()) {
        return rect;
    }
    auto active = ValidateActiveCanvas("DGUI canvas multicolor rectangle");
    if (active.IsErr()) {
        return active;
    }
    BoundList(*this)->AddRectFilledMultiColor(ToImVec2(min), ToImVec2(max), upperLeft, upperRight,
                                              lowerRight, lowerLeft);
    return Result<void>::Ok();
}

auto DguiCanvas::AddRect(DguiVec2 min, DguiVec2 max, DguiColor color, float rounding,
                         float thickness) -> Result<void> {
    auto active = ValidateActiveCanvas("DGUI canvas rectangle");
    if (active.IsErr()) {
        return active;
    }
    BoundList(*this)->AddRect(ToImVec2(min), ToImVec2(max), color, rounding, 0, thickness);
    return Result<void>::Ok();
}

auto DguiCanvas::AddLine(DguiVec2 start, DguiVec2 end, DguiColor color, float thickness)
    -> Result<void> {
    auto active = ValidateActiveCanvas("DGUI canvas line");
    if (active.IsErr()) {
        return active;
    }
    BoundList(*this)->AddLine(ToImVec2(start), ToImVec2(end), color, thickness);
    return Result<void>::Ok();
}

auto DguiCanvas::AddCircleFilled(DguiVec2 center, float radius, DguiColor color, int segments)
    -> Result<void> {
    auto circle = ValidateCircle(center, radius, segments, "DGUI canvas filled circle");
    if (circle.IsErr()) {
        return circle;
    }
    auto active = ValidateActiveCanvas("DGUI canvas filled circle");
    if (active.IsErr()) {
        return active;
    }
    BoundList(*this)->AddCircleFilled(ToImVec2(center), radius, color, segments);
    return Result<void>::Ok();
}

auto DguiCanvas::AddCircle(DguiVec2 center, float radius, DguiColor color, int segments,
                           float thickness) -> Result<void> {
    auto circle = ValidateCircle(center, radius, segments, "DGUI canvas circle");
    if (circle.IsErr() || !std::isfinite(thickness) || thickness <= 0.0F) {
        if (circle.IsErr()) {
            return circle;
        }
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DGUI canvas circle requires positive finite thickness",
                                 duct::ErrorSubsystem::Editor);
    }
    auto active = ValidateActiveCanvas("DGUI canvas circle");
    if (active.IsErr()) {
        return active;
    }
    BoundList(*this)->AddCircle(ToImVec2(center), radius, color, segments, thickness);
    return Result<void>::Ok();
}

auto DguiCanvas::AddEllipseFilled(DguiVec2 center, DguiVec2 radius, DguiColor color, float rotation,
                                  int segments) -> Result<void> {
    auto ellipse = ValidateEllipse(center, radius, rotation, segments);
    if (ellipse.IsErr()) {
        return ellipse;
    }
    auto active = ValidateActiveCanvas("DGUI canvas filled ellipse");
    if (active.IsErr()) {
        return active;
    }
    BoundList(*this)->AddEllipseFilled(ToImVec2(center), ToImVec2(radius), color, rotation,
                                       segments);
    return Result<void>::Ok();
}

auto DguiCanvas::AddBezierCubic(DguiVec2 start, DguiVec2 control1, DguiVec2 control2, DguiVec2 end,
                                DguiColor color, float thickness, int segments) -> Result<void> {
    auto bezier = ValidateBezier(start, control1, control2, end, thickness, segments);
    if (bezier.IsErr()) {
        return bezier;
    }
    auto active = ValidateActiveCanvas("DGUI canvas cubic Bezier");
    if (active.IsErr()) {
        return active;
    }
    BoundList(*this)->AddBezierCubic(ToImVec2(start), ToImVec2(control1), ToImVec2(control2),
                                     ToImVec2(end), color, thickness, segments);
    return Result<void>::Ok();
}

auto DguiCanvas::AddConvexPolygonFilled(std::span<const DguiVec2> points, DguiColor color)
    -> Result<void> {
    auto polygon = ValidateConvexPolygon(points);
    if (polygon.IsErr()) {
        return polygon;
    }
    auto active = ValidateActiveCanvas("DGUI canvas filled convex polygon");
    if (active.IsErr()) {
        return active;
    }

    std::vector<ImVec2> nativePoints;
    nativePoints.reserve(points.size());
    for (const DguiVec2 point : points) {
        nativePoints.push_back(ToImVec2(point));
    }
    BoundList(*this)->AddConvexPolyFilled(nativePoints.data(),
                                          static_cast<int>(nativePoints.size()), color);
    return Result<void>::Ok();
}

auto DguiCanvas::AddText(const ui_theme::UiFontBinding& font, DguiVec2 position, DguiColor color,
                         std::string_view text) -> Result<void> {
    auto active = ValidateActiveCanvas("DGUI canvas text");
    if (active.IsErr()) {
        return active;
    }
    auto resolved = ResolveFont(font, "DGUI canvas text");
    if (resolved.IsErr()) {
        return Result<void>::Err(std::move(resolved).TakeError());
    }
    position = SnapToFramebufferPixelGrid(position, FramebufferScale());
    BoundList(*this)->AddText(resolved.Unwrap(), font.sizePx, ToImVec2(position), color,
                              text.data(), text.data() + text.size());
    return Result<void>::Ok();
}

auto DguiCanvas::AddText(const ui_theme::UiFontBinding& font, float expectedDrawSizePx,
                         DguiVec2 position, DguiColor color, std::string_view text)
    -> Result<void> {
    auto expected = ValidateExpectedFontDrawSize(font, expectedDrawSizePx, "DGUI canvas text");
    if (expected.IsErr()) {
        return expected;
    }
    return AddText(font, position, color, text);
}

auto DguiCanvas::AddTextClipped(const ui_theme::UiFontBinding& font, DguiVec2 position,
                                DguiColor color, std::string_view text, DguiVec2 clipMin,
                                DguiVec2 clipMax) -> Result<void> {
    auto active = ValidateActiveCanvas("DGUI canvas clipped text");
    if (active.IsErr()) {
        return active;
    }
    ImDrawList* drawList = BoundList(*this);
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
        return Result<void>::Err(ErrorCode::InvalidData, "DGUI canvas image texture is invalid",
                                 duct::ErrorSubsystem::Editor);
    }
    BoundList(*this)->AddImage(NativeTexture(texture), ToImVec2(min), ToImVec2(max),
                               ImVec2{uv.u0, uv.v0}, ImVec2{uv.u1, uv.v1}, tint);
    return Result<void>::Ok();
}

auto DguiCanvas::AddIcon(ui_theme::EditorIconRole role, DguiVec2 min, DguiVec2 max, DguiColor tint)
    -> Result<void> {
    auto active = ValidateActiveCanvas("DGUI canvas icon");
    if (active.IsErr()) {
        return active;
    }
    const ui_runtime::UiDrawContext* ui = detail::DguiContextAccess::DrawContext(frame_->Context());
    if (ui == nullptr || ui->icons == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData, "DGUI canvas icon registry is unavailable",
                                 duct::ErrorSubsystem::Editor);
    }
    const float framebufferScale = FramebufferScale();
    auto icon = ui->icons->Icon(role, ui->scale.fontRasterScale);
    if (icon.IsErr()) {
        return Result<void>::Err(std::move(icon).TakeError());
    }
    const ui_runtime::UiIconDesc desc = icon.Unwrap();
    min = SnapToFramebufferPixelGrid(min, framebufferScale);
    max = SnapToFramebufferPixelGrid(max, framebufferScale);
    BoundList(*this)->AddImage(NativeTexture(desc.texture), ToImVec2(min), ToImVec2(max),
                               ImVec2{desc.uv.u0, desc.uv.v0}, ImVec2{desc.uv.u1, desc.uv.v1},
                               tint);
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
                                 "DGUI canvas image quad texture is invalid",
                                 duct::ErrorSubsystem::Editor);
    }
    BoundList(*this)->AddImageQuad(NativeTexture(texture), ToImVec2(p0), ToImVec2(p1), ToImVec2(p2),
                                   ToImVec2(p3), ImVec2{uv.u0, uv.v0}, ImVec2{uv.u1, uv.v0},
                                   ImVec2{uv.u1, uv.v1}, ImVec2{uv.u0, uv.v1}, tint);
    return Result<void>::Ok();
}

void DguiCanvas::PushClipRectNative(DguiVec2 min, DguiVec2 max, bool intersect) {
    BoundList(*this)->PushClipRect(ToImVec2(min), ToImVec2(max), intersect);
}

auto MeasureText(const ui_theme::UiFontBinding& font, std::string_view text) -> Result<DguiVec2> {
    if (ImGui::GetCurrentContext() == nullptr || !detail::HasActiveNativeWindow()) {
        return Result<DguiVec2>::Err(ErrorCode::InvalidState,
                                     "DGUI text measurement requires an active window",
                                     duct::ErrorSubsystem::Editor);
    }
    auto resolved = ResolveFont(font, "DGUI text measurement");
    if (resolved.IsErr()) {
        return Result<DguiVec2>::Err(std::move(resolved).TakeError());
    }
    return Result<DguiVec2>::Ok(ToDguiVec2(resolved.Unwrap()->CalcTextSizeA(
        font.sizePx, FLT_MAX, 0.0F, text.data(), text.data() + text.size())));
}

} // namespace duct::dgui
