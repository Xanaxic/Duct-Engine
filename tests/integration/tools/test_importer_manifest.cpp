#include "engine/core/identity/asset_id.h"
#include "engine/core/identity/artifact_id.h"
#include "engine/core/io/vfs.h"
#include "engine/resource/asset_manifest.h"
#include "engine/resource/asset_registry.h"
#include "engine/resource/resource_registry.h"
#include "engine/resource/resource_traits.h"
#include "engine/resource/resource_types/material_resource.h"
#include "engine/resource/resource_types/mesh_resource.h"
#include "engine/resource/resource_types/texture_resource.h"
#include "tools/asset_database/asset_database.h"
#include "tools/asset_importer/material_asset_output.h"
#include "tools/asset_manifest_io/asset_manifest_json.h"
#include "tests/shared/temp_dir.h"

#include <array>
#include <cassert>
#include <cstdint>
#include <cstdio>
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

auto CreateTempDir() -> duct::tests::TempDir {
    auto result = duct::tests::TempDir::Create("mfest");
    assert(result.IsOk());
    return std::move(result).Unwrap();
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
    const auto assetDatabasePath = output.parent_path() / "project.ductassets";
    return RunImporter(std::vector<std::string>{"--input", input.string(), "--output",
                                                output.string(), "--asset-db",
                                                assetDatabasePath.string()});
}

auto RunImporterForce(const std::filesystem::path& input, const std::filesystem::path& output)
    -> int {
    const auto assetDatabasePath = output.parent_path() / "project.ductassets";
    return RunImporter(std::vector<std::string>{"--input", input.string(), "--output",
                                                output.string(), "--asset-db",
                                                assetDatabasePath.string(), "--force"});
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
    assert(f);
    f.write(reinterpret_cast<const char*>(bmp.data()), static_cast<std::streamsize>(bmp.size()));
    assert(f.good());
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
    assert(f);
    f.write(reinterpret_cast<const char*>(glb.data()), static_cast<std::streamsize>(glb.size()));
    assert(f.good());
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
    return meshPath.parent_path() / "project.ductassets";
}

auto LoadAssetDatabaseForMesh(const std::filesystem::path& meshPath)
    -> duct::asset_database::AssetDatabase {
    auto bytes = ReadBinaryFile(AssetDatabasePathForMesh(meshPath));
    auto parseResult = duct::asset_database::ParseAssetDatabaseFromJson(bytes);
    assert(parseResult.IsOk());
    return std::move(parseResult).Unwrap();
}

// I1: Importer produces .ductmanifest alongside other outputs

static void TestI1_ImporterProducesManifest() {
    auto tempDir = CreateTempDir();
    auto bmpPath = tempDir.Path() / "tex.bmp";
    auto glbPath = tempDir.Path() / "test.glb";
    auto meshPath = tempDir.Path() / "test.ductmesh";

    WriteMinimalBmp(bmpPath, 2, 2, 200, 100, 50);
    WriteMinimalGlbWithTexture(glbPath, "tex.bmp", {0.8f, 0.2f, 0.1f, 1.0f});

    const int exitCode = RunImporter(glbPath, meshPath);
    assert(exitCode == 0);

    // All four output files must exist.
    assert(std::filesystem::exists(meshPath));
    auto texPath = duct::asset_importer::MakeSidecarOutputPath(meshPath, 0, "texture");
    auto matPath = duct::asset_importer::MakeSidecarOutputPath(meshPath, 0, "material");
    auto manifestPath = ManifestPathForMesh(meshPath);
    assert(std::filesystem::exists(texPath));
    assert(std::filesystem::exists(matPath));
    assert(std::filesystem::exists(manifestPath));

    // Manifest should be non-empty.
    auto manifestBytes = ReadBinaryFile(manifestPath);
    assert(!manifestBytes.empty());

}

// I2: Manifest parses successfully via ParseManifestFromJson

static void TestI2_ManifestParsesSuccessfully() {
    auto tempDir = CreateTempDir();
    auto bmpPath = tempDir.Path() / "tex.bmp";
    auto glbPath = tempDir.Path() / "test.glb";
    auto meshPath = tempDir.Path() / "test.ductmesh";

    WriteMinimalBmp(bmpPath, 2, 2, 200, 100, 50);
    WriteMinimalGlbWithTexture(glbPath, "tex.bmp", {0.8f, 0.2f, 0.1f, 1.0f});

    const int exitCode = RunImporter(glbPath, meshPath);
    assert(exitCode == 0);

    auto manifestPath = ManifestPathForMesh(meshPath);
    auto manifestBytes = ReadBinaryFile(manifestPath);
    auto parseResult = duct::asset_manifest_io::ParseManifestFromJson(manifestBytes);
    assert(parseResult.IsOk());

    auto manifest = std::move(parseResult).Unwrap();
    assert(manifest.manifestVersion == 3);

}

// I3: Manifest contains expected assets with correct kinds

static void TestI3_ManifestContainsCorrectEntries() {
    auto tempDir = CreateTempDir();
    auto bmpPath = tempDir.Path() / "tex.bmp";
    auto glbPath = tempDir.Path() / "test.glb";
    auto meshPath = tempDir.Path() / "test.ductmesh";

    WriteMinimalBmp(bmpPath, 2, 2, 200, 100, 50);
    WriteMinimalGlbWithTexture(glbPath, "tex.bmp", {0.8f, 0.2f, 0.1f, 1.0f});

    const int exitCode = RunImporter(glbPath, meshPath);
    assert(exitCode == 0);

    auto manifestPath = ManifestPathForMesh(meshPath);
    auto manifestBytes = ReadBinaryFile(manifestPath);
    auto parseResult = duct::asset_manifest_io::ParseManifestFromJson(manifestBytes);
    assert(parseResult.IsOk());
    auto manifest = std::move(parseResult).Unwrap();

    // Must have at least mesh, texture, and one material.
    assert(manifest.assets.size() >= 3);

    bool hasMesh = false, hasTexture = false, hasMaterialSlot0 = false;
    for (const auto& entry : manifest.assets) {
        assert(!entry.assetId.IsNull());
        assert(!entry.artifactId.IsNull());
        assert(!entry.typeName.empty());
        assert(!entry.path.empty());
        if (entry.kind == duct::resource::ManifestAssetKind::Mesh) {
            hasMesh = true;
            assert(entry.slot == 0);
            assert(entry.typeName ==
                   duct::resource::ResourceTraits<duct::resource::MeshResource>::GetTypeName());
        } else if (entry.kind == duct::resource::ManifestAssetKind::AlbedoTexture) {
            hasTexture = true;
            assert(entry.slot == 0);
            assert(entry.typeName ==
                   duct::resource::ResourceTraits<duct::resource::TextureResource>::GetTypeName());
        } else if (entry.kind == duct::resource::ManifestAssetKind::Material) {
            assert(entry.typeName ==
                   duct::resource::ResourceTraits<duct::resource::MaterialResource>::GetTypeName());
            if (entry.slot == 0) {
                hasMaterialSlot0 = true;
            }
        }
    }
    assert(hasMesh);
    assert(hasTexture);
    assert(hasMaterialSlot0);

}

// I4: Mesh AssetId comes from the project asset database

static void TestI4_MeshAssetIdMatchesDatabase() {
    auto tempDir = CreateTempDir();
    auto bmpPath = tempDir.Path() / "tex.bmp";
    auto glbPath = tempDir.Path() / "test.glb";
    auto meshPath = tempDir.Path() / "test.ductmesh";

    WriteMinimalBmp(bmpPath, 2, 2, 200, 100, 50);
    WriteMinimalGlbWithTexture(glbPath, "tex.bmp", {0.8f, 0.2f, 0.1f, 1.0f});

    const int exitCode = RunImporter(glbPath, meshPath);
    assert(exitCode == 0);

    auto manifestPath = ManifestPathForMesh(meshPath);
    auto manifestBytes = ReadBinaryFile(manifestPath);
    auto parseResult = duct::asset_manifest_io::ParseManifestFromJson(manifestBytes);
    assert(parseResult.IsOk());
    auto manifest = std::move(parseResult).Unwrap();

    const duct::resource::ManifestEntry* meshEntry = nullptr;
    for (const auto& entry : manifest.assets) {
        if (entry.kind == duct::resource::ManifestAssetKind::Mesh) {
            meshEntry = &entry;
            break;
        }
    }
    assert(meshEntry != nullptr);
    assert(meshEntry->slot == 0);

    auto database = LoadAssetDatabaseForMesh(meshPath);
    bool foundDatabaseEntry = false;
    for (const auto& entry : database.GetEntries()) {
        if (entry.kind == duct::resource::ManifestAssetKind::Mesh && entry.slot == 0) {
            foundDatabaseEntry = true;
            assert(entry.assetId == meshEntry->assetId);
        }
    }
    assert(foundDatabaseEntry);

}

// I5: Texture AssetId comes from the project asset database

static void TestI5_TextureAssetIdMatchesDatabase() {
    auto tempDir = CreateTempDir();
    auto bmpPath = tempDir.Path() / "tex.bmp";
    auto glbPath = tempDir.Path() / "test.glb";
    auto meshPath = tempDir.Path() / "test.ductmesh";

    WriteMinimalBmp(bmpPath, 2, 2, 200, 100, 50);
    WriteMinimalGlbWithTexture(glbPath, "tex.bmp", {0.8f, 0.2f, 0.1f, 1.0f});

    const int exitCode = RunImporter(glbPath, meshPath);
    assert(exitCode == 0);

    auto manifestPath = ManifestPathForMesh(meshPath);
    auto manifestBytes = ReadBinaryFile(manifestPath);
    auto parseResult = duct::asset_manifest_io::ParseManifestFromJson(manifestBytes);
    assert(parseResult.IsOk());
    auto manifest = std::move(parseResult).Unwrap();

    const duct::resource::ManifestEntry* texEntry = nullptr;
    for (const auto& entry : manifest.assets) {
        if (entry.kind == duct::resource::ManifestAssetKind::AlbedoTexture) {
            texEntry = &entry;
            break;
        }
    }
    assert(texEntry != nullptr);
    assert(texEntry->slot == 0);

    auto database = LoadAssetDatabaseForMesh(meshPath);
    bool foundDatabaseEntry = false;
    for (const auto& entry : database.GetEntries()) {
        if (entry.kind == duct::resource::ManifestAssetKind::AlbedoTexture && entry.slot == 0) {
            foundDatabaseEntry = true;
            assert(entry.assetId == texEntry->assetId);
        }
    }
    assert(foundDatabaseEntry);

}

// I6: Material AssetId comes from the project asset database

static void TestI6_MaterialAssetIdMatchesDatabase() {
    auto tempDir = CreateTempDir();
    auto bmpPath = tempDir.Path() / "tex.bmp";
    auto glbPath = tempDir.Path() / "test.glb";
    auto meshPath = tempDir.Path() / "test.ductmesh";

    WriteMinimalBmp(bmpPath, 2, 2, 200, 100, 50);
    WriteMinimalGlbWithTexture(glbPath, "tex.bmp", {0.8f, 0.2f, 0.1f, 1.0f});

    const int exitCode = RunImporter(glbPath, meshPath);
    assert(exitCode == 0);

    auto manifestPath = ManifestPathForMesh(meshPath);
    auto manifestBytes = ReadBinaryFile(manifestPath);
    auto parseResult = duct::asset_manifest_io::ParseManifestFromJson(manifestBytes);
    assert(parseResult.IsOk());
    auto manifest = std::move(parseResult).Unwrap();

    const duct::resource::ManifestEntry* matEntry = nullptr;
    for (const auto& entry : manifest.assets) {
        if (entry.kind == duct::resource::ManifestAssetKind::Material) {
            matEntry = &entry;
            break;
        }
    }
    assert(matEntry != nullptr);
    assert(matEntry->slot == 0);

    auto database = LoadAssetDatabaseForMesh(meshPath);
    bool foundDatabaseEntry = false;
    for (const auto& entry : database.GetEntries()) {
        if (entry.kind == duct::resource::ManifestAssetKind::Material && entry.slot == 0) {
            foundDatabaseEntry = true;
            assert(entry.assetId == matEntry->assetId);
        }
    }
    assert(foundDatabaseEntry);

}

// I7: All paths are manifest-relative

static void TestI7_AllPathsAreManifestRelative() {
    auto tempDir = CreateTempDir();
    auto bmpPath = tempDir.Path() / "tex.bmp";
    auto glbPath = tempDir.Path() / "test.glb";
    auto meshPath = tempDir.Path() / "test.ductmesh";

    WriteMinimalBmp(bmpPath, 2, 2, 200, 100, 50);
    WriteMinimalGlbWithTexture(glbPath, "tex.bmp", {0.8f, 0.2f, 0.1f, 1.0f});

    const int exitCode = RunImporter(glbPath, meshPath);
    assert(exitCode == 0);

    auto manifestPath = ManifestPathForMesh(meshPath);
    auto manifestBytes = ReadBinaryFile(manifestPath);
    auto parseResult = duct::asset_manifest_io::ParseManifestFromJson(manifestBytes);
    assert(parseResult.IsOk());
    auto manifest = std::move(parseResult).Unwrap();

    for (const auto& entry : manifest.assets) {
        // Must be relative (no leading /)
        assert(!entry.path.starts_with('/'));
        // Must use forward slashes only
        assert(entry.path.find('\\') == std::string::npos);
        // Must not contain ..
        assert(entry.path.find("..") == std::string::npos);
        // Must not contain empty components
        assert(entry.path.find("//") == std::string::npos);
        assert(!entry.path.ends_with('/'));
        // Must be non-empty
        assert(!entry.path.empty());
    }

}

// I8: Dependency links material to texture

static void TestI8_DependencyLinksMaterialToTexture() {
    auto tempDir = CreateTempDir();
    auto bmpPath = tempDir.Path() / "tex.bmp";
    auto glbPath = tempDir.Path() / "test.glb";
    auto meshPath = tempDir.Path() / "test.ductmesh";

    WriteMinimalBmp(bmpPath, 2, 2, 200, 100, 50);
    WriteMinimalGlbWithTexture(glbPath, "tex.bmp", {0.8f, 0.2f, 0.1f, 1.0f});

    const int exitCode = RunImporter(glbPath, meshPath);
    assert(exitCode == 0);

    auto manifestPath = ManifestPathForMesh(meshPath);
    auto manifestBytes = ReadBinaryFile(manifestPath);
    auto parseResult = duct::asset_manifest_io::ParseManifestFromJson(manifestBytes);
    assert(parseResult.IsOk());
    auto manifest = std::move(parseResult).Unwrap();

    // Find material (slot 0) and texture AssetIds from entries
    duct::core::AssetId matId{};
    duct::core::AssetId texId{};
    for (const auto& entry : manifest.assets) {
        if (entry.kind == duct::resource::ManifestAssetKind::Material && entry.slot == 0) {
            matId = entry.assetId;
        } else if (entry.kind == duct::resource::ManifestAssetKind::AlbedoTexture) {
            texId = entry.assetId;
        }
    }
    assert(!matId.IsNull());
    assert(!texId.IsNull());

    // There should be exactly 1 dependency from material (slot 0) to texture
    assert(manifest.dependencies.size() >= 1);
    // Find the dependency that links slot 0 material to texture
    bool foundDep = false;
    for (const auto& dep : manifest.dependencies) {
        if (dep.fromAssetId == matId && dep.toAssetId == texId) {
            assert(dep.usage == duct::resource::ManifestDependencyUsage::Albedo);
            foundDep = true;
            break;
        }
    }
    assert(foundDep);

}

// I9: Manifest dependency matches .ductmaterial albedo AssetId

static void TestI9_ManifestDepMatchesMaterialSidecar() {
    auto tempDir = CreateTempDir();
    auto bmpPath = tempDir.Path() / "tex.bmp";
    auto glbPath = tempDir.Path() / "test.glb";
    auto meshPath = tempDir.Path() / "test.ductmesh";

    WriteMinimalBmp(bmpPath, 2, 2, 200, 100, 50);
    WriteMinimalGlbWithTexture(glbPath, "tex.bmp", {0.8f, 0.2f, 0.1f, 1.0f});

    const int exitCode = RunImporter(glbPath, meshPath);
    assert(exitCode == 0);

    // Parse manifest
    auto manifestPath = ManifestPathForMesh(meshPath);
    auto manifestBytes = ReadBinaryFile(manifestPath);
    auto parseResult = duct::asset_manifest_io::ParseManifestFromJson(manifestBytes);
    assert(parseResult.IsOk());
    auto manifest = std::move(parseResult).Unwrap();

    // Load .ductmaterial
    auto matPath = duct::asset_importer::MakeSidecarOutputPath(meshPath, 0, "material");
    auto matBytes = ReadBinaryFile(matPath);
    auto loadResult =
        duct::resource::ResourceTraits<duct::resource::MaterialResource>::LoadFromBytes(matBytes);
    assert(loadResult.IsOk());
    auto material = std::move(loadResult).Unwrap();

    // Find the material entry for slot 0 in the manifest
    duct::core::AssetId matId{};
    for (const auto& entry : manifest.assets) {
        if (entry.kind == duct::resource::ManifestAssetKind::Material && entry.slot == 0) {
            matId = entry.assetId;
            break;
        }
    }
    assert(!matId.IsNull());

    // The manifest dependency from slot 0 material must have toAssetId equal
    // to material's albedo AssetId
    bool foundDep = false;
    for (const auto& dep : manifest.dependencies) {
        if (dep.fromAssetId == matId) {
            assert(dep.toAssetId == material.GetAlbedoMap().assetId);
            assert(dep.usage == duct::resource::ManifestDependencyUsage::Albedo);
            foundDep = true;
            break;
        }
    }
    assert(foundDep);

}

// I10: Full chain: manifest -> RegisterManifestAssets -> Load<T> via VFS

static void TestI10_FullChainManifestRegisterLoad() {
    auto tempDir = CreateTempDir();
    auto bmpPath = tempDir.Path() / "tex.bmp";
    auto glbPath = tempDir.Path() / "test.glb";
    auto meshPath = tempDir.Path() / "test.ductmesh";

    WriteMinimalBmp(bmpPath, 2, 2, 200, 100, 50);
    WriteMinimalGlbWithTexture(glbPath, "tex.bmp", {0.8f, 0.2f, 0.1f, 1.0f});

    const int exitCode = RunImporter(glbPath, meshPath);
    assert(exitCode == 0);

    // Parse manifest
    auto manifestPath = ManifestPathForMesh(meshPath);
    auto manifestBytes = ReadBinaryFile(manifestPath);
    auto parseResult = duct::asset_manifest_io::ParseManifestFromJson(manifestBytes);
    assert(parseResult.IsOk());
    auto manifest = std::move(parseResult).Unwrap();

    // Register assets
    duct::resource::AssetRegistry assetRegistry;
    auto regResult = duct::resource::RegisterManifestAssets(manifest, assetRegistry, "/assets");
    assert(regResult.IsOk());
    assert(std::move(regResult).Unwrap() == manifest.assets.size());

    // Set up VFS
    duct::io::VFS vfs;
    {
        duct::io::MountDesc mount;
        mount.virtualRoot = "/assets/";
        mount.physicalRoot = tempDir.Path();
        auto mountResult = vfs.Mount(mount);
        assert(mountResult.IsOk());
    }

    duct::resource::ResourceRegistry resources(vfs);

    // Load MeshResource via registered path
    for (const auto& entry : manifest.assets) {
        auto pathResult = assetRegistry.GetPath(entry.assetId);
        assert(pathResult.IsOk());
        std::string_view vfsPath = std::move(pathResult).Unwrap();

        if (entry.kind == duct::resource::ManifestAssetKind::Mesh) {
            auto loadResult = resources.Load<duct::resource::MeshResource>(vfsPath);
            assert(loadResult.IsOk());
            auto handle = std::move(loadResult).Unwrap();
            auto getResult = resources.Get<duct::resource::MeshResource>(handle);
            assert(getResult.IsOk());
            auto& mesh = std::move(getResult).Unwrap().get();
            assert(mesh.GetVertexCount() > 0);
            assert(mesh.GetIndexCount() > 0);
        } else if (entry.kind == duct::resource::ManifestAssetKind::AlbedoTexture) {
            auto loadResult = resources.Load<duct::resource::TextureResource>(vfsPath);
            assert(loadResult.IsOk());
            auto handle = std::move(loadResult).Unwrap();
            auto getResult = resources.Get<duct::resource::TextureResource>(handle);
            assert(getResult.IsOk());
            auto& tex = std::move(getResult).Unwrap().get();
            assert(tex.GetWidth() > 0);
            assert(tex.GetHeight() > 0);
        } else if (entry.kind == duct::resource::ManifestAssetKind::Material) {
            auto loadResult = resources.Load<duct::resource::MaterialResource>(vfsPath);
            assert(loadResult.IsOk());
            auto handle = std::move(loadResult).Unwrap();
            auto getResult = resources.Get<duct::resource::MaterialResource>(handle);
            assert(getResult.IsOk());
        }
    }

}

// I11: No-texture material -> no dependency, null texture AssetId

static void TestI11_NoTextureMaterialNoDependency() {
    auto tempDir = CreateTempDir();
    auto glbPath = tempDir.Path() / "test.glb";
    auto meshPath = tempDir.Path() / "test.ductmesh";

    WriteMinimalGlbNoTexture(glbPath, {0.5f, 0.5f, 0.5f, 1.0f});

    const int exitCode = RunImporter(glbPath, meshPath);
    assert(exitCode == 0);

    // Parse manifest
    auto manifestPath = ManifestPathForMesh(meshPath);
    auto manifestBytes = ReadBinaryFile(manifestPath);
    auto parseResult = duct::asset_manifest_io::ParseManifestFromJson(manifestBytes);
    assert(parseResult.IsOk());
    auto manifest = std::move(parseResult).Unwrap();

    // Should have mesh + material(s), no texture entry
    bool hasMesh = false, hasMaterial = false, hasTexture = false;
    for (const auto& entry : manifest.assets) {
        if (entry.kind == duct::resource::ManifestAssetKind::Mesh) {
            hasMesh = true;
        } else if (entry.kind == duct::resource::ManifestAssetKind::Material) {
            hasMaterial = true;
            assert(entry.typeName ==
                   duct::resource::ResourceTraits<duct::resource::MaterialResource>::GetTypeName());
        } else if (entry.kind == duct::resource::ManifestAssetKind::AlbedoTexture) {
            hasTexture = true;
        }
    }
    assert(hasMesh);
    assert(hasMaterial);
    assert(!hasTexture);

    // Dependencies should be empty
    assert(manifest.dependencies.empty());

    // The material sidecar should have a null albedo AssetId
    auto matPath = duct::asset_importer::MakeSidecarOutputPath(meshPath, 0, "material");
    auto matBytes = ReadBinaryFile(matPath);
    auto loadResult =
        duct::resource::ResourceTraits<duct::resource::MaterialResource>::LoadFromBytes(matBytes);
    assert(loadResult.IsOk());
    auto material = std::move(loadResult).Unwrap();
    assert(material.GetAlbedoMap().IsNull());
    assert(material.GetAlbedoMap().assetId.IsNull());

}

// I12: --force overwrites manifest

static void TestI12_ForceOverwritesManifest() {
    auto tempDir = CreateTempDir();
    auto bmpPath = tempDir.Path() / "tex.bmp";
    auto glbPath = tempDir.Path() / "test.glb";
    auto meshPath = tempDir.Path() / "test.ductmesh";

    WriteMinimalBmp(bmpPath, 2, 2, 200, 100, 50);
    WriteMinimalGlbWithTexture(glbPath, "tex.bmp", {0.8f, 0.2f, 0.1f, 1.0f});

    // Run importer once to produce initial outputs
    {
        const int exitCode = RunImporter(glbPath, meshPath);
        assert(exitCode == 0);
    }

    auto manifestPath = ManifestPathForMesh(meshPath);
    assert(std::filesystem::exists(manifestPath));

    // Read original manifest bytes
    auto originalBytes = ReadBinaryFile(manifestPath);

    // Pre-create all output files with junk content
    {
        std::ofstream f(meshPath);
        f << "junk_mesh";
    }
    {
        auto texPath = duct::asset_importer::MakeSidecarOutputPath(meshPath, 0, "texture");
        std::ofstream f(texPath);
        f << "junk_tex";
    }
    {
        auto matPath = duct::asset_importer::MakeSidecarOutputPath(meshPath, 0, "material");
        std::ofstream f(matPath);
        f << "junk_mat";
    }
    {
        std::ofstream f(manifestPath);
        f << "junk_manifest";
    }

    // Run importer with --force
    const int exitCode = RunImporterForce(glbPath, meshPath);
    assert(exitCode == 0);

    // Manifest should now be valid JSON (not junk)
    auto newManifestBytes = ReadBinaryFile(manifestPath);
    auto parseResult = duct::asset_manifest_io::ParseManifestFromJson(newManifestBytes);
    assert(parseResult.IsOk());
    auto manifest = std::move(parseResult).Unwrap();

    // Version should be correct and assets present
    assert(manifest.manifestVersion == 3);
    assert(manifest.assets.size() >= 3);

    // All sidecars should also be valid
    {
        auto bytes = ReadBinaryFile(meshPath);
        auto result =
            duct::resource::ResourceTraits<duct::resource::MeshResource>::LoadFromBytes(bytes);
        assert(result.IsOk());
    }
    {
        auto texPath = duct::asset_importer::MakeSidecarOutputPath(meshPath, 0, "texture");
        auto bytes = ReadBinaryFile(texPath);
        auto result =
            duct::resource::ResourceTraits<duct::resource::TextureResource>::LoadFromBytes(bytes);
        assert(result.IsOk());
    }
    {
        auto matPath = duct::asset_importer::MakeSidecarOutputPath(meshPath, 0, "material");
        auto bytes = ReadBinaryFile(matPath);
        auto result =
            duct::resource::ResourceTraits<duct::resource::MaterialResource>::LoadFromBytes(bytes);
        assert(result.IsOk());
    }

}

// I13: Existing manifest rejected without --force

static void TestI13_ExistingManifestRejectedWithoutForce() {
    auto tempDir = CreateTempDir();
    auto bmpPath = tempDir.Path() / "tex.bmp";
    auto glbPath = tempDir.Path() / "test.glb";
    auto meshPath = tempDir.Path() / "output.ductmesh";

    WriteMinimalBmp(bmpPath, 2, 2, 200, 100, 50);
    WriteMinimalGlbWithTexture(glbPath, "tex.bmp", {0.8f, 0.2f, 0.1f, 1.0f});

    // Pre-create manifest with junk content
    auto manifestPath = ManifestPathForMesh(meshPath);
    {
        std::ofstream f(manifestPath);
        f << "existing_junk_manifest";
    }

    const int exitCode = RunImporter(glbPath, meshPath);
    assert(exitCode != 0);

    // Manifest should still contain junk (not overwritten)
    {
        std::ifstream existing(manifestPath);
        std::string content;
        existing >> content;
        assert(content == "existing_junk_manifest");
    }

    // No output files should exist
    assert(!std::filesystem::exists(meshPath));
    auto texPath = duct::asset_importer::MakeSidecarOutputPath(meshPath, 0, "texture");
    auto matPath = duct::asset_importer::MakeSidecarOutputPath(meshPath, 0, "material");
    assert(!std::filesystem::exists(texPath));
    assert(!std::filesystem::exists(matPath));

    // No .tmp files left behind
    auto tempMeshPath = meshPath;
    tempMeshPath += ".tmp";
    auto tempManifestPath = manifestPath;
    tempManifestPath += ".tmp";
    assert(!std::filesystem::exists(tempMeshPath));
    assert(!std::filesystem::exists(tempManifestPath));

}

// I14: Empty dependencies when no materials

static void TestI14_EmptyDependenciesWhenNoMaterials() {
    auto tempDir = CreateTempDir();
    auto glbPath = tempDir.Path() / "test.glb";
    auto meshPath = tempDir.Path() / "test.ductmesh";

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
    assert(exitCode == 0);

    // Parse manifest
    auto manifestPath = ManifestPathForMesh(meshPath);
    assert(std::filesystem::exists(manifestPath));

    auto manifestBytes = ReadBinaryFile(manifestPath);
    auto parseResult = duct::asset_manifest_io::ParseManifestFromJson(manifestBytes);
    assert(parseResult.IsOk());
    auto manifest = std::move(parseResult).Unwrap();

    // Must have a mesh entry; no texture entries
    bool hasMesh = false;
    bool hasTexture = false;
    for (const auto& entry : manifest.assets) {
        if (entry.kind == duct::resource::ManifestAssetKind::Mesh) {
            hasMesh = true;
        } else if (entry.kind == duct::resource::ManifestAssetKind::AlbedoTexture) {
            hasTexture = true;
        }
    }
    assert(hasMesh);
    assert(!hasTexture);

    // Dependencies should be empty (no textures to depend on)
    assert(manifest.dependencies.empty());

}

// I15: External texture bytes affect only the texture ArtifactId, not stable AssetIds.

static void TestI15_TextureArtifactChangesWhenTextureSourceChanges() {
    auto tempDir = CreateTempDir();
    auto bmpPath = tempDir.Path() / "tex.bmp";
    auto glbPath = tempDir.Path() / "test.glb";
    auto meshPath = tempDir.Path() / "test.ductmesh";

    WriteMinimalBmp(bmpPath, 2, 2, 200, 100, 50);
    WriteMinimalGlbWithTexture(glbPath, "tex.bmp", {0.8f, 0.2f, 0.1f, 1.0f});

    const int firstExitCode = RunImporter(glbPath, meshPath);
    assert(firstExitCode == 0);

    auto firstManifestBytes = ReadBinaryFile(ManifestPathForMesh(meshPath));
    auto firstParseResult = duct::asset_manifest_io::ParseManifestFromJson(firstManifestBytes);
    assert(firstParseResult.IsOk());
    auto firstManifest = std::move(firstParseResult).Unwrap();

    duct::core::AssetId firstTextureAssetId{};
    duct::core::ArtifactId firstTextureArtifactId{};
    duct::core::ArtifactId firstMeshArtifactId{};
    duct::core::ArtifactId firstMaterialArtifactId{};
    for (const auto& entry : firstManifest.assets) {
        if (entry.kind == duct::resource::ManifestAssetKind::AlbedoTexture && entry.slot == 0) {
            firstTextureAssetId = entry.assetId;
            firstTextureArtifactId = entry.artifactId;
        } else if (entry.kind == duct::resource::ManifestAssetKind::Mesh && entry.slot == 0) {
            firstMeshArtifactId = entry.artifactId;
        } else if (entry.kind == duct::resource::ManifestAssetKind::Material && entry.slot == 0) {
            firstMaterialArtifactId = entry.artifactId;
        }
    }
    assert(!firstTextureAssetId.IsNull());
    assert(!firstTextureArtifactId.IsNull());
    assert(!firstMeshArtifactId.IsNull());
    assert(!firstMaterialArtifactId.IsNull());

    WriteMinimalBmp(bmpPath, 2, 2, 20, 220, 80);
    const int secondExitCode = RunImporterForce(glbPath, meshPath);
    assert(secondExitCode == 0);

    auto secondManifestBytes = ReadBinaryFile(ManifestPathForMesh(meshPath));
    auto secondParseResult = duct::asset_manifest_io::ParseManifestFromJson(secondManifestBytes);
    assert(secondParseResult.IsOk());
    auto secondManifest = std::move(secondParseResult).Unwrap();

    duct::core::AssetId secondTextureAssetId{};
    duct::core::ArtifactId secondTextureArtifactId{};
    duct::core::ArtifactId secondMeshArtifactId{};
    duct::core::ArtifactId secondMaterialArtifactId{};
    for (const auto& entry : secondManifest.assets) {
        if (entry.kind == duct::resource::ManifestAssetKind::AlbedoTexture && entry.slot == 0) {
            secondTextureAssetId = entry.assetId;
            secondTextureArtifactId = entry.artifactId;
        } else if (entry.kind == duct::resource::ManifestAssetKind::Mesh && entry.slot == 0) {
            secondMeshArtifactId = entry.artifactId;
        } else if (entry.kind == duct::resource::ManifestAssetKind::Material && entry.slot == 0) {
            secondMaterialArtifactId = entry.artifactId;
        }
    }

    assert(secondTextureAssetId == firstTextureAssetId);
    assert(secondTextureArtifactId != firstTextureArtifactId);
    assert(secondMeshArtifactId == firstMeshArtifactId);
    assert(secondMaterialArtifactId == firstMaterialArtifactId);
}

} // namespace

auto main(int argc, char** argv) -> int {
    assert(argc == 2);
    gImporterExe = argv[1];
    assert(std::filesystem::exists(gImporterExe));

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
    TestI12_ForceOverwritesManifest();
    TestI13_ExistingManifestRejectedWithoutForce();
    TestI14_EmptyDependenciesWhenNoMaterials();
    TestI15_TextureArtifactChangesWhenTextureSourceChanges();
    return 0;
}
