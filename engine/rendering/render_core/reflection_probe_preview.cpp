#include "reflection_probe_preview.h"
#include "engine/core/math/epsilon.h"
#include "engine/core/math/vec2.h"
#include <algorithm>
#include <cmath>

namespace duct::render {
auto ReflectionProbePreviewBounds(math::float3 center, const math::float4x4& matrix,
                                  math::float3 camera) -> std::optional<math::float4> {
    constexpr float r = kReflectionProbePreviewRadius;
    if (math::Length(center - camera) < r)
        return {};
    const auto clip = matrix * math::float4{center.x, center.y, center.z, 1};
    const math::float3 w{matrix.m[0][3], matrix.m[1][3], matrix.m[2][3]};
    const float rw = r * math::Length(w);
    if (!math::IsFinite(clip) || clip.w + rw <= 0)
        return {};
    const auto extrema = [&](std::size_t axis, float a) {
        const math::float3 p{matrix.m[0][axis], matrix.m[1][axis], matrix.m[2][axis]};
        const float aa = clip.w * clip.w - rw * rw;
        if (aa <= 0)
            return math::float2{-1, 1}; // The sphere crosses the eye plane.
        const float bb = -2 * a * clip.w + 2 * r * r * math::Dot(p, w);
        const float cc = a * a - r * r * math::Dot(p, p);
        const float root = std::sqrt(std::max(0.0F, bb * bb - 4 * aa * cc));
        return math::float2{(-bb - root) / (2 * aa), (-bb + root) / (2 * aa)};
    };
    const auto x = extrema(0, clip.x), y = extrema(1, clip.y);
    if (x.y < -1 || x.x > 1 || y.y < -1 || y.x > 1)
        return {};
    return math::float4{x.x, y.x, x.y, y.y};
}
} // namespace duct::render
