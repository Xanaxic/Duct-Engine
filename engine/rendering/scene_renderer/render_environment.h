#pragma once

#include "engine/resource/resource_ref.h"

#include <cstdint>

namespace duct::resource {
class EnvironmentResource;
} // namespace duct::resource

namespace duct::scene_renderer {

enum class RenderEnvironmentStatus : std::uint8_t {
    NoEnvironment,
    Valid,
    MultipleActiveEnvironments,
    NullEnvironmentRef,
};

struct RenderEnvironmentData {
    bool hasEnvironment = false;
    RenderEnvironmentStatus status = RenderEnvironmentStatus::NoEnvironment;
    std::uint32_t activeEnvironmentCount = 0;
    duct::resource::ResourceRef<duct::resource::EnvironmentResource> environment{};
};

} // namespace duct::scene_renderer
