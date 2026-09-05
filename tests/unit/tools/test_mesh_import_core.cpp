#include "engine/resource/resource_types/mesh_resource.h"
#include "tools/asset_importer/mesh_import.h"

#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <gtest/gtest.h>
#include <string>
#include <vector>

#ifdef _WIN32
#include <process.h>
#else
#include <unistd.h>
#endif

namespace {

auto GetProcessIdForTempDir() -> int {
#ifdef _WIN32
    return _getpid();
#else
    return getpid();
#endif
}

auto CreateTempDir() -> std::filesystem::path {
    static std::uint32_t counter = 0;
    auto dir = std::filesystem::temp_directory_path() /
               ("duct_test_core_" + std::to_string(GetProcessIdForTempDir()) + "_" +
                std::to_string(counter++));
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
    std::filesystem::create_directories(dir);
    return dir;
}

void RemoveTempDir(const std::filesystem::path& dir) {
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
}

// Write a minimal GLB file with a single triangle (position + indices)
void WriteMinimalGlb(const std::filesystem::path& path) {
    std::string json = R"({"asset":{"version":"2.0"},"scene":0,"scenes":[{"nodes":[0]}],)"
                       R"("nodes":[{"mesh":0}],"meshes":[{"primitives":[{"attributes":)"
                       R"({"POSITION":0},"indices":1}]}],"buffers":[{"byteLength":48}],)"
                       R"("bufferViews":[{"buffer":0,"byteOffset":0,"byteLength":36},)"
                       R"({"buffer":0,"byteOffset":36,"byteLength":12}],"accessors":)"
                       R"([{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3"},)"
                       R"({"bufferView":1,"componentType":5125,"count":3,"type":"SCALAR"}]})";
    while (json.size() % 4 != 0)
        json += ' ';

    std::vector<std::byte> bin(48, std::byte{0});
    float one = 1.0f;
    std::memcpy(&bin[12], &one, 4); // v1.x = 1.0
    std::memcpy(&bin[32], &one, 4); // v2.z = 1.0
    // indices at offset 36: 0,1,2 as uint32 LE
    bin[40] = std::byte{0x01}; // idx[1]=1
    bin[44] = std::byte{0x02}; // idx[2]=2

    std::vector<std::byte> glb;
    auto w32 = [&](std::uint32_t v) {
        glb.push_back(static_cast<std::byte>(v & 0xFF));
        glb.push_back(static_cast<std::byte>((v >> 8) & 0xFF));
        glb.push_back(static_cast<std::byte>((v >> 16) & 0xFF));
        glb.push_back(static_cast<std::byte>((v >> 24) & 0xFF));
    };
    std::uint32_t totalSize = 12 + 8 + static_cast<std::uint32_t>(json.size()) + 8 + 48;
    w32(0x46546C67);
    w32(2);
    w32(totalSize);
    w32(static_cast<uint32_t>(json.size()));
    w32(0x4E4F534A);
    for (char c : json)
        glb.push_back(static_cast<std::byte>(c));
    w32(48);
    w32(0x004E4942);
    glb.insert(glb.end(), bin.begin(), bin.end());

    std::ofstream file(path, std::ios::out | std::ios::binary | std::ios::trunc);
    file.write(reinterpret_cast<const char*>(glb.data()), static_cast<std::streamsize>(glb.size()));
}

TEST(MeshImportCore, ImportMeshMinimalGlb) {
    auto tempDir = CreateTempDir();
    auto glbPath = tempDir / "test.glb";
    WriteMinimalGlb(glbPath);

    auto result = duct::asset_importer::ImportMesh(glbPath);
    if (result.IsErr()) {
        std::fprintf(stderr, "Import error: %s\n",
                     std::string(result.GetError().Message()).c_str());
    }
    ASSERT_TRUE(result.IsOk());

    auto& importData = result.Unwrap();
    auto& mesh = importData.mesh;

    EXPECT_TRUE(mesh.GetVertexCount() == 3);
    EXPECT_TRUE(importData.sourceMeshCount == 1);
    EXPECT_TRUE(importData.subMeshCount == 1);
    EXPECT_TRUE(importData.materialSlotCount == 1);
    EXPECT_TRUE(importData.warningCount > 0);
    // Minimal GLB has no normals/UVs/tangents, so structured warnings should exist
    EXPECT_TRUE(!importData.warnings.empty());
    EXPECT_TRUE(importData.warnings.size() == importData.warningCount);

    // Full chain: ImportMesh -> WriteMeshToBytes -> LoadFromBytes
    auto writeResult = duct::resource::WriteMeshToBytes(mesh);
    ASSERT_TRUE(writeResult.IsOk());
    auto& bytes = writeResult.Unwrap();

    auto loadResult =
        duct::resource::ResourceTraits<duct::resource::MeshResource>::LoadFromBytes(bytes);
    EXPECT_TRUE(loadResult.IsOk());

    RemoveTempDir(tempDir);
}

TEST(MeshImportCore, ImportMeshUnsupportedExtension) {
    auto result = duct::asset_importer::ImportMesh("test.fbx");
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidPath);
}

TEST(MeshImportCore, ImportMeshFileNotFound) {
    auto result = duct::asset_importer::ImportMesh("nonexistent_file.gltf");
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::FileNotFound);
}

TEST(MeshImportCore, ImportMeshExtensionCaseInsensitive) {
    auto tempDir = CreateTempDir();
    auto glbPath = tempDir / "test.GLB";
    WriteMinimalGlb(glbPath);

    auto result = duct::asset_importer::ImportMesh(glbPath);
    // Should get past extension check; actual import result depends on Assimp
    if (result.IsErr()) {
        // Must NOT be "Unsupported source extension"
        auto msg = std::string(result.GetError().Message());
        EXPECT_TRUE(msg.find("Unsupported source extension") == std::string::npos);
    }

    RemoveTempDir(tempDir);
}

TEST(MeshImportCore, ImportVertexCapEnforced) {
    auto tempDir = CreateTempDir();
    auto glbPath = tempDir / "test.glb";
    WriteMinimalGlb(glbPath);

    duct::asset_importer::MeshImportOptions options;
    options.maxVertices = 1;
    auto result = duct::asset_importer::ImportMesh(glbPath, options);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
    auto msg = std::string(result.GetError().Message());
    EXPECT_TRUE(msg.find("vertex count exceeds cap") != std::string::npos);

    RemoveTempDir(tempDir);
}

TEST(MeshImportCore, ImportIndexCapEnforced) {
    auto tempDir = CreateTempDir();
    auto glbPath = tempDir / "test.glb";
    WriteMinimalGlb(glbPath);

    duct::asset_importer::MeshImportOptions options;
    options.maxIndices = 1;
    auto result = duct::asset_importer::ImportMesh(glbPath, options);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
    auto msg = std::string(result.GetError().Message());
    EXPECT_TRUE(msg.find("index count exceeds cap") != std::string::npos);

    RemoveTempDir(tempDir);
}

TEST(MeshImportCore, ImportWarningCapEnforced) {
    auto tempDir = CreateTempDir();
    auto glbPath = tempDir / "test.glb";
    WriteMinimalGlb(glbPath);

    duct::asset_importer::MeshImportOptions options;
    options.maxWarnings = 2;
    auto result = duct::asset_importer::ImportMesh(glbPath, options);
    ASSERT_TRUE(result.IsOk());

    auto& importData = result.Unwrap();
    EXPECT_TRUE(importData.warnings.size() <= 2);
    EXPECT_TRUE(importData.warnings.size() == importData.warningCount);

    // The last warning should be the suppression message
    bool hasSuppression = false;
    for (const auto& w : importData.warnings) {
        if (w.message.find("suppressed") != std::string::npos) {
            hasSuppression = true;
            break;
        }
    }
    EXPECT_TRUE(hasSuppression);

    RemoveTempDir(tempDir);
}

TEST(MeshImportCore, ImportZeroCapsInvalid) {
    auto tempDir = CreateTempDir();
    auto glbPath = tempDir / "test.glb";
    WriteMinimalGlb(glbPath);

    duct::asset_importer::MeshImportOptions options;
    options.maxVertices = 0;
    auto result = duct::asset_importer::ImportMesh(glbPath, options);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);

    RemoveTempDir(tempDir);
}

void WriteTextFile(const std::filesystem::path& path, const std::string& content) {
    std::ofstream file(path, std::ios::out | std::ios::binary | std::ios::trunc);
    file.write(content.data(), static_cast<std::streamsize>(content.size()));
}

// Test: Draco in extensionsRequired is rejected before Assimp (preflight).
// The glTF file does not need valid geometry data — the preflight rejects it
// before Assimp is invoked.
TEST(MeshImportCore, ImportDracoRequiredRejectedGltf) {
    auto tempDir = CreateTempDir();
    auto gltfPath = tempDir / "draco_required.gltf";
    std::string json = R"({"asset":{"version":"2.0"},"extensionsRequired":[)"
                       R"("KHR_draco_mesh_compression"],"scene":0,"scenes":[{"nodes":[0]}],)"
                       R"("nodes":[{"mesh":0}],"meshes":[{"primitives":[{"attributes":)"
                       R"({"POSITION":0},"indices":1}]}]})";
    WriteTextFile(gltfPath, json);

    auto result = duct::asset_importer::ImportMesh(gltfPath);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
    auto msg = std::string(result.GetError().Message());
    EXPECT_TRUE(msg.find("KHR_draco_mesh_compression") != std::string::npos);
    EXPECT_TRUE(msg.find("Required") != std::string::npos ||
                msg.find("draco") != std::string::npos);

    RemoveTempDir(tempDir);
}

// Test: Draco at primitive level is rejected before Assimp (preflight).
TEST(MeshImportCore, ImportDracoPrimitiveRejectedGltf) {
    auto tempDir = CreateTempDir();
    auto gltfPath = tempDir / "draco_primitive.gltf";
    std::string json =
        R"({"asset":{"version":"2.0"},"scene":0,"scenes":[{"nodes":[0]}],)"
        R"("nodes":[{"mesh":0}],"meshes":[{"primitives":[)"
        R"({"attributes":{"POSITION":0},"indices":1,)"
        R"("extensions":{"KHR_draco_mesh_compression":{"bufferView":0,"attributes":{"POSITION":0}}}},)"
        R"({"attributes":{"POSITION":0}}]}]})";
    WriteTextFile(gltfPath, json);

    auto result = duct::asset_importer::ImportMesh(gltfPath);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
    auto msg = std::string(result.GetError().Message());
    EXPECT_TRUE(msg.find("KHR_draco_mesh_compression") != std::string::npos);

    RemoveTempDir(tempDir);
}

// Test: Draco in extensionsUsed only produces a warning, not a failure.
// This test needs valid geometry since the import continues to Assimp.
TEST(MeshImportCore, ImportDracoUsedOnlyWarnsGltf) {
    auto tempDir = CreateTempDir();
    auto binPath = tempDir / "draco_used.bin";
    std::vector<std::byte> bin(42);
    std::memset(bin.data(), 0, bin.size());
    float one = 1.0f;
    std::memcpy(&bin[12], &one, 4);
    std::memcpy(&bin[32], &one, 4);
    bin[36] = std::byte{0x00};
    bin[38] = std::byte{0x01};
    bin[40] = std::byte{0x02};
    {
        std::ofstream f(binPath, std::ios::out | std::ios::binary | std::ios::trunc);
        f.write(reinterpret_cast<const char*>(bin.data()),
                static_cast<std::streamsize>(bin.size()));
    }

    auto gltfPath = tempDir / "draco_used.gltf";
    std::string json =
        R"({"asset":{"version":"2.0"},"extensionsUsed":[)"
        R"("KHR_draco_mesh_compression"],"scene":0,"scenes":[{"nodes":[0]}],)"
        R"("nodes":[{"mesh":0}],"meshes":[{"primitives":[{"attributes":{"POSITION":0},)"
        R"("indices":1}]}],"buffers":[{"uri":"draco_used.bin","byteLength":42}],)"
        R"("bufferViews":[{"buffer":0,"byteOffset":0,"byteLength":36},)"
        R"({"buffer":0,"byteOffset":36,"byteLength":6}],"accessors":)"
        R"([{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3"},)"
        R"({"bufferView":1,"componentType":5123,"count":3,"type":"SCALAR"}]})";
    WriteTextFile(gltfPath, json);

    auto result = duct::asset_importer::ImportMesh(gltfPath);
    // Import must succeed (only a warning).
    ASSERT_TRUE(result.IsOk());
    auto& importData = result.Unwrap();

    // Verify there's a Draco-related warning.
    bool foundDracoWarning = false;
    for (const auto& w : importData.warnings) {
        if (w.message.find("KHR_draco_mesh_compression") != std::string::npos ||
            w.message.find("draco") != std::string::npos) {
            foundDracoWarning = true;
            break;
        }
    }
    EXPECT_TRUE(foundDracoWarning);

    RemoveTempDir(tempDir);
}

// Test: Malformed GLB (bad magic) is rejected before Assimp.
TEST(MeshImportCore, ImportMalformedGlbRejected) {
    auto tempDir = CreateTempDir();
    auto glbPath = tempDir / "malformed.glb";

    // Write a .glb with magic=0x00000000
    std::vector<std::byte> glb;
    auto w32 = [&](std::uint32_t v) {
        glb.push_back(static_cast<std::byte>(v & 0xFF));
        glb.push_back(static_cast<std::byte>((v >> 8) & 0xFF));
        glb.push_back(static_cast<std::byte>((v >> 16) & 0xFF));
        glb.push_back(static_cast<std::byte>((v >> 24) & 0xFF));
    };
    w32(0x00000000); // bad magic
    w32(2);
    w32(20);
    {
        std::ofstream f(glbPath, std::ios::out | std::ios::binary | std::ios::trunc);
        f.write(reinterpret_cast<const char*>(glb.data()),
                static_cast<std::streamsize>(glb.size()));
    }

    auto result = duct::asset_importer::ImportMesh(glbPath);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);

    RemoveTempDir(tempDir);
}

} // namespace

namespace {
TEST(MeshImportCore,
     PreservesAuthoredGltfTextureCoordinatesAndTangentHandednessThroughSerialization) {
    const auto directory = CreateTempDir();
    const auto source = directory / "textured.gltf";
    const std::string json = R"({"asset":{"version":"2.0"},"scene":0,"scenes":[{"nodes":[0]}],
      "nodes":[{"mesh":0}],"meshes":[{"primitives":[{"attributes":{"POSITION":0,"TEXCOORD_0":1,"NORMAL":2,"TANGENT":3},"indices":4}]}],
      "buffers":[{"uri":"textured.bin","byteLength":156}],
      "bufferViews":[{"buffer":0,"byteOffset":0,"byteLength":36},{"buffer":0,"byteOffset":36,"byteLength":24},
                     {"buffer":0,"byteOffset":60,"byteLength":36},{"buffer":0,"byteOffset":96,"byteLength":48},
                     {"buffer":0,"byteOffset":144,"byteLength":12}],
      "accessors":[{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3"},
                   {"bufferView":1,"componentType":5126,"count":3,"type":"VEC2"},
                   {"bufferView":2,"componentType":5126,"count":3,"type":"VEC3"},
                   {"bufferView":3,"componentType":5126,"count":3,"type":"VEC4"},
                   {"bufferView":4,"componentType":5125,"count":3,"type":"SCALAR"}]})";
    const std::array<float, 36> data{0,    0,    0,    1,  0, 0, 0, 1,  0, 0.125F, 0.2F, 0.8F,
                                     0.3F, 0.4F, 0.9F, 0,  0, 1, 0, 0,  1, 0,      0,    1,
                                     1,    0,    0,    -1, 1, 0, 0, -1, 1, 0,      0,    -1};
    const std::array<std::uint32_t, 3> indices{0, 1, 2};
    {
        std::ofstream file(source);
        file << json;
    }
    {
        std::ofstream file(directory / "textured.bin", std::ios::binary);
        file.write(reinterpret_cast<const char*>(data.data()), sizeof(data));
        file.write(reinterpret_cast<const char*>(indices.data()), sizeof(indices));
    }
    auto imported = duct::asset_importer::ImportMesh(source);
    ASSERT_TRUE(imported.IsOk()) << imported.GetError().Message();
    auto serialized = duct::resource::WriteMeshToBytes(imported.Unwrap().mesh);
    ASSERT_TRUE(serialized.IsOk());
    auto loaded = duct::resource::ResourceTraits<duct::resource::MeshResource>::LoadFromBytes(
        serialized.Unwrap());
    ASSERT_TRUE(loaded.IsOk());
    const auto vertices = loaded.Unwrap().GetVertices();
    ASSERT_EQ(vertices.size(), 3U);
    for (std::size_t i = 0; i < 3; ++i) {
        EXPECT_NEAR(vertices[i].texCoord0.x, data[9 + i * 2], 1.0e-6F);
        EXPECT_NEAR(vertices[i].texCoord0.y, data[10 + i * 2], 1.0e-6F);
        EXPECT_FLOAT_EQ(vertices[i].tangent.w, -1.0F);
    }
    auto generatedJson = json;
    const std::string tangentAttribute = ",\"TANGENT\":3";
    const auto tangentOffset = generatedJson.find(tangentAttribute);
    ASSERT_NE(tangentOffset, std::string::npos);
    generatedJson.erase(tangentOffset, tangentAttribute.size());
    {
        std::ofstream file(source);
        file << generatedJson;
    }
    auto generated = duct::asset_importer::ImportMesh(source);
    ASSERT_TRUE(generated.IsOk()) << generated.GetError().Message();
    const auto generatedVertices = generated.Unwrap().mesh.GetVertices();
    ASSERT_EQ(generatedVertices.size(), 3U);
    for (const auto& vertex : generatedVertices) {
        EXPECT_NEAR(vertex.tangent.x, 0.98994949F, 1.0e-5F);
        EXPECT_NEAR(vertex.tangent.y, -0.14142136F, 1.0e-5F);
        EXPECT_NEAR(vertex.tangent.z, 0.0F, 1.0e-6F);
        EXPECT_FLOAT_EQ(vertex.tangent.w, 1.0F);
    }
    RemoveTempDir(directory);
}
} // namespace
