#include "engine/ui/dgui/dgui_effects.h"

#include "engine/core/error/error_code.h"

#include <cmath>

namespace duct::dgui {

namespace {

[[nodiscard]] auto IsFiniteRect(DguiRect rect) noexcept -> bool {
    return std::isfinite(rect.min.x) && std::isfinite(rect.min.y) && std::isfinite(rect.max.x) &&
           std::isfinite(rect.max.y);
}

} // namespace

auto ValidateDguiBlurRequest(const DguiBlurRequest& request) -> Result<void> {
    if (!IsFiniteRect(request.screenRect) || !std::isfinite(request.radius) ||
        !std::isfinite(request.opacity)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ValidateDguiBlurRequest: values must be finite");
    }
    if (request.screenRect.max.x <= request.screenRect.min.x ||
        request.screenRect.max.y <= request.screenRect.min.y) {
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
