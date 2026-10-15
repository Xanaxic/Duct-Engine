#include "engine/ui/dgui/internal/dgui_context_internal.h"

#include "engine/core/error/error_code.h"
#include "engine/ui/dgui/dgui_controls.h"
#include "engine/ui/dgui/dgui_frame.h"
#include "engine/ui/ui_runtime/ui_icon_registry.h"
#include "engine/ui/ui_runtime/ui_texture_policy.h"

#include <string>

namespace duct::dgui {

auto Context::IsActive() const noexcept -> bool {
    return runtime_ != nullptr && runtime_->IsFrameActive(hostFrameSerial_);
}

auto Context::ResolveColor(ui_theme::ColorRole role) const -> Result<Color> {
    if (!IsActive() || ui_.theme == nullptr) {
        return Result<Color>::Err(ErrorCode::InvalidState,
                                  "DGUI color resolution requires an active theme",
                                  duct::ErrorSubsystem::Editor);
    }
    auto color = ui_theme::TryColor(*ui_.theme, role);
    if (color.IsErr()) {
        return duct::PropagateError(std::move(color).TakeError(), "DGUI color resolution");
    }
    return Result<Color>::Ok(PackColor(color.Unwrap()));
}

auto Context::ResolveFont(ui_theme::FontRole role) const -> Result<ui_theme::FontBinding> {
    if (!IsActive() || ui_.theme == nullptr) {
        return Result<ui_theme::FontBinding>::Err(ErrorCode::InvalidState,
                                                  "DGUI font resolution requires an active theme",
                                                  duct::ErrorSubsystem::Editor);
    }
    auto font = ui_theme::TryFont(*ui_.theme, role);
    if (font.IsErr()) {
        return duct::PropagateError(std::move(font).TakeError(), "DGUI font resolution");
    }
    return font;
}

auto Context::ResolveMetric(ui_theme::MetricRole role) const -> Result<float> {
    if (!IsActive() || ui_.theme == nullptr) {
        return Result<float>::Err(ErrorCode::InvalidState,
                                  "DGUI metric resolution requires an active theme",
                                  duct::ErrorSubsystem::Editor);
    }
    auto metric = ui_theme::TryMetric(*ui_.theme, role);
    if (metric.IsErr()) {
        return duct::PropagateError(std::move(metric).TakeError(), "DGUI metric resolution");
    }
    return metric;
}

auto Context::ValidateIconRole(ui_theme::EditorIconRole role) const -> Result<void> {
    if (!IsActive() || ui_.icons == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidState,
                                 "DGUI icon validation requires an active icon registry",
                                 duct::ErrorSubsystem::Editor);
    }
    auto icon = ui_.icons->Icon(role, ui_.scale.fontRasterScale);
    if (icon.IsErr()) {
        return duct::PropagateError(std::move(icon).TakeError(), "DGUI icon validation");
    }
    return Result<void>::Ok();
}

auto Context::LayoutScale() const -> Result<ui_runtime::LayoutScale> {
    if (!IsActive()) {
        return Result<ui_runtime::LayoutScale>::Err(ErrorCode::InvalidState,
                                                    "DGUI layout scale requires an active context",
                                                    duct::ErrorSubsystem::Editor);
    }
    return ui_runtime::ResolveLayoutScale(ui_.scale);
}

auto Context::RegisterSemanticScope(SemanticScopeKind kind, bool nativeEndRequired,
                                    std::uint8_t variant, void* nativeTarget, Rect clipRect) const
    -> Result<std::uint64_t> {
    if (runtime_ == nullptr || hostFrameSerial_ == 0) {
        return Result<std::uint64_t>::Err(ErrorCode::InvalidData,
                                          "DGUI semantic scope requires an active context",
                                          duct::ErrorSubsystem::Editor);
    }
    return runtime_->RegisterSemanticScope(hostFrameSerial_, kind, nativeEndRequired, variant,
                                           nativeTarget, clipRect);
}

auto Context::ClipHitRect(void* nativeTarget, Rect rect) const noexcept -> Rect {
    return runtime_->ClipHitRect(nativeTarget, rect);
}

auto Context::CloseSemanticScope(std::uint64_t scopeId, SemanticScopeKind kind,
                                 bool nativeEndRequired, std::uint8_t variant) const
    -> Result<void> {
    if (runtime_ == nullptr || hostFrameSerial_ == 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DGUI semantic scope close requires an active context",
                                 duct::ErrorSubsystem::Editor);
    }
    return runtime_->CloseSemanticScope(hostFrameSerial_, scopeId, kind, nativeEndRequired,
                                        variant);
}

auto Context::ValidatePopupOpenRequest(std::string_view stableId) const -> Result<void> {
    if (runtime_ == nullptr || hostFrameSerial_ == 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DGUI popup request requires an active context",
                                 duct::ErrorSubsystem::Editor);
    }
    return runtime_->ValidatePopupOpenRequest(hostFrameSerial_, stableId);
}

auto Context::RegisterVisibleModal(std::string_view stableId, std::uint32_t nativeId) const
    -> Result<void> {
    if (runtime_ == nullptr || hostFrameSerial_ == 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DGUI visible modal requires an active context",
                                 duct::ErrorSubsystem::Editor);
    }
    return runtime_->RegisterVisibleModal(hostFrameSerial_, stableId, nativeId);
}

auto Context::CloseActiveModal() const -> Result<void> {
    if (runtime_ == nullptr || hostFrameSerial_ == 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DGUI modal close requires an active context",
                                 duct::ErrorSubsystem::Editor);
    }
    return runtime_->CloseActiveModal(hostFrameSerial_);
}

auto Context::RecordSemanticTarget(std::string_view id, SemanticTargetKind kind,
                                   Rect logicalRect) const -> Result<void> {
    if (runtime_ == nullptr || hostFrameSerial_ == 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DGUI semantic target requires an active context",
                                 duct::ErrorSubsystem::Editor);
    }
    return runtime_->RecordSemanticTarget(hostFrameSerial_, id, kind, logicalRect);
}

namespace detail {

auto ContextAccess::DrawContext(const Context& context) noexcept
    -> const ui_runtime::UiDrawContext* {
    return context.IsActive() ? &context.ui_ : nullptr;
}

void ContextAccess::RecordScopeCleanupFailure(const Context& context,
                                              Result<void> failure) noexcept {
    if (context.runtime_ == nullptr) {
        return;
    }
    context.runtime_->RecordScopeCleanupFailure(std::move(failure));
}

void ContextAccess::RecordScopeCleanupFailure(Frame& frame, Result<void> failure) noexcept {
    if (frame.runtime_ == nullptr) {
        return;
    }
    frame.runtime_->RecordScopeCleanupFailure(std::move(failure));
}

auto BuildContext(Runtime& runtime, ui_runtime::HostFrameToken hostToken,
                  const ui_runtime::UiDrawContext& ui) -> Result<Context> {
    if (!hostToken.IsValid()) {
        return Result<Context>::Err(ErrorCode::InvalidData,
                                    "DGUI context requires a valid host frame token",
                                    duct::ErrorSubsystem::Editor);
    }
    auto scaleValidation = ui_runtime::ValidateScaleEnvironment(ui.scale);
    if (scaleValidation.IsErr()) {
        auto scaleError = std::move(scaleValidation).TakeError();
        auto contextualError = duct::Error(scaleError.Code(),
                                           std::string{"DGUI context/frame scale environment: "} +
                                               std::string{scaleError.Message()},
                                           scaleError.Subsystem());
        return Result<Context>::Err(std::move(contextualError).WithRelated(std::move(scaleError)));
    }
    if (ui.theme == nullptr || ui.theme->Current() == nullptr) {
        return Result<Context>::Err(ErrorCode::InvalidData,
                                    "DGUI context requires resolved theme tokens",
                                    duct::ErrorSubsystem::Editor);
    }
    if (ui.icons == nullptr) {
        return Result<Context>::Err(ErrorCode::InvalidData,
                                    "DGUI context requires an icon registry",
                                    duct::ErrorSubsystem::Editor);
    }
    if (!ui.icons->IsInitialized()) {
        return Result<Context>::Err(ErrorCode::NotInitialized,
                                    "DGUI context requires an initialized icon registry",
                                    duct::ErrorSubsystem::Editor);
    }
    auto iconAtlas = ui.icons->AtlasInfo();
    if (iconAtlas.IsErr()) {
        return duct::PropagateError(std::move(iconAtlas).TakeError(), "DGUI icon atlas");
    }
    if (ui.texturePolicy == nullptr) {
        return Result<Context>::Err(ErrorCode::InvalidData,
                                    "DGUI context requires a texture policy",
                                    duct::ErrorSubsystem::Editor);
    }
    auto iconPolicy = ui.texturePolicy->Role(ui_runtime::TextureRole::IconAtlas);
    if (iconPolicy.IsErr()) {
        return duct::PropagateError(std::move(iconPolicy).TakeError(), "DGUI icon texture policy");
    }
    if (iconPolicy.Unwrap().required &&
        iconPolicy.Unwrap().availableSlots < iconPolicy.Unwrap().reservedSlots) {
        return Result<Context>::Err(ErrorCode::InvalidData,
                                    "DGUI required icon atlas is unavailable",
                                    duct::ErrorSubsystem::Editor);
    }
    auto style = ResolveStyle(*ui.theme);
    if (style.IsErr()) {
        return Result<Context>::Err(std::move(style).TakeError());
    }

    Context context;
    context.runtime_ = &runtime;
    context.ui_ = ui;
    context.style_ = style.Unwrap();
    context.hostFrameSerial_ = hostToken.Serial();
    context.runtimeGeneration_ = runtime.generation_;
    return Result<Context>::Ok(context);
}

} // namespace detail
} // namespace duct::dgui
