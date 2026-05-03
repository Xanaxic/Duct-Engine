#pragma once

#include "engine/resource/resource_handle.h"

namespace duct::resource {
class MeshResource;
class MaterialResource;
} // namespace duct::resource

namespace duct::scene {

struct MeshRenderer {
    duct::resource::ResourceHandle<duct::resource::MeshResource> meshHandle;
    duct::resource::ResourceHandle<duct::resource::MaterialResource> materialHandle;
    bool visible = true;
};

} // namespace duct::scene
