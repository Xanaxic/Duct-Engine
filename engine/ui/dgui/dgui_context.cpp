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

auto DguiContext::RegisterSemanticScope(DguiSemanticScopeKind kind, bool nativeEndRequired,
                                        std::uint8_t variant) const -> Result<std::uint64_t> {
    if (runtime_ == nullptr || hostFrameSerial_ == 0) {
        return Result<std::uint64_t>::Err(ErrorCode::InvalidData,
                                          "DGUI semantic scope requires an active context");
    }
    return runtime_->RegisterSemanticScope(hostFrameSerial_, kind, nativeEndRequired, variant);
}

auto DguiContext::CloseSemanticScope(std::uint64_t scopeId, DguiSemanticScopeKind kind,
                                     bool nativeEndRequired, std::uint8_t variant) const
    -> Result<void> {
    if (runtime_ == nullptr || hostFrameSerial_ == 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DGUI semantic scope close requires an active context");
    }
    return runtime_->CloseSemanticScope(hostFrameSerial_, scopeId, kind, nativeEndRequired,
                                        variant);
}

auto DguiContext::ValidatePopupOpenRequest(std::string_view stableId) const -> Result<void> {
    if (runtime_ == nullptr || hostFrameSerial_ == 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DGUI popup request requires an active context");
    }
    return runtime_->ValidatePopupOpenRequest(hostFrameSerial_, stableId);
}

auto DguiContext::RegisterVisibleModal(std::string_view stableId, std::uint32_t nativeId) const
    -> Result<void> {
    if (runtime_ == nullptr || hostFrameSerial_ == 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DGUI visible modal requires an active context");
    }
    return runtime_->RegisterVisibleModal(hostFrameSerial_, stableId, nativeId);
}

auto DguiContext::CloseActiveModal() const -> Result<void> {
    if (runtime_ == nullptr || hostFrameSerial_ == 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DGUI modal close requires an active context");
    }
    return runtime_->CloseActiveModal(hostFrameSerial_);
}

namespace detail {

auto BuildDguiContext(DguiRuntime& runtime, ui_runtime::UiHostFrameToken hostToken,
                      const ui_runtime::UiDrawContext& ui) -> Result<DguiContext> {
    if (!hostToken.IsValid()) {
        return Result<DguiContext>::Err(ErrorCode::InvalidData,
                                        "DGUI context requires a valid host frame token");
    }
    if (ui.theme == nullptr || ui.theme->Current() == nullptr) {
        return Result<DguiContext>::Err(ErrorCode::InvalidData,
                                        "DGUI context requires resolved theme tokens");
    }
    if (ui.icons == nullptr || !ui.icons->IsInitialized()) {
        return Result<DguiContext>::Err(ErrorCode::InvalidData,
                                        "DGUI context requires an initialized icon registry");
    }
    auto iconAtlas = ui.icons->AtlasInfo();
    if (iconAtlas.IsErr()) {
        return Result<DguiContext>::Err(iconAtlas.GetError(),
                                        "DGUI icon atlas: " + std::string(iconAtlas.GetMessage()));
    }
    if (ui.texturePolicy == nullptr) {
        return Result<DguiContext>::Err(ErrorCode::InvalidData,
                                        "DGUI context requires a texture policy");
    }
    auto iconPolicy = ui.texturePolicy->Role(ui_runtime::UiTextureRole::IconAtlas);
    if (iconPolicy.IsErr()) {
        return Result<DguiContext>::Err(iconPolicy.GetError(),
                                        "DGUI icon texture policy: " +
                                            std::string(iconPolicy.GetMessage()));
    }
    if (iconPolicy.Unwrap().required &&
        iconPolicy.Unwrap().availableSlots < iconPolicy.Unwrap().reservedSlots) {
        return Result<DguiContext>::Err(ErrorCode::InvalidData,
                                        "DGUI required icon atlas is unavailable");
    }
    auto style = ResolveDguiStyle(*ui.theme);
    if (style.IsErr()) {
        return Result<DguiContext>::Err(style.GetError(), std::string(style.GetMessage()));
    }

    DguiContext context;
    context.runtime_ = &runtime;
    context.ui_ = ui;
    context.style_ = style.Unwrap();
    context.hostFrameSerial_ = hostToken.Serial();
    return Result<DguiContext>::Ok(context);
}

} // namespace detail
} // namespace duct::dgui
