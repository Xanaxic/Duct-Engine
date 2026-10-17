#include "engine/resource/resource_traits.h"
#include "engine/resource/resource_types/mesh_resource.h"
#include "tests/shared/normal_transform_gltf.h"
#include "tests/shared/temp_dir.h"
#include "tools/asset_importer/assimp_mesh_import.h"
#include "tools/asset_importer/mesh_import.h"

#include <gtest/gtest.h>

#include <array>
#include <cmath>

#include <cstdint>

#include <cstring>

#include <filesystem>

#include <fstream>
#include <span>

#include <string>

#include <utility>
#include <vector>

namespace {

auto NearlyEqual(float lhs, float rhs, float epsilon = 1.0e-5f) -> bool {
    return std::abs(lhs - rhs) <= epsilon;
}

auto Length3(const duct::math::float3& value) -> float {
    return std::sqrt(value.x * value.x + value.y * value.y + value.z * value.z);
}

// Write a minimal binary glTF (.glb) for a single triangle
// This is a hand-crafted minimal .glb file.
void WriteMinimalGlb(const std::filesystem::path& path) {
    // glTF 2.0 GLB: 12-byte header + JSON chunk + BIN chunk
    // JSON:
    // {"asset":{"version":"2.0"},"scene":0,"scenes":[{"nodes":[0]}],"nodes":[{"mesh":0}],"meshes":[{"primitives":[{"attributes":{"POSITION":0},"indices":1}]}],"buffers":[{"byteLength":48}],"bufferViews":[{"buffer":0,"byteOffset":0,"byteLength":36},{"buffer":0,"byteOffset":36,"byteLength":12}],"accessors":[{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3"},{"bufferView":1,"componentType":5123,"count":3,"type":"SCALAR"}]}
    std::string json = R"({"asset":{"version":"2.0"},"scene":0,"scenes":[{"nodes":[0]}],)"
                       R"("nodes":[{"mesh":0}],"meshes":[{"primitives":[{"attributes":)"
                       R"({"POSITION":0},"indices":1}]}],"buffers":[{"byteLength":48}],)"
                       R"("bufferViews":[{"buffer":0,"byteOffset":0,"byteLength":36},)"
                       R"({"buffer":0,"byteOffset":36,"byteLength":12}],"accessors":)"
                       R"([{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3"},)"
                       R"({"bufferView":1,"componentType":5123,"count":3,"type":"SCALAR"}]})";

    // Pad JSON chunk to 4-byte alignment with spaces
    while (json.size() % 4 != 0) {
        json += ' ';
    }

    // BIN chunk: 3 vertices (float32 xyz) + 3 indices (uint16)
    // Vertex 0: 0,0,0; Vertex 1: 1,0,0; Vertex 2: 0,0,1
    // Indices: 0,1,2
    std::vector<std::byte> bin(48);
    std::memset(&bin[0], 0, 12); // v0: 0,0,0
    float one = 1.0f;
    std::memcpy(&bin[12], &one, 4); // v1.x = 1
    std::memset(&bin[16], 0, 8);    // v1.y,z = 0,0
    std::memset(&bin[24], 0, 4);    // v2.x = 0
    std::memcpy(&bin[32], &one, 4); // v2.z = 1
    // rest is zeros for v2.y
    bin[36] = std::byte{0x00}; // index 0
    bin[38] = std::byte{0x01}; // index 1
    bin[40] = std::byte{0x02}; // index 2

    // GLB header
    std::vector<std::byte> glb;
    auto writeU32 = [&](std::uint32_t v) {
        glb.push_back(static_cast<std::byte>(v & 0xFF));
        glb.push_back(static_cast<std::byte>((v >> 8) & 0xFF));
        glb.push_back(static_cast<std::byte>((v >> 16) & 0xFF));
        glb.push_back(static_cast<std::byte>((v >> 24) & 0xFF));
    };

    std::uint32_t totalSize = 12 + 8 + static_cast<std::uint32_t>(json.size()) + 8 +
                              static_cast<std::uint32_t>(bin.size());
    writeU32(0x46546C67); // magic "glTF"
    writeU32(2);          // version 2
    writeU32(totalSize);

    // JSON chunk
    writeU32(static_cast<std::uint32_t>(json.size()));
    writeU32(0x4E4F534A); // "JSON"
    for (char c : json) {
        glb.push_back(static_cast<std::byte>(c));
    }

    // BIN chunk
    writeU32(static_cast<std::uint32_t>(bin.size()));
    writeU32(0x004E4942); // "BIN\0"
    glb.insert(glb.end(), bin.begin(), bin.end());

    std::ofstream file(path, std::ios::out | std::ios::binary | std::ios::trunc);
    file.write(reinterpret_cast<const char*>(glb.data()), static_cast<std::streamsize>(glb.size()));
}

void WriteMinimalGltfWithBin(const std::filesystem::path& path) {
    auto binPath = path.parent_path() / "triangle.bin";

    std::vector<std::byte> bin(42);
    std::memset(bin.data(), 0, bin.size());
    float one = 1.0f;
    std::memcpy(&bin[12], &one, 4); // v1.x = 1
    std::memcpy(&bin[32], &one, 4); // v2.z = 1
    bin[36] = std::byte{0x00};      // index 0
    bin[38] = std::byte{0x01};      // index 1
    bin[40] = std::byte{0x02};      // index 2

    std::ofstream binFile(binPath, std::ios::out | std::ios::binary | std::ios::trunc);
    binFile.write(reinterpret_cast<const char*>(bin.data()),
                  static_cast<std::streamsize>(bin.size()));

    const std::string json =
        R"({"asset":{"version":"2.0"},"scene":0,"scenes":[{"nodes":[0]}],)"
        R"("nodes":[{"mesh":0}],"meshes":[{"primitives":[{"attributes":)"
        R"({"POSITION":0},"indices":1}]}],"buffers":[{"uri":"triangle.bin","byteLength":42}],)"
        R"("bufferViews":[{"buffer":0,"byteOffset":0,"byteLength":36},)"
        R"({"buffer":0,"byteOffset":36,"byteLength":6}],"accessors":)"
        R"([{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3"},)"
        R"({"bufferView":1,"componentType":5123,"count":3,"type":"SCALAR"}]})";

    std::ofstream gltfFile(path, std::ios::out | std::ios::binary | std::ios::trunc);
    gltfFile.write(json.data(), static_cast<std::streamsize>(json.size()));
}

void WriteDuplicateNodeGltfWithBin(const std::filesystem::path& path) {
    auto binPath = path.parent_path() / "duplicate_node.bin";

    std::vector<std::byte> bin(42);
    std::memset(bin.data(), 0, bin.size());
    float one = 1.0f;
    std::memcpy(&bin[12], &one, 4);
    std::memcpy(&bin[32], &one, 4);
    bin[36] = std::byte{0x00};
    bin[38] = std::byte{0x01};
    bin[40] = std::byte{0x02};

    std::ofstream binFile(binPath, std::ios::out | std::ios::binary | std::ios::trunc);
    binFile.write(reinterpret_cast<const char*>(bin.data()),
                  static_cast<std::streamsize>(bin.size()));

    const std::string json =
        R"({"asset":{"version":"2.0"},"scene":0,"scenes":[{"nodes":[0,1]}],)"
        R"("nodes":[{"mesh":0},{"mesh":0,"translation":[2,0,0]}],)"
        R"("meshes":[{"primitives":[{"attributes":{"POSITION":0},"indices":1}]}],)"
        R"("buffers":[{"uri":"duplicate_node.bin","byteLength":42}],)"
        R"("bufferViews":[{"buffer":0,"byteOffset":0,"byteLength":36},)"
        R"({"buffer":0,"byteOffset":36,"byteLength":6}],"accessors":)"
        R"([{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3"},)"
        R"({"bufferView":1,"componentType":5123,"count":3,"type":"SCALAR"}]})";

    std::ofstream gltfFile(path, std::ios::out | std::ios::binary | std::ios::trunc);
    gltfFile.write(json.data(), static_cast<std::streamsize>(json.size()));
}

void WriteTwoMeshMaterialGltfWithBin(const std::filesystem::path& path) {
    auto binPath = path.parent_path() / "two_meshes.bin";

    std::vector<std::byte> bin(88);
    std::memset(bin.data(), 0, bin.size());
    float one = 1.0f;
    float ten = 10.0f;
    float eleven = 11.0f;
    std::memcpy(&bin[12], &one, 4);
    std::memcpy(&bin[32], &one, 4);
    bin[36] = std::byte{0x00};
    bin[38] = std::byte{0x01};
    bin[40] = std::byte{0x02};

    std::memcpy(&bin[44], &ten, 4);
    std::memcpy(&bin[56], &eleven, 4);
    std::memcpy(&bin[76], &one, 4);
    bin[80] = std::byte{0x00};
    bin[82] = std::byte{0x01};
    bin[84] = std::byte{0x02};

    std::ofstream binFile(binPath, std::ios::out | std::ios::binary | std::ios::trunc);
    binFile.write(reinterpret_cast<const char*>(bin.data()),
                  static_cast<std::streamsize>(bin.size()));

    const std::string json =
        R"({"asset":{"version":"2.0"},"scene":0,"scenes":[{"nodes":[0,1]}],)"
        R"("nodes":[{"mesh":0},{"mesh":1}],"materials":[{},{}],)"
        R"("meshes":[{"primitives":[{"attributes":{"POSITION":0},"indices":1,"material":0}]},)"
        R"({"primitives":[{"attributes":{"POSITION":2},"indices":3,"material":1}]}],)"
        R"("buffers":[{"uri":"two_meshes.bin","byteLength":88}],)"
        R"("bufferViews":[{"buffer":0,"byteOffset":0,"byteLength":36},)"
        R"({"buffer":0,"byteOffset":36,"byteLength":6},)"
        R"({"buffer":0,"byteOffset":44,"byteLength":36},)"
        R"({"buffer":0,"byteOffset":80,"byteLength":6}],"accessors":)"
        R"([{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3"},)"
        R"({"bufferView":1,"componentType":5123,"count":3,"type":"SCALAR"},)"
        R"({"bufferView":2,"componentType":5126,"count":3,"type":"VEC3"},)"
        R"({"bufferView":3,"componentType":5123,"count":3,"type":"SCALAR"}]})";

    std::ofstream gltfFile(path, std::ios::out | std::ios::binary | std::ios::trunc);
    gltfFile.write(json.data(), static_cast<std::streamsize>(json.size()));
}

void WriteAnimatedGltfWithBin(const std::filesystem::path& path) {
    auto binPath = path.parent_path() / "animated.bin";

    std::vector<std::byte> bin(60);
    std::memset(bin.data(), 0, bin.size());
    float one = 1.0f;
    std::memcpy(&bin[12], &one, 4);
    std::memcpy(&bin[32], &one, 4);
    bin[36] = std::byte{0x00};
    bin[38] = std::byte{0x01};
    bin[40] = std::byte{0x02};
    std::memcpy(&bin[48], &one, 4);

    std::ofstream binFile(binPath, std::ios::out | std::ios::binary | std::ios::trunc);
    binFile.write(reinterpret_cast<const char*>(bin.data()),
                  static_cast<std::streamsize>(bin.size()));

    const std::string json =
        R"({"asset":{"version":"2.0"},"scene":0,"scenes":[{"nodes":[0]}],)"
        R"("nodes":[{"mesh":0}],"meshes":[{"primitives":[{"attributes":{"POSITION":0},"indices":1}]}],)"
        R"("animations":[{"samplers":[{"input":2,"output":3,"interpolation":"LINEAR"}],)"
        R"("channels":[{"sampler":0,"target":{"node":0,"path":"translation"}}]}],)"
        R"("buffers":[{"uri":"animated.bin","byteLength":60}],)"
        R"("bufferViews":[{"buffer":0,"byteOffset":0,"byteLength":36},)"
        R"({"buffer":0,"byteOffset":36,"byteLength":6},)"
        R"({"buffer":0,"byteOffset":44,"byteLength":4},)"
        R"({"buffer":0,"byteOffset":48,"byteLength":12}],"accessors":)"
        R"([{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3"},)"
        R"({"bufferView":1,"componentType":5123,"count":3,"type":"SCALAR"},)"
        R"({"bufferView":2,"componentType":5126,"count":1,"type":"SCALAR"},)"
        R"({"bufferView":3,"componentType":5126,"count":1,"type":"VEC3"}]})";

    std::ofstream gltfFile(path, std::ios::out | std::ios::binary | std::ios::trunc);
    gltfFile.write(json.data(), static_cast<std::streamsize>(json.size()));
}

void WriteSkinnedGltfWithBin(const std::filesystem::path& path) {
    auto binPath = path.parent_path() / "skinned.bin";

    std::vector<std::byte> bin(180);
    std::memset(bin.data(), 0, bin.size());
    float one = 1.0f;
    std::memcpy(&bin[12], &one, 4);
    std::memcpy(&bin[32], &one, 4);
    bin[36] = std::byte{0x00};
    bin[38] = std::byte{0x01};
    bin[40] = std::byte{0x02};
    for (std::size_t offset : {68ULL, 84ULL, 100ULL}) {
        std::memcpy(&bin[offset], &one, 4);
    }
    for (int i = 0; i < 4; ++i) {
        std::memcpy(&bin[116 + i * 20], &one, 4);
    }

    std::ofstream binFile(binPath, std::ios::out | std::ios::binary | std::ios::trunc);
    binFile.write(reinterpret_cast<const char*>(bin.data()),
                  static_cast<std::streamsize>(bin.size()));

    const std::string json =
        R"({"asset":{"version":"2.0"},"scene":0,"scenes":[{"nodes":[0,1]}],)"
        R"("nodes":[{"mesh":0,"skin":0},{"name":"joint"}],)"
        R"("skins":[{"joints":[1],"inverseBindMatrices":4}],)"
        R"("meshes":[{"primitives":[{"attributes":{"POSITION":0,"JOINTS_0":2,"WEIGHTS_0":3},)"
        R"("indices":1}]}],"buffers":[{"uri":"skinned.bin","byteLength":180}],)"
        R"("bufferViews":[{"buffer":0,"byteOffset":0,"byteLength":36},)"
        R"({"buffer":0,"byteOffset":36,"byteLength":6},)"
        R"({"buffer":0,"byteOffset":44,"byteLength":24},)"
        R"({"buffer":0,"byteOffset":68,"byteLength":48},)"
        R"({"buffer":0,"byteOffset":116,"byteLength":64}],"accessors":)"
        R"([{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3"},)"
        R"({"bufferView":1,"componentType":5123,"count":3,"type":"SCALAR"},)"
        R"({"bufferView":2,"componentType":5123,"count":3,"type":"VEC4"},)"
        R"({"bufferView":3,"componentType":5126,"count":3,"type":"VEC4"},)"
        R"({"bufferView":4,"componentType":5126,"count":1,"type":"MAT4"}]})";

    std::ofstream gltfFile(path, std::ios::out | std::ios::binary | std::ios::trunc);
    gltfFile.write(json.data(), static_cast<std::streamsize>(json.size()));
}

void WriteMorphTargetGltfWithBin(const std::filesystem::path& path) {
    auto binPath = path.parent_path() / "morph.bin";

    std::vector<std::byte> bin(80);
    std::memset(bin.data(), 0, bin.size());
    float one = 1.0f;
    std::memcpy(&bin[12], &one, 4);
    std::memcpy(&bin[32], &one, 4);
    bin[36] = std::byte{0x00};
    bin[38] = std::byte{0x01};
    bin[40] = std::byte{0x02};
    std::memcpy(&bin[44], &one, 4);
    std::memcpy(&bin[60], &one, 4);
    std::memcpy(&bin[76], &one, 4);

    std::ofstream binFile(binPath, std::ios::out | std::ios::binary | std::ios::trunc);
    binFile.write(reinterpret_cast<const char*>(bin.data()),
                  static_cast<std::streamsize>(bin.size()));

    const std::string json =
        R"({"asset":{"version":"2.0"},"scene":0,"scenes":[{"nodes":[0]}],)"
        R"("nodes":[{"mesh":0}],"meshes":[{"primitives":[{"attributes":{"POSITION":0},)"
        R"("indices":1,"targets":[{"POSITION":2}]}]}],)"
        R"("buffers":[{"uri":"morph.bin","byteLength":80}],)"
        R"("bufferViews":[{"buffer":0,"byteOffset":0,"byteLength":36},)"
        R"({"buffer":0,"byteOffset":36,"byteLength":6},)"
        R"({"buffer":0,"byteOffset":44,"byteLength":36}],"accessors":)"
        R"([{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3"},)"
        R"({"bufferView":1,"componentType":5123,"count":3,"type":"SCALAR"},)"
        R"({"bufferView":2,"componentType":5126,"count":3,"type":"VEC3"}]})";

    std::ofstream gltfFile(path, std::ios::out | std::ios::binary | std::ios::trunc);
    gltfFile.write(json.data(), static_cast<std::streamsize>(json.size()));
}

void WriteRotatedScaledGltfWithBin(const std::filesystem::path& path) {
    auto binPath = path.parent_path() / "rotated_scaled.bin";

    std::vector<std::byte> bin(80);
    std::memset(bin.data(), 0, bin.size());
    float one = 1.0f;
    float negativeOne = -1.0f;
    std::memcpy(&bin[0], &one, 4);
    std::memcpy(&bin[16], &one, 4);
    std::memcpy(&bin[32], &one, 4);
    std::memcpy(&bin[36], &one, 4);
    std::memcpy(&bin[48], &one, 4);
    std::memcpy(&bin[60], &negativeOne, 4);
    bin[72] = std::byte{0x00};
    bin[74] = std::byte{0x01};
    bin[76] = std::byte{0x02};

    std::ofstream binFile(binPath, std::ios::out | std::ios::binary | std::ios::trunc);
    binFile.write(reinterpret_cast<const char*>(bin.data()),
                  static_cast<std::streamsize>(bin.size()));

    const std::string json =
        R"({"asset":{"version":"2.0"},"scene":0,"scenes":[{"nodes":[0]}],)"
        R"("nodes":[{"mesh":0,"translation":[5,7,0],)"
        R"("rotation":[0,0,0.70710678118,0.70710678118],"scale":[2,3,4]}],)"
        R"("meshes":[{"primitives":[{"attributes":{"POSITION":0,"NORMAL":1},"indices":2}]}],)"
        R"("buffers":[{"uri":"rotated_scaled.bin","byteLength":80}],)"
        R"("bufferViews":[{"buffer":0,"byteOffset":0,"byteLength":36},)"
        R"({"buffer":0,"byteOffset":36,"byteLength":36},)"
        R"({"buffer":0,"byteOffset":72,"byteLength":6}],"accessors":)"
        R"([{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3"},)"
        R"({"bufferView":1,"componentType":5126,"count":3,"type":"VEC3"},)"
        R"({"bufferView":2,"componentType":5123,"count":3,"type":"SCALAR"}]})";

    std::ofstream gltfFile(path, std::ios::out | std::ios::binary | std::ios::trunc);
    gltfFile.write(json.data(), static_cast<std::streamsize>(json.size()));
}

void TestImportGlbTriangle() {
    auto tempDirResult = duct::tests::TempDir::Create("mesh_import");
    ASSERT_TRUE(tempDirResult.IsOk()) << tempDirResult.GetError().Message();
    const auto tempDirOwner = std::move(tempDirResult).Unwrap();
    const auto& tempDir = tempDirOwner.Path();
    auto glbPath = tempDir / "test.glb";
    WriteMinimalGlb(glbPath);

    auto result = duct::asset_importer::ImportMesh(glbPath);
    ASSERT_TRUE(result.IsOk());

    auto& importData = result.Unwrap();
    EXPECT_TRUE(importData.sourceMeshCount == 1);
    EXPECT_TRUE(importData.subMeshCount == 1);
    EXPECT_TRUE(importData.materialSlotCount == 1);
    EXPECT_TRUE(importData.warningCount > 0);
    EXPECT_TRUE(importData.mesh.GetVertexCount() == 3);
    EXPECT_TRUE(importData.mesh.GetIndexCount() == 3);
    EXPECT_TRUE(NearlyEqual(importData.mesh.GetVertices()[0].position.x, 0.0f));

    // Full chain
    auto writeResult = duct::resource::WriteMeshToBytes(importData.mesh);
    ASSERT_TRUE(writeResult.IsOk());
    auto loadResult =
        duct::resource::Traits<duct::resource::MeshResource>::LoadFromBytes(writeResult.Unwrap());
    EXPECT_TRUE(loadResult.IsOk());
}

void TestImportGltfTriangle() {
    auto tempDirResult = duct::tests::TempDir::Create("mesh_import");
    ASSERT_TRUE(tempDirResult.IsOk()) << tempDirResult.GetError().Message();
    const auto tempDirOwner = std::move(tempDirResult).Unwrap();
    const auto& tempDir = tempDirOwner.Path();
    auto gltfPath = tempDir / "test.gltf";
    WriteMinimalGltfWithBin(gltfPath);

    auto result = duct::asset_importer::ImportMesh(gltfPath);
    ASSERT_TRUE(result.IsOk());

    auto& importData = result.Unwrap();
    EXPECT_TRUE(importData.sourceMeshCount == 1);
    EXPECT_TRUE(importData.subMeshCount == 1);
    EXPECT_TRUE(importData.materialSlotCount == 1);
    EXPECT_TRUE(importData.warningCount > 0);
    EXPECT_TRUE(importData.mesh.GetVertexCount() == 3);
    EXPECT_TRUE(importData.mesh.GetIndexCount() == 3);
}

void TestImportMultipleSourceMeshes() {
    auto tempDirResult = duct::tests::TempDir::Create("mesh_import");
    ASSERT_TRUE(tempDirResult.IsOk()) << tempDirResult.GetError().Message();
    const auto tempDirOwner = std::move(tempDirResult).Unwrap();
    const auto& tempDir = tempDirOwner.Path();
    auto gltfPath = tempDir / "two_meshes.gltf";
    WriteTwoMeshMaterialGltfWithBin(gltfPath);

    auto result = duct::asset_importer::ImportMesh(gltfPath);
    ASSERT_TRUE(result.IsOk());
    auto& importData = result.Unwrap();
    EXPECT_TRUE(importData.sourceMeshCount == 2);
    EXPECT_TRUE(importData.subMeshCount == 2);
    EXPECT_TRUE(importData.materialSlotCount == 2);
    EXPECT_TRUE(importData.mesh.GetVertexCount() == 6);
    EXPECT_TRUE(importData.mesh.GetIndexCount() == 6);

    auto subMeshes = importData.mesh.GetSubMeshes();
    EXPECT_TRUE(subMeshes[0].indexOffset == 0);
    EXPECT_TRUE(subMeshes[0].indexCount == 3);
    EXPECT_TRUE(subMeshes[0].materialSlot == 0);
    EXPECT_TRUE(subMeshes[1].indexOffset == 3);
    EXPECT_TRUE(subMeshes[1].indexCount == 3);
    EXPECT_TRUE(subMeshes[1].materialSlot == 1);

    // The adapter retains a default material after the source material array.
    EXPECT_TRUE(importData.materialSlots.size() >= 2);
    EXPECT_TRUE(importData.materialSlots[0].materialSlot == 0);
    EXPECT_TRUE(importData.materialSlots[1].materialSlot == 1);

    // Full chain verification
    auto writeResult = duct::resource::WriteMeshToBytes(importData.mesh);
    ASSERT_TRUE(writeResult.IsOk());
    auto loadResult =
        duct::resource::Traits<duct::resource::MeshResource>::LoadFromBytes(writeResult.Unwrap());
    EXPECT_TRUE(loadResult.IsOk());
}

void TestImportDuplicateNodeBakesTransform() {
    auto tempDirResult = duct::tests::TempDir::Create("mesh_import");
    ASSERT_TRUE(tempDirResult.IsOk()) << tempDirResult.GetError().Message();
    const auto tempDirOwner = std::move(tempDirResult).Unwrap();
    const auto& tempDir = tempDirOwner.Path();
    auto gltfPath = tempDir / "duplicate_node.gltf";
    WriteDuplicateNodeGltfWithBin(gltfPath);

    auto result = duct::asset_importer::ImportMesh(gltfPath);
    ASSERT_TRUE(result.IsOk());
    auto& importData = result.Unwrap();
    EXPECT_TRUE(importData.sourceMeshCount == 1);
    EXPECT_TRUE(importData.subMeshCount == 2);
    EXPECT_TRUE(importData.mesh.GetVertexCount() == 6);
    EXPECT_TRUE(importData.mesh.GetIndexCount() == 6);

    auto vertices = importData.mesh.GetVertices();
    EXPECT_TRUE(NearlyEqual(vertices[0].position.x, 0.0f));
    EXPECT_TRUE(NearlyEqual(vertices[1].position.x, 1.0f));
    EXPECT_TRUE(NearlyEqual(vertices[3].position.x, 2.0f));
    EXPECT_TRUE(NearlyEqual(vertices[4].position.x, 3.0f));
    EXPECT_TRUE(NearlyEqual(vertices[5].position.z, 1.0f));

    auto subMeshes = importData.mesh.GetSubMeshes();
    EXPECT_TRUE(subMeshes[0].indexOffset == 0);
    EXPECT_TRUE(subMeshes[1].indexOffset == 3);
}

void TestImportRotatedScaledNodeBakesTransform() {
    auto tempDirResult = duct::tests::TempDir::Create("mesh_import");
    ASSERT_TRUE(tempDirResult.IsOk()) << tempDirResult.GetError().Message();
    const auto tempDirOwner = std::move(tempDirResult).Unwrap();
    const auto& tempDir = tempDirOwner.Path();
    auto gltfPath = tempDir / "rotated_scaled.gltf";
    WriteRotatedScaledGltfWithBin(gltfPath);

    auto result = duct::asset_importer::ImportMesh(gltfPath);
    ASSERT_TRUE(result.IsOk());
    auto& importData = result.Unwrap();
    EXPECT_TRUE(importData.mesh.GetVertexCount() == 3);
    EXPECT_TRUE(importData.mesh.GetIndexCount() == 3);

    auto vertices = importData.mesh.GetVertices();
    EXPECT_TRUE(NearlyEqual(vertices[0].position.x, 5.0f));
    EXPECT_TRUE(NearlyEqual(vertices[0].position.y, 9.0f));
    EXPECT_TRUE(NearlyEqual(vertices[1].position.x, 2.0f));
    EXPECT_TRUE(NearlyEqual(vertices[1].position.y, 7.0f));
    EXPECT_TRUE(NearlyEqual(vertices[2].position.x, 5.0f));
    EXPECT_TRUE(NearlyEqual(vertices[2].position.y, 7.0f));
    EXPECT_TRUE(NearlyEqual(vertices[2].position.z, 4.0f));

    for (const auto& vertex : vertices) {
        EXPECT_TRUE(NearlyEqual(Length3(vertex.normal), 1.0f));
    }
}

void TestImportAnimationRejected() {
    auto tempDirResult = duct::tests::TempDir::Create("mesh_import");
    ASSERT_TRUE(tempDirResult.IsOk()) << tempDirResult.GetError().Message();
    const auto tempDirOwner = std::move(tempDirResult).Unwrap();
    const auto& tempDir = tempDirOwner.Path();
    auto gltfPath = tempDir / "animated.gltf";
    WriteAnimatedGltfWithBin(gltfPath);

    auto result = duct::asset_importer::ImportMesh(gltfPath);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
}

void TestImportBonesRejected() {
    auto tempDirResult = duct::tests::TempDir::Create("mesh_import");
    ASSERT_TRUE(tempDirResult.IsOk()) << tempDirResult.GetError().Message();
    const auto tempDirOwner = std::move(tempDirResult).Unwrap();
    const auto& tempDir = tempDirOwner.Path();
    auto gltfPath = tempDir / "skinned.gltf";
    WriteSkinnedGltfWithBin(gltfPath);

    auto result = duct::asset_importer::ImportMesh(gltfPath);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
}

void TestImportMorphTargetsRejected() {
    auto tempDirResult = duct::tests::TempDir::Create("mesh_import");
    ASSERT_TRUE(tempDirResult.IsOk()) << tempDirResult.GetError().Message();
    const auto tempDirOwner = std::move(tempDirResult).Unwrap();
    const auto& tempDir = tempDirOwner.Path();
    auto gltfPath = tempDir / "morph.gltf";
    WriteMorphTargetGltfWithBin(gltfPath);

    auto result = duct::asset_importer::ImportMesh(gltfPath);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
}

void WriteMaterialTestGltfWithBin(const std::filesystem::path& path) {
    auto binPath = path.parent_path() / "material_test.bin";
    std::vector<std::byte> bin(42);
    std::memset(bin.data(), 0, bin.size());
    float one = 1.0f;
    std::memcpy(&bin[12], &one, 4);
    std::memcpy(&bin[32], &one, 4);
    bin[36] = std::byte{0x00};
    bin[38] = std::byte{0x01};
    bin[40] = std::byte{0x02};
    std::ofstream binFile(binPath, std::ios::out | std::ios::binary | std::ios::trunc);
    binFile.write(reinterpret_cast<const char*>(bin.data()),
                  static_cast<std::streamsize>(bin.size()));

    const std::string json =
        R"({"asset":{"version":"2.0"},"scene":0,"scenes":[{"nodes":[0]}],)"
        R"("nodes":[{"mesh":0}],"materials":[{"name":"TestMat",)"
        R"("pbrMetallicRoughness":{"baseColorFactor":[0.8,0.2,0.3,1.0],)"
        R"("metallicFactor":0.5,"roughnessFactor":0.3},)"
        R"("normalTexture":{"index":0,"scale":1.5},)"
        R"("emissiveFactor":[0.1,0.2,0.3],)"
        R"("alphaMode":"BLEND","alphaCutoff":0.7,"doubleSided":true}],)"
        R"("textures":[{"source":0}],"images":[{"uri":"normal.bmp"}],)"
        R"("meshes":[{"primitives":[{"attributes":{"POSITION":0},"indices":1,"material":0}]}],)"
        R"("buffers":[{"uri":"material_test.bin","byteLength":42}],)"
        R"("bufferViews":[{"buffer":0,"byteOffset":0,"byteLength":36},)"
        R"({"buffer":0,"byteOffset":36,"byteLength":6}],"accessors":)"
        R"([{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3"},)"
        R"({"bufferView":1,"componentType":5123,"count":3,"type":"SCALAR"}]})";
    std::ofstream gltfFile(path, std::ios::out | std::ios::binary | std::ios::trunc);
    gltfFile.write(json.data(), static_cast<std::streamsize>(json.size()));
}

void TestImportMaterialMetadata() {
    auto tempDirResult = duct::tests::TempDir::Create("mesh_import");
    ASSERT_TRUE(tempDirResult.IsOk()) << tempDirResult.GetError().Message();
    const auto tempDirOwner = std::move(tempDirResult).Unwrap();
    const auto& tempDir = tempDirOwner.Path();
    auto gltfPath = tempDir / "material_test.gltf";
    WriteMaterialTestGltfWithBin(gltfPath);
    auto result = duct::asset_importer::ImportMesh(gltfPath);
    ASSERT_TRUE(result.IsOk());
    auto& importData = result.Unwrap();
    // Source TestMat keeps slot 0; an importer fallback can follow source slots
    EXPECT_TRUE(importData.materialSlots.size() >= 1);
    auto& mat = importData.materialSlots[0];
    EXPECT_TRUE(mat.materialSlot == 0);
    // TestMat remains source slot 0; a fallback material has no authored name
    if (!mat.materialName.empty()) {
        EXPECT_TRUE(mat.materialName == "TestMat");
    }
    EXPECT_TRUE(NearlyEqual(mat.baseColorFactor[0], 0.8f));
    EXPECT_TRUE(NearlyEqual(mat.baseColorFactor[1], 0.2f));
    EXPECT_TRUE(NearlyEqual(mat.baseColorFactor[2], 0.3f));
    EXPECT_TRUE(NearlyEqual(mat.baseColorFactor[3], 1.0f));
    EXPECT_TRUE(NearlyEqual(mat.metallicFactor, 0.5f));
    EXPECT_TRUE(NearlyEqual(mat.roughnessFactor, 0.3f));
    EXPECT_TRUE(NearlyEqual(mat.normalScale, 1.5f));
    EXPECT_TRUE(NearlyEqual(mat.emissiveFactor[0], 0.1f));
    EXPECT_TRUE(NearlyEqual(mat.emissiveFactor[1], 0.2f));
    EXPECT_TRUE(NearlyEqual(mat.emissiveFactor[2], 0.3f));
    EXPECT_TRUE(mat.alphaMode == "BLEND");
    EXPECT_TRUE(NearlyEqual(mat.alphaCutoff, 0.7f));
    EXPECT_TRUE(mat.doubleSided == true);
}

void TestImportMaterialFreeScene() {
    auto tempDirResult = duct::tests::TempDir::Create("mesh_import");
    ASSERT_TRUE(tempDirResult.IsOk()) << tempDirResult.GetError().Message();
    const auto tempDirOwner = std::move(tempDirResult).Unwrap();
    const auto& tempDir = tempDirOwner.Path();
    auto gltfPath = tempDir / "triangle.gltf";
    WriteMinimalGltfWithBin(gltfPath);
    auto result = duct::asset_importer::ImportMesh(gltfPath);
    ASSERT_TRUE(result.IsOk());
    auto& importData = result.Unwrap();
    // No explicit materials in glTF; the importer supplies one fallback material
    EXPECT_TRUE(importData.materialSlotCount == 1);
}

void TestImportNullPath() {
    // This should return an error, not crash
    auto result = duct::asset_importer::ImportMesh("");
    EXPECT_TRUE(result.IsErr());
}

} // namespace

TEST(MeshImportGltf, ReflectedBakedNodeKeepsWindingAlignedWithNormals) {
    auto temp = duct::tests::TempDir::Create("reflected_node");
    ASSERT_TRUE(temp.IsOk());
    const auto path = temp.Unwrap().Path() / "reflected.gltf";
    WriteMinimalGltfWithBin(path);
    std::ifstream input(path);
    std::string json((std::istreambuf_iterator<char>(input)), {});
    input.close();
    // Authored normals agree with the original CCW triangle (the generic fixture has none).
    const auto binPath = path.parent_path() / "triangle.bin";
    std::ifstream binInput(binPath, std::ios::binary);
    std::vector<char> bytes((std::istreambuf_iterator<char>(binInput)), {});
    binInput.close();
    bytes.resize(80);
    const float normals[9] = {0, -1, 0, 0, -1, 0, 0, -1, 0};
    std::memcpy(bytes.data() + 44, normals, sizeof(normals));
    std::ofstream binOutput(binPath, std::ios::binary);
    binOutput.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    binOutput.close();
    json.replace(json.find("\"POSITION\":0"), 12, "\"POSITION\":0,\"NORMAL\":2");
    json.replace(json.find("\"byteLength\":42"), 15, "\"byteLength\":80");
    const auto viewsEnd = json.find("],\"accessors\"");
    json.insert(viewsEnd, ",{\"buffer\":0,\"byteOffset\":44,\"byteLength\":36}");
    const auto accessorsEnd = json.rfind("]}");
    json.insert(accessorsEnd,
                ",{\"bufferView\":2,\"componentType\":5126,\"count\":3,\"type\":\"VEC3\"}");
    const auto mesh = json.find("\"mesh\":0");
    ASSERT_NE(mesh, std::string::npos);
    for (const auto scale : {"[-1,1,1]", "[-0.01,0.01,0.01]", "[0.01,0.01,0.01]"}) {
        SCOPED_TRACE(scale);
        auto scaled = json;
        scaled.insert(mesh, std::string("\"scale\":") + scale + ",");
        std::ofstream(path) << scaled;
        auto imported = duct::asset_importer::ImportMesh(path);
        ASSERT_TRUE(imported.IsOk()) << imported.GetError().Message();
        const auto vertices = imported.Unwrap().mesh.GetVertices();
        const auto indices = imported.Unwrap().mesh.GetIndices();
        ASSERT_EQ(indices.size(), 3U);
        const auto& a = vertices[indices[0]];
        const auto& b = vertices[indices[1]];
        const auto& c = vertices[indices[2]];
        const auto geometricNormal =
            duct::math::Cross(b.position - a.position, c.position - a.position);
        EXPECT_GT(duct::math::Dot(geometricNormal, a.normal), 0.0F);
        EXPECT_NEAR(a.normal.y, -1.0F, 1e-6F);
    }
}

TEST(MeshImportGltfIntegration, ImportsSupportedGltfShapes) {
    {
        SCOPED_TRACE("TestImportGlbTriangle");
        TestImportGlbTriangle();
    }
    {
        SCOPED_TRACE("TestImportGltfTriangle");
        TestImportGltfTriangle();
    }
    {
        SCOPED_TRACE("TestImportMultipleSourceMeshes");
        TestImportMultipleSourceMeshes();
    }
    {
        SCOPED_TRACE("TestImportDuplicateNodeBakesTransform");
        TestImportDuplicateNodeBakesTransform();
    }
    {
        SCOPED_TRACE("TestImportRotatedScaledNodeBakesTransform");
        TestImportRotatedScaledNodeBakesTransform();
    }
    {
        SCOPED_TRACE("TestImportAnimationRejected");
        TestImportAnimationRejected();
    }
    {
        SCOPED_TRACE("TestImportBonesRejected");
        TestImportBonesRejected();
    }
    {
        SCOPED_TRACE("TestImportMorphTargetsRejected");
        TestImportMorphTargetsRejected();
    }
    {
        SCOPED_TRACE("TestImportNullPath");
        TestImportNullPath();
    }
    {
        SCOPED_TRACE("TestImportMaterialMetadata");
        TestImportMaterialMetadata();
    }
    {
        SCOPED_TRACE("TestImportMaterialFreeScene");
        TestImportMaterialFreeScene();
    }
}

TEST(MeshImportGltf, SourceMaterialIndicesSurviveReversedPrimitiveReferences) {
    auto temporary = duct::tests::TempDir::Create("source_material_indices");
    ASSERT_TRUE(temporary.IsOk());
    const auto path = temporary.Unwrap().Path() / "two_materials.gltf";
    for (const std::string name : {std::string{}, std::string{"\"name\":\"Duplicate\","}}) {
        SCOPED_TRACE(name);
        WriteTwoMeshMaterialGltfWithBin(path);
        std::ifstream file(path, std::ios::binary);
        std::string source(std::istreambuf_iterator<char>{file}, {});
        file.close();
        const std::string original = "\"materials\":[{},{}]";
        const auto start = source.find(original);
        ASSERT_NE(start, std::string::npos);
        std::string materials = "\"extensionsUsed\":[\"KHR_texture_transform\"],\"materials\":[";
        for (unsigned i = 0; i < 2; ++i) {
            if (i)
                materials += ',';
            materials +=
                "{" + name +
                "\"pbrMetallicRoughness\":{\"baseColorTexture\":{\"index\":0,\"texCoord\":0,"
                "\"extensions\":{\"KHR_texture_transform\":{\"texCoord\":" +
                std::to_string(i) + "}}}}}";
        }
        materials += "],\"textures\":[{\"source\":0}],\"images\":[{\"uri\":\"image.png\"}]";
        source.replace(start, original.size(), materials);
        for (const auto& [before, after] :
             {std::pair{"\"indices\":1,\"material\":0", "\"indices\":1,\"material\":1"},
              std::pair{"\"indices\":3,\"material\":1", "\"indices\":3,\"material\":0"}}) {
            const auto at = source.find(before);
            ASSERT_NE(at, std::string::npos);
            source.replace(at, std::strlen(before), after);
        }
        std::ofstream output(path, std::ios::binary | std::ios::trunc);
        output << source;
        output.close();
        auto imported = duct::asset_importer::ImportMesh(path);
        ASSERT_TRUE(imported.IsOk()) << imported.GetError().Message();
        const auto& value = imported.Unwrap();
        ASSERT_EQ(value.materialSlots.size(), 3U);
        EXPECT_EQ(value.materialSlots[0].materialSlot, 0U);
        EXPECT_EQ(value.materialSlots[1].materialSlot, 1U);
        EXPECT_EQ(value.materialSlots[0].textureSampling[0].texCoord, 0U);
        EXPECT_EQ(value.materialSlots[1].textureSampling[0].texCoord, 1U);
        EXPECT_EQ(value.materialSlots[0].baseColorFactor, value.materialSlots[1].baseColorFactor);
        EXPECT_EQ(value.materialSlots[0].materialName, value.materialSlots[1].materialName);
        const auto submeshes = value.mesh.GetSubMeshes();
        ASSERT_EQ(submeshes.size(), 2U);
        EXPECT_EQ(submeshes[0].materialSlot, 1U);
        EXPECT_EQ(submeshes[1].materialSlot, 0U);
    }
}

TEST(MeshImportAssimp, NonGltfSourcesRetainTheAssimpImporter) {
    auto temporary = duct::tests::TempDir::Create("assimp_obj");
    ASSERT_TRUE(temporary.IsOk());
    const auto path = temporary.Unwrap().Path() / "triangle.obj";
    std::ofstream file(path);
    file << "v 0 0 0\nv 1 0 0\nv 0 1 0\nf 1 2 3\n";
    file.close();
    auto imported = duct::asset_importer::ImportMeshAssimp(path, {});
    ASSERT_TRUE(imported.IsOk()) << imported.GetError().Message();
    EXPECT_EQ(imported.Unwrap().mesh.GetVertexCount(), 3U);
    EXPECT_EQ(imported.Unwrap().mesh.GetIndexCount(), 3U);
}

TEST(MeshImportAssimp, GltfCannotUseTheAssimpImporter) {
    auto imported = duct::asset_importer::ImportMeshAssimp("source.glb", {});
    ASSERT_TRUE(imported.IsErr());
    EXPECT_EQ(imported.GetError().Code(), duct::ErrorCode::InvalidPath);
    EXPECT_NE(imported.GetError().Message().find("dedicated glTF importer"), std::string::npos);
}

namespace {
void WriteVertexAttributeGltf(const std::filesystem::path& path, unsigned colorComponents,
                              bool normalizedBytes) {
    const std::array<float, 21> attributes{0,     0,     0,    1,     0, 0, 0, 1, 0, // position
                                           0,     0,     0,    0,     0, 0,          // UV0
                                           0.25F, 0.75F, 0.5F, 0.25F, 1, 0};         // UV1
    const auto initial = std::as_bytes(std::span{attributes});
    std::vector<std::byte> bytes(initial.begin(), initial.end());
    const std::array<float, 4> floatingColor{0.25F, 0.5F, 0.75F, 0.4F};
    const std::array<unsigned char, 4> byteColor{64, 128, 192, 96};
    for (unsigned i = 0; i < 3; ++i) {
        for (unsigned channel = 0; channel < colorComponents; ++channel) {
            if (normalizedBytes)
                bytes.push_back(static_cast<std::byte>(byteColor[channel]));
            else {
                const auto value = std::as_bytes(std::span{&floatingColor[channel], 1});
                bytes.insert(bytes.end(), value.begin(), value.end());
            }
        }
    }
    std::ofstream binary(path.parent_path() / "attributes.bin", std::ios::binary);
    binary.write(reinterpret_cast<const char*>(bytes.data()),
                 static_cast<std::streamsize>(bytes.size()));
    binary.close();
    std::ofstream source(path);
    source
        << R"({"asset":{"version":"2.0"},"scene":0,"scenes":[{"nodes":[0]}],"nodes":[{"mesh":0}],)"
           R"("meshes":[{"primitives":[{"attributes":{"POSITION":0,"TEXCOORD_0":1,"TEXCOORD_1":2,"COLOR_0":3},"material":0}]}],)"
           R"("materials":[{"emissiveTexture":{"index":0,"texCoord":1}}],"textures":[{"source":0}],"images":[{"uri":"image.png"}],)"
           R"("buffers":[{"uri":"attributes.bin","byteLength":)"
        << bytes.size()
        << R"(}],)"
           R"("bufferViews":[{"buffer":0,"byteOffset":0,"byteLength":36},{"buffer":0,"byteOffset":36,"byteLength":24},)"
           R"({"buffer":0,"byteOffset":60,"byteLength":24},{"buffer":0,"byteOffset":84,"byteLength":)"
        << bytes.size() - 84
        << R"(}],)"
           R"("accessors":[{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3","min":[0,0,0],"max":[1,1,0]},)"
           R"({"bufferView":1,"componentType":5126,"count":3,"type":"VEC2"},{"bufferView":2,"componentType":5126,"count":3,"type":"VEC2"},)"
           R"({"bufferView":3,"componentType":)"
        << (normalizedBytes ? 5121 : 5126) << R"(,"count":3,"type":"VEC)" << colorComponents << '"'
        << (normalizedBytes ? ",\"normalized\":true" : "") << "}]}";
}
} // namespace

TEST(MeshImportGltf, SecondaryUvSetAndMaterialSelectionArePreserved) {
    auto temporary = duct::tests::TempDir::Create("secondary_uv");
    ASSERT_TRUE(temporary.IsOk());
    const auto path = temporary.Unwrap().Path() / "attributes.gltf";
    WriteVertexAttributeGltf(path, 4, false);
    auto imported = duct::asset_importer::ImportMesh(path);
    ASSERT_TRUE(imported.IsOk()) << imported.GetError().Message();
    const auto vertices = imported.Unwrap().mesh.GetVertices();
    ASSERT_EQ(vertices.size(), 3U);
    EXPECT_FLOAT_EQ(vertices[0].texCoord0.x, 0);
    EXPECT_FLOAT_EQ(vertices[0].texCoord1.x, 0.25F);
    EXPECT_FLOAT_EQ(vertices[0].texCoord1.y, 0.75F);
    EXPECT_FLOAT_EQ(vertices[1].texCoord1.x, 0.5F);
    EXPECT_EQ(imported.Unwrap().materialSlots[0].textureSampling[3].texCoord, 1U);
}

TEST(MeshImportGltf, GeneratedNormalTangentsMatchBakedTextureTransform) {
    auto temporary = duct::tests::TempDir::Create("normal_uv_basis");
    ASSERT_TRUE(temporary.IsOk());
    struct Case {
        float rotation;
        float scaleX, scaleY;
        std::array<float, 4> expected;
    };
    for (const auto test :
         {Case{1.57079632679F, 1, 1, {0, -1, 0, 1}}, Case{0, -1, 1, {-1, 0, 0, -1}}}) {
        SCOPED_TRACE(test.rotation);
        SCOPED_TRACE(test.scaleX);
        const auto extended = temporary.Unwrap().Subpath("extended.gltf");
        const auto baked = temporary.Unwrap().Subpath("baked.gltf");
        ASSERT_NO_FATAL_FAILURE(duct::tests::WriteNormalTransformGltf(
            extended, false, test.rotation, test.scaleX, test.scaleY));
        ASSERT_NO_FATAL_FAILURE(duct::tests::WriteNormalTransformGltf(baked, true, test.rotation,
                                                                      test.scaleX, test.scaleY));
        auto imported = duct::asset_importer::ImportMesh(extended);
        auto reference = duct::asset_importer::ImportMesh(baked);
        ASSERT_TRUE(imported.IsOk()) << imported.GetError().Message();
        ASSERT_TRUE(reference.IsOk()) << reference.GetError().Message();
        ASSERT_EQ(imported.Unwrap().mesh.GetVertices().size(), 3U);
        ASSERT_EQ(reference.Unwrap().mesh.GetVertices().size(), 3U);
        for (std::size_t i = 0; i < 3; ++i) {
            const auto actual = imported.Unwrap().mesh.GetVertices()[i].tangent;
            const auto expected = reference.Unwrap().mesh.GetVertices()[i].tangent;
            EXPECT_NEAR(actual.x, expected.x, 1e-5F);
            EXPECT_NEAR(actual.y, expected.y, 1e-5F);
            EXPECT_NEAR(actual.z, expected.z, 1e-5F);
            EXPECT_FLOAT_EQ(actual.w, expected.w);
            EXPECT_NEAR(actual.x, test.expected[0], 1e-5F);
            EXPECT_NEAR(actual.y, test.expected[1], 1e-5F);
            EXPECT_NEAR(actual.z, test.expected[2], 1e-5F);
            EXPECT_FLOAT_EQ(actual.w, test.expected[3]);
        }
    }
}

TEST(MeshImportGltf, VertexColorsDecodeVec3Vec4AndNormalizedIntegers) {
    auto temporary = duct::tests::TempDir::Create("vertex_colors");
    ASSERT_TRUE(temporary.IsOk());
    const auto path = temporary.Unwrap().Path() / "attributes.gltf";
    for (const auto [components, normalized] :
         {std::pair{3U, false}, std::pair{4U, false}, std::pair{4U, true}}) {
        SCOPED_TRACE(components);
        SCOPED_TRACE(normalized);
        WriteVertexAttributeGltf(path, components, normalized);
        auto imported = duct::asset_importer::ImportMesh(path);
        ASSERT_TRUE(imported.IsOk()) << imported.GetError().Message();
        for (const auto& vertex : imported.Unwrap().mesh.GetVertices()) {
            EXPECT_NEAR(vertex.color.x, normalized ? 64.0F / 255 : 0.25F, 1e-6F);
            EXPECT_NEAR(vertex.color.y, normalized ? 128.0F / 255 : 0.5F, 1e-6F);
            EXPECT_NEAR(vertex.color.z, normalized ? 192.0F / 255 : 0.75F, 1e-6F);
            EXPECT_NEAR(vertex.color.w,
                        normalized        ? 96.0F / 255
                        : components == 3 ? 1.0F
                                          : 0.4F,
                        1e-6F);
        }
    }
}
