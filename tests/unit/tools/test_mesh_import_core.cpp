#include "engine/resource/resource_types/mesh_resource.h"
#include "tools/asset_importer/mesh_import.h"

#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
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

void TestImportMeshMinimalGlb() {
    auto tempDir = CreateTempDir();
    auto glbPath = tempDir / "test.glb";
    WriteMinimalGlb(glbPath);

    auto result = duct::asset_importer::ImportMesh(glbPath);
    if (result.IsErr()) {
        std::fprintf(stderr, "Import error: %s\n", std::string(result.GetMessage()).c_str());
    }
    assert(result.IsOk());

    auto& importData = result.Unwrap();
    auto& mesh = importData.mesh;

    assert(mesh.GetVertexCount() == 3);
    assert(importData.sourceMeshCount == 1);
    assert(importData.subMeshCount == 1);
    assert(importData.materialSlotCount == 1);
    assert(importData.warningCount > 0);

    // Full chain: ImportMesh -> WriteMeshToBytes -> LoadFromBytes
    auto writeResult = duct::resource::WriteMeshToBytes(mesh);
    assert(writeResult.IsOk());
    auto& bytes = writeResult.Unwrap();

    auto loadResult =
        duct::resource::ResourceTraits<duct::resource::MeshResource>::LoadFromBytes(bytes);
    assert(loadResult.IsOk());

    RemoveTempDir(tempDir);
}

void TestImportMeshUnsupportedExtension() {
    auto result = duct::asset_importer::ImportMesh("test.fbx");
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidPath);
}

void TestImportMeshFileNotFound() {
    auto result = duct::asset_importer::ImportMesh("nonexistent_file.gltf");
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::FileNotFound);
}

void TestImportMeshExtensionCaseInsensitive() {
    auto tempDir = CreateTempDir();
    auto glbPath = tempDir / "test.GLB";
    WriteMinimalGlb(glbPath);

    auto result = duct::asset_importer::ImportMesh(glbPath);
    // Should get past extension check; actual import result depends on Assimp
    if (result.IsErr()) {
        // Must NOT be "Unsupported source extension"
        auto msg = std::string(result.GetMessage());
        assert(msg.find("Unsupported source extension") == std::string::npos);
    }

    RemoveTempDir(tempDir);
}

} // namespace

auto main() -> int {
    TestImportMeshMinimalGlb();
    TestImportMeshUnsupportedExtension();
    TestImportMeshFileNotFound();
    TestImportMeshExtensionCaseInsensitive();
    return 0;
}
