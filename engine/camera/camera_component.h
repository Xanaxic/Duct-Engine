#pragma once

#include "engine/core/math/constants.h"

#include <cstdint>

namespace duct::camera {

enum class ProjectionType : std::uint8_t {
    Perspective,
    Orthographic,
};

struct CameraComponent {
    ProjectionType projection = ProjectionType::Perspective;
    float fovY = duct::math::kPi / 4.0f;
    float nearPlane = 0.1f;
    float farPlane = 1000.0f;
    float orthoSize = 10.0f;
    std::int32_t priority = 0;
    bool active = true;
};

} // namespace duct::camera
