#include "engine/core/error/error_code.h"
#include "engine/core/io/vfs.h"
#include "engine/resource/asset_manifest.h"
#include "engine/resource/asset_registry.h"
#include "engine/resource/resource_load_request.h"
#include "engine/resource/resource_types/material_resource.h"
#include "engine/resource/resource_types/mesh_resource.h"
#include "engine/resource/resource_types/texture_resource.h"
#include "tests/shared/temp_dir.h"

#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <gtest/gtest.h>
#include <string>
#include <utility>
#include <vector>

using duct::resource::AssetRegistry;
using duct::resource::LoadRequest;
using duct::resource::Registry;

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
    EXPECT_TRUE(result.IsOk());
}

using MeshType = duct::resource::MeshResource;
using TextureType = duct::resource::TextureResource;
using MaterialType = duct::resource::MaterialResource;

// Valid load via request
TEST(ResourceLoadRequest, ValidLoadViaRequest) {
    auto temp = duct::tests::TempDir::Create("resource_load_request");
    ASSERT_TRUE(temp.IsOk()) << temp.GetError().Message();
    auto directory = std::move(temp).Unwrap();
    const auto& tempDir = directory.Path();
    auto meshBytes = duct::resource::WriteMeshToBytes(MakeSimpleMesh());
    ASSERT_TRUE(meshBytes.IsOk());
    WriteBinaryFile(tempDir / "model.ductmesh", std::move(meshBytes).Unwrap());

    duct::io::VFS vfs;
    SetupVFS(vfs, tempDir);
    duct::resource::Registry resources(vfs);

    duct::resource::AssetRegistry assets;
    auto meshId = duct::core::AssetId{1, 1};
    auto regResult = assets.RegisterAsset(meshId, "/test/model.ductmesh",
                                          duct::resource::Traits<MeshType>::GetTypeHash());
    EXPECT_TRUE(regResult.IsOk());

    auto result = duct::resource::LoadResourceNow<MeshType>(resources, assets,
                                                            LoadRequest::For<MeshType>(meshId));
    ASSERT_TRUE(result.IsOk());
    auto handle = std::move(result).Unwrap();
    EXPECT_TRUE(!handle.IsNull());

    auto getResult = resources.Get<MeshType>(handle);
    EXPECT_TRUE(getResult.IsOk());
}

// Null AssetId rejected
TEST(ResourceLoadRequest, NullAssetIdRejected) {
    duct::io::VFS vfs;
    Registry resources(vfs);
    AssetRegistry assets;

    auto result = duct::resource::LoadResourceNow<MeshType>(
        resources, assets, LoadRequest::For<MeshType>(duct::core::AssetId::Null()));
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
}

// typeHash mismatch (request vs T)
TEST(ResourceLoadRequest, TypeHashMismatchRequestVsT) {
    duct::io::VFS vfs;
    Registry resources(vfs);
    AssetRegistry assets;

    auto meshId = duct::core::AssetId{1, 1};
    LoadRequest req;
    req.assetId = meshId;
    req.expectedTypeHash = duct::resource::Traits<TextureType>::GetTypeHash();

    auto result = duct::resource::LoadResourceNow<MeshType>(resources, assets, req);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::ResourceTypeMismatch);
}

// AssetId not in AssetRegistry
TEST(ResourceLoadRequest, AssetIdNotInRegistry) {
    duct::io::VFS vfs;
    Registry resources(vfs);
    AssetRegistry assets;

    auto meshId = duct::core::AssetId{1, 1};
    auto result = duct::resource::LoadResourceNow<MeshType>(resources, assets,
                                                            LoadRequest::For<MeshType>(meshId));
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::AssetNotFound);
}

// Registered typeHash mismatch vs T
TEST(ResourceLoadRequest, RegisteredTypeHashMismatch) {
    auto temp = duct::tests::TempDir::Create("resource_load_request");
    ASSERT_TRUE(temp.IsOk()) << temp.GetError().Message();
    auto directory = std::move(temp).Unwrap();
    const auto& tempDir = directory.Path();
    auto meshBytes = duct::resource::WriteMeshToBytes(MakeSimpleMesh());
    ASSERT_TRUE(meshBytes.IsOk());
    WriteBinaryFile(tempDir / "model.ductmesh", std::move(meshBytes).Unwrap());

    duct::io::VFS vfs;
    SetupVFS(vfs, tempDir);
    Registry resources(vfs);

    AssetRegistry assets;
    auto meshId = duct::core::AssetId{1, 1};
    // Register with Texture typeHash but actual file is a mesh
    auto regResult = assets.RegisterAsset(meshId, "/test/model.ductmesh",
                                          duct::resource::Traits<TextureType>::GetTypeHash());
    EXPECT_TRUE(regResult.IsOk());

    auto result = duct::resource::LoadResourceNow<MeshType>(resources, assets,
                                                            LoadRequest::For<MeshType>(meshId));
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::ResourceTypeMismatch);
}

// File not found at VFS path
TEST(ResourceLoadRequest, FileNotFoundAtVfsPath) {
    auto temp = duct::tests::TempDir::Create("resource_load_request");
    ASSERT_TRUE(temp.IsOk()) << temp.GetError().Message();
    auto directory = std::move(temp).Unwrap();
    const auto& tempDir = directory.Path();

    duct::io::VFS vfs;
    SetupVFS(vfs, tempDir);
    Registry resources(vfs);

    AssetRegistry assets;
    auto meshId = duct::core::AssetId{1, 1};
    auto regResult = assets.RegisterAsset(meshId, "/test/nonexistent.ductmesh",
                                          duct::resource::Traits<MeshType>::GetTypeHash());
    EXPECT_TRUE(regResult.IsOk());

    auto result = duct::resource::LoadResourceNow<MeshType>(resources, assets,
                                                            LoadRequest::For<MeshType>(meshId));
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::ResourceNotFound);
}

// Corrupted file
TEST(ResourceLoadRequest, CorruptedFile) {
    auto temp = duct::tests::TempDir::Create("resource_load_request");
    ASSERT_TRUE(temp.IsOk()) << temp.GetError().Message();
    auto directory = std::move(temp).Unwrap();
    const auto& tempDir = directory.Path();
    std::string garbage = "this is garbage not a valid mesh file";
    std::vector<std::byte> garbageBytes(garbage.size());
    std::memcpy(garbageBytes.data(), garbage.data(), garbage.size());
    WriteBinaryFile(tempDir / "bad.ductmesh", garbageBytes);

    duct::io::VFS vfs;
    SetupVFS(vfs, tempDir);
    Registry resources(vfs);

    AssetRegistry assets;
    auto meshId = duct::core::AssetId{1, 1};
    auto regResult = assets.RegisterAsset(meshId, "/test/bad.ductmesh",
                                          duct::resource::Traits<MeshType>::GetTypeHash());
    EXPECT_TRUE(regResult.IsOk());

    auto result = duct::resource::LoadResourceNow<MeshType>(resources, assets,
                                                            LoadRequest::For<MeshType>(meshId));
    EXPECT_TRUE(result.IsErr());
}

// Load all three resource types
TEST(ResourceLoadRequest, LoadAllThreeResourceTypes) {
    auto temp = duct::tests::TempDir::Create("resource_load_request");
    ASSERT_TRUE(temp.IsOk()) << temp.GetError().Message();
    auto directory = std::move(temp).Unwrap();
    const auto& tempDir = directory.Path();

    auto meshBytes = duct::resource::WriteMeshToBytes(MakeSimpleMesh());
    ASSERT_TRUE(meshBytes.IsOk());
    WriteBinaryFile(tempDir / "model.ductmesh", std::move(meshBytes).Unwrap());

    auto texBytes = duct::resource::WriteTextureToBytes(MakeSimpleTexture());
    ASSERT_TRUE(texBytes.IsOk());
    WriteBinaryFile(tempDir / "model_0.ducttex", std::move(texBytes).Unwrap());

    auto matBytes = duct::resource::WriteMaterialToBytes(MakeSimpleMaterial());
    ASSERT_TRUE(matBytes.IsOk());
    WriteBinaryFile(tempDir / "model_0.ductmat", std::move(matBytes).Unwrap());

    duct::io::VFS vfs;
    SetupVFS(vfs, tempDir);
    Registry resources(vfs);

    AssetRegistry assets;
    auto meshId = duct::core::AssetId{1, 1};
    auto texId = duct::core::AssetId{2, 2};
    auto matId = duct::core::AssetId{3, 3};

    EXPECT_TRUE(assets
                    .RegisterAsset(meshId, "/test/model.ductmesh",
                                   duct::resource::Traits<MeshType>::GetTypeHash())
                    .IsOk());
    EXPECT_TRUE(assets
                    .RegisterAsset(texId, "/test/model_0.ducttex",
                                   duct::resource::Traits<TextureType>::GetTypeHash())
                    .IsOk());
    EXPECT_TRUE(assets
                    .RegisterAsset(matId, "/test/model_0.ductmat",
                                   duct::resource::Traits<MaterialType>::GetTypeHash())
                    .IsOk());

    auto meshResult = duct::resource::LoadResourceNow<MeshType>(resources, assets,
                                                                LoadRequest::For<MeshType>(meshId));
    EXPECT_TRUE(meshResult.IsOk());

    auto texResult = duct::resource::LoadResourceNow<TextureType>(
        resources, assets, LoadRequest::For<TextureType>(texId));
    EXPECT_TRUE(texResult.IsOk());

    auto matResult = duct::resource::LoadResourceNow<MaterialType>(
        resources, assets, LoadRequest::For<MaterialType>(matId));
    EXPECT_TRUE(matResult.IsOk());
}

// Request with default (zero) typeHash rejected
TEST(ResourceLoadRequest, ZeroTypeHashRejected) {
    duct::io::VFS vfs;
    Registry resources(vfs);
    AssetRegistry assets;

    auto meshId = duct::core::AssetId{1, 1};
    LoadRequest req{meshId, 0};

    auto result = duct::resource::LoadResourceNow<MeshType>(resources, assets, req);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::ResourceTypeMismatch);
}

// For<T> factory sets correct typeHash
TEST(ResourceLoadRequest, ForFactoryCorrectTypeHash) {
    auto meshId = duct::core::AssetId{1, 1};

    auto req = LoadRequest::For<MeshType>(meshId);
    EXPECT_TRUE(req.assetId == meshId);
    EXPECT_TRUE(req.expectedTypeHash == duct::resource::Traits<MeshType>::GetTypeHash());

    auto texReq = LoadRequest::For<TextureType>(duct::core::AssetId{2, 2});
    EXPECT_TRUE(texReq.expectedTypeHash == duct::resource::Traits<TextureType>::GetTypeHash());

    auto matReq = LoadRequest::For<MaterialType>(duct::core::AssetId{3, 3});
    EXPECT_TRUE(matReq.expectedTypeHash == duct::resource::Traits<MaterialType>::GetTypeHash());
}

// Already-loaded resource (refcount bump)
TEST(ResourceLoadRequest, AlreadyLoadedRefcountBump) {
    auto temp = duct::tests::TempDir::Create("resource_load_request");
    ASSERT_TRUE(temp.IsOk()) << temp.GetError().Message();
    auto directory = std::move(temp).Unwrap();
    const auto& tempDir = directory.Path();
    auto meshBytes = duct::resource::WriteMeshToBytes(MakeSimpleMesh());
    ASSERT_TRUE(meshBytes.IsOk());
    WriteBinaryFile(tempDir / "model.ductmesh", std::move(meshBytes).Unwrap());

    duct::io::VFS vfs;
    SetupVFS(vfs, tempDir);
    Registry resources(vfs);

    AssetRegistry assets;
    auto meshId = duct::core::AssetId{1, 1};
    auto regResult = assets.RegisterAsset(meshId, "/test/model.ductmesh",
                                          duct::resource::Traits<MeshType>::GetTypeHash());
    EXPECT_TRUE(regResult.IsOk());

    // First load
    auto r1 = duct::resource::LoadResourceNow<MeshType>(resources, assets,
                                                        LoadRequest::For<MeshType>(meshId));
    ASSERT_TRUE(r1.IsOk());
    auto h1 = std::move(r1).Unwrap();

    // Second load — same resource, should bump refcount
    auto r2 = duct::resource::LoadResourceNow<MeshType>(resources, assets,
                                                        LoadRequest::For<MeshType>(meshId));
    ASSERT_TRUE(r2.IsOk());
    auto h2 = std::move(r2).Unwrap();

    EXPECT_TRUE(!h1.IsNull());
    EXPECT_TRUE(!h2.IsNull());

    // Unload H1 — resource should still be alive via H2
    auto unloadResult = resources.Unload<MeshType>(h1);
    EXPECT_TRUE(unloadResult.IsOk());

    auto getResult = resources.Get<MeshType>(h2);
    EXPECT_TRUE(getResult.IsOk());
}

// FromMountedAsset factory preserves mount summary
TEST(ResourceLoadRequest, FromMountedAssetFactoryPreserves) {
    auto assetId = duct::core::AssetId{42, 42};
    duct::resource::ManifestMountedAsset mountedAsset;
    mountedAsset.assetId = assetId;
    mountedAsset.kind = duct::resource::ManifestAssetKind::Mesh;
    mountedAsset.slot = 0;
    mountedAsset.typeHash = duct::resource::Traits<MeshType>::GetTypeHash();
    mountedAsset.vfsPath = "/models/model.ductmesh";
    mountedAsset.action = duct::resource::ManifestMountAction::Registered;

    auto req = LoadRequest::FromMountedAsset(mountedAsset);
    EXPECT_TRUE(req.assetId == assetId);
    EXPECT_TRUE(req.expectedTypeHash == duct::resource::Traits<MeshType>::GetTypeHash());
}
