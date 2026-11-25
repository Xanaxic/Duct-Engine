#include "engine/core/config/project_config.h"
#include "engine/core/error/result_macros.h"
#include "engine/core/identity/artifact_id.h"
#include "engine/core/identity/asset_id.h"
#include "engine/jobs/job_system.h"
#include "engine/resource/asset_manifest.h"
#include "engine/resource/resource_file_extensions.h"
#include "engine/resource/resource_types/mesh_resource.h"
#include "environment_import.h"
#include "material_asset_output.h"
#include "mesh_import.h"
#include "project_asset_import.h"
#include "tools/asset_database/asset_database.h"
#include "tools/asset_manifest_io/asset_manifest_json.h"

#include <cctype>
#include <cerrno>
#include <chrono>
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

void PrintUsage() {
    std::printf("Usage: duct_asset_importer --input <path> --output <path> --project <path> "
                "[--force] [--no-lightmap-uv] [--importer-profile <name>]\n");
    std::printf("       duct_asset_importer -i <path> -o <path> --project <path> [-f] "
                "[--importer-profile <name>]\n");
    std::printf("       duct_asset_importer --import-environment <input.hdr> --output "
                "<output.ductenv>\n");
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
    std::printf("  --force, -f    Publish another artifact generation in the project cache\n");
    std::printf("  --no-lightmap-uv Skip xatlas; retain source TEXCOORD_1 if present\n");
    std::printf("  --help, -h     Print this help\n");
}

auto GetOutputExtension(const std::filesystem::path& path) -> std::string {
    auto ext = path.extension().string();
    for (auto& c : ext) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return ext;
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
    if (importData.lightmapUvSeconds > 0)
        std::printf("  Lightmap UVs:  %.3f s (xatlas)\n", importData.lightmapUvSeconds);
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
            const auto kindName = info.kind.value;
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
    std::filesystem::path environmentPath;
    std::filesystem::path outputPath;
    std::filesystem::path projectPath;
    std::string importerProfile(duct::asset_importer::kDefaultImporterProfile);
    bool force = false;
    bool generateLightmapUvs = true;

    // Parse arguments
    for (int i = 1; i < argc; ++i) {
        if ((std::strcmp(argv[i], "--input") == 0 || std::strcmp(argv[i], "-i") == 0)) {
            if (i + 1 >= argc) {
                std::fprintf(stderr, "Error: --input requires a value\n");
                PrintUsage();
                return 1;
            }
            inputPath = argv[++i];
        } else if (std::strcmp(argv[i], "--import-environment") == 0) {
            if (i + 1 >= argc) {
                std::fprintf(stderr, "Error: --import-environment requires a value\n");
                return 1;
            }
            environmentPath = argv[++i];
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
        } else if (std::strcmp(argv[i], "--no-lightmap-uv") == 0) {
            generateLightmapUvs = false;
        } else if (std::strcmp(argv[i], "--help") == 0 || std::strcmp(argv[i], "-h") == 0) {
            PrintUsage();
            return 0;
        } else {
            std::fprintf(stderr, "Unknown argument: %s\n", argv[i]);
            PrintUsage();
            return 1;
        }
    }

    if (!environmentPath.empty()) {
        if (outputPath.empty() || !inputPath.empty() || !projectPath.empty() || force ||
            !generateLightmapUvs ||
            importerProfile != duct::asset_importer::kDefaultImporterProfile) {
            std::fprintf(stderr, "Error: environment mode requires only input and output paths\n");
            return 1;
        }
        auto result = duct::asset_importer::ImportEnvironment(environmentPath, outputPath);
        if (result.IsErr()) {
            std::fprintf(stderr, "%s\n", duct::FormatError(result.GetError()).c_str());
            return 1;
        }
        const auto& report = result.Unwrap();
        std::printf("{\"encoder_profile\":\"%s\",\"hdr_read_seconds\":%.9f,\"convolution_seconds\":"
                    "%.9f,\"encode_seconds\":%.9f,\"bytes\":%zu}\n",
                    report.encoderProfile.c_str(), report.hdrReadSeconds, report.convolutionSeconds,
                    report.encodeSeconds, report.bytes);
        return 0;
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
    const auto assetDatabasePath = duct::asset_database::PathForProject(project.projectRoot);

    duct::jobs::JobSystem jobs;
    auto initialized = jobs.Initialize({});
    if (initialized.IsErr()) {
        std::fprintf(stderr, "Error starting import jobs: %s\n",
                     duct::FormatError(initialized.GetError()).c_str());
        return 1;
    }
    const std::atomic_bool cancelled = false;
    duct::asset_importer::ProjectAssetImportRequest request{
        project.projectRoot, std::filesystem::absolute(inputPath),
        std::filesystem::absolute(outputPath), importerProfile, force};
    request.generateLightmapUvs = generateLightmapUvs;
    auto imported = duct::asset_importer::ImportProjectAsset(request, cancelled, &jobs);
    auto stopped = jobs.Shutdown();
    if (imported.IsErr()) {
        auto error = std::move(imported).TakeError();
        if (stopped.IsErr())
            error = std::move(error).WithRelated(std::move(stopped).TakeError());
        std::fprintf(stderr, "Error importing project asset: %s\n",
                     duct::FormatError(error).c_str());
        return 1;
    }
    if (stopped.IsErr()) {
        std::fprintf(stderr, "Error stopping import jobs: %s\n",
                     duct::FormatError(stopped.GetError()).c_str());
        return 1;
    }
    const auto& outcome = imported.Unwrap();
    if (!outcome.cleanupDiagnostic.empty()) {
        std::fprintf(stderr, "Asset set committed; cleanup requires attention: %s\n",
                     outcome.cleanupDiagnostic.c_str());
    }
    PrintReport(outcome.imported, inputPath, outcome.outputPath, assetDatabasePath,
                outcome.manifestPath, outcome.assets, outcome.warnings);
    const auto& t = outcome.timings;
    std::printf("[import timings] capture=%.3f validate_source=%.3f geometry=%.3f xatlas=%.3f "
                "texture_prepare_active=%.3f texture_encode_active=%.3f texture_wall=%.3f "
                "write=%.3f total=%.3f seconds\n",
                t.sourceCaptureSeconds, t.sourceValidationSeconds, t.geometrySeconds,
                outcome.imported.lightmapUvSeconds, t.textures.prepareActiveSeconds,
                t.textures.encodeActiveSeconds, t.textures.wallSeconds, t.writeSeconds,
                t.totalSeconds);
    return 0;
}
