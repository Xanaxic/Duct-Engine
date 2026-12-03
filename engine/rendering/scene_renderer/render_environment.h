#pragma once

#include "engine/resource/resource_ref.h"
#include "engine/scene/components/environment.h"
#include "engine/scene/components/scene_id.h"

#include <cstdint>

namespace duct::scene_renderer {

enum class RenderEnvironmentStatus : std::uint8_t {
    NoEnvironment,
    Valid,
    MultipleActiveEnvironments,
    NullEnvironmentRef,
};

struct RenderEnvironmentData {
    bool hasEnvironment = false;
    bool hasAuthoredEnvironment = false;
    RenderEnvironmentStatus status = RenderEnvironmentStatus::NoEnvironment;
    std::uint32_t activeEnvironmentCount = 0;
    duct::resource::Ref<duct::resource::EnvironmentResource> environment{};
    scene::ExposureSettings exposure{};
    scene::ExposureFieldIssue exposureIssue = scene::ExposureFieldIssue::None;
    scene::AmbientOcclusionSettings ambientOcclusion{};
    scene::AmbientOcclusionFieldIssue ambientOcclusionIssue =
        scene::AmbientOcclusionFieldIssue::None;
    scene::PhysicalSkySettings physicalSky{};
    scene::BloomSettings bloom{};
    scene::BloomFieldIssue bloomIssue = scene::BloomFieldIssue::None;
    core::SceneEntityId sourceEntity{};
};

} // namespace duct::scene_renderer
