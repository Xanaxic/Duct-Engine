#include "engine/core/io/vfs.h"
#include "engine/resource/resource_registry.h"
#include "engine/resource/resource_types/mesh_resource.h"
#include "engine/resource/resource_types/raw_data.h"

#include <cassert>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <span>
#include <string>
#include <utility>
#include <vector>

// --- Test helper types (file scope for DUCT_RESOURCE_TRAITS) ---

struct OtherRawData : public duct::resource::ResourceBase {
    OtherRawData() : ResourceBase(duct::resource::ResourceTypeHash("test.resource.OtherRawData")) {}
    explicit OtherRawData(int v)
        : ResourceBase(duct::resource::ResourceTypeHash("test.resource.OtherRawData")), value(v) {}
    int value = 0;
};

DUCT_RESOURCE_TRAITS(OtherRawData, "test.resource.OtherRawData")

auto duct::resource::ResourceTraits<OtherRawData>::LoadFromBytes(
    std::span<const std::byte> /*data*/) -> duct::Result<OtherRawData> {
    return duct::Result<OtherRawData>::Ok(OtherRawData(42));
}

struct UnrelatedType : public duct::resource::ResourceBase {
    UnrelatedType()
        : ResourceBase(duct::resource::ResourceTypeHash("test.resource.UnrelatedType")) {}
};

DUCT_RESOURCE_TRAITS(UnrelatedType, "test.resource.UnrelatedType")

auto duct::resource::ResourceTraits<UnrelatedType>::LoadFromBytes(
    std::span<const std::byte> /*data*/) -> duct::Result<UnrelatedType> {
    return duct::Result<UnrelatedType>::Ok(UnrelatedType());
}

// Test-only type with deliberately mismatched type hash.
// ResourceBase constructor uses one hash, ResourceTraits computes a different one.
struct WrongHashTestResource : public duct::resource::ResourceBase {
    WrongHashTestResource()
        : ResourceBase(duct::resource::ResourceTypeHash("test.resource.WrongHashA")) {}
};
DUCT_RESOURCE_TRAITS(WrongHashTestResource, "test.resource.WrongHashB")
auto duct::resource::ResourceTraits<WrongHashTestResource>::LoadFromBytes(
    std::span<const std::byte> /*data*/) -> duct::Result<WrongHashTestResource> {
    return duct::Result<WrongHashTestResource>::Ok(WrongHashTestResource());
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
    assert(result.IsOk());
}

// --- Tests ---

static void TestRegistryLoadAndGet() {
    auto tempDir = CreateTempDir();
    WriteTestFile(tempDir, "test_data.bin", "hello resource");

    duct::io::VFS vfs;
    SetupVFS(vfs, tempDir);

    duct::resource::ResourceRegistry registry(vfs);
    auto result = registry.Load<duct::resource::RawData>("/test/test_data.bin");
    assert(result.IsOk());
    auto handle = std::move(result).Unwrap();
    assert(!handle.IsNull());
    assert(handle.index == 1);

    auto getResult = registry.Get<duct::resource::RawData>(handle);
    assert(getResult.IsOk());
    auto& rawData = std::move(getResult).Unwrap().get();
    assert(rawData.GetSize() == 14);
    assert(std::string(reinterpret_cast<const char*>(rawData.GetData().data()),
                       rawData.GetSize()) == "hello resource");

    RemoveTempDir(tempDir);
}

static void TestRegistryLoadSamePathReturnsSameHandle() {
    auto tempDir = CreateTempDir();
    WriteTestFile(tempDir, "test_data.bin", "hello");

    duct::io::VFS vfs;
    SetupVFS(vfs, tempDir);

    duct::resource::ResourceRegistry registry(vfs);
    auto r1 = registry.Load<duct::resource::RawData>("/test/test_data.bin");
    assert(r1.IsOk());
    auto h1 = std::move(r1).Unwrap();

    auto r2 = registry.Load<duct::resource::RawData>("/test/test_data.bin");
    assert(r2.IsOk());
    auto h2 = std::move(r2).Unwrap();

    assert(h1 == h2);

    RemoveTempDir(tempDir);
}

static void TestRegistryLoadSamePathDifferentType() {
    auto tempDir = CreateTempDir();
    WriteTestFile(tempDir, "test.bin", "data");

    duct::io::VFS vfs;
    SetupVFS(vfs, tempDir);

    duct::resource::ResourceRegistry registry(vfs);
    auto r1 = registry.Load<duct::resource::RawData>("/test/test.bin");
    assert(r1.IsOk());

    auto r2 = registry.Load<OtherRawData>("/test/test.bin");
    assert(r2.IsErr());
    assert(r2.GetError() == duct::ErrorCode::ResourceTypeMismatch);

    RemoveTempDir(tempDir);
}

static void TestRegistryGetNullHandle() {
    duct::io::VFS vfs;
    duct::resource::ResourceRegistry registry(vfs);

    auto result = registry.Get<duct::resource::RawData>(
        duct::resource::ResourceHandle<duct::resource::RawData>::Null());
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::ResourceNotFound);
}

static void TestRegistryGetStaleHandle() {
    auto tempDir = CreateTempDir();
    WriteTestFile(tempDir, "stale.bin", "data");

    duct::io::VFS vfs;
    SetupVFS(vfs, tempDir);

    duct::resource::ResourceRegistry registry(vfs);
    auto loadResult = registry.Load<duct::resource::RawData>("/test/stale.bin");
    assert(loadResult.IsOk());
    auto handle = std::move(loadResult).Unwrap();

    auto unloadResult = registry.Unload<duct::resource::RawData>(handle);
    assert(unloadResult.IsOk());

    auto getResult = registry.Get<duct::resource::RawData>(handle);
    assert(getResult.IsErr());
    assert(getResult.GetError() == duct::ErrorCode::ResourceNotFound);

    RemoveTempDir(tempDir);
}

static void TestRegistryUnloadDecRefThenDestroy() {
    auto tempDir = CreateTempDir();
    WriteTestFile(tempDir, "ref_test.bin", "ref count test");

    duct::io::VFS vfs;
    SetupVFS(vfs, tempDir);

    duct::resource::ResourceRegistry registry(vfs);
    auto r1 = registry.Load<duct::resource::RawData>("/test/ref_test.bin");
    assert(r1.IsOk());
    auto h1 = std::move(r1).Unwrap();

    auto r2 = registry.Load<duct::resource::RawData>("/test/ref_test.bin");
    assert(r2.IsOk());

    assert(registry.GetLoadedCount() == 1);

    auto unload1 = registry.Unload<duct::resource::RawData>(h1);
    assert(unload1.IsOk());
    assert(registry.GetLoadedCount() == 1);

    auto unload2 = registry.Unload<duct::resource::RawData>(h1);
    assert(unload2.IsOk());
    assert(registry.GetLoadedCount() == 0);

    RemoveTempDir(tempDir);
}

static void TestRegistryGetLoadedCount() {
    auto tempDir = CreateTempDir();
    WriteTestFile(tempDir, "count1.bin", "a");
    WriteTestFile(tempDir, "count2.bin", "b");

    duct::io::VFS vfs;
    SetupVFS(vfs, tempDir);

    duct::resource::ResourceRegistry registry(vfs);
    assert(registry.GetLoadedCount() == 0);
    assert(registry.GetSlotCount() == 0);

    auto r1 = registry.Load<duct::resource::RawData>("/test/count1.bin");
    assert(r1.IsOk());
    assert(registry.GetLoadedCount() == 1);

    auto r2 = registry.Load<duct::resource::RawData>("/test/count2.bin");
    assert(r2.IsOk());
    assert(registry.GetLoadedCount() == 2);

    auto h2 = std::move(r2).Unwrap();
    auto u2 = registry.Unload<duct::resource::RawData>(h2);
    assert(u2.IsOk());
    assert(registry.GetLoadedCount() == 1);

    RemoveTempDir(tempDir);
}

static void TestRegistryMoveConstruction() {
    auto tempDir = CreateTempDir();
    WriteTestFile(tempDir, "move_test.bin", "move");

    duct::io::VFS vfs;
    SetupVFS(vfs, tempDir);

    duct::resource::ResourceRegistry registry(vfs);
    auto loadResult = registry.Load<duct::resource::RawData>("/test/move_test.bin");
    assert(loadResult.IsOk());
    auto handle = std::move(loadResult).Unwrap();
    assert(registry.GetLoadedCount() == 1);

    duct::resource::ResourceRegistry moved(std::move(registry));
    assert(moved.GetLoadedCount() == 1);
    assert(registry.GetLoadedCount() == 0);

    auto getResult = moved.Get<duct::resource::RawData>(handle);
    assert(getResult.IsOk());

    RemoveTempDir(tempDir);
}

static void TestRegistryMoveAssignment() {
    auto tempDir = CreateTempDir();
    WriteTestFile(tempDir, "move_assign.bin", "move assign");

    duct::io::VFS vfs1;
    SetupVFS(vfs1, tempDir);

    duct::resource::ResourceRegistry registry1(vfs1);
    auto loadResult = registry1.Load<duct::resource::RawData>("/test/move_assign.bin");
    assert(loadResult.IsOk());
    auto h1 = std::move(loadResult).Unwrap();

    duct::io::VFS vfs2;
    duct::resource::ResourceRegistry registry2(vfs2);

    registry2 = std::move(registry1);
    assert(registry2.GetLoadedCount() == 1);
    assert(registry1.GetLoadedCount() == 0);

    auto getResult = registry2.Get<duct::resource::RawData>(h1);
    assert(getResult.IsOk());

    RemoveTempDir(tempDir);
}

// --- RegisterLoaded tests ---

static void TestRegisterLoadedRawDataSuccess() {
    duct::io::VFS vfs;
    duct::resource::ResourceRegistry registry(vfs);
    std::vector<std::byte> data{std::byte{'h'}, std::byte{'e'}, std::byte{'l'}, std::byte{'l'},
                                std::byte{'o'}};
    duct::resource::RawData rawData(data);
    auto result =
        registry.RegisterLoaded<duct::resource::RawData>("/test/loaded.bin", std::move(rawData));
    assert(result.IsOk());
    auto handle = std::move(result).Unwrap();
    assert(!handle.IsNull());

    auto getResult = registry.Get<duct::resource::RawData>(handle);
    assert(getResult.IsOk());
    auto& stored = std::move(getResult).Unwrap().get();
    assert(stored.GetSize() == 5);
}

static void TestRegisterLoadedMeshResourceSuccess() {
    duct::io::VFS vfs;
    duct::resource::ResourceRegistry registry(vfs);
    duct::resource::MeshResource mesh;
    auto result =
        registry.RegisterLoaded<duct::resource::MeshResource>("/test/mesh.mesh", std::move(mesh));
    assert(result.IsOk());
    auto handle = std::move(result).Unwrap();
    assert(!handle.IsNull());

    auto getResult = registry.Get<duct::resource::MeshResource>(handle);
    assert(getResult.IsOk());
    auto& stored = std::move(getResult).Unwrap().get();
    assert(stored.GetVertexCount() == 0);
}

static void TestRegisterLoadedDuplicateSameType() {
    duct::io::VFS vfs;
    duct::resource::ResourceRegistry registry(vfs);
    duct::resource::RawData rawData1(std::vector<std::byte>{std::byte{'a'}});
    auto r1 =
        registry.RegisterLoaded<duct::resource::RawData>("/test/dup.bin", std::move(rawData1));
    assert(r1.IsOk());

    duct::resource::RawData rawData2(std::vector<std::byte>{std::byte{'b'}});
    auto r2 =
        registry.RegisterLoaded<duct::resource::RawData>("/test/dup.bin", std::move(rawData2));
    assert(r2.IsErr());
    assert(r2.GetError() == duct::ErrorCode::AlreadyExists);
}

static void TestRegisterLoadedDuplicateDifferentType() {
    duct::io::VFS vfs;
    duct::resource::ResourceRegistry registry(vfs);
    duct::resource::RawData rawData(std::vector<std::byte>{std::byte{'a'}});
    auto r1 =
        registry.RegisterLoaded<duct::resource::RawData>("/test/dup2.bin", std::move(rawData));
    assert(r1.IsOk());

    OtherRawData other(99);
    auto r2 = registry.RegisterLoaded<OtherRawData>("/test/dup2.bin", std::move(other));
    assert(r2.IsErr());
    assert(r2.GetError() == duct::ErrorCode::ResourceTypeMismatch);
}

static void TestRegisterLoadedInvalidPath() {
    duct::io::VFS vfs;
    duct::resource::ResourceRegistry registry(vfs);
    duct::resource::RawData rawData;
    auto result = registry.RegisterLoaded<duct::resource::RawData>("", std::move(rawData));
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::InvalidPath);
}

static void TestRegisterLoadedWrongTypeHash() {
    duct::io::VFS vfs;
    duct::resource::ResourceRegistry registry(vfs);
    WrongHashTestResource resource;
    auto result =
        registry.RegisterLoaded<WrongHashTestResource>("/test/hash_mismatch", std::move(resource));
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::ResourceTypeMismatch);
}

static void TestRegisterLoadedThenFindLoadedNoAddRef() {
    duct::io::VFS vfs;
    duct::resource::ResourceRegistry registry(vfs);
    std::vector<std::byte> data{std::byte{'x'}};
    duct::resource::RawData rawData(data);
    auto loadResult = registry.RegisterLoaded<duct::resource::RawData>("/test/find_loaded.bin",
                                                                       std::move(rawData));
    assert(loadResult.IsOk());
    auto handle = std::move(loadResult).Unwrap();
    assert(registry.GetLoadedCount() == 1);

    auto findResult = registry.FindLoaded<duct::resource::RawData>("/test/find_loaded.bin");
    assert(findResult.IsOk());
    auto foundHandle = std::move(findResult).Unwrap();
    assert(foundHandle == handle);
    assert(registry.GetLoadedCount() == 1);

    auto unloadResult = registry.Unload<duct::resource::RawData>(handle);
    assert(unloadResult.IsOk());
    assert(registry.GetLoadedCount() == 0);
}

// --- FindLoaded tests ---

static void TestFindLoadedSuccess() {
    duct::io::VFS vfs;
    duct::resource::ResourceRegistry registry(vfs);
    std::vector<std::byte> data{std::byte{'z'}};
    duct::resource::RawData rawData(data);
    auto loadResult =
        registry.RegisterLoaded<duct::resource::RawData>("/test/found.bin", std::move(rawData));
    assert(loadResult.IsOk());
    auto handle = std::move(loadResult).Unwrap();

    auto findResult = registry.FindLoaded<duct::resource::RawData>("/test/found.bin");
    assert(findResult.IsOk());
    auto foundHandle = std::move(findResult).Unwrap();
    assert(foundHandle == handle);
}

static void TestFindLoadedMissing() {
    duct::io::VFS vfs;
    duct::resource::ResourceRegistry registry(vfs);
    auto result = registry.FindLoaded<duct::resource::RawData>("/test/nonexistent.bin");
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::ResourceNotFound);
}

static void TestFindLoadedWrongType() {
    duct::io::VFS vfs;
    duct::resource::ResourceRegistry registry(vfs);
    std::vector<std::byte> data{std::byte{'y'}};
    duct::resource::RawData rawData(data);
    auto loadResult = registry.RegisterLoaded<duct::resource::RawData>("/test/wrong_type.bin",
                                                                       std::move(rawData));
    assert(loadResult.IsOk());

    auto findResult = registry.FindLoaded<OtherRawData>("/test/wrong_type.bin");
    assert(findResult.IsErr());
    assert(findResult.GetError() == duct::ErrorCode::ResourceTypeMismatch);
}

static void TestFindLoadedNoRefCount() {
    auto tempDir = CreateTempDir();
    WriteTestFile(tempDir, "count_test.bin", "ref count test data");
    duct::io::VFS vfs;
    SetupVFS(vfs, tempDir);
    duct::resource::ResourceRegistry registry(vfs);

    auto loadResult = registry.Load<duct::resource::RawData>("/test/count_test.bin");
    assert(loadResult.IsOk());
    auto handle = std::move(loadResult).Unwrap();
    assert(registry.GetLoadedCount() == 1);

    auto find1 = registry.FindLoaded<duct::resource::RawData>("/test/count_test.bin");
    assert(find1.IsOk());
    auto find2 = registry.FindLoaded<duct::resource::RawData>("/test/count_test.bin");
    assert(find2.IsOk());

    auto unloadResult = registry.Unload<duct::resource::RawData>(handle);
    assert(unloadResult.IsOk());
    assert(registry.GetLoadedCount() == 0);

    RemoveTempDir(tempDir);
}

static void TestRegistryLoadMissingFile() {
    duct::io::VFS vfs;
    duct::resource::ResourceRegistry registry(vfs);

    auto result = registry.Load<duct::resource::RawData>("/nonexistent/file.bin");
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::ResourceNotFound);
}

static void TestRegistryIsValid() {
    auto tempDir = CreateTempDir();
    WriteTestFile(tempDir, "valid_test.bin", "data");

    duct::io::VFS vfs;
    SetupVFS(vfs, tempDir);

    duct::resource::ResourceRegistry registry(vfs);
    auto loadResult = registry.Load<duct::resource::RawData>("/test/valid_test.bin");
    assert(loadResult.IsOk());
    auto handle = std::move(loadResult).Unwrap();

    assert(registry.IsValid<duct::resource::RawData>(handle));
    assert(!registry.IsValid<duct::resource::RawData>(
        duct::resource::ResourceHandle<duct::resource::RawData>::Null()));

    auto unloadResult = registry.Unload<duct::resource::RawData>(handle);
    assert(unloadResult.IsOk());
    assert(!registry.IsValid<duct::resource::RawData>(handle));

    RemoveTempDir(tempDir);
}

static void TestRegistryUnloadStaleHandleFails() {
    auto tempDir = CreateTempDir();
    WriteTestFile(tempDir, "unload_stale.bin", "data");

    duct::io::VFS vfs;
    SetupVFS(vfs, tempDir);

    duct::resource::ResourceRegistry registry(vfs);
    auto loadResult = registry.Load<duct::resource::RawData>("/test/unload_stale.bin");
    assert(loadResult.IsOk());
    auto handle = std::move(loadResult).Unwrap();

    auto unload1 = registry.Unload<duct::resource::RawData>(handle);
    assert(unload1.IsOk());

    auto unload2 = registry.Unload<duct::resource::RawData>(handle);
    assert(unload2.IsErr());
    assert(unload2.GetError() == duct::ErrorCode::ResourceNotFound);

    RemoveTempDir(tempDir);
}

static void TestRegistryNormalizedPathCache() {
    auto tempDir = CreateTempDir();
    WriteTestFile(tempDir, "path_test.bin", "normalize test");

    duct::io::VFS vfs;
    SetupVFS(vfs, tempDir);

    duct::resource::ResourceRegistry registry(vfs);

    auto r1 = registry.Load<duct::resource::RawData>("/test/path_test.bin");
    assert(r1.IsOk());
    auto h1 = std::move(r1).Unwrap();

    auto r2 = registry.Load<duct::resource::RawData>("test/path_test.bin");
    assert(r2.IsOk());
    auto h2 = std::move(r2).Unwrap();

    assert(h1 == h2);

#ifdef DUCT_PLATFORM_WINDOWS
    auto r3 = registry.Load<duct::resource::RawData>("test\\path_test.bin");
    assert(r3.IsOk());
    auto h3 = std::move(r3).Unwrap();
    assert(h1 == h3);
#endif

    RemoveTempDir(tempDir);
}

static void TestRegistryLoadInvalidPaths() {
    duct::io::VFS vfs;
    duct::resource::ResourceRegistry registry(vfs);

    auto r1 = registry.Load<duct::resource::RawData>("");
    assert(r1.IsErr());
    assert(r1.GetError() == duct::ErrorCode::InvalidPath);

    auto r2 = registry.Load<duct::resource::RawData>("/");
    assert(r2.IsErr());
    assert(r2.GetError() == duct::ErrorCode::InvalidPath);

    auto r3 = registry.Load<duct::resource::RawData>("/test/../escape.bin");
    assert(r3.IsErr());
    assert(r3.GetError() == duct::ErrorCode::InvalidPath);
}

int main() {
    TestRegistryLoadAndGet();
    TestRegistryLoadSamePathReturnsSameHandle();
    TestRegistryLoadSamePathDifferentType();
    TestRegistryGetNullHandle();
    TestRegistryGetStaleHandle();
    TestRegistryUnloadDecRefThenDestroy();
    TestRegistryGetLoadedCount();
    TestRegistryMoveConstruction();
    TestRegistryMoveAssignment();
    TestRegisterLoadedRawDataSuccess();
    TestRegisterLoadedMeshResourceSuccess();
    TestRegisterLoadedDuplicateSameType();
    TestRegisterLoadedDuplicateDifferentType();
    TestRegisterLoadedInvalidPath();
    TestRegisterLoadedWrongTypeHash();
    TestRegisterLoadedThenFindLoadedNoAddRef();
    TestFindLoadedSuccess();
    TestFindLoadedMissing();
    TestFindLoadedWrongType();
    TestFindLoadedNoRefCount();
    TestRegistryLoadMissingFile();
    TestRegistryIsValid();
    TestRegistryUnloadStaleHandleFails();
    TestRegistryNormalizedPathCache();
    TestRegistryLoadInvalidPaths();

    return 0;
}
