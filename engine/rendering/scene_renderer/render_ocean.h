#pragma once

#include "engine/scene/components/ocean.h"

namespace duct::scene_renderer {

struct RenderOceanData {
    bool hasOcean = false;
    scene::OceanComponent settings{};
    float seaLevel = 0.0F;
};

} // namespace duct::scene_renderer
