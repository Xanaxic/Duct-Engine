#include "tools/asset_manifest_io/asset_manifest_json.h"

#include "engine/core/error/error_code.h"
#include "engine/core/io/vfs.h"
#include "engine/resource/asset_manifest.h"
#include "engine/resource/asset_registry.h"
#include "engine/resource/resource_types/material_resource.h"
#include "engine/resource/resource_types/mesh_resource.h"
#include "engine/resource/resource_types/texture_resource.h"

#include <cassert>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <span>
#include <string>
#include <vector>

using duct::core::AssetId;
using duct::resource::AssetManifest;
using duct::resource::AssetRegistry;
using duct::resource::ManifestAssetKind;
using duct::resource::ManifestDependency;
using duct::resource::ManifestDependencyUsage;
using duct::resource::ManifestEntry;
using duct::resource::ManifestMountDesc;

static auto MakeTestAssetId(std::uint64_t hi, std::uint64_t lo) -> AssetId {
    return AssetId{hi, lo};
}

static auto MakeBytes(std::string_view sv) -> std::vector<std::byte> {
    std::vector<std::byte> result(sv.size());
    std::memcpy(result.data(), sv.data(), sv.size());
    return result;
}

// Helper: write bytes to a file
static void WriteFile(const std::filesystem::path& path, std::span<const std::byte> data) {
    auto parent = path.parent_path();
    if (!parent.empty() && !std::filesystem::exists(parent)) {
        std::filesystem::create_directories(parent);
    }
    std::ofstream file(path, std::ios::binary);
    file.write(reinterpret_cast<const char*>(data.data()),
               static_cast<std::streamsize>(data.size()));
}

// Helper: format AssetId to 32-char hex string
static auto FormatId(AssetId id) -> std::string {
    std::string result(32, '0');
    const char kHexChars[] = "0123456789ABCDEF";
    for (int i = 15; i >= 0; --i) {
        result[static_cast<std::size_t>(15 - i)] = kHexChars[(id.hi >> (i * 4)) & 0xF];
    }
    for (int i = 15; i >= 0; --i) {
        result[static_cast<std::size_t>(31 - i)] = kHexChars[(id.lo >> (i * 4)) & 0xF];
    }
    return result;
}

// Helper: replace placeholder in JSON string
static void ReplaceJsonPlaceholder(std::string& json, const std::string& placeholder,
                                   const std::string& replacement) {
    auto pos = json.find(placeholder);
    if (pos != std::string::npos) {
        json.replace(pos, placeholder.size(), replacement);
    }
}

// Helper: build a minimal valid manifest JSON for mesh+texture+material
static auto BuildMeshTexMatJson(const AssetId& meshId, const AssetId& texId, const AssetId& matId,
                                bool withRoot = true) -> std::string {
    std::string json;
    json = R"({"manifestVersion":1,"rootMeshAssetId":")";
    json += FormatId(withRoot ? meshId : AssetId::Null());
    json += R"(","assets":[)";

    // Mesh
    json += R"({"assetId":")";
    json += "__MESH__";
    json += R"(","typeName":")";
    json += std::string(duct::resource::ResourceTraits<duct::resource::MeshResource>::GetTypeName());
    json += R"(","path":"model.ductmesh","kind":"mesh","slot":0},)";

    // Texture
    json += R"({"assetId":")";
    json += "__TEX__";
    json += R"(","typeName":")";
    json +=
        std::string(duct::resource::ResourceTraits<duct::resource::TextureResource>::GetTypeName());
    json += R"(","path":"model_0.ducttexture","kind":"albedo_texture","slot":0},)";

    // Material
    json += R"({"assetId":")";
    json += "__MAT__";
    json += R"(","typeName":")";
    json += std::string(
        duct::resource::ResourceTraits<duct::resource::MaterialResource>::GetTypeName());
    json += R"(","path":"model_0.ductmaterial","kind":"material","slot":0}]})";

    ReplaceJsonPlaceholder(json, "__MESH__", FormatId(meshId));
    ReplaceJsonPlaceholder(json, "__TEX__", FormatId(texId));
    ReplaceJsonPlaceholder(json, "__MAT__", FormatId(matId));

    return json;
}

// LU1: Full pipeline with explicit virtualRoot
static void TestFullPipelineExplicitVirtualRoot() {
    auto meshId = MakeTestAssetId(1, 1);
    auto texId = MakeTestAssetId(2, 2);
    auto matId = MakeTestAssetId(3, 3);

    auto jsonStr = BuildMeshTexMatJson(meshId, texId, matId, true);
    auto jsonBytes = MakeBytes(jsonStr);

    auto tempDir =
        std::filesystem::temp_directory_path() / ("duct_test_lu1_" + std::to_string(std::rand()));
    std::filesystem::create_directories(tempDir);
    WriteFile(tempDir / "model.ductmanifest", jsonBytes);

    duct::io::VFS vfs;
    duct::io::MountDesc mountDesc;
    mountDesc.virtualRoot = "/data";
    mountDesc.physicalRoot = tempDir;
    auto mountResult = vfs.Mount(mountDesc);
    assert(mountResult.IsOk());

    duct::resource::AssetRegistry registry;
    duct::resource::ManifestMountDesc overrideDesc;
    overrideDesc.virtualRoot = "/game/models";
    overrideDesc.allowIdempotent = true;

    auto result = duct::asset_manifest_io::LoadAndMountManifest(
        vfs, registry, "/data/model.ductmanifest", &overrideDesc);
    assert(result.IsOk());
    auto mountInfo = std::move(result).Unwrap();

    assert(mountInfo.registeredCount == 3);
    assert(mountInfo.rootMeshAssetId == meshId);
    assert(registry.GetEntryCount() == 3);
    assert(registry.IsRegistered(meshId));

    auto pathResult = registry.GetPath(meshId);
    assert(pathResult.IsOk());
    assert(std::move(pathResult).Unwrap() == "/game/models/model.ductmesh");

    std::filesystem::remove_all(tempDir);
}

// LU2: Auto-derived virtualRoot — manifest at "/data/assets/models/model.ductmanifest"
static void TestAutoDerivedVirtualRoot() {
    auto meshId = MakeTestAssetId(1, 1);
    auto texId = MakeTestAssetId(2, 2);
    auto matId = MakeTestAssetId(3, 3);

    auto jsonStr = BuildMeshTexMatJson(meshId, texId, matId, true);
    auto jsonBytes = MakeBytes(jsonStr);

    auto tempDir =
        std::filesystem::temp_directory_path() / ("duct_test_lu2_" + std::to_string(std::rand()));
    auto modelDir = tempDir / "assets" / "models";
    std::filesystem::create_directories(modelDir);
    WriteFile(modelDir / "model.ductmanifest", jsonBytes);

    duct::io::VFS vfs;
    duct::io::MountDesc mountDesc;
    mountDesc.virtualRoot = "/data";
    mountDesc.physicalRoot = tempDir;
    auto mountResult = vfs.Mount(mountDesc);
    assert(mountResult.IsOk());

    duct::resource::AssetRegistry registry;
    auto result = duct::asset_manifest_io::LoadAndMountManifest(
        vfs, registry, "/data/assets/models/model.ductmanifest");
    assert(result.IsOk());
    auto mountInfo = std::move(result).Unwrap();

    assert(mountInfo.registeredCount == 3);
    assert(registry.GetEntryCount() == 3);

    auto pathResult = registry.GetPath(meshId);
    assert(pathResult.IsOk());
    assert(std::move(pathResult).Unwrap() == "/data/assets/models/model.ductmesh");

    std::filesystem::remove_all(tempDir);
}

// LU3: Manifest at mount root level — "/data/model.ductmanifest"
static void TestManifestAtRootLevel() {
    auto meshId = MakeTestAssetId(1, 1);

    std::string json =
        R"({"manifestVersion":1,"rootMeshAssetId":")" + FormatId(meshId) +
        R"(","assets":[{"assetId":")" + FormatId(meshId) +
        R"(","typeName":")" +
        std::string(duct::resource::ResourceTraits<duct::resource::MeshResource>::GetTypeName()) +
        R"(","path":"root_model.ductmesh","kind":"mesh","slot":0}]})";

    auto jsonBytes = MakeBytes(json);

    auto tempDir =
        std::filesystem::temp_directory_path() / ("duct_test_lu3_" + std::to_string(std::rand()));
    std::filesystem::create_directories(tempDir);
    WriteFile(tempDir / "model.ductmanifest", jsonBytes);

    duct::io::VFS vfs;
    duct::io::MountDesc mountDesc;
    mountDesc.virtualRoot = "/data";
    mountDesc.physicalRoot = tempDir;
    auto mountResult = vfs.Mount(mountDesc);
    assert(mountResult.IsOk());

    duct::resource::AssetRegistry registry;
    auto result =
        duct::asset_manifest_io::LoadAndMountManifest(vfs, registry, "/data/model.ductmanifest");
    assert(result.IsOk());
    auto mountInfo = std::move(result).Unwrap();

    assert(mountInfo.registeredCount == 1);
    // virtualRoot derived as "/data" since manifest is directly under the mount root
    auto pathResult = registry.GetPath(meshId);
    assert(pathResult.IsOk());
    assert(std::move(pathResult).Unwrap() == "/data/root_model.ductmesh");

    std::filesystem::remove_all(tempDir);
}

// LU4: VFS FileNotFound
static void TestVfsFileNotFound() {
    auto tempDir =
        std::filesystem::temp_directory_path() / ("duct_test_lu4_" + std::to_string(std::rand()));
    std::filesystem::create_directories(tempDir);

    duct::io::VFS vfs;
    duct::io::MountDesc mountDesc;
    mountDesc.virtualRoot = "/data";
    mountDesc.physicalRoot = tempDir;
    auto mountResult = vfs.Mount(mountDesc);
    assert(mountResult.IsOk());

    duct::resource::AssetRegistry registry;
    auto result = duct::asset_manifest_io::LoadAndMountManifest(
        vfs, registry, "/data/nonexistent.ductmanifest");
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::FileNotFound);

    std::filesystem::remove_all(tempDir);
}

// LU5: Invalid JSON in VFS
static void TestInvalidJsonInVfs() {
    auto jsonBytes = MakeBytes("this is not json at all");

    auto tempDir =
        std::filesystem::temp_directory_path() / ("duct_test_lu5_" + std::to_string(std::rand()));
    std::filesystem::create_directories(tempDir);
    WriteFile(tempDir / "bad.ductmanifest", jsonBytes);

    duct::io::VFS vfs;
    duct::io::MountDesc mountDesc;
    mountDesc.virtualRoot = "/data";
    mountDesc.physicalRoot = tempDir;
    auto mountResult = vfs.Mount(mountDesc);
    assert(mountResult.IsOk());

    duct::resource::AssetRegistry registry;
    auto result =
        duct::asset_manifest_io::LoadAndMountManifest(vfs, registry, "/data/bad.ductmanifest");
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidData);

    std::filesystem::remove_all(tempDir);
}

// LU6: Manifest with null rootMeshAssetId
static void TestManifestWithNullRoot() {
    auto meshId = MakeTestAssetId(1, 1);
    auto texId = MakeTestAssetId(2, 2);
    auto matId = MakeTestAssetId(3, 3);

    auto jsonStr = BuildMeshTexMatJson(meshId, texId, matId, false); // withRoot=false
    auto jsonBytes = MakeBytes(jsonStr);

    auto tempDir =
        std::filesystem::temp_directory_path() / ("duct_test_lu6_" + std::to_string(std::rand()));
    std::filesystem::create_directories(tempDir);
    WriteFile(tempDir / "model.ductmanifest", jsonBytes);

    duct::io::VFS vfs;
    duct::io::MountDesc mountDesc;
    mountDesc.virtualRoot = "/data";
    mountDesc.physicalRoot = tempDir;
    auto mountResult = vfs.Mount(mountDesc);
    assert(mountResult.IsOk());

    duct::resource::AssetRegistry registry;
    auto result =
        duct::asset_manifest_io::LoadAndMountManifest(vfs, registry, "/data/model.ductmanifest");
    assert(result.IsOk());
    auto mountInfo = std::move(result).Unwrap();

    assert(mountInfo.rootMeshAssetId.IsNull());
    assert(mountInfo.registeredCount == 3);

    std::filesystem::remove_all(tempDir);
}

// LU7: Valid JSON, invalid manifest version 99
static void TestInvalidManifestVersion() {
    std::string json =
        R"({"manifestVersion":99,"rootMeshAssetId":"00000000000000010000000000000001","assets":[{"assetId":"00000000000000010000000000000001","typeName":")" +
        std::string(duct::resource::ResourceTraits<duct::resource::MeshResource>::GetTypeName()) +
        R"(","path":"model.ductmesh","kind":"mesh","slot":0}]})";

    auto jsonBytes = MakeBytes(json);

    auto tempDir =
        std::filesystem::temp_directory_path() / ("duct_test_lu7_" + std::to_string(std::rand()));
    std::filesystem::create_directories(tempDir);
    WriteFile(tempDir / "model.ductmanifest", jsonBytes);

    duct::io::VFS vfs;
    duct::io::MountDesc mountDesc;
    mountDesc.virtualRoot = "/data";
    mountDesc.physicalRoot = tempDir;
    auto mountResult = vfs.Mount(mountDesc);
    assert(mountResult.IsOk());

    duct::resource::AssetRegistry registry;
    auto result =
        duct::asset_manifest_io::LoadAndMountManifest(vfs, registry, "/data/model.ductmanifest");
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidData);

    std::filesystem::remove_all(tempDir);
}

// LU8: Empty manifest file (0 bytes)
static void TestEmptyManifestFile() {
    std::vector<std::byte> emptyBytes;

    auto tempDir =
        std::filesystem::temp_directory_path() / ("duct_test_lu8_" + std::to_string(std::rand()));
    std::filesystem::create_directories(tempDir);
    WriteFile(tempDir / "empty.ductmanifest", emptyBytes);

    duct::io::VFS vfs;
    duct::io::MountDesc mountDesc;
    mountDesc.virtualRoot = "/data";
    mountDesc.physicalRoot = tempDir;
    auto mountResult = vfs.Mount(mountDesc);
    assert(mountResult.IsOk());

    duct::resource::AssetRegistry registry;
    auto result =
        duct::asset_manifest_io::LoadAndMountManifest(vfs, registry, "/data/empty.ductmanifest");
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidData);

    std::filesystem::remove_all(tempDir);
}

// LU9: Override desc with invalid explicit virtualRoot
static void TestOverrideDescInvalidVirtualRoot() {
    auto meshId = MakeTestAssetId(1, 1);
    auto texId = MakeTestAssetId(2, 2);
    auto matId = MakeTestAssetId(3, 3);

    auto jsonStr = BuildMeshTexMatJson(meshId, texId, matId, true);
    auto jsonBytes = MakeBytes(jsonStr);

    auto tempDir =
        std::filesystem::temp_directory_path() / ("duct_test_lu9_" + std::to_string(std::rand()));
    std::filesystem::create_directories(tempDir);
    WriteFile(tempDir / "model.ductmanifest", jsonBytes);

    duct::io::VFS vfs;
    duct::io::MountDesc mountDesc;
    mountDesc.virtualRoot = "/data";
    mountDesc.physicalRoot = tempDir;
    auto mountVfsResult = vfs.Mount(mountDesc);
    assert(mountVfsResult.IsOk());

    duct::resource::AssetRegistry registry;
    duct::resource::ManifestMountDesc overrideDesc;
    overrideDesc.virtualRoot = "/has/../traversal"; // invalid
    overrideDesc.allowIdempotent = true;

    auto result = duct::asset_manifest_io::LoadAndMountManifest(
        vfs, registry, "/data/model.ductmanifest", &overrideDesc);
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidPath);

    std::filesystem::remove_all(tempDir);
}

// LU10: Trailing slash on manifest path — rejected because normalized path lacks
// ".ductmanifest" suffix
static void TestTrailingSlashOnManifestPath() {
    auto jsonBytes = MakeBytes(
        R"({"manifestVersion":1,"rootMeshAssetId":"00000000000000010000000000000001","assets":[{"assetId":"00000000000000010000000000000001","typeName":")" +
        std::string(duct::resource::ResourceTraits<duct::resource::MeshResource>::GetTypeName()) +
        R"(","path":"model.ductmesh","kind":"mesh","slot":0}]})");

    auto tempDir =
        std::filesystem::temp_directory_path() / ("duct_test_lu10_" + std::to_string(std::rand()));
    std::filesystem::create_directories(tempDir);
    WriteFile(tempDir / "model.ductmanifest", jsonBytes);

    duct::io::VFS vfs;
    duct::io::MountDesc mountDesc;
    mountDesc.virtualRoot = "/data";
    mountDesc.physicalRoot = tempDir;
    auto mountVfsResult = vfs.Mount(mountDesc);
    assert(mountVfsResult.IsOk());

    duct::resource::AssetRegistry registry;
    // Path "/foo/" normalizes to "/foo" which lacks ".ductmanifest"
    auto result =
        duct::asset_manifest_io::LoadAndMountManifest(vfs, registry, "/foo/");
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidPath);

    std::filesystem::remove_all(tempDir);
}

// LU11: Nested multi-level manifest path "/data/a/b/c/model.ductmanifest"
static void TestNestedMultiLevelPath() {
    auto meshId = MakeTestAssetId(1, 1);
    auto texId = MakeTestAssetId(2, 2);
    auto matId = MakeTestAssetId(3, 3);

    auto jsonStr = BuildMeshTexMatJson(meshId, texId, matId, true);
    auto jsonBytes = MakeBytes(jsonStr);

    auto tempDir =
        std::filesystem::temp_directory_path() / ("duct_test_lu11_" + std::to_string(std::rand()));
    auto deepDir = tempDir / "a" / "b" / "c";
    std::filesystem::create_directories(deepDir);
    WriteFile(deepDir / "model.ductmanifest", jsonBytes);

    duct::io::VFS vfs;
    duct::io::MountDesc mountDesc;
    mountDesc.virtualRoot = "/data";
    mountDesc.physicalRoot = tempDir;
    auto mountVfsResult = vfs.Mount(mountDesc);
    assert(mountVfsResult.IsOk());

    duct::resource::AssetRegistry registry;
    auto result = duct::asset_manifest_io::LoadAndMountManifest(
        vfs, registry, "/data/a/b/c/model.ductmanifest");
    assert(result.IsOk());
    auto mountInfo = std::move(result).Unwrap();

    assert(mountInfo.registeredCount == 3);
    auto pathResult = registry.GetPath(meshId);
    assert(pathResult.IsOk());
    assert(std::move(pathResult).Unwrap() == "/data/a/b/c/model.ductmesh");

    std::filesystem::remove_all(tempDir);
}

// LU12: Backslash in VFS path argument normalized
static void TestBackslashNormalized() {
    auto meshId = MakeTestAssetId(1, 1);
    auto texId = MakeTestAssetId(2, 2);
    auto matId = MakeTestAssetId(3, 3);

    auto jsonStr = BuildMeshTexMatJson(meshId, texId, matId, true);
    auto jsonBytes = MakeBytes(jsonStr);

    auto tempDir =
        std::filesystem::temp_directory_path() / ("duct_test_lu12_" + std::to_string(std::rand()));
    auto modelDir = tempDir / "assets" / "models";
    std::filesystem::create_directories(modelDir);
    WriteFile(modelDir / "model.ductmanifest", jsonBytes);

    duct::io::VFS vfs;
    duct::io::MountDesc mountDesc;
    mountDesc.virtualRoot = "/data";
    mountDesc.physicalRoot = tempDir;
    auto mountVfsResult = vfs.Mount(mountDesc);
    assert(mountVfsResult.IsOk());

    duct::resource::AssetRegistry registry;
    // Use backslashes in the path argument
    auto result = duct::asset_manifest_io::LoadAndMountManifest(
        vfs, registry, "\\data\\assets\\models\\model.ductmanifest");
    assert(result.IsOk());
    auto mountInfo = std::move(result).Unwrap();

    assert(mountInfo.registeredCount == 3);
    auto pathResult = registry.GetPath(meshId);
    assert(pathResult.IsOk());
    assert(std::move(pathResult).Unwrap() == "/data/assets/models/model.ductmesh");

    std::filesystem::remove_all(tempDir);
}

// LU13: Path without leading slash — "data/model.ductmanifest" normalized to
// "/data/model.ductmanifest"
static void TestNoLeadingSlashNormalized() {
    auto meshId = MakeTestAssetId(1, 1);

    std::string json =
        R"({"manifestVersion":1,"rootMeshAssetId":")" + FormatId(meshId) +
        R"(","assets":[{"assetId":")" + FormatId(meshId) +
        R"(","typeName":")" +
        std::string(duct::resource::ResourceTraits<duct::resource::MeshResource>::GetTypeName()) +
        R"(","path":"bare.ductmesh","kind":"mesh","slot":0}]})";

    auto jsonBytes = MakeBytes(json);

    auto tempDir =
        std::filesystem::temp_directory_path() / ("duct_test_lu13_" + std::to_string(std::rand()));
    std::filesystem::create_directories(tempDir);
    WriteFile(tempDir / "model.ductmanifest", jsonBytes);

    duct::io::VFS vfs;
    duct::io::MountDesc mountDesc;
    mountDesc.virtualRoot = "/data";
    mountDesc.physicalRoot = tempDir;
    auto mountVfsResult = vfs.Mount(mountDesc);
    assert(mountVfsResult.IsOk());

    duct::resource::AssetRegistry registry;
    // No leading slash; normalization adds one
    auto result =
        duct::asset_manifest_io::LoadAndMountManifest(vfs, registry, "data/model.ductmanifest");
    assert(result.IsOk());
    auto mountInfo = std::move(result).Unwrap();

    assert(mountInfo.registeredCount == 1);
    // virtualRoot derived as "/data" since path is "/data/model.ductmanifest"
    auto pathResult = registry.GetPath(meshId);
    assert(pathResult.IsOk());
    assert(std::move(pathResult).Unwrap() == "/data/bare.ductmesh");

    std::filesystem::remove_all(tempDir);
}

int main() {
    TestFullPipelineExplicitVirtualRoot();
    TestAutoDerivedVirtualRoot();
    TestManifestAtRootLevel();
    TestVfsFileNotFound();
    TestInvalidJsonInVfs();
    TestManifestWithNullRoot();
    TestInvalidManifestVersion();
    TestEmptyManifestFile();
    TestOverrideDescInvalidVirtualRoot();
    TestTrailingSlashOnManifestPath();
    TestNestedMultiLevelPath();
    TestBackslashNormalized();
    TestNoLeadingSlashNormalized();
    return 0;
}
