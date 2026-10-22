#pragma once

#include "engine/resource/resource_handle.h"

namespace duct::resource {
class IrradianceVolumeResource;
}

namespace duct::scene_renderer {
struct RenderIrradianceVolume {
    resource::Handle<resource::IrradianceVolumeResource> resource{};
};
} // namespace duct::scene_renderer
