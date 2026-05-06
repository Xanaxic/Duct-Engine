#include "engine/resource/resource_types/mesh_resource.h"
#include "material_asset_output.h"
#include "mesh_import.h"

#include <cctype>
#include <cstring>
#include <cstdio>
#include <cstdlib>
#include <cerrno>
#include <filesystem>
#include <fstream>
#include <span>
#include <string>
#include <system_error>
#include <vector>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#ifdef GetMessage
#undef GetMessage
#endif
#endif

namespace {

void PrintUsage() {
    std::printf("Usage: duct_asset_importer --input <path> --output <path> [--force]\n");
    std::printf("       duct_asset_importer -i <path> -o <path> [-f]\n");
    std::printf("\n");
    std::printf("Supported input formats: .gltf, .glb\n");
    std::printf("Output format: .ductmesh\n");
    std::printf("\n");
    std::printf("Options:\n");
    std::printf("  --input, -i    Input glTF/GLB file path\n");
    std::printf("  --output, -o   Output .ductmesh file path\n");
    std::printf("  --force, -f    Overwrite existing output file\n");
    std::printf("  --help, -h     Print this help\n");
}

auto MapFileSystemError(std::error_code ec) -> duct::ErrorCode;

[[nodiscard]] auto WriteFile(const std::filesystem::path& path,
                             std::span<const std::byte> data) -> duct::Result<void> {
    std::error_code ec;
    const auto parentPath = path.parent_path();
    if (!parentPath.empty() && !std::filesystem::exists(parentPath, ec)) {
        return duct::Result<void>::Err(duct::ErrorCode::InvalidPath,
                                       "Output directory does not exist: " +
                                           parentPath.string());
    }
    if (ec) {
        return duct::Result<void>::Err(duct::ErrorCode::Unknown,
                                       "Failed to inspect output directory: " + ec.message());
    }

    errno = 0;
    std::ofstream file(path, std::ios::out | std::ios::binary | std::ios::trunc);
    if (!file) {
        const int savedErrno = errno;
        std::error_code openEc;
        if (savedErrno != 0) {
            openEc = std::error_code(savedErrno, std::generic_category());
        }
        const auto code = savedErrno != 0 ? MapFileSystemError(openEc) : duct::ErrorCode::Unknown;
        const auto detail =
            savedErrno != 0 ? openEc.message() : std::string("unknown error");
        return duct::Result<void>::Err(code,
                                       "Failed to open output file for writing: " + path.string() +
                                           " (" + detail + ")");
    }
    file.write(reinterpret_cast<const char*>(data.data()),
               static_cast<std::streamsize>(data.size()));
    if (!file.good()) {
        const int savedErrno = errno;
        std::error_code writeEc;
        if (savedErrno != 0) {
            writeEc = std::error_code(savedErrno, std::generic_category());
        }
        const auto code = savedErrno != 0 ? MapFileSystemError(writeEc) : duct::ErrorCode::Unknown;
        const auto detail =
            savedErrno != 0 ? writeEc.message() : std::string("unknown error");
        return duct::Result<void>::Err(code,
                                       "Failed to write output file: " + path.string() + " (" +
                                           detail + ")");
    }
    return duct::Result<void>::Ok();
}

auto MapFileSystemError(std::error_code ec) -> duct::ErrorCode {
    const auto cond = ec.default_error_condition();
    if (cond == std::errc::permission_denied) {
        return duct::ErrorCode::PermissionDenied;
    }
    if (cond == std::errc::no_space_on_device) {
        return duct::ErrorCode::DiskFull;
    }
    if (cond == std::errc::no_such_file_or_directory || cond == std::errc::not_a_directory ||
        cond == std::errc::filename_too_long) {
        return duct::ErrorCode::InvalidPath;
    }
    if (cond == std::errc::file_exists) {
        return duct::ErrorCode::AlreadyExists;
    }
    return duct::ErrorCode::Unknown;
}

auto ErrorCodeName(duct::ErrorCode code) -> const char* {
    switch (code) {
    case duct::ErrorCode::PermissionDenied: return "PermissionDenied";
    case duct::ErrorCode::DiskFull: return "DiskFull";
    case duct::ErrorCode::InvalidPath: return "InvalidPath";
    case duct::ErrorCode::AlreadyExists: return "AlreadyExists";
    case duct::ErrorCode::InvalidData: return "InvalidData";
    case duct::ErrorCode::FileNotFound: return "FileNotFound";
    case duct::ErrorCode::AssetCorrupted: return "AssetCorrupted";
    default: return "Unknown";
    }
}

[[nodiscard]] auto FinalizeOutputFile(const std::filesystem::path& tempPath,
                                      const std::filesystem::path& outputPath,
                                      bool force) -> duct::Result<void> {
    std::error_code ec;
    const bool outputExists = std::filesystem::exists(outputPath, ec);
    if (ec) {
        return duct::Result<void>::Err(MapFileSystemError(ec),
                                       "Failed to inspect output file: " + ec.message());
    }
    if (outputExists && !force) {
        return duct::Result<void>::Err(duct::ErrorCode::AlreadyExists,
                                       "Output file already exists: " + outputPath.string());
    }

#ifdef _WIN32
    if (force) {
        if (!MoveFileExW(tempPath.c_str(), outputPath.c_str(),
                         MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
            std::error_code moveEc(static_cast<int>(GetLastError()), std::system_category());
            return duct::Result<void>::Err(MapFileSystemError(moveEc),
                                           "Failed to finalize output file: " + moveEc.message());
        }
        return duct::Result<void>::Ok();
    }
#else
    if (force && outputExists) {
        std::filesystem::remove(outputPath, ec);
        if (ec) {
            return duct::Result<void>::Err(MapFileSystemError(ec),
                                           "Failed to remove existing output file: " +
                                               ec.message());
        }
    }
#endif
    std::filesystem::rename(tempPath, outputPath, ec);
    if (ec) {
        return duct::Result<void>::Err(MapFileSystemError(ec),
                                       "Failed to finalize output file: " + ec.message());
    }

    return duct::Result<void>::Ok();
}

auto GetOutputExtension(const std::filesystem::path& path) -> std::string {
    auto ext = path.extension().string();
    for (auto& c : ext) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return ext;
}

[[nodiscard]] auto TempPathFor(const std::filesystem::path& outputPath) -> std::filesystem::path {
    auto tempPath = outputPath;
    tempPath += ".tmp";
    return tempPath;
}

void RemoveFiles(std::span<const std::filesystem::path> paths) {
    for (const auto& path : paths) {
        std::error_code rmEc;
        std::filesystem::remove(path, rmEc);
    }
}

[[nodiscard]] auto PreflightOutputs(
    std::span<const duct::asset_importer::ImportedAssetOutput> outputs, bool force)
    -> duct::Result<void> {
    for (const auto& output : outputs) {
        std::error_code ec;
        if (std::filesystem::exists(output.path, ec) && !force) {
            return duct::Result<void>::Err(duct::ErrorCode::AlreadyExists,
                                           "Output file already exists: " + output.path.string());
        }
        if (ec) {
            return duct::Result<void>::Err(MapFileSystemError(ec),
                                           "Failed to inspect output file: " + ec.message());
        }
        const auto tempPath = TempPathFor(output.path);
        if (std::filesystem::exists(tempPath, ec)) {
            return duct::Result<void>::Err(duct::ErrorCode::AlreadyExists,
                                           "Temporary output file already exists: " +
                                               tempPath.string());
        }
        if (ec) {
            return duct::Result<void>::Err(MapFileSystemError(ec),
                                           "Failed to inspect temporary output file: " +
                                               ec.message());
        }
    }
    return duct::Result<void>::Ok();
}

[[nodiscard]] auto WriteImportedOutputs(
    std::span<const duct::asset_importer::ImportedAssetOutput> outputs, bool force)
    -> duct::Result<void> {
    std::vector<std::filesystem::path> tempPaths;
    tempPaths.reserve(outputs.size());
    std::vector<std::filesystem::path> finalizedPaths;
    finalizedPaths.reserve(outputs.size());

    for (const auto& output : outputs) {
        const auto tempPath = TempPathFor(output.path);
        auto writeResult = WriteFile(tempPath, output.bytes);
        if (writeResult.IsErr()) {
            RemoveFiles(tempPaths);
            return writeResult;
        }
        tempPaths.push_back(tempPath);
    }

    for (std::size_t i = 0; i < outputs.size(); ++i) {
        auto finalizeResult = FinalizeOutputFile(tempPaths[i], outputs[i].path, force);
        if (finalizeResult.IsErr()) {
            RemoveFiles(std::span<const std::filesystem::path>(tempPaths).subspan(i));
            return duct::Result<void>::Err(
                finalizeResult.GetError(),
                std::string(finalizeResult.GetMessage()) +
                    (finalizedPaths.empty()
                         ? std::string()
                         : std::string("; outputs already finalized by this invocation: ") +
                               std::to_string(finalizedPaths.size())));
        }
        finalizedPaths.push_back(outputs[i].path);
    }

    return duct::Result<void>::Ok();
}

void PrintReport(const duct::asset_importer::MeshImportResult& importData,
                 const duct::asset_importer::ImportedAssetOutputSet& outputSet,
                 const std::filesystem::path& inputPath,
                 const std::filesystem::path& outputPath) {
    auto& mesh = importData.mesh;
    std::printf("Import report:\n");
    std::printf("  Input:         %s\n", inputPath.string().c_str());
    std::printf("  Output:        %s\n", outputPath.string().c_str());
    std::printf("  Vertices:      %u\n", mesh.GetVertexCount());
    std::printf("  Indices:       %u\n", mesh.GetIndexCount());
    std::printf("  Triangles:     %u\n", mesh.GetIndexCount() / 3);
    std::printf("  Source meshes: %u\n", importData.sourceMeshCount);
    std::printf("  SubMeshes:     %u\n", importData.subMeshCount);
    std::printf("  Material slots:%u\n", importData.materialSlotCount);
    if (!importData.sceneName.empty()) {
        std::printf("  Scene name:    %s\n", importData.sceneName.c_str());
    }
    if (!importData.sourceGenerator.empty()) {
        std::printf("  Source gen:    %s\n", importData.sourceGenerator.c_str());
    }
    if (!importData.sourceVersion.empty()) {
        std::printf("  Source ver:    %s\n", importData.sourceVersion.c_str());
    }
    if (importData.incompleteScene) {
        std::printf("  [WARN] Scene flagged as incomplete by Assimp\n");
    }
    if (!importData.materialSlots.empty()) {
        std::printf("  Materials:\n");
        for (const auto& mat : importData.materialSlots) {
            std::printf("    Slot %u:", mat.materialSlot);
            if (!mat.materialName.empty()) {
                std::printf(" \"%s\"", mat.materialName.c_str());
            }
            if (!mat.albedoTextureUri.empty()) {
                std::printf(" albedo=\"%s\"", mat.albedoTextureUri.c_str());
            }
            if (!mat.metallicRoughnessTextureUri.empty()) {
                std::printf(" metRough=\"%s\"", mat.metallicRoughnessTextureUri.c_str());
            }
            if (!mat.normalTextureUri.empty()) {
                std::printf(" normal=\"%s\"", mat.normalTextureUri.c_str());
            }
            if (!mat.occlusionTextureUri.empty()) {
                std::printf(" occlusion=\"%s\"", mat.occlusionTextureUri.c_str());
            }
            if (!mat.emissiveTextureUri.empty()) {
                std::printf(" emissive=\"%s\"", mat.emissiveTextureUri.c_str());
            }
            if (mat.alphaMode != "OPAQUE") {
                std::printf(" alphaMode=%s", mat.alphaMode.c_str());
            }
            if (mat.doubleSided) {
                std::printf(" doubleSided");
            }
            std::printf("\n");
        }
    }
    std::printf("  Outputs:\n");
    for (const auto& output : outputSet.outputs) {
        std::printf("    kind=%s slot=%u path=%s assetId=(%llu,%llu)\n",
                    duct::asset_importer::ImportedAssetOutputKindName(output.kind), output.slot,
                    output.path.string().c_str(),
                    static_cast<unsigned long long>(output.assetId.hi),
                    static_cast<unsigned long long>(output.assetId.lo));
    }
    if (importData.warningCount > 0) {
        std::printf("  Warnings (%u):\n", importData.warningCount);
        for (const auto& w : importData.warnings) {
            const char* tag = "[WARN]";
            if (w.severity == duct::asset_importer::MeshImportWarningSeverity::Error) {
                tag = "[ERR]";
            } else if (w.severity == duct::asset_importer::MeshImportWarningSeverity::Info) {
                tag = "[INFO]";
            }
            std::printf("    %s %s\n", tag, w.message.c_str());
        }
    }
    if (!outputSet.warnings.empty()) {
        std::printf("  Sidecar warnings (%zu):\n", outputSet.warnings.size());
        for (const auto& w : outputSet.warnings) {
            std::printf("    [WARN] %s\n", w.message.c_str());
        }
    }
}

} // namespace

auto main(int argc, char* argv[]) -> int {
    std::filesystem::path inputPath;
    std::filesystem::path outputPath;
    bool force = false;

    // Parse arguments
    for (int i = 1; i < argc; ++i) {
        if ((std::strcmp(argv[i], "--input") == 0 || std::strcmp(argv[i], "-i") == 0)) {
            if (i + 1 >= argc) {
                std::fprintf(stderr, "Error: --input requires a value\n");
                PrintUsage();
                return 1;
            }
            inputPath = argv[++i];
        } else if ((std::strcmp(argv[i], "--output") == 0 || std::strcmp(argv[i], "-o") == 0)) {
            if (i + 1 >= argc) {
                std::fprintf(stderr, "Error: --output requires a value\n");
                PrintUsage();
                return 1;
            }
            outputPath = argv[++i];
        } else if (std::strcmp(argv[i], "--force") == 0 || std::strcmp(argv[i], "-f") == 0) {
            force = true;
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
        std::fprintf(stderr, "Error: output extension must be .ductmesh (got \"%s\")\n",
                     GetOutputExtension(outputPath).c_str());
        return 1;
    }

    // Check if output already exists
    std::error_code ec;
    if (std::filesystem::exists(outputPath, ec)) {
        if (!force) {
            std::fprintf(stderr, "Error [AlreadyExists]: output file already exists: %s\n",
                         outputPath.string().c_str());
            std::fprintf(stderr, "Use --force to overwrite\n");
            return 1;
        }
        std::printf("Overwriting existing output: %s\n", outputPath.string().c_str());
    }

    // Import
    auto importResult = duct::asset_importer::ImportMesh(inputPath);
    if (importResult.IsErr()) {
        std::fprintf(stderr, "Error importing mesh [%s]: %s\n",
                     ErrorCodeName(importResult.GetError()),
                     std::string(importResult.GetMessage()).c_str());
        return 1;
    }

    auto& importData = importResult.Unwrap();

    auto outputSetResult =
        duct::asset_importer::BuildImportedAssetOutputs(importData, inputPath, outputPath);
    if (outputSetResult.IsErr()) {
        std::fprintf(stderr, "Error building imported outputs [%s]: %s\n",
                     ErrorCodeName(outputSetResult.GetError()),
                     std::string(outputSetResult.GetMessage()).c_str());
        return 1;
    }
    auto outputSet = std::move(outputSetResult).Unwrap();

    if (auto preflightResult = PreflightOutputs(outputSet.outputs, force);
        preflightResult.IsErr()) {
        std::fprintf(stderr, "Error [%s]: %s\n", ErrorCodeName(preflightResult.GetError()),
                     std::string(preflightResult.GetMessage()).c_str());
        return 1;
    }

    if (auto writeOutputsResult = WriteImportedOutputs(outputSet.outputs, force);
        writeOutputsResult.IsErr()) {
        std::fprintf(stderr, "Error [%s]: %s\n", ErrorCodeName(writeOutputsResult.GetError()),
                     std::string(writeOutputsResult.GetMessage()).c_str());
        return 1;
    }

    PrintReport(importData, outputSet, inputPath, outputPath);

    return 0;
}
