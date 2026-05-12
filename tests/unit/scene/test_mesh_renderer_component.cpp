#include "engine/core/identity/asset_id.h"
#include "engine/resource/resource_ref.h"
#include "engine/scene/components/mesh_renderer.h"

#include <cassert>
#include <type_traits>

// Forward-declare resource types (full headers not needed for test)
namespace duct::resource {
class MeshResource;
class MaterialResource;
} // namespace duct::resource

static void TestMeshRendererDefault() {
    duct::scene::MeshRenderer renderer;

    assert(renderer.meshRef.IsNull());
    assert(renderer.materialRef.IsNull());
    assert(renderer.visible == true);
}

static void TestMeshRendererRefAssignment() {
    duct::scene::MeshRenderer renderer;

    duct::resource::ResourceRef<duct::resource::MeshResource> meshRef;
    meshRef.assetId = duct::core::AssetId{42, 1};

    duct::resource::ResourceRef<duct::resource::MaterialResource> matRef;
    matRef.assetId = duct::core::AssetId{7, 3};

    renderer.meshRef = meshRef;
    renderer.materialRef = matRef;

    assert(!renderer.meshRef.IsNull());
    assert(renderer.meshRef.assetId.hi == 42);
    assert(renderer.meshRef.assetId.lo == 1);
    assert(!renderer.materialRef.IsNull());
    assert(renderer.materialRef.assetId.hi == 7);
    assert(renderer.materialRef.assetId.lo == 3);
}

static void TestMeshRendererRefTypeSafety() {
    using MeshRef = duct::resource::ResourceRef<duct::resource::MeshResource>;
    using MaterialRef = duct::resource::ResourceRef<duct::resource::MaterialResource>;

    static_assert(!std::is_assignable_v<MaterialRef&, MeshRef>);
    static_assert(!std::is_assignable_v<MeshRef&, MaterialRef>);

    MeshRef meshRef = MeshRef::Null();
    MaterialRef matRef = MaterialRef::Null();

    assert(meshRef.IsNull());
    assert(matRef.IsNull());
}

static void TestMeshRendererVisible() {
    duct::scene::MeshRenderer renderer;
    assert(renderer.visible == true);

    renderer.visible = false;
    assert(renderer.visible == false);

    renderer.visible = true;
    assert(renderer.visible == true);
}

int main() {
    TestMeshRendererDefault();
    TestMeshRendererRefAssignment();
    TestMeshRendererRefTypeSafety();
    TestMeshRendererVisible();
    return 0;
}
