#include "engine/core/io/vfs.h"
#include "engine/core/math/geometry.h"
#include "engine/resource/resource_registry.h"
#include "engine/resource/resource_traits.h"
#include "engine/resource/resource_types/mesh_resource.h"

#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <gtest/gtest.h>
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
    if (result.IsErr()) {
        ADD_FAILURE() << result.GetMessage();
        return {};
    }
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
    EXPECT_TRUE(file);
    file.write(reinterpret_cast<const char*>(bytes.data()),
               static_cast<std::streamsize>(bytes.size()));
    EXPECT_TRUE(file.good());
}

static void SetupVFS(duct::io::VFS& vfs, const std::filesystem::path& tempDir) {
    duct::io::MountDesc mount;
    mount.virtualRoot = "/test/";
    mount.physicalRoot = tempDir;
    auto result = vfs.Mount(mount);
    EXPECT_TRUE(result.IsOk());
}

// --- Original tests ---

TEST(MeshResource, MeshResourceDefault) {
    duct::resource::MeshResource mesh;
    EXPECT_TRUE(mesh.GetFormat() == duct::resource::MeshVertexFormat::StaticPbr);
    EXPECT_TRUE(mesh.GetVertexCount() == 0);
    EXPECT_TRUE(mesh.GetIndexCount() == 0);
    EXPECT_TRUE(mesh.HasIndices() == false);
    EXPECT_TRUE(mesh.GetVertexStride() == 48);
    EXPECT_TRUE(mesh.GetVertices().empty());
    EXPECT_TRUE(mesh.GetIndices().empty());
    EXPECT_TRUE(mesh.GetSubMeshes().empty());
}

TEST(MeshResource, MeshResourceVerticesNoIndices) {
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

    EXPECT_TRUE(mesh.GetVertexCount() == 2);
    EXPECT_TRUE(mesh.HasIndices() == false);
    EXPECT_TRUE(mesh.GetIndices().empty());
}

TEST(MeshResource, MeshResourceWithIndices) {
    duct::resource::StaticMeshVertex v{};
    std::vector<duct::resource::StaticMeshVertex> verts = {v, v, v};
    std::vector<std::uint32_t> indices = {0, 1, 2};

    duct::resource::MeshResource mesh(std::move(verts), std::move(indices));

    EXPECT_TRUE(mesh.HasIndices() == true);
    EXPECT_TRUE(mesh.GetIndexCount() == 3);
    EXPECT_TRUE(mesh.GetIndices().size() == 3);
    EXPECT_TRUE(mesh.GetIndices()[0] == 0);
    EXPECT_TRUE(mesh.GetIndices()[1] == 1);
    EXPECT_TRUE(mesh.GetIndices()[2] == 2);
}

TEST(MeshResource, MeshResourceAABBAutoCompute) {
    duct::resource::StaticMeshVertex v0{};
    v0.position = {-1.0f, 0.0f, 0.0f};
    duct::resource::StaticMeshVertex v1{};
    v1.position = {1.0f, 2.0f, 3.0f};

    std::vector<duct::resource::StaticMeshVertex> verts = {v0, v1};
    duct::resource::MeshResource mesh(std::move(verts), {});

    const auto& bb = mesh.GetBoundingBox();
    EXPECT_TRUE(bb.min.x == -1.0f);
    EXPECT_TRUE(bb.min.y == 0.0f);
    EXPECT_TRUE(bb.min.z == 0.0f);
    EXPECT_TRUE(bb.max.x == 1.0f);
    EXPECT_TRUE(bb.max.y == 2.0f);
    EXPECT_TRUE(bb.max.z == 3.0f);
}

TEST(MeshResource, MeshResourceAABBExplicit) {
    duct::resource::StaticMeshVertex v{};
    v.position = {10.0f, 10.0f, 10.0f};
    std::vector<duct::resource::StaticMeshVertex> verts = {v};

    duct::math::AABB explicitBB{};
    explicitBB.min = {-2.0f, -2.0f, -2.0f};
    explicitBB.max = {2.0f, 2.0f, 2.0f};

    duct::resource::MeshResource mesh(std::move(verts), {}, explicitBB, {});

    const auto& bb = mesh.GetBoundingBox();
    EXPECT_TRUE(bb.min.x == -2.0f);
    EXPECT_TRUE(bb.min.y == -2.0f);
    EXPECT_TRUE(bb.min.z == -2.0f);
    EXPECT_TRUE(bb.max.x == 2.0f);
    EXPECT_TRUE(bb.max.y == 2.0f);
    EXPECT_TRUE(bb.max.z == 2.0f);
}

TEST(MeshResource, MeshResourceSubMeshes) {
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

    EXPECT_TRUE(mesh.GetSubMeshes().size() == 2);
    EXPECT_TRUE(mesh.GetSubMeshes()[0].indexOffset == 0);
    EXPECT_TRUE(mesh.GetSubMeshes()[0].indexCount == 3);
    EXPECT_TRUE(mesh.GetSubMeshes()[1].indexOffset == 3);
    EXPECT_TRUE(mesh.GetSubMeshes()[1].indexCount == 3);
}

TEST(MeshResource, MeshResourceMove) {
    duct::resource::StaticMeshVertex v0{};
    v0.position = {1.0f, 2.0f, 3.0f};
    v0.normal = {0.0f, 1.0f, 0.0f};
    v0.texCoord0 = {0.5f, 0.5f};
    v0.tangent = {1.0f, 0.0f, 0.0f, 1.0f};

    std::vector<duct::resource::StaticMeshVertex> verts = {v0};
    std::vector<std::uint32_t> indices = {0};

    duct::resource::MeshResource original(std::move(verts), std::move(indices));
    duct::resource::MeshResource moved(std::move(original));

    EXPECT_TRUE(moved.GetVertexCount() == 1);
    EXPECT_TRUE(moved.GetVertices()[0].position.x == 1.0f);
    EXPECT_TRUE(moved.GetVertices()[0].position.y == 2.0f);
    EXPECT_TRUE(moved.GetVertices()[0].position.z == 3.0f);
    EXPECT_TRUE(moved.HasIndices() == true);
    EXPECT_TRUE(moved.GetState() == duct::resource::ResourceState::NotLoaded);
    EXPECT_TRUE(moved.GetRefCount() == 0);
}

TEST(MeshResource, MeshResourceTraits) {
    auto hash = duct::resource::ResourceTraits<duct::resource::MeshResource>::GetTypeHash();
    EXPECT_TRUE(hash == duct::resource::ResourceTypeHash("duct.resource.MeshResource"));

    auto name = duct::resource::ResourceTraits<duct::resource::MeshResource>::GetTypeName();
    EXPECT_TRUE(name == "duct.resource.MeshResource");
}

// --- WriteMeshToBytes tests ---

TEST(MeshResource, WriteMeshToBytesValidHeader) {
    auto result = duct::resource::WriteMeshToBytes(MakeSimpleMesh());
    ASSERT_TRUE(result.IsOk());
    auto& bytes = result.Unwrap();

    // Magic bytes: "DMSH"
    EXPECT_TRUE(bytes[0] == std::byte{0x44});
    EXPECT_TRUE(bytes[1] == std::byte{0x4D});
    EXPECT_TRUE(bytes[2] == std::byte{0x53});
    EXPECT_TRUE(bytes[3] == std::byte{0x48});

    // Version LE: 1
    EXPECT_TRUE(bytes[4] == std::byte{0x01});
    EXPECT_TRUE(bytes[5] == std::byte{0x00});
    EXPECT_TRUE(bytes[6] == std::byte{0x00});
    EXPECT_TRUE(bytes[7] == std::byte{0x00});

    // Flags are 0
    EXPECT_TRUE(bytes[8] == std::byte{0x00});
    EXPECT_TRUE(bytes[9] == std::byte{0x00});
    EXPECT_TRUE(bytes[10] == std::byte{0x00});
    EXPECT_TRUE(bytes[11] == std::byte{0x00});

    // vertexCount LE: 3
    EXPECT_TRUE(bytes[12] == std::byte{0x03});

    // indexCount LE: 3
    EXPECT_TRUE(bytes[16] == std::byte{0x03});

    // subMeshCount: 0
    EXPECT_TRUE(bytes[20] == std::byte{0x00});

    // Reserved 8 bytes are zero
    for (int i = 24; i < 32; ++i) {
        EXPECT_TRUE(bytes[i] == std::byte{0x00});
    }

    // Vertex data starts immediately after the 32-byte header.
    EXPECT_TRUE(bytes[32] == std::byte{0x00});
    EXPECT_TRUE(bytes[44] == std::byte{0x00});
    EXPECT_TRUE(bytes[48] == std::byte{0x00});
    EXPECT_TRUE(bytes[49] == std::byte{0x00});
    EXPECT_TRUE(bytes[50] == std::byte{0x80});
    EXPECT_TRUE(bytes[51] == std::byte{0x3F});

    // AABB is stored after vertex/index/submesh data.
    EXPECT_TRUE(bytes[200] == std::byte{0x00});
    EXPECT_TRUE(bytes[201] == std::byte{0x00});
    EXPECT_TRUE(bytes[202] == std::byte{0x80});
    EXPECT_TRUE(bytes[203] == std::byte{0x3F});
}

// --- LoadFromBytes error tests ---

TEST(MeshResource, LoadFromBytesBadMagic) {
    auto bytes = MakeValidBytes();
    bytes[0] = std::byte{0xFF};
    auto result =
        duct::resource::ResourceTraits<duct::resource::MeshResource>::LoadFromBytes(bytes);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError() == duct::ErrorCode::InvalidData);
}

TEST(MeshResource, LoadFromBytesUnsupportedVersion) {
    auto bytes = MakeValidBytes();
    bytes[4] = std::byte{99};
    auto result =
        duct::resource::ResourceTraits<duct::resource::MeshResource>::LoadFromBytes(bytes);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError() == duct::ErrorCode::InvalidData);
}

TEST(MeshResource, LoadFromBytesNonZeroFlags) {
    auto bytes = MakeValidBytes();
    bytes[8] = std::byte{0x01};
    auto result =
        duct::resource::ResourceTraits<duct::resource::MeshResource>::LoadFromBytes(bytes);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError() == duct::ErrorCode::InvalidData);
}

TEST(MeshResource, LoadFromBytesNonZeroReserved) {
    auto bytes = MakeValidBytes();
    bytes[24] = std::byte{0x01};
    auto result =
        duct::resource::ResourceTraits<duct::resource::MeshResource>::LoadFromBytes(bytes);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError() == duct::ErrorCode::InvalidData);
}

TEST(MeshResource, LoadFromBytesZeroVertices) {
    auto bytes = MakeValidBytes();
    bytes[12] = std::byte{0x00};
    auto result =
        duct::resource::ResourceTraits<duct::resource::MeshResource>::LoadFromBytes(bytes);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError() == duct::ErrorCode::InvalidData);
}

TEST(MeshResource, LoadFromBytesZeroIndices) {
    auto bytes = MakeValidBytes();
    bytes[16] = std::byte{0x00};
    auto result =
        duct::resource::ResourceTraits<duct::resource::MeshResource>::LoadFromBytes(bytes);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError() == duct::ErrorCode::InvalidData);
}

TEST(MeshResource, LoadFromBytesNonTriangleIndexCount) {
    auto bytes = MakeValidBytes();
    bytes[16] = std::byte{0x04};
    auto result =
        duct::resource::ResourceTraits<duct::resource::MeshResource>::LoadFromBytes(bytes);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError() == duct::ErrorCode::InvalidData);
}

TEST(MeshResource, LoadFromBytesTruncatedData) {
    auto bytes = MakeValidBytes();
    auto truncated = std::span<const std::byte>(bytes.data(), bytes.size() / 2);
    auto result =
        duct::resource::ResourceTraits<duct::resource::MeshResource>::LoadFromBytes(truncated);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError() == duct::ErrorCode::InvalidData);
}

TEST(MeshResource, LoadFromBytesRejectsTrailingData) {
    auto bytes = MakeValidBytes();
    bytes.push_back(std::byte{0x00});
    auto result =
        duct::resource::ResourceTraits<duct::resource::MeshResource>::LoadFromBytes(bytes);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError() == duct::ErrorCode::InvalidData);
}

TEST(MeshResource, LoadFromBytesIndexOutOfBounds) {
    auto bytes = MakeValidBytes();
    // Index data starts at offset 32 (header) + 3*48 (vertices) = 176
    // Change first index from 0 to 999
    bytes[176] = std::byte{0xE7};
    bytes[177] = std::byte{0x03};
    auto result =
        duct::resource::ResourceTraits<duct::resource::MeshResource>::LoadFromBytes(bytes);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError() == duct::ErrorCode::InvalidData);
}

TEST(MeshResource, LoadFromBytesBadSubMeshRanges) {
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
        ASSERT_TRUE(result.IsErr());
        EXPECT_TRUE(result.GetError() == duct::ErrorCode::InvalidData);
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
        ASSERT_TRUE(result.IsErr());
        EXPECT_TRUE(result.GetError() == duct::ErrorCode::InvalidData);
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
        ASSERT_TRUE(result.IsErr());
        EXPECT_TRUE(result.GetError() == duct::ErrorCode::InvalidData);
    }
}

TEST(MeshResource, LoadFromBytesNonFiniteVertex) {
    auto bytes = MakeValidBytes();
    // Vertex data at offset 32. Corrupt position.x to NaN.
    bytes[32] = std::byte{0x00};
    bytes[33] = std::byte{0x00};
    bytes[34] = std::byte{0xC0};
    bytes[35] = std::byte{0x7F};
    auto result =
        duct::resource::ResourceTraits<duct::resource::MeshResource>::LoadFromBytes(bytes);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError() == duct::ErrorCode::InvalidData);
}

TEST(MeshResource, LoadFromBytesInvalidAABBMinGtMax) {
    auto bytes = MakeValidBytes();
    // AABB min at offset 188. Set min.x to 2.0 (max.x is 1.0)
    bytes[188] = std::byte{0x00};
    bytes[189] = std::byte{0x00};
    bytes[190] = std::byte{0x00};
    bytes[191] = std::byte{0x40};
    auto result =
        duct::resource::ResourceTraits<duct::resource::MeshResource>::LoadFromBytes(bytes);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError() == duct::ErrorCode::InvalidData);
}

TEST(MeshResource, LoadFromBytesAABBDoesNotContainPositions) {
    auto bytes = MakeValidBytes();
    // AABB max at offset 200. Set max.x = 0.5 (vertex at x=1.0 is outside)
    bytes[200] = std::byte{0x00};
    bytes[201] = std::byte{0x00};
    bytes[202] = std::byte{0x00};
    bytes[203] = std::byte{0x3F};
    auto result =
        duct::resource::ResourceTraits<duct::resource::MeshResource>::LoadFromBytes(bytes);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError() == duct::ErrorCode::InvalidData);
}

// --- Roundtrip tests ---

TEST(MeshResource, MeshResourceRoundtripNoSubMeshes) {
    auto original = MakeSimpleMesh();
    auto writeResult = duct::resource::WriteMeshToBytes(original);
    ASSERT_TRUE(writeResult.IsOk());
    auto& bytes = writeResult.Unwrap();

    auto loadResult =
        duct::resource::ResourceTraits<duct::resource::MeshResource>::LoadFromBytes(bytes);
    ASSERT_TRUE(loadResult.IsOk());
    auto& loaded = loadResult.Unwrap();

    EXPECT_TRUE(loaded.GetVertexCount() == original.GetVertexCount());
    EXPECT_TRUE(loaded.GetIndexCount() == original.GetIndexCount());

    auto origVerts = original.GetVertices();
    auto loadVerts = loaded.GetVertices();
    EXPECT_TRUE(origVerts.size() == loadVerts.size());
    for (std::size_t i = 0; i < origVerts.size(); ++i) {
        EXPECT_TRUE(std::memcmp(&origVerts[i], &loadVerts[i],
                                sizeof(duct::resource::StaticMeshVertex)) == 0);
    }

    auto origIdx = original.GetIndices();
    auto loadIdx = loaded.GetIndices();
    EXPECT_TRUE(origIdx.size() == loadIdx.size());
    for (std::size_t i = 0; i < origIdx.size(); ++i) {
        EXPECT_TRUE(origIdx[i] == loadIdx[i]);
    }

    const auto& origBB = original.GetBoundingBox();
    const auto& loadBB = loaded.GetBoundingBox();
    EXPECT_TRUE(origBB.min.x == loadBB.min.x);
    EXPECT_TRUE(origBB.min.y == loadBB.min.y);
    EXPECT_TRUE(origBB.min.z == loadBB.min.z);
    EXPECT_TRUE(origBB.max.x == loadBB.max.x);
    EXPECT_TRUE(origBB.max.y == loadBB.max.y);
    EXPECT_TRUE(origBB.max.z == loadBB.max.z);

    EXPECT_TRUE(loaded.GetSubMeshes().empty());
}

TEST(MeshResource, MeshResourceRoundtripWithSubMeshes) {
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
    ASSERT_TRUE(writeResult.IsOk());
    auto& bytes = writeResult.Unwrap();

    auto loadResult =
        duct::resource::ResourceTraits<duct::resource::MeshResource>::LoadFromBytes(bytes);
    ASSERT_TRUE(loadResult.IsOk());
    auto& loaded = loadResult.Unwrap();

    EXPECT_TRUE(loaded.GetSubMeshes().size() == 2);
    EXPECT_TRUE(loaded.GetSubMeshes()[0].indexOffset == 0);
    EXPECT_TRUE(loaded.GetSubMeshes()[0].indexCount == 3);
    EXPECT_TRUE(loaded.GetSubMeshes()[0].materialSlot == 42);
    EXPECT_TRUE(loaded.GetSubMeshes()[1].indexOffset == 3);
    EXPECT_TRUE(loaded.GetSubMeshes()[1].indexCount == 3);
    EXPECT_TRUE(loaded.GetSubMeshes()[1].materialSlot == 7);
    EXPECT_TRUE(loaded.GetVertexCount() == 6);
    EXPECT_TRUE(loaded.GetIndexCount() == 6);
}

TEST(MeshResource, MeshResourceRoundtripExplicitAABB) {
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
    ASSERT_TRUE(writeResult.IsOk());
    auto& bytes = writeResult.Unwrap();

    auto loadResult =
        duct::resource::ResourceTraits<duct::resource::MeshResource>::LoadFromBytes(bytes);
    ASSERT_TRUE(loadResult.IsOk());
    auto& loaded = loadResult.Unwrap();

    const auto& bb = loaded.GetBoundingBox();
    EXPECT_TRUE(bb.min.x == 0.0f);
    EXPECT_TRUE(bb.min.y == 0.0f);
    EXPECT_TRUE(bb.min.z == 0.0f);
    EXPECT_TRUE(bb.max.x == 10.0f);
    EXPECT_TRUE(bb.max.y == 10.0f);
    EXPECT_TRUE(bb.max.z == 10.0f);
}

TEST(MeshResource, MeshResourceRegistryLoadDuctMesh) {
    auto tempDir = CreateTempDir();
    auto bytes = MakeValidBytes();
    WriteBinaryFile(tempDir / "triangle.ductmesh", bytes);

    duct::io::VFS vfs;
    SetupVFS(vfs, tempDir);

    duct::resource::ResourceRegistry registry(vfs);
    auto loadResult = registry.Load<duct::resource::MeshResource>("/test/triangle.ductmesh");
    ASSERT_TRUE(loadResult.IsOk());
    auto handle = std::move(loadResult).Unwrap();

    auto getResult = registry.Get<duct::resource::MeshResource>(handle);
    ASSERT_TRUE(getResult.IsOk());
    auto& mesh = std::move(getResult).Unwrap().get();
    EXPECT_TRUE(mesh.GetVertexCount() == 3);
    EXPECT_TRUE(mesh.GetIndexCount() == 3);

    RemoveTempDir(tempDir);
}

TEST(MeshResource, MeshResourceLoadFromBytesError) {
    std::byte dummy[1] = {};
    auto result =
        duct::resource::ResourceTraits<duct::resource::MeshResource>::LoadFromBytes(dummy);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError() == duct::ErrorCode::InvalidData);
    auto msg = result.GetMessage();
    EXPECT_TRUE(msg.find("Data too small") != std::string_view::npos ||
                msg.find("header") != std::string_view::npos);
}
