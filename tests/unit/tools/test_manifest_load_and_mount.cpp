#include "tools/asset_manifest_io/asset_manifest_json.h"

#include "tests/shared/temp_dir.h"

#include <gtest/gtest.h>

#include "engine/core/error/error_code.h"
#include "engine/core/identity/artifact_id.h"
#include "engine/core/identity/guid.h"
#include "engine/core/io/vfs.h"
#include "engine/resource/asset_manifest.h"
#include "engine/resource/asset_registry.h"
#include "engine/resource/resource_types/material_resource.h"
#include "engine/resource/resource_types/mesh_resource.h"
#include "engine/resource/resource_types/texture_resource.h"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using duct::core::ArtifactId;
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

static auto MakeTestArtifactId(std::uint64_t hi, std::uint64_t lo) -> ArtifactId {
    return ArtifactId{hi, lo};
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

// Helper: manifests use canonical UUID text, not compact path-hash IDs.
static auto FormatId(AssetId id) -> std::string {
    return duct::core::FormatGuid(id);
}

static auto FormatArtifactId(ArtifactId id) -> std::string {
    return duct::core::FormatGuid(id);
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
    json = R"({"manifestVersion":3,"rootMeshAssetId":")";
    json += FormatId(withRoot ? meshId : AssetId::Null());
    json += R"(","assets":[)";

    // Mesh
    json += R"({"assetId":")";
    json += "__MESH__";
    json += R"(","artifactId":")";
    json += FormatArtifactId(MakeTestArtifactId(0x5000000000000000ULL, 1ULL));
    json += R"(","typeName":")";
    json +=
        std::string(duct::resource::ResourceTraits<duct::resource::MeshResource>::GetTypeName());
    json += R"(","path":"model.ductmesh","kind":"mesh","slot":0},)";

    // Texture
    json += R"({"assetId":")";
    json += "__TEX__";
    json += R"(","artifactId":")";
    json += FormatArtifactId(MakeTestArtifactId(0x5000000000000000ULL, 2ULL));
    json += R"(","typeName":")";
    json +=
        std::string(duct::resource::ResourceTraits<duct::resource::TextureResource>::GetTypeName());
    json += R"(","path":"model_0.ducttexture","kind":"albedo_texture","slot":0},)";

    // Material
    json += R"({"assetId":")";
    json += "__MAT__";
    json += R"(","artifactId":")";
    json += FormatArtifactId(MakeTestArtifactId(0x5000000000000000ULL, 3ULL));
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
TEST(ManifestLoadAndMount, FullPipelineExplicitVirtualRoot) {
    auto meshId = MakeTestAssetId(1, 1);
    auto texId = MakeTestAssetId(2, 2);
    auto matId = MakeTestAssetId(3, 3);

    auto jsonStr = BuildMeshTexMatJson(meshId, texId, matId, true);
    auto jsonBytes = MakeBytes(jsonStr);

    auto tdResult = duct::tests::TempDir::Create("lu1");
    ASSERT_TRUE(tdResult.IsOk());
    duct::tests::TempDir dir = std::move(tdResult).Unwrap();
    WriteFile(dir.Subpath("model.ductmanifest"), jsonBytes);

    duct::io::VFS vfs;
    duct::io::MountDesc mountDesc;
    mountDesc.virtualRoot = "/data";
    mountDesc.physicalRoot = dir.Path();
    auto mountResult = vfs.Mount(mountDesc);
    ASSERT_TRUE(mountResult.IsOk());

    duct::resource::AssetRegistry registry;
    duct::resource::ManifestMountDesc overrideDesc;
    overrideDesc.virtualRoot = "/game/models";
    overrideDesc.allowIdempotent = true;

    auto result = duct::asset_manifest_io::LoadAndMountManifest(
        vfs, registry, "/data/model.ductmanifest", &overrideDesc);
    ASSERT_TRUE(result.IsOk()) << result.GetError().Message();
    auto mountInfo = std::move(result).Unwrap();

    ASSERT_TRUE(mountInfo.registeredCount == 3);
    ASSERT_TRUE(mountInfo.rootMeshAssetId == meshId);
    ASSERT_TRUE(registry.GetEntryCount() == 3);
    ASSERT_TRUE(registry.IsRegistered(meshId));

    auto pathResult = registry.GetPath(meshId);
    ASSERT_TRUE(pathResult.IsOk());
    ASSERT_TRUE(std::move(pathResult).Unwrap() == "/game/models/model.ductmesh");
}

// LU2: Auto-derived virtualRoot — manifest at "/data/assets/models/model.ductmanifest"
TEST(ManifestLoadAndMount, AutoDerivedVirtualRoot) {
    auto meshId = MakeTestAssetId(1, 1);
    auto texId = MakeTestAssetId(2, 2);
    auto matId = MakeTestAssetId(3, 3);

    auto jsonStr = BuildMeshTexMatJson(meshId, texId, matId, true);
    auto jsonBytes = MakeBytes(jsonStr);

    auto tdResult = duct::tests::TempDir::Create("lu2");
    ASSERT_TRUE(tdResult.IsOk());
    duct::tests::TempDir dir = std::move(tdResult).Unwrap();
    auto modelDir = dir.Subpath("assets/models");
    WriteFile(modelDir / "model.ductmanifest", jsonBytes);

    duct::io::VFS vfs;
    duct::io::MountDesc mountDesc;
    mountDesc.virtualRoot = "/data";
    mountDesc.physicalRoot = dir.Path();
    auto mountResult = vfs.Mount(mountDesc);
    ASSERT_TRUE(mountResult.IsOk());

    duct::resource::AssetRegistry registry;
    auto result = duct::asset_manifest_io::LoadAndMountManifest(
        vfs, registry, "/data/assets/models/model.ductmanifest");
    ASSERT_TRUE(result.IsOk());
    auto mountInfo = std::move(result).Unwrap();

    ASSERT_TRUE(mountInfo.registeredCount == 3);
    ASSERT_TRUE(registry.GetEntryCount() == 3);

    auto pathResult = registry.GetPath(meshId);
    ASSERT_TRUE(pathResult.IsOk());
    ASSERT_TRUE(std::move(pathResult).Unwrap() == "/data/assets/models/model.ductmesh");
}

// LU3: Manifest at mount root level — "/data/model.ductmanifest"
TEST(ManifestLoadAndMount, ManifestAtRootLevel) {
    auto meshId = MakeTestAssetId(1, 1);

    std::string json =
        R"({"manifestVersion":3,"rootMeshAssetId":")" + FormatId(meshId) +
        R"(","assets":[{"assetId":")" + FormatId(meshId) + R"(","artifactId":")" +
        FormatArtifactId(MakeTestArtifactId(0x5000000000000000ULL, 4ULL)) + R"(","typeName":")" +
        std::string(duct::resource::ResourceTraits<duct::resource::MeshResource>::GetTypeName()) +
        R"(","path":"root_model.ductmesh","kind":"mesh","slot":0}]})";

    auto jsonBytes = MakeBytes(json);

    auto tdResult = duct::tests::TempDir::Create("lu3");
    ASSERT_TRUE(tdResult.IsOk());
    duct::tests::TempDir dir = std::move(tdResult).Unwrap();
    WriteFile(dir.Subpath("model.ductmanifest"), jsonBytes);

    duct::io::VFS vfs;
    duct::io::MountDesc mountDesc;
    mountDesc.virtualRoot = "/data";
    mountDesc.physicalRoot = dir.Path();
    auto mountResult = vfs.Mount(mountDesc);
    ASSERT_TRUE(mountResult.IsOk());

    duct::resource::AssetRegistry registry;
    auto result =
        duct::asset_manifest_io::LoadAndMountManifest(vfs, registry, "/data/model.ductmanifest");
    ASSERT_TRUE(result.IsOk());
    auto mountInfo = std::move(result).Unwrap();

    ASSERT_TRUE(mountInfo.registeredCount == 1);
    // virtualRoot derived as "/data" since manifest is directly under the mount root
    auto pathResult = registry.GetPath(meshId);
    ASSERT_TRUE(pathResult.IsOk());
    ASSERT_TRUE(std::move(pathResult).Unwrap() == "/data/root_model.ductmesh");
}

// LU4: VFS FileNotFound
TEST(ManifestLoadAndMount, VfsFileNotFound) {
    auto tdResult = duct::tests::TempDir::Create("lu4");
    ASSERT_TRUE(tdResult.IsOk());
    duct::tests::TempDir dir = std::move(tdResult).Unwrap();

    duct::io::VFS vfs;
    duct::io::MountDesc mountDesc;
    mountDesc.virtualRoot = "/data";
    mountDesc.physicalRoot = dir.Path();
    auto mountResult = vfs.Mount(mountDesc);
    ASSERT_TRUE(mountResult.IsOk());

    duct::resource::AssetRegistry registry;
    auto result = duct::asset_manifest_io::LoadAndMountManifest(vfs, registry,
                                                                "/data/nonexistent.ductmanifest");
    ASSERT_TRUE(result.IsErr());
    ASSERT_TRUE(result.GetError().Code() == duct::ErrorCode::FileNotFound);
}

// LU5: Invalid JSON in VFS
TEST(ManifestLoadAndMount, InvalidJsonInVfs) {
    auto jsonBytes = MakeBytes("this is not json at all");

    auto tdResult = duct::tests::TempDir::Create("lu5");
    ASSERT_TRUE(tdResult.IsOk());
    duct::tests::TempDir dir = std::move(tdResult).Unwrap();
    WriteFile(dir.Subpath("bad.ductmanifest"), jsonBytes);

    duct::io::VFS vfs;
    duct::io::MountDesc mountDesc;
    mountDesc.virtualRoot = "/data";
    mountDesc.physicalRoot = dir.Path();
    auto mountResult = vfs.Mount(mountDesc);
    ASSERT_TRUE(mountResult.IsOk());

    duct::resource::AssetRegistry registry;
    auto result =
        duct::asset_manifest_io::LoadAndMountManifest(vfs, registry, "/data/bad.ductmanifest");
    ASSERT_TRUE(result.IsErr());
    ASSERT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
}

// LU6: Manifest with null rootMeshAssetId
TEST(ManifestLoadAndMount, ManifestWithNullRoot) {
    auto meshId = MakeTestAssetId(1, 1);
    auto texId = MakeTestAssetId(2, 2);
    auto matId = MakeTestAssetId(3, 3);

    auto jsonStr = BuildMeshTexMatJson(meshId, texId, matId, false); // withRoot=false
    auto jsonBytes = MakeBytes(jsonStr);

    auto tdResult = duct::tests::TempDir::Create("lu6");
    ASSERT_TRUE(tdResult.IsOk());
    duct::tests::TempDir dir = std::move(tdResult).Unwrap();
    WriteFile(dir.Subpath("model.ductmanifest"), jsonBytes);

    duct::io::VFS vfs;
    duct::io::MountDesc mountDesc;
    mountDesc.virtualRoot = "/data";
    mountDesc.physicalRoot = dir.Path();
    auto mountResult = vfs.Mount(mountDesc);
    ASSERT_TRUE(mountResult.IsOk());

    duct::resource::AssetRegistry registry;
    auto result =
        duct::asset_manifest_io::LoadAndMountManifest(vfs, registry, "/data/model.ductmanifest");
    ASSERT_TRUE(result.IsOk());
    auto mountInfo = std::move(result).Unwrap();

    ASSERT_TRUE(mountInfo.rootMeshAssetId.IsNull());
    ASSERT_TRUE(mountInfo.registeredCount == 3);
}

// LU7: Valid JSON, invalid manifest version 99
TEST(ManifestLoadAndMount, InvalidManifestVersion) {
    std::string json =
        R"({"manifestVersion":99,"rootMeshAssetId":"00000000-0000-0001-0000-000000000001","assets":[{"assetId":"00000000-0000-0001-0000-000000000001","artifactId":"50000000-0000-0000-0000-000000000005","typeName":")" +
        std::string(duct::resource::ResourceTraits<duct::resource::MeshResource>::GetTypeName()) +
        R"(","path":"model.ductmesh","kind":"mesh","slot":0}]})";

    auto jsonBytes = MakeBytes(json);

    auto tdResult = duct::tests::TempDir::Create("lu7");
    ASSERT_TRUE(tdResult.IsOk());
    duct::tests::TempDir dir = std::move(tdResult).Unwrap();
    WriteFile(dir.Subpath("model.ductmanifest"), jsonBytes);

    duct::io::VFS vfs;
    duct::io::MountDesc mountDesc;
    mountDesc.virtualRoot = "/data";
    mountDesc.physicalRoot = dir.Path();
    auto mountResult = vfs.Mount(mountDesc);
    ASSERT_TRUE(mountResult.IsOk());

    duct::resource::AssetRegistry registry;
    auto result =
        duct::asset_manifest_io::LoadAndMountManifest(vfs, registry, "/data/model.ductmanifest");
    ASSERT_TRUE(result.IsErr());
    ASSERT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
}

// LU8: Empty manifest file (0 bytes)
TEST(ManifestLoadAndMount, EmptyManifestFile) {
    std::vector<std::byte> emptyBytes;

    auto tdResult = duct::tests::TempDir::Create("lu8");
    ASSERT_TRUE(tdResult.IsOk());
    duct::tests::TempDir dir = std::move(tdResult).Unwrap();
    WriteFile(dir.Subpath("empty.ductmanifest"), emptyBytes);

    duct::io::VFS vfs;
    duct::io::MountDesc mountDesc;
    mountDesc.virtualRoot = "/data";
    mountDesc.physicalRoot = dir.Path();
    auto mountResult = vfs.Mount(mountDesc);
    ASSERT_TRUE(mountResult.IsOk());

    duct::resource::AssetRegistry registry;
    auto result =
        duct::asset_manifest_io::LoadAndMountManifest(vfs, registry, "/data/empty.ductmanifest");
    ASSERT_TRUE(result.IsErr());
    ASSERT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
}

// LU9: Override desc with invalid explicit virtualRoot
TEST(ManifestLoadAndMount, OverrideDescInvalidVirtualRoot) {
    auto meshId = MakeTestAssetId(1, 1);
    auto texId = MakeTestAssetId(2, 2);
    auto matId = MakeTestAssetId(3, 3);

    auto jsonStr = BuildMeshTexMatJson(meshId, texId, matId, true);
    auto jsonBytes = MakeBytes(jsonStr);

    auto tdResult = duct::tests::TempDir::Create("lu9");
    ASSERT_TRUE(tdResult.IsOk());
    duct::tests::TempDir dir = std::move(tdResult).Unwrap();
    WriteFile(dir.Subpath("model.ductmanifest"), jsonBytes);

    duct::io::VFS vfs;
    duct::io::MountDesc mountDesc;
    mountDesc.virtualRoot = "/data";
    mountDesc.physicalRoot = dir.Path();
    auto mountVfsResult = vfs.Mount(mountDesc);
    ASSERT_TRUE(mountVfsResult.IsOk());

    duct::resource::AssetRegistry registry;
    duct::resource::ManifestMountDesc overrideDesc;
    overrideDesc.virtualRoot = "/has/../traversal"; // invalid
    overrideDesc.allowIdempotent = true;

    auto result = duct::asset_manifest_io::LoadAndMountManifest(
        vfs, registry, "/data/model.ductmanifest", &overrideDesc);
    ASSERT_TRUE(result.IsErr());
    ASSERT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidPath);
}

// LU10: Trailing slash on manifest path — rejected because normalized path lacks
// ".ductmanifest" suffix
TEST(ManifestLoadAndMount, TrailingSlashOnManifestPath) {
    auto jsonBytes = MakeBytes(
        R"({"manifestVersion":3,"rootMeshAssetId":"00000000-0000-0001-0000-000000000001","assets":[{"assetId":"00000000-0000-0001-0000-000000000001","artifactId":"50000000-0000-0000-0000-000000000006","typeName":")" +
        std::string(duct::resource::ResourceTraits<duct::resource::MeshResource>::GetTypeName()) +
        R"(","path":"model.ductmesh","kind":"mesh","slot":0}]})");

    auto tdResult = duct::tests::TempDir::Create("lu10");
    ASSERT_TRUE(tdResult.IsOk());
    duct::tests::TempDir dir = std::move(tdResult).Unwrap();
    WriteFile(dir.Subpath("model.ductmanifest"), jsonBytes);

    duct::io::VFS vfs;
    duct::io::MountDesc mountDesc;
    mountDesc.virtualRoot = "/data";
    mountDesc.physicalRoot = dir.Path();
    auto mountVfsResult = vfs.Mount(mountDesc);
    ASSERT_TRUE(mountVfsResult.IsOk());

    duct::resource::AssetRegistry registry;
    // Path "/foo/" normalizes to "/foo" which lacks ".ductmanifest"
    auto result = duct::asset_manifest_io::LoadAndMountManifest(vfs, registry, "/foo/");
    ASSERT_TRUE(result.IsErr());
    ASSERT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidPath);
}

// LU11: Nested multi-level manifest path "/data/a/b/c/model.ductmanifest"
TEST(ManifestLoadAndMount, NestedMultiLevelPath) {
    auto meshId = MakeTestAssetId(1, 1);
    auto texId = MakeTestAssetId(2, 2);
    auto matId = MakeTestAssetId(3, 3);

    auto jsonStr = BuildMeshTexMatJson(meshId, texId, matId, true);
    auto jsonBytes = MakeBytes(jsonStr);

    auto tdResult = duct::tests::TempDir::Create("lu11");
    ASSERT_TRUE(tdResult.IsOk());
    duct::tests::TempDir dir = std::move(tdResult).Unwrap();
    auto deepDir = dir.Subpath("a/b/c");
    WriteFile(deepDir / "model.ductmanifest", jsonBytes);

    duct::io::VFS vfs;
    duct::io::MountDesc mountDesc;
    mountDesc.virtualRoot = "/data";
    mountDesc.physicalRoot = dir.Path();
    auto mountVfsResult = vfs.Mount(mountDesc);
    ASSERT_TRUE(mountVfsResult.IsOk());

    duct::resource::AssetRegistry registry;
    auto result = duct::asset_manifest_io::LoadAndMountManifest(vfs, registry,
                                                                "/data/a/b/c/model.ductmanifest");
    ASSERT_TRUE(result.IsOk());
    auto mountInfo = std::move(result).Unwrap();

    ASSERT_TRUE(mountInfo.registeredCount == 3);
    auto pathResult = registry.GetPath(meshId);
    ASSERT_TRUE(pathResult.IsOk());
    ASSERT_TRUE(std::move(pathResult).Unwrap() == "/data/a/b/c/model.ductmesh");
}

// LU12: Backslash in VFS path argument normalized
TEST(ManifestLoadAndMount, BackslashNormalized) {
    auto meshId = MakeTestAssetId(1, 1);
    auto texId = MakeTestAssetId(2, 2);
    auto matId = MakeTestAssetId(3, 3);

    auto jsonStr = BuildMeshTexMatJson(meshId, texId, matId, true);
    auto jsonBytes = MakeBytes(jsonStr);

    auto tdResult = duct::tests::TempDir::Create("lu12");
    ASSERT_TRUE(tdResult.IsOk());
    duct::tests::TempDir dir = std::move(tdResult).Unwrap();
    auto modelDir = dir.Subpath("assets/models");
    WriteFile(modelDir / "model.ductmanifest", jsonBytes);

    duct::io::VFS vfs;
    duct::io::MountDesc mountDesc;
    mountDesc.virtualRoot = "/data";
    mountDesc.physicalRoot = dir.Path();
    auto mountVfsResult = vfs.Mount(mountDesc);
    ASSERT_TRUE(mountVfsResult.IsOk());

    duct::resource::AssetRegistry registry;
    // Use backslashes in the path argument
    auto result = duct::asset_manifest_io::LoadAndMountManifest(
        vfs, registry, "\\data\\assets\\models\\model.ductmanifest");
    ASSERT_TRUE(result.IsOk());
    auto mountInfo = std::move(result).Unwrap();

    ASSERT_TRUE(mountInfo.registeredCount == 3);
    auto pathResult = registry.GetPath(meshId);
    ASSERT_TRUE(pathResult.IsOk());
    ASSERT_TRUE(std::move(pathResult).Unwrap() == "/data/assets/models/model.ductmesh");
}

// LU13: Path without leading slash — "data/model.ductmanifest" normalized to
// "/data/model.ductmanifest"
TEST(ManifestLoadAndMount, NoLeadingSlashNormalized) {
    auto meshId = MakeTestAssetId(1, 1);

    std::string json =
        R"({"manifestVersion":3,"rootMeshAssetId":")" + FormatId(meshId) +
        R"(","assets":[{"assetId":")" + FormatId(meshId) + R"(","artifactId":")" +
        FormatArtifactId(MakeTestArtifactId(0x5000000000000000ULL, 7ULL)) + R"(","typeName":")" +
        std::string(duct::resource::ResourceTraits<duct::resource::MeshResource>::GetTypeName()) +
        R"(","path":"bare.ductmesh","kind":"mesh","slot":0}]})";

    auto jsonBytes = MakeBytes(json);

    auto tdResult = duct::tests::TempDir::Create("lu13");
    ASSERT_TRUE(tdResult.IsOk());
    duct::tests::TempDir dir = std::move(tdResult).Unwrap();
    WriteFile(dir.Subpath("model.ductmanifest"), jsonBytes);

    duct::io::VFS vfs;
    duct::io::MountDesc mountDesc;
    mountDesc.virtualRoot = "/data";
    mountDesc.physicalRoot = dir.Path();
    auto mountVfsResult = vfs.Mount(mountDesc);
    ASSERT_TRUE(mountVfsResult.IsOk());

    duct::resource::AssetRegistry registry;
    // No leading slash; normalization adds one
    auto result =
        duct::asset_manifest_io::LoadAndMountManifest(vfs, registry, "data/model.ductmanifest");
    ASSERT_TRUE(result.IsOk());
    auto mountInfo = std::move(result).Unwrap();

    ASSERT_TRUE(mountInfo.registeredCount == 1);
    // virtualRoot derived as "/data" since path is "/data/model.ductmanifest"
    auto pathResult = registry.GetPath(meshId);
    ASSERT_TRUE(pathResult.IsOk());
    ASSERT_TRUE(std::move(pathResult).Unwrap() == "/data/bare.ductmesh");
}
