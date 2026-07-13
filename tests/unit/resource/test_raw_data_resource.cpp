#include "engine/core/io/vfs.h"
#include "engine/resource/resource_registry.h"
#include "engine/resource/resource_types/raw_data.h"

#include <filesystem>
#include <fstream>
#include <gtest/gtest.h>
#include <string>
#include <utility>

static std::filesystem::path CreateTempDir() {
    auto path = std::filesystem::temp_directory_path() / "duct_test_raw_data";
    std::filesystem::create_directories(path);
    return path;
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

TEST(RawDataResource, RawDataLoadAndVerifyContent) {
    auto tempDir = CreateTempDir();
    WriteTestFile(tempDir, "hello.txt", "Hello, RawData!");

    duct::io::VFS vfs;
    SetupVFS(vfs, tempDir);

    duct::resource::ResourceRegistry registry(vfs);
    auto result = registry.Load<duct::resource::RawData>("/test/hello.txt");
    ASSERT_TRUE(result.IsOk());
    auto handle = std::move(result).Unwrap();

    auto getResult = registry.Get<duct::resource::RawData>(handle);
    ASSERT_TRUE(getResult.IsOk());
    auto& rawData = std::move(getResult).Unwrap().get();

    std::string content(reinterpret_cast<const char*>(rawData.GetData().data()), rawData.GetSize());
    EXPECT_TRUE(content == "Hello, RawData!");

    RemoveTempDir(tempDir);
}

TEST(RawDataResource, RawDataLoadUnloadReload) {
    auto tempDir = CreateTempDir();
    WriteTestFile(tempDir, "reload.bin", "data for reload");

    duct::io::VFS vfs;
    SetupVFS(vfs, tempDir);

    duct::resource::ResourceRegistry registry(vfs);

    // First load.
    auto r1 = registry.Load<duct::resource::RawData>("/test/reload.bin");
    ASSERT_TRUE(r1.IsOk());
    auto h1 = std::move(r1).Unwrap();

    auto g1 = registry.Get<duct::resource::RawData>(h1);
    EXPECT_TRUE(g1.IsOk());

    // Unload.
    auto u1 = registry.Unload<duct::resource::RawData>(h1);
    EXPECT_TRUE(u1.IsOk());

    // Reload same path — should work (slot reuse).
    auto r2 = registry.Load<duct::resource::RawData>("/test/reload.bin");
    ASSERT_TRUE(r2.IsOk());
    auto h2 = std::move(r2).Unwrap();

    auto g2 = registry.Get<duct::resource::RawData>(h2);
    ASSERT_TRUE(g2.IsOk());
    auto& rawData = std::move(g2).Unwrap().get();
    std::string content(reinterpret_cast<const char*>(rawData.GetData().data()), rawData.GetSize());
    EXPECT_TRUE(content == "data for reload");

    RemoveTempDir(tempDir);
}

TEST(RawDataResource, RawDataLoadMissingFile) {
    duct::io::VFS vfs;
    duct::resource::ResourceRegistry registry(vfs);

    auto result = registry.Load<duct::resource::RawData>("/no/such/file.bin");
    ASSERT_TRUE(result.IsErr());
    EXPECT_TRUE(result.GetError().Code() == duct::ErrorCode::ResourceNotFound);
}

TEST(RawDataResource, RawDataTraits) {
    auto hash = duct::resource::ResourceTraits<duct::resource::RawData>::GetTypeHash();
    EXPECT_TRUE(hash == duct::resource::ResourceTypeHash("duct.resource.RawData"));

    auto name = duct::resource::ResourceTraits<duct::resource::RawData>::GetTypeName();
    EXPECT_TRUE(name == "duct.resource.RawData");
}
