#include "engine/core/identity/asset_id.h"
#include "engine/core/identity/guid.h"
#include "engine/core/io/vfs.h"
#include "engine/resource/asset_manifest.h"
#include "engine/resource/asset_registry.h"
#include "engine/resource/resource_load_request.h"
#include "engine/resource/resource_ref_resolve.h"
#include "engine/resource/resource_registry.h"
#include "engine/resource/resource_traits.h"
#include "engine/resource/resource_types/material_resource.h"
#include "engine/resource/resource_types/mesh_resource.h"
#include "engine/resource/resource_types/texture_resource.h"
#include "tools/asset_importer/material_asset_output.h"
#include "tools/asset_manifest_io/asset_manifest_json.h"

#include <algorithm>
#include <array>
#include <cassert>
#include <cstdint>
#include <cstdio>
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

using duct::resource::ManifestAssetKind;
using MaterialType = duct::resource::MaterialResource;
using MeshType = duct::resource::MeshResource;
using TextureType = duct::resource::TextureResource;

std::filesystem::path gImporterExe;

struct ImportedAssetSet {
    std::filesystem::path inputDir;
    std::filesystem::path outputDir;
    std::filesystem::path glbPath;
    std::filesystem::path meshPath;
    std::string manifestVfsPath;
    std::string vfsRoot;
};

struct LoadedResourceSet {
    duct::resource::ResourceHandle<MeshType> mesh;
    duct::resource::ResourceHandle<TextureType> texture;
    duct::resource::ResourceHandle<MaterialType> material;
};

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
               ("duct_test_e2eload_" + std::to_string(GetProcessIdForTempDir()) + "_" +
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

void RemoveImportedAssetSet(const ImportedAssetSet& imported) {
    RemoveTempDir(imported.inputDir);
    RemoveTempDir(imported.outputDir);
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

void WriteBinaryFile(const std::filesystem::path& path, std::span<const std::byte> bytes) {
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    assert(file);
    file.write(reinterpret_cast<const char*>(bytes.data()),
               static_cast<std::streamsize>(bytes.size()));
    assert(file.good());
}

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

void WriteMinimalBmp(const std::filesystem::path& path, int width, int height, unsigned char red,
                     unsigned char green, unsigned char blue) {
    const int rowPadded = (width * 3 + 3) & ~3;
    const int pixelDataSize = rowPadded * height;
    const int fileSize = 14 + 40 + pixelDataSize;

    auto w8 = [](std::vector<unsigned char>& out, unsigned char value) { out.push_back(value); };
    auto w16 = [&](std::vector<unsigned char>& out, unsigned short value) {
        w8(out, static_cast<unsigned char>(value & 0xFF));
        w8(out, static_cast<unsigned char>((value >> 8) & 0xFF));
    };
    auto w32 = [&](std::vector<unsigned char>& out, unsigned int value) {
        w8(out, static_cast<unsigned char>(value & 0xFF));
        w8(out, static_cast<unsigned char>((value >> 8) & 0xFF));
        w8(out, static_cast<unsigned char>((value >> 16) & 0xFF));
        w8(out, static_cast<unsigned char>((value >> 24) & 0xFF));
    };

    std::vector<unsigned char> bmp;
    bmp.reserve(static_cast<std::size_t>(fileSize));
    w8(bmp, 'B');
    w8(bmp, 'M');
    w32(bmp, static_cast<unsigned int>(fileSize));
    w16(bmp, 0);
    w16(bmp, 0);
    w32(bmp, 54);
    w32(bmp, 40);
    w32(bmp, static_cast<unsigned int>(width));
    w32(bmp, static_cast<unsigned int>(height));
    w16(bmp, 1);
    w16(bmp, 24);
    w32(bmp, 0);
    w32(bmp, static_cast<unsigned int>(pixelDataSize));
    w32(bmp, 2835);
    w32(bmp, 2835);
    w32(bmp, 0);
    w32(bmp, 0);

    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            w8(bmp, blue);
            w8(bmp, green);
            w8(bmp, red);
        }
        for (int p = width * 3; p < rowPadded; ++p) {
            w8(bmp, 0);
        }
    }

    std::ofstream file(path, std::ios::out | std::ios::binary | std::ios::trunc);
    assert(file);
    file.write(reinterpret_cast<const char*>(bmp.data()), static_cast<std::streamsize>(bmp.size()));
    assert(file.good());
}

auto MakeTriangleBin() -> std::vector<std::byte> {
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

void WriteGlb(const std::filesystem::path& path, const std::string& json,
              const std::vector<std::byte>& bin) {
    std::string paddedJson = json;
    while (paddedJson.size() % 4u != 0) {
        paddedJson += ' ';
    }

    std::vector<std::byte> glb;
    auto w32 = [&](std::uint32_t value) {
        glb.push_back(static_cast<std::byte>(value & 0xFFu));
        glb.push_back(static_cast<std::byte>((value >> 8u) & 0xFFu));
        glb.push_back(static_cast<std::byte>((value >> 16u) & 0xFFu));
        glb.push_back(static_cast<std::byte>((value >> 24u) & 0xFFu));
    };

    const std::uint32_t jsonChunkLen = static_cast<std::uint32_t>(paddedJson.size());
    const std::uint32_t binChunkLen = static_cast<std::uint32_t>(bin.size());
    const std::uint32_t totalLen = 12u + 8u + jsonChunkLen + 8u + binChunkLen;

    w32(0x46546C67);
    w32(2);
    w32(totalLen);
    w32(jsonChunkLen);
    w32(0x4E4F534A);
    for (char ch : paddedJson) {
        glb.push_back(static_cast<std::byte>(ch));
    }
    w32(binChunkLen);
    w32(0x004E4942);
    glb.insert(glb.end(), bin.begin(), bin.end());

    WriteBinaryFile(path, std::span<const std::byte>{glb.data(), glb.size()});
}

void WriteMinimalGlbWithTexture(const std::filesystem::path& path, const std::string& textureUri,
                                const std::array<float, 4>& baseColorFactor) {
    std::string json;
    json += R"({"asset":{"version":"2.0"},"scene":0,"scenes":[{"nodes":[0]}],)";
    json += R"("nodes":[{"mesh":0}],"meshes":[{"primitives":[{"attributes":)";
    json += R"({"POSITION":0},"indices":1,"material":0}]}],)";
    json += R"("materials":[{"pbrMetallicRoughness":{"baseColorFactor":[)";
    for (std::size_t i = 0; i < baseColorFactor.size(); ++i) {
        if (i > 0) {
            json += ',';
        }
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
        if (i > 0) {
            json += ',';
        }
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

auto ImportTexturedGlb(std::string_view name, std::string_view vfsRoot) -> ImportedAssetSet {
    ImportedAssetSet imported;
    imported.inputDir = CreateTempDir();
    imported.outputDir = imported.inputDir;
    imported.vfsRoot = std::string(vfsRoot);

    const auto bmpPath = imported.inputDir / "tex.bmp";
    imported.glbPath = imported.inputDir / (std::string(name) + ".glb");
    imported.meshPath = imported.outputDir / (std::string(name) + ".ductmesh");
    imported.manifestVfsPath = imported.vfsRoot + "/" + std::string(name) + ".ductmanifest";

    WriteMinimalBmp(bmpPath, 2, 2, 200, 100, 50);
    WriteMinimalGlbWithTexture(imported.glbPath, "tex.bmp", {0.8f, 0.2f, 0.1f, 1.0f});
    assert(RunImporter(imported.glbPath, imported.meshPath) == 0);
    return imported;
}

auto ImportNoTextureGlb(std::string_view name, std::string_view vfsRoot) -> ImportedAssetSet {
    ImportedAssetSet imported;
    imported.inputDir = CreateTempDir();
    imported.outputDir = imported.inputDir;
    imported.vfsRoot = std::string(vfsRoot);
    imported.glbPath = imported.inputDir / (std::string(name) + ".glb");
    imported.meshPath = imported.outputDir / (std::string(name) + ".ductmesh");
    imported.manifestVfsPath = imported.vfsRoot + "/" + std::string(name) + ".ductmanifest";

    WriteMinimalGlbNoTexture(imported.glbPath, {0.5f, 0.5f, 0.5f, 1.0f});
    assert(RunImporter(imported.glbPath, imported.meshPath) == 0);
    return imported;
}

void MountOutputDir(duct::io::VFS& vfs, const ImportedAssetSet& imported) {
    duct::io::MountDesc mountDesc;
    mountDesc.virtualRoot = imported.vfsRoot;
    mountDesc.physicalRoot = imported.outputDir;
    assert(vfs.Mount(mountDesc).IsOk());
}

auto LoadAndMount(const ImportedAssetSet& imported, duct::io::VFS& vfs,
                  duct::resource::AssetRegistry& assets) -> duct::resource::ManifestMountResult {
    auto mountResult =
        duct::asset_manifest_io::LoadAndMountManifest(vfs, assets, imported.manifestVfsPath);
    assert(mountResult.IsOk());
    return std::move(mountResult).Unwrap();
}

auto FindMountedAsset(const duct::resource::ManifestMountResult& mountInfo, ManifestAssetKind kind,
                      std::uint32_t slot) -> const duct::resource::ManifestMountedAsset* {
    auto iter = std::find_if(mountInfo.assets.begin(), mountInfo.assets.end(),
                             [kind, slot](const duct::resource::ManifestMountedAsset& asset) {
                                 return asset.kind == kind && asset.slot == slot;
                             });
    return (iter == mountInfo.assets.end()) ? nullptr : &(*iter);
}

auto FindAlbedoDependency(const duct::resource::ManifestMountResult& mountInfo,
                          duct::core::AssetId materialId)
    -> const duct::resource::ManifestMountedDependency* {
    auto iter =
        std::find_if(mountInfo.dependencies.begin(), mountInfo.dependencies.end(),
                     [materialId](const duct::resource::ManifestMountedDependency& dependency) {
                         return dependency.fromAssetId == materialId &&
                                dependency.usage == duct::resource::ManifestDependencyUsage::Albedo;
                     });
    return (iter == mountInfo.dependencies.end()) ? nullptr : &(*iter);
}

template <typename T>
auto LoadMountedResource(duct::resource::ResourceRegistry& resources,
                         const duct::resource::AssetRegistry& assets,
                         const duct::resource::ManifestMountedAsset& mountedAsset)
    -> duct::resource::ResourceHandle<T> {
    auto loadResult = duct::resource::LoadResourceNow<T>(
        resources, assets, duct::resource::ResourceLoadRequest::FromMountedAsset(mountedAsset));
    assert(loadResult.IsOk());
    auto handle = std::move(loadResult).Unwrap();
    assert(!handle.IsNull());
    return handle;
}

auto LoadAllTexturedResources(duct::resource::ResourceRegistry& resources,
                              const duct::resource::AssetRegistry& assets,
                              const duct::resource::ManifestMountResult& mountInfo)
    -> LoadedResourceSet {
    const auto* meshAsset = FindMountedAsset(mountInfo, ManifestAssetKind::Mesh, 0);
    const auto* textureAsset = FindMountedAsset(mountInfo, ManifestAssetKind::AlbedoTexture, 0);
    const auto* materialAsset = FindMountedAsset(mountInfo, ManifestAssetKind::Material, 0);
    assert(meshAsset != nullptr);
    assert(textureAsset != nullptr);
    assert(materialAsset != nullptr);

    LoadedResourceSet loaded;
    loaded.mesh = LoadMountedResource<MeshType>(resources, assets, *meshAsset);
    loaded.texture = LoadMountedResource<TextureType>(resources, assets, *textureAsset);
    loaded.material = LoadMountedResource<MaterialType>(resources, assets, *materialAsset);
    return loaded;
}

void VerifyTexturedResourceData(duct::resource::ResourceRegistry& resources,
                                const LoadedResourceSet& loaded,
                                duct::core::AssetId expectedTextureId) {
    auto meshResult = resources.Get<MeshType>(loaded.mesh);
    assert(meshResult.IsOk());
    const auto& mesh = std::move(meshResult).Unwrap().get();
    assert(mesh.GetVertexCount() >= 3);
    assert(mesh.GetIndexCount() >= 3);

    auto textureResult = resources.Get<TextureType>(loaded.texture);
    assert(textureResult.IsOk());
    const auto& texture = std::move(textureResult).Unwrap().get();
    assert(texture.GetWidth() == 2);
    assert(texture.GetHeight() == 2);
    assert(texture.GetFormat() == duct::resource::TextureFormat::R8G8B8A8_SRGB);
    assert(texture.GetByteSize() > 0);

    auto materialResult = resources.Get<MaterialType>(loaded.material);
    assert(materialResult.IsOk());
    const auto& material = std::move(materialResult).Unwrap().get();
    assert(material.GetAlbedoMap().assetId == expectedTextureId);
}

void CorruptManifestDependencyToSecondTexture(const ImportedAssetSet& imported) {
    const auto manifestPath = duct::asset_importer::MakeManifestOutputPath(imported.meshPath);
    auto parseResult = duct::asset_manifest_io::ParseManifestFromJson(ReadBinaryFile(manifestPath));
    assert(parseResult.IsOk());
    auto manifest = std::move(parseResult).Unwrap();

    auto textureIter = std::find_if(
        manifest.assets.begin(), manifest.assets.end(), [](const duct::resource::ManifestEntry& e) {
            return e.kind == ManifestAssetKind::AlbedoTexture && e.slot == 0;
        });
    assert(textureIter != manifest.assets.end());

    duct::resource::ManifestEntry secondTexture = *textureIter;
    secondTexture.assetId = duct::core::GenerateGuidV4();
    secondTexture.slot = 1;
    secondTexture.path =
        duct::asset_importer::MakeSidecarOutputPath(imported.meshPath, 1, "texture")
            .filename()
            .string();

    const auto originalTexturePath = imported.outputDir / textureIter->path;
    const auto secondTexturePath = imported.outputDir / secondTexture.path;
    std::filesystem::copy_file(originalTexturePath, secondTexturePath,
                               std::filesystem::copy_options::overwrite_existing);

    bool rewiredDependency = false;
    for (auto& dependency : manifest.dependencies) {
        if (dependency.toAssetId == textureIter->assetId &&
            dependency.usage == duct::resource::ManifestDependencyUsage::Albedo) {
            dependency.toAssetId = secondTexture.assetId;
            rewiredDependency = true;
            break;
        }
    }
    assert(rewiredDependency);

    manifest.assets.push_back(std::move(secondTexture));

    auto writeResult = duct::asset_manifest_io::WriteManifestToJson(manifest);
    assert(writeResult.IsOk());
    auto bytes = std::move(writeResult).Unwrap();
    WriteBinaryFile(manifestPath, std::span<const std::byte>{bytes.data(), bytes.size()});
}

void TestE1_FullPipelineImporterManifestMountLoad() {
    auto imported = ImportTexturedGlb("model", "/assets");

    duct::io::VFS vfs;
    MountOutputDir(vfs, imported);
    duct::resource::AssetRegistry assets;
    duct::resource::ResourceRegistry resources(vfs);

    auto mountInfo = LoadAndMount(imported, vfs, assets);
    assert(mountInfo.registeredCount >= 3);
    assert(mountInfo.assets.size() >= 3);
    assert(!mountInfo.dependencies.empty());

    const auto* textureAsset = FindMountedAsset(mountInfo, ManifestAssetKind::AlbedoTexture, 0);
    assert(textureAsset != nullptr);
    auto loaded = LoadAllTexturedResources(resources, assets, mountInfo);
    VerifyTexturedResourceData(resources, loaded, textureAsset->assetId);

    RemoveImportedAssetSet(imported);
}

void TestE2_MaterialTextureDependencyChain() {
    auto imported = ImportTexturedGlb("chain", "/assets");

    duct::io::VFS vfs;
    MountOutputDir(vfs, imported);
    duct::resource::AssetRegistry assets;
    duct::resource::ResourceRegistry resources(vfs);

    auto mountInfo = LoadAndMount(imported, vfs, assets);
    const auto* materialAsset = FindMountedAsset(mountInfo, ManifestAssetKind::Material, 0);
    const auto* textureAsset = FindMountedAsset(mountInfo, ManifestAssetKind::AlbedoTexture, 0);
    assert(materialAsset != nullptr);
    assert(textureAsset != nullptr);

    const auto* dependency = FindAlbedoDependency(mountInfo, materialAsset->assetId);
    assert(dependency != nullptr);
    assert(dependency->toAssetId == textureAsset->assetId);

    auto materialHandle = LoadMountedResource<MaterialType>(resources, assets, *materialAsset);
    auto materialResult = resources.Get<MaterialType>(materialHandle);
    assert(materialResult.IsOk());
    const auto& material = std::move(materialResult).Unwrap().get();
    assert(material.GetAlbedoMap().assetId == dependency->toAssetId);

    RemoveImportedAssetSet(imported);
}

void TestE3_ResolveRefFromLoadedMaterial() {
    auto imported = ImportTexturedGlb("resolve", "/assets");

    duct::io::VFS vfs;
    MountOutputDir(vfs, imported);
    duct::resource::AssetRegistry assets;
    duct::resource::ResourceRegistry resources(vfs);

    auto mountInfo = LoadAndMount(imported, vfs, assets);
    auto loaded = LoadAllTexturedResources(resources, assets, mountInfo);

    auto materialResult = resources.Get<MaterialType>(loaded.material);
    assert(materialResult.IsOk());
    const auto& material = std::move(materialResult).Unwrap().get();

    const auto& albedoRef = material.GetAlbedoMap();
    auto resolveResult = duct::resource::ResolveRef<TextureType>(albedoRef, assets, resources);
    assert(resolveResult.IsOk());
    auto resolvedHandle = std::move(resolveResult).Unwrap();
    assert(resolvedHandle == loaded.texture);
    assert(albedoRef.GetCachedHandle() == loaded.texture);

    RemoveImportedAssetSet(imported);
}

void TestE4_NoTextureMaterial() {
    auto imported = ImportNoTextureGlb("notexture", "/assets");

    duct::io::VFS vfs;
    MountOutputDir(vfs, imported);
    duct::resource::AssetRegistry assets;
    duct::resource::ResourceRegistry resources(vfs);

    auto mountInfo = LoadAndMount(imported, vfs, assets);
    assert(FindMountedAsset(mountInfo, ManifestAssetKind::AlbedoTexture, 0) == nullptr);
    assert(mountInfo.dependencies.empty());

    const auto* materialAsset = FindMountedAsset(mountInfo, ManifestAssetKind::Material, 0);
    assert(materialAsset != nullptr);

    auto materialHandle = LoadMountedResource<MaterialType>(resources, assets, *materialAsset);
    auto materialResult = resources.Get<MaterialType>(materialHandle);
    assert(materialResult.IsOk());
    const auto& material = std::move(materialResult).Unwrap().get();
    assert(material.GetAlbedoMap().IsNull());
    assert(material.GetAlbedoMap().assetId.IsNull());

    RemoveImportedAssetSet(imported);
}

void TestE5_MountIdempotencyUnderLoad() {
    auto imported = ImportTexturedGlb("idempotent", "/assets");

    duct::io::VFS vfs;
    MountOutputDir(vfs, imported);
    duct::resource::AssetRegistry assets;
    duct::resource::ResourceRegistry resources(vfs);

    auto firstMount = LoadAndMount(imported, vfs, assets);
    auto loaded = LoadAllTexturedResources(resources, assets, firstMount);
    assert(resources.GetLoadedCount() == 3);

    auto secondMount = LoadAndMount(imported, vfs, assets);
    assert(secondMount.registeredCount == 0);
    assert(secondMount.alreadyPresentCount == firstMount.assets.size());
    assert(secondMount.assets.size() == firstMount.assets.size());

    auto secondLoaded = LoadAllTexturedResources(resources, assets, secondMount);
    assert(!secondLoaded.mesh.IsNull());
    assert(!secondLoaded.texture.IsNull());
    assert(!secondLoaded.material.IsNull());
    assert(resources.IsValid<MeshType>(loaded.mesh));
    assert(resources.IsValid<TextureType>(loaded.texture));
    assert(resources.IsValid<MaterialType>(loaded.material));

    RemoveImportedAssetSet(imported);
}

void TestE6_DependencyDisagreementDetection() {
    auto imported = ImportTexturedGlb("disagree", "/assets");
    const auto manifestPath = duct::asset_importer::MakeManifestOutputPath(imported.meshPath);
    auto parseResult = duct::asset_manifest_io::ParseManifestFromJson(ReadBinaryFile(manifestPath));
    assert(parseResult.IsOk());
    auto manifest = std::move(parseResult).Unwrap();
    const auto textureIter = std::find_if(
        manifest.assets.begin(), manifest.assets.end(), [](const duct::resource::ManifestEntry& e) {
            return e.kind == ManifestAssetKind::AlbedoTexture && e.slot == 0;
        });
    assert(textureIter != manifest.assets.end());
    const auto originalTextureId = textureIter->assetId;
    CorruptManifestDependencyToSecondTexture(imported);

    duct::io::VFS vfs;
    MountOutputDir(vfs, imported);
    duct::resource::AssetRegistry assets;
    duct::resource::ResourceRegistry resources(vfs);

    auto mountInfo = LoadAndMount(imported, vfs, assets);
    const auto* materialAsset = FindMountedAsset(mountInfo, ManifestAssetKind::Material, 0);
    assert(materialAsset != nullptr);
    const auto* dependency = FindAlbedoDependency(mountInfo, materialAsset->assetId);
    assert(dependency != nullptr);
    assert(dependency->toAssetId != originalTextureId);

    auto materialHandle = LoadMountedResource<MaterialType>(resources, assets, *materialAsset);
    auto materialResult = resources.Get<MaterialType>(materialHandle);
    assert(materialResult.IsOk());
    const auto& material = std::move(materialResult).Unwrap().get();
    assert(material.GetAlbedoMap().assetId == originalTextureId);
    assert(material.GetAlbedoMap().assetId != dependency->toAssetId);

    RemoveImportedAssetSet(imported);
}

void TestE7_FullLifecycle() {
    auto imported = ImportTexturedGlb("lifecycle", "/assets");

    duct::io::VFS vfs;
    MountOutputDir(vfs, imported);
    duct::resource::AssetRegistry assets;
    duct::resource::ResourceRegistry resources(vfs);

    auto firstMount = LoadAndMount(imported, vfs, assets);
    auto loaded = LoadAllTexturedResources(resources, assets, firstMount);
    assert(resources.GetLoadedCount() == 3);

    assert(resources.Unload<MeshType>(loaded.mesh).IsOk());
    assert(resources.Unload<TextureType>(loaded.texture).IsOk());
    assert(resources.Unload<MaterialType>(loaded.material).IsOk());
    assert(resources.GetLoadedCount() == 0);

    auto secondMount = LoadAndMount(imported, vfs, assets);
    assert(secondMount.registeredCount == 0);
    assert(secondMount.alreadyPresentCount == firstMount.assets.size());

    auto secondLoaded = LoadAllTexturedResources(resources, assets, secondMount);
    const auto* textureAsset = FindMountedAsset(secondMount, ManifestAssetKind::AlbedoTexture, 0);
    assert(textureAsset != nullptr);
    VerifyTexturedResourceData(resources, secondLoaded, textureAsset->assetId);

    RemoveImportedAssetSet(imported);
}

void TestE8_TwoManifestsInOneRegistry() {
    auto importedA = ImportTexturedGlb("model_a", "/assets_a");
    auto importedB = ImportTexturedGlb("model_b", "/assets_b");

    duct::io::VFS vfs;
    MountOutputDir(vfs, importedA);
    MountOutputDir(vfs, importedB);
    duct::resource::AssetRegistry assets;
    duct::resource::ResourceRegistry resources(vfs);

    auto mountA = LoadAndMount(importedA, vfs, assets);
    auto mountB = LoadAndMount(importedB, vfs, assets);
    assert(assets.GetEntryCount() == mountA.assets.size() + mountB.assets.size());

    auto loadedA = LoadAllTexturedResources(resources, assets, mountA);
    auto loadedB = LoadAllTexturedResources(resources, assets, mountB);
    assert(loadedA.mesh != loadedB.mesh);
    assert(loadedA.texture != loadedB.texture);
    assert(loadedA.material != loadedB.material);

    const auto* textureA = FindMountedAsset(mountA, ManifestAssetKind::AlbedoTexture, 0);
    const auto* textureB = FindMountedAsset(mountB, ManifestAssetKind::AlbedoTexture, 0);
    assert(textureA != nullptr);
    assert(textureB != nullptr);
    VerifyTexturedResourceData(resources, loadedA, textureA->assetId);
    VerifyTexturedResourceData(resources, loadedB, textureB->assetId);

    RemoveImportedAssetSet(importedA);
    RemoveImportedAssetSet(importedB);
}

} // namespace

int main(int argc, char* argv[]) {
    if (argc >= 2) {
        gImporterExe = std::filesystem::path(argv[1]);
        if (!std::filesystem::exists(gImporterExe)) {
            std::printf("[SKIP] Importer binary not found: %s\n", argv[1]);
            return 0;
        }
    } else {
        std::printf("[SKIP] No importer binary provided (pass as argv[1])\n");
        return 0;
    }

    TestE1_FullPipelineImporterManifestMountLoad();
    TestE2_MaterialTextureDependencyChain();
    TestE3_ResolveRefFromLoadedMaterial();
    TestE4_NoTextureMaterial();
    TestE5_MountIdempotencyUnderLoad();
    TestE6_DependencyDisagreementDetection();
    TestE7_FullLifecycle();
    TestE8_TwoManifestsInOneRegistry();

    std::printf("All manifest E2E load tests passed\n");
    return 0;
}
