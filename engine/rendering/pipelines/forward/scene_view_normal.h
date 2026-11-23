#pragma once

#include "engine/core/math/vec2.h"
#include "engine/core/math/vec3.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <optional>

namespace duct::render_pipeline_forward {

// Decode the exact RGBA8 bytes returned by an unfiltered SceneViewNormal texel read.
[[nodiscard]] inline auto DecodeSceneViewNormal(const std::array<std::uint8_t, 4>& bytes) noexcept
    -> std::optional<math::float3> {
    if (bytes[3] != 255)
        return std::nullopt;
    const auto x = bytes[0] | ((bytes[2] & 15) << 8);
    const auto y = bytes[1] | ((bytes[2] >> 4) << 8);
    const math::float2 o{2.0F * static_cast<float>(x) / 4095.0F - 1.0F,
                         2.0F * static_cast<float>(y) / 4095.0F - 1.0F};
    const auto z = 1.0F - std::abs(o.x) - std::abs(o.y);
    const auto t = (std::max)(-z, 0.0F);
    return math::Normalize(
        math::float3{o.x - (o.x < 0.0F ? -t : t), o.y - (o.y < 0.0F ? -t : t), z});
}

} // namespace duct::render_pipeline_forward
