#include "engine/core/io/vfs.h"
#include "engine/core/math/geometry.h"
#include "engine/resource/resource_registry.h"
#include "engine/resource/resource_traits.h"
#include "engine/resource/resource_types/mesh_resource.h"

#include <cassert>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <utility>
#include <vector>

#ifdef _WIN32
#include <process.h>
#else
#include <unistd.h>
#endif

static auto GetProcessIdForTempDir() -> int {
#ifdef _WIN32
    return _getpid();
#else
    return getpid();
#endif
}

// Helper: create a simple valid mesh (1 triangle, 3 vertices)
static auto MakeSimpleMesh() -> duct::resource::MeshResource {
    std::vector<duct::resource::StaticMeshVertex> verts(3);
    verts[0].position = {0.0f, 0.0f, 0.0f};
    verts[0].normal = {0.0f, 1.0f, 0.0f};
    verts[0].texCoord0 = {0.0f, 0.0f};
    verts[0].tangent = {1.0f, 0.0f, 0.0f, 1.0f};

    verts[1].position = {1.0f, 0.0f, 0.0f};
    verts[1].normal = {0.0f, 1.0f, 0.0f};
    verts[1].texCoord0 = {1.0f, 0.0f};
    verts[1].tangent = {1.0f, 0.0f, 0.0f, 1.0f};

    verts[2].position = {0.0f, 0.0f, 1.0f};
    verts[2].normal = {0.0f, 1.0f, 0.0f};
    verts[2].texCoord0 = {0.0f, 1.0f};
    verts[2].tangent = {1.0f, 0.0f, 0.0f, 1.0f};

    std::vector<std::uint32_t> indices = {0, 1, 2};
    return duct::resource::MeshResource(std::move(verts), std::move(indices));
}

// Helper: create a valid byte buffer from a mesh
static auto MakeValidBytes() -> std::vector<std::byte> {
    auto result = duct::resource::WriteMeshToBytes(MakeSimpleMesh());
    assert(result.IsOk());
    return std::move(result).Unwrap();
}

static auto CreateTempDir() -> std::filesystem::path {
    static std::uint32_t counter = 0;
    auto dir = std::filesystem::temp_directory_path() /
               ("duct_test_mesh_resource_" + std::to_string(GetProcessIdForTempDir()) + "_" +
                std::to_string(counter++));
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
    std::filesystem::create_directories(dir);
    return dir;
}

static void RemoveTempDir(const std::filesystem::path& dir) {
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
}

static void WriteBinaryFile(const std::filesystem::path& path,
                            const std::vector<std::byte>& bytes) {
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    assert(file);
    file.write(reinterpret_cast<const char*>(bytes.data()),
               static_cast<std::streamsize>(bytes.size()));
    assert(file.good());
}

static void SetupVFS(duct::io::VFS& vfs, const std::filesystem::path& tempDir) {
    duct::io::MountDesc mount;
    mount.virtualRoot = "/test/";
    mount.physicalRoot = tempDir;
    auto result = vfs.Mount(mount);
    assert(result.IsOk());
}

// --- Original tests ---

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

// --- WriteMeshToBytes tests ---

static void TestWriteMeshToBytesValidHeader() {
    auto result = duct::resource::WriteMeshToBytes(MakeSimpleMesh());
    assert(result.IsOk());
    auto& bytes = result.Unwrap();

    // Magic bytes: "DMSH"
    assert(bytes[0] == std::byte{0x44});
    assert(bytes[1] == std::byte{0x4D});
    assert(bytes[2] == std::byte{0x53});
    assert(bytes[3] == std::byte{0x48});

    // Version LE: 1
    assert(bytes[4] == std::byte{0x01});
    assert(bytes[5] == std::byte{0x00});
    assert(bytes[6] == std::byte{0x00});
    assert(bytes[7] == std::byte{0x00});

    // Flags are 0
    assert(bytes[8] == std::byte{0x00});
    assert(bytes[9] == std::byte{0x00});
    assert(bytes[10] == std::byte{0x00});
    assert(bytes[11] == std::byte{0x00});

    // vertexCount LE: 3
    assert(bytes[12] == std::byte{0x03});

    // indexCount LE: 3
    assert(bytes[16] == std::byte{0x03});

    // subMeshCount: 0
    assert(bytes[20] == std::byte{0x00});

    // Reserved 8 bytes are zero
    for (int i = 24; i < 32; ++i) {
        assert(bytes[i] == std::byte{0x00});
    }

    // Vertex data starts immediately after the 32-byte header.
    assert(bytes[32] == std::byte{0x00});
    assert(bytes[44] == std::byte{0x00});
    assert(bytes[48] == std::byte{0x00});
    assert(bytes[49] == std::byte{0x00});
    assert(bytes[50] == std::byte{0x80});
    assert(bytes[51] == std::byte{0x3F});

    // AABB is stored after vertex/index/submesh data.
    assert(bytes[200] == std::byte{0x00});
    assert(bytes[201] == std::byte{0x00});
    assert(bytes[202] == std::byte{0x80});
    assert(bytes[203] == std::byte{0x3F});
}

// --- LoadFromBytes error tests ---

static void TestLoadFromBytesBadMagic() {
    auto bytes = MakeValidBytes();
    bytes[0] = std::byte{0xFF};
    auto result =
        duct::resource::ResourceTraits<duct::resource::MeshResource>::LoadFromBytes(bytes);
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidData);
}

static void TestLoadFromBytesUnsupportedVersion() {
    auto bytes = MakeValidBytes();
    bytes[4] = std::byte{99};
    auto result =
        duct::resource::ResourceTraits<duct::resource::MeshResource>::LoadFromBytes(bytes);
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidData);
}

static void TestLoadFromBytesNonZeroFlags() {
    auto bytes = MakeValidBytes();
    bytes[8] = std::byte{0x01};
    auto result =
        duct::resource::ResourceTraits<duct::resource::MeshResource>::LoadFromBytes(bytes);
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidData);
}

static void TestLoadFromBytesNonZeroReserved() {
    auto bytes = MakeValidBytes();
    bytes[24] = std::byte{0x01};
    auto result =
        duct::resource::ResourceTraits<duct::resource::MeshResource>::LoadFromBytes(bytes);
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidData);
}

static void TestLoadFromBytesZeroVertices() {
    auto bytes = MakeValidBytes();
    bytes[12] = std::byte{0x00};
    auto result =
        duct::resource::ResourceTraits<duct::resource::MeshResource>::LoadFromBytes(bytes);
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidData);
}

static void TestLoadFromBytesZeroIndices() {
    auto bytes = MakeValidBytes();
    bytes[16] = std::byte{0x00};
    auto result =
        duct::resource::ResourceTraits<duct::resource::MeshResource>::LoadFromBytes(bytes);
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidData);
}

static void TestLoadFromBytesNonTriangleIndexCount() {
    auto bytes = MakeValidBytes();
    bytes[16] = std::byte{0x04};
    auto result =
        duct::resource::ResourceTraits<duct::resource::MeshResource>::LoadFromBytes(bytes);
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidData);
}

static void TestLoadFromBytesTruncatedData() {
    auto bytes = MakeValidBytes();
    auto truncated = std::span<const std::byte>(bytes.data(), bytes.size() / 2);
    auto result =
        duct::resource::ResourceTraits<duct::resource::MeshResource>::LoadFromBytes(truncated);
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidData);
}

static void TestLoadFromBytesRejectsTrailingData() {
    auto bytes = MakeValidBytes();
    bytes.push_back(std::byte{0x00});
    auto result =
        duct::resource::ResourceTraits<duct::resource::MeshResource>::LoadFromBytes(bytes);
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidData);
}

static void TestLoadFromBytesIndexOutOfBounds() {
    auto bytes = MakeValidBytes();
    // Index data starts at offset 32 (header) + 3*48 (vertices) = 176
    // Change first index from 0 to 999
    bytes[176] = std::byte{0xE7};
    bytes[177] = std::byte{0x03};
    auto result =
        duct::resource::ResourceTraits<duct::resource::MeshResource>::LoadFromBytes(bytes);
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidData);
}

static void TestLoadFromBytesBadSubMeshRanges() {
    // Overlap
    {
        std::vector<duct::resource::StaticMeshVertex> verts(3);
        for (auto& v : verts) {
            v.normal = {0, 1, 0};
            v.tangent = {1, 0, 0, 1};
        }
        verts[0].position = {0, 0, 0};
        verts[1].position = {1, 0, 0};
        verts[2].position = {0, 0, 1};
        std::vector<std::uint32_t> indices = {0, 1, 2, 0, 1, 2};
        std::vector<duct::resource::MeshResource::SubMesh> subs(2);
        subs[0].indexOffset = 0;
        subs[0].indexCount = 3;
        subs[1].indexOffset = 2;
        subs[1].indexCount = 3;
        duct::resource::MeshResource mesh(std::move(verts), std::move(indices), std::move(subs));
        auto result = duct::resource::WriteMeshToBytes(mesh);
        assert(result.IsErr());
        assert(result.GetError() == duct::ErrorCode::InvalidData);
    }

    // Gap
    {
        std::vector<duct::resource::StaticMeshVertex> verts(3);
        for (auto& v : verts) {
            v.normal = {0, 1, 0};
            v.tangent = {1, 0, 0, 1};
        }
        verts[0].position = {0, 0, 0};
        verts[1].position = {1, 0, 0};
        verts[2].position = {0, 0, 1};
        std::vector<std::uint32_t> indices = {0, 1, 2, 0, 1, 2};
        std::vector<duct::resource::MeshResource::SubMesh> subs(2);
        subs[0].indexOffset = 0;
        subs[0].indexCount = 3;
        subs[1].indexOffset = 4;
        subs[1].indexCount = 2;
        duct::resource::MeshResource mesh(std::move(verts), std::move(indices), std::move(subs));
        auto result = duct::resource::WriteMeshToBytes(mesh);
        assert(result.IsErr());
        assert(result.GetError() == duct::ErrorCode::InvalidData);
    }

    // Zero count
    {
        std::vector<duct::resource::StaticMeshVertex> verts(3);
        for (auto& v : verts) {
            v.normal = {0, 1, 0};
            v.tangent = {1, 0, 0, 1};
        }
        verts[0].position = {0, 0, 0};
        verts[1].position = {1, 0, 0};
        verts[2].position = {0, 0, 1};
        std::vector<std::uint32_t> indices = {0, 1, 2};
        std::vector<duct::resource::MeshResource::SubMesh> subs(1);
        subs[0].indexOffset = 0;
        subs[0].indexCount = 0;
        duct::resource::MeshResource mesh(std::move(verts), std::move(indices), std::move(subs));
        auto result = duct::resource::WriteMeshToBytes(mesh);
        assert(result.IsErr());
        assert(result.GetError() == duct::ErrorCode::InvalidData);
    }
}

static void TestLoadFromBytesNonFiniteVertex() {
    auto bytes = MakeValidBytes();
    // Vertex data at offset 32. Corrupt position.x to NaN.
    bytes[32] = std::byte{0x00};
    bytes[33] = std::byte{0x00};
    bytes[34] = std::byte{0xC0};
    bytes[35] = std::byte{0x7F};
    auto result =
        duct::resource::ResourceTraits<duct::resource::MeshResource>::LoadFromBytes(bytes);
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidData);
}

static void TestLoadFromBytesInvalidAABBMinGtMax() {
    auto bytes = MakeValidBytes();
    // AABB min at offset 188. Set min.x to 2.0 (max.x is 1.0)
    bytes[188] = std::byte{0x00};
    bytes[189] = std::byte{0x00};
    bytes[190] = std::byte{0x00};
    bytes[191] = std::byte{0x40};
    auto result =
        duct::resource::ResourceTraits<duct::resource::MeshResource>::LoadFromBytes(bytes);
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidData);
}

static void TestLoadFromBytesAABBDoesNotContainPositions() {
    auto bytes = MakeValidBytes();
    // AABB max at offset 200. Set max.x = 0.5 (vertex at x=1.0 is outside)
    bytes[200] = std::byte{0x00};
    bytes[201] = std::byte{0x00};
    bytes[202] = std::byte{0x00};
    bytes[203] = std::byte{0x3F};
    auto result =
        duct::resource::ResourceTraits<duct::resource::MeshResource>::LoadFromBytes(bytes);
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidData);
}

// --- Roundtrip tests ---

static void TestMeshResourceRoundtripNoSubMeshes() {
    auto original = MakeSimpleMesh();
    auto writeResult = duct::resource::WriteMeshToBytes(original);
    assert(writeResult.IsOk());
    auto& bytes = writeResult.Unwrap();

    auto loadResult =
        duct::resource::ResourceTraits<duct::resource::MeshResource>::LoadFromBytes(bytes);
    assert(loadResult.IsOk());
    auto& loaded = loadResult.Unwrap();

    assert(loaded.GetVertexCount() == original.GetVertexCount());
    assert(loaded.GetIndexCount() == original.GetIndexCount());

    auto origVerts = original.GetVertices();
    auto loadVerts = loaded.GetVertices();
    assert(origVerts.size() == loadVerts.size());
    for (std::size_t i = 0; i < origVerts.size(); ++i) {
        assert(std::memcmp(&origVerts[i], &loadVerts[i],
                           sizeof(duct::resource::StaticMeshVertex)) == 0);
    }

    auto origIdx = original.GetIndices();
    auto loadIdx = loaded.GetIndices();
    assert(origIdx.size() == loadIdx.size());
    for (std::size_t i = 0; i < origIdx.size(); ++i) {
        assert(origIdx[i] == loadIdx[i]);
    }

    const auto& origBB = original.GetBoundingBox();
    const auto& loadBB = loaded.GetBoundingBox();
    assert(origBB.min.x == loadBB.min.x);
    assert(origBB.min.y == loadBB.min.y);
    assert(origBB.min.z == loadBB.min.z);
    assert(origBB.max.x == loadBB.max.x);
    assert(origBB.max.y == loadBB.max.y);
    assert(origBB.max.z == loadBB.max.z);

    assert(loaded.GetSubMeshes().empty());
}

static void TestMeshResourceRoundtripWithSubMeshes() {
    std::vector<duct::resource::StaticMeshVertex> verts(6);
    for (int i = 0; i < 6; ++i) {
        verts[i].position = {static_cast<float>(i), 0.0f, 0.0f};
        verts[i].normal = {0.0f, 1.0f, 0.0f};
        verts[i].texCoord0 = {static_cast<float>(i) * 0.1f, 0.0f};
        verts[i].tangent = {1.0f, 0.0f, 0.0f, 1.0f};
    }
    std::vector<std::uint32_t> indices = {0, 1, 2, 3, 4, 5};
    std::vector<duct::resource::MeshResource::SubMesh> subs(2);
    subs[0].indexOffset = 0;
    subs[0].indexCount = 3;
    subs[0].materialSlot = 42;
    subs[1].indexOffset = 3;
    subs[1].indexCount = 3;
    subs[1].materialSlot = 7;

    duct::resource::MeshResource original(std::move(verts), std::move(indices), std::move(subs));

    auto writeResult = duct::resource::WriteMeshToBytes(original);
    assert(writeResult.IsOk());
    auto& bytes = writeResult.Unwrap();

    auto loadResult =
        duct::resource::ResourceTraits<duct::resource::MeshResource>::LoadFromBytes(bytes);
    assert(loadResult.IsOk());
    auto& loaded = loadResult.Unwrap();

    assert(loaded.GetSubMeshes().size() == 2);
    assert(loaded.GetSubMeshes()[0].indexOffset == 0);
    assert(loaded.GetSubMeshes()[0].indexCount == 3);
    assert(loaded.GetSubMeshes()[0].materialSlot == 42);
    assert(loaded.GetSubMeshes()[1].indexOffset == 3);
    assert(loaded.GetSubMeshes()[1].indexCount == 3);
    assert(loaded.GetSubMeshes()[1].materialSlot == 7);
    assert(loaded.GetVertexCount() == 6);
    assert(loaded.GetIndexCount() == 6);
}

static void TestMeshResourceRoundtripExplicitAABB() {
    std::vector<duct::resource::StaticMeshVertex> verts(3);
    verts[0].position = {1.0f, 2.0f, 3.0f};
    verts[0].normal = {0.0f, 1.0f, 0.0f};
    verts[0].texCoord0 = {0.0f, 0.0f};
    verts[0].tangent = {1.0f, 0.0f, 0.0f, 1.0f};
    verts[1].position = {4.0f, 5.0f, 6.0f};
    verts[1].normal = {0.0f, 1.0f, 0.0f};
    verts[1].texCoord0 = {1.0f, 0.0f};
    verts[1].tangent = {1.0f, 0.0f, 0.0f, 1.0f};
    verts[2].position = {7.0f, 8.0f, 9.0f};
    verts[2].normal = {0.0f, 1.0f, 0.0f};
    verts[2].texCoord0 = {0.0f, 1.0f};
    verts[2].tangent = {1.0f, 0.0f, 0.0f, 1.0f};
    std::vector<std::uint32_t> indices = {0, 1, 2};

    duct::math::AABB explicitBB{};
    explicitBB.min = {0.0f, 0.0f, 0.0f};
    explicitBB.max = {10.0f, 10.0f, 10.0f};

    duct::resource::MeshResource original(std::move(verts), std::move(indices), explicitBB, {});

    auto writeResult = duct::resource::WriteMeshToBytes(original);
    assert(writeResult.IsOk());
    auto& bytes = writeResult.Unwrap();

    auto loadResult =
        duct::resource::ResourceTraits<duct::resource::MeshResource>::LoadFromBytes(bytes);
    assert(loadResult.IsOk());
    auto& loaded = loadResult.Unwrap();

    const auto& bb = loaded.GetBoundingBox();
    assert(bb.min.x == 0.0f);
    assert(bb.min.y == 0.0f);
    assert(bb.min.z == 0.0f);
    assert(bb.max.x == 10.0f);
    assert(bb.max.y == 10.0f);
    assert(bb.max.z == 10.0f);
}

static void TestMeshResourceRegistryLoadDuctMesh() {
    auto tempDir = CreateTempDir();
    auto bytes = MakeValidBytes();
    WriteBinaryFile(tempDir / "triangle.ductmesh", bytes);

    duct::io::VFS vfs;
    SetupVFS(vfs, tempDir);

    duct::resource::ResourceRegistry registry(vfs);
    auto loadResult = registry.Load<duct::resource::MeshResource>("/test/triangle.ductmesh");
    assert(loadResult.IsOk());
    auto handle = std::move(loadResult).Unwrap();

    auto getResult = registry.Get<duct::resource::MeshResource>(handle);
    assert(getResult.IsOk());
    auto& mesh = std::move(getResult).Unwrap().get();
    assert(mesh.GetVertexCount() == 3);
    assert(mesh.GetIndexCount() == 3);

    RemoveTempDir(tempDir);
}

static void TestMeshResourceLoadFromBytesError() {
    std::byte dummy[1] = {};
    auto result =
        duct::resource::ResourceTraits<duct::resource::MeshResource>::LoadFromBytes(dummy);
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidData);
    auto msg = result.GetMessage();
    assert(msg.find("Data too small") != std::string_view::npos ||
           msg.find("header") != std::string_view::npos);
}

int main() {
    // Original tests
    TestMeshResourceDefault();
    TestMeshResourceVerticesNoIndices();
    TestMeshResourceWithIndices();
    TestMeshResourceAABBAutoCompute();
    TestMeshResourceAABBExplicit();
    TestMeshResourceSubMeshes();
    TestMeshResourceMove();
    TestMeshResourceTraits();
    TestMeshResourceLoadFromBytesError();

    // WriteMeshToBytes test
    TestWriteMeshToBytesValidHeader();

    // LoadFromBytes error tests
    TestLoadFromBytesBadMagic();
    TestLoadFromBytesUnsupportedVersion();
    TestLoadFromBytesNonZeroFlags();
    TestLoadFromBytesNonZeroReserved();
    TestLoadFromBytesZeroVertices();
    TestLoadFromBytesZeroIndices();
    TestLoadFromBytesNonTriangleIndexCount();
    TestLoadFromBytesTruncatedData();
    TestLoadFromBytesRejectsTrailingData();
    TestLoadFromBytesIndexOutOfBounds();
    TestLoadFromBytesBadSubMeshRanges();
    TestLoadFromBytesNonFiniteVertex();
    TestLoadFromBytesInvalidAABBMinGtMax();
    TestLoadFromBytesAABBDoesNotContainPositions();

    // Roundtrip tests
    TestMeshResourceRoundtripNoSubMeshes();
    TestMeshResourceRoundtripWithSubMeshes();
    TestMeshResourceRoundtripExplicitAABB();
    TestMeshResourceRegistryLoadDuctMesh();

    return 0;
}
