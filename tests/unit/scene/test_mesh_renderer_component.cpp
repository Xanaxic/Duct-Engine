#include "engine/core/identity/asset_id.h"
#include "engine/resource/resource_ref.h"
#include "engine/scene/components/mesh_renderer.h"

#include <gtest/gtest.h>
#include <type_traits>

// Forward-declare resource types (full headers not needed for test)
namespace duct::resource {
class MeshResource;
class MaterialResource;
} // namespace duct::resource

TEST(MeshRendererComponent, MeshRendererDefault) {
    duct::scene::MeshRenderer renderer;

    ASSERT_TRUE(renderer.meshRef.IsNull());
    ASSERT_TRUE(renderer.materials.empty());
    ASSERT_TRUE(renderer.visible == true);
}

TEST(MeshRendererComponent, MeshRendererRefAssignment) {
    duct::scene::MeshRenderer renderer;

    duct::resource::Ref<duct::resource::MeshResource> meshRef;
    meshRef.assetId = duct::core::AssetId{42, 1};

    duct::resource::Ref<duct::resource::MaterialResource> matRef;
    matRef.assetId = duct::core::AssetId{7, 3};

    renderer.meshRef = meshRef;
    renderer.materials = {matRef};

    ASSERT_TRUE(!renderer.meshRef.IsNull());
    ASSERT_TRUE(renderer.meshRef.assetId.hi == 42);
    ASSERT_TRUE(renderer.meshRef.assetId.lo == 1);
    ASSERT_EQ(renderer.materials.size(), 1U);
    ASSERT_TRUE(renderer.materials[0].assetId.hi == 7);
    ASSERT_TRUE(renderer.materials[0].assetId.lo == 3);
}

TEST(MeshRendererComponent, MeshRendererRefTypeSafety) {
    using MeshRef = duct::resource::Ref<duct::resource::MeshResource>;
    using MaterialAsset = duct::resource::Ref<duct::resource::MaterialResource>;

    static_assert(!std::is_assignable_v<MaterialAsset&, MeshRef>);
    static_assert(!std::is_assignable_v<MeshRef&, MaterialAsset>);

    MeshRef meshRef = MeshRef::Null();
    MaterialAsset matRef = MaterialAsset::Null();

    ASSERT_TRUE(meshRef.IsNull());
    ASSERT_TRUE(matRef.IsNull());
}

TEST(MeshRendererComponent, MeshRendererVisible) {
    duct::scene::MeshRenderer renderer;
    ASSERT_TRUE(renderer.visible == true);

    renderer.visible = false;
    ASSERT_TRUE(renderer.visible == false);

    renderer.visible = true;
    ASSERT_TRUE(renderer.visible == true);
}
