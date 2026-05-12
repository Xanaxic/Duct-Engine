#include "engine/core/io/vfs.h"
#include "engine/rendering/gpu_upload/mesh_upload.h"
#include "engine/resource/resource_registry.h"
#include "engine/resource/resource_traits.h"
#include "engine/resource/resource_types/mesh_resource.h"
#include "tools/asset_importer/mesh_import.h"

#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <span>
#include <string>
#include <vector>

#ifdef _WIN32
#include <process.h>
#else
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace {

std::filesystem::path gImporterExe;

auto GetProcessIdForTempDir() -> int {
#ifdef _WIN32
    return _getpid();
#else
    return getpid();
#endif
}

auto CreateTempDir() -> std::filesystem::path {
    static std::uint32_t counter = 0;
    auto dir = std::filesystem::temp_directory_path() /
               ("duct_test_cli_" + std::to_string(GetProcessIdForTempDir()) + "_" +
                std::to_string(counter++));
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
    std::filesystem::create_directories(dir);
    return dir;
}

void RemoveTempDir(const std::filesystem::path& dir) {
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
}

// Minimal .glb for testing
void WriteMinimalGlb(const std::filesystem::path& path) {
    std::string json = R"({"asset":{"version":"2.0"},"scene":0,"scenes":[{"nodes":[0]}],)"
                       R"("nodes":[{"mesh":0}],"meshes":[{"primitives":[{"attributes":)"
                       R"({"POSITION":0},"indices":1}]}],"buffers":[{"byteLength":48}],)"
                       R"("bufferViews":[{"buffer":0,"byteOffset":0,"byteLength":36},)"
                       R"({"buffer":0,"byteOffset":36,"byteLength":12}],"accessors":)"
                       R"([{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3"},)"
                       R"({"bufferView":1,"componentType":5123,"count":3,"type":"SCALAR"}]})";
    while (json.size() % 4 != 0)
        json += ' ';

    std::vector<std::byte> bin(48);
    std::memset(&bin[0], 0, 12);
    float one = 1.0f;
    std::memcpy(&bin[12], &one, 4);
    std::memset(&bin[16], 0, 8);
    std::memset(&bin[24], 0, 4);
    std::memcpy(&bin[32], &one, 4);
    bin[36] = std::byte{0x00};
    bin[38] = std::byte{0x01};
    bin[40] = std::byte{0x02};

    std::vector<std::byte> glb;
    auto w32 = [&](std::uint32_t v) {
        glb.push_back(static_cast<std::byte>(v & 0xFF));
        glb.push_back(static_cast<std::byte>((v >> 8) & 0xFF));
        glb.push_back(static_cast<std::byte>((v >> 16) & 0xFF));
        glb.push_back(static_cast<std::byte>((v >> 24) & 0xFF));
    };
    w32(0x46546C67);
    w32(2);
    w32(12 + 8 + static_cast<std::uint32_t>(json.size()) + 8 + 48);
    w32(static_cast<std::uint32_t>(json.size()));
    w32(0x4E4F534A);
    for (char c : json)
        glb.push_back(static_cast<std::byte>(c));
    w32(48);
    w32(0x004E4942);
    glb.insert(glb.end(), bin.begin(), bin.end());

    std::ofstream f(path, std::ios::out | std::ios::binary | std::ios::trunc);
    f.write(reinterpret_cast<const char*>(glb.data()), static_cast<std::streamsize>(glb.size()));
}

auto ReadBinaryFile(const std::filesystem::path& path) -> std::vector<std::byte> {
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    assert(file);
    const auto size = file.tellg();
    assert(size >= 0);
    std::vector<std::byte> bytes(static_cast<std::size_t>(size));
    file.seekg(0);
    file.read(reinterpret_cast<char*>(bytes.data()), size);
    assert(file.good());
    return bytes;
}

// Generalized importer runner that accepts arbitrary arguments (after the
// executable name). Thin convenience overloads delegate to this.
auto RunImporter(std::span<const std::string> args) -> int {
#ifdef _WIN32
    std::vector<const char*> argv;
    argv.reserve(args.size() + 2);
    std::string exeStr = gImporterExe.string();
    std::string argv0 = "\"" + exeStr + "\"";
    argv.push_back(argv0.c_str());
    for (const auto& arg : args) {
        argv.push_back(arg.c_str());
    }
    argv.push_back(nullptr);
    return static_cast<int>(_spawnv(_P_WAIT, exeStr.c_str(), argv.data()));
#else
    std::vector<std::string> storage;
    storage.reserve(args.size() + 1);
    storage.push_back(gImporterExe.string());
    for (const auto& arg : args) {
        storage.push_back(arg);
    }

    std::vector<char*> argv;
    argv.reserve(storage.size() + 1);
    for (auto& value : storage) {
        argv.push_back(value.data());
    }
    argv.push_back(nullptr);

    const pid_t pid = fork();
    if (pid < 0) {
        return -1;
    }
    if (pid == 0) {
        execv(storage[0].c_str(), argv.data());
        _exit(127);
    }

    int status = 0;
    if (waitpid(pid, &status, 0) < 0) {
        return -1;
    }
    if (WIFEXITED(status)) {
        return WEXITSTATUS(status);
    }
    return status;
#endif
}

// Thin wrapper for the common --input/--output case.
auto RunImporter(const std::filesystem::path& input, const std::filesystem::path& output) -> int {
    const auto assetDatabasePath = output.parent_path() / "project.ductassets";
    return RunImporter(std::vector<std::string>{"--input", input.string(), "--output",
                                                output.string(), "--asset-db",
                                                assetDatabasePath.string()});
}

// Test: execute the CLI, then verify .ductmesh output.
void TestCliImportThenWriteLoadRoundtrip() {
    auto tempDir = CreateTempDir();
    auto glbPath = tempDir / "test.glb";
    auto outputPath = tempDir / "test.ductmesh";
    WriteMinimalGlb(glbPath);

    const int exitCode = RunImporter(glbPath, outputPath);
    assert(exitCode == 0);
    assert(std::filesystem::exists(outputPath));
    assert(std::filesystem::exists(tempDir / "project.ductassets"));

    auto bytes = ReadBinaryFile(outputPath);
    auto loadResult =
        duct::resource::ResourceTraits<duct::resource::MeshResource>::LoadFromBytes(bytes);
    assert(loadResult.IsOk());

    RemoveTempDir(tempDir);
}

// Test: output overwrite refusal through the real CLI.
void TestOverwriteRefusal() {
    auto tempDir = CreateTempDir();
    auto glbPath = tempDir / "test.glb";
    auto outputPath = tempDir / "output.ductmesh";
    WriteMinimalGlb(glbPath);

    // Create a dummy existing file
    {
        std::ofstream f(outputPath);
        f << "existing";
    }

    const int exitCode = RunImporter(glbPath, outputPath);
    assert(exitCode != 0);

    std::ifstream existing(outputPath);
    std::string content;
    existing >> content;
    assert(content == "existing");

    RemoveTempDir(tempDir);
}

// Test: --force overwrites an existing output file.
void TestForceOverwrite() {
    auto tempDir = CreateTempDir();
    auto glbPath = tempDir / "test_force.glb";
    auto outputPath = tempDir / "output_force.ductmesh";
    WriteMinimalGlb(glbPath);

    // Create a dummy existing file
    {
        std::ofstream f(outputPath);
        f << "existing";
    }

    const int exitCode = RunImporter(std::vector<std::string>{
        "--input", glbPath.string(), "--output", outputPath.string(), "--asset-db",
        (tempDir / "project.ductassets").string(), "--force"});
    assert(exitCode == 0);
    assert(std::filesystem::exists(outputPath));

    // Output should now be a valid .ductmesh, not "existing"
    auto bytes = ReadBinaryFile(outputPath);
    auto loadResult =
        duct::resource::ResourceTraits<duct::resource::MeshResource>::LoadFromBytes(bytes);
    assert(loadResult.IsOk());

    RemoveTempDir(tempDir);
}

// Test: --help and -h return 0.
void TestHelpFlag() {
    const int exitCodeLong = RunImporter(std::vector<std::string>{"--help"});
    assert(exitCodeLong == 0);

    const int exitCodeShort = RunImporter(std::vector<std::string>{"-h"});
    assert(exitCodeShort == 0);
}

// Test: -i / -o short options still work.
void TestShortOptions() {
    auto tempDir = CreateTempDir();
    auto glbPath = tempDir / "test_short.glb";
    auto outputPath = tempDir / "output_short.ductmesh";
    WriteMinimalGlb(glbPath);

    const int exitCode = RunImporter(
        std::vector<std::string>{"-i", glbPath.string(), "-o", outputPath.string(), "--asset-db",
                                 (tempDir / "project.ductassets").string()});
    assert(exitCode == 0);
    assert(std::filesystem::exists(outputPath));

    RemoveTempDir(tempDir);
}

// Test: .fbx output extension is rejected.
void TestWrongOutputExtension() {
    auto tempDir = CreateTempDir();
    auto glbPath = tempDir / "test_wrong_ext.glb";
    auto outputPath = tempDir / "output.fbx";
    WriteMinimalGlb(glbPath);

    const int exitCode = RunImporter(glbPath, outputPath);
    assert(exitCode != 0);
    assert(!std::filesystem::exists(outputPath));

    RemoveTempDir(tempDir);
}

// Test: --input without a following value fails.
void TestMissingValueForInput() {
    const int exitCode = RunImporter(std::vector<std::string>{"--input"});
    assert(exitCode != 0);
}

// Test: project asset database is required for stable AssetId assignment.
void TestMissingAssetDatabasePath() {
    auto tempDir = CreateTempDir();
    auto glbPath = tempDir / "test_missing_db.glb";
    auto outputPath = tempDir / "output.ductmesh";
    WriteMinimalGlb(glbPath);

    const int exitCode = RunImporter(
        std::vector<std::string>{"--input", glbPath.string(), "--output", outputPath.string()});
    assert(exitCode != 0);
    assert(!std::filesystem::exists(outputPath));

    RemoveTempDir(tempDir);
}

// Test: the project asset database path must not alias an importer output path.
void TestAssetDatabaseOutputPathCollision() {
    auto tempDir = CreateTempDir();
    auto glbPath = tempDir / "test_db_collision.glb";
    auto outputPath = tempDir / "output.ductmesh";
    WriteMinimalGlb(glbPath);

    const int exitCode = RunImporter(
        std::vector<std::string>{"--input", glbPath.string(), "--output", outputPath.string(),
                                 "--asset-db", outputPath.string(), "--force"});
    assert(exitCode != 0);
    assert(!std::filesystem::exists(outputPath));

    RemoveTempDir(tempDir);
}

// Test: the project asset database path must not alias importer temp/backup paths.
void TestAssetDatabaseTempPathCollision() {
    auto tempDir = CreateTempDir();
    auto glbPath = tempDir / "test_db_temp_collision.glb";
    auto outputPath = tempDir / "output.ductmesh";
    auto meshTempPath = outputPath;
    meshTempPath += ".tmp";
    WriteMinimalGlb(glbPath);

    const int exitCode = RunImporter(
        std::vector<std::string>{"--input", glbPath.string(), "--output", outputPath.string(),
                                 "--asset-db", meshTempPath.string(), "--force"});
    assert(exitCode != 0);
    assert(!std::filesystem::exists(outputPath));
    assert(!std::filesystem::exists(meshTempPath));

    RemoveTempDir(tempDir);
}

// Test: unsupported extension fails through the real CLI.
void TestUnsupportedExtension() {
    auto tempDir = CreateTempDir();
    auto inputPath = tempDir / "test.fbx";
    auto outputPath = tempDir / "output.ductmesh";
    {
        std::ofstream f(inputPath);
        f << "unsupported";
    }

    const int exitCode = RunImporter(inputPath, outputPath);
    assert(exitCode != 0);
    assert(!std::filesystem::exists(outputPath));

    RemoveTempDir(tempDir);
}

// Test: missing input path fails through the real CLI.
void TestMissingInputPath() {
    auto tempDir = CreateTempDir();
    auto inputPath = tempDir / "missing.gltf";
    auto outputPath = tempDir / "output.ductmesh";

    const int exitCode = RunImporter(inputPath, outputPath);
    assert(exitCode != 0);
    assert(!std::filesystem::exists(outputPath));

    RemoveTempDir(tempDir);
}

// Test B1: Import GLB via CLI → load .ductmesh through ResourceRegistry.
void TestCliImportedDuctMeshLoadsThroughResourceRegistry() {
    auto tempDir = CreateTempDir();
    auto glbPath = tempDir / "test.glb";
    auto outputPath = tempDir / "out.ductmesh";
    WriteMinimalGlb(glbPath);

    // 1. Run CLI importer.
    const int exitCode = RunImporter(glbPath, outputPath);
    assert(exitCode == 0);
    assert(std::filesystem::exists(outputPath));

    // 2. Create VFS, mount temp dir.
    duct::io::VFS vfs;
    {
        duct::io::MountDesc mount;
        mount.virtualRoot = "/test/";
        mount.physicalRoot = tempDir;
        auto mountResult = vfs.Mount(mount);
        assert(mountResult.IsOk());
    }

    // 3. ResourceRegistry::Load<MeshResource>
    duct::resource::ResourceRegistry registry(vfs);
    auto loadResult = registry.Load<duct::resource::MeshResource>("/test/out.ductmesh");
    assert(loadResult.IsOk());
    auto handle = std::move(loadResult).Unwrap();

    auto getResult = registry.Get<duct::resource::MeshResource>(handle);
    assert(getResult.IsOk());
    auto& mesh = std::move(getResult).Unwrap().get();

    // 4. Assert: vertexCount>0, indexCount>0, submeshCount>0, AABB valid.
    assert(mesh.GetVertexCount() > 0);
    assert(mesh.GetIndexCount() > 0);
    assert(mesh.GetSubMeshes().size() > 0);
    const auto& bb = mesh.GetBoundingBox();
    assert(bb.min.x <= bb.max.x);
    assert(bb.min.y <= bb.max.y);
    assert(bb.min.z <= bb.max.z);

    RemoveTempDir(tempDir);
}

// Test B2: Same as B1 but also calls ValidateMeshForUpload.
void TestCliImportedMeshPassesValidateForUpload() {
    auto tempDir = CreateTempDir();
    auto glbPath = tempDir / "test.glb";
    auto outputPath = tempDir / "out.ductmesh";
    WriteMinimalGlb(glbPath);

    // 1. Run CLI importer.
    const int exitCode = RunImporter(glbPath, outputPath);
    assert(exitCode == 0);
    assert(std::filesystem::exists(outputPath));

    // 2. Create VFS, mount temp dir.
    duct::io::VFS vfs;
    {
        duct::io::MountDesc mount;
        mount.virtualRoot = "/test/";
        mount.physicalRoot = tempDir;
        auto mountResult = vfs.Mount(mount);
        assert(mountResult.IsOk());
    }

    // 3. ResourceRegistry::Load<MeshResource>
    duct::resource::ResourceRegistry registry(vfs);
    auto loadResult = registry.Load<duct::resource::MeshResource>("/test/out.ductmesh");
    assert(loadResult.IsOk());
    auto handle = std::move(loadResult).Unwrap();

    auto getResult = registry.Get<duct::resource::MeshResource>(handle);
    assert(getResult.IsOk());
    auto& mesh = std::move(getResult).Unwrap().get();

    // 4. ValidateMeshForUpload.
    auto validateResult = duct::gpu_upload::ValidateMeshForUpload(mesh);
    assert(validateResult.IsOk());

    // 5. Assert all expected properties.
    assert(mesh.GetVertexCount() > 0);
    assert(mesh.GetIndexCount() > 0);
    assert(mesh.GetSubMeshes().size() > 0);
    const auto& bb = mesh.GetBoundingBox();
    assert(bb.min.x <= bb.max.x);
    assert(bb.min.y <= bb.max.y);
    assert(bb.min.z <= bb.max.z);

    RemoveTempDir(tempDir);
}

} // namespace

auto main(int argc, char** argv) -> int {
    assert(argc == 2);
    gImporterExe = argv[1];
    assert(std::filesystem::exists(gImporterExe));

    TestCliImportThenWriteLoadRoundtrip();
    TestOverwriteRefusal();
    TestForceOverwrite();
    TestHelpFlag();
    TestShortOptions();
    TestWrongOutputExtension();
    TestMissingValueForInput();
    TestMissingAssetDatabasePath();
    TestAssetDatabaseOutputPathCollision();
    TestAssetDatabaseTempPathCollision();
    TestUnsupportedExtension();
    TestMissingInputPath();
    TestCliImportedDuctMeshLoadsThroughResourceRegistry();
    TestCliImportedMeshPassesValidateForUpload();
    return 0;
}
