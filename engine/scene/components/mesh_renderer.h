#pragma once

#include "engine/resource/resource_ref.h"
#include "engine/serialization/reflection_macros.h"

#include <vector>

namespace duct::resource {
class MeshResource;
class MaterialResource;
} // namespace duct::resource

namespace duct::scene {

struct MeshRenderer {
    duct::resource::Ref<duct::resource::MeshResource> meshRef;
    // Index is SubMesh::materialSlot.
    std::vector<duct::resource::Ref<duct::resource::MaterialResource>> materials;
    bool visible = true;
    DUCT_REFLECT()
};

} // namespace duct::scene
