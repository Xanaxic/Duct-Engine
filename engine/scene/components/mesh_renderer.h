#pragma once

#include "engine/resource/resource_ref.h"
#include "engine/serialization/reflection_macros.h"

namespace duct::resource {
class MeshResource;
class MaterialResource;
} // namespace duct::resource

namespace duct::scene {

struct MeshRenderer {
    duct::resource::Ref<duct::resource::MeshResource> meshRef;
    duct::resource::Ref<duct::resource::MaterialResource> materialRef;
    bool visible = true;
    DUCT_REFLECT()
};

} // namespace duct::scene
