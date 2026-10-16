#pragma once

#include "engine/core/error/result.h"
#include "engine/resource/resource_types/material_resource.h"
#include "engine/resource/resource_types/mesh_resource.h"

#include <array>
#include <cstdint>
#include <filesystem>
#include <string>
#include <utility>
#include <vector>

namespace duct::asset_importer {

enum class MeshImportBackend {
    Assimp,
};

enum class MeshImportWarningSeverity {
    Info,
    Warn,
    Error,
};

struct MeshImportWarning {
    MeshImportWarningSeverity severity = MeshImportWarningSeverity::Warn;
    std::string message;
};

struct MaterialSlotInfo {
    std::uint32_t materialSlot = 0;
    std::string materialName;
    std::string albedoTextureUri;
    std::string metallicRoughnessTextureUri;
    std::string normalTextureUri;
    std::string occlusionTextureUri;
    std::string emissiveTextureUri;
    std::array<resource::TextureSampling, 5> textureSampling{};
    std::array<float, 4> baseColorFactor = {1.0f, 1.0f, 1.0f, 1.0f};
    std::array<float, 3> emissiveFactor = {0.0f, 0.0f, 0.0f};
    float metallicFactor = 1.0f;
    float roughnessFactor = 1.0f;
    float normalScale = 1.0f;
    std::string alphaMode = "OPAQUE";
    float alphaCutoff = 0.5f;
    bool doubleSided = false;
    bool hasTransmission = false;
    float occlusionStrength = 1.0f;
};

enum class EmbeddedTextureEncoding {
    Compressed,
    Bgra8,
};

struct EmbeddedTextureSource {
    std::string uri;
    EmbeddedTextureEncoding encoding = EmbeddedTextureEncoding::Compressed;
    std::vector<std::byte> bytes;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::string formatHint;
};

struct MeshImportOptions {
    MeshImportBackend backend = MeshImportBackend::Assimp;
    std::uint32_t maxVertices = 10'000'000;
    std::uint32_t maxIndices = 30'000'000;
    std::uint32_t maxWarnings = 256;
};

struct MeshImportResult {
    MeshImportResult() = default;
    explicit MeshImportResult(duct::resource::MeshResource meshResource,
                              std::uint32_t sourceMeshCountValue = 0)
        : mesh(std::move(meshResource)), sourceMeshCount(sourceMeshCountValue) {}

    duct::resource::MeshResource mesh;
    std::uint32_t sourceMeshCount = 0;
    std::uint32_t subMeshCount = 0;
    std::uint32_t materialSlotCount = 0;
    std::uint32_t warningCount = 0;
    std::vector<MaterialSlotInfo> materialSlots;
    std::vector<EmbeddedTextureSource> embeddedTextures;
    std::vector<MeshImportWarning> warnings;
    std::vector<std::string> materialWarnings;
    std::string sceneName;
    std::string sourceGenerator;
    std::string sourceVersion;
    bool incompleteScene = false;
};

[[nodiscard]] auto ImportMesh(const std::filesystem::path& path,
                              const MeshImportOptions& options = {})
    -> duct::Result<MeshImportResult>;

} // namespace duct::asset_importer
