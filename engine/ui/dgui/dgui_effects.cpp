#include "engine/ui/dgui/dgui_effects.h"

#include "engine/core/error/error_code.h"

#include <cmath>
#include <cstddef>
#include <string>

namespace duct::dgui {

namespace {

inline constexpr int kMaxCheapShadowLayers = 4;
constexpr const char* kBlurDisabledReason = "blur disabled by resolved quality";
constexpr const char* kBlurOffscreenUnavailableReason = "offscreen pass budget unavailable";

[[nodiscard]] auto IsFiniteRect(DguiRect rect) noexcept -> bool {
    return std::isfinite(rect.min.x) && std::isfinite(rect.min.y) && std::isfinite(rect.max.x) &&
           std::isfinite(rect.max.y);
}

[[nodiscard]] auto IsNonEmptyRect(DguiRect rect) noexcept -> bool {
    return rect.max.x > rect.min.x && rect.max.y > rect.min.y;
}

[[nodiscard]] auto IsStrokeRoleValid(DguiStrokeRole role) noexcept -> bool {
    return static_cast<std::size_t>(role) < kDguiStrokeRoleCount;
}

[[nodiscard]] auto IsSurfaceRoleValid(DguiSurfaceRole role) noexcept -> bool {
    return static_cast<std::size_t>(role) < kDguiSurfaceRoleCount;
}

[[nodiscard]] auto IsTextRoleValid(DguiTextRole role) noexcept -> bool {
    return static_cast<std::size_t>(role) < kDguiTextRoleCount;
}

[[nodiscard]] auto IsVisualTierValid(DguiVisualTier tier) noexcept -> bool {
    switch (tier) {
    case DguiVisualTier::Basic:
    case DguiVisualTier::Refined:
    case DguiVisualTier::Product:
    case DguiVisualTier::Cinematic:
        return true;
    }
    return false;
}

} // namespace

auto DguiEffectsFrame::Begin(const DguiEffectsFrameDesc& desc) -> Result<void> {
    if (!IsVisualTierValid(desc.quality.activeTier)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DguiEffectsFrame: active tier is out of range");
    }
    if (desc.maxOffscreenPasses < 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DguiEffectsFrame: maxOffscreenPasses must be non-negative");
    }

    quality_ = desc.quality;
    blurRequest_ = DguiBlurRequest{};
    blurReason_ = nullptr;
    maxOffscreenPasses_ = desc.maxOffscreenPasses;
    begun_ = true;
    blurRequested_ = false;
    blurAccepted_ = false;
    return Result<void>::Ok();
}

auto DguiEffectsFrame::RequestBlur(const DguiBlurRequest& request)
    -> Result<DguiBlurRequestResult> {
    if (!begun_) {
        return Result<DguiBlurRequestResult>::Err(ErrorCode::InvalidData,
                                                  "DguiEffectsFrame: Begin must be called first");
    }
    auto valid = ValidateDguiBlurRequest(request);
    if (valid.IsErr()) {
        return Result<DguiBlurRequestResult>::Err(valid.GetError(),
                                                  std::string(valid.GetMessage()));
    }
    if (blurRequested_) {
        return Result<DguiBlurRequestResult>::Err(
            ErrorCode::InvalidData, "DguiEffectsFrame: only one blur request is allowed per frame");
    }

    blurRequested_ = true;
    if (!quality_.blur) {
        blurReason_ = kBlurDisabledReason;
        return Result<DguiBlurRequestResult>::Ok(DguiBlurRequestResult{
            .accepted = false,
            .offscreenPasses = 0,
            .reason = blurReason_,
        });
    }
    if (maxOffscreenPasses_ <= 0) {
        blurReason_ = kBlurOffscreenUnavailableReason;
        return Result<DguiBlurRequestResult>::Ok(DguiBlurRequestResult{
            .accepted = false,
            .offscreenPasses = 0,
            .reason = blurReason_,
        });
    }

    blurRequest_ = request;
    blurReason_ = nullptr;
    blurAccepted_ = true;
    return Result<DguiBlurRequestResult>::Ok(DguiBlurRequestResult{
        .accepted = true,
        .offscreenPasses = 1,
        .reason = nullptr,
    });
}

auto DguiEffectsFrame::BlurRequest() const -> Result<DguiBlurRequest> {
    if (!begun_) {
        return Result<DguiBlurRequest>::Err(ErrorCode::InvalidData,
                                            "DguiEffectsFrame: Begin must be called first");
    }
    if (!blurAccepted_) {
        return Result<DguiBlurRequest>::Err(ErrorCode::InvalidData,
                                            "DguiEffectsFrame: blur request is unavailable");
    }
    return Result<DguiBlurRequest>::Ok(blurRequest_);
}

auto DguiEffectsFrame::Stats() const noexcept -> DguiEffectsFrameStats {
    return DguiEffectsFrameStats{
        .blurRequested = blurRequested_,
        .blurAccepted = blurAccepted_,
        .offscreenPasses = blurAccepted_ ? 1 : 0,
        .blurReason = blurReason_,
    };
}

auto ValidateDguiCheapShadowDesc(const DguiCheapShadowDesc& desc) -> Result<void> {
    if (!IsFiniteRect(desc.screenRect) || !std::isfinite(desc.offset.x) ||
        !std::isfinite(desc.offset.y) || !std::isfinite(desc.radius) ||
        !std::isfinite(desc.spread) || !std::isfinite(desc.opacity)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ValidateDguiCheapShadowDesc: values must be finite");
    }
    if (!IsNonEmptyRect(desc.screenRect)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ValidateDguiCheapShadowDesc: screen rect must be non-empty");
    }
    if (!IsStrokeRoleValid(desc.color)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ValidateDguiCheapShadowDesc: stroke role out of range");
    }
    if (desc.radius < 0.0F) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ValidateDguiCheapShadowDesc: radius must be non-negative");
    }
    if (desc.spread <= 0.0F) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ValidateDguiCheapShadowDesc: spread must be positive");
    }
    if (desc.opacity < 0.0F || desc.opacity > 1.0F) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ValidateDguiCheapShadowDesc: opacity must be in [0, 1]");
    }
    if (desc.layers <= 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ValidateDguiCheapShadowDesc: layers must be positive");
    }
    if (desc.layers > kMaxCheapShadowLayers) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ValidateDguiCheapShadowDesc: layers exceed cheap shadow budget");
    }
    return Result<void>::Ok();
}

auto ValidateDguiGradientSurfaceDesc(const DguiGradientSurfaceDesc& desc) -> Result<void> {
    if (!IsFiniteRect(desc.screenRect)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ValidateDguiGradientSurfaceDesc: values must be finite");
    }
    if (!IsNonEmptyRect(desc.screenRect)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ValidateDguiGradientSurfaceDesc: screen rect must be non-empty");
    }
    if (!IsSurfaceRoleValid(desc.top) || !IsSurfaceRoleValid(desc.bottom)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ValidateDguiGradientSurfaceDesc: surface role out of range");
    }
    return Result<void>::Ok();
}

auto ValidateDguiTextureShadowDesc(const DguiTextureShadowDesc& desc) -> Result<void> {
    if (!IsFiniteRect(desc.screenRect) || !std::isfinite(desc.offset.x) ||
        !std::isfinite(desc.offset.y) || !std::isfinite(desc.spread) ||
        !std::isfinite(desc.opacity)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ValidateDguiTextureShadowDesc: values must be finite");
    }
    if (!IsNonEmptyRect(desc.screenRect)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ValidateDguiTextureShadowDesc: screen rect must be non-empty");
    }
    if (!IsTextRoleValid(desc.tint)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ValidateDguiTextureShadowDesc: tint role out of range");
    }
    if (desc.spread <= 0.0F) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ValidateDguiTextureShadowDesc: spread must be positive");
    }
    if (desc.opacity < 0.0F || desc.opacity > 1.0F) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ValidateDguiTextureShadowDesc: opacity must be in [0, 1]");
    }
    return Result<void>::Ok();
}

auto ValidateDguiNoiseOverlayDesc(const DguiNoiseOverlayDesc& desc) -> Result<void> {
    if (!IsFiniteRect(desc.screenRect) || !std::isfinite(desc.opacity)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ValidateDguiNoiseOverlayDesc: values must be finite");
    }
    if (!IsNonEmptyRect(desc.screenRect)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ValidateDguiNoiseOverlayDesc: screen rect must be non-empty");
    }
    if (!IsTextRoleValid(desc.tint)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ValidateDguiNoiseOverlayDesc: tint role out of range");
    }
    if (desc.opacity < 0.0F || desc.opacity > 1.0F) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ValidateDguiNoiseOverlayDesc: opacity must be in [0, 1]");
    }
    return Result<void>::Ok();
}

auto ValidateDguiBlurRequest(const DguiBlurRequest& request) -> Result<void> {
    if (!IsFiniteRect(request.screenRect) || !std::isfinite(request.radius) ||
        !std::isfinite(request.opacity)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ValidateDguiBlurRequest: values must be finite");
    }
    if (!IsNonEmptyRect(request.screenRect)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ValidateDguiBlurRequest: screen rect must be non-empty");
    }
    if (request.radius <= 0.0F) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ValidateDguiBlurRequest: radius must be positive");
    }
    if (request.opacity < 0.0F || request.opacity > 1.0F) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ValidateDguiBlurRequest: opacity must be in [0, 1]");
    }
    return Result<void>::Ok();
}

} // namespace duct::dgui
