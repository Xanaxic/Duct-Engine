#include "engine/core/io/vfs.h"
#include "engine/resource/resource_registry.h"
#include "engine/resource/resource_types/mesh_resource.h"
#include "engine/resource/resource_types/raw_data.h"

#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <gtest/gtest.h>
#include <span>
#include <string>
#include <thread>
#include <utility>
#include <vector>

// --- Test helper types (file scope for DUCT_RESOURCE_TRAITS) ---

struct OtherRawData : public duct::resource::Resource {
    OtherRawData()
        : duct::resource::Resource(duct::resource::TypeHash("test.resource.OtherRawData")) {}
    explicit OtherRawData(int v)
        : duct::resource::Resource(duct::resource::TypeHash("test.resource.OtherRawData")),
          value(v) {}
    int value = 0;
};

DUCT_RESOURCE_TRAITS(OtherRawData, "test.resource.OtherRawData")

auto duct::resource::Traits<OtherRawData>::LoadFromBytes(std::span<const std::byte> /*data*/)
    -> duct::Result<OtherRawData> {
    return duct::Result<OtherRawData>::Ok(OtherRawData(42));
}

struct UnrelatedType : public duct::resource::Resource {
    UnrelatedType()
        : duct::resource::Resource(duct::resource::TypeHash("test.resource.UnrelatedType")) {}
};

DUCT_RESOURCE_TRAITS(UnrelatedType, "test.resource.UnrelatedType")

auto duct::resource::Traits<UnrelatedType>::LoadFromBytes(std::span<const std::byte> /*data*/)
    -> duct::Result<UnrelatedType> {
    return duct::Result<UnrelatedType>::Ok(UnrelatedType());
}

// Test-only type with deliberately mismatched type hash.
// ResourceBase constructor uses one hash, ResourceTraits computes a different one.
struct WrongHashTestResource : public duct::resource::Resource {
    WrongHashTestResource()
        : duct::resource::Resource(duct::resource::TypeHash("test.resource.WrongHashA")) {}
};
DUCT_RESOURCE_TRAITS(WrongHashTestResource, "test.resource.WrongHashB")
auto duct::resource::Traits<WrongHashTestResource>::LoadFromBytes(
    std::span<const std::byte> /*data*/) -> duct::Result<WrongHashTestResource> {
    return duct::Result<WrongHashTestResource>::Ok(WrongHashTestResource());
}

duct::resource::Registry* gReentrantRegistry = nullptr;
std::string gReentrantPath;

struct ReentrantLoadResource : public duct::resource::Resource {
    ReentrantLoadResource()
        : duct::resource::Resource(
              duct::resource::TypeHash("test.resource.ReentrantLoadResource")) {}
};

DUCT_RESOURCE_TRAITS(ReentrantLoadResource, "test.resource.ReentrantLoadResource")

auto duct::resource::Traits<ReentrantLoadResource>::LoadFromBytes(
    std::span<const std::byte> /*data*/) -> duct::Result<ReentrantLoadResource> {
    if (gReentrantRegistry != nullptr && !gReentrantPath.empty()) {
        auto nestedLoad = gReentrantRegistry->Load<ReentrantLoadResource>(gReentrantPath);
        if (nestedLoad.IsErr()) {
            return duct::Result<ReentrantLoadResource>::Err(std::move(nestedLoad).TakeError());
        }
    }
    return duct::Result<ReentrantLoadResource>::Ok(ReentrantLoadResource());
}

duct::resource::Registry* gReentrantDifferentPathRegistry = nullptr;
std::string gReentrantDifferentPathInner;
duct::resource::Handle<duct::resource::RawData> gReentrantDifferentPathInnerHandle;

struct ReentrantDifferentPathResource : public duct::resource::Resource {
    ReentrantDifferentPathResource()
        : duct::resource::Resource(
              duct::resource::TypeHash("test.resource.ReentrantDifferentPathResource")) {}
};

DUCT_RESOURCE_TRAITS(ReentrantDifferentPathResource, "test.resource.ReentrantDifferentPathResource")

auto duct::resource::Traits<ReentrantDifferentPathResource>::LoadFromBytes(
    std::span<const std::byte> /*data*/) -> duct::Result<ReentrantDifferentPathResource> {
    if (gReentrantDifferentPathRegistry != nullptr && !gReentrantDifferentPathInner.empty()) {
        auto inner = gReentrantDifferentPathRegistry->Load<duct::resource::RawData>(
            gReentrantDifferentPathInner);
        if (inner.IsErr()) {
            return duct::Result<ReentrantDifferentPathResource>::Err(std::move(inner).TakeError());
        }
        gReentrantDifferentPathInnerHandle = std::move(inner).Unwrap();
    }
    return duct::Result<ReentrantDifferentPathResource>::Err(duct::Error(
        duct::ErrorCode::InvalidData, "outer decode failed", duct::ErrorSubsystem::Resource));
}

struct AlwaysDecodeFailResource : public duct::resource::Resource {
    AlwaysDecodeFailResource()
        : duct::resource::Resource(
              duct::resource::TypeHash("test.resource.AlwaysDecodeFailResource")) {}
};

DUCT_RESOURCE_TRAITS(AlwaysDecodeFailResource, "test.resource.AlwaysDecodeFailResource")

auto duct::resource::Traits<AlwaysDecodeFailResource>::LoadFromBytes(
    std::span<const std::byte> /*data*/) -> duct::Result<AlwaysDecodeFailResource> {
    return duct::Result<AlwaysDecodeFailResource>::Err(duct::Error(
        duct::ErrorCode::InvalidData, "decode failure", duct::ErrorSubsystem::Resource));
}

// --- Helpers ---

static std::filesystem::path CreateTempDir() {
    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    const auto discriminator = reinterpret_cast<std::uintptr_t>(&stamp);

    for (std::uint32_t attempt = 0; attempt < 100; ++attempt) {
        auto path = std::filesystem::temp_directory_path() /
                    ("duct_test_resource_registry_" + std::to_string(stamp) + "_" +
                     std::to_string(discriminator) + "_" + std::to_string(attempt));
        if (std::filesystem::create_directory(path)) {
            return path;
        }
    }

    auto fallback = std::filesystem::temp_directory_path() /
                    ("duct_test_resource_registry_" + std::to_string(stamp) + "_" +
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

TEST(ResourceRegistry, RegistryLoadAndGet) {
    auto tempDir = CreateTempDir();
    WriteTestFile(tempDir, "test_data.bin", "hello resource");

    duct::io::VFS vfs;
    SetupVFS(vfs, tempDir);

    duct::resource::Registry registry(vfs);
    auto result = registry.Load<duct::resource::RawData>("/test/test_data.bin");
    ASSERT_TRUE(result.IsOk());
    auto handle = std::move(result).Unwrap();
    EXPECT_TRUE(!handle.IsNull());
    EXPECT_TRUE(handle.index == 1);

    auto getResult = registry.Get<duct::resource::RawData>(handle);
    ASSERT_TRUE(getResult.IsOk());
    auto& rawData = std::move(getResult).Unwrap().get();
    EXPECT_TRUE(rawData.GetSize() == 14);
    EXPECT_TRUE(std::string(reinterpret_cast<const char*>(rawData.GetData().data()),
                            rawData.GetSize()) == "hello resource");

    RemoveTempDir(tempDir);
}

TEST(ResourceRegistry, RegistryLoadSamePathReturnsSameHandle) {
    auto tempDir = CreateTempDir();
    WriteTestFile(tempDir, "test_data.bin", "hello");

    duct::io::VFS vfs;
    SetupVFS(vfs, tempDir);

    duct::resource::Registry registry(vfs);
    auto r1 = registry.Load<duct::resource::RawData>("/test/test_data.bin");
    ASSERT_TRUE(r1.IsOk());
    auto h1 = std::move(r1).Unwrap();

    auto r2 = registry.Load<duct::resource::RawData>("/test/test_data.bin");
    ASSERT_TRUE(r2.IsOk());
    auto h2 = std::move(r2).Unwrap();

    EXPECT_TRUE(h1 == h2);

    RemoveTempDir(tempDir);
}

TEST(ResourceRegistry, RegistryLoadSamePathDifferentType) {
    auto tempDir = CreateTempDir();
    WriteTestFile(tempDir, "test.bin", "data");

    duct::io::VFS vfs;
    SetupVFS(vfs, tempDir);

    duct::resource::Registry registry(vfs);
    auto r1 = registry.Load<duct::resource::RawData>("/test/test.bin");
    EXPECT_TRUE(r1.IsOk());

    auto r2 = registry.Load<OtherRawData>("/test/test.bin");
    ASSERT_TRUE(r2.IsErr());
    EXPECT_TRUE(r2.GetError().Code() == duct::ErrorCode::ResourceTypeMismatch);

    RemoveTempDir(tempDir);
}

TEST(ResourceRegistry, RegistryGetNullHandle) {
    duct::io::VFS vfs;
    duct::resource::Registry registry(vfs);

    auto result = registry.Get<duct::resource::RawData>(
        duct::resource::Handle<duct::resource::RawData>::Null());
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::ResourceNotFound);
}

TEST(ResourceRegistry, RegistryGetStaleHandle) {
    auto tempDir = CreateTempDir();
    WriteTestFile(tempDir, "stale.bin", "data");

    duct::io::VFS vfs;
    SetupVFS(vfs, tempDir);

    duct::resource::Registry registry(vfs);
    auto loadResult = registry.Load<duct::resource::RawData>("/test/stale.bin");
    ASSERT_TRUE(loadResult.IsOk());
    auto handle = std::move(loadResult).Unwrap();

    auto unloadResult = registry.Unload<duct::resource::RawData>(handle);
    EXPECT_TRUE(unloadResult.IsOk());

    auto getResult = registry.Get<duct::resource::RawData>(handle);
    ASSERT_TRUE(getResult.IsErr());
    EXPECT_TRUE(getResult.GetError().Code() == duct::ErrorCode::ResourceNotFound);

    RemoveTempDir(tempDir);
}

TEST(ResourceRegistry, RegistryUnloadDecRefThenDestroy) {
    auto tempDir = CreateTempDir();
    WriteTestFile(tempDir, "ref_test.bin", "ref count test");

    duct::io::VFS vfs;
    SetupVFS(vfs, tempDir);

    duct::resource::Registry registry(vfs);
    auto r1 = registry.Load<duct::resource::RawData>("/test/ref_test.bin");
    ASSERT_TRUE(r1.IsOk());
    auto h1 = std::move(r1).Unwrap();

    auto r2 = registry.Load<duct::resource::RawData>("/test/ref_test.bin");
    EXPECT_TRUE(r2.IsOk());

    EXPECT_TRUE(registry.GetLoadedCount() == 1);

    auto unload1 = registry.Unload<duct::resource::RawData>(h1);
    EXPECT_TRUE(unload1.IsOk());
    EXPECT_TRUE(registry.GetLoadedCount() == 1);

    auto unload2 = registry.Unload<duct::resource::RawData>(h1);
    EXPECT_TRUE(unload2.IsOk());
    EXPECT_TRUE(registry.GetLoadedCount() == 0);

    RemoveTempDir(tempDir);
}

TEST(ResourceRegistry, UnloadedCountAdvancesOnlyOnLastRelease) {
    duct::io::VFS vfs;
    duct::resource::Registry registry(vfs);
    auto registered = registry.RegisterLoaded<duct::resource::MeshResource>(
        "/test/mesh.mesh", duct::resource::MeshResource{});
    ASSERT_TRUE(registered.IsOk()) << registered.GetError().Message();
    const auto handle = registered.Unwrap();
    auto loaded = registry.Load<duct::resource::MeshResource>("/test/mesh.mesh");
    ASSERT_TRUE(loaded.IsOk()) << loaded.GetError().Message();
    EXPECT_EQ(registry.GetUnloadedCount(), 0U);

    ASSERT_TRUE(registry.Unload(handle).IsOk());
    EXPECT_EQ(registry.GetUnloadedCount(), 0U);
    ASSERT_TRUE(registry.Unload(handle).IsOk());
    EXPECT_EQ(registry.GetUnloadedCount(), 1U);

    duct::resource::Registry moved(std::move(registry));
    EXPECT_EQ(moved.GetUnloadedCount(), 1U);
    EXPECT_EQ(registry.GetUnloadedCount(), 0U);
}

TEST(ResourceRegistry, RegistryGetLoadedCount) {
    auto tempDir = CreateTempDir();
    WriteTestFile(tempDir, "count1.bin", "a");
    WriteTestFile(tempDir, "count2.bin", "b");

    duct::io::VFS vfs;
    SetupVFS(vfs, tempDir);

    duct::resource::Registry registry(vfs);
    EXPECT_TRUE(registry.GetLoadedCount() == 0);
    EXPECT_TRUE(registry.GetSlotCount() == 0);

    auto r1 = registry.Load<duct::resource::RawData>("/test/count1.bin");
    EXPECT_TRUE(r1.IsOk());
    EXPECT_TRUE(registry.GetLoadedCount() == 1);

    auto r2 = registry.Load<duct::resource::RawData>("/test/count2.bin");
    ASSERT_TRUE(r2.IsOk());
    EXPECT_TRUE(registry.GetLoadedCount() == 2);

    auto h2 = std::move(r2).Unwrap();
    auto u2 = registry.Unload<duct::resource::RawData>(h2);
    EXPECT_TRUE(u2.IsOk());
    EXPECT_TRUE(registry.GetLoadedCount() == 1);

    RemoveTempDir(tempDir);
}

TEST(ResourceRegistry, GetHeldRefCountTotalCountsRepeatedLoadsWithoutGrowingLoadedCount) {
    duct::io::VFS vfs;
    duct::resource::Registry registry(vfs);
    EXPECT_EQ(registry.GetHeldRefCountTotal(), 0U);

    std::vector<std::byte> data{std::byte{'x'}};
    auto registered = registry.RegisterLoaded<duct::resource::RawData>(
        "/test/held_refs.bin", duct::resource::RawData(data));
    ASSERT_TRUE(registered.IsOk());
    auto handle = std::move(registered).Unwrap();
    EXPECT_EQ(registry.GetLoadedCount(), 1U);
    EXPECT_EQ(registry.GetHeldRefCountTotal(), 1U);

    auto second = registry.Load<duct::resource::RawData>("/test/held_refs.bin");
    ASSERT_TRUE(second.IsOk());
    EXPECT_EQ(registry.GetLoadedCount(), 1U);
    EXPECT_EQ(registry.GetHeldRefCountTotal(), 2U);

    ASSERT_TRUE(registry.Unload<duct::resource::RawData>(handle).IsOk());
    EXPECT_EQ(registry.GetHeldRefCountTotal(), 1U);

    ASSERT_TRUE(registry.Unload<duct::resource::RawData>(handle).IsOk());
    EXPECT_EQ(registry.GetLoadedCount(), 0U);
    EXPECT_EQ(registry.GetHeldRefCountTotal(), 0U);
}

TEST(ResourceRegistry, RegistryMoveConstruction) {
    auto tempDir = CreateTempDir();
    WriteTestFile(tempDir, "move_test.bin", "move");

    duct::io::VFS vfs;
    SetupVFS(vfs, tempDir);

    duct::resource::Registry registry(vfs);
    auto loadResult = registry.Load<duct::resource::RawData>("/test/move_test.bin");
    ASSERT_TRUE(loadResult.IsOk());
    auto handle = std::move(loadResult).Unwrap();
    EXPECT_TRUE(registry.GetLoadedCount() == 1);

    duct::resource::Registry moved(std::move(registry));
    EXPECT_TRUE(moved.GetLoadedCount() == 1);
    EXPECT_TRUE(registry.GetLoadedCount() == 0);

    auto getResult = moved.Get<duct::resource::RawData>(handle);
    EXPECT_TRUE(getResult.IsOk());

    RemoveTempDir(tempDir);
}

TEST(ResourceRegistry, RegistryMoveAssignment) {
    auto tempDir = CreateTempDir();
    WriteTestFile(tempDir, "move_assign.bin", "move assign");

    duct::io::VFS vfs1;
    SetupVFS(vfs1, tempDir);

    duct::resource::Registry registry1(vfs1);
    auto loadResult = registry1.Load<duct::resource::RawData>("/test/move_assign.bin");
    ASSERT_TRUE(loadResult.IsOk());
    auto h1 = std::move(loadResult).Unwrap();

    duct::io::VFS vfs2;
    duct::resource::Registry registry2(vfs2);

    registry2 = std::move(registry1);
    EXPECT_TRUE(registry2.GetLoadedCount() == 1);
    EXPECT_TRUE(registry1.GetLoadedCount() == 0);

    auto getResult = registry2.Get<duct::resource::RawData>(h1);
    EXPECT_TRUE(getResult.IsOk());

    RemoveTempDir(tempDir);
}

// --- RegisterLoaded tests ---

TEST(ResourceRegistry, RegisterLoadedRawDataSuccess) {
    duct::io::VFS vfs;
    duct::resource::Registry registry(vfs);
    std::vector<std::byte> data{std::byte{'h'}, std::byte{'e'}, std::byte{'l'}, std::byte{'l'},
                                std::byte{'o'}};
    duct::resource::RawData rawData(data);
    auto result =
        registry.RegisterLoaded<duct::resource::RawData>("/test/loaded.bin", std::move(rawData));
    ASSERT_TRUE(result.IsOk());
    auto handle = std::move(result).Unwrap();
    EXPECT_TRUE(!handle.IsNull());

    auto getResult = registry.Get<duct::resource::RawData>(handle);
    ASSERT_TRUE(getResult.IsOk());
    auto& stored = std::move(getResult).Unwrap().get();
    EXPECT_TRUE(stored.GetSize() == 5);
}

TEST(ResourceRegistry, RegisterLoadedMeshResourceSuccess) {
    duct::io::VFS vfs;
    duct::resource::Registry registry(vfs);
    duct::resource::MeshResource mesh;
    auto result =
        registry.RegisterLoaded<duct::resource::MeshResource>("/test/mesh.mesh", std::move(mesh));
    ASSERT_TRUE(result.IsOk());
    auto handle = std::move(result).Unwrap();
    EXPECT_TRUE(!handle.IsNull());

    auto getResult = registry.Get<duct::resource::MeshResource>(handle);
    ASSERT_TRUE(getResult.IsOk());
    auto& stored = std::move(getResult).Unwrap().get();
    EXPECT_TRUE(stored.GetVertexCount() == 0);
}

TEST(ResourceRegistry, RegisterLoadedDuplicateSameType) {
    duct::io::VFS vfs;
    duct::resource::Registry registry(vfs);
    duct::resource::RawData rawData1(std::vector<std::byte>{std::byte{'a'}});
    auto r1 =
        registry.RegisterLoaded<duct::resource::RawData>("/test/dup.bin", std::move(rawData1));
    EXPECT_TRUE(r1.IsOk());

    duct::resource::RawData rawData2(std::vector<std::byte>{std::byte{'b'}});
    auto r2 =
        registry.RegisterLoaded<duct::resource::RawData>("/test/dup.bin", std::move(rawData2));
    ASSERT_TRUE(r2.IsErr());
    EXPECT_TRUE(r2.GetError().Code() == duct::ErrorCode::AlreadyExists);
}

TEST(ResourceRegistry, RegisterLoadedDuplicateDifferentType) {
    duct::io::VFS vfs;
    duct::resource::Registry registry(vfs);
    duct::resource::RawData rawData(std::vector<std::byte>{std::byte{'a'}});
    auto r1 =
        registry.RegisterLoaded<duct::resource::RawData>("/test/dup2.bin", std::move(rawData));
    EXPECT_TRUE(r1.IsOk());

    OtherRawData other(99);
    auto r2 = registry.RegisterLoaded<OtherRawData>("/test/dup2.bin", std::move(other));
    ASSERT_TRUE(r2.IsErr());
    EXPECT_TRUE(r2.GetError().Code() == duct::ErrorCode::ResourceTypeMismatch);
}

TEST(ResourceRegistry, RegisterLoadedInvalidPath) {
    duct::io::VFS vfs;
    duct::resource::Registry registry(vfs);
    duct::resource::RawData rawData;
    auto result = registry.RegisterLoaded<duct::resource::RawData>("", std::move(rawData));
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::InvalidPath);
}

TEST(ResourceRegistry, RegisterLoadedWrongTypeHash) {
    duct::io::VFS vfs;
    duct::resource::Registry registry(vfs);
    WrongHashTestResource resource;
    auto result =
        registry.RegisterLoaded<WrongHashTestResource>("/test/hash_mismatch", std::move(resource));
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::ResourceTypeMismatch);
}

TEST(ResourceRegistry, RegisterLoadedThenFindLoadedNoAddRef) {
    duct::io::VFS vfs;
    duct::resource::Registry registry(vfs);
    std::vector<std::byte> data{std::byte{'x'}};
    duct::resource::RawData rawData(data);
    auto loadResult = registry.RegisterLoaded<duct::resource::RawData>("/test/find_loaded.bin",
                                                                       std::move(rawData));
    ASSERT_TRUE(loadResult.IsOk());
    auto handle = std::move(loadResult).Unwrap();
    EXPECT_TRUE(registry.GetLoadedCount() == 1);

    auto findResult = registry.FindLoaded<duct::resource::RawData>("/test/find_loaded.bin");
    ASSERT_TRUE(findResult.IsOk());
    auto foundHandle = std::move(findResult).Unwrap();
    EXPECT_TRUE(foundHandle == handle);
    EXPECT_TRUE(registry.GetLoadedCount() == 1);

    auto unloadResult = registry.Unload<duct::resource::RawData>(handle);
    EXPECT_TRUE(unloadResult.IsOk());
    EXPECT_TRUE(registry.GetLoadedCount() == 0);
}

// --- FindLoaded tests ---

TEST(ResourceRegistry, FindLoadedSuccess) {
    duct::io::VFS vfs;
    duct::resource::Registry registry(vfs);
    std::vector<std::byte> data{std::byte{'z'}};
    duct::resource::RawData rawData(data);
    auto loadResult =
        registry.RegisterLoaded<duct::resource::RawData>("/test/found.bin", std::move(rawData));
    ASSERT_TRUE(loadResult.IsOk());
    auto handle = std::move(loadResult).Unwrap();

    auto findResult = registry.FindLoaded<duct::resource::RawData>("/test/found.bin");
    ASSERT_TRUE(findResult.IsOk());
    auto foundHandle = std::move(findResult).Unwrap();
    EXPECT_TRUE(foundHandle == handle);
}

TEST(ResourceRegistry, FindLoadedMissing) {
    duct::io::VFS vfs;
    duct::resource::Registry registry(vfs);
    auto result = registry.FindLoaded<duct::resource::RawData>("/test/nonexistent.bin");
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::ResourceNotFound);
}

TEST(ResourceRegistry, FindLoadedAcceptsSlicedCanonicalPathAndNormalizesAliases) {
    duct::io::VFS vfs;
    duct::resource::Registry registry(vfs);
    using duct::resource::RawData;
    const auto registered =
        registry.RegisterLoaded<RawData>("/test/nested/resource.bin", RawData({std::byte{'z'}}));
    ASSERT_TRUE(registered.IsOk());
    constexpr std::string_view canonicalWithSuffix = "/test/nested/resource.binignored";
    const auto canonical = registry.FindLoaded<RawData>(canonicalWithSuffix.substr(0, 25));
    ASSERT_TRUE(canonical.IsOk());
    EXPECT_EQ(canonical.Unwrap(), registered.Unwrap());
    const auto alias = registry.FindLoaded<RawData>("test\\nested//resource.bin/");
    ASSERT_TRUE(alias.IsOk());
    EXPECT_EQ(alias.Unwrap(), canonical.Unwrap());
    for (const auto* invalid : {"", "/", "/test/./nested/resource.bin", "test\\..\\resource.bin"}) {
        const auto result = registry.FindLoaded<RawData>(invalid);
        ASSERT_TRUE(result.IsErr());
        EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidPath);
    }
}

TEST(ResourceRegistry, FindLoadedWrongType) {
    duct::io::VFS vfs;
    duct::resource::Registry registry(vfs);
    std::vector<std::byte> data{std::byte{'y'}};
    duct::resource::RawData rawData(data);
    auto loadResult = registry.RegisterLoaded<duct::resource::RawData>("/test/wrong_type.bin",
                                                                       std::move(rawData));
    EXPECT_TRUE(loadResult.IsOk());

    auto findResult = registry.FindLoaded<OtherRawData>("/test/wrong_type.bin");
    ASSERT_TRUE(findResult.IsErr());
    EXPECT_TRUE(findResult.GetError().Code() == duct::ErrorCode::ResourceTypeMismatch);
}

TEST(ResourceRegistry, FindLoadedNoRefCount) {
    auto tempDir = CreateTempDir();
    WriteTestFile(tempDir, "count_test.bin", "ref count test data");
    duct::io::VFS vfs;
    SetupVFS(vfs, tempDir);
    duct::resource::Registry registry(vfs);

    auto loadResult = registry.Load<duct::resource::RawData>("/test/count_test.bin");
    ASSERT_TRUE(loadResult.IsOk());
    auto handle = std::move(loadResult).Unwrap();
    EXPECT_TRUE(registry.GetLoadedCount() == 1);

    auto find1 = registry.FindLoaded<duct::resource::RawData>("/test/count_test.bin");
    EXPECT_TRUE(find1.IsOk());
    auto find2 = registry.FindLoaded<duct::resource::RawData>("/test/count_test.bin");
    EXPECT_TRUE(find2.IsOk());

    auto unloadResult = registry.Unload<duct::resource::RawData>(handle);
    EXPECT_TRUE(unloadResult.IsOk());
    EXPECT_TRUE(registry.GetLoadedCount() == 0);

    RemoveTempDir(tempDir);
}

TEST(ResourceRegistry, RegistryLoadMissingFile) {
    duct::io::VFS vfs;
    duct::resource::Registry registry(vfs);

    auto result = registry.Load<duct::resource::RawData>("/nonexistent/file.bin");
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::ResourceNotFound);
}

TEST(ResourceRegistry, RegistryIsValid) {
    auto tempDir = CreateTempDir();
    WriteTestFile(tempDir, "valid_test.bin", "data");

    duct::io::VFS vfs;
    SetupVFS(vfs, tempDir);

    duct::resource::Registry registry(vfs);
    auto loadResult = registry.Load<duct::resource::RawData>("/test/valid_test.bin");
    ASSERT_TRUE(loadResult.IsOk());
    auto handle = std::move(loadResult).Unwrap();

    EXPECT_TRUE(registry.IsValid<duct::resource::RawData>(handle));
    EXPECT_TRUE(!registry.IsValid<duct::resource::RawData>(
        duct::resource::Handle<duct::resource::RawData>::Null()));

    auto unloadResult = registry.Unload<duct::resource::RawData>(handle);
    EXPECT_TRUE(unloadResult.IsOk());
    EXPECT_TRUE(!registry.IsValid<duct::resource::RawData>(handle));

    RemoveTempDir(tempDir);
}

TEST(ResourceRegistry, RegistryUnloadStaleHandleFails) {
    auto tempDir = CreateTempDir();
    WriteTestFile(tempDir, "unload_stale.bin", "data");

    duct::io::VFS vfs;
    SetupVFS(vfs, tempDir);

    duct::resource::Registry registry(vfs);
    auto loadResult = registry.Load<duct::resource::RawData>("/test/unload_stale.bin");
    ASSERT_TRUE(loadResult.IsOk());
    auto handle = std::move(loadResult).Unwrap();

    auto unload1 = registry.Unload<duct::resource::RawData>(handle);
    EXPECT_TRUE(unload1.IsOk());

    auto unload2 = registry.Unload<duct::resource::RawData>(handle);
    ASSERT_TRUE(unload2.IsErr());
    EXPECT_TRUE(unload2.GetError().Code() == duct::ErrorCode::ResourceNotFound);

    RemoveTempDir(tempDir);
}

TEST(ResourceRegistry, RegistryNormalizedPathCache) {
    auto tempDir = CreateTempDir();
    WriteTestFile(tempDir, "path_test.bin", "normalize test");

    duct::io::VFS vfs;
    SetupVFS(vfs, tempDir);

    duct::resource::Registry registry(vfs);

    auto r1 = registry.Load<duct::resource::RawData>("/test/path_test.bin");
    ASSERT_TRUE(r1.IsOk());
    auto h1 = std::move(r1).Unwrap();

    auto r2 = registry.Load<duct::resource::RawData>("test/path_test.bin");
    ASSERT_TRUE(r2.IsOk());
    auto h2 = std::move(r2).Unwrap();

    EXPECT_TRUE(h1 == h2);

#ifdef DUCT_PLATFORM_WINDOWS
    auto r3 = registry.Load<duct::resource::RawData>("test\\path_test.bin");
    ASSERT_TRUE(r3.IsOk());
    auto h3 = std::move(r3).Unwrap();
    EXPECT_TRUE(h1 == h3);
#endif

    RemoveTempDir(tempDir);
}

TEST(ResourceRegistry, RegistryLoadInvalidPaths) {
    duct::io::VFS vfs;
    duct::resource::Registry registry(vfs);

    auto r1 = registry.Load<duct::resource::RawData>("");
    ASSERT_TRUE(r1.IsErr());
    EXPECT_TRUE(r1.GetError().Code() == duct::ErrorCode::InvalidPath);

    auto r2 = registry.Load<duct::resource::RawData>("/");
    ASSERT_TRUE(r2.IsErr());
    EXPECT_TRUE(r2.GetError().Code() == duct::ErrorCode::InvalidPath);

    auto r3 = registry.Load<duct::resource::RawData>("/test/../escape.bin");
    ASSERT_TRUE(r3.IsErr());
    EXPECT_TRUE(r3.GetError().Code() == duct::ErrorCode::InvalidPath);
}

#if defined(DUCT_DEBUG) || defined(DUCT_DEVELOPMENT)
TEST(ResourceRegistry, CrossThreadAccessAsserts) {
    ::testing::FLAGS_gtest_death_test_style = "threadsafe";

    duct::io::VFS vfs;
    duct::resource::Registry registry(vfs);

    EXPECT_DEATH(
        {
            std::thread worker([&registry]() { (void)registry.GetLoadedCount(); });
            worker.join();
        },
        "cross-thread access detected");
}
#endif

TEST(ResourceRegistry, ReentrantSamePathLoadReturnsInvalidState) {
    auto tempDir = CreateTempDir();
    WriteTestFile(tempDir, "reentrant.bin", "reentrant");

    duct::io::VFS vfs;
    SetupVFS(vfs, tempDir);

    duct::resource::Registry registry(vfs);
    gReentrantRegistry = &registry;
    gReentrantPath = "/test/reentrant.bin";

    auto result = registry.Load<ReentrantLoadResource>(gReentrantPath);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), duct::ErrorCode::InvalidState);
    EXPECT_NE(duct::FormatError(result.GetError()).find("already in progress"), std::string::npos);

    gReentrantRegistry = nullptr;
    gReentrantPath.clear();
    RemoveTempDir(tempDir);
}

TEST(ResourceRegistry, ReentrantDifferentPathInnerSucceedsThenOuterDecodeFails) {
    auto tempDir = CreateTempDir();
    WriteTestFile(tempDir, "outer.bin", "outer payload");
    WriteTestFile(tempDir, "inner.bin", "inner payload");

    duct::io::VFS vfs;
    SetupVFS(vfs, tempDir);

    duct::resource::Registry registry(vfs);
    gReentrantDifferentPathRegistry = &registry;
    gReentrantDifferentPathInner = "/test/inner.bin";
    gReentrantDifferentPathInnerHandle = duct::resource::Handle<duct::resource::RawData>::Null();

    // Outer decode fails after a successful different-path inner load.
    auto outerResult = registry.Load<ReentrantDifferentPathResource>("/test/outer.bin");
    ASSERT_TRUE(outerResult.IsErr());
    EXPECT_EQ(outerResult.GetError().Code(), duct::ErrorCode::InvalidData);
    EXPECT_NE(duct::FormatError(outerResult.GetError()).find("outer decode failed"),
              std::string::npos);

    // Inner resource must survive the outer rollback.
    ASSERT_TRUE(!gReentrantDifferentPathInnerHandle.IsNull());
    auto innerGet = registry.Get<duct::resource::RawData>(gReentrantDifferentPathInnerHandle);
    ASSERT_TRUE(innerGet.IsOk()) << "inner resource destroyed by outer rollback";
    auto& innerData = std::move(innerGet).Unwrap().get();
    EXPECT_EQ(
        std::string(reinterpret_cast<const char*>(innerData.GetData().data()), innerData.GetSize()),
        "inner payload");

    auto innerFind = registry.FindLoaded<duct::resource::RawData>("/test/inner.bin");
    ASSERT_TRUE(innerFind.IsOk()) << "inner path index lost by outer rollback";
    EXPECT_TRUE(innerFind.Unwrap() == gReentrantDifferentPathInnerHandle);

    // Outer path must be fully rolled back: not found, then reload succeeds.
    auto outerFind = registry.FindLoaded<ReentrantDifferentPathResource>("/test/outer.bin");
    ASSERT_TRUE(outerFind.IsErr());
    EXPECT_EQ(outerFind.GetError().Code(), duct::ErrorCode::ResourceNotFound);

    auto reload = registry.Load<duct::resource::RawData>("/test/outer.bin");
    ASSERT_TRUE(reload.IsOk()) << "outer path not reloadable after rollback";
    auto reloadGet = registry.Get<duct::resource::RawData>(reload.Unwrap());
    ASSERT_TRUE(reloadGet.IsOk());
    auto& reloadData = std::move(reloadGet).Unwrap().get();
    EXPECT_EQ(std::string(reinterpret_cast<const char*>(reloadData.GetData().data()),
                          reloadData.GetSize()),
              "outer payload");

    // Only the inner and the reloaded outer resource remain.
    EXPECT_EQ(registry.GetLoadedCount(), 2);
    EXPECT_EQ(registry.GetSlotCount(), 2);

    gReentrantDifferentPathRegistry = nullptr;
    gReentrantDifferentPathInner.clear();
    gReentrantDifferentPathInnerHandle = duct::resource::Handle<duct::resource::RawData>::Null();
    RemoveTempDir(tempDir);
}

TEST(ResourceRegistry, FreeSlotReuseRollbackKeepsSlotPathAndCountClean) {
    auto tempDir = CreateTempDir();
    WriteTestFile(tempDir, "free_test.bin", "free test");
    WriteTestFile(tempDir, "fail_test.bin", "fail test");

    duct::io::VFS vfs;
    SetupVFS(vfs, tempDir);

    duct::resource::Registry registry(vfs);

    // Occupy then release a slot so the free list is non-empty.
    auto first = registry.Load<duct::resource::RawData>("/test/free_test.bin");
    ASSERT_TRUE(first.IsOk());
    auto firstHandle = std::move(first).Unwrap();
    EXPECT_EQ(registry.GetSlotCount(), 1);
    auto unload = registry.Unload<duct::resource::RawData>(firstHandle);
    ASSERT_TRUE(unload.IsOk());
    EXPECT_EQ(registry.GetLoadedCount(), 0);
    EXPECT_EQ(registry.GetSlotCount(), 1);

    // Failed decode on a fresh path must reuse and then return the free slot.
    auto failResult = registry.Load<AlwaysDecodeFailResource>("/test/fail_test.bin");
    ASSERT_TRUE(failResult.IsErr());
    EXPECT_EQ(failResult.GetError().Code(), duct::ErrorCode::InvalidData);

    // Slot and path index must be clean.
    auto findFail = registry.FindLoaded<AlwaysDecodeFailResource>("/test/fail_test.bin");
    ASSERT_TRUE(findFail.IsErr());
    EXPECT_EQ(findFail.GetError().Code(), duct::ErrorCode::ResourceNotFound);
    EXPECT_EQ(registry.GetSlotCount(), 1);
    EXPECT_EQ(registry.GetLoadedCount(), 0);

    // The recycled slot is reusable for a successful load of the same path.
    auto reload = registry.Load<duct::resource::RawData>("/test/fail_test.bin");
    ASSERT_TRUE(reload.IsOk());
    EXPECT_EQ(registry.GetSlotCount(), 1);
    EXPECT_EQ(registry.GetLoadedCount(), 1);
    auto reloadGet = registry.Get<duct::resource::RawData>(reload.Unwrap());
    ASSERT_TRUE(reloadGet.IsOk());
    auto& data = std::move(reloadGet).Unwrap().get();
    EXPECT_EQ(std::string(reinterpret_cast<const char*>(data.GetData().data()), data.GetSize()),
              "fail test");

    RemoveTempDir(tempDir);
}

TEST(ResourceRegistry, LoadRollbackAllowsReloadSamePath) {
    auto tempDir = CreateTempDir();
    WriteTestFile(tempDir, "retry.bin", "retry");

    duct::io::VFS vfs;
    SetupVFS(vfs, tempDir);

    duct::resource::Registry registry(vfs);

    auto failResult = registry.Load<AlwaysDecodeFailResource>("/test/retry.bin");
    ASSERT_TRUE(failResult.IsErr());
    EXPECT_EQ(failResult.GetError().Code(), duct::ErrorCode::InvalidData);
    EXPECT_EQ(registry.GetLoadedCount(), 0);
    EXPECT_EQ(registry.GetSlotCount(), 0);

    auto retry = registry.Load<duct::resource::RawData>("/test/retry.bin");
    ASSERT_TRUE(retry.IsOk());
    auto handle = std::move(retry).Unwrap();
    EXPECT_EQ(registry.GetSlotCount(), 1);
    EXPECT_EQ(registry.GetLoadedCount(), 1);

    auto getResult = registry.Get<duct::resource::RawData>(handle);
    ASSERT_TRUE(getResult.IsOk());
    auto& data = std::move(getResult).Unwrap().get();
    EXPECT_EQ(std::string(reinterpret_cast<const char*>(data.GetData().data()), data.GetSize()),
              "retry");

    RemoveTempDir(tempDir);
}
