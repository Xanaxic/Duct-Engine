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
DUCT_ASSET_REF_REFLECT(duct::resource::MaterialResource)

// Verify ResourceRef layout: AssetId must be at offset 0.
// Serialization extracts only the AssetId field (offset 0, 16 bytes) via field-level
// PropertyType::AssetId dispatch in binary_writer.cpp / binary_reader.cpp.
// cachedHandle is NOT persisted: the reader zeroes the entire ResourceRef buffer
// (memset) before writing back the AssetId, so cachedHandle is always null after load.
static_assert(duct::resource::kResourceRefSerializableLayout<duct::resource::MeshResource>,
              "ResourceRef<MeshResource> layout must be serializable");
static_assert(duct::resource::kResourceRefSerializableLayout<duct::resource::MaterialResource>,
              "ResourceRef<MaterialResource> layout must be serializable");

DUCT_REFLECT_BEGIN(duct::scene::MeshRenderer)
DUCT_PROPERTY(meshRef, "Mesh")
DUCT_PROPERTY(materialRef, "Material")
DUCT_PROPERTY(visible, "Visible")
DUCT_REFLECT_END()
