#include "engine/resource/resource_types/mesh_resource.h"
#include "mesh_import.h"

#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace {

void PrintUsage() {
    std::printf("Usage: duct_asset_importer --input <path> --output <path>\n");
    std::printf("       duct_asset_importer -i <path> -o <path>\n");
    std::printf("\n");
    std::printf("Supported input formats: .gltf, .glb\n");
    std::printf("Output format: .ductmesh\n");
}

auto WriteFile(const std::filesystem::path& path, const std::vector<std::byte>& data) -> bool {
    std::ofstream file(path, std::ios::out | std::ios::binary | std::ios::trunc);
    if (!file) {
        return false;
    }
    file.write(reinterpret_cast<const char*>(data.data()),
               static_cast<std::streamsize>(data.size()));
    return file.good();
}

auto GetOutputExtension(const std::filesystem::path& path) -> std::string {
    auto ext = path.extension().string();
    for (auto& c : ext) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return ext;
}

} // namespace

auto main(int argc, char* argv[]) -> int {
    std::filesystem::path inputPath;
    std::filesystem::path outputPath;

    // Parse arguments
    for (int i = 1; i < argc; ++i) {
        if ((std::strcmp(argv[i], "--input") == 0 || std::strcmp(argv[i], "-i") == 0) &&
            i + 1 < argc) {
            inputPath = argv[++i];
        } else if ((std::strcmp(argv[i], "--output") == 0 || std::strcmp(argv[i], "-o") == 0) &&
                   i + 1 < argc) {
            outputPath = argv[++i];
        } else if (std::strcmp(argv[i], "--help") == 0 || std::strcmp(argv[i], "-h") == 0) {
            PrintUsage();
            return 0;
        } else {
            std::fprintf(stderr, "Unknown argument: %s\n", argv[i]);
            PrintUsage();
            return 1;
        }
    }

    if (inputPath.empty() || outputPath.empty()) {
        std::fprintf(stderr, "Error: --input and --output are required\n");
        PrintUsage();
        return 1;
    }

    // Validate output extension
    if (GetOutputExtension(outputPath) != ".ductmesh") {
        std::fprintf(stderr, "Error: output extension must be .ductmesh\n");
        return 1;
    }

    // Check if output already exists
    std::error_code ec;
    if (std::filesystem::exists(outputPath, ec)) {
        std::fprintf(stderr, "Error: output file already exists: %s\n",
                     outputPath.string().c_str());
        return 1;
    }

    // Import
    auto importResult = duct::asset_importer::ImportMesh(inputPath);
    if (importResult.IsErr()) {
        std::fprintf(stderr, "Error importing mesh: %s\n",
                     std::string(importResult.GetMessage()).c_str());
        return 1;
    }

    auto& importData = importResult.Unwrap();

    // Write .ductmesh
    auto writeResult = duct::resource::WriteMeshToBytes(importData.mesh);
    if (writeResult.IsErr()) {
        std::fprintf(stderr, "Error writing .ductmesh: %s\n",
                     std::string(writeResult.GetMessage()).c_str());
        return 1;
    }

    auto& bytes = writeResult.Unwrap();

    // Write to temp file first, then rename
    auto tempPath = outputPath;
    tempPath += ".tmp";

    if (!WriteFile(tempPath, bytes)) {
        std::fprintf(stderr, "Error: failed to write output file\n");
        std::error_code rmEc;
        std::filesystem::remove(tempPath, rmEc);
        return 1;
    }

    std::error_code renameEc;
    std::filesystem::rename(tempPath, outputPath, renameEc);
    if (renameEc) {
        std::fprintf(stderr, "Error: failed to finalize output file\n");
        std::filesystem::remove(tempPath, ec);
        return 1;
    }

    // Print summary
    auto& mesh = importData.mesh;
    std::printf("Imported successfully:\n");
    std::printf("  Vertices:      %u\n", mesh.GetVertexCount());
    std::printf("  Indices:       %u\n", mesh.GetIndexCount());
    std::printf("  Triangles:     %u\n", mesh.GetIndexCount() / 3);
    std::printf("  Source meshes: %u\n", importData.sourceMeshCount);
    std::printf("  SubMeshes:     %u\n", importData.subMeshCount);
    std::printf("  Material slots:%u\n", importData.materialSlotCount);
    if (importData.warningCount > 0) {
        std::printf("  Warnings:      %u\n", importData.warningCount);
    }
    std::printf("  Output:        %s\n", outputPath.string().c_str());

    return 0;
}
