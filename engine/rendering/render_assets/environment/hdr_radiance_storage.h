#pragma once

#include "engine/core/error/result.h"
#include "engine/core/math/packing.h"
#include "engine/core/math/vec4.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace duct::render_assets {

// Integrate full-range radiance; saturate only when storing the finite RGB result as FP16.
inline auto StoreHdrRadiance(std::byte* destination, math::float4 color) -> Result<void> {
    if (!std::isfinite(color.x) || !std::isfinite(color.y) || !std::isfinite(color.z))
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "HDR convolution produced non-finite radiance",
                                 ErrorSubsystem::Rendering);
    constexpr float kHalfMax = 65504.F;
    const std::array<std::uint16_t, 4> bits{
        math::FloatToHalfBits(std::clamp(color.x, -kHalfMax, kHalfMax)),
        math::FloatToHalfBits(std::clamp(color.y, -kHalfMax, kHalfMax)),
        math::FloatToHalfBits(std::clamp(color.z, -kHalfMax, kHalfMax)), math::FloatToHalfBits(1)};
    std::memcpy(destination, bits.data(), sizeof(bits));
    return Result<void>::Ok();
}

} // namespace duct::render_assets
