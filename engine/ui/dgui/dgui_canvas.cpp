#include "engine/ui/dgui/dgui_canvas.h"
#include "engine/ui/dgui/internal/dgui_native_style.h"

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
#include <limits>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace duct::dgui {

namespace {

[[nodiscard]] auto ToImVec2(Vec2 value) noexcept -> ImVec2 {
    return ImVec2{value.x, value.y};
}

[[nodiscard]] auto ToDguiVec2(ImVec2 value) noexcept -> Vec2 {
    return Vec2{.x = value.x, .y = value.y};
}

[[nodiscard]] auto MeasureNativeText(ImFont& font, float sizePx, std::string_view text) -> Vec2 {
    // ImGui treats a null end as a C string; an empty string_view may have null data.
    const char* begin = text.empty() ? "" : text.data();
    return ToDguiVec2(font.CalcTextSizeA(sizePx, FLT_MAX, 0.0F, begin, begin + text.size()));
}

[[nodiscard]] auto ResolveFont(const ui_theme::FontBinding& binding, std::string_view owner)
    -> Result<ImFont*> {
    if (!binding.handle.IsValid() || !std::isfinite(binding.sizePx) || binding.sizePx <= 0.0F) {
        return Result<ImFont*>::Err(ErrorCode::InvalidData,
                                    std::string(owner) + ": font binding is invalid",
                                    duct::ErrorSubsystem::Editor);
    }
    return detail::ResolveNativeFont(binding.handle, owner);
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

[[nodiscard]] auto CurrentNativeDrawList(CanvasLayer layer) noexcept -> ImDrawList* {
    return layer == CanvasLayer::Foreground
               ? ImGui::GetForegroundDrawList(ImGui::GetWindowViewport())
               : ImGui::GetWindowDrawList();
}

[[nodiscard]] auto BoundDrawList(const Canvas& canvas) noexcept -> ImDrawList* {
    return detail::CanvasAccess::BoundDrawList(canvas);
}

[[nodiscard]] auto NativeRoundedCornerFlags(RectRoundedCorners roundedCorners)
    -> Result<ImDrawFlags> {
    switch (roundedCorners) {
    case RectRoundedCorners::All:
        return Result<ImDrawFlags>::Ok(ImDrawFlags_RoundCornersAll);
    case RectRoundedCorners::Top:
        return Result<ImDrawFlags>::Ok(ImDrawFlags_RoundCornersTop);
    default:
        return Result<ImDrawFlags>::Err(ErrorCode::InvalidData,
                                        "DGUI canvas rounded corners are invalid",
                                        duct::ErrorSubsystem::Editor);
    }
}

[[nodiscard]] auto ValidateHitTarget(const HitTargetDesc& desc) -> Result<void> {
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

[[nodiscard]] auto ValidateClipScopeDesc(const CanvasClipScopeDesc& desc) -> Result<void> {
    if (!IsFiniteNonEmptyRect(Rect{.min = desc.min, .max = desc.max})) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DGUI canvas clip scope requires a finite non-empty rectangle",
                                 duct::ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto ValidateRect(Vec2 min, Vec2 max, std::string_view owner) -> Result<void> {
    if (!IsFiniteNonEmptyRect(Rect{.min = min, .max = max})) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 std::string(owner) + " requires a finite non-empty rectangle",
                                 duct::ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

[[nodiscard]] auto ValidateCircle(Vec2 center, float radius, int segments, std::string_view owner)
    -> Result<void> {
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

[[nodiscard]] auto ValidateEllipse(Vec2 center, Vec2 radius, float rotation, int segments)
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

[[nodiscard]] auto ValidateBezier(Vec2 start, Vec2 control1, Vec2 control2, Vec2 end,
                                  float thickness, int segments) -> Result<void> {
    const auto finitePoint = [](Vec2 point) noexcept {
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

[[nodiscard]] auto ValidateConvexPolygon(std::span<const Vec2> points) -> Result<void> {
    if (points.size() < 3 ||
        points.size() > static_cast<std::size_t>((std::numeric_limits<int>::max)())) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "DGUI canvas filled convex polygon requires at least three representable vertices",
            duct::ErrorSubsystem::Editor);
    }

    for (const Vec2 point : points) {
        if (!std::isfinite(point.x) || !std::isfinite(point.y)) {
            return Result<void>::Err(ErrorCode::InvalidData,
                                     "DGUI canvas filled convex polygon requires finite vertices",
                                     duct::ErrorSubsystem::Editor);
        }
    }

    double winding = 0.0;
    for (std::size_t index = 0; index < points.size(); ++index) {
        const Vec2 a = points[index];
        const Vec2 b = points[(index + 1) % points.size()];
        const Vec2 c = points[(index + 2) % points.size()];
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

CanvasClipScope::CanvasClipScope(Canvas& canvas, std::uint64_t scopeId) noexcept
    : canvas_(&canvas), scopeId_(scopeId) {}

CanvasClipScope::~CanvasClipScope() {
    Reset();
}

CanvasClipScope::CanvasClipScope(CanvasClipScope&& other) noexcept
    : canvas_(std::exchange(other.canvas_, nullptr)), scopeId_(std::exchange(other.scopeId_, 0)) {}

auto CanvasClipScope::operator=(CanvasClipScope&& other) noexcept -> CanvasClipScope& {
    if (this != &other) {
        Reset();
        canvas_ = std::exchange(other.canvas_, nullptr);
        scopeId_ = std::exchange(other.scopeId_, 0);
    }
    return *this;
}

auto CanvasClipScope::End() -> Result<void> {
    if (canvas_ == nullptr || scopeId_ == 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "CanvasClipScope::End called without an active scope",
                                 duct::ErrorSubsystem::Editor);
    }
    if (canvas_->frame_ == nullptr || !canvas_->frame_->IsActive()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "CanvasClipScope::End requires an active DGUI frame",
                                 duct::ErrorSubsystem::Editor);
    }
    auto closed = canvas_->frame_->Context().CloseSemanticScope(
        scopeId_, SemanticScopeKind::Clip, true, static_cast<std::uint8_t>(canvas_->layer_));
    if (closed.IsErr()) {
        return closed;
    }
    canvas_ = nullptr;
    scopeId_ = 0;
    return Result<void>::Ok();
}

void CanvasClipScope::Reset() noexcept {
    if (canvas_ != nullptr) {
        if (canvas_->frame_ != nullptr && canvas_->frame_->IsActive()) {
            Frame* frame = canvas_->frame_;
            auto ended = End();
            if (ended.IsErr()) {
                canvas_ = nullptr;
                scopeId_ = 0;
                detail::ContextAccess::RecordScopeCleanupFailure(*frame, std::move(ended));
            }
            return;
        }
        canvas_ = nullptr;
        scopeId_ = 0;
    }
}

auto Canvas::Create(Frame& frame, CanvasLayer layer) -> Result<Canvas> {
    const Context& context = frame.Context();
    if (!frame.IsActive() || !context.IsActive()) {
        return Result<Canvas>::Err(ErrorCode::InvalidData, "Canvas requires an active Frame",
                                   duct::ErrorSubsystem::Editor);
    }
    if (ImGui::GetCurrentContext() == nullptr || !detail::HasActiveNativeWindow()) {
        return Result<Canvas>::Err(ErrorCode::InvalidData, "Canvas requires an active DGUI window",
                                   duct::ErrorSubsystem::Editor);
    }
    if (layer != CanvasLayer::Window && layer != CanvasLayer::Foreground) {
        return Result<Canvas>::Err(ErrorCode::InvalidData, "Canvas requires a valid draw layer",
                                   duct::ErrorSubsystem::Editor);
    }
    ImGuiWindow* nativeWindow = detail::ActiveNativeWindow();
    ImDrawList* nativeDrawList = CurrentNativeDrawList(layer);
    if (nativeWindow == nullptr || nativeDrawList == nullptr) {
        return Result<Canvas>::Err(ErrorCode::InvalidData,
                                   "Canvas requires a bound native draw target",
                                   duct::ErrorSubsystem::Editor);
    }
    Canvas canvas;
    canvas.frame_ = &frame;
    canvas.hostFrameSerial_ = context.HostFrameSerial();
    canvas.layer_ = layer;
    canvas.nativeWindow_ = nativeWindow;
    canvas.nativeDrawList_ = nativeDrawList;
    return Result<Canvas>::Ok(std::move(canvas));
}

auto Canvas::CreateForActiveWindow(std::optional<CanvasLayer> layer) const -> Result<Canvas> {
    if (frame_ == nullptr) {
        return Result<Canvas>::Err(ErrorCode::InvalidData,
                                   "Canvas::CreateForActiveWindow requires a host frame",
                                   duct::ErrorSubsystem::Editor);
    }
    return Create(*frame_, layer.value_or(layer_));
}

auto Canvas::ValidateActive(std::string_view operation) const -> Result<void> {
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

auto Canvas::MeasureText(const ui_theme::FontBinding& font, std::string_view text) const
    -> Result<Vec2> {
    DUCT_TRY(ValidateActive("DGUI canvas text measurement"));
    return ResolveFont(font, "DGUI canvas text measurement").Map([&](auto nativeFont) {
        return MeasureNativeText(*nativeFont, font.sizePx, text);
    });
}

auto Canvas::WrapText(const ui_theme::FontBinding& font, std::string_view text,
                      float maximumWidth) const -> Result<std::string> {
    if (!std::isfinite(maximumWidth) || maximumWidth <= 0)
        return Result<std::string>::Err(ErrorCode::InvalidData,
                                        "DGUI text wrapping requires a positive finite width",
                                        ErrorSubsystem::Editor);
    DUCT_TRY(ValidateActive("DGUI canvas text wrapping"));
    DUCT_TRY_ASSIGN(auto native, ResolveFont(font, "DGUI canvas text wrapping"));
    DUCT_TRY_ASSIGN(auto boundaries, Utf8CodePointBoundaries(text));
    std::string wrapped;
    std::size_t line = 0;
    for (std::size_t i = 1; i < boundaries.size(); ++i) {
        const auto end = boundaries[i - 1];
        if (text[end] == '\n') {
            wrapped.append(text.substr(boundaries[line], boundaries[i] - boundaries[line]));
            line = i;
        } else if (i > line + 1 && MeasureNativeText(*native, font.sizePx,
                                                     text.substr(boundaries[line],
                                                                 boundaries[i] - boundaries[line]))
                                           .x > maximumWidth) {
            wrapped.append(text.substr(boundaries[line], end - boundaries[line]));
            wrapped += '\n';
            line = i - 1;
        }
    }
    wrapped.append(text.substr(boundaries[line]));
    return Result<std::string>::Ok(std::move(wrapped));
}

auto Canvas::ElideText(const ui_theme::FontBinding& font, std::string_view text, float maximumWidth,
                       TextElideMode mode) const -> Result<TextElideResult> {
    if (!std::isfinite(maximumWidth)) {
        return Result<TextElideResult>::Err(ErrorCode::InvalidData,
                                            "DGUI text elision requires a finite width",
                                            duct::ErrorSubsystem::Editor);
    }
    if (mode != TextElideMode::End && mode != TextElideMode::Middle) {
        return Result<TextElideResult>::Err(ErrorCode::InvalidData,
                                            "DGUI text elision mode is invalid",
                                            duct::ErrorSubsystem::Editor);
    }
    if (maximumWidth <= 0.0F) {
        return Result<TextElideResult>::Ok({.text = {}, .elided = !text.empty()});
    }
    auto fullSize = MeasureText(font, text);
    if (fullSize.IsErr()) {
        return Result<TextElideResult>::Err(std::move(fullSize).TakeError());
    }
    if (fullSize.Unwrap().x <= maximumWidth) {
        return Result<TextElideResult>::Ok({.text = std::string(text), .elided = false});
    }

    constexpr std::string_view kEllipsis = "\xE2\x80\xA6";
    auto ellipsisSize = MeasureText(font, kEllipsis);
    if (ellipsisSize.IsErr()) {
        return Result<TextElideResult>::Err(std::move(ellipsisSize).TakeError());
    }
    if (ellipsisSize.Unwrap().x > maximumWidth) {
        return Result<TextElideResult>::Ok({.text = {}, .elided = true});
    }
    auto boundariesResult = Utf8CodePointBoundaries(text);
    if (boundariesResult.IsErr()) {
        return Result<TextElideResult>::Err(std::move(boundariesResult).TakeError());
    }
    const auto& boundaries = boundariesResult.Unwrap();
    const std::size_t codePoints = boundaries.size() - 1;

    if (mode == TextElideMode::End) {
        std::string best{kEllipsis};
        for (std::size_t count = 1; count < codePoints; ++count) {
            std::string candidate{text.substr(0, boundaries[count])};
            candidate.append(kEllipsis);
            auto size = MeasureText(font, candidate);
            if (size.IsErr()) {
                return Result<TextElideResult>::Err(std::move(size).TakeError());
            }
            if (size.Unwrap().x <= maximumWidth) {
                best = std::move(candidate);
            }
        }
        return Result<TextElideResult>::Ok({.text = std::move(best), .elided = true});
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
            return Result<TextElideResult>::Err(std::move(size).TakeError());
        }
        if (size.Unwrap().x <= maximumWidth) {
            return Result<TextElideResult>::Ok({.text = std::move(candidate), .elided = true});
        }
    }
    return Result<TextElideResult>::Ok({.text = std::string(kEllipsis), .elided = true});
}

auto Canvas::FramebufferScale() const noexcept -> float {
    const ui_runtime::UiDrawContext* ui =
        frame_ != nullptr ? detail::ContextAccess::DrawContext(frame_->Context()) : nullptr;
    const float scale = ui != nullptr ? ui->scale.framebufferScale : 1.0F;
    return std::isfinite(scale) && scale > 0.0F ? scale : 1.0F;
}

auto Canvas::CursorScreenPosition() const noexcept -> Vec2 {
    return ToDguiVec2(ImGui::GetCursorScreenPos());
}

auto Canvas::ContentRegionAvailable() const noexcept -> Vec2 {
    return ToDguiVec2(ImGui::GetContentRegionAvail());
}

auto Canvas::WindowPosition() const noexcept -> Vec2 {
    return ToDguiVec2(ImGui::GetWindowPos());
}

auto Canvas::WindowSize() const noexcept -> Vec2 {
    return ToDguiVec2(ImGui::GetWindowSize());
}

auto Canvas::ItemSpacingX() const noexcept -> float {
    return frame_->Context().Style().metrics.gapSm;
}

auto Canvas::HitTarget(const HitTargetDesc& desc) -> Result<HitTargetResult> {
    DUCT_TRY(ValidateHitTarget(desc));
    if (layer_ != CanvasLayer::Window) {
        return Result<HitTargetResult>::Err(ErrorCode::InvalidState,
                                            "DGUI foreground canvas is draw-only",
                                            duct::ErrorSubsystem::Editor);
    }
    DUCT_TRY(ValidateActive("DGUI hit target"));

    ImGuiWindow* window = ImGui::GetCurrentWindow();
    ImDrawList* drawList = BoundDrawList(*this);
    const Rect hitClip =
        frame_->Context().ClipHitRect(drawList, {.min = ToDguiVec2(drawList->GetClipRectMin()),
                                                 .max = ToDguiVec2(drawList->GetClipRectMax())});
    ImRect clip{ToImVec2(hitClip.min), ToImVec2(hitClip.max)};
    clip.ClipWith(window->ClipRect);
    ImRect visible{ToImVec2(desc.rect.min), ToImVec2(desc.rect.max)};
    visible.ClipWith(clip);
    const bool clippedOut = visible.GetWidth() <= 0.0F || visible.GetHeight() <= 0.0F;
    if (!clippedOut) {
        // Semantic observations retain requested geometry; only the native hit is clipped.
        DUCT_TRY(
            frame_->RecordSemanticTarget(desc.id.value, SemanticTargetKind::HitTarget, desc.rect));
    }

    DUCT_TRY_ASSIGN(auto activeIdScope, IdScope::Begin(frame_->Context(), desc.id));
    if (desc.ringInnerRadius.has_value()) {
        const float radius = desc.rect.Width() * 0.5F;
        if (!std::isfinite(*desc.ringInnerRadius) || *desc.ringInnerRadius < 0 ||
            *desc.ringInnerRadius >= radius ||
            std::abs(desc.rect.Width() - desc.rect.Height()) > 0.01F) {
            return Result<HitTargetResult>::Err(
                ErrorCode::InvalidData,
                "DGUI ring hit requires square bounds and a valid inner radius",
                ErrorSubsystem::Editor);
        }
        if (GImGui->ActiveId != window->GetID("##dgui.hit_target")) {
            const auto pointer = ImGui::GetIO().MousePos;
            const float distance = std::hypot(pointer.x - desc.rect.min.x - radius,
                                              pointer.y - desc.rect.min.y - radius);
            if (distance < *desc.ringInnerRadius || distance > radius) {
                DUCT_TRY(activeIdScope.End());
                return Result<HitTargetResult>::Ok({});
            }
        }
    }
    if (clippedOut && GImGui->ActiveId != window->GetID("##dgui.hit_target")) {
        DUCT_TRY(activeIdScope.End());
        return Result<HitTargetResult>::Ok({});
    }
    // Keep an existing capture alive even when scrolling hides the entire target.
    const ImRect bounds =
        clippedOut ? ImRect{ToImVec2(desc.rect.min), ToImVec2(desc.rect.max)} : visible;
    ImGui::SetCursorScreenPos(bounds.Min);
    DisabledScope disabledScope;
    if (desc.disabled) {
        auto disabled = DisabledScope::Begin(frame_->Context());
        if (disabled.IsErr()) {
            return Result<HitTargetResult>::Err(std::move(disabled).TakeError());
        }
        disabledScope = std::move(disabled).Unwrap();
    }
    if (desc.allowOverlap) {
        ImGui::SetNextItemAllowOverlap();
    }
    const ImRect savedClip = window->ClipRect;
    // Native hover checks use the window clip, independently of the draw-list clip stack.
    window->ClipRect = clip;
    const InteractionResult interaction = detail::SubmitNativeInvisibleButton(
        "##dgui.hit_target", bounds.GetWidth(), bounds.GetHeight(), desc.disabled);
    window->ClipRect = savedClip;
    if (disabledScope.IsActive()) {
        DUCT_TRY(disabledScope.End());
    }
    DUCT_TRY(activeIdScope.End());
    return Result<HitTargetResult>::Ok(interaction);
}

auto Canvas::PublishDragDropSource(std::string_view type, std::span<const std::byte> bytes,
                                   std::string_view preview) -> Result<bool> {
    DUCT_TRY(ValidateActive("DGUI drag source"));
    if (layer_ != CanvasLayer::Window || type.empty() || type.size() > 31 ||
        type.find('\0') != std::string_view::npos || bytes.empty() || bytes.size() > 4096)
        return Result<bool>::Err(ErrorCode::InvalidData, "DGUI drag payload is invalid",
                                 ErrorSubsystem::Editor);
    const auto& context = frame_->Context();
    DUCT_TRY_ASSIGN(auto binding, context.ResolveFont(ui_theme::FontRole::Body));
    DUCT_TRY_ASSIGN(auto font, ResolveFont(binding, "DGUI drag preview"));
    DUCT_TRY_ASSIGN(auto scale, context.LayoutScale());
    DUCT_TRY_ASSIGN(auto label,
                    ElideText(binding, preview, 240.0F * scale.Value(), TextElideMode::Middle));
    DUCT_TRY_ASSIGN(auto style, detail::PushNativeDragPreviewStyle(context));
    ImGui::PushFont(font, binding.sizePx);
    const bool dragging = ImGui::BeginDragDropSource();
    if (dragging) {
        const std::string payloadType(type);
        ImGui::SetDragDropPayload(payloadType.c_str(), bytes.data(), bytes.size(), ImGuiCond_Once);
        ImGui::TextUnformatted(label.text.data(), label.text.data() + label.text.size());
        ImGui::EndDragDropSource();
    }
    detail::PopNativeStyle(style);
    ImGui::PopFont();
    return Result<bool>::Ok(dragging);
}

auto Canvas::AcceptDragDrop(Id id, Rect rect, std::string_view type)
    -> Result<std::optional<DragDropPayload>> {
    DUCT_TRY(ValidateActive("DGUI drag target"));
    DUCT_TRY(ValidateHitTarget({.id = id, .rect = rect}));
    if (layer_ != CanvasLayer::Window || type.empty() || type.size() > 31 ||
        type.find('\0') != std::string_view::npos)
        return Result<std::optional<DragDropPayload>>::Err(
            ErrorCode::InvalidData, "DGUI drag target is invalid", ErrorSubsystem::Editor);
    const std::string targetId(id.value), payloadType(type);
    std::optional<DragDropPayload> result;
    if (ImGui::BeginDragDropTargetCustom(ImRect(ToImVec2(rect.min), ToImVec2(rect.max)),
                                         ImGui::GetID(targetId.c_str()))) {
        auto style = detail::PushNativeDragTargetStyle(frame_->Context());
        if (style.IsErr()) {
            ImGui::EndDragDropTarget();
            return Result<std::optional<DragDropPayload>>::Err(std::move(style).TakeError());
        }
        const auto* payload = ImGui::AcceptDragDropPayload(payloadType.c_str());
        detail::PopNativeStyle(style.Unwrap());
        if (payload && payload->IsDelivery()) {
            if (payload->DataSize <= 0 || payload->DataSize > 4096) {
                ImGui::EndDragDropTarget();
                return Result<std::optional<DragDropPayload>>::Err(
                    ErrorCode::InvalidData, "DGUI delivered payload is invalid",
                    ErrorSubsystem::Editor);
            }
            const auto* begin = static_cast<const std::byte*>(payload->Data);
            const auto pointer = ImGui::GetMousePos();
            result = DragDropPayload{{begin, begin + payload->DataSize}, {pointer.x, pointer.y}};
        }
        ImGui::EndDragDropTarget();
    }
    return Result<std::optional<DragDropPayload>>::Ok(std::move(result));
}

auto Canvas::BeginClipScope(const CanvasClipScopeDesc& desc) -> Result<CanvasClipScope> {
    DUCT_TRY(ValidateClipScopeDesc(desc));
    DUCT_TRY(ValidateActive("DGUI canvas clip scope"));
    auto scopeId = frame_->Context().RegisterSemanticScope(
        SemanticScopeKind::Clip, true, static_cast<std::uint8_t>(layer_), BoundDrawList(*this),
        {.min = desc.min, .max = desc.max});
    if (scopeId.IsErr()) {
        return Result<CanvasClipScope>::Err(std::move(scopeId).TakeError());
    }
    PushClipRectNative(desc.min, desc.max, desc.intersect);
    return Result<CanvasClipScope>::Ok(CanvasClipScope(*this, scopeId.Unwrap()));
}

auto Canvas::AddRectFilled(Vec2 min, Vec2 max, Color color, float rounding,
                           RectRoundedCorners roundedCorners) -> Result<void> {
    auto active = ValidateActive("DGUI canvas filled rectangle");
    if (active.IsErr()) {
        return active;
    }
    DUCT_TRY_ASSIGN(auto flags, NativeRoundedCornerFlags(roundedCorners));
    BoundDrawList(*this)->AddRectFilled(ToImVec2(min), ToImVec2(max), color, rounding, flags);
    return Result<void>::Ok();
}

auto Canvas::AddRectFilledMultiColor(Vec2 min, Vec2 max, Color upperLeft, Color upperRight,
                                     Color lowerRight, Color lowerLeft) -> Result<void> {
    auto rect = ValidateRect(min, max, "DGUI canvas multicolor rectangle");
    if (rect.IsErr()) {
        return rect;
    }
    auto active = ValidateActive("DGUI canvas multicolor rectangle");
    if (active.IsErr()) {
        return active;
    }
    BoundDrawList(*this)->AddRectFilledMultiColor(ToImVec2(min), ToImVec2(max), upperLeft,
                                                  upperRight, lowerRight, lowerLeft);
    return Result<void>::Ok();
}

auto Canvas::AddRect(Vec2 min, Vec2 max, Color color, float rounding, float thickness)
    -> Result<void> {
    auto active = ValidateActive("DGUI canvas rectangle");
    if (active.IsErr()) {
        return active;
    }
    BoundDrawList(*this)->AddRect(ToImVec2(min), ToImVec2(max), color, rounding, 0, thickness);
    return Result<void>::Ok();
}

auto Canvas::AddLine(Vec2 start, Vec2 end, Color color, float thickness) -> Result<void> {
    auto active = ValidateActive("DGUI canvas line");
    if (active.IsErr()) {
        return active;
    }
    BoundDrawList(*this)->AddLine(ToImVec2(start), ToImVec2(end), color, thickness);
    return Result<void>::Ok();
}

auto Canvas::AddCircleFilled(Vec2 center, float radius, Color color, int segments) -> Result<void> {
    auto circle = ValidateCircle(center, radius, segments, "DGUI canvas filled circle");
    if (circle.IsErr()) {
        return circle;
    }
    auto active = ValidateActive("DGUI canvas filled circle");
    if (active.IsErr()) {
        return active;
    }
    BoundDrawList(*this)->AddCircleFilled(ToImVec2(center), radius, color, segments);
    return Result<void>::Ok();
}

auto Canvas::AddCircle(Vec2 center, float radius, Color color, int segments, float thickness)
    -> Result<void> {
    auto circle = ValidateCircle(center, radius, segments, "DGUI canvas circle");
    if (circle.IsErr() || !std::isfinite(thickness) || thickness <= 0.0F) {
        if (circle.IsErr()) {
            return circle;
        }
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DGUI canvas circle requires positive finite thickness",
                                 duct::ErrorSubsystem::Editor);
    }
    auto active = ValidateActive("DGUI canvas circle");
    if (active.IsErr()) {
        return active;
    }
    BoundDrawList(*this)->AddCircle(ToImVec2(center), radius, color, segments, thickness);
    return Result<void>::Ok();
}

auto Canvas::AddEllipseFilled(Vec2 center, Vec2 radius, Color color, float rotation, int segments)
    -> Result<void> {
    auto ellipse = ValidateEllipse(center, radius, rotation, segments);
    if (ellipse.IsErr()) {
        return ellipse;
    }
    auto active = ValidateActive("DGUI canvas filled ellipse");
    if (active.IsErr()) {
        return active;
    }
    BoundDrawList(*this)->AddEllipseFilled(ToImVec2(center), ToImVec2(radius), color, rotation,
                                           segments);
    return Result<void>::Ok();
}

auto Canvas::AddBezierCubic(Vec2 start, Vec2 control1, Vec2 control2, Vec2 end, Color color,
                            float thickness, int segments) -> Result<void> {
    auto bezier = ValidateBezier(start, control1, control2, end, thickness, segments);
    if (bezier.IsErr()) {
        return bezier;
    }
    auto active = ValidateActive("DGUI canvas cubic Bezier");
    if (active.IsErr()) {
        return active;
    }
    BoundDrawList(*this)->AddBezierCubic(ToImVec2(start), ToImVec2(control1), ToImVec2(control2),
                                         ToImVec2(end), color, thickness, segments);
    return Result<void>::Ok();
}

auto Canvas::AddConvexPolygonFilled(std::span<const Vec2> points, Color color) -> Result<void> {
    auto polygon = ValidateConvexPolygon(points);
    if (polygon.IsErr()) {
        return polygon;
    }
    auto active = ValidateActive("DGUI canvas filled convex polygon");
    if (active.IsErr()) {
        return active;
    }

    std::vector<ImVec2> nativePoints;
    nativePoints.reserve(points.size());
    for (const Vec2 point : points) {
        nativePoints.push_back(ToImVec2(point));
    }
    BoundDrawList(*this)->AddConvexPolyFilled(nativePoints.data(),
                                              static_cast<int>(nativePoints.size()), color);
    return Result<void>::Ok();
}

auto Canvas::AddTriangleFilledMultiColor(Vec2 a, Vec2 b, Vec2 c, Color colorA, Color colorB,
                                         Color colorC) -> Result<void> {
    DUCT_TRY(ValidateActive("DGUI canvas multicolor triangle"));
    if (!std::isfinite(a.x) || !std::isfinite(a.y) || !std::isfinite(b.x) || !std::isfinite(b.y) ||
        !std::isfinite(c.x) || !std::isfinite(c.y)) {
        return Result<void>::Err(ErrorCode::InvalidData, "DGUI triangle vertices must be finite",
                                 ErrorSubsystem::Editor);
    }
    auto* draw = BoundDrawList(*this);
    const auto uv = ImGui::GetFontTexUvWhitePixel();
    draw->PrimReserve(3, 3);
    const auto first = draw->_VtxCurrentIdx;
    draw->PrimWriteIdx(static_cast<ImDrawIdx>(first));
    draw->PrimWriteIdx(static_cast<ImDrawIdx>(first + 1));
    draw->PrimWriteIdx(static_cast<ImDrawIdx>(first + 2));
    draw->PrimWriteVtx(ToImVec2(a), uv, colorA);
    draw->PrimWriteVtx(ToImVec2(b), uv, colorB);
    draw->PrimWriteVtx(ToImVec2(c), uv, colorC);
    return Result<void>::Ok();
}

auto Canvas::AddText(const ui_theme::FontBinding& font, Vec2 position, Color color,
                     std::string_view text) -> Result<void> {
    auto active = ValidateActive("DGUI canvas text");
    if (active.IsErr()) {
        return active;
    }
    auto resolved = ResolveFont(font, "DGUI canvas text");
    if (resolved.IsErr()) {
        return Result<void>::Err(std::move(resolved).TakeError());
    }
    position = SnapToFramebufferPixelGrid(position, FramebufferScale());
    BoundDrawList(*this)->AddText(resolved.Unwrap(), font.sizePx, ToImVec2(position), color,
                                  text.data(), text.data() + text.size());
    return Result<void>::Ok();
}

auto Canvas::AddTextClipped(const ui_theme::FontBinding& font, Vec2 position, Color color,
                            std::string_view text, Vec2 clipMin, Vec2 clipMax) -> Result<void> {
    auto active = ValidateActive("DGUI canvas clipped text");
    if (active.IsErr()) {
        return active;
    }
    ImDrawList* drawList = BoundDrawList(*this);
    drawList->PushClipRect(ToImVec2(clipMin), ToImVec2(clipMax), true);
    auto result = AddText(font, position, color, text);
    drawList->PopClipRect();
    return result;
}

auto Canvas::AddImage(ui_runtime::UiTextureHandle texture, Vec2 min, Vec2 max, UvRect uv,
                      Color tint) -> Result<void> {
    auto active = ValidateActive("DGUI canvas image");
    if (active.IsErr()) {
        return active;
    }
    if (!texture.IsValid()) {
        return Result<void>::Err(ErrorCode::InvalidData, "DGUI canvas image texture is invalid",
                                 duct::ErrorSubsystem::Editor);
    }
    BoundDrawList(*this)->AddImage(NativeTexture(texture), ToImVec2(min), ToImVec2(max),
                                   ImVec2{uv.u0, uv.v0}, ImVec2{uv.u1, uv.v1}, tint);
    return Result<void>::Ok();
}

auto Canvas::AddIcon(ui_theme::EditorIconRole role, Vec2 min, Vec2 max, Color tint)
    -> Result<void> {
    auto active = ValidateActive("DGUI canvas icon");
    if (active.IsErr()) {
        return active;
    }
    const ui_runtime::UiDrawContext* ui = detail::ContextAccess::DrawContext(frame_->Context());
    if (ui == nullptr || ui->icons == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData, "DGUI canvas icon registry is unavailable",
                                 duct::ErrorSubsystem::Editor);
    }
    const float framebufferScale = FramebufferScale();
    auto icon = ui->icons->Icon(role, ui->scale.fontRasterScale);
    if (icon.IsErr()) {
        return Result<void>::Err(std::move(icon).TakeError());
    }
    const ui_runtime::IconDesc desc = icon.Unwrap();
    min = SnapToFramebufferPixelGrid(min, framebufferScale);
    max = SnapToFramebufferPixelGrid(max, framebufferScale);
    BoundDrawList(*this)->AddImage(NativeTexture(desc.texture), ToImVec2(min), ToImVec2(max),
                                   ImVec2{desc.uv.u0, desc.uv.v0}, ImVec2{desc.uv.u1, desc.uv.v1},
                                   tint);
    return Result<void>::Ok();
}

auto Canvas::AddImageQuad(ui_runtime::UiTextureHandle texture, Vec2 p0, Vec2 p1, Vec2 p2, Vec2 p3,
                          UvRect uv, Color tint) -> Result<void> {
    auto active = ValidateActive("DGUI canvas image quad");
    if (active.IsErr()) {
        return active;
    }
    if (!texture.IsValid()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DGUI canvas image quad texture is invalid",
                                 duct::ErrorSubsystem::Editor);
    }
    BoundDrawList(*this)->AddImageQuad(NativeTexture(texture), ToImVec2(p0), ToImVec2(p1),
                                       ToImVec2(p2), ToImVec2(p3), ImVec2{uv.u0, uv.v0},
                                       ImVec2{uv.u1, uv.v0}, ImVec2{uv.u1, uv.v1},
                                       ImVec2{uv.u0, uv.v1}, tint);
    return Result<void>::Ok();
}

void Canvas::PushClipRectNative(Vec2 min, Vec2 max, bool intersect) {
    BoundDrawList(*this)->PushClipRect(ToImVec2(min), ToImVec2(max), intersect);
}

auto MeasureText(const ui_theme::FontBinding& font, std::string_view text) -> Result<Vec2> {
    if (ImGui::GetCurrentContext() == nullptr || !detail::HasActiveNativeWindow()) {
        return Result<Vec2>::Err(ErrorCode::InvalidState,
                                 "DGUI text measurement requires an active window",
                                 duct::ErrorSubsystem::Editor);
    }
    return ResolveFont(font, "DGUI text measurement").Map([&](auto resolved) {
        return MeasureNativeText(*resolved, font.sizePx, text);
    });
}

} // namespace duct::dgui
