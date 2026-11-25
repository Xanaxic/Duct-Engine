#include "engine/core/identity/asset_id.h"
#include "engine/core/io/vfs.h"
#include "engine/resource/asset_registry.h"
#include "engine/resource/resource_registry.h"
#include "engine/resource/resource_traits.h"
#include "engine/resource/resource_types/material_resource.h"
#include "engine/resource/resource_types/mesh_resource.h"
#include "engine/resource/resource_types/texture_resource.h"
#include "tests/shared/importer_project.h"
#include "tests/shared/temp_dir.h"
#include "tools/asset_importer/material_asset_output.h"
#include "tools/asset_importer/source_package.h"

#include <gtest/gtest.h>

#include <array>

#include <cstdint>

#include <cstdio>

#include <cstdlib>

#include <cstring>

#include <filesystem>

#include <fstream>

#include <span>

#include <string>

#include <string_view>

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

// Importer runner (same pattern as test_asset_importer_cli.cpp).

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
    return RunImporter(std::vector<std::string>{
        "--input", input.string(), "--output", output.string(), "--project", projectPath.string()});
}

// Minimal BMP writer.
// Writes a solid-color 24-bit uncompressed BMP.
// Pixels are bottom-to-top row order, BGR byte order.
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
    w32(bmp, 54); // bfOffBits: offset to pixel data

    // BITMAPINFOHEADER v3 (40 bytes)
    w32(bmp, 40);
    w32(bmp, w);
    w32(bmp, h);
    w16(bmp, 1);  // biPlanes
    w16(bmp, 24); // biBitCount
    w32(bmp, 0);  // biCompression = BI_RGB
    w32(bmp, pixelDataSize);
    w32(bmp, 2835);
    w32(bmp, 2835); // 72 DPI
    w32(bmp, 0);
    w32(bmp, 0);

    // Pixel data (bottom row first, BGR order)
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

// Triangle binary buffer (shared by glTF writers).

std::vector<std::byte> MakeTriangleBin() {
    std::vector<std::byte> bin(48);
    std::memset(&bin[0], 0, 12); // vertex 0: (0,0,0)
    float one = 1.0f;
    std::memcpy(&bin[12], &one, 4); // vertex 1.x = 1.0
    std::memset(&bin[16], 0, 8);    // vertex 1.y = 0, vertex 1.z = 0
    std::memset(&bin[24], 0, 4);    // vertex 2.x = 0
    std::memcpy(&bin[32], &one, 4); // vertex 2.y = 1.0
    // vertex 2.z = 0 (already zero from init)
    bin[36] = std::byte{0x00};
    bin[38] = std::byte{0x01};
    bin[40] = std::byte{0x02};
    return bin;
}

// glTF .glb writers.

// Build a .glb from JSON text + binary chunk.
void WriteGlb(const std::filesystem::path& path, const std::string& json,
              const std::vector<std::byte>& bin) {
    // Ensure JSON is 4-byte padded.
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

    // Header
    w32(0x46546C67); // magic "glTF"
    w32(2);          // version
    w32(totalLen);

    // JSON chunk
    w32(jsonChunkLen);
    w32(0x4E4F534A); // "JSON"
    for (char c : paddedJson) {
        glb.push_back(static_cast<std::byte>(c));
    }

    // BIN chunk
    w32(binChunkLen);
    w32(0x004E4942); // "BIN\0"
    glb.insert(glb.end(), bin.begin(), bin.end());

    std::ofstream f(path, std::ios::out | std::ios::binary | std::ios::trunc);
    EXPECT_TRUE(f);
    f.write(reinterpret_cast<const char*>(glb.data()), static_cast<std::streamsize>(glb.size()));
    EXPECT_TRUE(f.good());
}

// Minimal .glb with a triangle mesh, one material, and a texture reference.
// The texture image file must already exist next to the .glb.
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

// Minimal .glb with a triangle mesh, one material, NO texture reference.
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

// I1: Minimal glb with external texture, CLI exits 0, and all 3 files exist.

static void TestImportWithTextureProducesSidecars() {
    auto tempDirResult = duct::tests::TempDir::Create("importer_textured_material");
    ASSERT_TRUE(tempDirResult.IsOk()) << tempDirResult.GetError().Message();
    const auto tempDirOwner = std::move(tempDirResult).Unwrap();
    const auto& tempDir = tempDirOwner.Path();
    auto bmpPath = tempDir / "tex.bmp";
    auto glbPath = tempDir / "test.glb";
    auto meshPath = tempDir / "test.ductmesh";

    WriteMinimalBmp(bmpPath, 2, 2, 200, 100, 50);
    WriteMinimalGlbWithTexture(glbPath, "tex.bmp", {0.8f, 0.2f, 0.1f, 1.0f});

    const int exitCode = RunImporter(glbPath, meshPath);
    EXPECT_TRUE(exitCode == 0);

    // All three output files must exist.
    EXPECT_TRUE(std::filesystem::exists(meshPath));
    auto texPath = RequireSidecarOutputPath(meshPath, 0, "albedo_texture");
    auto matPath = RequireSidecarOutputPath(meshPath, 0, "material");
    EXPECT_TRUE(std::filesystem::exists(texPath));
    EXPECT_TRUE(std::filesystem::exists(matPath));
}

// I2: .ducttex is valid, LoadFromBytes succeeds, w/h > 0, format = SRGB.

static void TestDuctTextureValid() {
    auto tempDirResult = duct::tests::TempDir::Create("importer_textured_material");
    ASSERT_TRUE(tempDirResult.IsOk()) << tempDirResult.GetError().Message();
    const auto tempDirOwner = std::move(tempDirResult).Unwrap();
    const auto& tempDir = tempDirOwner.Path();
    auto bmpPath = tempDir / "tex.bmp";
    auto glbPath = tempDir / "test.glb";
    auto meshPath = tempDir / "test.ductmesh";

    WriteMinimalBmp(bmpPath, 2, 2, 100, 200, 50);
    WriteMinimalGlbWithTexture(glbPath, "tex.bmp", {0.5f, 0.5f, 0.5f, 1.0f});

    const int exitCode = RunImporter(glbPath, meshPath);
    EXPECT_TRUE(exitCode == 0);

    auto texPath = RequireSidecarOutputPath(meshPath, 0, "albedo_texture");
    EXPECT_TRUE(std::filesystem::exists(texPath));

    auto texBytes = ReadBinaryFile(texPath);
    auto loadResult =
        duct::resource::Traits<duct::resource::TextureResource>::LoadFromBytes(texBytes);
    ASSERT_TRUE(loadResult.IsOk());

    auto texture = std::move(loadResult).Unwrap();
    EXPECT_TRUE(texture.GetWidth() > 0);
    EXPECT_TRUE(texture.GetHeight() > 0);
    EXPECT_TRUE(texture.GetFormat() == duct::resource::TextureFormat::R8G8B8A8_SRGB);
}

// I3: .ductmat is valid and baseColorFactor matches source values.

static void TestDuctMaterialValid() {
    auto tempDirResult = duct::tests::TempDir::Create("importer_textured_material");
    ASSERT_TRUE(tempDirResult.IsOk()) << tempDirResult.GetError().Message();
    const auto tempDirOwner = std::move(tempDirResult).Unwrap();
    const auto& tempDir = tempDirOwner.Path();
    auto bmpPath = tempDir / "tex.bmp";
    auto glbPath = tempDir / "test.glb";
    auto meshPath = tempDir / "test.ductmesh";

    WriteMinimalBmp(bmpPath, 2, 2, 100, 200, 50);
    const std::array<float, 4> factor = {0.8f, 0.2f, 0.1f, 1.0f};
    WriteMinimalGlbWithTexture(glbPath, "tex.bmp", factor);

    const int exitCode = RunImporter(glbPath, meshPath);
    EXPECT_TRUE(exitCode == 0);

    auto matPath = RequireSidecarOutputPath(meshPath, 0, "material");
    EXPECT_TRUE(std::filesystem::exists(matPath));

    auto matBytes = ReadBinaryFile(matPath);
    auto loadResult =
        duct::resource::Traits<duct::resource::MaterialResource>::LoadFromBytes(matBytes);
    ASSERT_TRUE(loadResult.IsOk());

    auto material = std::move(loadResult).Unwrap();
    const auto& albedo = material.GetBaseColorFactor();
    EXPECT_TRUE(albedo.x == factor[0]);
    EXPECT_TRUE(albedo.y == factor[1]);
    EXPECT_TRUE(albedo.z == factor[2]);
    EXPECT_TRUE(albedo.w == factor[3]);
}

static void TestFourTextureRolesAndPbrFactorsImported() {
    auto tempDirResult = duct::tests::TempDir::Create("importer_textured_material");
    ASSERT_TRUE(tempDirResult.IsOk()) << tempDirResult.GetError().Message();
    const auto tempDirOwner = std::move(tempDirResult).Unwrap();
    const auto& tempDir = tempDirOwner.Path();
    auto glbPath = tempDir / "test.glb";
    auto meshPath = tempDir / "test.ductmesh";

    WriteMinimalBmp(tempDir / "albedo.bmp", 2, 2, 100, 200, 50);
    WriteMinimalBmp(tempDir / "normal.bmp", 2, 2, 128, 128, 255);
    WriteMinimalBmp(tempDir / "metallic_roughness.bmp", 2, 2, 30, 180, 220);
    WriteMinimalBmp(tempDir / "emissive.bmp", 2, 2, 240, 40, 20);
    WriteMinimalGlbWithFourTextureRoles(glbPath);

    const int exitCode = RunImporter(glbPath, meshPath);
    EXPECT_TRUE(exitCode == 0);

    auto albedoPath = RequireSidecarOutputPath(meshPath, 0, "albedo_texture");
    auto normalPath = RequireSidecarOutputPath(meshPath, 0, "normal_texture");
    auto mrPath = RequireSidecarOutputPath(meshPath, 0, "metallic_roughness_texture");
    auto emissivePath = RequireSidecarOutputPath(meshPath, 0, "emissive_texture");
    auto matPath = RequireSidecarOutputPath(meshPath, 0, "material");
    EXPECT_TRUE(std::filesystem::exists(albedoPath));
    EXPECT_TRUE(std::filesystem::exists(normalPath));
    EXPECT_TRUE(std::filesystem::exists(mrPath));
    EXPECT_TRUE(std::filesystem::exists(emissivePath));
    EXPECT_TRUE(std::filesystem::exists(matPath));

    auto loadTexture = [](const std::filesystem::path& path) {
        auto bytes = ReadBinaryFile(path);
        return duct::resource::Traits<duct::resource::TextureResource>::LoadFromBytes(bytes);
    };
    auto albedoTexture = loadTexture(albedoPath);
    auto normalTexture = loadTexture(normalPath);
    auto mrTexture = loadTexture(mrPath);
    auto emissiveTexture = loadTexture(emissivePath);
    ASSERT_TRUE(albedoTexture.IsOk());
    ASSERT_TRUE(normalTexture.IsOk());
    ASSERT_TRUE(mrTexture.IsOk());
    ASSERT_TRUE(emissiveTexture.IsOk());
    EXPECT_TRUE(albedoTexture.Unwrap().GetFormat() == duct::resource::TextureFormat::R8G8B8A8_SRGB);
    EXPECT_TRUE(normalTexture.Unwrap().GetFormat() ==
                duct::resource::TextureFormat::R8G8B8A8_UNorm);
    EXPECT_TRUE(mrTexture.Unwrap().GetFormat() == duct::resource::TextureFormat::R8G8B8A8_UNorm);
    EXPECT_TRUE(emissiveTexture.Unwrap().GetFormat() ==
                duct::resource::TextureFormat::R8G8B8A8_SRGB);

    auto matBytes = ReadBinaryFile(matPath);
    auto materialLoad =
        duct::resource::Traits<duct::resource::MaterialResource>::LoadFromBytes(matBytes);
    ASSERT_TRUE(materialLoad.IsOk());
    auto material = std::move(materialLoad).Unwrap();
    EXPECT_TRUE(!material.GetBaseColorMap().assetId.IsNull());
    EXPECT_TRUE(!material.GetNormalMap().assetId.IsNull());
    EXPECT_TRUE(!material.GetMetallicRoughnessMap().assetId.IsNull());
    EXPECT_TRUE(!material.GetEmissiveMap().assetId.IsNull());
    EXPECT_TRUE(material.GetMetallicFactor() == 0.3f);
    EXPECT_TRUE(material.GetRoughnessFactor() == 0.7f);
    EXPECT_TRUE(material.GetNormalScale() == 1.5f);
    EXPECT_TRUE(material.GetEmissiveFactor().x == 0.1f);
    EXPECT_TRUE(material.GetEmissiveFactor().y == 0.2f);
    EXPECT_TRUE(material.GetEmissiveFactor().z == 0.3f);
}

// I4: No texture URI in material leaves albedo AssetId null.

static void TestNoTextureUriProducesNullAlbedo() {
    auto tempDirResult = duct::tests::TempDir::Create("importer_textured_material");
    ASSERT_TRUE(tempDirResult.IsOk()) << tempDirResult.GetError().Message();
    const auto tempDirOwner = std::move(tempDirResult).Unwrap();
    const auto& tempDir = tempDirOwner.Path();
    auto glbPath = tempDir / "test.glb";
    auto meshPath = tempDir / "test.ductmesh";

    // glTF with a material but no texture/images/textures blocks.
    WriteMinimalGlbNoTexture(glbPath, {0.5f, 0.5f, 0.5f, 1.0f});

    const int exitCode = RunImporter(glbPath, meshPath);
    EXPECT_TRUE(exitCode == 0);

    EXPECT_TRUE(std::filesystem::exists(meshPath));
    auto matPath = RequireSidecarOutputPath(meshPath, 0, "material");
    EXPECT_TRUE(std::filesystem::exists(matPath));

    auto matBytes = ReadBinaryFile(matPath);
    auto loadResult =
        duct::resource::Traits<duct::resource::MaterialResource>::LoadFromBytes(matBytes);
    ASSERT_TRUE(loadResult.IsOk());

    auto material = std::move(loadResult).Unwrap();
    // No albedo texture means AssetId should be null.
    EXPECT_TRUE(material.GetBaseColorMap().IsNull());
    EXPECT_TRUE(material.GetBaseColorMap().assetId.IsNull());
}

// I5: ResourceRegistry Load chain succeeds for Mesh, Texture, and Material resources.

static void TestResourceRegistryLoadChain() {
    auto tempDirResult = duct::tests::TempDir::Create("importer_textured_material");
    ASSERT_TRUE(tempDirResult.IsOk()) << tempDirResult.GetError().Message();
    const auto tempDirOwner = std::move(tempDirResult).Unwrap();
    const auto& tempDir = tempDirOwner.Path();
    auto bmpPath = tempDir / "tex.bmp";
    auto glbPath = tempDir / "test.glb";
    auto meshPath = tempDir / "test.ductmesh";

    WriteMinimalBmp(bmpPath, 2, 2, 200, 100, 50);
    WriteMinimalGlbWithTexture(glbPath, "tex.bmp", {0.8f, 0.2f, 0.1f, 1.0f});

    const int exitCode = RunImporter(glbPath, meshPath);
    EXPECT_TRUE(exitCode == 0);

    auto texPath = RequireSidecarOutputPath(meshPath, 0, "albedo_texture");
    auto matPath = RequireSidecarOutputPath(meshPath, 0, "material");
    EXPECT_TRUE(std::filesystem::exists(texPath));
    EXPECT_TRUE(std::filesystem::exists(matPath));

    // Setup VFS.
    duct::io::VFS vfs;
    {
        duct::io::MountDesc mount;
        mount.virtualRoot = "/test/";
        mount.physicalRoot = tempDir;
        auto mountResult = vfs.Mount(mount);
        EXPECT_TRUE(mountResult.IsOk());
    }

    duct::resource::Registry registry(vfs);

    // Load MeshResource.
    {
        auto loadResult = registry.Load<duct::resource::MeshResource>("/test/test.ductmesh");
        ASSERT_TRUE(loadResult.IsOk());
        auto handle = std::move(loadResult).Unwrap();
        auto getResult = registry.Get<duct::resource::MeshResource>(handle);
        ASSERT_TRUE(getResult.IsOk());
        auto& mesh = std::move(getResult).Unwrap().get();
        EXPECT_TRUE(mesh.GetVertexCount() > 0);
        EXPECT_TRUE(mesh.GetIndexCount() > 0);
    }

    // Determine relative sidecar paths (on Windows, relative() may produce backslashes).
    {
        auto texRel = std::filesystem::relative(texPath, tempDir).string();
        std::string vfsTexPath = "/test/" + texRel;
        for (auto& c : vfsTexPath) {
            if (c == '\\')
                c = '/';
        }
        auto loadResult = registry.Load<duct::resource::TextureResource>(vfsTexPath);
        ASSERT_TRUE(loadResult.IsOk());
        auto handle = std::move(loadResult).Unwrap();
        auto getResult = registry.Get<duct::resource::TextureResource>(handle);
        ASSERT_TRUE(getResult.IsOk());
        auto& tex = std::move(getResult).Unwrap().get();
        EXPECT_TRUE(tex.GetWidth() > 0);
        EXPECT_TRUE(tex.GetHeight() > 0);
    }

    // Load MaterialResource.
    {
        auto matRel = std::filesystem::relative(matPath, tempDir).string();
        std::string vfsMatPath = "/test/" + matRel;
        for (auto& c : vfsMatPath) {
            if (c == '\\')
                c = '/';
        }
        auto loadResult = registry.Load<duct::resource::MaterialResource>(vfsMatPath);
        ASSERT_TRUE(loadResult.IsOk());
        auto handle = std::move(loadResult).Unwrap();
        auto getResult = registry.Get<duct::resource::MaterialResource>(handle);
        EXPECT_TRUE(getResult.IsOk());
    }
}

// I6: AssetRegistry supports stable GUID AssetIds for path/type hash lookups.

static void TestAssetRegistryWithGuidIds() {
    duct::core::AssetId meshId{0x1000000000000001ULL, 0x2000000000000001ULL};
    duct::core::AssetId texId{0x1000000000000002ULL, 0x2000000000000002ULL};
    duct::core::AssetId matId{0x1000000000000003ULL, 0x2000000000000003ULL};

    // IDs must be non-null and distinct.
    EXPECT_TRUE(!meshId.IsNull());
    EXPECT_TRUE(!texId.IsNull());
    EXPECT_TRUE(!matId.IsNull());
    EXPECT_TRUE(!(meshId == texId));
    EXPECT_TRUE(!(meshId == matId));
    EXPECT_TRUE(!(texId == matId));

    // Type hashes from ResourceTraits.
    auto meshHash = duct::resource::Traits<duct::resource::MeshResource>::GetTypeHash();
    auto texHash = duct::resource::Traits<duct::resource::TextureResource>::GetTypeHash();
    auto matHash = duct::resource::Traits<duct::resource::MaterialResource>::GetTypeHash();

    // Register in AssetRegistry.
    duct::resource::AssetRegistry registry;
    {
        auto r = registry.RegisterAsset(meshId, "/assets/model.ductmesh", meshHash);
        EXPECT_TRUE(r.IsOk());
    }
    {
        auto r = registry.RegisterAsset(texId, "/assets/model_0.ducttex", texHash);
        EXPECT_TRUE(r.IsOk());
    }
    {
        auto r = registry.RegisterAsset(matId, "/assets/model_0.ductmat", matHash);
        EXPECT_TRUE(r.IsOk());
    }
    EXPECT_TRUE(registry.GetEntryCount() == 3);

    // Verify GetPath returns correct paths.
    {
        auto pathResult = registry.GetPath(meshId);
        ASSERT_TRUE(pathResult.IsOk());
        std::string_view p = std::move(pathResult).Unwrap();
        EXPECT_TRUE(p == "/assets/model.ductmesh");
    }
    {
        auto pathResult = registry.GetPath(texId);
        ASSERT_TRUE(pathResult.IsOk());
        std::string_view p = std::move(pathResult).Unwrap();
        EXPECT_TRUE(p == "/assets/model_0.ducttex");
    }
    {
        auto pathResult = registry.GetPath(matId);
        ASSERT_TRUE(pathResult.IsOk());
        std::string_view p = std::move(pathResult).Unwrap();
        EXPECT_TRUE(p == "/assets/model_0.ductmat");
    }

    // Verify GetRegisteredTypeHash returns correct type hashes.
    {
        auto hashResult = registry.GetRegisteredTypeHash(meshId);
        ASSERT_TRUE(hashResult.IsOk());
        EXPECT_TRUE(std::move(hashResult).Unwrap() == meshHash);
    }
    {
        auto hashResult = registry.GetRegisteredTypeHash(texId);
        ASSERT_TRUE(hashResult.IsOk());
        EXPECT_TRUE(std::move(hashResult).Unwrap() == texHash);
    }
    {
        auto hashResult = registry.GetRegisteredTypeHash(matId);
        ASSERT_TRUE(hashResult.IsOk());
        EXPECT_TRUE(std::move(hashResult).Unwrap() == matHash);
    }
}

// I7: Existing sidecar without --force exits non-zero with no partial output.

static void TestExistingSidecarRejectedWithoutForce() {
    auto tempDirResult = duct::tests::TempDir::Create("importer_textured_material");
    ASSERT_TRUE(tempDirResult.IsOk()) << tempDirResult.GetError().Message();
    const auto tempDirOwner = std::move(tempDirResult).Unwrap();
    const auto& tempDir = tempDirOwner.Path();
    auto bmpPath = tempDir / "tex.bmp";
    auto glbPath = tempDir / "test.glb";
    auto meshPath = tempDir / "output.ductmesh";

    WriteMinimalBmp(bmpPath, 2, 2, 200, 100, 50);
    WriteMinimalGlbWithTexture(glbPath, "tex.bmp", {0.8f, 0.2f, 0.1f, 1.0f});

    // Pre-create one sidecar file with junk content.
    auto texPath = RequireSidecarOutputPath(meshPath, 0, "albedo_texture");
    {
        std::ofstream f(texPath);
        f << "existing_sidecar";
    }

    const int exitCode = RunImporter(glbPath, meshPath);
    EXPECT_TRUE(exitCode != 0);

    // Sidecar should still contain junk (not overwritten).
    {
        std::ifstream existing(texPath);
        std::string content;
        existing >> content;
        EXPECT_TRUE(content == "existing_sidecar");
    }

    // Mesh output should not exist (importer exited non-zero before writing).
    EXPECT_TRUE(!std::filesystem::exists(meshPath));

    // No .tmp files left behind.
    auto tempMeshPath = meshPath;
    tempMeshPath += ".tmp";
    auto tempTexPath = texPath;
    tempTexPath += ".tmp";
    auto tempMatPath = RequireSidecarOutputPath(meshPath, 0, "material");
    tempMatPath += ".tmp";
    EXPECT_TRUE(!std::filesystem::exists(tempMeshPath));
    EXPECT_TRUE(!std::filesystem::exists(tempTexPath));
    EXPECT_TRUE(!std::filesystem::exists(tempMatPath));
}

// A fresh artifact generation preserves pre-existing outputs.

static void TestForcePublishesAnotherGeneration() {
    auto tempDirResult = duct::tests::TempDir::Create("importer_textured_material");
    ASSERT_TRUE(tempDirResult.IsOk()) << tempDirResult.GetError().Message();
    const auto tempDirOwner = std::move(tempDirResult).Unwrap();
    const auto& tempDir = tempDirOwner.Path();
    auto bmpPath = tempDir / "tex.bmp";
    auto glbPath = tempDir / "test.glb";
    auto meshPath = tempDir / "output.ductmesh";

    WriteMinimalBmp(bmpPath, 2, 2, 200, 100, 50);
    WriteMinimalGlbWithTexture(glbPath, "tex.bmp", {0.8f, 0.2f, 0.1f, 1.0f});

    auto texPath = RequireSidecarOutputPath(meshPath, 0, "albedo_texture");
    auto matPath = RequireSidecarOutputPath(meshPath, 0, "material");

    // Pre-create all output files with junk content.
    {
        std::ofstream f(meshPath);
        f << "junk_mesh";
    }
    {
        std::ofstream f(texPath);
        f << "junk_tex";
    }
    {
        std::ofstream f(matPath);
        f << "junk_mat";
    }

    // Run importer with --force.
    const auto projectPath = duct::tests::CreateImporterProject(tempDir);
    const int exitCode = RunImporter(
        std::vector<std::string>{"--input", glbPath.string(), "--output", meshPath.string(),
                                 "--project", projectPath.string(), "--force"});
    EXPECT_TRUE(exitCode == 0);

    const auto retained = ReadBinaryFile(meshPath);
    EXPECT_EQ(std::string(reinterpret_cast<const char*>(retained.data()), retained.size()),
              "junk_mesh");
    auto database = duct::asset_database::LoadOrCreateDatabase(tempDir);
    ASSERT_TRUE(database.IsOk());
    const auto previousPath = meshPath;
    for (const auto& entry : database.Unwrap().GetEntries())
        if (entry.kind == duct::resource::asset_kind_ids::kMesh)
            meshPath = tempDir / entry.latestOutputPath;
    ASSERT_NE(meshPath, previousPath);
    texPath = RequireSidecarOutputPath(meshPath, 0, "albedo_texture");
    matPath = RequireSidecarOutputPath(meshPath, 0, "material");
    // Every resource in the published generation can be decoded.
    {
        auto bytes = ReadBinaryFile(meshPath);
        auto result = duct::resource::Traits<duct::resource::MeshResource>::LoadFromBytes(bytes);
        EXPECT_TRUE(result.IsOk());
    }
    {
        auto bytes = ReadBinaryFile(texPath);
        auto result = duct::resource::Traits<duct::resource::TextureResource>::LoadFromBytes(bytes);
        EXPECT_TRUE(result.IsOk());
    }
    {
        auto bytes = ReadBinaryFile(matPath);
        auto result =
            duct::resource::Traits<duct::resource::MaterialResource>::LoadFromBytes(bytes);
        EXPECT_TRUE(result.IsOk());
    }
}

// I9: URI scheme / path traversal safety rejects malicious URIs.

static void TestUriResolutionSafety() {
    auto tempDirResult = duct::tests::TempDir::Create("importer_textured_material");
    ASSERT_TRUE(tempDirResult.IsOk()) << tempDirResult.GetError().Message();
    const auto tempDirOwner = std::move(tempDirResult).Unwrap();
    const auto& tempDir = tempDirOwner.Path();
    auto dummyFile = tempDir / "dummy.gltf";
    {
        std::ofstream f(dummyFile);
        f << "dummy";
    }

    // Reject data: URIs.
    {
        auto result =
            duct::asset_importer::ResolveTextureUriToFile(dummyFile, "data:image/png;base64,abc");
        EXPECT_TRUE(result.IsErr());
        EXPECT_TRUE(std::string(result.GetError().Message()).find("does not accept data URIs") !=
                    std::string::npos);
    }

    // Reject embedded texture references (e.g. "*0").
    {
        auto result = duct::asset_importer::ResolveTextureUriToFile(dummyFile, "*0");
        EXPECT_TRUE(result.IsErr());
    }

    // Reject absolute paths.
    {
        auto result = duct::asset_importer::ResolveTextureUriToFile(dummyFile, "/etc/passwd");
        EXPECT_TRUE(result.IsErr());
    }

    // Reject path traversal.
    {
        auto result = duct::asset_importer::ResolveTextureUriToFile(dummyFile, "../outside.bmp");
        EXPECT_TRUE(result.IsErr());
    }

    // Reject percent-encoded traversal.
    {
        auto result =
            duct::asset_importer::ResolveTextureUriToFile(dummyFile, "%2e%2e/outside.bmp");
        EXPECT_TRUE(result.IsErr());
    }

    // Reject URI schemes like http://.
    {
        auto result =
            duct::asset_importer::ResolveTextureUriToFile(dummyFile, "http://evil.com/texture.png");
        EXPECT_TRUE(result.IsErr());
    }

    // Reject empty URI.
    {
        auto result = duct::asset_importer::ResolveTextureUriToFile(dummyFile, "");
        EXPECT_TRUE(result.IsErr());
    }
}

static auto MakeTriangleImportResult() -> duct::asset_importer::MeshImportResult {
    duct::asset_importer::MeshImportResult importResult(duct::resource::MeshResource(
        std::vector<duct::resource::StaticMeshVertex>{
            {{0.0f, 0.0f, 0.0f}, {0, 0, 1}, {0, 0}, {1, 0, 0, 1}},
            {{1.0f, 0.0f, 0.0f}, {0, 0, 1}, {1, 0}, {1, 0, 0, 1}},
            {{0.0f, 1.0f, 0.0f}, {0, 0, 1}, {0, 1}, {1, 0, 0, 1}},
        },
        std::vector<std::uint32_t>{0, 1, 2},
        std::vector<duct::resource::MeshResource::SubMesh>{{0, 3, 0}}));
    importResult.materialSlotCount = 1;
    return importResult;
}

static void TestUnsupportedTextureUriFailsExplicitly() {
    auto tempDirResult = duct::tests::TempDir::Create("importer_textured_material");
    ASSERT_TRUE(tempDirResult.IsOk()) << tempDirResult.GetError().Message();
    const auto tempDirOwner = std::move(tempDirResult).Unwrap();
    const auto& tempDir = tempDirOwner.Path();
    auto inputPath = tempDir / "test.glb";
    auto meshPath = tempDir / "test.ductmesh";

    for (const auto& uri : {std::string{"data:image/png;base64,abc"}, std::string{"*0"}}) {
        auto importResult = MakeTriangleImportResult();
        duct::asset_importer::MaterialSlotInfo slot;
        slot.materialSlot = 0;
        slot.albedoTextureUri = uri;
        slot.baseColorFactor = {0.25f, 0.5f, 0.75f, 1.0f};
        importResult.materialSlots.push_back(std::move(slot));

        auto assetDatabaseResult = duct::asset_database::CreateDatabase(tempDir);
        ASSERT_TRUE(assetDatabaseResult.IsOk());
        auto assetDatabase = std::move(assetDatabaseResult).Unwrap();
        const auto sourceHash = duct::core::Sha256(std::span<const std::byte>{});
        auto sidecarResult = duct::asset_importer::BuildSidecarOutputs(
            importResult, inputPath, meshPath, sourceHash,
            duct::asset_importer::kDefaultImporterProfile, assetDatabase);
        ASSERT_TRUE(sidecarResult.IsErr());
        EXPECT_TRUE(sidecarResult.GetError().Code() == duct::ErrorCode::InvalidData);
    }
}

static void TestEmbeddedTexturePayloadsProduceRoleSidecars() {
    auto tempDirResult = duct::tests::TempDir::Create("importer_textured_material");
    ASSERT_TRUE(tempDirResult.IsOk()) << tempDirResult.GetError().Message();
    const auto tempDirOwner = std::move(tempDirResult).Unwrap();
    const auto& tempDir = tempDirOwner.Path();
    auto inputPath = tempDir / "test.glb";
    auto meshPath = tempDir / "test.ductmesh";
    auto bmpPath = tempDir / "embedded.bmp";

    WriteMinimalBmp(bmpPath, 2, 2, 100, 200, 50);

    auto importResult = MakeTriangleImportResult();
    {
        duct::asset_importer::EmbeddedTextureSource texture;
        texture.uri = "*0";
        texture.encoding = duct::asset_importer::EmbeddedTextureEncoding::Compressed;
        texture.formatHint = "bmp";
        texture.bytes = ReadBinaryFile(bmpPath);
        importResult.embeddedTextures.push_back(std::move(texture));
    }
    {
        duct::asset_importer::EmbeddedTextureSource texture;
        texture.uri = "*1";
        texture.encoding = duct::asset_importer::EmbeddedTextureEncoding::Bgra8;
        texture.width = 2;
        texture.height = 1;
        texture.bytes = {
            std::byte{0x10}, std::byte{0x20}, std::byte{0x30}, std::byte{0xFF},
            std::byte{0x40}, std::byte{0x50}, std::byte{0x60}, std::byte{0xFF},
        };
        importResult.embeddedTextures.push_back(std::move(texture));
    }

    duct::asset_importer::MaterialSlotInfo slot;
    slot.materialSlot = 0;
    slot.albedoTextureUri = "*0";
    slot.normalTextureUri = "*1";
    slot.baseColorFactor = {0.25f, 0.5f, 0.75f, 1.0f};
    slot.metallicFactor = 0.3f;
    slot.roughnessFactor = 0.7f;
    slot.normalScale = 1.5f;
    slot.emissiveFactor = {0.1f, 0.2f, 0.3f};
    importResult.materialSlots.push_back(std::move(slot));

    auto assetDatabaseResult = duct::asset_database::CreateDatabase(tempDir);
    ASSERT_TRUE(assetDatabaseResult.IsOk());
    auto assetDatabase = std::move(assetDatabaseResult).Unwrap();
    const auto sourceHash = duct::core::Sha256(std::span<const std::byte>{});
    auto sidecarResult = duct::asset_importer::BuildSidecarOutputs(
        importResult, inputPath, meshPath, sourceHash,
        duct::asset_importer::kDefaultImporterProfile, assetDatabase);
    ASSERT_TRUE(sidecarResult.IsOk()) << sidecarResult.GetError().Message();
    auto sidecars = std::move(sidecarResult).Unwrap();
    EXPECT_TRUE(sidecars.plans.size() == 3);
    EXPECT_TRUE(sidecars.assetInfos.size() == 3);

    duct::core::AssetId albedoId{};
    duct::core::AssetId normalId{};
    const duct::asset_importer::SidecarWritePlan* albedoPlan = nullptr;
    const duct::asset_importer::SidecarWritePlan* normalPlan = nullptr;
    const duct::asset_importer::SidecarWritePlan* materialPlan = nullptr;
    for (const auto& info : sidecars.assetInfos) {
        if (info.kind == duct::resource::asset_kind_ids::kBaseColorTexture) {
            albedoId = info.assetId;
        } else if (info.kind == duct::resource::asset_kind_ids::kNormalTexture) {
            normalId = info.assetId;
        }
    }
    for (const auto& plan : sidecars.plans) {
        if (plan.finalPath.filename().string() == "test_0_albedo.ducttex") {
            albedoPlan = &plan;
        } else if (plan.finalPath.filename().string() == "test_0_normal.ducttex") {
            normalPlan = &plan;
        } else if (plan.finalPath.filename().string() == "test_0.ductmat") {
            materialPlan = &plan;
        }
    }
    ASSERT_TRUE(albedoPlan != nullptr);
    ASSERT_TRUE(normalPlan != nullptr);
    ASSERT_TRUE(materialPlan != nullptr);
    EXPECT_TRUE(!albedoId.IsNull());
    EXPECT_TRUE(!normalId.IsNull());

    auto albedoLoad =
        duct::resource::Traits<duct::resource::TextureResource>::LoadFromBytes(albedoPlan->Bytes());
    ASSERT_TRUE(albedoLoad.IsOk());
    EXPECT_TRUE(albedoLoad.Unwrap().GetFormat() == duct::resource::TextureFormat::R8G8B8A8_SRGB);

    auto normalLoad =
        duct::resource::Traits<duct::resource::TextureResource>::LoadFromBytes(normalPlan->Bytes());
    ASSERT_TRUE(normalLoad.IsOk());
    auto normalTexture = std::move(normalLoad).Unwrap();
    EXPECT_TRUE(normalTexture.GetFormat() == duct::resource::TextureFormat::R8G8B8A8_UNorm);
    EXPECT_TRUE(normalTexture.GetData()[0] == std::byte{0x30});
    EXPECT_TRUE(normalTexture.GetData()[1] == std::byte{0x20});
    EXPECT_TRUE(normalTexture.GetData()[2] == std::byte{0x10});

    auto materialLoad = duct::resource::Traits<duct::resource::MaterialResource>::LoadFromBytes(
        materialPlan->Bytes());
    ASSERT_TRUE(materialLoad.IsOk());
    auto material = std::move(materialLoad).Unwrap();
    EXPECT_TRUE(material.GetBaseColorMap().assetId == albedoId);
    EXPECT_TRUE(material.GetNormalMap().assetId == normalId);
    EXPECT_TRUE(material.GetMetallicFactor() == 0.3f);
    EXPECT_TRUE(material.GetRoughnessFactor() == 0.7f);
    EXPECT_TRUE(material.GetNormalScale() == 1.5f);
    EXPECT_TRUE(material.GetEmissiveFactor().x == 0.1f);
}

static void TestEmbeddedTextureArtifactIdentityUsesPackageBytes() {
    auto tempDirResult = duct::tests::TempDir::Create("importer_textured_material");
    ASSERT_TRUE(tempDirResult.IsOk()) << tempDirResult.GetError().Message();
    const auto tempDirOwner = std::move(tempDirResult).Unwrap();
    const auto& tempDir = tempDirOwner.Path();
    auto inputPath = tempDir / "test.glb";
    auto meshPath = tempDir / "test.ductmesh";
    auto firstBmpPath = tempDir / "embedded_first.bmp";
    auto secondBmpPath = tempDir / "embedded_second.bmp";

    WriteMinimalBmp(firstBmpPath, 2, 2, 100, 200, 50);
    WriteMinimalBmp(secondBmpPath, 2, 2, 20, 220, 80);

    auto assetDatabaseResult = duct::asset_database::CreateDatabase(tempDir);
    ASSERT_TRUE(assetDatabaseResult.IsOk());
    auto assetDatabase = std::move(assetDatabaseResult).Unwrap();

    auto buildWithBytes = [&](std::vector<std::byte> bytes) {
        const auto imageSize = std::to_string(bytes.size());
        const auto json = R"({"asset":{"version":"2.0"},"buffers":[{"byteLength":)" + imageSize +
                          R"(}],"bufferViews":[{"buffer":0,"byteLength":)" + imageSize +
                          R"(}],"images":[{"bufferView":0,"mimeType":"image/bmp"}]})";
        auto binary = bytes;
        while (binary.size() % 4 != 0)
            binary.push_back(std::byte{0});
        WriteGlb(inputPath, json, binary);
        auto importResult = MakeTriangleImportResult();
        duct::asset_importer::EmbeddedTextureSource texture;
        texture.uri = "*0";
        texture.encoding = duct::asset_importer::EmbeddedTextureEncoding::Compressed;
        texture.formatHint = "bmp";
        texture.bytes = std::move(bytes);
        importResult.embeddedTextures.push_back(std::move(texture));

        duct::asset_importer::MaterialSlotInfo slot;
        slot.materialSlot = 0;
        slot.albedoTextureUri = "*0";
        importResult.materialSlots.push_back(std::move(slot));

        return duct::asset_importer::CaptureSourcePackage(inputPath, tempDir / "captured", false)
            .AndThen([&](const auto& package) {
                return duct::asset_importer::BuildSidecarOutputs(
                    importResult, inputPath, meshPath, package.contentHash,
                    duct::asset_importer::kDefaultImporterProfile, assetDatabase);
            });
    };

    auto firstResult = buildWithBytes(ReadBinaryFile(firstBmpPath));
    ASSERT_TRUE(firstResult.IsOk()) << firstResult.GetError().Message();
    auto firstSidecars = std::move(firstResult).Unwrap();

    auto secondResult = buildWithBytes(ReadBinaryFile(firstBmpPath));
    ASSERT_TRUE(secondResult.IsOk()) << secondResult.GetError().Message();
    auto secondSidecars = std::move(secondResult).Unwrap();

    auto changedResult = buildWithBytes(ReadBinaryFile(secondBmpPath));
    ASSERT_TRUE(changedResult.IsOk()) << changedResult.GetError().Message();
    auto changedSidecars = std::move(changedResult).Unwrap();

    auto findAlbedoInfo = [](const duct::asset_importer::SidecarOutputResult& sidecars) {
        for (const auto& info : sidecars.assetInfos) {
            if (info.kind == duct::resource::asset_kind_ids::kBaseColorTexture) {
                return info;
            }
        }
        ADD_FAILURE() << "missing albedo texture info";
        return duct::asset_importer::ProducedAssetInfo{};
    };

    const auto firstInfo = findAlbedoInfo(firstSidecars);
    const auto secondInfo = findAlbedoInfo(secondSidecars);
    const auto changedInfo = findAlbedoInfo(changedSidecars);

    EXPECT_EQ(firstInfo.assetId, secondInfo.assetId);
    EXPECT_EQ(firstInfo.artifactId, secondInfo.artifactId);
    EXPECT_EQ(changedInfo.assetId, firstInfo.assetId);
    EXPECT_NE(changedInfo.artifactId, firstInfo.artifactId);
}

static void TestEmbeddedRawTextureArtifactIdentityIncludesPackageShape() {
    auto tempDirResult = duct::tests::TempDir::Create("importer_textured_material");
    ASSERT_TRUE(tempDirResult.IsOk()) << tempDirResult.GetError().Message();
    const auto tempDirOwner = std::move(tempDirResult).Unwrap();
    const auto& tempDir = tempDirOwner.Path();
    auto inputPath = tempDir / "test.glb";
    auto meshPath = tempDir / "test.ductmesh";

    auto assetDatabaseResult = duct::asset_database::CreateDatabase(tempDir);
    ASSERT_TRUE(assetDatabaseResult.IsOk());
    auto assetDatabase = std::move(assetDatabaseResult).Unwrap();
    const std::vector<std::byte> samePixels{
        std::byte{0x10}, std::byte{0x20}, std::byte{0x30}, std::byte{0xFF},
        std::byte{0x40}, std::byte{0x50}, std::byte{0x60}, std::byte{0xFF},
    };

    auto buildWithShape = [&](std::uint32_t width, std::uint32_t height) {
        const auto json = R"({"asset":{"version":"2.0"},"buffers":[{"byteLength":8}],)"
                          R"("extras":{"embeddedTexture":{"encoding":"bgra8","width":)" +
                          std::to_string(width) + R"(,"height":)" + std::to_string(height) + "}}}";
        WriteGlb(inputPath, json, samePixels);
        auto importResult = MakeTriangleImportResult();
        duct::asset_importer::EmbeddedTextureSource texture;
        texture.uri = "*0";
        texture.encoding = duct::asset_importer::EmbeddedTextureEncoding::Bgra8;
        texture.width = width;
        texture.height = height;
        texture.formatHint = "raw-bgra8";
        texture.bytes = samePixels;
        importResult.embeddedTextures.push_back(std::move(texture));

        duct::asset_importer::MaterialSlotInfo slot;
        slot.materialSlot = 0;
        slot.albedoTextureUri = "*0";
        importResult.materialSlots.push_back(std::move(slot));

        return duct::asset_importer::CaptureSourcePackage(inputPath, tempDir / "captured", false)
            .AndThen([&](const auto& package) {
                return duct::asset_importer::BuildSidecarOutputs(
                    importResult, inputPath, meshPath, package.contentHash,
                    duct::asset_importer::kDefaultImporterProfile, assetDatabase);
            });
    };

    auto firstResult = buildWithShape(2, 1);
    ASSERT_TRUE(firstResult.IsOk()) << firstResult.GetError().Message();
    auto firstSidecars = std::move(firstResult).Unwrap();

    auto changedShapeResult = buildWithShape(1, 2);
    ASSERT_TRUE(changedShapeResult.IsOk()) << changedShapeResult.GetError().Message();
    auto changedShapeSidecars = std::move(changedShapeResult).Unwrap();

    auto findAlbedoInfo = [](const duct::asset_importer::SidecarOutputResult& sidecars) {
        for (const auto& info : sidecars.assetInfos) {
            if (info.kind == duct::resource::asset_kind_ids::kBaseColorTexture) {
                return info;
            }
        }
        ADD_FAILURE() << "missing albedo texture info";
        return duct::asset_importer::ProducedAssetInfo{};
    };

    const auto firstInfo = findAlbedoInfo(firstSidecars);
    const auto changedShapeInfo = findAlbedoInfo(changedShapeSidecars);

    EXPECT_EQ(changedShapeInfo.assetId, firstInfo.assetId);
    EXPECT_NE(changedShapeInfo.artifactId, firstInfo.artifactId);
}

static void TestUnknownSidecarKindIsExplicitError() {
    const auto outputPathResult =
        duct::asset_importer::MakeSidecarOutputPath("model.ductmesh", 0, "unknown_texture");
    ASSERT_TRUE(outputPathResult.IsErr());
    EXPECT_TRUE(outputPathResult.GetError().Code() == duct::ErrorCode::InvalidData);
}

// I10: Missing external texture is a hard import failure, not a null-albedo fallback.

static void TestMissingExternalTextureFailsWithoutPartialOutputs() {
    auto tempDirResult = duct::tests::TempDir::Create("importer_textured_material");
    ASSERT_TRUE(tempDirResult.IsOk()) << tempDirResult.GetError().Message();
    const auto tempDirOwner = std::move(tempDirResult).Unwrap();
    const auto& tempDir = tempDirOwner.Path();
    auto glbPath = tempDir / "test.glb";
    auto meshPath = tempDir / "test.ductmesh";

    WriteMinimalGlbWithTexture(glbPath, "missing.bmp", {0.8f, 0.2f, 0.1f, 1.0f});

    const int exitCode = RunImporter(glbPath, meshPath);
    EXPECT_TRUE(exitCode != 0);

    auto texPath = RequireSidecarOutputPath(meshPath, 0, "albedo_texture");
    auto matPath = RequireSidecarOutputPath(meshPath, 0, "material");
    EXPECT_TRUE(!std::filesystem::exists(meshPath));
    EXPECT_TRUE(!std::filesystem::exists(texPath));
    EXPECT_TRUE(!std::filesystem::exists(matPath));

    auto tempMeshPath = meshPath;
    tempMeshPath += ".tmp";
    auto tempTexPath = texPath;
    tempTexPath += ".tmp";
    auto tempMatPath = matPath;
    tempMatPath += ".tmp";
    EXPECT_TRUE(!std::filesystem::exists(tempMeshPath));
    EXPECT_TRUE(!std::filesystem::exists(tempTexPath));
    EXPECT_TRUE(!std::filesystem::exists(tempMatPath));
}

} // namespace

TEST(ImporterTexturedMaterialIntegration, SourceMaterialStatesAndExtensionsReachSidecars) {
    auto temp = duct::tests::TempDir::Create("material_states");
    ASSERT_TRUE(temp.IsOk());
    const auto& directory = temp.Unwrap().Path();
    const auto model = directory / "model.glb";
    WriteMinimalGlbWithTexture(model, "orm.bmp", {1, 1, 1, 1});
    WriteMinimalBmp(directory / "orm.bmp", 2, 2, 80, 128, 255);
    // Keep the real glTF/Assimp path; only replace the material JSON in this small fixture.
    const auto original = ReadBinaryFile(model);
    std::uint32_t jsonSize = 0;
    std::memcpy(&jsonSize, original.data() + 12, 4);
    std::string json(reinterpret_cast<const char*>(original.data() + 20), jsonSize);
    const auto start = json.find("\"materials\":[");
    const auto end = json.find("],\"textures\"", start);
    ASSERT_NE(start, std::string::npos);
    ASSERT_NE(end, std::string::npos);
    for (const auto mode : {std::string{"OPAQUE"}, std::string{"MASK"}, std::string{"BLEND"}}) {
        for (const int strength : {2, 4, 8, 16}) {
            SCOPED_TRACE(mode + std::to_string(strength));
            const std::string material =
                "\"materials\":[{\"pbrMetallicRoughness\":{\"metallicRoughnessTexture\":{\"index\":"
                "0}},"
                "\"occlusionTexture\":{\"index\":0,\"strength\":0.4},\"emissiveFactor\":[1,1,1],"
                "\"alphaMode\":\"" +
                mode +
                "\",\"alphaCutoff\":0.3,\"doubleSided\":true,"
                "\"extensions\":{\"KHR_materials_emissive_strength\":{\"emissiveStrength\":" +
                std::to_string(strength) +
                "},"
                "\"KHR_materials_transmission\":{\"transmissionFactor\":0.5}}}";
            auto source = json;
            source.replace(start, end - start, material);
            source.insert(1, "\"extensionsUsed\":[\"KHR_materials_emissive_strength\",\"KHR_"
                             "materials_transmission\"],");
            WriteGlb(model, source, MakeTriangleBin());
            auto imported = duct::asset_importer::ImportMesh(model);
            ASSERT_TRUE(imported.IsOk()) << imported.GetError().Message();
            auto database = duct::asset_database::CreateDatabase(directory);
            ASSERT_TRUE(database.IsOk());
            auto sidecars = duct::asset_importer::BuildSidecarOutputs(
                imported.Unwrap(), model, directory / "model.ductmesh",
                duct::core::Sha256(ReadBinaryFile(model)),
                duct::asset_importer::kDefaultImporterProfile, database.Unwrap());
            ASSERT_TRUE(sidecars.IsOk()) << sidecars.GetError().Message();
            std::size_t textureCount = 0;
            bool sawMaterial = false;
            for (const auto& plan : sidecars.Unwrap().plans) {
                if (plan.finalPath.extension() == ".ducttex") {
                    ++textureCount;
                }
                if (plan.finalPath.extension() != ".ductmat") {
                    continue;
                }
                const auto usedMaterialPath = RequireSidecarOutputPath(
                    directory / "model.ductmesh",
                    imported.Unwrap().mesh.GetSubMeshes()[0].materialSlot, "material");
                if (plan.finalPath != usedMaterialPath) {
                    continue;
                }
                sawMaterial = true;
                auto loaded =
                    duct::resource::Traits<duct::resource::MaterialResource>::LoadFromBytes(
                        plan.Bytes());
                ASSERT_TRUE(loaded.IsOk());
                const auto& value = loaded.Unwrap();
                EXPECT_EQ(value.GetAlphaMode(),
                          mode == "MASK"    ? duct::resource::MaterialAlphaMode::Mask
                          : mode == "BLEND" ? duct::resource::MaterialAlphaMode::Blend
                                            : duct::resource::MaterialAlphaMode::Opaque);
                EXPECT_FLOAT_EQ(value.GetAlphaCutoff(), 0.3F);
                EXPECT_TRUE(value.IsDoubleSided());
                EXPECT_FLOAT_EQ(value.GetEmissiveFactor().x, static_cast<float>(strength));
                EXPECT_FALSE(value.GetOcclusionMap().IsNull());
                EXPECT_EQ(value.GetOcclusionMap().assetId, value.GetMetallicRoughnessMap().assetId);
                EXPECT_FLOAT_EQ(value.GetOcclusionStrength(), 0.4F);
                for (const auto& info : sidecars.Unwrap().assetInfos) {
                    if (info.outputPath != usedMaterialPath) {
                        continue;
                    }
                    ASSERT_EQ(info.dependencies.size(), 2U);
                    EXPECT_EQ(info.dependencies[0].usage,
                              duct::resource::ManifestDependencyUsage::MetallicRoughness);
                    EXPECT_EQ(info.dependencies[1].usage,
                              duct::resource::ManifestDependencyUsage::Occlusion);
                    EXPECT_EQ(info.dependencies[0].toAssetId,
                              value.GetMetallicRoughnessMap().assetId);
                    EXPECT_EQ(info.dependencies[1].toAssetId, value.GetOcclusionMap().assetId);
                }
            }
            EXPECT_TRUE(sawMaterial);
            EXPECT_EQ(textureCount, 1U);
            ASSERT_EQ(sidecars.Unwrap().warnings.size(), 2U);
            EXPECT_NE(
                sidecars.Unwrap().warnings[1].find("2x2 are not multiples of 4; keeping RGBA8"),
                std::string::npos);
            EXPECT_NE(sidecars.Unwrap().warnings[0].find("KHR_materials_transmission"),
                      std::string::npos);
        }
    }
}

TEST(ImporterTexturedMaterialIntegration, SamplingMetadataSurvivesGltfAndSidecars) {
    auto temp = duct::tests::TempDir::Create("texture_sampling");
    ASSERT_TRUE(temp.IsOk());
    const auto& directory = temp.Unwrap().Path();
    const auto model = directory / "sampling.glb";
    WriteMinimalBmp(directory / "tex.bmp", 4, 4, 128, 128, 255);
    WriteMinimalGlbWithTexture(model, "tex.bmp", {1, 1, 1, 1});
    const auto original = ReadBinaryFile(model);
    std::uint32_t jsonSize = 0;
    std::memcpy(&jsonSize, original.data() + 12, 4);
    const std::string json(reinterpret_cast<const char*>(original.data() + 20), jsonSize);
    const auto start = json.find("\"materials\":[");
    const auto end = json.find("],\"textures\"", start);
    ASSERT_NE(start, std::string::npos);
    ASSERT_NE(end, std::string::npos);
    struct Case {
        int wrapS;
        int wrapT;
        int filter;
        duct::resource::TextureWrap u;
        duct::resource::TextureWrap v;
        duct::resource::TextureMinFilter min;
    };
    const std::array cases{
        Case{10497, 10497, 9728, duct::resource::TextureWrap::Repeat,
             duct::resource::TextureWrap::Repeat, duct::resource::TextureMinFilter::Nearest},
        Case{33071, 33071, 9729, duct::resource::TextureWrap::Clamp,
             duct::resource::TextureWrap::Clamp, duct::resource::TextureMinFilter::Linear},
        Case{33648, 33648, 9984, duct::resource::TextureWrap::Mirror,
             duct::resource::TextureWrap::Mirror,
             duct::resource::TextureMinFilter::NearestMipmapNearest},
        Case{10497, 33071, 9985, duct::resource::TextureWrap::Repeat,
             duct::resource::TextureWrap::Clamp,
             duct::resource::TextureMinFilter::LinearMipmapNearest},
        Case{33648, 10497, 9986, duct::resource::TextureWrap::Mirror,
             duct::resource::TextureWrap::Repeat,
             duct::resource::TextureMinFilter::NearestMipmapLinear},
        Case{33071, 33648, 9987, duct::resource::TextureWrap::Clamp,
             duct::resource::TextureWrap::Mirror,
             duct::resource::TextureMinFilter::LinearMipmapLinear}};
    for (const auto& test : cases) {
        SCOPED_TRACE(test.filter);
        auto source = json;
        source.replace(
            start, end - start,
            R"("materials":[{"pbrMetallicRoughness":{"baseColorTexture":{"index":0,"texCoord":1,"extensions":{"KHR_texture_transform":{"offset":[0.2,0.3],"rotation":0.7,"scale":[2,3]}}}}})");
        source.insert(
            1, "\"extensionsUsed\":[\"KHR_texture_transform\"],\"samplers\":[{\"wrapS\":" +
                   std::to_string(test.wrapS) + ",\"wrapT\":" + std::to_string(test.wrapT) +
                   ",\"magFilter\":9728,\"minFilter\":" + std::to_string(test.filter) + "}],");
        const auto texture = source.find("\"textures\":[{\"source\":0}");
        ASSERT_NE(texture, std::string::npos);
        source.replace(texture, std::string("\"textures\":[{\"source\":0}").size(),
                       "\"textures\":[{\"source\":0,\"sampler\":0}");
        WriteGlb(model, source, MakeTriangleBin());
        auto imported = duct::asset_importer::ImportMesh(model);
        ASSERT_TRUE(imported.IsOk()) << imported.GetError().Message();
        auto database = duct::asset_database::CreateDatabase(directory);
        ASSERT_TRUE(database.IsOk());
        auto outputs = duct::asset_importer::BuildSidecarOutputs(
            imported.Unwrap(), model, directory / "sampling.ductmesh",
            duct::core::Sha256(ReadBinaryFile(model)),
            duct::asset_importer::kDefaultImporterProfile, database.Unwrap());
        ASSERT_TRUE(outputs.IsOk()) << outputs.GetError().Message();
        bool sawMaterial = false;
        for (const auto& plan : outputs.Unwrap().plans) {
            if (plan.finalPath !=
                RequireSidecarOutputPath(directory / "sampling.ductmesh",
                                         imported.Unwrap().mesh.GetSubMeshes()[0].materialSlot,
                                         "material"))
                continue;
            auto material = duct::resource::Traits<duct::resource::MaterialResource>::LoadFromBytes(
                plan.Bytes());
            ASSERT_TRUE(material.IsOk());
            const auto& sampling = material.Unwrap().TextureRefs()[0].binding->sampling;
            EXPECT_EQ(sampling.sampler.wrapU, test.u);
            EXPECT_EQ(sampling.sampler.wrapV, test.v);
            EXPECT_EQ(sampling.sampler.magFilter, duct::resource::TextureFilter::Nearest);
            EXPECT_EQ(sampling.sampler.minFilter, test.min);
            EXPECT_EQ(sampling.texCoord, 1U);
            EXPECT_NEAR(sampling.transform.offset.x, 0.2F, 1e-5F);
            EXPECT_NEAR(sampling.transform.offset.y, 0.3F, 1e-5F);
            EXPECT_NEAR(sampling.transform.rotation, 0.7F, 1e-5F);
            EXPECT_NEAR(sampling.transform.scale.x, 2, 1e-5F);
            EXPECT_NEAR(sampling.transform.scale.y, 3, 1e-5F);
            sawMaterial = true;
        }
        EXPECT_TRUE(sawMaterial);
        EXPECT_TRUE(outputs.Unwrap().warnings.empty());
    }
}

TEST(ImporterTexturedMaterialIntegration,
     TextureTransformOverrideTakesPrecedenceOverOrdinaryUvSource) {
    auto temp = duct::tests::TempDir::Create("uv_override");
    ASSERT_TRUE(temp.IsOk());
    const auto& directory = temp.Unwrap().Path();
    const auto model = directory / "model.glb";
    WriteMinimalBmp(directory / "tex.bmp", 2, 2, 128, 128, 255);
    WriteMinimalGlbWithTexture(model, "tex.bmp", {1, 1, 1, 1});
    auto original = ReadBinaryFile(model);
    std::uint32_t jsonSize = 0;
    std::memcpy(&jsonSize, original.data() + 12, 4);
    const std::string json(reinterpret_cast<const char*>(original.data() + 20), jsonSize);
    struct Case {
        bool present;
        unsigned texCoord;
    };
    for (const auto test : {Case{false, 0}, Case{true, 0}, Case{true, 1}, Case{true, 2}}) {
        SCOPED_TRACE(test.present);
        SCOPED_TRACE(test.texCoord);
        auto source = json;
        const std::string texture = R"("baseColorTexture":{"index":0})";
        const auto textureAt = source.find(texture);
        ASSERT_NE(textureAt, std::string::npos);
        source.replace(
            textureAt, texture.size(),
            std::string(
                R"("baseColorTexture":{"index":0,"texCoord":0,"extensions":{"KHR_texture_transform":{"offset":[0.2,0.3],"rotation":0.7,"scale":[2,3])") +
                (test.present ? ",\"texCoord\":" + std::to_string(test.texCoord) + "}}}" : "}}}"));
        const auto materialAt = source.find(R"("materials":[{)");
        ASSERT_NE(materialAt, std::string::npos);
        source.insert(materialAt + std::string(R"("materials":[{)").size(),
                      R"("name":"OverrideMaterial",)");
        source.insert(1, R"("extensionsUsed":["KHR_texture_transform"],)");
        WriteGlb(model, source, MakeTriangleBin());
        auto imported = duct::asset_importer::ImportMesh(model);
        ASSERT_TRUE(imported.IsOk()) << imported.GetError().Message();
        auto database = duct::asset_database::CreateDatabase(directory);
        ASSERT_TRUE(database.IsOk());
        auto outputs = duct::asset_importer::BuildSidecarOutputs(
            imported.Unwrap(), model, directory / "model.ductmesh",
            duct::core::Sha256(ReadBinaryFile(model)),
            duct::asset_importer::kDefaultImporterProfile, database.Unwrap());
        ASSERT_TRUE(outputs.IsOk()) << outputs.GetError().Message();
        for (const auto& warning : outputs.Unwrap().warnings) {
            EXPECT_EQ(warning.find("KHR_texture_transform.texCoord="), std::string::npos);
        }
        if (test.texCoord >= 2) {
            ASSERT_EQ(outputs.Unwrap().warnings.size(), 2U);
            EXPECT_NE(outputs.Unwrap().warnings[1].find("are not multiples of 4; keeping RGBA8"),
                      std::string::npos);
            EXPECT_NE(outputs.Unwrap().warnings[0].find("TEXCOORD_2"), std::string::npos);
        } else {
            ASSERT_EQ(outputs.Unwrap().warnings.size(), 1U);
            EXPECT_NE(outputs.Unwrap().warnings[0].find("are not multiples of 4; keeping RGBA8"),
                      std::string::npos);
        }
        bool checked = false;
        const auto path = RequireSidecarOutputPath(
            directory / "model.ductmesh", imported.Unwrap().mesh.GetSubMeshes()[0].materialSlot,
            "material");
        for (const auto& plan : outputs.Unwrap().plans) {
            if (plan.finalPath != path)
                continue;
            auto material = duct::resource::Traits<duct::resource::MaterialResource>::LoadFromBytes(
                plan.Bytes());
            ASSERT_TRUE(material.IsOk());
            const auto& sampling = material.Unwrap().TextureRefs()[0].binding->sampling;
            EXPECT_EQ(sampling.texCoord, test.present && test.texCoord < 2 ? test.texCoord : 0U);
            EXPECT_NEAR(sampling.transform.offset.x, 0.2F, 1e-5F);
            EXPECT_NEAR(sampling.transform.offset.y, 0.3F, 1e-5F);
            EXPECT_NEAR(sampling.transform.rotation, 0.7F, 1e-5F);
            EXPECT_NEAR(sampling.transform.scale.x, 2, 1e-5F);
            EXPECT_NEAR(sampling.transform.scale.y, 3, 1e-5F);
            checked = true;
        }
        EXPECT_TRUE(checked);
    }
}

TEST(ImporterTexturedMaterialIntegration, RunsAllCases) {
    const std::string importerExe = ReadImporterExeEnv();
    ASSERT_FALSE(importerExe.empty()) << "DUCT_TEST_IMPORTER_EXE must point to duct_asset_importer";
    gImporterExe = importerExe;
    ASSERT_TRUE(std::filesystem::exists(gImporterExe)) << gImporterExe.string();

    {
        SCOPED_TRACE("I1 ImportWithTextureProducesSidecars");
        TestImportWithTextureProducesSidecars();
    }
    {
        SCOPED_TRACE("I2 DuctTextureValid");
        TestDuctTextureValid();
    }
    {
        SCOPED_TRACE("I3 DuctMaterialValid");
        TestDuctMaterialValid();
    }
    {
        SCOPED_TRACE("I3b FourTextureRolesAndPbrFactorsImported");
        TestFourTextureRolesAndPbrFactorsImported();
    }
    {
        SCOPED_TRACE("I4 NoTextureUriProducesNullAlbedo");
        TestNoTextureUriProducesNullAlbedo();
    }
    {
        SCOPED_TRACE("I5 ResourceRegistryLoadChain");
        TestResourceRegistryLoadChain();
    }
    {
        SCOPED_TRACE("I6 AssetRegistryWithGuidIds");
        TestAssetRegistryWithGuidIds();
    }
    {
        SCOPED_TRACE("I7 ExistingSidecarRejectedWithoutForce");
        TestExistingSidecarRejectedWithoutForce();
    }
    {
        SCOPED_TRACE("ForcePublishesAnotherGeneration");
        TestForcePublishesAnotherGeneration();
    }
    {
        SCOPED_TRACE("I9 UriResolutionSafety");
        TestUriResolutionSafety();
    }
    {
        SCOPED_TRACE("I10 MissingExternalTextureFailsWithoutPartialOutputs");
        TestMissingExternalTextureFailsWithoutPartialOutputs();
    }
    {
        SCOPED_TRACE("I11 UnsupportedTextureUriFailsExplicitly");
        TestUnsupportedTextureUriFailsExplicitly();
    }
    {
        SCOPED_TRACE("I12 EmbeddedTexturePayloadsProduceRoleSidecars");
        TestEmbeddedTexturePayloadsProduceRoleSidecars();
    }
    {
        SCOPED_TRACE("I13 EmbeddedTextureArtifactIdentityUsesPackageBytes");
        TestEmbeddedTextureArtifactIdentityUsesPackageBytes();
    }
    {
        SCOPED_TRACE("I14 EmbeddedRawTextureArtifactIdentityIncludesPackageShape");
        TestEmbeddedRawTextureArtifactIdentityIncludesPackageShape();
    }
    {
        SCOPED_TRACE("I15 UnknownSidecarKindIsExplicitError");
        TestUnknownSidecarKindIsExplicitError();
    }
}
