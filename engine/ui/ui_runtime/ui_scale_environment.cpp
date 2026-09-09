#include "engine/ui/ui_runtime/ui_scale_environment.h"

#include "engine/core/error/error_code.h"

#include <cmath>
#include <utility>

namespace duct::ui_runtime {

namespace {

constexpr float kMaximumScale = 8.0F;
constexpr float kScaleConsistencyEpsilon = 0.0001F;

[[nodiscard]] auto IsValidScale(float value) noexcept -> bool {
    return std::isfinite(value) && value > 0.0F && value <= kMaximumScale;
}

} // namespace

auto MakeScaleEnvironment(float framebufferScale, float userScale) -> Result<ScaleEnvironment> {
    if (!IsValidScale(framebufferScale) || !IsValidScale(userScale)) {
        return Result<ScaleEnvironment>::Err(
            ErrorCode::InvalidData,
            "UI scale environment requires framebuffer and user scales in (0,8]",
            ErrorSubsystem::Editor);
    }
    const float fontRasterScale = framebufferScale * userScale;
    if (!IsValidScale(fontRasterScale)) {
        return Result<ScaleEnvironment>::Err(ErrorCode::InvalidData,
                                               "UI font raster scale resolves outside (0,8]",
                                               ErrorSubsystem::Editor);
    }
    return Result<ScaleEnvironment>::Ok(ScaleEnvironment{
        .framebufferScale = framebufferScale,
        .userScale = userScale,
        .fontRasterScale = fontRasterScale,
    });
}

auto ValidateScaleEnvironment(const ScaleEnvironment& environment) -> Result<void> {
    if (!IsValidScale(environment.framebufferScale) || !IsValidScale(environment.userScale) ||
        !IsValidScale(environment.fontRasterScale)) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "UI scale environment contains a value outside (0,8]",
                                 ErrorSubsystem::Editor);
    }
    const float expected = environment.framebufferScale * environment.userScale;
    if (!std::isfinite(expected) ||
        std::abs(expected - environment.fontRasterScale) > kScaleConsistencyEpsilon) {
        return Result<void>::Err(
            ErrorCode::InvalidData,
            "UI scale environment font raster scale is inconsistent with its inputs",
            ErrorSubsystem::Editor);
    }
    return Result<void>::Ok();
}

auto ResolveLayoutScale(const ScaleEnvironment& environment) -> Result<LayoutScale> {
    auto validation = ValidateScaleEnvironment(environment);
    if (validation.IsErr()) {
        return Result<LayoutScale>::Err(std::move(validation).TakeError());
    }
    return Result<LayoutScale>::Ok(LayoutScale{environment.userScale});
}

auto ResolveLayoutScale(UserScale scale) -> Result<LayoutScale> {
    auto multiplier = ResolveUserScaleMultiplier(scale);
    if (multiplier.IsErr()) {
        return Result<LayoutScale>::Err(std::move(multiplier).TakeError());
    }
    return Result<LayoutScale>::Ok(LayoutScale{multiplier.Unwrap()});
}

} // namespace duct::ui_runtime
