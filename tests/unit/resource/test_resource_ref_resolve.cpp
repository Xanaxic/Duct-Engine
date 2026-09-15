#include "engine/core/error/error_code.h"
#include "engine/core/io/vfs.h"
#include "engine/resource/asset_registry.h"
#include "engine/resource/resource_ref_resolve.h"
#include "engine/resource/resource_types/mesh_resource.h"
#include "engine/resource/resource_types/raw_data.h"

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <gtest/gtest.h>
#include <string>
#include <utility>
#include <vector>

// --- Helpers ---

static std::filesystem::path CreateTempDir() {
    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    const auto discriminator = reinterpret_cast<std::uintptr_t>(&stamp);

    for (std::uint32_t attempt = 0; attempt < 100; ++attempt) {
        auto path = std::filesystem::temp_directory_path() /
                    ("duct_test_resource_ref_resolve_" + std::to_string(stamp) + "_" +
                     std::to_string(discriminator) + "_" + std::to_string(attempt));
        if (std::filesystem::create_directory(path)) {
            return path;
        }
    }

    auto fallback = std::filesystem::temp_directory_path() /
                    ("duct_test_resource_ref_resolve_" + std::to_string(stamp) + "_" +
                     std::to_string(discriminator) + "_fallback");
    std::filesystem::create_directories(fallback);
    return fallback;
}

static void WriteTestFile(const std::filesystem::path& dir, const std::string& filename,
                          const std::string& content) {
    auto filepath = dir / filename;
    std::ofstream ofs(filepath, std::ios::binary);
    ofs.write(content.data(), static_cast<std::streamsize>(content.size()));
}

static void RemoveTempDir(const std::filesystem::path& dir) {
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
}

static void SetupVFS(duct::io::VFS& vfs, const std::filesystem::path& tempDir) {
    duct::io::MountDesc mount;
    mount.virtualRoot = "/test/";
    mount.physicalRoot = tempDir;
    auto result = vfs.Mount(mount);
    EXPECT_TRUE(result.IsOk());
}

// --- Tests ---

TEST(ResourceRefResolve, ResolveRefNullRef) {
    duct::resource::AssetRegistry assets;
    duct::io::VFS vfs;
    duct::resource::Registry resources(vfs);

    auto ref = duct::resource::Ref<duct::resource::RawData>::Null();
    auto result = duct::resource::ResolveRef(ref, assets, resources);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);
}

TEST(ResourceRefResolve, ResolveRefMissingAssetId) {
    duct::resource::AssetRegistry assets;
    duct::io::VFS vfs;
    duct::resource::Registry resources(vfs);

    duct::resource::Ref<duct::resource::RawData> ref;
    ref.assetId = duct::core::AssetId{42, 42};

    auto result = duct::resource::ResolveRef(ref, assets, resources);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::AssetNotFound);
}

TEST(ResourceRefResolve, ResolveRefTypeMismatch) {
    duct::resource::AssetRegistry assets;
    EXPECT_TRUE(assets
                    .RegisterAsset(duct::core::AssetId{1, 1}, "/test/data.bin",
                                   duct::resource::TypeHash("duct.resource.RawData"))
                    .IsOk());
    duct::io::VFS vfs;
    duct::resource::Registry resources(vfs);

    duct::resource::Ref<duct::resource::MeshResource> ref;
    ref.assetId = duct::core::AssetId{1, 1};

    auto result = duct::resource::ResolveRef(ref, assets, resources);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::ResourceTypeMismatch);
}

TEST(ResourceRefResolve, ResolveRefRawDataFromVFS) {
    auto tempDir = CreateTempDir();
    WriteTestFile(tempDir, "res_data.bin", "resolve me!");

    duct::resource::AssetRegistry assets;
    auto rawHash = duct::resource::Traits<duct::resource::RawData>::GetTypeHash();
    EXPECT_TRUE(
        assets.RegisterAsset(duct::core::AssetId{10, 20}, "/test/res_data.bin", rawHash).IsOk());

    duct::io::VFS vfs;
    SetupVFS(vfs, tempDir);
    duct::resource::Registry resources(vfs);

    duct::resource::Ref<duct::resource::RawData> ref;
    ref.assetId = duct::core::AssetId{10, 20};

    auto result = duct::resource::ResolveRef(ref, assets, resources);
    ASSERT_TRUE(result.IsOk());
    auto handle = std::move(result).Unwrap();
    EXPECT_TRUE(!handle.IsNull());
    EXPECT_TRUE(resources.GetLoadedCount() == 1);

    // Cache should be written.
    auto cached = ref.GetCachedHandle();
    EXPECT_TRUE(!cached.IsNull());
    EXPECT_TRUE(cached == handle);

    auto unloadResult = resources.Unload<duct::resource::RawData>(handle);
    EXPECT_TRUE(unloadResult.IsOk());
    EXPECT_TRUE(resources.GetLoadedCount() == 0);

    RemoveTempDir(tempDir);
}

TEST(ResourceRefResolve, ResolveRefMeshResourceViaRegisterLoaded) {
    duct::resource::AssetRegistry assets;
    auto meshHash = duct::resource::Traits<duct::resource::MeshResource>::GetTypeHash();
    EXPECT_TRUE(
        assets.RegisterAsset(duct::core::AssetId{30, 40}, "/test/preg_mesh.mesh", meshHash).IsOk());

    duct::io::VFS vfs;
    duct::resource::Registry resources(vfs);

    duct::resource::MeshResource mesh;
    auto regResult = resources.RegisterLoaded<duct::resource::MeshResource>("/test/preg_mesh.mesh",
                                                                            std::move(mesh));
    ASSERT_TRUE(regResult.IsOk());
    auto regHandle = std::move(regResult).Unwrap();

    duct::resource::Ref<duct::resource::MeshResource> ref;
    ref.assetId = duct::core::AssetId{30, 40};

    auto result = duct::resource::ResolveRef(ref, assets, resources);
    ASSERT_TRUE(result.IsOk());
    auto handle = std::move(result).Unwrap();
    EXPECT_TRUE(handle == regHandle);
    EXPECT_TRUE(resources.GetLoadedCount() == 1);

    auto unloadResult = resources.Unload<duct::resource::MeshResource>(regHandle);
    EXPECT_TRUE(unloadResult.IsOk());
    EXPECT_TRUE(resources.GetLoadedCount() == 0);
}

TEST(ResourceRefResolve, ResolveRefRepeatHitsCache) {
    auto tempDir = CreateTempDir();
    WriteTestFile(tempDir, "repeat.bin", "repeat test");

    duct::resource::AssetRegistry assets;
    auto rawHash = duct::resource::Traits<duct::resource::RawData>::GetTypeHash();
    EXPECT_TRUE(
        assets.RegisterAsset(duct::core::AssetId{50, 60}, "/test/repeat.bin", rawHash).IsOk());

    duct::io::VFS vfs;
    SetupVFS(vfs, tempDir);
    duct::resource::Registry resources(vfs);

    duct::resource::Ref<duct::resource::RawData> ref;
    ref.assetId = duct::core::AssetId{50, 60};

    auto r1 = duct::resource::ResolveRef(ref, assets, resources);
    ASSERT_TRUE(r1.IsOk());
    auto h1 = std::move(r1).Unwrap();
    EXPECT_TRUE(resources.GetLoadedCount() == 1);

    auto r2 = duct::resource::ResolveRef(ref, assets, resources);
    ASSERT_TRUE(r2.IsOk());
    auto h2 = std::move(r2).Unwrap();
    EXPECT_TRUE(h2 == h1);
    EXPECT_TRUE(resources.GetLoadedCount() == 1);

    auto unloadResult = resources.Unload<duct::resource::RawData>(h2);
    EXPECT_TRUE(unloadResult.IsOk());
    EXPECT_TRUE(resources.GetLoadedCount() == 0);

    RemoveTempDir(tempDir);
}

TEST(ResourceRefResolve, ResolveRefTwoRefsSameNoMultiply) {
    auto tempDir = CreateTempDir();
    WriteTestFile(tempDir, "two_refs.bin", "two refs test");

    duct::resource::AssetRegistry assets;
    auto rawHash = duct::resource::Traits<duct::resource::RawData>::GetTypeHash();
    EXPECT_TRUE(
        assets.RegisterAsset(duct::core::AssetId{70, 80}, "/test/two_refs.bin", rawHash).IsOk());

    duct::io::VFS vfs;
    SetupVFS(vfs, tempDir);
    duct::resource::Registry resources(vfs);

    duct::resource::Ref<duct::resource::RawData> ref1;
    ref1.assetId = duct::core::AssetId{70, 80};
    duct::resource::Ref<duct::resource::RawData> ref2;
    ref2.assetId = duct::core::AssetId{70, 80};

    auto r1 = duct::resource::ResolveRef(ref1, assets, resources);
    ASSERT_TRUE(r1.IsOk());
    auto h1 = std::move(r1).Unwrap();
    EXPECT_TRUE(resources.GetLoadedCount() == 1);

    auto r2 = duct::resource::ResolveRef(ref2, assets, resources);
    ASSERT_TRUE(r2.IsOk());
    auto h2 = std::move(r2).Unwrap();
    EXPECT_TRUE(h2 == h1);
    EXPECT_TRUE(resources.GetLoadedCount() == 1);

    auto unloadResult = resources.Unload<duct::resource::RawData>(h1);
    EXPECT_TRUE(unloadResult.IsOk());
    EXPECT_TRUE(resources.GetLoadedCount() == 0);

    RemoveTempDir(tempDir);
}

TEST(ResourceRefResolve, ResolveRefCopiedCacheInvalidates) {
    auto tempDir = CreateTempDir();
    WriteTestFile(tempDir, "copy_test.bin", "copy cache test");

    duct::resource::AssetRegistry assets;
    auto rawHash = duct::resource::Traits<duct::resource::RawData>::GetTypeHash();
    EXPECT_TRUE(
        assets.RegisterAsset(duct::core::AssetId{90, 100}, "/test/copy_test.bin", rawHash).IsOk());

    duct::io::VFS vfs;
    SetupVFS(vfs, tempDir);
    duct::resource::Registry resources(vfs);

    duct::resource::Ref<duct::resource::RawData> ref;
    ref.assetId = duct::core::AssetId{90, 100};

    auto r1 = duct::resource::ResolveRef(ref, assets, resources);
    ASSERT_TRUE(r1.IsOk());
    auto handle = std::move(r1).Unwrap();

    // Copy the ref (shares the cached handle).
    auto refCopy = ref;
    EXPECT_TRUE(!refCopy.GetCachedHandle().IsNull());
    EXPECT_TRUE(refCopy.GetCachedHandle() == handle);

    // Release the resource.
    auto unloadResult = resources.Unload<duct::resource::RawData>(handle);
    EXPECT_TRUE(unloadResult.IsOk());
    EXPECT_TRUE(resources.GetLoadedCount() == 0);

    // Resolve the copy — should invalidate stale cache and re-resolve.
    auto r2 = duct::resource::ResolveRef(refCopy, assets, resources);
    ASSERT_TRUE(r2.IsOk());
    auto handle2 = std::move(r2).Unwrap();
    EXPECT_TRUE(!handle2.IsNull());
    EXPECT_TRUE(resources.GetLoadedCount() == 1);

    auto unloadResult2 = resources.Unload<duct::resource::RawData>(handle2);
    EXPECT_TRUE(unloadResult2.IsOk());
    EXPECT_TRUE(resources.GetLoadedCount() == 0);

    RemoveTempDir(tempDir);
}

TEST(ResourceRefResolve, ResolveRefStaleCacheReResolves) {
    auto tempDir = CreateTempDir();
    WriteTestFile(tempDir, "stale_ref.bin", "stale cache re-resolve");

    duct::resource::AssetRegistry assets;
    auto rawHash = duct::resource::Traits<duct::resource::RawData>::GetTypeHash();
    EXPECT_TRUE(
        assets.RegisterAsset(duct::core::AssetId{110, 120}, "/test/stale_ref.bin", rawHash).IsOk());

    duct::io::VFS vfs;
    SetupVFS(vfs, tempDir);
    duct::resource::Registry resources(vfs);

    duct::resource::Ref<duct::resource::RawData> ref;
    ref.assetId = duct::core::AssetId{110, 120};

    auto r1 = duct::resource::ResolveRef(ref, assets, resources);
    ASSERT_TRUE(r1.IsOk());
    auto h1 = std::move(r1).Unwrap();
    EXPECT_TRUE(resources.GetLoadedCount() == 1);

    // Unload to invalidate the handle.
    auto u1 = resources.Unload<duct::resource::RawData>(h1);
    EXPECT_TRUE(u1.IsOk());
    EXPECT_TRUE(resources.GetLoadedCount() == 0);

    // Re-resolve — should Load again, get a new generation handle.
    auto r2 = duct::resource::ResolveRef(ref, assets, resources);
    ASSERT_TRUE(r2.IsOk());
    auto h2 = std::move(r2).Unwrap();
    EXPECT_TRUE(!h2.IsNull());
    EXPECT_TRUE(resources.GetLoadedCount() == 1);

    // New generation should differ from old.
    EXPECT_TRUE(h2 != h1);

    auto u2 = resources.Unload<duct::resource::RawData>(h2);
    EXPECT_TRUE(u2.IsOk());
    EXPECT_TRUE(resources.GetLoadedCount() == 0);

    RemoveTempDir(tempDir);
}

TEST(ResourceRefResolve, ResolveRefMeshResourceLoadFails) {
    auto tempDir = CreateTempDir();
    WriteTestFile(tempDir, "mesh_fail.mesh", "not a real mesh");

    duct::resource::AssetRegistry assets;
    auto meshHash = duct::resource::Traits<duct::resource::MeshResource>::GetTypeHash();
    EXPECT_TRUE(
        assets.RegisterAsset(duct::core::AssetId{130, 140}, "/test/mesh_fail.mesh", meshHash)
            .IsOk());

    duct::io::VFS vfs;
    SetupVFS(vfs, tempDir);
    duct::resource::Registry resources(vfs);

    duct::resource::Ref<duct::resource::MeshResource> ref;
    ref.assetId = duct::core::AssetId{130, 140};

    auto result = duct::resource::ResolveRef(ref, assets, resources);
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidData);

    RemoveTempDir(tempDir);
}
