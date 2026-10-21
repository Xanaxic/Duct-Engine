#include "engine/core/io/vfs.h"
#include "engine/rendering/gpu_upload/mesh_upload.h"
#include "engine/resource/resource_registry.h"
#include "engine/resource/resource_traits.h"
#include "engine/resource/resource_types/environment_resource.h"
#include "engine/resource/resource_types/mesh_resource.h"
#include "tests/shared/importer_project.h"
#include "tests/shared/temp_dir.h"
#include "tools/asset_database/asset_database.h"
#include "tools/asset_importer/mesh_import.h"
#include "tools/texture_codec/texture_codec.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cstdint>

#include <cstdio>

#include <cstdlib>

#include <cstring>

#include <filesystem>

#include <fstream>

#include <span>

#include <string>

#include <utility>
#include <vector>

#ifdef _WIN32

#include <process.h>
#else

#include <sys/wait.h>

#include <unistd.h>
#endif

namespace {

std::filesystem::path gImporterExe;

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
    if (!file) {
        ADD_FAILURE() << "Failed to open " << path.string();
        return {};
    }
    const auto size = file.tellg();
    if (size < 0) {
        ADD_FAILURE() << "Invalid file size for " << path.string();
        return {};
    }
    std::vector<std::byte> bytes(static_cast<std::size_t>(size));
    file.seekg(0);
    file.read(reinterpret_cast<char*>(bytes.data()), size);
    if (!file.good()) {
        ADD_FAILURE() << "Failed to read " << path.string();
        return {};
    }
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
    const auto projectPath = duct::tests::CreateImporterProject(input.parent_path());
    return RunImporter(std::vector<std::string>{
        "--input", input.string(), "--output", output.string(), "--project", projectPath.string()});
}

auto ReadImporterExeEnv() -> std::string {
#ifdef _WIN32
    char* value = nullptr;
    std::size_t length = 0;
    if (_dupenv_s(&value, &length, "DUCT_TEST_IMPORTER_EXE") != 0 || value == nullptr) {
        return {};
    }

    std::string result(value, length > 0 ? length - 1 : 0);
    std::free(value);
    return result;
#else
    const char* value = std::getenv("DUCT_TEST_IMPORTER_EXE");
    return value != nullptr ? std::string(value) : std::string{};
#endif
}

class AssetImporterCli : public ::testing::Test {
  protected:
    void SetUp() override {
        const std::string importerExe = ReadImporterExeEnv();
        ASSERT_FALSE(importerExe.empty())
            << "DUCT_TEST_IMPORTER_EXE must point to duct_asset_importer";

        gImporterExe = importerExe;
        ASSERT_TRUE(std::filesystem::exists(gImporterExe)) << gImporterExe.string();
    }
};

TEST_F(AssetImporterCli, EnvironmentCompressionPreservesIrradianceAndPublishesCompleteRepeatBytes) {
    auto directory = duct::tests::TempDir::Create("environment_compression");
    ASSERT_TRUE(directory.IsOk());
    const auto input = directory.Unwrap().Subpath("input.ductenv");
    const auto output = directory.Unwrap().Subpath("output.ductenv");
    duct::resource::EnvironmentResourceDesc desc;
    desc.envCubemapSize = desc.prefilterSize = 4;
    desc.envCubemapMipLevels = desc.prefilterMipLevels = 3;
    desc.irradianceSize = 1;
    desc.maxPrefilterLod = 2;
    // Half-float RGB=(1,2,4), A=1 on every face and every mip, with HDR values above one.
    const std::array pixel{std::byte{0}, std::byte{0x3c}, std::byte{0}, std::byte{0x40},
                           std::byte{0}, std::byte{0x44}, std::byte{0}, std::byte{0x3c}};
    for (unsigned i = 0; i < 6 * 21; ++i)
        desc.envCubemapPixels.insert(desc.envCubemapPixels.end(), pixel.begin(), pixel.end());
    desc.prefilterPixels = desc.envCubemapPixels;
    desc.irradiancePixels.assign(48, std::byte{0x37});
    const auto irradiance = desc.irradiancePixels;
    auto environment = duct::resource::CreateEnvironmentResource(std::move(desc));
    ASSERT_TRUE(environment.IsOk());
    auto source = duct::resource::WriteEnvironmentToBytes(environment.Unwrap());
    ASSERT_TRUE(source.IsOk());
    {
        std::ofstream file(input, std::ios::binary);
        file.write(reinterpret_cast<const char*>(source.Unwrap().data()),
                   std::streamsize(source.Unwrap().size()));
    }
    const auto compress = [&](const auto& destination) {
        return RunImporter(std::vector<std::string>{"--compress-environment", input.string(),
                                                    "--output", destination.string()});
    };
    ASSERT_EQ(compress(output), 0);
    const auto first = ReadBinaryFile(output);
    auto loaded = duct::resource::Traits<duct::resource::EnvironmentResource>::LoadFromBytes(first);
    ASSERT_TRUE(loaded.IsOk()) << duct::FormatError(loaded.GetError());
    EXPECT_EQ(loaded.Unwrap().GetEnvCubemapFormat(), duct::resource::TextureFormat::BC6H_UFloat);
    EXPECT_EQ(loaded.Unwrap().GetPrefilterFormat(), duct::resource::TextureFormat::BC6H_UFloat);
    EXPECT_EQ(loaded.Unwrap().GetEnvCubemapData().size(), 6 * 3 * 16);
    EXPECT_EQ(loaded.Unwrap().GetPrefilterData().size(), 6 * 3 * 16);
    EXPECT_TRUE(std::ranges::equal(loaded.Unwrap().GetIrradianceData(), irradiance));
    for (const auto blob :
         {loaded.Unwrap().GetEnvCubemapData(), loaded.Unwrap().GetPrefilterData()}) {
        for (unsigned face = 0; face < 6; ++face) {
            for (unsigned mip = 0; mip < 3; ++mip) {
                const auto extent = 4U >> mip;
                auto decoded = duct::texture_codec::DecodeImage(
                    {extent, extent, duct::resource::TextureFormat::BC6H_UFloat,
                     blob.subspan((face * 3 + mip) * 16, 16)});
                ASSERT_TRUE(decoded.IsOk());
                for (const auto& rgba : decoded.Unwrap()) {
                    EXPECT_NEAR(rgba[0], 1.0F, .02F);
                    EXPECT_NEAR(rgba[1], 2.0F, .04F);
                    EXPECT_NEAR(rgba[2], 4.0F, .08F);
                }
            }
        }
    }
    ASSERT_EQ(compress(output), 0);
    EXPECT_EQ(ReadBinaryFile(output), first);
    EXPECT_NE(compress(input), 0);
    EXPECT_EQ(ReadBinaryFile(input), source.Unwrap());
    // A failed decode must not overwrite the last complete output.
    {
        std::ofstream file(input, std::ios::binary);
        file << "broken";
    }
    EXPECT_NE(compress(output), 0);
    EXPECT_EQ(ReadBinaryFile(output), first);
}

// Test: execute the CLI, then verify .ductmesh output.
TEST_F(AssetImporterCli, CliImportThenWriteLoadRoundtrip) {
    auto tempDirResult = duct::tests::TempDir::Create("importer_cli");
    ASSERT_TRUE(tempDirResult.IsOk()) << tempDirResult.GetError().Message();
    const auto tempDirOwner = std::move(tempDirResult).Unwrap();
    const auto& tempDir = tempDirOwner.Path();
    auto glbPath = tempDir / "test.glb";
    auto outputPath = tempDir / "test.ductmesh";
    WriteMinimalGlb(glbPath);

    const int exitCode = RunImporter(glbPath, outputPath);
    ASSERT_TRUE(exitCode == 0);
    ASSERT_TRUE(std::filesystem::exists(outputPath));
    ASSERT_TRUE(std::filesystem::exists(tempDir / ".duct" / "assets.json"));

    auto bytes = ReadBinaryFile(outputPath);
    auto loadResult = duct::resource::Traits<duct::resource::MeshResource>::LoadFromBytes(bytes);
    ASSERT_TRUE(loadResult.IsOk());
}

// Test: output overwrite refusal through the real CLI.
TEST_F(AssetImporterCli, OverwriteRefusal) {
    auto tempDirResult = duct::tests::TempDir::Create("importer_cli");
    ASSERT_TRUE(tempDirResult.IsOk()) << tempDirResult.GetError().Message();
    const auto tempDirOwner = std::move(tempDirResult).Unwrap();
    const auto& tempDir = tempDirOwner.Path();
    auto glbPath = tempDir / "test.glb";
    auto outputPath = tempDir / "output.ductmesh";
    WriteMinimalGlb(glbPath);

    // Create a dummy existing file
    {
        std::ofstream f(outputPath);
        f << "existing";
    }

    const int exitCode = RunImporter(glbPath, outputPath);
    ASSERT_TRUE(exitCode != 0);

    std::ifstream existing(outputPath);
    std::string content;
    existing >> content;
    ASSERT_TRUE(content == "existing");
}

// Reimport publishes a new artifact generation.
TEST_F(AssetImporterCli, ForcePublishesAnotherGeneration) {
    auto tempDirResult = duct::tests::TempDir::Create("importer_cli");
    ASSERT_TRUE(tempDirResult.IsOk()) << tempDirResult.GetError().Message();
    const auto tempDirOwner = std::move(tempDirResult).Unwrap();
    const auto& tempDir = tempDirOwner.Path();
    auto glbPath = tempDir / "test_force.glb";
    auto outputPath = tempDir / "output_force.ductmesh";
    WriteMinimalGlb(glbPath);

    // Create a dummy existing file
    {
        std::ofstream f(outputPath);
        f << "existing";
    }

    const auto projectPath = duct::tests::CreateImporterProject(tempDir);
    const int exitCode = RunImporter(
        std::vector<std::string>{"--input", glbPath.string(), "--output", outputPath.string(),
                                 "--project", projectPath.string(), "--force"});
    ASSERT_TRUE(exitCode == 0);
    ASSERT_TRUE(std::filesystem::exists(outputPath));

    auto originalBytes = ReadBinaryFile(outputPath);
    EXPECT_EQ(
        std::string(reinterpret_cast<const char*>(originalBytes.data()), originalBytes.size()),
        "existing");
    auto database = duct::asset_database::LoadOrCreateDatabase(tempDir);
    ASSERT_TRUE(database.IsOk());
    std::filesystem::path publishedPath;
    for (const auto& entry : database.Unwrap().GetEntries())
        if (entry.kind == duct::resource::asset_kind_ids::kMesh)
            publishedPath = tempDir / entry.latestOutputPath;
    ASSERT_FALSE(publishedPath.empty());
    EXPECT_NE(outputPath, publishedPath);
    auto bytes = ReadBinaryFile(publishedPath);
    auto loadResult = duct::resource::Traits<duct::resource::MeshResource>::LoadFromBytes(bytes);
    ASSERT_TRUE(loadResult.IsOk());
}

// Test: --help and -h return 0.
TEST_F(AssetImporterCli, HelpFlag) {
    const int exitCodeLong = RunImporter(std::vector<std::string>{"--help"});
    ASSERT_TRUE(exitCodeLong == 0);

    const int exitCodeShort = RunImporter(std::vector<std::string>{"-h"});
    ASSERT_TRUE(exitCodeShort == 0);
}

// Test: -i / -o short options still work.
TEST_F(AssetImporterCli, ShortOptions) {
    auto tempDirResult = duct::tests::TempDir::Create("importer_cli");
    ASSERT_TRUE(tempDirResult.IsOk()) << tempDirResult.GetError().Message();
    const auto tempDirOwner = std::move(tempDirResult).Unwrap();
    const auto& tempDir = tempDirOwner.Path();
    auto glbPath = tempDir / "test_short.glb";
    auto outputPath = tempDir / "output_short.ductmesh";
    WriteMinimalGlb(glbPath);

    const auto projectPath = duct::tests::CreateImporterProject(tempDir);
    const int exitCode = RunImporter(std::vector<std::string>{
        "-i", glbPath.string(), "-o", outputPath.string(), "--project", projectPath.string()});
    ASSERT_TRUE(exitCode == 0);
    ASSERT_TRUE(std::filesystem::exists(outputPath));
}

// Test: .fbx output extension is rejected.
TEST_F(AssetImporterCli, WrongOutputExtension) {
    auto tempDirResult = duct::tests::TempDir::Create("importer_cli");
    ASSERT_TRUE(tempDirResult.IsOk()) << tempDirResult.GetError().Message();
    const auto tempDirOwner = std::move(tempDirResult).Unwrap();
    const auto& tempDir = tempDirOwner.Path();
    auto glbPath = tempDir / "test_wrong_ext.glb";
    auto outputPath = tempDir / "output.fbx";
    WriteMinimalGlb(glbPath);

    const int exitCode = RunImporter(glbPath, outputPath);
    ASSERT_TRUE(exitCode != 0);
    ASSERT_TRUE(!std::filesystem::exists(outputPath));
}

// Test: --input without a following value fails.
TEST_F(AssetImporterCli, MissingValueForInput) {
    const int exitCode = RunImporter(std::vector<std::string>{"--input"});
    ASSERT_TRUE(exitCode != 0);
}

// Test: project ownership is required for stable AssetId assignment.
TEST_F(AssetImporterCli, MissingProjectPath) {
    auto tempDirResult = duct::tests::TempDir::Create("importer_cli");
    ASSERT_TRUE(tempDirResult.IsOk()) << tempDirResult.GetError().Message();
    const auto tempDirOwner = std::move(tempDirResult).Unwrap();
    const auto& tempDir = tempDirOwner.Path();
    auto glbPath = tempDir / "test_missing_db.glb";
    auto outputPath = tempDir / "output.ductmesh";
    WriteMinimalGlb(glbPath);

    const int exitCode = RunImporter(
        std::vector<std::string>{"--input", glbPath.string(), "--output", outputPath.string()});
    ASSERT_TRUE(exitCode != 0);
    ASSERT_TRUE(!std::filesystem::exists(outputPath));
}

// Test: the project path must identify an existing project manifest.
TEST_F(AssetImporterCli, InvalidProjectPath) {
    auto tempDirResult = duct::tests::TempDir::Create("importer_cli");
    ASSERT_TRUE(tempDirResult.IsOk()) << tempDirResult.GetError().Message();
    const auto tempDirOwner = std::move(tempDirResult).Unwrap();
    const auto& tempDir = tempDirOwner.Path();
    auto glbPath = tempDir / "test_invalid_project.glb";
    auto outputPath = tempDir / "output.ductmesh";
    WriteMinimalGlb(glbPath);

    const int exitCode = RunImporter(
        std::vector<std::string>{"--input", glbPath.string(), "--output", outputPath.string(),
                                 "--project", (tempDir / "missing.ductproj").string()});
    ASSERT_TRUE(exitCode != 0);
    ASSERT_TRUE(!std::filesystem::exists(outputPath));
}

// Test: unsupported extension fails through the real CLI.
TEST_F(AssetImporterCli, UnsupportedExtension) {
    auto tempDirResult = duct::tests::TempDir::Create("importer_cli");
    ASSERT_TRUE(tempDirResult.IsOk()) << tempDirResult.GetError().Message();
    const auto tempDirOwner = std::move(tempDirResult).Unwrap();
    const auto& tempDir = tempDirOwner.Path();
    auto inputPath = tempDir / "test.fbx";
    auto outputPath = tempDir / "output.ductmesh";
    {
        std::ofstream f(inputPath);
        f << "unsupported";
    }

    const int exitCode = RunImporter(inputPath, outputPath);
    ASSERT_TRUE(exitCode != 0);
    ASSERT_TRUE(!std::filesystem::exists(outputPath));
}

// Test: missing input path fails through the real CLI.
TEST_F(AssetImporterCli, MissingInputPath) {
    auto tempDirResult = duct::tests::TempDir::Create("importer_cli");
    ASSERT_TRUE(tempDirResult.IsOk()) << tempDirResult.GetError().Message();
    const auto tempDirOwner = std::move(tempDirResult).Unwrap();
    const auto& tempDir = tempDirOwner.Path();
    auto inputPath = tempDir / "missing.gltf";
    auto outputPath = tempDir / "output.ductmesh";

    const int exitCode = RunImporter(inputPath, outputPath);
    ASSERT_TRUE(exitCode != 0);
    ASSERT_TRUE(!std::filesystem::exists(outputPath));
}

// Test B1: Import GLB via CLI → load .ductmesh through ResourceRegistry.
TEST_F(AssetImporterCli, CliImportedDuctMeshLoadsThroughResourceRegistry) {
    auto tempDirResult = duct::tests::TempDir::Create("importer_cli");
    ASSERT_TRUE(tempDirResult.IsOk()) << tempDirResult.GetError().Message();
    const auto tempDirOwner = std::move(tempDirResult).Unwrap();
    const auto& tempDir = tempDirOwner.Path();
    auto glbPath = tempDir / "test.glb";
    auto outputPath = tempDir / "out.ductmesh";
    WriteMinimalGlb(glbPath);

    // 1. Run CLI importer.
    const int exitCode = RunImporter(glbPath, outputPath);
    ASSERT_TRUE(exitCode == 0);
    ASSERT_TRUE(std::filesystem::exists(outputPath));

    // 2. Create VFS, mount temp dir.
    duct::io::VFS vfs;
    {
        duct::io::MountDesc mount;
        mount.virtualRoot = "/test/";
        mount.physicalRoot = tempDir;
        auto mountResult = vfs.Mount(mount);
        ASSERT_TRUE(mountResult.IsOk());
    }

    // 3. ResourceRegistry::Load<MeshResource>
    duct::resource::Registry registry(vfs);
    auto loadResult = registry.Load<duct::resource::MeshResource>("/test/out.ductmesh");
    ASSERT_TRUE(loadResult.IsOk());
    auto handle = std::move(loadResult).Unwrap();

    auto getResult = registry.Get<duct::resource::MeshResource>(handle);
    ASSERT_TRUE(getResult.IsOk());
    auto& mesh = std::move(getResult).Unwrap().get();

    // 4. Assert: vertexCount>0, indexCount>0, submeshCount>0, AABB valid.
    ASSERT_TRUE(mesh.GetVertexCount() > 0);
    ASSERT_TRUE(mesh.GetIndexCount() > 0);
    ASSERT_TRUE(mesh.GetSubMeshes().size() > 0);
    const auto& bb = mesh.GetBoundingBox();
    ASSERT_TRUE(bb.min.x <= bb.max.x);
    ASSERT_TRUE(bb.min.y <= bb.max.y);
    ASSERT_TRUE(bb.min.z <= bb.max.z);
}

// Test B2: Same as B1 but also calls ValidateMeshForUpload.
TEST_F(AssetImporterCli, CliImportedMeshPassesValidateForUpload) {
    auto tempDirResult = duct::tests::TempDir::Create("importer_cli");
    ASSERT_TRUE(tempDirResult.IsOk()) << tempDirResult.GetError().Message();
    const auto tempDirOwner = std::move(tempDirResult).Unwrap();
    const auto& tempDir = tempDirOwner.Path();
    auto glbPath = tempDir / "test.glb";
    auto outputPath = tempDir / "out.ductmesh";
    WriteMinimalGlb(glbPath);

    // 1. Run CLI importer.
    const int exitCode = RunImporter(glbPath, outputPath);
    ASSERT_TRUE(exitCode == 0);
    ASSERT_TRUE(std::filesystem::exists(outputPath));

    // 2. Create VFS, mount temp dir.
    duct::io::VFS vfs;
    {
        duct::io::MountDesc mount;
        mount.virtualRoot = "/test/";
        mount.physicalRoot = tempDir;
        auto mountResult = vfs.Mount(mount);
        ASSERT_TRUE(mountResult.IsOk());
    }

    // 3. ResourceRegistry::Load<MeshResource>
    duct::resource::Registry registry(vfs);
    auto loadResult = registry.Load<duct::resource::MeshResource>("/test/out.ductmesh");
    ASSERT_TRUE(loadResult.IsOk());
    auto handle = std::move(loadResult).Unwrap();

    auto getResult = registry.Get<duct::resource::MeshResource>(handle);
    ASSERT_TRUE(getResult.IsOk());
    auto& mesh = std::move(getResult).Unwrap().get();

    // 4. ValidateMeshForUpload.
    auto validateResult = duct::gpu_upload::ValidateMeshForUpload(mesh);
    ASSERT_TRUE(validateResult.IsOk());

    // 5. Assert all expected properties.
    ASSERT_TRUE(mesh.GetVertexCount() > 0);
    ASSERT_TRUE(mesh.GetIndexCount() > 0);
    ASSERT_TRUE(mesh.GetSubMeshes().size() > 0);
    const auto& bb = mesh.GetBoundingBox();
    ASSERT_TRUE(bb.min.x <= bb.max.x);
    ASSERT_TRUE(bb.min.y <= bb.max.y);
    ASSERT_TRUE(bb.min.z <= bb.max.z);
}

} // namespace
