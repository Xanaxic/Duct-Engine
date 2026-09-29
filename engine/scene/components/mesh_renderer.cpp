// Bridge specializations MUST appear before DUCT_REFLECT_BEGIN
// so that DeducePropertyType<ResourceRef<MeshResource>>() is visible
// when DUCT_PROPERTY expands.
#include "engine/scene/components/mesh_renderer.h"
#include "engine/resource/resource_types/material_resource.h"
#include "engine/resource/resource_types/mesh_resource.h"
#include "engine/scene/serialization/asset_reflection_bridge.h"

// Provide DeducePropertyType specializations for ResourceRef<MeshResource> and
// ResourceRef<MaterialResource>. These must be at global scope.
DUCT_ASSET_REF_REFLECT(duct::resource::MeshResource)
DUCT_ASSET_REF_ARRAY_REFLECT(duct::resource::MaterialResource)

DUCT_REFLECT_BEGIN_STABLE(duct::scene::MeshRenderer, "duct::scene::MeshRenderer")
DUCT_PROPERTY(meshRef, "Mesh")
DUCT_PROPERTY(visible, "Visible")
DUCT_VERSION(2)
DUCT_PROPERTY(materials, "Materials")
DUCT_REFLECT_END()
