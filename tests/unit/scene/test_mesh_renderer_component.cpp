#include "engine/scene/components/mesh_renderer.h"

#include <cassert>
#include <type_traits>

static void TestMeshRendererDefault() {
    duct::scene::MeshRenderer renderer;

    assert(renderer.meshHandle.IsNull());
    assert(renderer.materialHandle.IsNull());
    assert(renderer.visible == true);
}

static void TestMeshRendererHandleAssignment() {
    duct::scene::MeshRenderer renderer;

    duct::resource::ResourceHandle<duct::resource::MeshResource> meshH;
    meshH.index = 42;
    meshH.generation = 1;

    duct::resource::ResourceHandle<duct::resource::MaterialResource> matH;
    matH.index = 7;
    matH.generation = 3;

    renderer.meshHandle = meshH;
    renderer.materialHandle = matH;

    assert(!renderer.meshHandle.IsNull());
    assert(renderer.meshHandle.index == 42);
    assert(renderer.meshHandle.generation == 1);
    assert(!renderer.materialHandle.IsNull());
    assert(renderer.materialHandle.index == 7);
    assert(renderer.materialHandle.generation == 3);
}

static void TestMeshRendererHandleTypeSafety() {
    using MeshHandle = duct::resource::ResourceHandle<duct::resource::MeshResource>;
    using MaterialHandle = duct::resource::ResourceHandle<duct::resource::MaterialResource>;

    static_assert(!std::is_assignable_v<MaterialHandle&, MeshHandle>);
    static_assert(!std::is_assignable_v<MeshHandle&, MaterialHandle>);

    MeshHandle meshH = MeshHandle::Null();
    MaterialHandle matH = MaterialHandle::Null();

    assert(meshH.IsNull());
    assert(matH.IsNull());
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
    TestMeshRendererHandleAssignment();
    TestMeshRendererHandleTypeSafety();
    TestMeshRendererVisible();
    return 0;
}
