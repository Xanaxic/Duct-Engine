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
#include <string>
#include <vector>

#ifdef _WIN32
#include <process.h>
#else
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

auto QuotePath(const std::filesystem::path& path) -> std::string {
    return "\"" + path.string() + "\"";
}

auto RunImporter(const std::filesystem::path& input, const std::filesystem::path& output) -> int {
#ifdef _WIN32
    auto exe = gImporterExe.string();
    auto inputPath = input.string();
    auto outputPath = output.string();
    const char* const args[] = {exe.c_str(), "--input",          inputPath.c_str(),
                                "--output",  outputPath.c_str(), nullptr};
    return static_cast<int>(_spawnv(_P_WAIT, exe.c_str(), args));
#else
    std::string command = QuotePath(gImporterExe);
    command += " --input ";
    command += QuotePath(input);
    command += " --output ";
    command += QuotePath(output);
    return std::system(command.c_str());
#endif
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

} // namespace

auto main(int argc, char** argv) -> int {
    assert(argc == 2);
    gImporterExe = argv[1];
    assert(std::filesystem::exists(gImporterExe));

    TestCliImportThenWriteLoadRoundtrip();
    TestOverwriteRefusal();
    TestUnsupportedExtension();
    TestMissingInputPath();
    return 0;
}
