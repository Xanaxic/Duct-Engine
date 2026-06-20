#pragma once

#include "engine/core/error/result.h"
#include "engine/core/hash/sha256.h"
#include "engine/core/identity/artifact_id.h"
#include "engine/core/identity/asset_id.h"
#include "engine/resource/asset_manifest.h"
#include "tools/asset_database/asset_database.h"
#include "tools/asset_importer/mesh_import.h"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace duct::asset_importer {

inline constexpr std::string_view kDefaultImporterProfile = "gltf-default-v1";
inline constexpr std::string_view kImporterPlatform = "pc";

struct ProducedAssetInfo {
    duct::resource::ManifestAssetKind kind = duct::resource::ManifestAssetKind::Unknown;
    std::uint32_t slot = 0;
    std::filesystem::path outputPath;
    duct::core::AssetId assetId{};
    duct::core::ArtifactId artifactId{};
};

struct SidecarWritePlan {
    std::filesystem::path tempPath;
    std::filesystem::path finalPath;
    std::vector<std::byte> bytes;
};

struct SidecarOutputResult {
    std::vector<SidecarWritePlan> plans;
    std::vector<ProducedAssetInfo> assetInfos;
    std::vector<std::string> warnings;
};

/// Build texture and material sidecar bytes from MeshImportResult.
/// Performs URI/source resolution, stb_image decoding, and format serialization.
/// Returns write plans (temp path + final path + bytes) and produced AssetId info.
/// Does NOT write files; the caller handles preflight/temp-write/finalize.
[[nodiscard]] auto BuildSidecarOutputs(const MeshImportResult& importResult,
                                       const std::filesystem::path& inputPath,
                                       const std::filesystem::path& outputMeshPath,
                                       const duct::core::Sha256Digest& sourceContentHash,
                                       std::string_view importerProfile,
                                       duct::asset_database::AssetDatabase& assetDatabase)
    -> Result<SidecarOutputResult>;

/// Resolve a glTF external texture URI to an absolute file path.
/// Embedded textures are resolved from MeshImportResult payloads, not through filesystem paths.
/// Strict handling: rejects schemes, absolute paths, path traversal, data: URIs.
/// Returns the resolved file path or an error.
[[nodiscard]] auto ResolveTextureUriToFile(const std::filesystem::path& inputFile,
                                           const std::string& uri) -> Result<std::filesystem::path>;

/// Generate a sidecar output path from the mesh output path.
/// Texture kinds use ManifestAssetKindName values, e.g. "albedo_texture" ->
/// "model_0_albedo.ducttexture". Material keeps the historical "model_0.ductmaterial" form.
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
