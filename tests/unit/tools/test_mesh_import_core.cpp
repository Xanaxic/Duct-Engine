#include "engine/resource/resource_types/mesh_resource.h"
#include "engine/resource/resource_types/resource_binary_io.h"
#include "tests/shared/temp_dir.h"
#include "tools/asset_importer/gltf_preflight.h"
#include "tools/asset_importer/mesh_import.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <gtest/gtest.h>
#include <string>
#include <string_view>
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
void WriteMinimalGlb(const std::filesystem::path& path, std::string_view nodes = R"([{"mesh":0}])",
                     std::size_t jsonBytes = 0, std::size_t binaryBytes = 48) {
    std::string json = R"({"asset":{"version":"2.0"},"scene":0,"scenes":[{"nodes":[0]}],)"
                       R"("nodes":)" +
                       std::string(nodes) +
                       R"(,"meshes":[{"primitives":[{"attributes":)"
                       R"({"POSITION":0},"indices":1}]}],"buffers":[{"byteLength":48}],)"
                       R"("bufferViews":[{"buffer":0,"byteOffset":0,"byteLength":36},)"
                       R"({"buffer":0,"byteOffset":36,"byteLength":12}],"accessors":)"
                       R"([{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3"},)"
                       R"({"bufferView":1,"componentType":5125,"count":3,"type":"SCALAR"}]})";
    if (jsonBytes > json.size())
        json.resize(jsonBytes, ' ');
    while (json.size() % 4 != 0)
        json += ' ';

    std::vector<std::byte> bin(binaryBytes, std::byte{0});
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
    std::uint32_t totalSize = 12 + 8 + static_cast<std::uint32_t>(json.size()) + 8 +
                              static_cast<std::uint32_t>(bin.size());
    w32(0x46546C67);
    w32(2);
    w32(totalSize);
    w32(static_cast<uint32_t>(json.size()));
    w32(0x4E4F534A);
    for (char c : json)
        glb.push_back(static_cast<std::byte>(c));
    w32(static_cast<std::uint32_t>(bin.size()));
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

    auto loadResult = duct::resource::Traits<duct::resource::MeshResource>::LoadFromBytes(bytes);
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
    // Should get past the extension check and reach the glTF parser.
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

TEST(MeshImportCore, RegeneratesIncompleteUv1UnlessAuthoredCoordinatesAreTiled) {
    auto temp = duct::tests::TempDir::Create("mixed_lightmap_uv");
    ASSERT_TRUE(temp.IsOk());
    const auto path = temp.Unwrap().Subpath("surface.gltf");
    WriteTextFile(path, R"({
        "asset":{"version":"2.0"},"scenes":[{"nodes":[0]}],"nodes":[{"mesh":0}],
        "meshes":[{"primitives":[{"attributes":{"POSITION":0,"TEXCOORD_1":1},"indices":2},
                                {"attributes":{"POSITION":0},"indices":3}]}],
        "buffers":[{"uri":"surface.bin","byteLength":92}],
        "bufferViews":[{"buffer":0,"byteLength":48},
                       {"buffer":0,"byteOffset":48,"byteLength":32},
                       {"buffer":0,"byteOffset":80,"byteLength":6},
                       {"buffer":0,"byteOffset":86,"byteLength":6}],
        "accessors":[{"bufferView":0,"componentType":5126,"count":4,"type":"VEC3"},
                     {"bufferView":1,"componentType":5126,"count":4,"type":"VEC2"},
                     {"bufferView":2,"componentType":5123,"count":3,"type":"SCALAR"},
                     {"bufferView":3,"componentType":5123,"count":3,"type":"SCALAR"}]})");
    constexpr std::array geometry{0.F, 0.F, 0.F, 1.F, 0.F, 0.F, 0.F, 1.F, 0.F, 1.F,
                                  1.F, 0.F, 0.F, 0.F, 1.F, 0.F, 0.F, 1.F, 1.F, 1.F};
    constexpr std::array<std::uint16_t, 6> indices{0, 1, 2, 2, 1, 3};
    {
        std::ofstream bin(temp.Unwrap().Subpath("surface.bin"), std::ios::binary);
        bin.write(reinterpret_cast<const char*>(geometry.data()), sizeof(geometry));
        bin.write(reinterpret_cast<const char*>(indices.data()), sizeof(indices));
        ASSERT_TRUE(bin.good());
    }
    const auto imported = duct::asset_importer::ImportMesh(path);
    ASSERT_TRUE(imported.IsOk()) << duct::FormatError(imported.GetError());
    const auto& mesh = imported.Unwrap().mesh;
    ASSERT_EQ(mesh.GetSubMeshes().size(), 2U);
    for (const auto& part : mesh.GetSubMeshes()) {
        SCOPED_TRACE(part.indexOffset);
        ASSERT_EQ(part.indexCount, 3U);
        const auto uv = [&](std::size_t v) {
            return mesh.GetVertices()[mesh.GetIndices()[part.indexOffset + v]].texCoord1;
        };
        for (auto p : {uv(0), uv(1), uv(2)}) {
            EXPECT_GE(p.x, 0.F);
            EXPECT_LE(p.x, 1.F);
            EXPECT_GE(p.y, 0.F);
            EXPECT_LE(p.y, 1.F);
        }
        const auto b = uv(1) - uv(0), c = uv(2) - uv(0);
        EXPECT_NE(b.x * c.y, b.y * c.x);
    }
    {
        // The same mixed input must not discard deliberately tiled UV1.
        std::fstream bin(temp.Unwrap().Subpath("surface.bin"),
                         std::ios::in | std::ios::out | std::ios::binary);
        bin.seekp(12 * sizeof(float) + 2 * sizeof(float));
        constexpr float tiledU = 2.F;
        bin.write(reinterpret_cast<const char*>(&tiledU), sizeof(tiledU));
        ASSERT_TRUE(bin.good());
    }
    const auto tiled = duct::asset_importer::ImportMesh(path);
    ASSERT_TRUE(tiled.IsErr()) << "Incomplete UV1 must not overwrite tiled UV1";
    EXPECT_EQ(tiled.GetError().Code(), duct::ErrorCode::InvalidData);
    EXPECT_NE(tiled.GetError().Message().find("tiled TEXCOORD_1"), std::string::npos);
}

TEST(MeshImportCore, GeneratedLightmapUvsSeparateNormalSeamsAndKeepFourTexelsOfPadding) {
    auto temp = duct::tests::TempDir::Create("lightmap_normal_seam");
    ASSERT_TRUE(temp.IsOk());
    const auto path = temp.Unwrap().Path() / "seam.gltf";
    WriteTextFile(path, R"({"asset":{"version":"2.0"},"scene":0,"scenes":[{"nodes":[0]}],
        "nodes":[{"mesh":0}],"meshes":[{"primitives":[{"attributes":{"POSITION":0,"NORMAL":1},
        "indices":2}]}],"buffers":[{"byteLength":306,"uri":"seam.bin"}],"bufferViews":[
        {"buffer":0,"byteOffset":0,"byteLength":144},{"buffer":0,"byteOffset":144,"byteLength":144},
        {"buffer":0,"byteOffset":288,"byteLength":18}],"accessors":[
        {"bufferView":0,"componentType":5126,"count":12,"type":"VEC3"},
        {"bufferView":1,"componentType":5126,"count":12,"type":"VEC3"},
        {"bufferView":2,"componentType":5121,"count":18,"type":"SCALAR"}]})");
    // Coplanar panels with an authored hard normal seam, plus a perpendicular return.
    constexpr float positions[] = {-1, 0, 0, 0, 0, 0, 0, 1, 0, -1, 1, 0,  0, 0, 0,  1, 0, 0,
                                   1,  1, 0, 0, 1, 0, 1, 0, 0, 1,  0, -1, 1, 1, -1, 1, 1, 0};
    constexpr float normals[] = {0, 0, 1, 0, 0, 1, 0, 0, 1, 0, 0, 1, 0, 1, 0, 0, 1, 0,
                                 0, 1, 0, 0, 1, 0, 1, 0, 0, 1, 0, 0, 1, 0, 0, 1, 0, 0};
    constexpr std::uint8_t faces[] = {0, 1, 2, 0, 2, 3, 4, 5, 6, 4, 6, 7, 8, 9, 10, 8, 10, 11};
    {
        std::ofstream bin(temp.Unwrap().Path() / "seam.bin", std::ios::binary);
        bin.write(reinterpret_cast<const char*>(positions), sizeof(positions));
        bin.write(reinterpret_cast<const char*>(normals), sizeof(normals));
        bin.write(reinterpret_cast<const char*>(faces), sizeof(faces));
        ASSERT_TRUE(bin.good());
    }
    auto imported = duct::asset_importer::ImportMesh(path);
    ASSERT_TRUE(imported.IsOk()) << imported.GetError().Message();
    const auto& mesh = imported.Unwrap().mesh;
    ASSERT_EQ(mesh.GetIndices().size(), 18U);
    using duct::math::float2;
    struct Bounds {
        float2 min{1, 1};
        float2 max{};
    };
    std::array<Bounds, 3> panels;
    for (std::size_t i = 0; i < mesh.GetIndices().size(); ++i) {
        const auto uv = mesh.GetVertices()[mesh.GetIndices()[i]].texCoord1;
        auto& b = panels[i / 6];
        b.min = {std::min(b.min.x, uv.x), std::min(b.min.y, uv.y)};
        b.max = {std::max(b.max.x, uv.x), std::max(b.max.y, uv.y)};
    }
    for (std::size_t i = 0; i < panels.size(); ++i) {
        const auto& a = panels[i];
        EXPECT_GT(a.max.x, a.min.x);
        EXPECT_GT(a.max.y, a.min.y);
        for (std::size_t j = 0; j < i; ++j) {
            const auto& b = panels[j];
            const float gap = std::max(
                {a.min.x - b.max.x, b.min.x - a.max.x, a.min.y - b.max.y, b.min.y - a.max.y});
            EXPECT_GE(gap * 1019.F, 4.F) << "Panels " << i << " and " << j;
        }
    }
}

// Test: Draco in extensionsRequired is rejected before cgltf (preflight).
// The glTF file does not need valid geometry data — the preflight rejects it
// before cgltf is invoked.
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

// Test: Draco at primitive level is rejected before cgltf (preflight).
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
// This test needs valid geometry since the import continues to cgltf.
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

// Test: Malformed GLB (bad magic) is rejected before cgltf.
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
    auto loaded =
        duct::resource::Traits<duct::resource::MeshResource>::LoadFromBytes(serialized.Unwrap());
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

TEST(MeshImportCore, DeepHierarchyIsBoundedBeforeGltfImport) {
    auto temp = duct::tests::TempDir::Create("mesh_import_node_depth").Unwrap();
    for (const std::size_t depth : {256U, 257U, 100000U}) {
        std::string nodes = "[";
        for (std::size_t i = 1; i < depth; ++i) {
            nodes += "{\"children\":[" + std::to_string(i) + "]},";
        }
        nodes += "{\"mesh\":0}]";
        const auto path = temp.Subpath("depth-" + std::to_string(depth) + ".glb");
        WriteMinimalGlb(path, nodes);

        auto result = duct::asset_importer::ImportMesh(path);

        if (depth == 256) {
            ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
            EXPECT_EQ(result.Unwrap().mesh.GetVertexCount(), 3U);
        } else {
            ASSERT_TRUE(result.IsErr());
            EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
            EXPECT_NE(result.GetError().Message().find("node depth exceeds limit 256"),
                      std::string_view::npos);
        }
    }
}

TEST(MeshImportCore, CyclicOrInvalidChildLinksFailBeforeGltfImport) {
    auto temp = duct::tests::TempDir::Create("mesh_import_child_links").Unwrap();
    const auto path = temp.Subpath("invalid.glb");
    for (const auto* nodes :
         {R"([{"children":[1]},{"children":[0],"mesh":0}])", R"([{"children":[9],"mesh":0}])",
          R"([{"children":[-1],"mesh":0}])", R"([{"children":[1.5]}])",
          R"([{"children":"invalid"}])", R"([{"children":{}}])", R"([{"children":[{}]}])",
          R"([{"children":[[]]}])", R"([true])", R"([[]])", R"([null,{},null])", R"({"a":{}})",
          "null"}) {
        SCOPED_TRACE(nodes);
        WriteMinimalGlb(path, nodes);
        auto result = duct::asset_importer::ImportMesh(path);
        ASSERT_TRUE(result.IsErr());
        EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
    }
}

TEST(MeshImportCore, NodePreflightRecognizesEscapedKeysAndOnlyReadsTheNodeGraph) {
    auto temp = duct::tests::TempDir::Create("mesh_import_node_keys").Unwrap();
    const auto path = temp.Subpath("nodes.gltf");
    std::string chain = R"({"asset":{"version":"2.0"},"\u006eodes":[)";
    for (std::size_t i = 1; i < 257; ++i) {
        chain += R"({"\u0063hildren":[)" + std::to_string(i) + "]},";
    }
    chain += "{}]}";
    std::ofstream(path) << chain;
    auto deep = duct::asset_importer::RunGltfPreflight(path);
    ASSERT_TRUE(deep.IsErr());
    EXPECT_NE(deep.GetError().Message().find("node depth exceeds limit 256"),
              std::string_view::npos);

    // Width is unrestricted, and similarly named custom metadata is not a node graph.
    std::string wide = R"({"extras":{"nodes":[{"children":[0]}]},"nodes":[)";
    for (int i = 0; i < 300; ++i) {
        wide += R"({"extras":{"children":[-1],"children":["metadata"]}},)";
    }
    wide += "{}]}";
    std::ofstream(path) << wide;
    EXPECT_TRUE(duct::asset_importer::RunGltfPreflight(path).IsOk());
}

TEST(MeshImportCore, DuplicateGraphKeysCannotHideDeepNodesInEitherOrder) {
    auto temp = duct::tests::TempDir::Create("mesh_import_duplicate_graph_keys").Unwrap();
    const auto path = temp.Subpath("duplicate.gltf");
    std::string tail;
    for (std::size_t i = 2; i < 257; ++i)
        tail += R"({"children":[)" + std::to_string(i) + "]},";
    tail += "{}]";
    const auto deep = R"([{"children":[1]},)" + tail;
    const std::array graphs{"\"nodes\":" + deep + R"(,"nodes":[{}])",
                            R"("nodes":[{}],"\u006eodes":)" + deep,
                            R"("nodes":[{"children":[1],"\u0063hildren":[]},)" + tail,
                            R"("nodes":[{"children":[],"children":[1]},)" + tail};
    for (const auto& graph : graphs) {
        WriteTextFile(path, R"({"asset":{"version":"2.0"},)" + graph + "}");
        auto result = duct::asset_importer::ImportMesh(path);
        ASSERT_TRUE(result.IsErr()) << graph;
        EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidData);
        EXPECT_NE(result.GetError().Message().find("Duplicate glTF nodes or children key"),
                  std::string_view::npos);
    }
}

TEST(MeshImportCore, JsonByteBudgetIsInclusiveAndDoesNotCapGlbBinaryData) {
    constexpr std::size_t kSixteenMiB = 16U * 1024U * 1024U;
    auto temp = duct::tests::TempDir::Create("mesh_import_json_budget").Unwrap();
    const auto gltf = temp.Subpath("budget.gltf");
    std::string text = R"({"asset":{"version":"2.0"},"nodes":[{}]})";
    text.resize(kSixteenMiB, ' ');
    WriteTextFile(gltf, text);
    EXPECT_TRUE(duct::asset_importer::RunGltfPreflight(gltf).IsOk());
    text += ' ';
    WriteTextFile(gltf, text);
    auto oversizedText = duct::asset_importer::RunGltfPreflight(gltf);
    ASSERT_TRUE(oversizedText.IsErr());
    EXPECT_NE(oversizedText.GetError().Message().find("exceeds 16 MiB"), std::string_view::npos);

    const auto glb = temp.Subpath("budget.glb");
    WriteMinimalGlb(glb, R"([{"mesh":0}])", kSixteenMiB);
    EXPECT_TRUE(duct::asset_importer::RunGltfPreflight(glb).IsOk());
    WriteMinimalGlb(glb, R"([{"mesh":0}])", kSixteenMiB + 4);
    auto oversizedChunk = duct::asset_importer::RunGltfPreflight(glb);
    ASSERT_TRUE(oversizedChunk.IsErr());
    EXPECT_NE(oversizedChunk.GetError().Message().find("GLB JSON chunk exceeds 16 MiB"),
              std::string_view::npos);

    WriteMinimalGlb(glb, R"([{"mesh":0}])", 0, kSixteenMiB + 4);
    ASSERT_GT(std::filesystem::file_size(glb), kSixteenMiB);
    EXPECT_TRUE(duct::asset_importer::RunGltfPreflight(glb).IsOk());
}

TEST(MeshImportCore, DuplicateGlbJsonChunksCannotReplaceTheCheckedGraph) {
    auto temp = duct::tests::TempDir::Create("mesh_import_duplicate_json_chunk").Unwrap();
    const auto path = temp.Subpath("duplicate.glb");
    WriteMinimalGlb(path);
    std::ifstream input(path, std::ios::binary);
    std::string bytes{std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
    input.close();
    std::vector<std::byte> chunk;
    duct::resource::detail::WriteU32LE(chunk, 4);
    duct::resource::detail::WriteU32LE(chunk, 0x4E4F534A);
    bytes.append(reinterpret_cast<const char*>(chunk.data()), chunk.size());
    bytes += "{}  ";
    std::vector<std::byte> length;
    duct::resource::detail::WriteU32LE(length, static_cast<std::uint32_t>(bytes.size()));
    bytes.replace(8, 4, reinterpret_cast<const char*>(length.data()), 4);
    WriteTextFile(path, bytes);

    auto result = duct::asset_importer::RunGltfPreflight(path);

    ASSERT_TRUE(result.IsErr());
    EXPECT_NE(result.GetError().Message().find("multiple JSON chunks"), std::string_view::npos);
}
