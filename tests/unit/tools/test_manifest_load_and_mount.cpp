#include "tools/asset_manifest_io/asset_manifest_json.h"

#include "tests/shared/temp_dir.h"

#include "engine/core/error/error_code.h"
#include "engine/core/identity/artifact_id.h"
#include "engine/core/identity/guid.h"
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
#include <string_view>
#include <utility>
#include <vector>

using duct::core::AssetId;
using duct::core::ArtifactId;
using duct::resource::AssetManifest;
using duct::resource::AssetRegistry;
using duct::resource::ManifestAssetKind;
using duct::resource::ManifestDependency;
using duct::resource::ManifestDependencyUsage;
using duct::resource::ManifestEntry;
using duct::resource::ManifestMountDesc;

namespace {

[[noreturn]] void FailCheck(const char* expression, const char* file, int line) {
    std::fprintf(stderr, "Check failed: %s (%s:%d)\n", expression, file, line);
    std::exit(1);
}

void Check(bool condition, const char* expression, const char* file, int line) {
    if (!condition) {
        FailCheck(expression, file, line);
    }
}

template <typename T>
void CheckOk(const duct::Result<T>& result, const char* expression, const char* file, int line) {
    if (result.IsErr()) {
        std::fprintf(stderr, "Check failed: %s (%s:%d): %s\n", expression, file, line,
                     std::string(result.GetMessage()).c_str());
        std::exit(1);
    }
}

void CheckOk(const duct::Result<void>& result, const char* expression, const char* file, int line) {
    if (result.IsErr()) {
        std::fprintf(stderr, "Check failed: %s (%s:%d): %s\n", expression, file, line,
                     std::string(result.GetMessage()).c_str());
        std::exit(1);
    }
}

void RunTest(const char* name, void (*test)()) {
    std::fprintf(stderr, "[manifest-load-mount] %s\n", name);
    test();
}

} // namespace

#define DUCT_TEST_CHECK(expression) Check((expression), #expression, __FILE__, __LINE__)
#define DUCT_TEST_CHECK_OK(result) CheckOk((result), #result, __FILE__, __LINE__)
#undef assert
#define assert(expression) DUCT_TEST_CHECK(expression)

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
static void TestFullPipelineExplicitVirtualRoot() {
    auto meshId = MakeTestAssetId(1, 1);
    auto texId = MakeTestAssetId(2, 2);
    auto matId = MakeTestAssetId(3, 3);

    auto jsonStr = BuildMeshTexMatJson(meshId, texId, matId, true);
    auto jsonBytes = MakeBytes(jsonStr);

    auto tdResult = duct::tests::TempDir::Create("lu1");
    assert(tdResult.IsOk());
    duct::tests::TempDir dir = std::move(tdResult).Unwrap();
    WriteFile(dir.Subpath("model.ductmanifest"), jsonBytes);

    duct::io::VFS vfs;
    duct::io::MountDesc mountDesc;
    mountDesc.virtualRoot = "/data";
    mountDesc.physicalRoot = dir.Path();
    auto mountResult = vfs.Mount(mountDesc);
    assert(mountResult.IsOk());

    duct::resource::AssetRegistry registry;
    duct::resource::ManifestMountDesc overrideDesc;
    overrideDesc.virtualRoot = "/game/models";
    overrideDesc.allowIdempotent = true;

    auto result = duct::asset_manifest_io::LoadAndMountManifest(
        vfs, registry, "/data/model.ductmanifest", &overrideDesc);
    DUCT_TEST_CHECK_OK(result);
    auto mountInfo = std::move(result).Unwrap();

    assert(mountInfo.registeredCount == 3);
    assert(mountInfo.rootMeshAssetId == meshId);
    assert(registry.GetEntryCount() == 3);
    assert(registry.IsRegistered(meshId));

    auto pathResult = registry.GetPath(meshId);
    assert(pathResult.IsOk());
    assert(std::move(pathResult).Unwrap() == "/game/models/model.ductmesh");
}

// LU2: Auto-derived virtualRoot — manifest at "/data/assets/models/model.ductmanifest"
static void TestAutoDerivedVirtualRoot() {
    auto meshId = MakeTestAssetId(1, 1);
    auto texId = MakeTestAssetId(2, 2);
    auto matId = MakeTestAssetId(3, 3);

    auto jsonStr = BuildMeshTexMatJson(meshId, texId, matId, true);
    auto jsonBytes = MakeBytes(jsonStr);

    auto tdResult = duct::tests::TempDir::Create("lu2");
    assert(tdResult.IsOk());
    duct::tests::TempDir dir = std::move(tdResult).Unwrap();
    auto modelDir = dir.Subpath("assets/models");
    WriteFile(modelDir / "model.ductmanifest", jsonBytes);

    duct::io::VFS vfs;
    duct::io::MountDesc mountDesc;
    mountDesc.virtualRoot = "/data";
    mountDesc.physicalRoot = dir.Path();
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
}

// LU3: Manifest at mount root level — "/data/model.ductmanifest"
static void TestManifestAtRootLevel() {
    auto meshId = MakeTestAssetId(1, 1);

    std::string json =
        R"({"manifestVersion":3,"rootMeshAssetId":")" + FormatId(meshId) +
        R"(","assets":[{"assetId":")" + FormatId(meshId) + R"(","artifactId":")" +
        FormatArtifactId(MakeTestArtifactId(0x5000000000000000ULL, 4ULL)) +
        R"(","typeName":")" +
        std::string(duct::resource::ResourceTraits<duct::resource::MeshResource>::GetTypeName()) +
        R"(","path":"root_model.ductmesh","kind":"mesh","slot":0}]})";

    auto jsonBytes = MakeBytes(json);

    auto tdResult = duct::tests::TempDir::Create("lu3");
    assert(tdResult.IsOk());
    duct::tests::TempDir dir = std::move(tdResult).Unwrap();
    WriteFile(dir.Subpath("model.ductmanifest"), jsonBytes);

    duct::io::VFS vfs;
    duct::io::MountDesc mountDesc;
    mountDesc.virtualRoot = "/data";
    mountDesc.physicalRoot = dir.Path();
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
}

// LU4: VFS FileNotFound
static void TestVfsFileNotFound() {
    auto tdResult = duct::tests::TempDir::Create("lu4");
    assert(tdResult.IsOk());
    duct::tests::TempDir dir = std::move(tdResult).Unwrap();

    duct::io::VFS vfs;
    duct::io::MountDesc mountDesc;
    mountDesc.virtualRoot = "/data";
    mountDesc.physicalRoot = dir.Path();
    auto mountResult = vfs.Mount(mountDesc);
    assert(mountResult.IsOk());

    duct::resource::AssetRegistry registry;
    auto result = duct::asset_manifest_io::LoadAndMountManifest(vfs, registry,
                                                                "/data/nonexistent.ductmanifest");
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::FileNotFound);
}

// LU5: Invalid JSON in VFS
static void TestInvalidJsonInVfs() {
    auto jsonBytes = MakeBytes("this is not json at all");

    auto tdResult = duct::tests::TempDir::Create("lu5");
    assert(tdResult.IsOk());
    duct::tests::TempDir dir = std::move(tdResult).Unwrap();
    WriteFile(dir.Subpath("bad.ductmanifest"), jsonBytes);

    duct::io::VFS vfs;
    duct::io::MountDesc mountDesc;
    mountDesc.virtualRoot = "/data";
    mountDesc.physicalRoot = dir.Path();
    auto mountResult = vfs.Mount(mountDesc);
    assert(mountResult.IsOk());

    duct::resource::AssetRegistry registry;
    auto result =
        duct::asset_manifest_io::LoadAndMountManifest(vfs, registry, "/data/bad.ductmanifest");
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidData);
}

// LU6: Manifest with null rootMeshAssetId
static void TestManifestWithNullRoot() {
    auto meshId = MakeTestAssetId(1, 1);
    auto texId = MakeTestAssetId(2, 2);
    auto matId = MakeTestAssetId(3, 3);

    auto jsonStr = BuildMeshTexMatJson(meshId, texId, matId, false); // withRoot=false
    auto jsonBytes = MakeBytes(jsonStr);

    auto tdResult = duct::tests::TempDir::Create("lu6");
    assert(tdResult.IsOk());
    duct::tests::TempDir dir = std::move(tdResult).Unwrap();
    WriteFile(dir.Subpath("model.ductmanifest"), jsonBytes);

    duct::io::VFS vfs;
    duct::io::MountDesc mountDesc;
    mountDesc.virtualRoot = "/data";
    mountDesc.physicalRoot = dir.Path();
    auto mountResult = vfs.Mount(mountDesc);
    assert(mountResult.IsOk());

    duct::resource::AssetRegistry registry;
    auto result =
        duct::asset_manifest_io::LoadAndMountManifest(vfs, registry, "/data/model.ductmanifest");
    assert(result.IsOk());
    auto mountInfo = std::move(result).Unwrap();

    assert(mountInfo.rootMeshAssetId.IsNull());
    assert(mountInfo.registeredCount == 3);
}

// LU7: Valid JSON, invalid manifest version 99
static void TestInvalidManifestVersion() {
    std::string json =
        R"({"manifestVersion":99,"rootMeshAssetId":"00000000-0000-0001-0000-000000000001","assets":[{"assetId":"00000000-0000-0001-0000-000000000001","artifactId":"50000000-0000-0000-0000-000000000005","typeName":")" +
        std::string(duct::resource::ResourceTraits<duct::resource::MeshResource>::GetTypeName()) +
        R"(","path":"model.ductmesh","kind":"mesh","slot":0}]})";

    auto jsonBytes = MakeBytes(json);

    auto tdResult = duct::tests::TempDir::Create("lu7");
    assert(tdResult.IsOk());
    duct::tests::TempDir dir = std::move(tdResult).Unwrap();
    WriteFile(dir.Subpath("model.ductmanifest"), jsonBytes);

    duct::io::VFS vfs;
    duct::io::MountDesc mountDesc;
    mountDesc.virtualRoot = "/data";
    mountDesc.physicalRoot = dir.Path();
    auto mountResult = vfs.Mount(mountDesc);
    assert(mountResult.IsOk());

    duct::resource::AssetRegistry registry;
    auto result =
        duct::asset_manifest_io::LoadAndMountManifest(vfs, registry, "/data/model.ductmanifest");
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidData);
}

// LU8: Empty manifest file (0 bytes)
static void TestEmptyManifestFile() {
    std::vector<std::byte> emptyBytes;

    auto tdResult = duct::tests::TempDir::Create("lu8");
    assert(tdResult.IsOk());
    duct::tests::TempDir dir = std::move(tdResult).Unwrap();
    WriteFile(dir.Subpath("empty.ductmanifest"), emptyBytes);

    duct::io::VFS vfs;
    duct::io::MountDesc mountDesc;
    mountDesc.virtualRoot = "/data";
    mountDesc.physicalRoot = dir.Path();
    auto mountResult = vfs.Mount(mountDesc);
    assert(mountResult.IsOk());

    duct::resource::AssetRegistry registry;
    auto result =
        duct::asset_manifest_io::LoadAndMountManifest(vfs, registry, "/data/empty.ductmanifest");
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidData);
}

// LU9: Override desc with invalid explicit virtualRoot
static void TestOverrideDescInvalidVirtualRoot() {
    auto meshId = MakeTestAssetId(1, 1);
    auto texId = MakeTestAssetId(2, 2);
    auto matId = MakeTestAssetId(3, 3);

    auto jsonStr = BuildMeshTexMatJson(meshId, texId, matId, true);
    auto jsonBytes = MakeBytes(jsonStr);

    auto tdResult = duct::tests::TempDir::Create("lu9");
    assert(tdResult.IsOk());
    duct::tests::TempDir dir = std::move(tdResult).Unwrap();
    WriteFile(dir.Subpath("model.ductmanifest"), jsonBytes);

    duct::io::VFS vfs;
    duct::io::MountDesc mountDesc;
    mountDesc.virtualRoot = "/data";
    mountDesc.physicalRoot = dir.Path();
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
}

// LU10: Trailing slash on manifest path — rejected because normalized path lacks
// ".ductmanifest" suffix
static void TestTrailingSlashOnManifestPath() {
    auto jsonBytes = MakeBytes(
        R"({"manifestVersion":3,"rootMeshAssetId":"00000000-0000-0001-0000-000000000001","assets":[{"assetId":"00000000-0000-0001-0000-000000000001","artifactId":"50000000-0000-0000-0000-000000000006","typeName":")" +
        std::string(duct::resource::ResourceTraits<duct::resource::MeshResource>::GetTypeName()) +
        R"(","path":"model.ductmesh","kind":"mesh","slot":0}]})");

    auto tdResult = duct::tests::TempDir::Create("lu10");
    assert(tdResult.IsOk());
    duct::tests::TempDir dir = std::move(tdResult).Unwrap();
    WriteFile(dir.Subpath("model.ductmanifest"), jsonBytes);

    duct::io::VFS vfs;
    duct::io::MountDesc mountDesc;
    mountDesc.virtualRoot = "/data";
    mountDesc.physicalRoot = dir.Path();
    auto mountVfsResult = vfs.Mount(mountDesc);
    assert(mountVfsResult.IsOk());

    duct::resource::AssetRegistry registry;
    // Path "/foo/" normalizes to "/foo" which lacks ".ductmanifest"
    auto result = duct::asset_manifest_io::LoadAndMountManifest(vfs, registry, "/foo/");
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidPath);
}

// LU11: Nested multi-level manifest path "/data/a/b/c/model.ductmanifest"
static void TestNestedMultiLevelPath() {
    auto meshId = MakeTestAssetId(1, 1);
    auto texId = MakeTestAssetId(2, 2);
    auto matId = MakeTestAssetId(3, 3);

    auto jsonStr = BuildMeshTexMatJson(meshId, texId, matId, true);
    auto jsonBytes = MakeBytes(jsonStr);

    auto tdResult = duct::tests::TempDir::Create("lu11");
    assert(tdResult.IsOk());
    duct::tests::TempDir dir = std::move(tdResult).Unwrap();
    auto deepDir = dir.Subpath("a/b/c");
    WriteFile(deepDir / "model.ductmanifest", jsonBytes);

    duct::io::VFS vfs;
    duct::io::MountDesc mountDesc;
    mountDesc.virtualRoot = "/data";
    mountDesc.physicalRoot = dir.Path();
    auto mountVfsResult = vfs.Mount(mountDesc);
    assert(mountVfsResult.IsOk());

    duct::resource::AssetRegistry registry;
    auto result = duct::asset_manifest_io::LoadAndMountManifest(vfs, registry,
                                                                "/data/a/b/c/model.ductmanifest");
    assert(result.IsOk());
    auto mountInfo = std::move(result).Unwrap();

    assert(mountInfo.registeredCount == 3);
    auto pathResult = registry.GetPath(meshId);
    assert(pathResult.IsOk());
    assert(std::move(pathResult).Unwrap() == "/data/a/b/c/model.ductmesh");
}

// LU12: Backslash in VFS path argument normalized
static void TestBackslashNormalized() {
    auto meshId = MakeTestAssetId(1, 1);
    auto texId = MakeTestAssetId(2, 2);
    auto matId = MakeTestAssetId(3, 3);

    auto jsonStr = BuildMeshTexMatJson(meshId, texId, matId, true);
    auto jsonBytes = MakeBytes(jsonStr);

    auto tdResult = duct::tests::TempDir::Create("lu12");
    assert(tdResult.IsOk());
    duct::tests::TempDir dir = std::move(tdResult).Unwrap();
    auto modelDir = dir.Subpath("assets/models");
    WriteFile(modelDir / "model.ductmanifest", jsonBytes);

    duct::io::VFS vfs;
    duct::io::MountDesc mountDesc;
    mountDesc.virtualRoot = "/data";
    mountDesc.physicalRoot = dir.Path();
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
}

// LU13: Path without leading slash — "data/model.ductmanifest" normalized to
// "/data/model.ductmanifest"
static void TestNoLeadingSlashNormalized() {
    auto meshId = MakeTestAssetId(1, 1);

    std::string json =
        R"({"manifestVersion":3,"rootMeshAssetId":")" + FormatId(meshId) +
        R"(","assets":[{"assetId":")" + FormatId(meshId) + R"(","artifactId":")" +
        FormatArtifactId(MakeTestArtifactId(0x5000000000000000ULL, 7ULL)) +
        R"(","typeName":")" +
        std::string(duct::resource::ResourceTraits<duct::resource::MeshResource>::GetTypeName()) +
        R"(","path":"bare.ductmesh","kind":"mesh","slot":0}]})";

    auto jsonBytes = MakeBytes(json);

    auto tdResult = duct::tests::TempDir::Create("lu13");
    assert(tdResult.IsOk());
    duct::tests::TempDir dir = std::move(tdResult).Unwrap();
    WriteFile(dir.Subpath("model.ductmanifest"), jsonBytes);

    duct::io::VFS vfs;
    duct::io::MountDesc mountDesc;
    mountDesc.virtualRoot = "/data";
    mountDesc.physicalRoot = dir.Path();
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
}

int main() {
    RunTest("TestFullPipelineExplicitVirtualRoot", TestFullPipelineExplicitVirtualRoot);
    RunTest("TestAutoDerivedVirtualRoot", TestAutoDerivedVirtualRoot);
    RunTest("TestManifestAtRootLevel", TestManifestAtRootLevel);
    RunTest("TestVfsFileNotFound", TestVfsFileNotFound);
    RunTest("TestInvalidJsonInVfs", TestInvalidJsonInVfs);
    RunTest("TestManifestWithNullRoot", TestManifestWithNullRoot);
    RunTest("TestInvalidManifestVersion", TestInvalidManifestVersion);
    RunTest("TestEmptyManifestFile", TestEmptyManifestFile);
    RunTest("TestOverrideDescInvalidVirtualRoot", TestOverrideDescInvalidVirtualRoot);
    RunTest("TestTrailingSlashOnManifestPath", TestTrailingSlashOnManifestPath);
    RunTest("TestNestedMultiLevelPath", TestNestedMultiLevelPath);
    RunTest("TestBackslashNormalized", TestBackslashNormalized);
    RunTest("TestNoLeadingSlashNormalized", TestNoLeadingSlashNormalized);
    return 0;
}
