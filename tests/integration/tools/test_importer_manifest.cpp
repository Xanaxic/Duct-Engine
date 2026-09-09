#include "engine/core/identity/artifact_id.h"
#include "engine/core/identity/asset_id.h"
#include "engine/core/io/vfs.h"
#include "engine/resource/asset_manifest.h"
#include "engine/resource/asset_registry.h"
#include "engine/resource/resource_registry.h"
#include "engine/resource/resource_traits.h"
#include "engine/resource/resource_types/material_resource.h"
#include "engine/resource/resource_types/mesh_resource.h"
#include "engine/resource/resource_types/texture_resource.h"
#include "tests/shared/importer_project.h"
#include "tests/shared/temp_dir.h"
#include "tools/asset_database/asset_database.h"
#include "tools/asset_importer/material_asset_output.h"
#include "tools/asset_manifest_io/asset_manifest_json.h"

#include <gtest/gtest.h>

#include <array>

#include <cstdint>

#include <cstdio>

#include <cstdlib>

#include <cstring>

#include <filesystem>

#include <fstream>

#include <optional>

#include <span>

#include <string>

#include <string_view>

#include <vector>

#ifdef _WIN32

#include <process.h>
#else

#include <sys/wait.h>

#include <unistd.h>
#endif

namespace {

std::filesystem::path gImporterExe;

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

auto CreateTempDir() -> std::optional<duct::tests::TempDir> {
    auto result = duct::tests::TempDir::Create("mfest");
    if (result.IsErr()) {
        ADD_FAILURE() << result.GetError().Message();
        return std::nullopt;
    }
    return std::move(result).Unwrap();
}

auto RequireSidecarOutputPath(const std::filesystem::path& meshOutputPath, std::uint32_t slot,
                              std::string_view kind) -> std::filesystem::path {
    auto result = duct::asset_importer::MakeSidecarOutputPath(meshOutputPath, slot, kind);
    EXPECT_TRUE(result.IsOk()) << result.GetError().Message();
    if (result.IsErr()) {
        return {};
    }
    return std::move(result).Unwrap();
}

auto ReadBinaryFile(const std::filesystem::path& path) -> std::vector<std::byte> {
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    EXPECT_TRUE(file);
    const auto size = file.tellg();
    EXPECT_TRUE(size >= 0);
    std::vector<std::byte> bytes(static_cast<std::size_t>(size));
    file.seekg(0);
    file.read(reinterpret_cast<char*>(bytes.data()), size);
    EXPECT_TRUE(file.good());
    return bytes;
}

// Importer runner (same pattern as test_importer_textured_material.cpp)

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

auto RunImporter(const std::filesystem::path& input, const std::filesystem::path& output) -> int {
    const auto projectPath = duct::tests::CreateImporterProject(input.parent_path());
    return RunImporter(std::vector<std::string>{"--input", input.string(), "--output",
                                                output.string(), "--project", projectPath.string()});
}

auto RunImporterForce(const std::filesystem::path& input, const std::filesystem::path& output)
    -> int {
    const auto projectPath = duct::tests::CreateImporterProject(input.parent_path());
    return RunImporter(std::vector<std::string>{"--input", input.string(), "--output",
                                                output.string(), "--project", projectPath.string(),
                                                "--force"});
}

// Minimal BMP writer
void WriteMinimalBmp(const std::filesystem::path& path, int w, int h, unsigned char r,
                     unsigned char g, unsigned char b) {
    const int rowPadded = (w * 3 + 3) & ~3;
    const int pixelDataSize = rowPadded * h;
    const int fileSize = 14 + 40 + pixelDataSize;

    auto w8 = [](std::vector<unsigned char>& out, unsigned char v) { out.push_back(v); };
    auto w16 = [&](std::vector<unsigned char>& out, unsigned short v) {
        w8(out, static_cast<unsigned char>(v & 0xFF));
        w8(out, static_cast<unsigned char>((v >> 8) & 0xFF));
    };
    auto w32 = [&](std::vector<unsigned char>& out, unsigned int v) {
        w8(out, static_cast<unsigned char>(v & 0xFF));
        w8(out, static_cast<unsigned char>((v >> 8) & 0xFF));
        w8(out, static_cast<unsigned char>((v >> 16) & 0xFF));
        w8(out, static_cast<unsigned char>((v >> 24) & 0xFF));
    };

    std::vector<unsigned char> bmp;
    bmp.reserve(fileSize);

    // BITMAPFILEHEADER (14 bytes)
    w8(bmp, 'B');
    w8(bmp, 'M');
    w32(bmp, fileSize);
    w16(bmp, 0);
    w16(bmp, 0);
    w32(bmp, 54);

    // BITMAPINFOHEADER v3 (40 bytes)
    w32(bmp, 40);
    w32(bmp, w);
    w32(bmp, h);
    w16(bmp, 1);
    w16(bmp, 24);
    w32(bmp, 0);
    w32(bmp, pixelDataSize);
    w32(bmp, 2835);
    w32(bmp, 2835);
    w32(bmp, 0);
    w32(bmp, 0);

    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            w8(bmp, b);
            w8(bmp, g);
            w8(bmp, r);
        }
        for (int p = w * 3; p < rowPadded; ++p) {
            w8(bmp, 0);
        }
    }

    std::ofstream f(path, std::ios::out | std::ios::binary | std::ios::trunc);
    EXPECT_TRUE(f);
    f.write(reinterpret_cast<const char*>(bmp.data()), static_cast<std::streamsize>(bmp.size()));
    EXPECT_TRUE(f.good());
}

// Triangle binary buffer
std::vector<std::byte> MakeTriangleBin() {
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
    return bin;
}

// glTF .glb writers

void WriteGlb(const std::filesystem::path& path, const std::string& json,
              const std::vector<std::byte>& bin) {
    std::string paddedJson = json;
    while (paddedJson.size() % 4u != 0) {
        paddedJson += ' ';
    }

    std::vector<std::byte> glb;
    auto w32 = [&](std::uint32_t v) {
        glb.push_back(static_cast<std::byte>(v & 0xFFu));
        glb.push_back(static_cast<std::byte>((v >> 8u) & 0xFFu));
        glb.push_back(static_cast<std::byte>((v >> 16u) & 0xFFu));
        glb.push_back(static_cast<std::byte>((v >> 24u) & 0xFFu));
    };

    const std::uint32_t jsonChunkLen = static_cast<std::uint32_t>(paddedJson.size());
    const std::uint32_t binChunkLen = static_cast<std::uint32_t>(bin.size());
    const std::uint32_t totalLen = 12u + 8u + jsonChunkLen + 8u + binChunkLen;

    w32(0x46546C67);
    w32(2);
    w32(totalLen);

    w32(jsonChunkLen);
    w32(0x4E4F534A);
    for (char c : paddedJson) {
        glb.push_back(static_cast<std::byte>(c));
    }

    w32(binChunkLen);
    w32(0x004E4942);
    glb.insert(glb.end(), bin.begin(), bin.end());

    std::ofstream f(path, std::ios::out | std::ios::binary | std::ios::trunc);
    EXPECT_TRUE(f);
    f.write(reinterpret_cast<const char*>(glb.data()), static_cast<std::streamsize>(glb.size()));
    EXPECT_TRUE(f.good());
}

void WriteMinimalGlbWithTexture(const std::filesystem::path& path, const std::string& textureUri,
                                const std::array<float, 4>& baseColorFactor) {
    std::string json;
    json += R"({"asset":{"version":"2.0"},"scene":0,"scenes":[{"nodes":[0]}],)";
    json += R"("nodes":[{"mesh":0}],"meshes":[{"primitives":[{"attributes":)";
    json += R"({"POSITION":0},"indices":1,"material":0}]}],)";
    json += R"("materials":[{"pbrMetallicRoughness":{"baseColorFactor":[)";
    for (std::size_t i = 0; i < baseColorFactor.size(); ++i) {
        if (i > 0)
            json += ',';
        json += std::to_string(baseColorFactor[i]);
    }
    json += R"(],"baseColorTexture":{"index":0},"metallicFactor":0.0,"roughnessFactor":0.5}})";
    json += R"(],"textures":[{"source":0}],"images":[{"uri":")";
    json += textureUri;
    json += R"("}],"accessors":)";
    json += R"([{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3"},)";
    json += R"({"bufferView":1,"componentType":5123,"count":3,"type":"SCALAR"}],)";
    json += R"("bufferViews":[{"buffer":0,"byteOffset":0,"byteLength":36},)";
    json += R"({"buffer":0,"byteOffset":36,"byteLength":12}],)";
    json += R"("buffers":[{"byteLength":48}]})";

    WriteGlb(path, json, MakeTriangleBin());
}

void WriteMinimalGlbWithFourTextureRoles(const std::filesystem::path& path) {
    std::string json;
    json += R"({"asset":{"version":"2.0"},"scene":0,"scenes":[{"nodes":[0]}],)";
    json += R"("nodes":[{"mesh":0}],"meshes":[{"primitives":[{"attributes":)";
    json += R"({"POSITION":0},"indices":1,"material":0}]}],)";
    json += R"("materials":[{"pbrMetallicRoughness":{)";
    json += R"("baseColorFactor":[0.25,0.5,0.75,1.0],)";
    json += R"("baseColorTexture":{"index":0},)";
    json += R"("metallicRoughnessTexture":{"index":2},)";
    json += R"("metallicFactor":0.3,"roughnessFactor":0.7},)";
    json += R"("normalTexture":{"index":1,"scale":1.5},)";
    json += R"("emissiveTexture":{"index":3},)";
    json += R"("emissiveFactor":[0.1,0.2,0.3]}],)";
    json += R"("textures":[{"source":0},{"source":1},{"source":2},{"source":3}],)";
    json += R"("images":[{"uri":"albedo.bmp"},{"uri":"normal.bmp"},)";
    json += R"({"uri":"metallic_roughness.bmp"},{"uri":"emissive.bmp"}],)";
    json += R"("accessors":)";
    json += R"([{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3"},)";
    json += R"({"bufferView":1,"componentType":5123,"count":3,"type":"SCALAR"}],)";
    json += R"("bufferViews":[{"buffer":0,"byteOffset":0,"byteLength":36},)";
    json += R"({"buffer":0,"byteOffset":36,"byteLength":12}],)";
    json += R"("buffers":[{"byteLength":48}]})";

    WriteGlb(path, json, MakeTriangleBin());
}

void WriteMinimalGlbNoTexture(const std::filesystem::path& path,
                              const std::array<float, 4>& baseColorFactor) {
    std::string json;
    json += R"({"asset":{"version":"2.0"},"scene":0,"scenes":[{"nodes":[0]}],)";
    json += R"("nodes":[{"mesh":0}],"meshes":[{"primitives":[{"attributes":)";
    json += R"({"POSITION":0},"indices":1,"material":0}]}],)";
    json += R"("materials":[{"pbrMetallicRoughness":{"baseColorFactor":[)";
    for (std::size_t i = 0; i < baseColorFactor.size(); ++i) {
        if (i > 0)
            json += ',';
        json += std::to_string(baseColorFactor[i]);
    }
    json += R"(],"metallicFactor":0.0,"roughnessFactor":0.5}}],)";
    json += R"("accessors":)";
    json += R"([{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3"},)";
    json += R"({"bufferView":1,"componentType":5123,"count":3,"type":"SCALAR"}],)";
    json += R"("bufferViews":[{"buffer":0,"byteOffset":0,"byteLength":36},)";
    json += R"({"buffer":0,"byteOffset":36,"byteLength":12}],)";
    json += R"("buffers":[{"byteLength":48}]})";

    WriteGlb(path, json, MakeTriangleBin());
}

// Helpers for manifest paths

auto ManifestPathForMesh(const std::filesystem::path& meshPath) -> std::filesystem::path {
    return duct::asset_importer::MakeManifestOutputPath(meshPath);
}

auto AssetDatabasePathForMesh(const std::filesystem::path& meshPath) -> std::filesystem::path {
    return duct::asset_database::PathForProject(meshPath.parent_path());
}

auto LoadAssetDatabaseForMesh(const std::filesystem::path& meshPath)
    -> duct::asset_database::AssetDatabase {
    auto bytes = ReadBinaryFile(AssetDatabasePathForMesh(meshPath));
    auto parseResult = duct::asset_database::ParseDatabaseFromJson(bytes);
    if (parseResult.IsErr()) {
        ADD_FAILURE() << parseResult.GetError().Message();
        return {};
    }
    return std::move(parseResult).Unwrap();
}

// I1: Importer produces .ductmanifest alongside other outputs

static void TestI1_ImporterProducesManifest() {
    auto tempDir = CreateTempDir();
    ASSERT_TRUE(tempDir.has_value());
    auto bmpPath = tempDir->Path() / "tex.bmp";
    auto glbPath = tempDir->Path() / "test.glb";
    auto meshPath = tempDir->Path() / "test.ductmesh";

    WriteMinimalBmp(bmpPath, 2, 2, 200, 100, 50);
    WriteMinimalGlbWithTexture(glbPath, "tex.bmp", {0.8f, 0.2f, 0.1f, 1.0f});

    const int exitCode = RunImporter(glbPath, meshPath);
    EXPECT_TRUE(exitCode == 0);

    // All four output files must exist.
    EXPECT_TRUE(std::filesystem::exists(meshPath));
    auto texPath = RequireSidecarOutputPath(meshPath, 0, "albedo_texture");
    auto matPath = RequireSidecarOutputPath(meshPath, 0, "material");
    auto manifestPath = ManifestPathForMesh(meshPath);
    EXPECT_TRUE(std::filesystem::exists(texPath));
    EXPECT_TRUE(std::filesystem::exists(matPath));
    EXPECT_TRUE(std::filesystem::exists(manifestPath));

    // Manifest should be non-empty.
    auto manifestBytes = ReadBinaryFile(manifestPath);
    EXPECT_TRUE(!manifestBytes.empty());
}

// I2: Manifest parses successfully via ParseManifestFromJson

static void TestI2_ManifestParsesSuccessfully() {
    auto tempDir = CreateTempDir();
    ASSERT_TRUE(tempDir.has_value());
    auto bmpPath = tempDir->Path() / "tex.bmp";
    auto glbPath = tempDir->Path() / "test.glb";
    auto meshPath = tempDir->Path() / "test.ductmesh";

    WriteMinimalBmp(bmpPath, 2, 2, 200, 100, 50);
    WriteMinimalGlbWithTexture(glbPath, "tex.bmp", {0.8f, 0.2f, 0.1f, 1.0f});

    const int exitCode = RunImporter(glbPath, meshPath);
    EXPECT_TRUE(exitCode == 0);

    auto manifestPath = ManifestPathForMesh(meshPath);
    auto manifestBytes = ReadBinaryFile(manifestPath);
    auto parseResult = duct::asset_manifest_io::ParseManifestFromJson(manifestBytes);
    ASSERT_TRUE(parseResult.IsOk());

    auto manifest = std::move(parseResult).Unwrap();
    EXPECT_TRUE(manifest.manifestVersion == 3);
}

// I3: Manifest contains expected assets with correct kinds

static void TestI3_ManifestContainsCorrectEntries() {
    auto tempDir = CreateTempDir();
    ASSERT_TRUE(tempDir.has_value());
    auto bmpPath = tempDir->Path() / "tex.bmp";
    auto glbPath = tempDir->Path() / "test.glb";
    auto meshPath = tempDir->Path() / "test.ductmesh";

    WriteMinimalBmp(bmpPath, 2, 2, 200, 100, 50);
    WriteMinimalGlbWithTexture(glbPath, "tex.bmp", {0.8f, 0.2f, 0.1f, 1.0f});

    const int exitCode = RunImporter(glbPath, meshPath);
    EXPECT_TRUE(exitCode == 0);

    auto manifestPath = ManifestPathForMesh(meshPath);
    auto manifestBytes = ReadBinaryFile(manifestPath);
    auto parseResult = duct::asset_manifest_io::ParseManifestFromJson(manifestBytes);
    ASSERT_TRUE(parseResult.IsOk());
    auto manifest = std::move(parseResult).Unwrap();

    // Must have at least mesh, texture, and one material.
    EXPECT_TRUE(manifest.assets.size() >= 3);

    bool hasMesh = false, hasTexture = false, hasMaterialSlot0 = false;
    for (const auto& entry : manifest.assets) {
        EXPECT_TRUE(!entry.assetId.IsNull());
        EXPECT_TRUE(!entry.artifactId.IsNull());
        EXPECT_TRUE(!entry.typeName.empty());
        EXPECT_TRUE(!entry.path.empty());
        if (entry.kind == duct::resource::ManifestAssetKind::Mesh) {
            hasMesh = true;
            EXPECT_TRUE(entry.slot == 0);
            EXPECT_TRUE(
                entry.typeName ==
                duct::resource::ResourceTraits<duct::resource::MeshResource>::GetTypeName());
        } else if (entry.kind == duct::resource::ManifestAssetKind::BaseColorTexture) {
            hasTexture = true;
            EXPECT_TRUE(entry.slot == 0);
            EXPECT_TRUE(
                entry.typeName ==
                duct::resource::ResourceTraits<duct::resource::TextureResource>::GetTypeName());
        } else if (entry.kind == duct::resource::ManifestAssetKind::Material) {
            EXPECT_TRUE(
                entry.typeName ==
                duct::resource::ResourceTraits<duct::resource::MaterialResource>::GetTypeName());
            if (entry.slot == 0) {
                hasMaterialSlot0 = true;
            }
        }
    }
    EXPECT_TRUE(hasMesh);
    EXPECT_TRUE(hasTexture);
    EXPECT_TRUE(hasMaterialSlot0);
}

// I4: Mesh AssetId comes from the project asset database

static void TestI4_MeshAssetIdMatchesDatabase() {
    auto tempDir = CreateTempDir();
    ASSERT_TRUE(tempDir.has_value());
    auto bmpPath = tempDir->Path() / "tex.bmp";
    auto glbPath = tempDir->Path() / "test.glb";
    auto meshPath = tempDir->Path() / "test.ductmesh";

    WriteMinimalBmp(bmpPath, 2, 2, 200, 100, 50);
    WriteMinimalGlbWithTexture(glbPath, "tex.bmp", {0.8f, 0.2f, 0.1f, 1.0f});

    const int exitCode = RunImporter(glbPath, meshPath);
    EXPECT_TRUE(exitCode == 0);

    auto manifestPath = ManifestPathForMesh(meshPath);
    auto manifestBytes = ReadBinaryFile(manifestPath);
    auto parseResult = duct::asset_manifest_io::ParseManifestFromJson(manifestBytes);
    ASSERT_TRUE(parseResult.IsOk());
    auto manifest = std::move(parseResult).Unwrap();

    const duct::resource::ManifestEntry* meshEntry = nullptr;
    for (const auto& entry : manifest.assets) {
        if (entry.kind == duct::resource::ManifestAssetKind::Mesh) {
            meshEntry = &entry;
            break;
        }
    }
    EXPECT_TRUE(meshEntry != nullptr);
    EXPECT_TRUE(meshEntry->slot == 0);

    auto database = LoadAssetDatabaseForMesh(meshPath);
    bool foundDatabaseEntry = false;
    for (const auto& entry : database.GetEntries()) {
        if (entry.kind == duct::resource::ManifestAssetKind::Mesh && entry.slot == 0) {
            foundDatabaseEntry = true;
            EXPECT_TRUE(entry.assetId == meshEntry->assetId);
        }
    }
    EXPECT_TRUE(foundDatabaseEntry);
}

// I5: Texture AssetId comes from the project asset database

static void TestI5_TextureAssetIdMatchesDatabase() {
    auto tempDir = CreateTempDir();
    ASSERT_TRUE(tempDir.has_value());
    auto bmpPath = tempDir->Path() / "tex.bmp";
    auto glbPath = tempDir->Path() / "test.glb";
    auto meshPath = tempDir->Path() / "test.ductmesh";

    WriteMinimalBmp(bmpPath, 2, 2, 200, 100, 50);
    WriteMinimalGlbWithTexture(glbPath, "tex.bmp", {0.8f, 0.2f, 0.1f, 1.0f});

    const int exitCode = RunImporter(glbPath, meshPath);
    EXPECT_TRUE(exitCode == 0);

    auto manifestPath = ManifestPathForMesh(meshPath);
    auto manifestBytes = ReadBinaryFile(manifestPath);
    auto parseResult = duct::asset_manifest_io::ParseManifestFromJson(manifestBytes);
    ASSERT_TRUE(parseResult.IsOk());
    auto manifest = std::move(parseResult).Unwrap();

    const duct::resource::ManifestEntry* texEntry = nullptr;
    for (const auto& entry : manifest.assets) {
        if (entry.kind == duct::resource::ManifestAssetKind::BaseColorTexture) {
            texEntry = &entry;
            break;
        }
    }
    EXPECT_TRUE(texEntry != nullptr);
    EXPECT_TRUE(texEntry->slot == 0);

    auto database = LoadAssetDatabaseForMesh(meshPath);
    bool foundDatabaseEntry = false;
    for (const auto& entry : database.GetEntries()) {
        if (entry.kind == duct::resource::ManifestAssetKind::BaseColorTexture && entry.slot == 0) {
            foundDatabaseEntry = true;
            EXPECT_TRUE(entry.assetId == texEntry->assetId);
        }
    }
    EXPECT_TRUE(foundDatabaseEntry);
}

// I6: Material AssetId comes from the project asset database

static void TestI6_MaterialAssetIdMatchesDatabase() {
    auto tempDir = CreateTempDir();
    ASSERT_TRUE(tempDir.has_value());
    auto bmpPath = tempDir->Path() / "tex.bmp";
    auto glbPath = tempDir->Path() / "test.glb";
    auto meshPath = tempDir->Path() / "test.ductmesh";

    WriteMinimalBmp(bmpPath, 2, 2, 200, 100, 50);
    WriteMinimalGlbWithTexture(glbPath, "tex.bmp", {0.8f, 0.2f, 0.1f, 1.0f});

    const int exitCode = RunImporter(glbPath, meshPath);
    EXPECT_TRUE(exitCode == 0);

    auto manifestPath = ManifestPathForMesh(meshPath);
    auto manifestBytes = ReadBinaryFile(manifestPath);
    auto parseResult = duct::asset_manifest_io::ParseManifestFromJson(manifestBytes);
    ASSERT_TRUE(parseResult.IsOk());
    auto manifest = std::move(parseResult).Unwrap();

    const duct::resource::ManifestEntry* matEntry = nullptr;
    for (const auto& entry : manifest.assets) {
        if (entry.kind == duct::resource::ManifestAssetKind::Material) {
            matEntry = &entry;
            break;
        }
    }
    EXPECT_TRUE(matEntry != nullptr);
    EXPECT_TRUE(matEntry->slot == 0);

    auto database = LoadAssetDatabaseForMesh(meshPath);
    bool foundDatabaseEntry = false;
    for (const auto& entry : database.GetEntries()) {
        if (entry.kind == duct::resource::ManifestAssetKind::Material && entry.slot == 0) {
            foundDatabaseEntry = true;
            EXPECT_TRUE(entry.assetId == matEntry->assetId);
        }
    }
    EXPECT_TRUE(foundDatabaseEntry);
}

// I7: All paths are manifest-relative

static void TestI7_AllPathsAreManifestRelative() {
    auto tempDir = CreateTempDir();
    ASSERT_TRUE(tempDir.has_value());
    auto bmpPath = tempDir->Path() / "tex.bmp";
    auto glbPath = tempDir->Path() / "test.glb";
    auto meshPath = tempDir->Path() / "test.ductmesh";

    WriteMinimalBmp(bmpPath, 2, 2, 200, 100, 50);
    WriteMinimalGlbWithTexture(glbPath, "tex.bmp", {0.8f, 0.2f, 0.1f, 1.0f});

    const int exitCode = RunImporter(glbPath, meshPath);
    EXPECT_TRUE(exitCode == 0);

    auto manifestPath = ManifestPathForMesh(meshPath);
    auto manifestBytes = ReadBinaryFile(manifestPath);
    auto parseResult = duct::asset_manifest_io::ParseManifestFromJson(manifestBytes);
    ASSERT_TRUE(parseResult.IsOk());
    auto manifest = std::move(parseResult).Unwrap();

    for (const auto& entry : manifest.assets) {
        // Must be relative (no leading /)
        EXPECT_TRUE(!entry.path.starts_with('/'));
        // Must use forward slashes only
        EXPECT_TRUE(entry.path.find('\\') == std::string::npos);
        // Must not contain ..
        EXPECT_TRUE(entry.path.find("..") == std::string::npos);
        // Must not contain empty components
        EXPECT_TRUE(entry.path.find("//") == std::string::npos);
        EXPECT_TRUE(!entry.path.ends_with('/'));
        // Must be non-empty
        EXPECT_TRUE(!entry.path.empty());
    }
}

// I8: Dependency links material to texture

static void TestI8_DependencyLinksMaterialToTexture() {
    auto tempDir = CreateTempDir();
    ASSERT_TRUE(tempDir.has_value());
    auto bmpPath = tempDir->Path() / "tex.bmp";
    auto glbPath = tempDir->Path() / "test.glb";
    auto meshPath = tempDir->Path() / "test.ductmesh";

    WriteMinimalBmp(bmpPath, 2, 2, 200, 100, 50);
    WriteMinimalGlbWithTexture(glbPath, "tex.bmp", {0.8f, 0.2f, 0.1f, 1.0f});

    const int exitCode = RunImporter(glbPath, meshPath);
    EXPECT_TRUE(exitCode == 0);

    auto manifestPath = ManifestPathForMesh(meshPath);
    auto manifestBytes = ReadBinaryFile(manifestPath);
    auto parseResult = duct::asset_manifest_io::ParseManifestFromJson(manifestBytes);
    ASSERT_TRUE(parseResult.IsOk());
    auto manifest = std::move(parseResult).Unwrap();

    // Find material (slot 0) and texture AssetIds from entries
    duct::core::AssetId matId{};
    duct::core::AssetId texId{};
    for (const auto& entry : manifest.assets) {
        if (entry.kind == duct::resource::ManifestAssetKind::Material && entry.slot == 0) {
            matId = entry.assetId;
        } else if (entry.kind == duct::resource::ManifestAssetKind::BaseColorTexture) {
            texId = entry.assetId;
        }
    }
    EXPECT_TRUE(!matId.IsNull());
    EXPECT_TRUE(!texId.IsNull());

    // There should be exactly 1 dependency from material (slot 0) to texture
    EXPECT_TRUE(manifest.dependencies.size() >= 1);
    // Find the dependency that links slot 0 material to texture
    bool foundDep = false;
    for (const auto& dep : manifest.dependencies) {
        if (dep.fromAssetId == matId && dep.toAssetId == texId) {
            EXPECT_TRUE(dep.usage == duct::resource::ManifestDependencyUsage::BaseColor);
            foundDep = true;
            break;
        }
    }
    EXPECT_TRUE(foundDep);
}

// I9: Manifest dependency matches .ductmat albedo AssetId

static void TestI9_ManifestDepMatchesMaterialSidecar() {
    auto tempDir = CreateTempDir();
    ASSERT_TRUE(tempDir.has_value());
    auto bmpPath = tempDir->Path() / "tex.bmp";
    auto glbPath = tempDir->Path() / "test.glb";
    auto meshPath = tempDir->Path() / "test.ductmesh";

    WriteMinimalBmp(bmpPath, 2, 2, 200, 100, 50);
    WriteMinimalGlbWithTexture(glbPath, "tex.bmp", {0.8f, 0.2f, 0.1f, 1.0f});

    const int exitCode = RunImporter(glbPath, meshPath);
    EXPECT_TRUE(exitCode == 0);

    // Parse manifest
    auto manifestPath = ManifestPathForMesh(meshPath);
    auto manifestBytes = ReadBinaryFile(manifestPath);
    auto parseResult = duct::asset_manifest_io::ParseManifestFromJson(manifestBytes);
    ASSERT_TRUE(parseResult.IsOk());
    auto manifest = std::move(parseResult).Unwrap();

    // Load .ductmat
    auto matPath = RequireSidecarOutputPath(meshPath, 0, "material");
    auto matBytes = ReadBinaryFile(matPath);
    auto loadResult =
        duct::resource::ResourceTraits<duct::resource::MaterialResource>::LoadFromBytes(matBytes);
    ASSERT_TRUE(loadResult.IsOk());
    auto material = std::move(loadResult).Unwrap();

    // Find the material entry for slot 0 in the manifest
    duct::core::AssetId matId{};
    for (const auto& entry : manifest.assets) {
        if (entry.kind == duct::resource::ManifestAssetKind::Material && entry.slot == 0) {
            matId = entry.assetId;
            break;
        }
    }
    EXPECT_TRUE(!matId.IsNull());

    // The manifest dependency from slot 0 material must have toAssetId equal
    // to material's albedo AssetId
    bool foundDep = false;
    for (const auto& dep : manifest.dependencies) {
        if (dep.fromAssetId == matId) {
            EXPECT_TRUE(dep.toAssetId == material.GetBaseColorMap().assetId);
            EXPECT_TRUE(dep.usage == duct::resource::ManifestDependencyUsage::BaseColor);
            foundDep = true;
            break;
        }
    }
    EXPECT_TRUE(foundDep);
}

// I10: Full chain: manifest -> RegisterManifestAssets -> Load<T> via VFS

static void TestI10_FullChainManifestRegisterLoad() {
    auto tempDir = CreateTempDir();
    ASSERT_TRUE(tempDir.has_value());
    auto bmpPath = tempDir->Path() / "tex.bmp";
    auto glbPath = tempDir->Path() / "test.glb";
    auto meshPath = tempDir->Path() / "test.ductmesh";

    WriteMinimalBmp(bmpPath, 2, 2, 200, 100, 50);
    WriteMinimalGlbWithTexture(glbPath, "tex.bmp", {0.8f, 0.2f, 0.1f, 1.0f});

    const int exitCode = RunImporter(glbPath, meshPath);
    EXPECT_TRUE(exitCode == 0);

    // Parse manifest
    auto manifestPath = ManifestPathForMesh(meshPath);
    auto manifestBytes = ReadBinaryFile(manifestPath);
    auto parseResult = duct::asset_manifest_io::ParseManifestFromJson(manifestBytes);
    ASSERT_TRUE(parseResult.IsOk());
    auto manifest = std::move(parseResult).Unwrap();

    // Register assets
    duct::resource::AssetRegistry assetRegistry;
    auto regResult = duct::resource::RegisterManifestAssets(manifest, assetRegistry, "/assets");
    ASSERT_TRUE(regResult.IsOk());
    EXPECT_TRUE(std::move(regResult).Unwrap() == manifest.assets.size());

    // Set up VFS
    duct::io::VFS vfs;
    {
        duct::io::MountDesc mount;
        mount.virtualRoot = "/assets/";
        mount.physicalRoot = tempDir->Path();
        auto mountResult = vfs.Mount(mount);
        EXPECT_TRUE(mountResult.IsOk());
    }

    duct::resource::ResourceRegistry resources(vfs);

    // Load MeshResource via registered path
    for (const auto& entry : manifest.assets) {
        auto pathResult = assetRegistry.GetPath(entry.assetId);
        ASSERT_TRUE(pathResult.IsOk());
        std::string_view vfsPath = std::move(pathResult).Unwrap();

        if (entry.kind == duct::resource::ManifestAssetKind::Mesh) {
            auto loadResult = resources.Load<duct::resource::MeshResource>(vfsPath);
            ASSERT_TRUE(loadResult.IsOk());
            auto handle = std::move(loadResult).Unwrap();
            auto getResult = resources.Get<duct::resource::MeshResource>(handle);
            ASSERT_TRUE(getResult.IsOk());
            auto& mesh = std::move(getResult).Unwrap().get();
            EXPECT_TRUE(mesh.GetVertexCount() > 0);
            EXPECT_TRUE(mesh.GetIndexCount() > 0);
        } else if (entry.kind == duct::resource::ManifestAssetKind::BaseColorTexture) {
            auto loadResult = resources.Load<duct::resource::TextureResource>(vfsPath);
            ASSERT_TRUE(loadResult.IsOk());
            auto handle = std::move(loadResult).Unwrap();
            auto getResult = resources.Get<duct::resource::TextureResource>(handle);
            ASSERT_TRUE(getResult.IsOk());
            auto& tex = std::move(getResult).Unwrap().get();
            EXPECT_TRUE(tex.GetWidth() > 0);
            EXPECT_TRUE(tex.GetHeight() > 0);
        } else if (entry.kind == duct::resource::ManifestAssetKind::Material) {
            auto loadResult = resources.Load<duct::resource::MaterialResource>(vfsPath);
            ASSERT_TRUE(loadResult.IsOk());
            auto handle = std::move(loadResult).Unwrap();
            auto getResult = resources.Get<duct::resource::MaterialResource>(handle);
            EXPECT_TRUE(getResult.IsOk());
        }
    }
}

// I11: No-texture material -> no dependency, null texture AssetId

static void TestI11_NoTextureMaterialNoDependency() {
    auto tempDir = CreateTempDir();
    ASSERT_TRUE(tempDir.has_value());
    auto glbPath = tempDir->Path() / "test.glb";
    auto meshPath = tempDir->Path() / "test.ductmesh";

    WriteMinimalGlbNoTexture(glbPath, {0.5f, 0.5f, 0.5f, 1.0f});

    const int exitCode = RunImporter(glbPath, meshPath);
    EXPECT_TRUE(exitCode == 0);

    // Parse manifest
    auto manifestPath = ManifestPathForMesh(meshPath);
    auto manifestBytes = ReadBinaryFile(manifestPath);
    auto parseResult = duct::asset_manifest_io::ParseManifestFromJson(manifestBytes);
    ASSERT_TRUE(parseResult.IsOk());
    auto manifest = std::move(parseResult).Unwrap();

    // Should have mesh + material(s), no texture entry
    bool hasMesh = false, hasMaterial = false, hasTexture = false;
    for (const auto& entry : manifest.assets) {
        if (entry.kind == duct::resource::ManifestAssetKind::Mesh) {
            hasMesh = true;
        } else if (entry.kind == duct::resource::ManifestAssetKind::Material) {
            hasMaterial = true;
            EXPECT_TRUE(
                entry.typeName ==
                duct::resource::ResourceTraits<duct::resource::MaterialResource>::GetTypeName());
        } else if (entry.kind == duct::resource::ManifestAssetKind::BaseColorTexture) {
            hasTexture = true;
        }
    }
    EXPECT_TRUE(hasMesh);
    EXPECT_TRUE(hasMaterial);
    EXPECT_TRUE(!hasTexture);

    // Dependencies should be empty
    EXPECT_TRUE(manifest.dependencies.empty());

    // The material sidecar should have a null albedo AssetId
    auto matPath = RequireSidecarOutputPath(meshPath, 0, "material");
    auto matBytes = ReadBinaryFile(matPath);
    auto loadResult =
        duct::resource::ResourceTraits<duct::resource::MaterialResource>::LoadFromBytes(matBytes);
    ASSERT_TRUE(loadResult.IsOk());
    auto material = std::move(loadResult).Unwrap();
    EXPECT_TRUE(material.GetBaseColorMap().IsNull());
    EXPECT_TRUE(material.GetBaseColorMap().assetId.IsNull());
}

// Reimport publishes a new manifest and preserves previous files.

static void TestForcePublishesAnotherManifest() {
    auto tempDir = CreateTempDir();
    ASSERT_TRUE(tempDir.has_value());
    auto bmpPath = tempDir->Path() / "tex.bmp";
    auto glbPath = tempDir->Path() / "test.glb";
    auto meshPath = tempDir->Path() / "test.ductmesh";

    WriteMinimalBmp(bmpPath, 2, 2, 200, 100, 50);
    WriteMinimalGlbWithTexture(glbPath, "tex.bmp", {0.8f, 0.2f, 0.1f, 1.0f});

    // Run importer once to produce initial outputs
    {
        const int exitCode = RunImporter(glbPath, meshPath);
        EXPECT_TRUE(exitCode == 0);
    }

    auto manifestPath = ManifestPathForMesh(meshPath);
    EXPECT_TRUE(std::filesystem::exists(manifestPath));


    // Pre-create all output files with junk content
    {
        std::ofstream f(meshPath);
        f << "junk_mesh";
    }
    {
        auto texPath = RequireSidecarOutputPath(meshPath, 0, "albedo_texture");
        std::ofstream f(texPath);
        f << "junk_tex";
    }
    {
        auto matPath = RequireSidecarOutputPath(meshPath, 0, "material");
        std::ofstream f(matPath);
        f << "junk_mat";
    }
    {
        std::ofstream f(manifestPath);
        f << "junk_manifest";
    }

    // Run importer with --force
    const int exitCode = RunImporterForce(glbPath, meshPath);
    EXPECT_TRUE(exitCode == 0);

    const auto retained = ReadBinaryFile(manifestPath);
    EXPECT_EQ(std::string(reinterpret_cast<const char*>(retained.data()), retained.size()), "junk_manifest");
    auto database = duct::asset_database::LoadOrCreateDatabase(tempDir->Path());
    ASSERT_TRUE(database.IsOk());
    const auto previousPath = meshPath;
    for (const auto& entry : database.Unwrap().GetEntries())
        if (entry.kind == duct::resource::ManifestAssetKind::Mesh)
            meshPath = tempDir->Path() / entry.latestOutputPath;
    ASSERT_NE(previousPath, meshPath);
    manifestPath = ManifestPathForMesh(meshPath);
    auto newManifestBytes = ReadBinaryFile(manifestPath);
    auto parseResult = duct::asset_manifest_io::ParseManifestFromJson(newManifestBytes);
    ASSERT_TRUE(parseResult.IsOk());
    auto manifest = std::move(parseResult).Unwrap();

    // Version should be correct and assets present
    EXPECT_TRUE(manifest.manifestVersion == 3);
    EXPECT_TRUE(manifest.assets.size() >= 3);

    // All sidecars should also be valid
    {
        auto bytes = ReadBinaryFile(meshPath);
        auto result =
            duct::resource::ResourceTraits<duct::resource::MeshResource>::LoadFromBytes(bytes);
        EXPECT_TRUE(result.IsOk());
    }
    {
        auto texPath = RequireSidecarOutputPath(meshPath, 0, "albedo_texture");
        auto bytes = ReadBinaryFile(texPath);
        auto result =
            duct::resource::ResourceTraits<duct::resource::TextureResource>::LoadFromBytes(bytes);
        EXPECT_TRUE(result.IsOk());
    }
    {
        auto matPath = RequireSidecarOutputPath(meshPath, 0, "material");
        auto bytes = ReadBinaryFile(matPath);
        auto result =
            duct::resource::ResourceTraits<duct::resource::MaterialResource>::LoadFromBytes(bytes);
        EXPECT_TRUE(result.IsOk());
    }
}

// I13: Existing manifest rejected without --force

static void TestI13_ExistingManifestRejectedWithoutForce() {
    auto tempDir = CreateTempDir();
    ASSERT_TRUE(tempDir.has_value());
    auto bmpPath = tempDir->Path() / "tex.bmp";
    auto glbPath = tempDir->Path() / "test.glb";
    auto meshPath = tempDir->Path() / "output.ductmesh";

    WriteMinimalBmp(bmpPath, 2, 2, 200, 100, 50);
    WriteMinimalGlbWithTexture(glbPath, "tex.bmp", {0.8f, 0.2f, 0.1f, 1.0f});

    // Pre-create manifest with junk content
    auto manifestPath = ManifestPathForMesh(meshPath);
    {
        std::ofstream f(manifestPath);
        f << "existing_junk_manifest";
    }

    const int exitCode = RunImporter(glbPath, meshPath);
    EXPECT_TRUE(exitCode != 0);

    // Manifest should still contain junk (not overwritten)
    {
        std::ifstream existing(manifestPath);
        std::string content;
        existing >> content;
        EXPECT_TRUE(content == "existing_junk_manifest");
    }

    // No output files should exist
    EXPECT_TRUE(!std::filesystem::exists(meshPath));
    auto texPath = RequireSidecarOutputPath(meshPath, 0, "albedo_texture");
    auto matPath = RequireSidecarOutputPath(meshPath, 0, "material");
    EXPECT_TRUE(!std::filesystem::exists(texPath));
    EXPECT_TRUE(!std::filesystem::exists(matPath));

    // No .tmp files left behind
    auto tempMeshPath = meshPath;
    tempMeshPath += ".tmp";
    auto tempManifestPath = manifestPath;
    tempManifestPath += ".tmp";
    EXPECT_TRUE(!std::filesystem::exists(tempMeshPath));
    EXPECT_TRUE(!std::filesystem::exists(tempManifestPath));
}

// I14: Empty dependencies when no materials

static void TestI14_EmptyDependenciesWhenNoMaterials() {
    auto tempDir = CreateTempDir();
    ASSERT_TRUE(tempDir.has_value());
    auto glbPath = tempDir->Path() / "test.glb";
    auto meshPath = tempDir->Path() / "test.ductmesh";

    // Minimal .glb with triangle mesh, no materials at all
    {
        std::string json;
        json += R"({"asset":{"version":"2.0"},"scene":0,"scenes":[{"nodes":[0]}],)";
        json += R"("nodes":[{"mesh":0}],"meshes":[{"primitives":[{"attributes":)";
        json += R"({"POSITION":0},"indices":1}]}],)";
        json += R"("accessors":)";
        json += R"([{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3"},)";
        json += R"({"bufferView":1,"componentType":5123,"count":3,"type":"SCALAR"}],)";
        json += R"("bufferViews":[{"buffer":0,"byteOffset":0,"byteLength":36},)";
        json += R"({"buffer":0,"byteOffset":36,"byteLength":12}],)";
        json += R"("buffers":[{"byteLength":48}]})";
        WriteGlb(glbPath, json, MakeTriangleBin());
    }

    const int exitCode = RunImporter(glbPath, meshPath);
    EXPECT_TRUE(exitCode == 0);

    // Parse manifest
    auto manifestPath = ManifestPathForMesh(meshPath);
    EXPECT_TRUE(std::filesystem::exists(manifestPath));

    auto manifestBytes = ReadBinaryFile(manifestPath);
    auto parseResult = duct::asset_manifest_io::ParseManifestFromJson(manifestBytes);
    ASSERT_TRUE(parseResult.IsOk());
    auto manifest = std::move(parseResult).Unwrap();

    // Must have a mesh entry; no texture entries
    bool hasMesh = false;
    bool hasTexture = false;
    for (const auto& entry : manifest.assets) {
        if (entry.kind == duct::resource::ManifestAssetKind::Mesh) {
            hasMesh = true;
        } else if (entry.kind == duct::resource::ManifestAssetKind::BaseColorTexture) {
            hasTexture = true;
        }
    }
    EXPECT_TRUE(hasMesh);
    EXPECT_TRUE(!hasTexture);

    // Dependencies should be empty (no textures to depend on)
    EXPECT_TRUE(manifest.dependencies.empty());
}

// The package profile tracks external input changes while preserving stable AssetIds.

static void TestPackageArtifactsChangeWhenTextureSourceChanges() {
    auto tempDir = CreateTempDir();
    ASSERT_TRUE(tempDir.has_value());
    auto bmpPath = tempDir->Path() / "tex.bmp";
    auto glbPath = tempDir->Path() / "test.glb";
    auto meshPath = tempDir->Path() / "test.ductmesh";

    WriteMinimalBmp(bmpPath, 2, 2, 200, 100, 50);
    WriteMinimalGlbWithTexture(glbPath, "tex.bmp", {0.8f, 0.2f, 0.1f, 1.0f});

    const int firstExitCode = RunImporter(glbPath, meshPath);
    EXPECT_TRUE(firstExitCode == 0);

    auto firstManifestBytes = ReadBinaryFile(ManifestPathForMesh(meshPath));
    auto firstParseResult = duct::asset_manifest_io::ParseManifestFromJson(firstManifestBytes);
    ASSERT_TRUE(firstParseResult.IsOk());
    auto firstManifest = std::move(firstParseResult).Unwrap();

    duct::core::AssetId firstTextureAssetId{};
    duct::core::ArtifactId firstTextureArtifactId{};
    duct::core::ArtifactId firstMeshArtifactId{};
    duct::core::ArtifactId firstMaterialArtifactId{};
    for (const auto& entry : firstManifest.assets) {
        if (entry.kind == duct::resource::ManifestAssetKind::BaseColorTexture && entry.slot == 0) {
            firstTextureAssetId = entry.assetId;
            firstTextureArtifactId = entry.artifactId;
        } else if (entry.kind == duct::resource::ManifestAssetKind::Mesh && entry.slot == 0) {
            firstMeshArtifactId = entry.artifactId;
        } else if (entry.kind == duct::resource::ManifestAssetKind::Material && entry.slot == 0) {
            firstMaterialArtifactId = entry.artifactId;
        }
    }
    EXPECT_TRUE(!firstTextureAssetId.IsNull());
    EXPECT_TRUE(!firstTextureArtifactId.IsNull());
    EXPECT_TRUE(!firstMeshArtifactId.IsNull());
    EXPECT_TRUE(!firstMaterialArtifactId.IsNull());

    WriteMinimalBmp(bmpPath, 2, 2, 20, 220, 80);
    const int secondExitCode = RunImporterForce(glbPath, meshPath);
    EXPECT_TRUE(secondExitCode == 0);

    auto database = duct::asset_database::LoadOrCreateDatabase(tempDir->Path());
    ASSERT_TRUE(database.IsOk());
    for (const auto& entry : database.Unwrap().GetEntries())
        if (entry.kind == duct::resource::ManifestAssetKind::Mesh)
            meshPath = tempDir->Path() / entry.latestOutputPath;
    auto secondManifestBytes = ReadBinaryFile(ManifestPathForMesh(meshPath));
    auto secondParseResult = duct::asset_manifest_io::ParseManifestFromJson(secondManifestBytes);
    ASSERT_TRUE(secondParseResult.IsOk());
    auto secondManifest = std::move(secondParseResult).Unwrap();

    duct::core::AssetId secondTextureAssetId{};
    duct::core::ArtifactId secondTextureArtifactId{};
    duct::core::ArtifactId secondMeshArtifactId{};
    duct::core::ArtifactId secondMaterialArtifactId{};
    for (const auto& entry : secondManifest.assets) {
        if (entry.kind == duct::resource::ManifestAssetKind::BaseColorTexture && entry.slot == 0) {
            secondTextureAssetId = entry.assetId;
            secondTextureArtifactId = entry.artifactId;
        } else if (entry.kind == duct::resource::ManifestAssetKind::Mesh && entry.slot == 0) {
            secondMeshArtifactId = entry.artifactId;
        } else if (entry.kind == duct::resource::ManifestAssetKind::Material && entry.slot == 0) {
            secondMaterialArtifactId = entry.artifactId;
        }
    }

    EXPECT_TRUE(secondTextureAssetId == firstTextureAssetId);
    EXPECT_TRUE(secondTextureArtifactId != firstTextureArtifactId);
    EXPECT_TRUE(secondMeshArtifactId != firstMeshArtifactId);
    EXPECT_TRUE(secondMaterialArtifactId != firstMaterialArtifactId);
}

static void TestI16_FourTextureRolesAppearInManifest() {
    auto tempDir = CreateTempDir();
    ASSERT_TRUE(tempDir.has_value());
    auto root = tempDir->Path();
    auto glbPath = root / "test.glb";
    auto meshPath = root / "test.ductmesh";

    WriteMinimalBmp(root / "albedo.bmp", 2, 2, 100, 200, 50);
    WriteMinimalBmp(root / "normal.bmp", 2, 2, 128, 128, 255);
    WriteMinimalBmp(root / "metallic_roughness.bmp", 2, 2, 30, 180, 220);
    WriteMinimalBmp(root / "emissive.bmp", 2, 2, 240, 40, 20);
    WriteMinimalGlbWithFourTextureRoles(glbPath);

    const int exitCode = RunImporter(glbPath, meshPath);
    EXPECT_TRUE(exitCode == 0);

    auto manifestBytes = ReadBinaryFile(ManifestPathForMesh(meshPath));
    auto parseResult = duct::asset_manifest_io::ParseManifestFromJson(manifestBytes);
    ASSERT_TRUE(parseResult.IsOk());
    auto manifest = std::move(parseResult).Unwrap();

    struct RoleCase {
        duct::resource::ManifestAssetKind kind = duct::resource::ManifestAssetKind::Unknown;
        duct::resource::ManifestDependencyUsage usage =
            duct::resource::ManifestDependencyUsage::Unknown;
        const char* path = "";
    };
    const std::array roles{
        RoleCase{duct::resource::ManifestAssetKind::BaseColorTexture,
                 duct::resource::ManifestDependencyUsage::BaseColor, "test_0_albedo.ducttex"},
        RoleCase{duct::resource::ManifestAssetKind::NormalTexture,
                 duct::resource::ManifestDependencyUsage::Normal, "test_0_normal.ducttex"},
        RoleCase{duct::resource::ManifestAssetKind::MetallicRoughnessTexture,
                 duct::resource::ManifestDependencyUsage::MetallicRoughness,
                 "test_0_metallic_roughness.ducttex"},
        RoleCase{duct::resource::ManifestAssetKind::EmissiveTexture,
                 duct::resource::ManifestDependencyUsage::Emissive, "test_0_emissive.ducttex"},
    };

    duct::core::AssetId materialId{};
    for (const auto& entry : manifest.assets) {
        if (entry.kind == duct::resource::ManifestAssetKind::Material && entry.slot == 0) {
            materialId = entry.assetId;
            break;
        }
    }
    ASSERT_TRUE(!materialId.IsNull());

    for (const auto& role : roles) {
        duct::core::AssetId textureId{};
        for (const auto& entry : manifest.assets) {
            if (entry.kind == role.kind && entry.slot == 0) {
                textureId = entry.assetId;
                EXPECT_TRUE(entry.path == role.path);
                break;
            }
        }
        ASSERT_TRUE(!textureId.IsNull());

        bool foundDependency = false;
        for (const auto& dependency : manifest.dependencies) {
            if (dependency.fromAssetId == materialId && dependency.toAssetId == textureId) {
                EXPECT_TRUE(dependency.usage == role.usage);
                foundDependency = true;
                break;
            }
        }
        EXPECT_TRUE(foundDependency);
    }
}

} // namespace

TEST(ImporterManifestIntegration, RunsAllCases) {
    const std::string importerExe = ReadImporterExeEnv();
    ASSERT_FALSE(importerExe.empty()) << "DUCT_TEST_IMPORTER_EXE must point to duct_asset_importer";
    gImporterExe = importerExe;
    ASSERT_TRUE(std::filesystem::exists(gImporterExe)) << gImporterExe.string();

    TestI1_ImporterProducesManifest();
    TestI2_ManifestParsesSuccessfully();
    TestI3_ManifestContainsCorrectEntries();
    TestI4_MeshAssetIdMatchesDatabase();
    TestI5_TextureAssetIdMatchesDatabase();
    TestI6_MaterialAssetIdMatchesDatabase();
    TestI7_AllPathsAreManifestRelative();
    TestI8_DependencyLinksMaterialToTexture();
    TestI9_ManifestDepMatchesMaterialSidecar();
    TestI10_FullChainManifestRegisterLoad();
    TestI11_NoTextureMaterialNoDependency();
    TestForcePublishesAnotherManifest();
    TestI13_ExistingManifestRejectedWithoutForce();
    TestI14_EmptyDependenciesWhenNoMaterials();
    TestPackageArtifactsChangeWhenTextureSourceChanges();
    TestI16_FourTextureRolesAppearInManifest();
}
