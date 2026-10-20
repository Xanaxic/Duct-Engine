#pragma once
#include "engine/core/math/mat4.h"
#include "engine/core/math/vec3.h"
#include "engine/core/math/vec4.h"
#include <optional>

namespace duct::render {
inline constexpr float kReflectionProbePreviewRadius = 0.25F;
// Conservative logical-NDC bounds of the sphere. A null result is outside the view or
// contains the camera. Works for perspective and orthographic view-projection matrices.
[[nodiscard]] auto ReflectionProbePreviewBounds(math::float3 center,
                                                const math::float4x4& viewProjection,
                                                math::float3 cameraPosition)
    -> std::optional<math::float4>;
} // namespace duct::render
