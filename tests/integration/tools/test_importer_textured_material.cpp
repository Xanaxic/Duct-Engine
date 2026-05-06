#include "engine/core/asset_id.h"
#include "engine/core/io/vfs.h"
#include "engine/resource/asset_registry.h"
#include "engine/resource/resource_registry.h"
#include "engine/resource/resource_traits.h"
#include "engine/resource/resource_types/material_resource.h"
#include "engine/resource/resource_types/mesh_resource.h"
#include "engine/resource/resource_types/texture_resource.h"
#include "tools/asset_importer/imported_asset_ids.h"
#include "tools/asset_importer/material_asset_output.h"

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
               ("duct_test_texmat_" + std::to_string(GetProcessIdForTempDir()) + "_" +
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

// ── Importer runner (same pattern as test_asset_importer_cli.cpp) ──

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
    return RunImporter(
        std::vector<std::string>{"--input", input.string(), "--output", output.string()});
}

// ── Minimal BMP writer ──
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
    assert(f);
    f.write(reinterpret_cast<const char*>(bmp.data()), static_cast<std::streamsize>(bmp.size()));
    assert(f.good());
}

// ── Triangle binary buffer (shared by glTF writers) ──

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

// ── glTF .glb writers ──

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
    assert(f);
    f.write(reinterpret_cast<const char*>(glb.data()), static_cast<std::streamsize>(glb.size()));
    assert(f.good());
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

// ── I1: Minimal gla with external texture → CLI run → exit 0 → all 3 files exist ──

static void TestI1_ImportWithTextureProducesSidecars() {
    auto tempDir = CreateTempDir();
    auto bmpPath = tempDir / "tex.bmp";
    auto glbPath = tempDir / "test.glb";
    auto meshPath = tempDir / "test.ductmesh";

    WriteMinimalBmp(bmpPath, 2, 2, 200, 100, 50);
    WriteMinimalGlbWithTexture(glbPath, "tex.bmp", {0.8f, 0.2f, 0.1f, 1.0f});

    const int exitCode = RunImporter(glbPath, meshPath);
    assert(exitCode == 0);

    // All three output files must exist.
    assert(std::filesystem::exists(meshPath));
    auto texPath = duct::asset_importer::MakeSidecarOutputPath(meshPath, 0, "texture");
    auto matPath = duct::asset_importer::MakeSidecarOutputPath(meshPath, 0, "material");
    assert(std::filesystem::exists(texPath));
    assert(std::filesystem::exists(matPath));

    RemoveTempDir(tempDir);
}

// ── I2: .ducttexture is valid → LoadFromBytes succeeds, w/h > 0, format = SRGB ──

static void TestI2_DuctTextureValid() {
    auto tempDir = CreateTempDir();
    auto bmpPath = tempDir / "tex.bmp";
    auto glbPath = tempDir / "test.glb";
    auto meshPath = tempDir / "test.ductmesh";

    WriteMinimalBmp(bmpPath, 2, 2, 100, 200, 50);
    WriteMinimalGlbWithTexture(glbPath, "tex.bmp", {0.5f, 0.5f, 0.5f, 1.0f});

    const int exitCode = RunImporter(glbPath, meshPath);
    assert(exitCode == 0);

    auto texPath = duct::asset_importer::MakeSidecarOutputPath(meshPath, 0, "texture");
    assert(std::filesystem::exists(texPath));

    auto texBytes = ReadBinaryFile(texPath);
    auto loadResult =
        duct::resource::ResourceTraits<duct::resource::TextureResource>::LoadFromBytes(texBytes);
    assert(loadResult.IsOk());

    auto texture = std::move(loadResult).Unwrap();
    assert(texture.GetWidth() > 0);
    assert(texture.GetHeight() > 0);
    assert(texture.GetFormat() == duct::resource::TextureFormat::R8G8B8A8_SRGB);

    RemoveTempDir(tempDir);
}

// ── I3: .ductmaterial is valid → baseColorFactor matches source values ──

static void TestI3_DuctMaterialValid() {
    auto tempDir = CreateTempDir();
    auto bmpPath = tempDir / "tex.bmp";
    auto glbPath = tempDir / "test.glb";
    auto meshPath = tempDir / "test.ductmesh";

    WriteMinimalBmp(bmpPath, 2, 2, 100, 200, 50);
    const std::array<float, 4> factor = {0.8f, 0.2f, 0.1f, 1.0f};
    WriteMinimalGlbWithTexture(glbPath, "tex.bmp", factor);

    const int exitCode = RunImporter(glbPath, meshPath);
    assert(exitCode == 0);

    auto matPath = duct::asset_importer::MakeSidecarOutputPath(meshPath, 0, "material");
    assert(std::filesystem::exists(matPath));

    auto matBytes = ReadBinaryFile(matPath);
    auto loadResult =
        duct::resource::ResourceTraits<duct::resource::MaterialResource>::LoadFromBytes(matBytes);
    assert(loadResult.IsOk());

    auto material = std::move(loadResult).Unwrap();
    const auto& albedo = material.GetAlbedoFactor();
    assert(albedo.x == factor[0]);
    assert(albedo.y == factor[1]);
    assert(albedo.z == factor[2]);
    assert(albedo.w == factor[3]);

    RemoveTempDir(tempDir);
}

// ── I4: No texture URI in material → albedo AssetId is null ──

static void TestI4_NoTextureUriProducesNullAlbedo() {
    auto tempDir = CreateTempDir();
    auto glbPath = tempDir / "test.glb";
    auto meshPath = tempDir / "test.ductmesh";

    // glTF with a material but no texture/images/textures blocks.
    WriteMinimalGlbNoTexture(glbPath, {0.5f, 0.5f, 0.5f, 1.0f});

    const int exitCode = RunImporter(glbPath, meshPath);
    assert(exitCode == 0);

    assert(std::filesystem::exists(meshPath));
    auto matPath = duct::asset_importer::MakeSidecarOutputPath(meshPath, 0, "material");
    assert(std::filesystem::exists(matPath));

    auto matBytes = ReadBinaryFile(matPath);
    auto loadResult =
        duct::resource::ResourceTraits<duct::resource::MaterialResource>::LoadFromBytes(matBytes);
    assert(loadResult.IsOk());

    auto material = std::move(loadResult).Unwrap();
    // No albedo texture → AssetId should be null.
    assert(material.GetAlbedoMap().IsNull());
    assert(material.GetAlbedoMap().assetId.IsNull());

    RemoveTempDir(tempDir);
}

// ── I5: ResourceRegistry Load chain → Load<MeshResource> + Load<TextureResource> +
//       Load<MaterialResource> all succeed ──

static void TestI5_ResourceRegistryLoadChain() {
    auto tempDir = CreateTempDir();
    auto bmpPath = tempDir / "tex.bmp";
    auto glbPath = tempDir / "test.glb";
    auto meshPath = tempDir / "test.ductmesh";

    WriteMinimalBmp(bmpPath, 2, 2, 200, 100, 50);
    WriteMinimalGlbWithTexture(glbPath, "tex.bmp", {0.8f, 0.2f, 0.1f, 1.0f});

    const int exitCode = RunImporter(glbPath, meshPath);
    assert(exitCode == 0);

    auto texPath = duct::asset_importer::MakeSidecarOutputPath(meshPath, 0, "texture");
    auto matPath = duct::asset_importer::MakeSidecarOutputPath(meshPath, 0, "material");
    assert(std::filesystem::exists(texPath));
    assert(std::filesystem::exists(matPath));

    // Setup VFS.
    duct::io::VFS vfs;
    {
        duct::io::MountDesc mount;
        mount.virtualRoot = "/test/";
        mount.physicalRoot = tempDir;
        auto mountResult = vfs.Mount(mount);
        assert(mountResult.IsOk());
    }

    duct::resource::ResourceRegistry registry(vfs);

    // Load MeshResource.
    {
        auto loadResult = registry.Load<duct::resource::MeshResource>("/test/test.ductmesh");
        assert(loadResult.IsOk());
        auto handle = std::move(loadResult).Unwrap();
        auto getResult = registry.Get<duct::resource::MeshResource>(handle);
        assert(getResult.IsOk());
        auto& mesh = std::move(getResult).Unwrap().get();
        assert(mesh.GetVertexCount() > 0);
        assert(mesh.GetIndexCount() > 0);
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
        assert(loadResult.IsOk());
        auto handle = std::move(loadResult).Unwrap();
        auto getResult = registry.Get<duct::resource::TextureResource>(handle);
        assert(getResult.IsOk());
        auto& tex = std::move(getResult).Unwrap().get();
        assert(tex.GetWidth() > 0);
        assert(tex.GetHeight() > 0);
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
        assert(loadResult.IsOk());
        auto handle = std::move(loadResult).Unwrap();
        auto getResult = registry.Get<duct::resource::MaterialResource>(handle);
        assert(getResult.IsOk());
    }

    RemoveTempDir(tempDir);
}

// ── I6: AssetRegistry + deterministic IDs → Register paths with MakeImportedAssetId
//       → GetPath / GetRegisteredTypeHash work ──

static void TestI6_AssetRegistryWithDeterministicIds() {
    std::string meshPathStr = "model.ductmesh";

    // Compute deterministic AssetIds using MakeImportedAssetId.
    auto meshId = duct::asset_importer::MakeImportedAssetId(meshPathStr, "mesh", 0);
    auto texId = duct::asset_importer::MakeImportedAssetId(meshPathStr, "albedo_texture", 0);
    auto matId = duct::asset_importer::MakeImportedAssetId(meshPathStr, "material", 0);

    // IDs must be non-null and distinct.
    assert(!meshId.IsNull());
    assert(!texId.IsNull());
    assert(!matId.IsNull());
    assert(!(meshId == texId));
    assert(!(meshId == matId));
    assert(!(texId == matId));

    // Deterministic: same inputs → same IDs.
    auto meshId2 = duct::asset_importer::MakeImportedAssetId(meshPathStr, "mesh", 0);
    assert(meshId2 == meshId);

    // Path separators are normalized before hashing so Windows and POSIX-style outputs agree.
    auto slashPathId =
        duct::asset_importer::MakeImportedAssetId("assets/model.ductmesh", "mesh", 0);
    auto backslashPathId =
        duct::asset_importer::MakeImportedAssetId("assets\\model.ductmesh", "mesh", 0);
    assert(slashPathId == backslashPathId);

    // Type hashes from ResourceTraits.
    auto meshHash = duct::resource::ResourceTraits<duct::resource::MeshResource>::GetTypeHash();
    auto texHash = duct::resource::ResourceTraits<duct::resource::TextureResource>::GetTypeHash();
    auto matHash = duct::resource::ResourceTraits<duct::resource::MaterialResource>::GetTypeHash();

    // Register in AssetRegistry.
    duct::resource::AssetRegistry registry;
    {
        auto r = registry.RegisterAsset(meshId, "/assets/model.ductmesh", meshHash);
        assert(r.IsOk());
    }
    {
        auto r = registry.RegisterAsset(texId, "/assets/model_0.ducttexture", texHash);
        assert(r.IsOk());
    }
    {
        auto r = registry.RegisterAsset(matId, "/assets/model_0.ductmaterial", matHash);
        assert(r.IsOk());
    }
    assert(registry.GetEntryCount() == 3);

    // Verify GetPath returns correct paths.
    {
        auto pathResult = registry.GetPath(meshId);
        assert(pathResult.IsOk());
        std::string_view p = std::move(pathResult).Unwrap();
        assert(p == "/assets/model.ductmesh");
    }
    {
        auto pathResult = registry.GetPath(texId);
        assert(pathResult.IsOk());
        std::string_view p = std::move(pathResult).Unwrap();
        assert(p == "/assets/model_0.ducttexture");
    }
    {
        auto pathResult = registry.GetPath(matId);
        assert(pathResult.IsOk());
        std::string_view p = std::move(pathResult).Unwrap();
        assert(p == "/assets/model_0.ductmaterial");
    }

    // Verify GetRegisteredTypeHash returns correct type hashes.
    {
        auto hashResult = registry.GetRegisteredTypeHash(meshId);
        assert(hashResult.IsOk());
        assert(std::move(hashResult).Unwrap() == meshHash);
    }
    {
        auto hashResult = registry.GetRegisteredTypeHash(texId);
        assert(hashResult.IsOk());
        assert(std::move(hashResult).Unwrap() == texHash);
    }
    {
        auto hashResult = registry.GetRegisteredTypeHash(matId);
        assert(hashResult.IsOk());
        assert(std::move(hashResult).Unwrap() == matHash);
    }
}

// ── I7: Existing sidecar rejected without --force → pre-create one sidecar,
//       CLI exits non-zero, no new partial/output files ──

static void TestI7_ExistingSidecarRejectedWithoutForce() {
    auto tempDir = CreateTempDir();
    auto bmpPath = tempDir / "tex.bmp";
    auto glbPath = tempDir / "test.glb";
    auto meshPath = tempDir / "output.ductmesh";

    WriteMinimalBmp(bmpPath, 2, 2, 200, 100, 50);
    WriteMinimalGlbWithTexture(glbPath, "tex.bmp", {0.8f, 0.2f, 0.1f, 1.0f});

    // Pre-create one sidecar file with junk content.
    auto texPath = duct::asset_importer::MakeSidecarOutputPath(meshPath, 0, "texture");
    {
        std::ofstream f(texPath);
        f << "existing_sidecar";
    }

    const int exitCode = RunImporter(glbPath, meshPath);
    assert(exitCode != 0);

    // Sidecar should still contain junk (not overwritten).
    {
        std::ifstream existing(texPath);
        std::string content;
        existing >> content;
        assert(content == "existing_sidecar");
    }

    // Mesh output should not exist (importer exited non-zero before writing).
    assert(!std::filesystem::exists(meshPath));

    // No .tmp files left behind.
    auto tempMeshPath = meshPath;
    tempMeshPath += ".tmp";
    auto tempTexPath = texPath;
    tempTexPath += ".tmp";
    auto tempMatPath = duct::asset_importer::MakeSidecarOutputPath(meshPath, 0, "material");
    tempMatPath += ".tmp";
    assert(!std::filesystem::exists(tempMeshPath));
    assert(!std::filesystem::exists(tempTexPath));
    assert(!std::filesystem::exists(tempMatPath));

    RemoveTempDir(tempDir);
}

// ── I8: --force overwrites all outputs → pre-create mesh + all sidecars with junk
//       content, run importer with --force, all files replaced with valid data ──

static void TestI8_ForceOverwritesAllOutputs() {
    auto tempDir = CreateTempDir();
    auto bmpPath = tempDir / "tex.bmp";
    auto glbPath = tempDir / "test.glb";
    auto meshPath = tempDir / "output.ductmesh";

    WriteMinimalBmp(bmpPath, 2, 2, 200, 100, 50);
    WriteMinimalGlbWithTexture(glbPath, "tex.bmp", {0.8f, 0.2f, 0.1f, 1.0f});

    auto texPath = duct::asset_importer::MakeSidecarOutputPath(meshPath, 0, "texture");
    auto matPath = duct::asset_importer::MakeSidecarOutputPath(meshPath, 0, "material");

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
    const int exitCode = RunImporter(std::vector<std::string>{
        "--input", glbPath.string(), "--output", meshPath.string(), "--force"});
    assert(exitCode == 0);

    // All files should now be valid (LoadFromBytes succeeds for each).
    {
        auto bytes = ReadBinaryFile(meshPath);
        auto result =
            duct::resource::ResourceTraits<duct::resource::MeshResource>::LoadFromBytes(bytes);
        assert(result.IsOk());
    }
    {
        auto bytes = ReadBinaryFile(texPath);
        auto result =
            duct::resource::ResourceTraits<duct::resource::TextureResource>::LoadFromBytes(bytes);
        assert(result.IsOk());
    }
    {
        auto bytes = ReadBinaryFile(matPath);
        auto result =
            duct::resource::ResourceTraits<duct::resource::MaterialResource>::LoadFromBytes(bytes);
        assert(result.IsOk());
    }

    RemoveTempDir(tempDir);
}

// ── I9: URI scheme / path traversal safety → ResolveTextureUriToFile rejects
//       malicious URIs ──

static void TestI9_UriResolutionSafety() {
    auto tempDir = CreateTempDir();
    auto dummyFile = tempDir / "dummy.gltf";
    {
        std::ofstream f(dummyFile);
        f << "dummy";
    }

    // Reject data: URIs.
    {
        auto result =
            duct::asset_importer::ResolveTextureUriToFile(dummyFile, "data:image/png;base64,abc");
        assert(result.IsErr());
        assert(std::string(result.GetMessage()).find("data: URIs") != std::string::npos);
    }

    // Reject embedded texture references (e.g. "*0").
    {
        auto result = duct::asset_importer::ResolveTextureUriToFile(dummyFile, "*0");
        assert(result.IsErr());
    }

    // Reject absolute paths.
    {
        auto result = duct::asset_importer::ResolveTextureUriToFile(dummyFile, "/etc/passwd");
        assert(result.IsErr());
    }

    // Reject path traversal.
    {
        auto result = duct::asset_importer::ResolveTextureUriToFile(dummyFile, "../outside.bmp");
        assert(result.IsErr());
    }

    // Reject percent-encoded traversal.
    {
        auto result =
            duct::asset_importer::ResolveTextureUriToFile(dummyFile, "%2e%2e/outside.bmp");
        assert(result.IsErr());
    }

    // Reject URI schemes like http://.
    {
        auto result =
            duct::asset_importer::ResolveTextureUriToFile(dummyFile, "http://evil.com/texture.png");
        assert(result.IsErr());
    }

    // Reject empty URI.
    {
        auto result = duct::asset_importer::ResolveTextureUriToFile(dummyFile, "");
        assert(result.IsErr());
    }

    RemoveTempDir(tempDir);
}

static void TestI11_UnsupportedTextureUriProducesNullAlbedoMaterial() {
    auto tempDir = CreateTempDir();
    auto inputPath = tempDir / "test.glb";
    auto meshPath = tempDir / "test.ductmesh";

    for (const auto& uri : {std::string{"data:image/png;base64,abc"}, std::string{"*0"}}) {
        duct::asset_importer::MeshImportResult importResult{duct::resource::MeshResource(
            std::vector<duct::resource::StaticMeshVertex>{
                {{0.0f, 0.0f, 0.0f}, {0, 0, 1}, {0, 0}, {1, 0, 0, 1}},
                {{1.0f, 0.0f, 0.0f}, {0, 0, 1}, {1, 0}, {1, 0, 0, 1}},
                {{0.0f, 1.0f, 0.0f}, {0, 0, 1}, {0, 1}, {1, 0, 0, 1}},
            },
            std::vector<std::uint32_t>{0, 1, 2},
            std::vector<duct::resource::MeshResource::SubMesh>{{0, 3, 0}})};
        importResult.materialSlotCount = 1;
        duct::asset_importer::MaterialSlotInfo slot;
        slot.materialSlot = 0;
        slot.albedoTextureUri = uri;
        slot.baseColorFactor = {0.25f, 0.5f, 0.75f, 1.0f};
        importResult.materialSlots.push_back(std::move(slot));

        auto sidecarResult =
            duct::asset_importer::BuildSidecarOutputs(importResult, inputPath, meshPath);
        assert(sidecarResult.IsOk());
        auto sidecars = std::move(sidecarResult).Unwrap();
        assert(sidecars.plans.size() == 1);
        assert(sidecars.assetInfos.size() == 1);
        assert(sidecars.assetInfos[0].kind == "material");
        assert(!sidecars.warnings.empty());

        auto loadResult =
            duct::resource::ResourceTraits<duct::resource::MaterialResource>::LoadFromBytes(
                sidecars.plans[0].bytes);
        assert(loadResult.IsOk());
        auto material = std::move(loadResult).Unwrap();
        assert(material.GetAlbedoMap().assetId.IsNull());
    }

    RemoveTempDir(tempDir);
}

// ── I10: Missing external texture is a hard import failure, not a null-albedo fallback ──

static void TestI10_MissingExternalTextureFailsWithoutPartialOutputs() {
    auto tempDir = CreateTempDir();
    auto glbPath = tempDir / "test.glb";
    auto meshPath = tempDir / "test.ductmesh";

    WriteMinimalGlbWithTexture(glbPath, "missing.bmp", {0.8f, 0.2f, 0.1f, 1.0f});

    const int exitCode = RunImporter(glbPath, meshPath);
    assert(exitCode != 0);

    auto texPath = duct::asset_importer::MakeSidecarOutputPath(meshPath, 0, "texture");
    auto matPath = duct::asset_importer::MakeSidecarOutputPath(meshPath, 0, "material");
    assert(!std::filesystem::exists(meshPath));
    assert(!std::filesystem::exists(texPath));
    assert(!std::filesystem::exists(matPath));

    auto tempMeshPath = meshPath;
    tempMeshPath += ".tmp";
    auto tempTexPath = texPath;
    tempTexPath += ".tmp";
    auto tempMatPath = matPath;
    tempMatPath += ".tmp";
    assert(!std::filesystem::exists(tempMeshPath));
    assert(!std::filesystem::exists(tempTexPath));
    assert(!std::filesystem::exists(tempMatPath));

    RemoveTempDir(tempDir);
}

} // namespace

auto main(int argc, char** argv) -> int {
    assert(argc == 2);
    gImporterExe = argv[1];
    assert(std::filesystem::exists(gImporterExe));

    TestI1_ImportWithTextureProducesSidecars();
    TestI2_DuctTextureValid();
    TestI3_DuctMaterialValid();
    TestI4_NoTextureUriProducesNullAlbedo();
    TestI5_ResourceRegistryLoadChain();
    TestI6_AssetRegistryWithDeterministicIds();
    TestI7_ExistingSidecarRejectedWithoutForce();
    TestI8_ForceOverwritesAllOutputs();
    TestI9_UriResolutionSafety();
    TestI10_MissingExternalTextureFailsWithoutPartialOutputs();
    TestI11_UnsupportedTextureUriProducesNullAlbedoMaterial();
    return 0;
}
