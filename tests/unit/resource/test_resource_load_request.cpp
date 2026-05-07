#include "engine/core/error/error_code.h"
#include "engine/core/io/vfs.h"
#include "engine/resource/asset_manifest.h"
#include "engine/resource/asset_registry.h"
#include "engine/resource/resource_load_request.h"
#include "engine/resource/resource_types/material_resource.h"
#include "engine/resource/resource_types/mesh_resource.h"
#include "engine/resource/resource_types/texture_resource.h"

#include <cassert>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <utility>
#include <vector>

using duct::resource::AssetRegistry;
using duct::resource::ResourceLoadRequest;
using duct::resource::ResourceRegistry;

// Helpers

static auto MakeSimpleMesh() -> duct::resource::MeshResource {
    std::vector<duct::resource::StaticMeshVertex> verts(3);
    verts[0].position = {0.0f, 0.0f, 0.0f};
    verts[0].normal = {0.0f, 1.0f, 0.0f};
    verts[1].position = {1.0f, 0.0f, 0.0f};
    verts[1].normal = {0.0f, 1.0f, 0.0f};
    verts[2].position = {0.0f, 0.0f, 1.0f};
    verts[2].normal = {0.0f, 1.0f, 0.0f};
    std::vector<std::uint32_t> indices = {0, 1, 2};
    return duct::resource::MeshResource(std::move(verts), std::move(indices));
}

static auto MakeSimpleTexture() -> duct::resource::TextureResource {
    std::vector<std::byte> pixels(4 * 4 * 4); // 4x4 RGBA8
    return duct::resource::TextureResource(4, 4, duct::resource::TextureFormat::R8G8B8A8_UNorm,
                                           std::move(pixels));
}

static auto MakeSimpleMaterial() -> duct::resource::MaterialResource {
    duct::resource::MaterialResource mat;
    return mat;
}

static auto CreateTempDir() -> std::filesystem::path {
    static std::uint32_t counter = 0;
    auto dir = std::filesystem::temp_directory_path() /
               ("duct_test_resource_load_request_" + std::to_string(counter++));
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
    std::ofstream file(path, std::ios::binary);
    file.write(reinterpret_cast<const char*>(bytes.data()),
               static_cast<std::streamsize>(bytes.size()));
}

static void SetupVFS(duct::io::VFS& vfs, const std::filesystem::path& tempDir,
                     const std::string& virtualRoot = "/test/") {
    duct::io::MountDesc mount;
    mount.virtualRoot = virtualRoot;
    mount.physicalRoot = tempDir;
    auto result = vfs.Mount(mount);
    assert(result.IsOk());
}

using MeshType = duct::resource::MeshResource;
using TextureType = duct::resource::TextureResource;
using MaterialType = duct::resource::MaterialResource;

// LR1: Valid load via request
static void TestValidLoadViaRequest() {
    auto tempDir = CreateTempDir();
    auto meshBytes = duct::resource::WriteMeshToBytes(MakeSimpleMesh());
    assert(meshBytes.IsOk());
    WriteBinaryFile(tempDir / "model.ductmesh", std::move(meshBytes).Unwrap());

    duct::io::VFS vfs;
    SetupVFS(vfs, tempDir);
    duct::resource::ResourceRegistry resources(vfs);

    duct::resource::AssetRegistry assets;
    auto meshId = duct::core::AssetId{1, 1};
    auto regResult = assets.RegisterAsset(meshId, "/test/model.ductmesh",
                                          duct::resource::ResourceTraits<MeshType>::GetTypeHash());
    assert(regResult.IsOk());

    auto result = duct::resource::LoadResourceNow<MeshType>(
        resources, assets, ResourceLoadRequest::For<MeshType>(meshId));
    assert(result.IsOk());
    auto handle = std::move(result).Unwrap();
    assert(!handle.IsNull());

    auto getResult = resources.Get<MeshType>(handle);
    assert(getResult.IsOk());

    RemoveTempDir(tempDir);
}

// LR2: Null AssetId rejected
static void TestNullAssetIdRejected() {
    duct::io::VFS vfs;
    ResourceRegistry resources(vfs);
    AssetRegistry assets;

    auto result = duct::resource::LoadResourceNow<MeshType>(
        resources, assets, ResourceLoadRequest::For<MeshType>(duct::core::AssetId::Null()));
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidData);
}

// LR3: typeHash mismatch (request vs T)
static void TestTypeHashMismatchRequestVsT() {
    duct::io::VFS vfs;
    ResourceRegistry resources(vfs);
    AssetRegistry assets;

    auto meshId = duct::core::AssetId{1, 1};
    ResourceLoadRequest req;
    req.assetId = meshId;
    req.expectedTypeHash = duct::resource::ResourceTraits<TextureType>::GetTypeHash();

    auto result = duct::resource::LoadResourceNow<MeshType>(resources, assets, req);
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::ResourceTypeMismatch);
}

// LR4: AssetId not in AssetRegistry
static void TestAssetIdNotInRegistry() {
    duct::io::VFS vfs;
    ResourceRegistry resources(vfs);
    AssetRegistry assets;

    auto meshId = duct::core::AssetId{1, 1};
    auto result = duct::resource::LoadResourceNow<MeshType>(
        resources, assets, ResourceLoadRequest::For<MeshType>(meshId));
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::AssetNotFound);
}

// LR5: Registered typeHash mismatch vs T
static void TestRegisteredTypeHashMismatch() {
    auto tempDir = CreateTempDir();
    auto meshBytes = duct::resource::WriteMeshToBytes(MakeSimpleMesh());
    assert(meshBytes.IsOk());
    WriteBinaryFile(tempDir / "model.ductmesh", std::move(meshBytes).Unwrap());

    duct::io::VFS vfs;
    SetupVFS(vfs, tempDir);
    ResourceRegistry resources(vfs);

    AssetRegistry assets;
    auto meshId = duct::core::AssetId{1, 1};
    // Register with Texture typeHash but actual file is a mesh
    auto regResult = assets.RegisterAsset(
        meshId, "/test/model.ductmesh",
        duct::resource::ResourceTraits<TextureType>::GetTypeHash());
    assert(regResult.IsOk());

    auto result = duct::resource::LoadResourceNow<MeshType>(
        resources, assets, ResourceLoadRequest::For<MeshType>(meshId));
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::ResourceTypeMismatch);

    RemoveTempDir(tempDir);
}

// LR6: File not found at VFS path
static void TestFileNotFoundAtVfsPath() {
    auto tempDir = CreateTempDir();

    duct::io::VFS vfs;
    SetupVFS(vfs, tempDir);
    ResourceRegistry resources(vfs);

    AssetRegistry assets;
    auto meshId = duct::core::AssetId{1, 1};
    auto regResult = assets.RegisterAsset(meshId, "/test/nonexistent.ductmesh",
                                          duct::resource::ResourceTraits<MeshType>::GetTypeHash());
    assert(regResult.IsOk());

    auto result = duct::resource::LoadResourceNow<MeshType>(
        resources, assets, ResourceLoadRequest::For<MeshType>(meshId));
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::ResourceNotFound);

    RemoveTempDir(tempDir);
}

// LR7: Corrupted file
static void TestCorruptedFile() {
    auto tempDir = CreateTempDir();
    std::string garbage = "this is garbage not a valid mesh file";
    std::vector<std::byte> garbageBytes(garbage.size());
    std::memcpy(garbageBytes.data(), garbage.data(), garbage.size());
    WriteBinaryFile(tempDir / "bad.ductmesh", garbageBytes);

    duct::io::VFS vfs;
    SetupVFS(vfs, tempDir);
    ResourceRegistry resources(vfs);

    AssetRegistry assets;
    auto meshId = duct::core::AssetId{1, 1};
    auto regResult = assets.RegisterAsset(meshId, "/test/bad.ductmesh",
                                          duct::resource::ResourceTraits<MeshType>::GetTypeHash());
    assert(regResult.IsOk());

    auto result = duct::resource::LoadResourceNow<MeshType>(
        resources, assets, ResourceLoadRequest::For<MeshType>(meshId));
    assert(result.IsErr());

    RemoveTempDir(tempDir);
}

// LR8: Load all three resource types
static void TestLoadAllThreeResourceTypes() {
    auto tempDir = CreateTempDir();

    auto meshBytes = duct::resource::WriteMeshToBytes(MakeSimpleMesh());
    assert(meshBytes.IsOk());
    WriteBinaryFile(tempDir / "model.ductmesh", std::move(meshBytes).Unwrap());

    auto texBytes = duct::resource::WriteTextureToBytes(MakeSimpleTexture());
    assert(texBytes.IsOk());
    WriteBinaryFile(tempDir / "model_0.ducttexture", std::move(texBytes).Unwrap());

    auto matBytes = duct::resource::WriteMaterialToBytes(MakeSimpleMaterial());
    assert(matBytes.IsOk());
    WriteBinaryFile(tempDir / "model_0.ductmaterial", std::move(matBytes).Unwrap());

    duct::io::VFS vfs;
    SetupVFS(vfs, tempDir);
    ResourceRegistry resources(vfs);

    AssetRegistry assets;
    auto meshId = duct::core::AssetId{1, 1};
    auto texId = duct::core::AssetId{2, 2};
    auto matId = duct::core::AssetId{3, 3};

    assert(assets.RegisterAsset(meshId, "/test/model.ductmesh",
                                duct::resource::ResourceTraits<MeshType>::GetTypeHash()).IsOk());
    assert(assets.RegisterAsset(texId, "/test/model_0.ducttexture",
                                duct::resource::ResourceTraits<TextureType>::GetTypeHash()).IsOk());
    assert(assets.RegisterAsset(matId, "/test/model_0.ductmaterial",
                                duct::resource::ResourceTraits<MaterialType>::GetTypeHash()).IsOk());

    auto meshResult = duct::resource::LoadResourceNow<MeshType>(
        resources, assets, ResourceLoadRequest::For<MeshType>(meshId));
    assert(meshResult.IsOk());

    auto texResult = duct::resource::LoadResourceNow<TextureType>(
        resources, assets, ResourceLoadRequest::For<TextureType>(texId));
    assert(texResult.IsOk());

    auto matResult = duct::resource::LoadResourceNow<MaterialType>(
        resources, assets, ResourceLoadRequest::For<MaterialType>(matId));
    assert(matResult.IsOk());

    RemoveTempDir(tempDir);
}

// LR9: Request with default (zero) typeHash rejected
static void TestZeroTypeHashRejected() {
    duct::io::VFS vfs;
    ResourceRegistry resources(vfs);
    AssetRegistry assets;

    auto meshId = duct::core::AssetId{1, 1};
    ResourceLoadRequest req{meshId, 0};

    auto result = duct::resource::LoadResourceNow<MeshType>(resources, assets, req);
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::ResourceTypeMismatch);
}

// LR10: For<T> factory sets correct typeHash
static void TestForFactoryCorrectTypeHash() {
    auto meshId = duct::core::AssetId{1, 1};

    auto req = ResourceLoadRequest::For<MeshType>(meshId);
    assert(req.assetId == meshId);
    assert(req.expectedTypeHash == duct::resource::ResourceTraits<MeshType>::GetTypeHash());

    auto texReq = ResourceLoadRequest::For<TextureType>(duct::core::AssetId{2, 2});
    assert(texReq.expectedTypeHash ==
           duct::resource::ResourceTraits<TextureType>::GetTypeHash());

    auto matReq = ResourceLoadRequest::For<MaterialType>(duct::core::AssetId{3, 3});
    assert(matReq.expectedTypeHash ==
           duct::resource::ResourceTraits<MaterialType>::GetTypeHash());
}

// LR11: Already-loaded resource (refcount bump)
static void TestAlreadyLoadedRefcountBump() {
    auto tempDir = CreateTempDir();
    auto meshBytes = duct::resource::WriteMeshToBytes(MakeSimpleMesh());
    assert(meshBytes.IsOk());
    WriteBinaryFile(tempDir / "model.ductmesh", std::move(meshBytes).Unwrap());

    duct::io::VFS vfs;
    SetupVFS(vfs, tempDir);
    ResourceRegistry resources(vfs);

    AssetRegistry assets;
    auto meshId = duct::core::AssetId{1, 1};
    auto regResult = assets.RegisterAsset(meshId, "/test/model.ductmesh",
                                          duct::resource::ResourceTraits<MeshType>::GetTypeHash());
    assert(regResult.IsOk());

    // First load
    auto r1 = duct::resource::LoadResourceNow<MeshType>(
        resources, assets, ResourceLoadRequest::For<MeshType>(meshId));
    assert(r1.IsOk());
    auto h1 = std::move(r1).Unwrap();

    // Second load — same resource, should bump refcount
    auto r2 = duct::resource::LoadResourceNow<MeshType>(
        resources, assets, ResourceLoadRequest::For<MeshType>(meshId));
    assert(r2.IsOk());
    auto h2 = std::move(r2).Unwrap();

    assert(!h1.IsNull());
    assert(!h2.IsNull());

    // Unload H1 — resource should still be alive via H2
    auto unloadResult = resources.Unload<MeshType>(h1);
    assert(unloadResult.IsOk());

    auto getResult = resources.Get<MeshType>(h2);
    assert(getResult.IsOk());

    RemoveTempDir(tempDir);
}

// LR12: FromMountedAsset factory preserves mount summary
static void TestFromMountedAssetFactoryPreserves() {
    auto assetId = duct::core::AssetId{42, 42};
    duct::resource::ManifestMountedAsset mountedAsset;
    mountedAsset.assetId = assetId;
    mountedAsset.kind = duct::resource::ManifestAssetKind::Mesh;
    mountedAsset.slot = 0;
    mountedAsset.typeHash = duct::resource::ResourceTraits<MeshType>::GetTypeHash();
    mountedAsset.vfsPath = "/models/model.ductmesh";
    mountedAsset.newlyRegistered = true;

    auto req = ResourceLoadRequest::FromMountedAsset(mountedAsset);
    assert(req.assetId == assetId);
    assert(req.expectedTypeHash == duct::resource::ResourceTraits<MeshType>::GetTypeHash());
}

int main() {
    TestValidLoadViaRequest();
    TestNullAssetIdRejected();
    TestTypeHashMismatchRequestVsT();
    TestAssetIdNotInRegistry();
    TestRegisteredTypeHashMismatch();
    TestFileNotFoundAtVfsPath();
    TestCorruptedFile();
    TestLoadAllThreeResourceTypes();
    TestZeroTypeHashRejected();
    TestForFactoryCorrectTypeHash();
    TestAlreadyLoadedRefcountBump();
    TestFromMountedAssetFactoryPreserves();
    return 0;
}
