#include "engine/core/io/vfs.h"
#include "engine/resource/resource_registry.h"
#include "engine/resource/resource_types/raw_data.h"

#include <cassert>
#include <filesystem>
#include <fstream>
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
    assert(result.IsOk());
}

static void TestRawDataLoadAndVerifyContent() {
    auto tempDir = CreateTempDir();
    WriteTestFile(tempDir, "hello.txt", "Hello, RawData!");

    duct::io::VFS vfs;
    SetupVFS(vfs, tempDir);

    duct::resource::ResourceRegistry registry(vfs);
    auto result = registry.Load<duct::resource::RawData>("/test/hello.txt");
    assert(result.IsOk());
    auto handle = std::move(result).Unwrap();

    auto getResult = registry.Get<duct::resource::RawData>(handle);
    assert(getResult.IsOk());
    auto& rawData = std::move(getResult).Unwrap().get();

    std::string content(reinterpret_cast<const char*>(rawData.GetData().data()),
                        rawData.GetSize());
    assert(content == "Hello, RawData!");

    RemoveTempDir(tempDir);
}

static void TestRawDataLoadUnloadReload() {
    auto tempDir = CreateTempDir();
    WriteTestFile(tempDir, "reload.bin", "data for reload");

    duct::io::VFS vfs;
    SetupVFS(vfs, tempDir);

    duct::resource::ResourceRegistry registry(vfs);

    // First load.
    auto r1 = registry.Load<duct::resource::RawData>("/test/reload.bin");
    assert(r1.IsOk());
    auto h1 = std::move(r1).Unwrap();

    auto g1 = registry.Get<duct::resource::RawData>(h1);
    assert(g1.IsOk());

    // Unload.
    auto u1 = registry.Unload<duct::resource::RawData>(h1);
    assert(u1.IsOk());

    // Reload same path — should work (slot reuse).
    auto r2 = registry.Load<duct::resource::RawData>("/test/reload.bin");
    assert(r2.IsOk());
    auto h2 = std::move(r2).Unwrap();

    auto g2 = registry.Get<duct::resource::RawData>(h2);
    assert(g2.IsOk());
    auto& rawData = std::move(g2).Unwrap().get();
    std::string content(reinterpret_cast<const char*>(rawData.GetData().data()),
                        rawData.GetSize());
    assert(content == "data for reload");

    RemoveTempDir(tempDir);
}

static void TestRawDataLoadMissingFile() {
    duct::io::VFS vfs;
    duct::resource::ResourceRegistry registry(vfs);

    auto result = registry.Load<duct::resource::RawData>("/no/such/file.bin");
    assert(result.IsErr());
    assert(result.GetError() == duct::ErrorCode::ResourceNotFound);
}

static void TestRawDataTraits() {
    auto hash = duct::resource::ResourceTraits<duct::resource::RawData>::GetTypeHash();
    assert(hash == duct::resource::ResourceTypeHash("duct.resource.RawData"));

    auto name = duct::resource::ResourceTraits<duct::resource::RawData>::GetTypeName();
    assert(name == "duct.resource.RawData");
}

int main() {
    TestRawDataLoadAndVerifyContent();
    TestRawDataLoadUnloadReload();
    TestRawDataLoadMissingFile();
    TestRawDataTraits();

    return 0;
}
