#pragma once

#include "engine/scene/components/ocean.h"
#include "engine/scene/components/scene_id.h"

namespace duct::scene_renderer {

struct RenderOceanData {
    bool hasOcean = false;
    scene::OceanComponent settings{};
    float seaLevel = 0.0F;
    core::SceneEntityId sourceEntity{};
};

} // namespace duct::scene_renderer
