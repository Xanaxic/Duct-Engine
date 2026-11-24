#pragma once

#include "engine/resource/resource_ref.h"
#include "engine/scene/components/environment.h"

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
    RenderEnvironmentStatus status = RenderEnvironmentStatus::NoEnvironment;
    std::uint32_t activeEnvironmentCount = 0;
    duct::resource::Ref<duct::resource::EnvironmentResource> environment{};
    scene::ExposureSettings exposure{};
    scene::ExposureFieldIssue exposureIssue = scene::ExposureFieldIssue::None;
    scene::AmbientOcclusionSettings ambientOcclusion{};
    scene::AmbientOcclusionFieldIssue ambientOcclusionIssue =
        scene::AmbientOcclusionFieldIssue::None;
    scene::BloomSettings bloom{};
    scene::BloomFieldIssue bloomIssue = scene::BloomFieldIssue::None;
    scene::AntiAliasingSettings antiAliasing{};
    scene::AntiAliasingFieldIssue antiAliasingIssue = scene::AntiAliasingFieldIssue::None;
};

} // namespace duct::scene_renderer
