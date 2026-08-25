#include "engine/ui/dgui/internal/dgui_context_internal.h"

#include "engine/core/error/error_code.h"
#include "engine/ui/dgui/dgui_frame.h"
#include "engine/ui/ui_runtime/ui_icon_registry.h"
#include "engine/ui/ui_runtime/ui_texture_policy.h"

#include <string>

namespace duct::dgui {

auto DguiContext::IsActive() const noexcept -> bool {
    return runtime_ != nullptr && runtime_->IsFrameActive(hostFrameSerial_);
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
                                        std::uint8_t variant) const -> Result<std::uint64_t> {
    if (runtime_ == nullptr || hostFrameSerial_ == 0) {
        return Result<std::uint64_t>::Err(ErrorCode::InvalidData,
                                          "DGUI semantic scope requires an active context",
                                          duct::ErrorSubsystem::Editor);
    }
    return runtime_->RegisterSemanticScope(hostFrameSerial_, kind, nativeEndRequired, variant);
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

auto BuildDguiContext(DguiRuntime& runtime, ui_runtime::UiHostFrameToken hostToken,
                      const ui_runtime::UiDrawContext& ui) -> Result<DguiContext> {
    if (!hostToken.IsValid()) {
        return Result<DguiContext>::Err(ErrorCode::InvalidData,
                                        "DGUI context requires a valid host frame token",
                                        duct::ErrorSubsystem::Editor);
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
