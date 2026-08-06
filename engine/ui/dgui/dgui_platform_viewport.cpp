#include "dgui_platform_viewport.h"

#include "engine/core/error/error_code.h"

#include <cmath>

namespace duct::dgui {

auto ValidateDguiPlatformViewportInfo(const DguiPlatformViewportInfo& info) -> Result<void> {
    if (!info.id.IsValid() || !info.windowId.IsValid()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DGUI platform viewport requires valid viewport and WindowId",
                                 ErrorSubsystem::Editor);
    }
    switch (info.kind) {
    case DguiPlatformViewportKind::Primary:
    case DguiPlatformViewportKind::Auxiliary:
        break;
    default:
        return Result<void>::Err(ErrorCode::InvalidData, "DGUI platform viewport kind is invalid",
                                 ErrorSubsystem::Editor);
    }
    if (info.logicalWidth == 0 || info.logicalHeight == 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DGUI platform viewport logical extent must be non-zero",
                                 ErrorSubsystem::Editor);
    }
    if (!std::isfinite(info.dpiScale) || info.dpiScale <= 0.0F) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "DGUI platform viewport DPI scale must be finite and positive",
                                 ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

} // namespace duct::dgui
