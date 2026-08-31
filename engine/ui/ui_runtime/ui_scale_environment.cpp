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

auto MakeUiScaleEnvironment(float framebufferScale, float userScale) -> Result<UiScaleEnvironment> {
    if (!IsValidScale(framebufferScale) || !IsValidScale(userScale)) {
        return Result<UiScaleEnvironment>::Err(
            ErrorCode::InvalidData,
            "UI scale environment requires framebuffer and user scales in (0,8]",
            ErrorSubsystem::Editor);
    }
    const float fontRasterScale = framebufferScale * userScale;
    if (!IsValidScale(fontRasterScale)) {
        return Result<UiScaleEnvironment>::Err(ErrorCode::InvalidData,
                                               "UI font raster scale resolves outside (0,8]",
                                               ErrorSubsystem::Editor);
    }
    return Result<UiScaleEnvironment>::Ok(UiScaleEnvironment{
        .framebufferScale = framebufferScale,
        .userScale = userScale,
        .fontRasterScale = fontRasterScale,
    });
}

auto ValidateUiScaleEnvironment(const UiScaleEnvironment& environment) -> Result<void> {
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

auto ResolveUiLayoutScale(const UiScaleEnvironment& environment) -> Result<UiLayoutScale> {
    auto validation = ValidateUiScaleEnvironment(environment);
    if (validation.IsErr()) {
        return Result<UiLayoutScale>::Err(std::move(validation).TakeError());
    }
    return Result<UiLayoutScale>::Ok(UiLayoutScale{environment.userScale});
}

auto ResolveUiLayoutScale(UiUserScale scale) -> Result<UiLayoutScale> {
    auto multiplier = ResolveUiUserScaleMultiplier(scale);
    if (multiplier.IsErr()) {
        return Result<UiLayoutScale>::Err(std::move(multiplier).TakeError());
    }
    return Result<UiLayoutScale>::Ok(UiLayoutScale{multiplier.Unwrap()});
}

} // namespace duct::ui_runtime
