#include "engine/ui/dgui/internal/dgui_context_internal.h"

#include "engine/core/error/error_code.h"
#include "engine/ui/dgui/dgui_controls.h"
#include "engine/ui/dgui/dgui_frame.h"
#include "engine/ui/ui_runtime/ui_icon_registry.h"
#include "engine/ui/ui_runtime/ui_texture_policy.h"

#include <string>

namespace duct::dgui {

auto DguiContext::IsActive() const noexcept -> bool {
    return runtime_ != nullptr && runtime_->IsFrameActive(hostFrameSerial_);
}

auto DguiContext::ResolveColor(ui_theme::UiColorRole role) const -> Result<DguiColor> {
    if (!IsActive() || ui_.theme == nullptr) {
        return Result<DguiColor>::Err(ErrorCode::InvalidState,
                                      "DGUI color resolution requires an active theme",
                                      duct::ErrorSubsystem::Editor);
    }
    auto color = ui_theme::TryColor(*ui_.theme, role);
    if (color.IsErr()) {
        return duct::PropagateError(std::move(color).TakeError(), "DGUI color resolution");
    }
    return Result<DguiColor>::Ok(PackColor(color.Unwrap()));
}

auto DguiContext::ResolveFont(ui_theme::UiFontRole role) const -> Result<ui_theme::UiFontBinding> {
    if (!IsActive() || ui_.theme == nullptr) {
        return Result<ui_theme::UiFontBinding>::Err(ErrorCode::InvalidState,
                                                    "DGUI font resolution requires an active theme",
                                                    duct::ErrorSubsystem::Editor);
    }
    auto font = ui_theme::TryFont(*ui_.theme, role);
    if (font.IsErr()) {
        return duct::PropagateError(std::move(font).TakeError(), "DGUI font resolution");
    }
    return font;
}

auto DguiContext::ResolveMetric(ui_theme::UiMetricRole role) const -> Result<float> {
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

auto DguiContext::ValidateIconRole(ui_theme::EditorIconRole role) const -> Result<void> {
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

auto DguiContext::LayoutScale() const -> Result<ui_runtime::UiLayoutScale> {
    if (!IsActive()) {
        return Result<ui_runtime::UiLayoutScale>::Err(
            ErrorCode::InvalidState, "DGUI layout scale requires an active context",
            duct::ErrorSubsystem::Editor);
    }
    return ui_runtime::ResolveUiLayoutScale(ui_.scale);
}

auto DguiContext::RegisterSemanticScope(DguiSemanticScopeKind kind, bool nativeEndRequired,
                                        std::uint8_t variant, void* nativeTarget) const
    -> Result<std::uint64_t> {
    if (runtime_ == nullptr || hostFrameSerial_ == 0) {
        return Result<std::uint64_t>::Err(ErrorCode::InvalidData,
                                          "DGUI semantic scope requires an active context",
                                          duct::ErrorSubsystem::Editor);
    }
    return runtime_->RegisterSemanticScope(hostFrameSerial_, kind, nativeEndRequired, variant,
                                           nativeTarget);
}

auto DguiContext::CloseSemanticScope(std::uint64_t scopeId, DguiSemanticScopeKind kind,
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

auto DguiContext::ValidatePopupOpenRequest(std::string_view stableId) const -> Result<void> {
    if (runtime_ == nullptr || hostFrameSerial_ == 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DGUI popup request requires an active context",
                                 duct::ErrorSubsystem::Editor);
    }
    return runtime_->ValidatePopupOpenRequest(hostFrameSerial_, stableId);
}

auto DguiContext::RegisterVisibleModal(std::string_view stableId, std::uint32_t nativeId) const
    -> Result<void> {
    if (runtime_ == nullptr || hostFrameSerial_ == 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DGUI visible modal requires an active context",
                                 duct::ErrorSubsystem::Editor);
    }
    return runtime_->RegisterVisibleModal(hostFrameSerial_, stableId, nativeId);
}

auto DguiContext::CloseActiveModal() const -> Result<void> {
    if (runtime_ == nullptr || hostFrameSerial_ == 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DGUI modal close requires an active context",
                                 duct::ErrorSubsystem::Editor);
    }
    return runtime_->CloseActiveModal(hostFrameSerial_);
}

auto DguiContext::RecordSemanticTarget(std::string_view id, DguiSemanticTargetKind kind,
                                       DguiRect logicalRect) const -> Result<void> {
    if (runtime_ == nullptr || hostFrameSerial_ == 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DGUI semantic target requires an active context",
                                 duct::ErrorSubsystem::Editor);
    }
    return runtime_->RecordSemanticTarget(hostFrameSerial_, id, kind, logicalRect);
}

namespace detail {

auto DguiContextAccess::DrawContext(const DguiContext& context) noexcept
    -> const ui_runtime::UiDrawContext* {
    return context.IsActive() ? &context.ui_ : nullptr;
}

auto BuildDguiContext(DguiRuntime& runtime, ui_runtime::UiHostFrameToken hostToken,
                      const ui_runtime::UiDrawContext& ui) -> Result<DguiContext> {
    if (!hostToken.IsValid()) {
        return Result<DguiContext>::Err(ErrorCode::InvalidData,
                                        "DGUI context requires a valid host frame token",
                                        duct::ErrorSubsystem::Editor);
    }
    auto scaleValidation = ui_runtime::ValidateUiScaleEnvironment(ui.scale);
    if (scaleValidation.IsErr()) {
        auto scaleError = std::move(scaleValidation).TakeError();
        auto contextualError = duct::Error(scaleError.Code(),
                                           std::string{"DGUI context/frame scale environment: "} +
                                               std::string{scaleError.Message()},
                                           scaleError.Subsystem());
        return Result<DguiContext>::Err(
            std::move(contextualError).WithRelated(std::move(scaleError)));
    }
    if (ui.theme == nullptr || ui.theme->Current() == nullptr) {
        return Result<DguiContext>::Err(ErrorCode::InvalidData,
                                        "DGUI context requires resolved theme tokens",
                                        duct::ErrorSubsystem::Editor);
    }
    if (ui.icons == nullptr) {
        return Result<DguiContext>::Err(ErrorCode::InvalidData,
                                        "DGUI context requires an icon registry",
                                        duct::ErrorSubsystem::Editor);
    }
    if (!ui.icons->IsInitialized()) {
        return Result<DguiContext>::Err(ErrorCode::NotInitialized,
                                        "DGUI context requires an initialized icon registry",
                                        duct::ErrorSubsystem::Editor);
    }
    auto iconAtlas = ui.icons->AtlasInfo();
    if (iconAtlas.IsErr()) {
        return duct::PropagateError(std::move(iconAtlas).TakeError(), "DGUI icon atlas");
    }
    if (ui.texturePolicy == nullptr) {
        return Result<DguiContext>::Err(ErrorCode::InvalidData,
                                        "DGUI context requires a texture policy",
                                        duct::ErrorSubsystem::Editor);
    }
    auto iconPolicy = ui.texturePolicy->Role(ui_runtime::UiTextureRole::IconAtlas);
    if (iconPolicy.IsErr()) {
        return duct::PropagateError(std::move(iconPolicy).TakeError(), "DGUI icon texture policy");
    }
    if (iconPolicy.Unwrap().required &&
        iconPolicy.Unwrap().availableSlots < iconPolicy.Unwrap().reservedSlots) {
        return Result<DguiContext>::Err(ErrorCode::InvalidData,
                                        "DGUI required icon atlas is unavailable",
                                        duct::ErrorSubsystem::Editor);
    }
    auto style = ResolveDguiStyle(*ui.theme);
    if (style.IsErr()) {
        return Result<DguiContext>::Err(std::move(style).TakeError());
    }

    DguiContext context;
    context.runtime_ = &runtime;
    context.ui_ = ui;
    context.style_ = style.Unwrap();
    context.hostFrameSerial_ = hostToken.Serial();
    context.runtimeGeneration_ = runtime.generation_;
    return Result<DguiContext>::Ok(context);
}

} // namespace detail
} // namespace duct::dgui
