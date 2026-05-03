#include "engine/core/math/geometry.h"
#include "engine/resource/resource_traits.h"
#include "engine/resource/resource_types/mesh_resource.h"

#include <cassert>
#include <utility>

static void TestMeshResourceDefault() {
    duct::resource::MeshResource mesh;
    assert(mesh.GetFormat() == duct::resource::MeshVertexFormat::StaticPbr);
    assert(mesh.GetVertexCount() == 0);
    assert(mesh.GetIndexCount() == 0);
    assert(mesh.HasIndices() == false);
    assert(mesh.GetVertexStride() == 48);
    assert(mesh.GetVertices().empty());
    assert(mesh.GetIndices().empty());
    assert(mesh.GetSubMeshes().empty());
}

static void TestMeshResourceVerticesNoIndices() {
    duct::resource::StaticMeshVertex v0{};
    v0.position = {0.0f, 0.0f, 0.0f};
    v0.normal = {0.0f, 1.0f, 0.0f};
    v0.texCoord0 = {0.0f, 0.0f};
    v0.tangent = {1.0f, 0.0f, 0.0f, 1.0f};

    duct::resource::StaticMeshVertex v1{};
    v1.position = {1.0f, 0.0f, 0.0f};
    v1.normal = {0.0f, 1.0f, 0.0f};
    v1.texCoord0 = {1.0f, 0.0f};
    v1.tangent = {1.0f, 0.0f, 0.0f, 1.0f};

    std::vector<duct::resource::StaticMeshVertex> verts = {v0, v1};
    duct::resource::MeshResource mesh(std::move(verts), {});

    assert(mesh.GetVertexCount() == 2);
    assert(mesh.HasIndices() == false);
    assert(mesh.GetIndices().empty());
}

static void TestMeshResourceWithIndices() {
    duct::resource::StaticMeshVertex v{};
    std::vector<duct::resource::StaticMeshVertex> verts = {v, v, v};
    std::vector<std::uint32_t> indices = {0, 1, 2};

    duct::resource::MeshResource mesh(std::move(verts), std::move(indices));

    assert(mesh.HasIndices() == true);
    assert(mesh.GetIndexCount() == 3);
    assert(mesh.GetIndices().size() == 3);
    assert(mesh.GetIndices()[0] == 0);
    assert(mesh.GetIndices()[1] == 1);
    assert(mesh.GetIndices()[2] == 2);
}

static void TestMeshResourceAABBAutoCompute() {
    duct::resource::StaticMeshVertex v0{};
    v0.position = {-1.0f, 0.0f, 0.0f};
    duct::resource::StaticMeshVertex v1{};
    v1.position = {1.0f, 2.0f, 3.0f};

    std::vector<duct::resource::StaticMeshVertex> verts = {v0, v1};
    duct::resource::MeshResource mesh(std::move(verts), {});

    const auto& bb = mesh.GetBoundingBox();
    assert(bb.min.x == -1.0f);
    assert(bb.min.y == 0.0f);
    assert(bb.min.z == 0.0f);
    assert(bb.max.x == 1.0f);
    assert(bb.max.y == 2.0f);
    assert(bb.max.z == 3.0f);
}

static void TestMeshResourceAABBExplicit() {
    duct::resource::StaticMeshVertex v{};
    v.position = {10.0f, 10.0f, 10.0f};
    std::vector<duct::resource::StaticMeshVertex> verts = {v};

    duct::math::AABB explicitBB{};
    explicitBB.min = {-2.0f, -2.0f, -2.0f};
    explicitBB.max = {2.0f, 2.0f, 2.0f};

    duct::resource::MeshResource mesh(std::move(verts), {}, explicitBB, {});

    const auto& bb = mesh.GetBoundingBox();
    assert(bb.min.x == -2.0f);
    assert(bb.min.y == -2.0f);
    assert(bb.min.z == -2.0f);
    assert(bb.max.x == 2.0f);
    assert(bb.max.y == 2.0f);
    assert(bb.max.z == 2.0f);
}

static void TestMeshResourceSubMeshes() {
    duct::resource::StaticMeshVertex v{};
    std::vector<duct::resource::StaticMeshVertex> verts = {v, v, v, v, v, v};
    std::vector<std::uint32_t> indices = {0, 1, 2, 3, 4, 5};

    duct::resource::MeshResource::SubMesh sub0{};
    sub0.indexOffset = 0;
    sub0.indexCount = 3;
    sub0.materialSlot = 0;

    duct::resource::MeshResource::SubMesh sub1{};
    sub1.indexOffset = 3;
    sub1.indexCount = 3;
    sub1.materialSlot = 1;

    std::vector<duct::resource::MeshResource::SubMesh> subs = {sub0, sub1};
    duct::resource::MeshResource mesh(std::move(verts), std::move(indices), std::move(subs));

    assert(mesh.GetSubMeshes().size() == 2);
    assert(mesh.GetSubMeshes()[0].indexOffset == 0);
    assert(mesh.GetSubMeshes()[0].indexCount == 3);
    assert(mesh.GetSubMeshes()[1].indexOffset == 3);
    assert(mesh.GetSubMeshes()[1].indexCount == 3);
}

static void TestMeshResourceMove() {
    duct::resource::StaticMeshVertex v0{};
    v0.position = {1.0f, 2.0f, 3.0f};
    v0.normal = {0.0f, 1.0f, 0.0f};
    v0.texCoord0 = {0.5f, 0.5f};
    v0.tangent = {1.0f, 0.0f, 0.0f, 1.0f};

    std::vector<duct::resource::StaticMeshVertex> verts = {v0};
    std::vector<std::uint32_t> indices = {0};

    duct::resource::MeshResource original(std::move(verts), std::move(indices));
    duct::resource::MeshResource moved(std::move(original));

    assert(moved.GetVertexCount() == 1);
    assert(moved.GetVertices()[0].position.x == 1.0f);
    assert(moved.GetVertices()[0].position.y == 2.0f);
    assert(moved.GetVertices()[0].position.z == 3.0f);
    assert(moved.HasIndices() == true);
    assert(moved.GetState() == duct::resource::ResourceState::NotLoaded);
    assert(moved.GetRefCount() == 0);
}

static void TestMeshResourceTraits() {
    auto hash = duct::resource::ResourceTraits<duct::resource::MeshResource>::GetTypeHash();
    assert(hash == duct::resource::ResourceTypeHash("duct.resource.MeshResource"));

    auto name = duct::resource::ResourceTraits<duct::resource::MeshResource>::GetTypeName();
    assert(name == "duct.resource.MeshResource");
}

static void TestMeshResourceLoadFromBytesError() {
    std::byte dummy[1] = {};
    auto result =
        duct::resource::ResourceTraits<duct::resource::MeshResource>::LoadFromBytes(dummy);
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidData);
}

int main() {
    TestMeshResourceDefault();
    TestMeshResourceVerticesNoIndices();
    TestMeshResourceWithIndices();
    TestMeshResourceAABBAutoCompute();
    TestMeshResourceAABBExplicit();
    TestMeshResourceSubMeshes();
    TestMeshResourceMove();
    TestMeshResourceTraits();
    TestMeshResourceLoadFromBytesError();
    return 0;
}
