#pragma once

#include "engine/core/error/result.h"
#include "engine/core/hash/sha256.h"
#include "engine/core/identity/artifact_id.h"
#include "engine/core/identity/asset_id.h"
#include "engine/resource/asset_manifest.h"
#include "tools/asset_database/asset_database.h"
#include "tools/asset_importer/mesh_import.h"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace duct::jobs {
class JobSystem;
}

namespace duct::asset_importer {

inline constexpr std::string_view kDefaultImporterProfile = "gltf-default-v1";
inline constexpr std::string_view kImporterPlatform = "pc";

[[nodiscard]] auto BuildImporterProfile(std::string_view profile, bool generateLightmapUvs = true)
    -> std::string;

struct ProducedAssetInfo {
    duct::resource::AssetKindId kind{};
    std::uint32_t slot = 0;
    std::filesystem::path outputPath;
    duct::core::AssetId assetId{};
    duct::core::ArtifactId artifactId{};
    std::vector<duct::resource::ManifestDependency> dependencies{};
};

struct SidecarWritePlan {
    std::filesystem::path finalPath;
    std::shared_ptr<const std::vector<std::byte>> bytes;
    [[nodiscard]] auto Bytes() const -> std::span<const std::byte> { return *bytes; }
};

struct TexturePipelineTimings {
    double prepareActiveSeconds = 0;
    double encodeActiveSeconds = 0;
    double wallSeconds = 0;
};

struct SidecarOutputResult {
    std::vector<SidecarWritePlan> plans;
    std::vector<ProducedAssetInfo> assetInfos;
    std::vector<std::string> warnings;
    TexturePipelineTimings timings;
};

/// Build texture and material sidecar bytes from MeshImportResult.
/// Performs URI/source resolution, stb_image decoding, and format serialization.
/// Returns artifact paths and bytes together with prepared identity/index changes.
/// sourceContentHash is the complete captured package digest for every produced artifact.
/// The project write session publishes these files and the prepared source metadata.
[[nodiscard]] auto BuildSidecarOutputs(
    const MeshImportResult& importResult, const std::filesystem::path& inputPath,
    const std::filesystem::path& outputMeshPath, const duct::core::Sha256Digest& sourceContentHash,
    std::string_view importerProfile, duct::asset_database::AssetDatabase& assetDatabase,
    const std::filesystem::path& sourceIdentityPath = {}, jobs::JobSystem* jobs = nullptr,
    const std::atomic_bool* cancelled = nullptr) -> Result<SidecarOutputResult>;

/// Resolve a glTF external texture URI to an absolute file path.
/// Embedded textures are resolved from MeshImportResult payloads, not through filesystem paths.
/// Strict handling: rejects schemes, absolute paths, path traversal, data: URIs.
/// Returns the resolved file path or an error.
[[nodiscard]] auto ResolveTextureUriToFile(const std::filesystem::path& inputFile,
                                           const std::string& uri) -> Result<std::filesystem::path>;

/// Generate a sidecar output path from the mesh output path.
/// Texture kinds use registered kind IDs, e.g. "albedo_texture" ->
/// "model_0_albedo.ducttex". Material uses the "model_0.ductmat" form.
[[nodiscard]] auto MakeSidecarOutputPath(const std::filesystem::path& meshOutputPath,
                                         std::uint32_t slot, std::string_view kind)
    -> Result<std::filesystem::path>;

/// Generate the manifest output path from the mesh output path.
/// Example: "model.ductmesh" -> "model.ductmanifest"
[[nodiscard]] auto MakeManifestOutputPath(const std::filesystem::path& meshOutputPath)
    -> std::filesystem::path;

/// Build the AssetManifest from import result and sidecar asset info.
/// The caller passes the mesh AssetId, sidecar ProducedAssetInfos, and final manifest path.
[[nodiscard]] auto BuildImportManifest(duct::core::AssetId meshAssetId,
                                       duct::core::ArtifactId meshArtifactId,
                                       const std::vector<ProducedAssetInfo>& sidecarInfos,
                                       const std::filesystem::path& outputMeshPath,
                                       const std::filesystem::path& manifestOutputPath)
    -> duct::Result<duct::resource::AssetManifest>;

} // namespace duct::asset_importer
