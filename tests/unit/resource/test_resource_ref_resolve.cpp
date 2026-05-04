#include "engine/core/error/error_code.h"
#include "engine/core/io/vfs.h"
#include "engine/resource/asset_registry.h"
#include "engine/resource/resource_ref_resolve.h"
#include "engine/resource/resource_types/mesh_resource.h"
#include "engine/resource/resource_types/raw_data.h"

#include <cassert>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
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
    assert(result.IsOk());
}

// --- Tests ---

static void TestResolveRefNullRef() {
    duct::resource::AssetRegistry assets;
    duct::io::VFS vfs;
    duct::resource::ResourceRegistry resources(vfs);

    auto ref = duct::resource::ResourceRef<duct::resource::RawData>::Null();
    auto result = duct::resource::ResolveRef(ref, assets, resources);
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidData);
}

static void TestResolveRefMissingAssetId() {
    duct::resource::AssetRegistry assets;
    duct::io::VFS vfs;
    duct::resource::ResourceRegistry resources(vfs);

    duct::resource::ResourceRef<duct::resource::RawData> ref;
    ref.assetId = duct::core::AssetId{42, 42};

    auto result = duct::resource::ResolveRef(ref, assets, resources);
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::AssetNotFound);
}

static void TestResolveRefTypeMismatch() {
    duct::resource::AssetRegistry assets;
    assert(assets
               .RegisterAsset(duct::core::AssetId{1, 1}, "/test/data.bin",
                              duct::resource::ResourceTypeHash("duct.resource.RawData"))
               .IsOk());
    duct::io::VFS vfs;
    duct::resource::ResourceRegistry resources(vfs);

    duct::resource::ResourceRef<duct::resource::MeshResource> ref;
    ref.assetId = duct::core::AssetId{1, 1};

    auto result = duct::resource::ResolveRef(ref, assets, resources);
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::ResourceTypeMismatch);
}

static void TestResolveRefRawDataFromVFS() {
    auto tempDir = CreateTempDir();
    WriteTestFile(tempDir, "res_data.bin", "resolve me!");

    duct::resource::AssetRegistry assets;
    auto rawHash = duct::resource::ResourceTraits<duct::resource::RawData>::GetTypeHash();
    assert(assets.RegisterAsset(duct::core::AssetId{10, 20}, "/test/res_data.bin", rawHash).IsOk());

    duct::io::VFS vfs;
    SetupVFS(vfs, tempDir);
    duct::resource::ResourceRegistry resources(vfs);

    duct::resource::ResourceRef<duct::resource::RawData> ref;
    ref.assetId = duct::core::AssetId{10, 20};

    auto result = duct::resource::ResolveRef(ref, assets, resources);
    assert(result.IsOk());
    auto handle = std::move(result).Unwrap();
    assert(!handle.IsNull());
    assert(resources.GetLoadedCount() == 1);

    // Cache should be written.
    auto cached = ref.GetCachedHandle();
    assert(!cached.IsNull());
    assert(cached == handle);

    RemoveTempDir(tempDir);
}

static void TestResolveRefMeshResourceViaRegisterLoaded() {
    duct::resource::AssetRegistry assets;
    auto meshHash = duct::resource::ResourceTraits<duct::resource::MeshResource>::GetTypeHash();
    assert(
        assets.RegisterAsset(duct::core::AssetId{30, 40}, "/test/preg_mesh.mesh", meshHash).IsOk());

    duct::io::VFS vfs;
    duct::resource::ResourceRegistry resources(vfs);

    duct::resource::MeshResource mesh;
    auto regResult = resources.RegisterLoaded<duct::resource::MeshResource>("/test/preg_mesh.mesh",
                                                                            std::move(mesh));
    assert(regResult.IsOk());
    auto regHandle = std::move(regResult).Unwrap();

    duct::resource::ResourceRef<duct::resource::MeshResource> ref;
    ref.assetId = duct::core::AssetId{30, 40};

    auto result = duct::resource::ResolveRef(ref, assets, resources);
    assert(result.IsOk());
    auto handle = std::move(result).Unwrap();
    assert(handle == regHandle);
    assert(resources.GetLoadedCount() == 1);
}

static void TestResolveRefRepeatHitsCache() {
    auto tempDir = CreateTempDir();
    WriteTestFile(tempDir, "repeat.bin", "repeat test");

    duct::resource::AssetRegistry assets;
    auto rawHash = duct::resource::ResourceTraits<duct::resource::RawData>::GetTypeHash();
    assert(assets.RegisterAsset(duct::core::AssetId{50, 60}, "/test/repeat.bin", rawHash).IsOk());

    duct::io::VFS vfs;
    SetupVFS(vfs, tempDir);
    duct::resource::ResourceRegistry resources(vfs);

    duct::resource::ResourceRef<duct::resource::RawData> ref;
    ref.assetId = duct::core::AssetId{50, 60};

    auto r1 = duct::resource::ResolveRef(ref, assets, resources);
    assert(r1.IsOk());
    auto h1 = std::move(r1).Unwrap();
    assert(resources.GetLoadedCount() == 1);

    auto r2 = duct::resource::ResolveRef(ref, assets, resources);
    assert(r2.IsOk());
    auto h2 = std::move(r2).Unwrap();
    assert(h2 == h1);
    assert(resources.GetLoadedCount() == 1);

    auto unloadResult = resources.Unload<duct::resource::RawData>(h2);
    assert(unloadResult.IsOk());
    assert(resources.GetLoadedCount() == 0);

    RemoveTempDir(tempDir);
}

static void TestResolveRefTwoRefsSameNoMultiply() {
    auto tempDir = CreateTempDir();
    WriteTestFile(tempDir, "two_refs.bin", "two refs test");

    duct::resource::AssetRegistry assets;
    auto rawHash = duct::resource::ResourceTraits<duct::resource::RawData>::GetTypeHash();
    assert(assets.RegisterAsset(duct::core::AssetId{70, 80}, "/test/two_refs.bin", rawHash).IsOk());

    duct::io::VFS vfs;
    SetupVFS(vfs, tempDir);
    duct::resource::ResourceRegistry resources(vfs);

    duct::resource::ResourceRef<duct::resource::RawData> ref1;
    ref1.assetId = duct::core::AssetId{70, 80};
    duct::resource::ResourceRef<duct::resource::RawData> ref2;
    ref2.assetId = duct::core::AssetId{70, 80};

    auto r1 = duct::resource::ResolveRef(ref1, assets, resources);
    assert(r1.IsOk());
    auto h1 = std::move(r1).Unwrap();
    assert(resources.GetLoadedCount() == 1);

    auto r2 = duct::resource::ResolveRef(ref2, assets, resources);
    assert(r2.IsOk());
    auto h2 = std::move(r2).Unwrap();
    assert(h2 == h1);
    assert(resources.GetLoadedCount() == 1);

    auto unloadResult = resources.Unload<duct::resource::RawData>(h1);
    assert(unloadResult.IsOk());
    assert(resources.GetLoadedCount() == 0);

    RemoveTempDir(tempDir);
}

static void TestResolveRefCopiedCacheInvalidates() {
    auto tempDir = CreateTempDir();
    WriteTestFile(tempDir, "copy_test.bin", "copy cache test");

    duct::resource::AssetRegistry assets;
    auto rawHash = duct::resource::ResourceTraits<duct::resource::RawData>::GetTypeHash();
    assert(
        assets.RegisterAsset(duct::core::AssetId{90, 100}, "/test/copy_test.bin", rawHash).IsOk());

    duct::io::VFS vfs;
    SetupVFS(vfs, tempDir);
    duct::resource::ResourceRegistry resources(vfs);

    duct::resource::ResourceRef<duct::resource::RawData> ref;
    ref.assetId = duct::core::AssetId{90, 100};

    auto r1 = duct::resource::ResolveRef(ref, assets, resources);
    assert(r1.IsOk());
    auto handle = std::move(r1).Unwrap();

    // Copy the ref (shares the cached handle).
    auto refCopy = ref;
    assert(!refCopy.GetCachedHandle().IsNull());
    assert(refCopy.GetCachedHandle() == handle);

    // Release the resource.
    auto unloadResult = resources.Unload<duct::resource::RawData>(handle);
    assert(unloadResult.IsOk());
    assert(resources.GetLoadedCount() == 0);

    // Resolve the copy — should invalidate stale cache and re-resolve.
    auto r2 = duct::resource::ResolveRef(refCopy, assets, resources);
    assert(r2.IsOk());
    auto handle2 = std::move(r2).Unwrap();
    assert(!handle2.IsNull());
    assert(resources.GetLoadedCount() == 1);

    RemoveTempDir(tempDir);
}

static void TestResolveRefStaleCacheReResolves() {
    auto tempDir = CreateTempDir();
    WriteTestFile(tempDir, "stale_ref.bin", "stale cache re-resolve");

    duct::resource::AssetRegistry assets;
    auto rawHash = duct::resource::ResourceTraits<duct::resource::RawData>::GetTypeHash();
    assert(
        assets.RegisterAsset(duct::core::AssetId{110, 120}, "/test/stale_ref.bin", rawHash).IsOk());

    duct::io::VFS vfs;
    SetupVFS(vfs, tempDir);
    duct::resource::ResourceRegistry resources(vfs);

    duct::resource::ResourceRef<duct::resource::RawData> ref;
    ref.assetId = duct::core::AssetId{110, 120};

    auto r1 = duct::resource::ResolveRef(ref, assets, resources);
    assert(r1.IsOk());
    auto h1 = std::move(r1).Unwrap();
    assert(resources.GetLoadedCount() == 1);

    // Unload to invalidate the handle.
    auto u1 = resources.Unload<duct::resource::RawData>(h1);
    assert(u1.IsOk());
    assert(resources.GetLoadedCount() == 0);

    // Re-resolve — should Load again, get a new generation handle.
    auto r2 = duct::resource::ResolveRef(ref, assets, resources);
    assert(r2.IsOk());
    auto h2 = std::move(r2).Unwrap();
    assert(!h2.IsNull());
    assert(resources.GetLoadedCount() == 1);

    // New generation should differ from old.
    assert(h2 != h1);

    RemoveTempDir(tempDir);
}

static void TestResolveRefMeshResourceLoadFails() {
    auto tempDir = CreateTempDir();
    WriteTestFile(tempDir, "mesh_fail.mesh", "not a real mesh");

    duct::resource::AssetRegistry assets;
    auto meshHash = duct::resource::ResourceTraits<duct::resource::MeshResource>::GetTypeHash();
    assert(assets.RegisterAsset(duct::core::AssetId{130, 140}, "/test/mesh_fail.mesh", meshHash)
               .IsOk());

    duct::io::VFS vfs;
    SetupVFS(vfs, tempDir);
    duct::resource::ResourceRegistry resources(vfs);

    duct::resource::ResourceRef<duct::resource::MeshResource> ref;
    ref.assetId = duct::core::AssetId{130, 140};

    auto result = duct::resource::ResolveRef(ref, assets, resources);
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidData);

    RemoveTempDir(tempDir);
}

int main() {
    TestResolveRefNullRef();
    TestResolveRefMissingAssetId();
    TestResolveRefTypeMismatch();
    TestResolveRefRawDataFromVFS();
    TestResolveRefMeshResourceViaRegisterLoaded();
    TestResolveRefRepeatHitsCache();
    TestResolveRefTwoRefsSameNoMultiply();
    TestResolveRefCopiedCacheInvalidates();
    TestResolveRefStaleCacheReResolves();
    TestResolveRefMeshResourceLoadFails();
    return 0;
}
