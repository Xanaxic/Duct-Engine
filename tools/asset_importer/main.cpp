#include "engine/core/config/project_config.h"
#include "engine/core/identity/artifact_id.h"
#include "engine/core/identity/asset_id.h"
#include "engine/resource/asset_manifest.h"
#include "engine/resource/resource_file_extensions.h"
#include "engine/resource/resource_types/mesh_resource.h"
#include "material_asset_output.h"
#include "mesh_import.h"
#include "tools/asset_database/asset_database.h"
#include "tools/asset_manifest_io/asset_manifest_json.h"

#include <cctype>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <unordered_map>
#include <utility>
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

struct WritePlan {
    std::filesystem::path tempPath;
    std::filesystem::path finalPath;
    std::vector<std::byte> bytes;
    std::string label; // "mesh", "albedo_texture", "material"
    std::uint32_t slot = 0;
    bool allowOverwrite = false;
};

struct FinalizeState {
    std::filesystem::path finalPath;
    std::filesystem::path backupPath;
    bool backupPrepared = false;
    bool finalized = false;
};

void PrintUsage() {
    std::printf("Usage: duct_asset_importer --input <path> --output <path> --project <path> "
                "[--force] [--importer-profile <name>]\n");
    std::printf("       duct_asset_importer -i <path> -o <path> --project <path> [-f] "
                "[--importer-profile <name>]\n");
    std::printf("\n");
    std::printf("Supported input formats: .gltf, .glb\n");
    std::printf("Output format: %.*s (with %.*s / %.*s sidecars)\n",
                static_cast<int>(duct::resource::kMeshFileExtension.size()),
                duct::resource::kMeshFileExtension.data(),
                static_cast<int>(duct::resource::kTextureFileExtension.size()),
                duct::resource::kTextureFileExtension.data(),
                static_cast<int>(duct::resource::kMaterialFileExtension.size()),
                duct::resource::kMaterialFileExtension.data());
    std::printf("\n");
    std::printf("Options:\n");
    std::printf("  --input, -i    Input glTF/GLB file path\n");
    std::printf("  --output, -o   Output %.*s file path\n",
                static_cast<int>(duct::resource::kMeshFileExtension.size()),
                duct::resource::kMeshFileExtension.data());
    std::printf("  --project      Project .ductproj file path\n");
    std::printf("  --importer-profile Importer profile name (default: gltf-default-v1)\n");
    std::printf("  --force, -f    Overwrite existing output files\n");
    std::printf("  --help, -h     Print this help\n");
}

auto MapFileSystemError(std::error_code ec) -> duct::ErrorCode;

[[nodiscard]] auto WriteFile(const std::filesystem::path& path, std::span<const std::byte> data)
    -> duct::Result<void> {
    std::error_code ec;
    const auto parentPath = path.parent_path();
    if (!parentPath.empty() && !std::filesystem::exists(parentPath, ec)) {
        return duct::Result<void>::Err(duct::ErrorCode::InvalidPath,
                                       "Output directory does not exist: " + parentPath.string(),
                                       duct::ErrorSubsystem::Tooling);
    }
    if (ec) {
        return duct::Result<void>::Err(duct::ErrorCode::PlatformFailure,
                                       "Failed to inspect output directory: " + ec.message(),
                                       duct::ErrorSubsystem::Tooling);
    }

    errno = 0;
    std::ofstream file(path, std::ios::out | std::ios::binary | std::ios::trunc);
    if (!file) {
        const int savedErrno = errno;
        std::error_code openEc;
        if (savedErrno != 0) {
            openEc = std::error_code(savedErrno, std::generic_category());
        }
        const auto code =
            savedErrno != 0 ? MapFileSystemError(openEc) : duct::ErrorCode::PlatformFailure;
        const auto detail = savedErrno != 0 ? openEc.message() : std::string("unknown error");
        return duct::Result<void>::Err(
            code, "Failed to open output file for writing: " + path.string() + " (" + detail + ")",
            duct::ErrorSubsystem::Tooling);
    }
    file.write(reinterpret_cast<const char*>(data.data()),
               static_cast<std::streamsize>(data.size()));
    if (!file.good()) {
        const int savedErrno = errno;
        std::error_code writeEc;
        if (savedErrno != 0) {
            writeEc = std::error_code(savedErrno, std::generic_category());
        }
        const auto code =
            savedErrno != 0 ? MapFileSystemError(writeEc) : duct::ErrorCode::PlatformFailure;
        const auto detail = savedErrno != 0 ? writeEc.message() : std::string("unknown error");
        return duct::Result<void>::Err(
            code, "Failed to write output file: " + path.string() + " (" + detail + ")",
            duct::ErrorSubsystem::Tooling);
    }
    return duct::Result<void>::Ok();
}

[[nodiscard]] auto ReadFileBytes(const std::filesystem::path& path)
    -> duct::Result<std::vector<std::byte>> {
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file) {
        return duct::Result<std::vector<std::byte>>::Err(duct::ErrorCode::FileNotFound,
                                                         "Source file not found: " + path.string(),
                                                         duct::ErrorSubsystem::Tooling);
    }

    const auto size = file.tellg();
    if (size < 0) {
        return duct::Result<std::vector<std::byte>>::Err(
            duct::ErrorCode::InvalidData, "Failed to read source file size: " + path.string(),
            duct::ErrorSubsystem::Tooling);
    }

    std::vector<std::byte> bytes(static_cast<std::size_t>(size));
    file.seekg(0);
    file.read(reinterpret_cast<char*>(bytes.data()), size);
    if (!file.good() && !file.eof()) {
        return duct::Result<std::vector<std::byte>>::Err(
            duct::ErrorCode::InvalidData, "Failed to read source file bytes: " + path.string(),
            duct::ErrorSubsystem::Tooling);
    }
    return duct::Result<std::vector<std::byte>>::Ok(std::move(bytes));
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
    return duct::ErrorCode::PlatformFailure;
}

[[nodiscard]] auto NormalizeWritePlanPath(const std::filesystem::path& path)
    -> duct::Result<std::string> {
    std::error_code ec;
    auto normalized = std::filesystem::absolute(path, ec);
    if (ec) {
        return duct::Result<std::string>::Err(MapFileSystemError(ec),
                                              "Failed to normalize output path: " + ec.message(),
                                              duct::ErrorSubsystem::Tooling);
    }
    return duct::Result<std::string>::Ok(normalized.lexically_normal().generic_string());
}

[[nodiscard]] auto MakeBackupPath(const std::filesystem::path& finalPath) -> std::filesystem::path;

[[nodiscard]] auto InsertUniquePlanPath(std::unordered_map<std::string, std::string>& paths,
                                        const std::filesystem::path& path, std::string_view role)
    -> duct::Result<void> {
    auto normalizedPathResult = NormalizeWritePlanPath(path);
    if (normalizedPathResult.IsErr()) {
        return duct::Result<void>::Err(std::move(normalizedPathResult).TakeError());
    }

    auto normalizedPath = std::move(normalizedPathResult).Unwrap();
    auto [it, inserted] = paths.emplace(normalizedPath, std::string(role));
    if (!inserted) {
        return duct::Result<void>::Err(duct::ErrorCode::InvalidPath,
                                       "Importer output path overlaps " + it->second + ": " +
                                           path.string(),
                                       duct::ErrorSubsystem::Tooling);
    }
    return duct::Result<void>::Ok();
}

[[nodiscard]] auto ValidateUniqueWritePlans(const std::vector<WritePlan>& plans)
    -> duct::Result<void> {
    std::unordered_map<std::string, std::string> paths;

    for (const auto& plan : plans) {
        auto finalResult = InsertUniquePlanPath(paths, plan.finalPath, plan.label + " final");
        if (finalResult.IsErr()) {
            return finalResult;
        }
        auto tempResult = InsertUniquePlanPath(paths, plan.tempPath, plan.label + " temp");
        if (tempResult.IsErr()) {
            return tempResult;
        }
        auto backupResult =
            InsertUniquePlanPath(paths, MakeBackupPath(plan.finalPath), plan.label + " backup");
        if (backupResult.IsErr()) {
            return backupResult;
        }
    }

    return duct::Result<void>::Ok();
}

[[nodiscard]] auto MoveFileNoReplace(const std::filesystem::path& sourcePath,
                                     const std::filesystem::path& targetPath,
                                     std::string_view action) -> duct::Result<void> {
#ifdef _WIN32
    if (!MoveFileExW(sourcePath.c_str(), targetPath.c_str(), MOVEFILE_WRITE_THROUGH)) {
        std::error_code moveEc(static_cast<int>(GetLastError()), std::system_category());
        return duct::Result<void>::Err(MapFileSystemError(moveEc),
                                       "Failed to " + std::string(action) + ": " + moveEc.message(),
                                       duct::ErrorSubsystem::Tooling);
    }
    return duct::Result<void>::Ok();
#else
    std::error_code ec;
    std::filesystem::rename(sourcePath, targetPath, ec);
    if (ec) {
        return duct::Result<void>::Err(MapFileSystemError(ec),
                                       "Failed to " + std::string(action) + ": " + ec.message(),
                                       duct::ErrorSubsystem::Tooling);
    }
    return duct::Result<void>::Ok();
#endif
}

[[nodiscard]] auto FinalizeOutputFile(const std::filesystem::path& tempPath,
                                      const std::filesystem::path& outputPath)
    -> duct::Result<void> {
    std::error_code ec;
    const bool outputExists = std::filesystem::exists(outputPath, ec);
    if (ec) {
        return duct::Result<void>::Err(MapFileSystemError(ec),
                                       "Failed to inspect output file: " + ec.message(),
                                       duct::ErrorSubsystem::Tooling);
    }
    if (outputExists) {
        return duct::Result<void>::Err(duct::ErrorCode::AlreadyExists,
                                       "Output file already exists: " + outputPath.string(),
                                       duct::ErrorSubsystem::Tooling);
    }

    return MoveFileNoReplace(tempPath, outputPath, "finalize output file");
}

[[nodiscard]] auto MakeBackupPath(const std::filesystem::path& finalPath) -> std::filesystem::path {
    auto backupPath = finalPath;
    backupPath += ".bak.tmp";
    return backupPath;
}

[[nodiscard]] auto PrepareOutputBackup(FinalizeState& state, bool force) -> duct::Result<void> {
    if (!force) {
        return duct::Result<void>::Ok();
    }

    std::error_code ec;
    const bool outputExists = std::filesystem::exists(state.finalPath, ec);
    if (ec) {
        return duct::Result<void>::Err(MapFileSystemError(ec),
                                       "Failed to inspect output file: " + ec.message(),
                                       duct::ErrorSubsystem::Tooling);
    }
    if (!outputExists) {
        return duct::Result<void>::Ok();
    }

    state.backupPath = MakeBackupPath(state.finalPath);
    const bool backupExists = std::filesystem::exists(state.backupPath, ec);
    if (ec) {
        return duct::Result<void>::Err(MapFileSystemError(ec),
                                       "Failed to inspect backup file: " + ec.message(),
                                       duct::ErrorSubsystem::Tooling);
    }
    if (backupExists) {
        return duct::Result<void>::Err(duct::ErrorCode::AlreadyExists,
                                       "Backup output file already exists: " +
                                           state.backupPath.string(),
                                       duct::ErrorSubsystem::Tooling);
    }

    auto backupResult =
        MoveFileNoReplace(state.finalPath, state.backupPath, "backup existing output file");
    if (backupResult.IsErr()) {
        return backupResult;
    }
    state.backupPrepared = true;
    return duct::Result<void>::Ok();
}

auto GetOutputExtension(const std::filesystem::path& path) -> std::string {
    auto ext = path.extension().string();
    for (auto& c : ext) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return ext;
}

void CleanupTempFiles(const std::vector<WritePlan>& plans) {
    std::error_code ec;
    for (const auto& plan : plans) {
        std::filesystem::remove(plan.tempPath, ec);
    }
}

void RollbackFinalizedOutputs(const std::vector<FinalizeState>& states) {
    for (auto it = states.rbegin(); it != states.rend(); ++it) {
        const auto& state = *it;
        if (state.finalized) {
            std::error_code rmEc;
            std::filesystem::remove(state.finalPath, rmEc);
            if (rmEc) {
                std::fprintf(stderr, "Warning: failed to remove partial output %s: %s\n",
                             state.finalPath.string().c_str(), rmEc.message().c_str());
            }
        }

        if (state.backupPrepared) {
            auto restoreResult =
                MoveFileNoReplace(state.backupPath, state.finalPath, "restore backup file");
            if (restoreResult.IsErr()) {
                std::fprintf(stderr, "Warning: failed to restore backup %s: %s\n",
                             state.backupPath.string().c_str(),
                             std::string(restoreResult.GetError().Message()).c_str());
            }
        }
    }
}

void DiscardOutputBackups(const std::vector<FinalizeState>& states) {
    std::error_code ec;
    for (const auto& state : states) {
        if (state.backupPrepared) {
            std::filesystem::remove(state.backupPath, ec);
        }
    }
}

void PrintReport(const duct::asset_importer::MeshImportResult& importData,
                 const std::filesystem::path& inputPath, const std::filesystem::path& outputPath,
                 const std::filesystem::path& assetDatabasePath,
                 const std::filesystem::path& manifestOutputPath,
                 const std::vector<duct::asset_importer::ProducedAssetInfo>& assetInfos,
                 const std::vector<std::string>& sidecarWarnings) {
    auto& mesh = importData.mesh;
    std::printf("Import report:\n");
    std::printf("  Input:         %s\n", inputPath.string().c_str());
    std::printf("  Output:        %s\n", outputPath.string().c_str());
    std::printf("  Asset DB:      %s\n", assetDatabasePath.string().c_str());
    std::printf("  Manifest:      %s\n", manifestOutputPath.string().c_str());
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
    if (!assetInfos.empty()) {
        std::printf("  Produced assets:\n");
        for (const auto& info : assetInfos) {
            const auto kindName = duct::resource::ManifestAssetKindName(info.kind);
            const std::string assetIdText = duct::core::FormatGuid(info.assetId);
            std::printf("    %.*s slot=%u path=%s AssetId=%s\n", static_cast<int>(kindName.size()),
                        kindName.data(), info.slot, info.outputPath.string().c_str(),
                        assetIdText.c_str());
        }
    }
    if (!sidecarWarnings.empty()) {
        for (const auto& w : sidecarWarnings) {
            std::printf("  [WARN] %s\n", w.c_str());
        }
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
}

} // namespace

auto main(int argc, char* argv[]) -> int {
    std::filesystem::path inputPath;
    std::filesystem::path outputPath;
    std::filesystem::path projectPath;
    std::string importerProfile(duct::asset_importer::kDefaultImporterProfile);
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
        } else if (std::strcmp(argv[i], "--project") == 0) {
            if (i + 1 >= argc) {
                std::fprintf(stderr, "Error: --project requires a value\n");
                PrintUsage();
                return 1;
            }
            projectPath = argv[++i];
        } else if (std::strcmp(argv[i], "--importer-profile") == 0) {
            if (i + 1 >= argc) {
                std::fprintf(stderr, "Error: --importer-profile requires a value\n");
                PrintUsage();
                return 1;
            }
            importerProfile = argv[++i];
            if (importerProfile.empty()) {
                std::fprintf(stderr, "Error: --importer-profile must not be empty\n");
                return 1;
            }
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

    if (inputPath.empty() || outputPath.empty() || projectPath.empty()) {
        std::fprintf(stderr, "Error: --input, --output, and --project are required\n");
        PrintUsage();
        return 1;
    }

    // Validate output extension
    if (GetOutputExtension(outputPath) != duct::resource::kMeshFileExtension) {
        std::fprintf(stderr, "Error: output extension must be %.*s (got \"%s\")\n",
                     static_cast<int>(duct::resource::kMeshFileExtension.size()),
                     duct::resource::kMeshFileExtension.data(),
                     GetOutputExtension(outputPath).c_str());
        return 1;
    }

    auto projectResult = duct::config::LoadProject(projectPath);
    if (projectResult.IsErr()) {
        std::fprintf(stderr, "Error loading project [%s]: %s\n",
                     duct::ErrorCodeName(projectResult.GetError().Code()).data(),
                     std::string(projectResult.GetError().Message()).c_str());
        return 1;
    }
    auto project = std::move(projectResult).Unwrap();
    const auto assetDatabasePath =
        duct::asset_database::AssetDatabasePathForProject(project.projectRoot);

    auto sourceBytesResult = ReadFileBytes(inputPath);
    if (sourceBytesResult.IsErr()) {
        std::fprintf(stderr, "Error hashing source [%s]: %s\n",
                     duct::ErrorCodeName(sourceBytesResult.GetError().Code()).data(),
                     std::string(sourceBytesResult.GetError().Message()).c_str());
        return 1;
    }
    const auto sourceBytes = std::move(sourceBytesResult).Unwrap();
    const auto sourceContentHash =
        duct::core::Sha256(std::span<const std::byte>{sourceBytes.data(), sourceBytes.size()});

    // Import
    auto importResult = duct::asset_importer::ImportMesh(inputPath);
    if (importResult.IsErr()) {
        std::fprintf(stderr, "Error importing mesh [%s]: %s\n",
                     duct::ErrorCodeName(importResult.GetError().Code()).data(),
                     std::string(importResult.GetError().Message()).c_str());
        return 1;
    }

    auto& importData = importResult.Unwrap();

    auto assetDatabaseResult =
        duct::asset_database::LoadOrCreateProjectAssetDatabase(project.projectRoot);
    if (assetDatabaseResult.IsErr()) {
        std::fprintf(stderr, "Error loading asset database [%s]: %s\n",
                     duct::ErrorCodeName(assetDatabaseResult.GetError().Code()).data(),
                     std::string(assetDatabaseResult.GetError().Message()).c_str());
        return 1;
    }
    auto assetDatabase = std::move(assetDatabaseResult).Unwrap();

    auto meshAssetIdResult = assetDatabase.FindOrCreateAsset(
        inputPath, duct::resource::ManifestAssetKind::Mesh, 0,
        std::string(duct::resource::ResourceTraits<duct::resource::MeshResource>::GetTypeName()),
        outputPath);
    if (meshAssetIdResult.IsErr()) {
        std::fprintf(stderr, "Error assigning mesh AssetId [%s]: %s\n",
                     duct::ErrorCodeName(meshAssetIdResult.GetError().Code()).data(),
                     std::string(meshAssetIdResult.GetError().Message()).c_str());
        return 1;
    }
    const duct::core::AssetId meshAssetId = meshAssetIdResult.Unwrap();

    // Build sidecar outputs (textures + materials)
    auto sidecarResult = duct::asset_importer::BuildSidecarOutputs(
        importData, inputPath, outputPath, sourceContentHash, importerProfile, assetDatabase);
    if (sidecarResult.IsErr()) {
        std::fprintf(stderr, "Error building sidecar outputs [%s]: %s\n",
                     duct::ErrorCodeName(sidecarResult.GetError().Code()).data(),
                     std::string(sidecarResult.GetError().Message()).c_str());
        return 1;
    }

    auto& sidecarData = sidecarResult.Unwrap();

    // Build mesh bytes
    auto meshWriteResult = duct::resource::WriteMeshToBytes(importData.mesh);
    if (meshWriteResult.IsErr()) {
        std::fprintf(stderr, "Error writing .ductmesh [%s]: %s\n",
                     duct::ErrorCodeName(meshWriteResult.GetError().Code()).data(),
                     std::string(meshWriteResult.GetError().Message()).c_str());
        return 1;
    }
    auto meshBytes = std::move(meshWriteResult).Unwrap();
    auto meshArtifactResult = assetDatabase.RecordArtifact(
        meshAssetId, sourceContentHash, importerProfile,
        std::string(duct::asset_importer::kImporterPlatform), "ductmesh.v2", outputPath);
    if (meshArtifactResult.IsErr()) {
        std::fprintf(stderr, "Error assigning mesh ArtifactId [%s]: %s\n",
                     duct::ErrorCodeName(meshArtifactResult.GetError().Code()).data(),
                     std::string(meshArtifactResult.GetError().Message()).c_str());
        return 1;
    }
    const auto meshArtifactId = std::move(meshArtifactResult).Unwrap();

    auto assetDatabaseJsonResult = duct::asset_database::WriteAssetDatabaseToJson(assetDatabase);
    if (assetDatabaseJsonResult.IsErr()) {
        std::fprintf(stderr, "Error writing asset database [%s]: %s\n",
                     duct::ErrorCodeName(assetDatabaseJsonResult.GetError().Code()).data(),
                     std::string(assetDatabaseJsonResult.GetError().Message()).c_str());
        return 1;
    }

    // Build manifest after the mesh artifact record is available.
    auto manifestPath = duct::asset_importer::MakeManifestOutputPath(outputPath);

    auto manifestResult = duct::asset_importer::BuildImportManifest(
        meshAssetId, meshArtifactId, sidecarData.assetInfos, outputPath, manifestPath);
    if (manifestResult.IsErr()) {
        std::fprintf(stderr, "Error building manifest [%s]: %s\n",
                     duct::ErrorCodeName(manifestResult.GetError().Code()).data(),
                     std::string(manifestResult.GetError().Message()).c_str());
        return 1;
    }
    auto manifest = std::move(manifestResult).Unwrap();

    auto manifestJsonResult = duct::asset_manifest_io::WriteManifestToJson(manifest);
    if (manifestJsonResult.IsErr()) {
        std::fprintf(stderr, "Error writing manifest [%s]: %s\n",
                     duct::ErrorCodeName(manifestJsonResult.GetError().Code()).data(),
                     std::string(manifestJsonResult.GetError().Message()).c_str());
        return 1;
    }

    // Collect all write plans
    std::vector<WritePlan> allPlans;

    // Mesh plan
    {
        WritePlan meshPlan;
        meshPlan.tempPath = outputPath;
        meshPlan.tempPath += ".tmp";
        meshPlan.finalPath = outputPath;
        meshPlan.bytes = std::move(meshBytes);
        meshPlan.label = "mesh";
        meshPlan.slot = 0;
        allPlans.push_back(std::move(meshPlan));
    }

    // Sidecar plans
    for (auto& scPlan : sidecarData.plans) {
        WritePlan plan;
        plan.tempPath = std::move(scPlan.tempPath);
        plan.finalPath = std::move(scPlan.finalPath);
        plan.bytes = std::move(scPlan.bytes);
        plan.label = "sidecar";
        plan.slot = 0;
        allPlans.push_back(std::move(plan));
    }

    // Manifest plan
    {
        WritePlan manifestPlan;
        manifestPlan.tempPath = manifestPath;
        manifestPlan.tempPath += ".tmp";
        manifestPlan.finalPath = manifestPath;
        manifestPlan.bytes = std::move(manifestJsonResult).Unwrap();
        manifestPlan.label = "manifest";
        manifestPlan.slot = 0;
        allPlans.push_back(std::move(manifestPlan));
    }

    // Asset database plan. Reimport updates the explicit project database, but never silently
    // overwrites mesh/material/texture outputs.
    {
        WritePlan assetDbPlan;
        assetDbPlan.tempPath = assetDatabasePath;
        assetDbPlan.tempPath += ".tmp";
        assetDbPlan.finalPath = assetDatabasePath;
        assetDbPlan.bytes = std::move(assetDatabaseJsonResult).Unwrap();
        assetDbPlan.label = "asset_database";
        assetDbPlan.allowOverwrite = true;
        allPlans.push_back(std::move(assetDbPlan));
    }

    auto uniquePlansResult = ValidateUniqueWritePlans(allPlans);
    if (uniquePlansResult.IsErr()) {
        std::fprintf(stderr, "Error validating output paths [%s]: %s\n",
                     duct::ErrorCodeName(uniquePlansResult.GetError().Code()).data(),
                     std::string(uniquePlansResult.GetError().Message()).c_str());
        return 1;
    }

    // --- Preflight: check all final paths ---
    if (!force) {
        std::error_code ec;
        for (const auto& plan : allPlans) {
            if (plan.allowOverwrite) {
                continue;
            }
            if (std::filesystem::exists(plan.finalPath, ec)) {
                std::fprintf(stderr, "Error [AlreadyExists]: output file already exists: %s\n",
                             plan.finalPath.string().c_str());
                std::fprintf(stderr, "Use --force to overwrite\n");
                return 1;
            }
            if (ec) {
                std::fprintf(stderr, "Error checking existing file %s: %s\n",
                             plan.finalPath.string().c_str(), ec.message().c_str());
                return 1;
            }
        }
    }

    // A stale temp file means a previous run did not complete cleanly; do not overwrite it
    // silently because that would hide a partial-write recovery problem.
    {
        std::error_code ec;
        for (const auto& plan : allPlans) {
            if (std::filesystem::exists(plan.tempPath, ec)) {
                std::fprintf(stderr,
                             "Error [AlreadyExists]: temporary output file already exists: %s\n",
                             plan.tempPath.string().c_str());
                return 1;
            }
            if (ec) {
                std::fprintf(stderr, "Error checking temporary file %s: %s\n",
                             plan.tempPath.string().c_str(), ec.message().c_str());
                return 1;
            }
            if (force || plan.allowOverwrite) {
                const auto backupPath = MakeBackupPath(plan.finalPath);
                if (std::filesystem::exists(backupPath, ec)) {
                    std::fprintf(stderr,
                                 "Error [AlreadyExists]: backup output file already exists: %s\n",
                                 backupPath.string().c_str());
                    return 1;
                }
                if (ec) {
                    std::fprintf(stderr, "Error checking backup file %s: %s\n",
                                 backupPath.string().c_str(), ec.message().c_str());
                    return 1;
                }
            }
        }
    }

    // --- Write all .tmp files ---
    std::vector<std::size_t> writtenIndices;
    for (std::size_t i = 0; i < allPlans.size(); ++i) {
        const auto& plan = allPlans[i];
        if (auto wfResult = WriteFile(plan.tempPath, plan.bytes); wfResult.IsErr()) {
            std::fprintf(stderr, "Error writing %s [%s]: %s\n", plan.tempPath.string().c_str(),
                         duct::ErrorCodeName(wfResult.GetError().Code()).data(),
                         std::string(wfResult.GetError().Message()).c_str());
            // Clean up temp files that were written
            for (auto idx : writtenIndices) {
                std::error_code rmEc;
                std::filesystem::remove(allPlans[idx].tempPath, rmEc);
            }
            // Also remove the current failed temp
            {
                std::error_code rmEc;
                std::filesystem::remove(plan.tempPath, rmEc);
            }
            return 1;
        }
        writtenIndices.push_back(i);
    }

    // --- Finalize all .tmp -> final ---
    std::vector<FinalizeState> finalizeStates;
    finalizeStates.reserve(allPlans.size());
    for (const auto& plan : allPlans) {
        FinalizeState state;
        state.finalPath = plan.finalPath;

        if (auto backupResult = PrepareOutputBackup(state, force || plan.allowOverwrite);
            backupResult.IsErr()) {
            std::fprintf(stderr, "Error preparing %s [%s]: %s\n", plan.finalPath.string().c_str(),
                         duct::ErrorCodeName(backupResult.GetError().Code()).data(),
                         std::string(backupResult.GetError().Message()).c_str());
            RollbackFinalizedOutputs(finalizeStates);
            CleanupTempFiles(allPlans);
            return 1;
        }

        if (auto finalizeResult = FinalizeOutputFile(plan.tempPath, plan.finalPath);
            finalizeResult.IsErr()) {
            std::fprintf(stderr, "Error finalizing %s [%s]: %s\n", plan.finalPath.string().c_str(),
                         duct::ErrorCodeName(finalizeResult.GetError().Code()).data(),
                         std::string(finalizeResult.GetError().Message()).c_str());
            finalizeStates.push_back(std::move(state));
            RollbackFinalizedOutputs(finalizeStates);
            CleanupTempFiles(allPlans);
            return 1;
        }

        state.finalized = true;
        finalizeStates.push_back(std::move(state));
    }
    DiscardOutputBackups(finalizeStates);

    PrintReport(importData, inputPath, outputPath, assetDatabasePath, manifestPath,
                sidecarData.assetInfos, sidecarData.warnings);

    return 0;
}
