#include "engine/resource/resource_traits.h"
#include "engine/resource/resource_types/material_resource.h"
#include "engine/resource/resource_types/texture_resource.h"
#include "tools/asset_importer/imported_asset_ids.h"

#include <cassert>
#include <cstddef>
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

auto Pid() -> int {
#ifdef _WIN32
    return _getpid();
#else
    return getpid();
#endif
}

auto CreateTempDir() -> std::filesystem::path {
    auto dir = std::filesystem::temp_directory_path() /
               ("duct_test_importer_textured_" + std::to_string(Pid()));
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
    std::filesystem::create_directories(dir);
    return dir;
}

auto RunImporter(std::span<const std::string> args) -> int {
#ifdef _WIN32
    std::vector<const char*> argv;
    const auto exe = gImporterExe.string();
    const auto quotedExe = "\"" + exe + "\"";
    argv.push_back(quotedExe.c_str());
    for (const auto& arg : args) {
        argv.push_back(arg.c_str());
    }
    argv.push_back(nullptr);
    return static_cast<int>(_spawnv(_P_WAIT, exe.c_str(), argv.data()));
#else
    std::vector<std::string> storage{gImporterExe.string()};
    storage.insert(storage.end(), args.begin(), args.end());
    std::vector<char*> argv;
    for (auto& arg : storage) {
        argv.push_back(arg.data());
    }
    argv.push_back(nullptr);
    const pid_t pid = fork();
    if (pid == 0) {
        execv(storage[0].c_str(), argv.data());
        _exit(127);
    }
    int status = 0;
    waitpid(pid, &status, 0);
    return WIFEXITED(status) ? WEXITSTATUS(status) : status;
#endif
}

void WriteBytes(const std::filesystem::path& path, std::span<const std::byte> bytes) {
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    file.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
}

auto ReadBytes(const std::filesystem::path& path) -> std::vector<std::byte> {
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    assert(file);
    const auto size = file.tellg();
    std::vector<std::byte> bytes(static_cast<std::size_t>(size));
    file.seekg(0);
    file.read(reinterpret_cast<char*>(bytes.data()), size);
    return bytes;
}

void WriteFixture(const std::filesystem::path& dir) {
    const std::vector<std::byte> png{
        std::byte{0x89}, std::byte{0x50}, std::byte{0x4E}, std::byte{0x47}, std::byte{0x0D},
        std::byte{0x0A}, std::byte{0x1A}, std::byte{0x0A}, std::byte{0x00}, std::byte{0x00},
        std::byte{0x00}, std::byte{0x0D}, std::byte{0x49}, std::byte{0x48}, std::byte{0x44},
        std::byte{0x52}, std::byte{0x00}, std::byte{0x00}, std::byte{0x00}, std::byte{0x01},
        std::byte{0x00}, std::byte{0x00}, std::byte{0x00}, std::byte{0x01}, std::byte{0x08},
        std::byte{0x06}, std::byte{0x00}, std::byte{0x00}, std::byte{0x00}, std::byte{0x1F},
        std::byte{0x15}, std::byte{0xC4}, std::byte{0x89}, std::byte{0x00}, std::byte{0x00},
        std::byte{0x00}, std::byte{0x0D}, std::byte{0x49}, std::byte{0x44}, std::byte{0x41},
        std::byte{0x54}, std::byte{0x78}, std::byte{0x9C}, std::byte{0x63}, std::byte{0xF8},
        std::byte{0xCF}, std::byte{0xC0}, std::byte{0xF0}, std::byte{0x1F}, std::byte{0x00},
        std::byte{0x05}, std::byte{0x00}, std::byte{0x01}, std::byte{0xFF}, std::byte{0x89},
        std::byte{0x99}, std::byte{0x3D}, std::byte{0x1D}, std::byte{0x00}, std::byte{0x00},
        std::byte{0x00}, std::byte{0x00}, std::byte{0x49}, std::byte{0x45}, std::byte{0x4E},
        std::byte{0x44}, std::byte{0xAE}, std::byte{0x42}, std::byte{0x60}, std::byte{0x82}};
    WriteBytes(dir / "albedo.png", png);

    std::vector<std::byte> bin(48);
    const float values[9] = {0.0F, 0.0F, 0.0F, 1.0F, 0.0F, 0.0F, 0.0F, 1.0F, 0.0F};
    std::memcpy(bin.data(), values, 36);
    bin[36] = std::byte{0};
    bin[38] = std::byte{1};
    bin[40] = std::byte{2};
    WriteBytes(dir / "mesh.bin", bin);

    std::ofstream gltf(dir / "model.gltf", std::ios::trunc);
    gltf << R"({"asset":{"version":"2.0"},"scene":0,"scenes":[{"nodes":[0]}],)"
         << R"("nodes":[{"mesh":0}],"materials":[{"pbrMetallicRoughness":)"
         << R"({"baseColorFactor":[0.25,0.5,0.75,1.0],"baseColorTexture":{"index":0}}}],)"
         << R"("images":[{"uri":"albedo.png"}],"textures":[{"source":0}],)"
         << R"("meshes":[{"primitives":[{"attributes":{"POSITION":0},"indices":1,"material":0}]}],)"
         << R"("buffers":[{"uri":"mesh.bin","byteLength":48}],)"
         << R"("bufferViews":[{"buffer":0,"byteOffset":0,"byteLength":36},)"
         << R"({"buffer":0,"byteOffset":36,"byteLength":12}],)"
         << R"("accessors":[{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3"},)"
         << R"({"bufferView":1,"componentType":5123,"count":3,"type":"SCALAR"}]})";
}

void TestTexturedMaterialImport() {
    const auto dir = CreateTempDir();
    WriteFixture(dir);
    const auto meshPath = dir / "model.ductmesh";
    const int exitCode = RunImporter(
        std::vector<std::string>{"--input", (dir / "model.gltf").string(), "--output", meshPath.string()});
    assert(exitCode == 0);
    assert(std::filesystem::exists(meshPath));
    assert(std::filesystem::exists(dir / "model_0.ducttexture"));
    assert(std::filesystem::exists(dir / "model_0.ductmaterial"));

    auto textureResult = duct::resource::ResourceTraits<duct::resource::TextureResource>::LoadFromBytes(
        ReadBytes(dir / "model_0.ducttexture"));
    assert(textureResult.IsOk());
    assert(textureResult.Unwrap().GetFormat() == duct::resource::TextureFormat::R8G8B8A8_SRGB);

    auto materialResult =
        duct::resource::ResourceTraits<duct::resource::MaterialResource>::LoadFromBytes(
            ReadBytes(dir / "model_0.ductmaterial"));
    assert(materialResult.IsOk());
    const auto& material = materialResult.Unwrap();
    assert(material.GetAlbedoFactor().x == 0.25F);
    assert(material.GetAlbedoMap().assetId ==
           duct::asset_importer::MakeImportedAssetId(meshPath.generic_string(), "albedo_texture", 0U));

    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
}

} // namespace

int main(int argc, char** argv) {
    assert(argc == 2);
    gImporterExe = argv[1];
    TestTexturedMaterialImport();
    return 0;
}
