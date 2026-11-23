#include "tools/asset_importer/material_asset_output.h"

#include "engine/core/error/result_macros.h"
#include "engine/jobs/job_system.h"
#include "tools/asset_importer/texture_mips.h"
#include "tools/texture_codec/texture_codec.h"

#include "engine/core/io/path_codec.h"
#include "engine/resource/resource_file_extensions.h"
#include "engine/resource/resource_types/material_resource.h"
#include "engine/resource/resource_types/mesh_resource.h"
#include "engine/resource/resource_types/texture_resource.h"
#include "tools/asset_importer/texture_decode.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

namespace duct::asset_importer {

namespace {

enum class TextureRole {
    Albedo,
    Normal,
    MetallicRoughness,
    Emissive,
    Occlusion,
};

struct TextureRoleDescriptor {
    TextureRole role = TextureRole::Albedo;
    duct::resource::AssetKindId manifestKind{};
    duct::resource::ManifestDependencyUsage dependencyUsage =
        duct::resource::ManifestDependencyUsage::Unknown;
    std::string_view filenameSuffix;
    duct::resource::TextureFormat colorSpace = duct::resource::TextureFormat::Unknown;
    const std::string MaterialSlotInfo::* sourceUriField = nullptr;
    duct::resource::MaterialTextureBinding duct::resource::MaterialTextureSlots::*
        materialSlotField = nullptr;
};

const std::array kTextureRoles{
    TextureRoleDescriptor{TextureRole::Albedo, duct::resource::asset_kind_ids::kBaseColorTexture,
                          duct::resource::ManifestDependencyUsage::BaseColor, "albedo",
                          duct::resource::TextureFormat::R8G8B8A8_SRGB,
                          &MaterialSlotInfo::albedoTextureUri,
                          &duct::resource::MaterialTextureSlots::baseColorMap},
    TextureRoleDescriptor{TextureRole::Normal, duct::resource::asset_kind_ids::kNormalTexture,
                          duct::resource::ManifestDependencyUsage::Normal, "normal",
                          duct::resource::TextureFormat::R8G8B8A8_UNorm,
                          &MaterialSlotInfo::normalTextureUri,
                          &duct::resource::MaterialTextureSlots::normalMap},
    TextureRoleDescriptor{TextureRole::MetallicRoughness,
                          duct::resource::asset_kind_ids::kMetallicRoughnessTexture,
                          duct::resource::ManifestDependencyUsage::MetallicRoughness,
                          "metallic_roughness", duct::resource::TextureFormat::R8G8B8A8_UNorm,
                          &MaterialSlotInfo::metallicRoughnessTextureUri,
                          &duct::resource::MaterialTextureSlots::metallicRoughnessMap},
    TextureRoleDescriptor{TextureRole::Emissive, duct::resource::asset_kind_ids::kEmissiveTexture,
                          duct::resource::ManifestDependencyUsage::Emissive, "emissive",
                          duct::resource::TextureFormat::R8G8B8A8_SRGB,
                          &MaterialSlotInfo::emissiveTextureUri,
                          &duct::resource::MaterialTextureSlots::emissiveMap},
    TextureRoleDescriptor{TextureRole::Occlusion, duct::resource::asset_kind_ids::kOcclusionTexture,
                          duct::resource::ManifestDependencyUsage::Occlusion, "occlusion",
                          duct::resource::TextureFormat::R8G8B8A8_UNorm,
                          &MaterialSlotInfo::occlusionTextureUri,
                          &duct::resource::MaterialTextureSlots::occlusionMap},
};

[[nodiscard]] auto FindTextureRole(const duct::resource::AssetKindId& kind) noexcept
    -> const TextureRoleDescriptor* {
    for (const auto& role : kTextureRoles) {
        if (role.manifestKind == kind) {
            return &role;
        }
    }
    return nullptr;
}

[[nodiscard]] auto FindTextureRole(std::string_view manifestKindName) noexcept
    -> const TextureRoleDescriptor* {
    for (const auto& role : kTextureRoles) {
        if (role.manifestKind.value == manifestKindName) {
            return &role;
        }
    }
    return nullptr;
}

[[nodiscard]] auto ArtifactFormatName(const duct::resource::AssetKindId& kind)
    -> Result<std::string_view> {
    if (kind == resource::asset_kind_ids::kMesh)
        return Result<std::string_view>::Ok("ductmesh.v3");
    if (kind == resource::asset_kind_ids::kMaterial)
        return Result<std::string_view>::Ok("ductmat.v5");
    if (FindTextureRole(kind) != nullptr)
        return Result<std::string_view>::Ok("ducttex.v3");
    return Result<std::string_view>::Err(ErrorCode::InvalidData,
                                         "Unsupported artifact kind: " + std::string(kind.value),
                                         duct::ErrorSubsystem::Tooling);
}

[[nodiscard]] auto HexDigitValue(char c) noexcept -> int {
    if (c >= '0' && c <= '9') {
        return c - '0';
    }
    if (c >= 'a' && c <= 'f') {
        return c - 'a' + 10;
    }
    if (c >= 'A' && c <= 'F') {
        return c - 'A' + 10;
    }
    return -1;
}

// Percent-decode a URI string. Invalid/incomplete escapes return error.
[[nodiscard]] auto PercentDecode(std::string_view input) -> Result<std::string> {
    std::string result;
    result.reserve(input.size());

    for (std::size_t i = 0; i < input.size(); ++i) {
        if (input[i] == '%') {
            if (i + 2 >= input.size()) {
                return Result<std::string>::Err(ErrorCode::InvalidData,
                                                "Incomplete percent-encoding in URI: " +
                                                    std::string(input),
                                                duct::ErrorSubsystem::Tooling);
            }
            int hi = HexDigitValue(input[i + 1]);
            int lo = HexDigitValue(input[i + 2]);
            if (hi < 0 || lo < 0) {
                return Result<std::string>::Err(ErrorCode::InvalidData,
                                                "Invalid percent-encoding in URI: " +
                                                    std::string(input),
                                                duct::ErrorSubsystem::Tooling);
            }
            result.push_back(static_cast<char>((hi << 4) | lo));
            i += 2;
        } else {
            result.push_back(input[i]);
        }
    }
    return Result<std::string>::Ok(std::move(result));
}

[[nodiscard]] auto HasUriScheme(std::string_view uri) noexcept -> bool {
    for (char c : uri) {
        if (c == ':') {
            return true;
        }
        if (c == '/' || c == '\\') {
            return false;
        }
        if (!(std::isalnum(static_cast<unsigned char>(c)) || c == '+' || c == '-' || c == '.')) {
            return false;
        }
    }
    return false;
}

[[nodiscard]] auto PathStartsWith(const std::filesystem::path& path,
                                  const std::filesystem::path& prefix) -> bool {
    auto pathIt = path.begin();
    auto prefixIt = prefix.begin();
    for (; prefixIt != prefix.end(); ++prefixIt, ++pathIt) {
        if (pathIt == path.end() || *pathIt != *prefixIt) {
            return false;
        }
    }
    return true;
}

[[nodiscard]] auto FindEmbeddedTexture(const MeshImportResult& importResult,
                                       std::string_view uri) noexcept
    -> const EmbeddedTextureSource* {
    for (const auto& texture : importResult.embeddedTextures) {
        if (texture.uri == uri) {
            return &texture;
        }
    }
    return nullptr;
}

[[nodiscard]] auto DecodeEmbeddedTexture(const EmbeddedTextureSource& texture)
    -> Result<DecodedTexture> {
    switch (texture.encoding) {
    case EmbeddedTextureEncoding::Compressed:
        return DecodeImageMemoryToRgba8(texture.bytes, texture.uri);
    case EmbeddedTextureEncoding::Bgra8:
        return DecodeBgra8ToRgba8(texture.width, texture.height, texture.bytes);
    }
    return Result<DecodedTexture>::Err(ErrorCode::InvalidData,
                                       "Unknown embedded texture encoding: " + texture.uri,
                                       duct::ErrorSubsystem::Tooling);
}

[[nodiscard]] auto ResolveTextureSourceToRgba8(const MeshImportResult& importResult,
                                               const std::filesystem::path& inputPath,
                                               std::string_view uri) -> Result<DecodedTexture> {
    if (uri.empty()) {
        return Result<DecodedTexture>::Err(ErrorCode::InvalidData, "Empty texture URI",
                                           duct::ErrorSubsystem::Tooling);
    }

    if (uri.starts_with("data:")) {
        return Result<DecodedTexture>::Err(
            ErrorCode::InvalidData,
            "External texture resolution does not accept data URIs: " + std::string(uri),
            duct::ErrorSubsystem::Tooling);
    }

    if (uri.starts_with("*")) {
        const auto* embedded = FindEmbeddedTexture(importResult, uri);
        if (embedded == nullptr) {
            return Result<DecodedTexture>::Err(ErrorCode::InvalidData,
                                               "Embedded texture URI not found in import result: " +
                                                   std::string(uri),
                                               duct::ErrorSubsystem::Tooling);
        }

        return DecodeEmbeddedTexture(*embedded);
    }

    auto resolveResult = ResolveTextureUriToFile(inputPath, std::string(uri));
    if (resolveResult.IsErr()) {
        return Result<DecodedTexture>::Err(std::move(resolveResult).TakeError());
    }
    return DecodeImageFileToRgba8(std::move(resolveResult).Unwrap());
}

} // namespace

auto BuildImporterProfile(std::string_view profile) -> std::string {
    return std::string(profile) +
           "+source-package-v1+cgltf-1.15+lightmap-xatlas-f700c77.v3+ductmesh.v3+ductmat.v5+"
           "ducttex.v3+normal-unit-xyz+" +
           std::string(texture_codec::kEncoderProfile);
}

auto ResolveTextureUriToFile(const std::filesystem::path& inputFile, const std::string& uri)
    -> Result<std::filesystem::path> {
    if (uri.empty()) {
        return Result<std::filesystem::path>::Err(ErrorCode::InvalidData, "Empty texture URI",
                                                  duct::ErrorSubsystem::Tooling);
    }

    if (uri.starts_with("data:")) {
        return Result<std::filesystem::path>::Err(
            ErrorCode::InvalidData, "External texture resolution does not accept data URIs: " + uri,
            duct::ErrorSubsystem::Tooling);
    }

    if (uri.starts_with("*")) {
        return Result<std::filesystem::path>::Err(
            ErrorCode::InvalidData,
            "Embedded texture URIs must be resolved from import payloads: " + uri,
            duct::ErrorSubsystem::Tooling);
    }

    if (HasUriScheme(uri)) {
        return Result<std::filesystem::path>::Err(
            ErrorCode::InvalidData, "External texture resolution requires a file URI: " + uri,
            duct::ErrorSubsystem::Tooling);
    }

    if (std::filesystem::path(uri).is_absolute()) {
        return Result<std::filesystem::path>::Err(
            ErrorCode::InvalidData, "Absolute texture paths are not supported: " + uri,
            duct::ErrorSubsystem::Tooling);
    }

    // Percent-decode
    auto decodedResult = PercentDecode(uri);
    if (decodedResult.IsErr()) {
        return Result<std::filesystem::path>::Err(std::move(decodedResult).TakeError());
    }
    std::string decoded = std::move(decodedResult).Unwrap();

    std::filesystem::path decodedPath(decoded);
    if (io::ContainsParentTraversal(decodedPath)) {
        return Result<std::filesystem::path>::Err(ErrorCode::InvalidData,
                                                  "Path traversal detected in texture URI: " + uri,
                                                  duct::ErrorSubsystem::Tooling);
    }
    if (decodedPath.is_absolute()) {
        return Result<std::filesystem::path>::Err(ErrorCode::InvalidData,
                                                  "Decoded texture path is absolute: " + decoded,
                                                  duct::ErrorSubsystem::Tooling);
    }

    // Canonicalize the input file's parent directory
    std::error_code ec;
    const auto inputParent =
        inputFile.parent_path().empty() ? std::filesystem::path(".") : inputFile.parent_path();
    auto inputDir = std::filesystem::canonical(inputParent, ec);
    if (ec) {
        return Result<std::filesystem::path>::Err(
            ErrorCode::InvalidPath, "Cannot resolve input file directory: " + ec.message(),
            duct::ErrorSubsystem::Tooling);
    }

    // Join and normalize
    auto candidate = (inputDir / decodedPath).lexically_normal();

    // Verify candidate stays within input directory
    auto weakCanon = std::filesystem::weakly_canonical(candidate, ec);
    if (ec) {
        return Result<std::filesystem::path>::Err(
            ErrorCode::InvalidPath, "Cannot canonicalize texture path: " + ec.message(),
            duct::ErrorSubsystem::Tooling);
    }

    if (!PathStartsWith(weakCanon, inputDir)) {
        return Result<std::filesystem::path>::Err(
            ErrorCode::InvalidData, "Resolved texture path escapes input directory: " + uri,
            duct::ErrorSubsystem::Tooling);
    }

    // Verify file exists
    if (!std::filesystem::exists(weakCanon, ec)) {
        if (ec) {
            return Result<std::filesystem::path>::Err(
                ErrorCode::InvalidPath, "Cannot inspect texture path: " + ec.message(),
                duct::ErrorSubsystem::Tooling);
        }
        return Result<std::filesystem::path>::Err(ErrorCode::FileNotFound,
                                                  "Texture file not found: " + weakCanon.string(),
                                                  duct::ErrorSubsystem::Tooling);
    }

    return Result<std::filesystem::path>::Ok(weakCanon);
}

auto MakeSidecarOutputPath(const std::filesystem::path& meshOutputPath, std::uint32_t slot,
                           std::string_view kind) -> Result<std::filesystem::path> {
    auto stem = meshOutputPath.stem().string();
    auto parent = meshOutputPath.parent_path();
    if (kind == "material") {
        return Result<std::filesystem::path>::Ok(
            parent / (stem + "_" + std::to_string(slot) +
                      std::string(duct::resource::kMaterialFileExtension)));
    }
    if (const auto* role = FindTextureRole(kind); role != nullptr) {
        return Result<std::filesystem::path>::Ok(
            parent / (stem + "_" + std::to_string(slot) + "_" + std::string(role->filenameSuffix) +
                      std::string(duct::resource::kTextureFileExtension)));
    }
    return Result<std::filesystem::path>::Err(ErrorCode::InvalidData,
                                              "Unsupported sidecar kind: " + std::string(kind),
                                              duct::ErrorSubsystem::Tooling);
}

auto BuildSidecarOutputs(const MeshImportResult& importResult,
                         const std::filesystem::path& inputPath,
                         const std::filesystem::path& outputMeshPath,
                         const duct::core::Sha256Digest& sourceContentHash,
                         std::string_view importerProfile,
                         duct::asset_database::AssetDatabase& assetDatabase,
                         const std::filesystem::path& sourceIdentityPath, jobs::JobSystem* jobs)
    -> Result<SidecarOutputResult> {

    struct TextureEncoding {
        resource::TextureResource source;
        resource::TextureFormat format;
        std::vector<std::size_t> plans;
        std::size_t negativeZ = 0;
        std::size_t outsideUnitDisk = 0;
    };
    std::vector<TextureEncoding> pending;
    // Source glTF identity and profile are constant for this invocation. The remaining key
    // records image identity, actual output format and the normal-map pixel/mip processing.
    using TextureKey = std::tuple<std::string, resource::TextureFormat, bool>;
    std::map<TextureKey, std::size_t> encodedTextures;
    std::map<std::string, std::pair<std::uint32_t, std::uint32_t>> imageDimensions;
    SidecarOutputResult result;
    const auto& identityPath = sourceIdentityPath.empty() ? inputPath : sourceIdentityPath;

    for (const auto& matSlot : importResult.materialSlots) {
        const std::uint32_t slot = matSlot.materialSlot;

        duct::math::float4 baseColorFactor{
            matSlot.baseColorFactor[0],
            matSlot.baseColorFactor[1],
            matSlot.baseColorFactor[2],
            matSlot.baseColorFactor[3],
        };

        duct::resource::MaterialTextureSlots slots;

        if (matSlot.hasTransmission) {
            result.warnings.push_back(
                "Material slot " + std::to_string(slot) +
                ": KHR_materials_transmission is unsupported; transmission is ignored");
        }

        for (const auto& role : kTextureRoles) {
            const auto& uri = matSlot.*role.sourceUriField;
            if (uri.empty()) {
                continue;
            }

            auto& binding = slots.*(role.materialSlotField);
            binding.sampling = matSlot.textureSampling[static_cast<std::size_t>(role.role)];
            if (binding.sampling.texCoord >= 2) {
                result.warnings.push_back("Material slot " + std::to_string(slot) + " " +
                                          std::string(role.filenameSuffix) + ": TEXCOORD_" +
                                          std::to_string(binding.sampling.texCoord) +
                                          " is unsupported; rendering uses TEXCOORD_0");
                binding.sampling.texCoord = 0;
            }

            if (role.role == TextureRole::Occlusion && uri == matSlot.metallicRoughnessTextureUri) {
                slots.occlusionMap.texture = slots.metallicRoughnessMap.texture;
                continue;
            }

            const bool normalMap = role.role == TextureRole::Normal;
            const auto outputFormat = [&](std::uint32_t width, std::uint32_t height) {
                if (width % 4 != 0 || height % 4 != 0)
                    return role.colorSpace;
                return normalMap ? resource::TextureFormat::BC5_UNorm
                       : role.colorSpace == resource::TextureFormat::R8G8B8A8_SRGB
                           ? resource::TextureFormat::BC7_SRGB
                           : resource::TextureFormat::BC7_UNorm;
            };
            auto textureIndex = pending.size();
            if (const auto dimensions = imageDimensions.find(uri);
                dimensions != imageDimensions.end()) {
                const TextureKey key{
                    uri, outputFormat(dimensions->second.first, dimensions->second.second),
                    normalMap};
                if (const auto found = encodedTextures.find(key); found != encodedTextures.end())
                    textureIndex = found->second;
            }
            if (textureIndex == pending.size()) {
                DUCT_TRY_ASSIGN(auto decoded,
                                ResolveTextureSourceToRgba8(importResult, inputPath, uri));
                const auto format = outputFormat(decoded.width, decoded.height);
                imageDimensions.insert_or_assign(uri, std::pair{decoded.width, decoded.height});
                std::size_t negativeZ = 0, outsideUnitDisk = 0;
                if (role.role == TextureRole::Normal && decoded.width % 4 == 0 &&
                    decoded.height % 4 == 0) {
                    for (std::size_t pixel = 0; pixel < decoded.pixels.size(); pixel += 4) {
                        const auto component = [&](std::size_t axis) {
                            return float(std::to_integer<unsigned>(decoded.pixels[pixel + axis])) /
                                       127.5F -
                                   1.0F;
                        };
                        const std::array normal{component(0), component(1), component(2)};
                        negativeZ += normal[2] < 0;
                        outsideUnitDisk += normal[0] * normal[0] + normal[1] * normal[1] > 1;
                        const float length = std::sqrt(
                            normal[0] * normal[0] + normal[1] * normal[1] + normal[2] * normal[2]);
                        for (std::size_t axis = 0; axis < normal.size(); ++axis) {
                            const float value =
                                length > 1e-6F ? normal[axis] / length : (axis == 2 ? 1.F : 0.F);
                            decoded.pixels[pixel + axis] =
                                std::byte(std::lround((value * .5F + .5F) * 255.F));
                        }
                    }
                }

                auto source = BuildTextureMipChain(
                    resource::TextureResource(decoded.width, decoded.height, role.colorSpace,
                                              std::move(decoded.pixels)),
                    normalMap);
                pending.push_back({std::move(source), format, {}, negativeZ, outsideUnitDisk});
                encodedTextures.emplace(TextureKey{uri, format, normalMap}, textureIndex);
            }
            auto& texture = pending[textureIndex];
            if (texture.negativeZ != 0 || texture.outsideUnitDisk != 0)
                result.warnings.push_back(
                    "Material slot " + std::to_string(slot) +
                    " normal: negative Z texels=" + std::to_string(texture.negativeZ) +
                    ", XY outside unit disk texels=" + std::to_string(texture.outsideUnitDisk));
            if (!resource::TextureFormatBlockLayout(texture.format).compressed)
                result.warnings.push_back("Material slot " + std::to_string(slot) + " " +
                                          std::string(role.filenameSuffix) +
                                          ": top-level dimensions " +
                                          std::to_string(texture.source.GetWidth()) + "x" +
                                          std::to_string(texture.source.GetHeight()) +
                                          " are not multiples of 4; keeping RGBA8");
            auto texOutputPathResult =
                MakeSidecarOutputPath(outputMeshPath, slot, role.manifestKind.value);
            if (texOutputPathResult.IsErr()) {
                return Result<SidecarOutputResult>::Err(std::move(texOutputPathResult).TakeError());
            }
            auto texOutputPath = std::move(texOutputPathResult).Unwrap();

            auto textureIdResult = assetDatabase.PrepareAsset(
                identityPath, role.manifestKind, slot,
                std::string(duct::resource::Traits<duct::resource::TextureResource>::GetTypeName()),
                texOutputPath);
            if (textureIdResult.IsErr()) {
                return Result<SidecarOutputResult>::Err(std::move(textureIdResult).TakeError());
            }
            auto textureAssetId = std::move(textureIdResult).Unwrap();
            binding.texture = duct::resource::Ref<duct::resource::TextureResource>{textureAssetId};

            auto textureFormatResult = ArtifactFormatName(role.manifestKind);
            if (textureFormatResult.IsErr()) {
                return Result<SidecarOutputResult>::Err(std::move(textureFormatResult).TakeError());
            }

            auto texArtifactResult = assetDatabase.RecordArtifact(
                textureAssetId, sourceContentHash, std::string(importerProfile),
                std::string(kImporterPlatform), std::string(textureFormatResult.Unwrap()),
                texOutputPath);
            if (texArtifactResult.IsErr()) {
                return Result<SidecarOutputResult>::Err(std::move(texArtifactResult).TakeError());
            }
            auto texArtifactId = std::move(texArtifactResult).Unwrap();

            SidecarWritePlan texPlan;
            texPlan.finalPath = texOutputPath;
            texture.plans.push_back(result.plans.size());
            result.plans.push_back(std::move(texPlan));

            result.assetInfos.push_back(ProducedAssetInfo{role.manifestKind, slot, texOutputPath,
                                                          textureAssetId, texArtifactId});
        }

        duct::resource::MaterialResource matResource(
            baseColorFactor, matSlot.metallicFactor, matSlot.roughnessFactor, matSlot.normalScale,
            duct::math::float3{matSlot.emissiveFactor[0], matSlot.emissiveFactor[1],
                               matSlot.emissiveFactor[2]},
            slots,
            matSlot.alphaMode == "MASK"    ? duct::resource::MaterialAlphaMode::Mask
            : matSlot.alphaMode == "BLEND" ? duct::resource::MaterialAlphaMode::Blend
                                           : duct::resource::MaterialAlphaMode::Opaque,
            matSlot.alphaCutoff, matSlot.doubleSided, matSlot.occlusionStrength);

        auto matWriteResult = duct::resource::WriteMaterialToBytes(matResource);
        if (matWriteResult.IsErr()) {
            return Result<SidecarOutputResult>::Err(std::move(matWriteResult).TakeError());
        }

        auto matBytes = std::move(matWriteResult).Unwrap();
        auto matOutputPathResult = MakeSidecarOutputPath(outputMeshPath, slot, "material");
        if (matOutputPathResult.IsErr()) {
            return Result<SidecarOutputResult>::Err(std::move(matOutputPathResult).TakeError());
        }
        auto matOutputPath = std::move(matOutputPathResult).Unwrap();
        auto materialIdResult = assetDatabase.PrepareAsset(
            identityPath, duct::resource::asset_kind_ids::kMaterial, slot,
            std::string(duct::resource::Traits<duct::resource::MaterialResource>::GetTypeName()),
            matOutputPath);
        if (materialIdResult.IsErr()) {
            return Result<SidecarOutputResult>::Err(std::move(materialIdResult).TakeError());
        }
        auto matAssetId = materialIdResult.Unwrap();
        auto materialFormatResult = ArtifactFormatName(duct::resource::asset_kind_ids::kMaterial);
        if (materialFormatResult.IsErr()) {
            return Result<SidecarOutputResult>::Err(std::move(materialFormatResult).TakeError());
        }
        auto matArtifactResult = assetDatabase.RecordArtifact(
            matAssetId, sourceContentHash, std::string(importerProfile),
            std::string(kImporterPlatform), std::string(materialFormatResult.Unwrap()),
            matOutputPath);
        if (matArtifactResult.IsErr()) {
            return Result<SidecarOutputResult>::Err(std::move(matArtifactResult).TakeError());
        }
        auto matArtifactId = std::move(matArtifactResult).Unwrap();

        SidecarWritePlan matPlan;
        matPlan.finalPath = matOutputPath;
        matPlan.bytes = std::move(matBytes);
        result.plans.push_back(std::move(matPlan));

        result.assetInfos.push_back(ProducedAssetInfo{duct::resource::asset_kind_ids::kMaterial,
                                                      slot,
                                                      matOutputPath,
                                                      matAssetId,
                                                      matArtifactId,
                                                      {}});
        for (const auto& role : kTextureRoles) {
            const auto& textureRef = (slots.*role.materialSlotField).texture;
            if (!textureRef.IsNull()) {
                result.assetInfos.back().dependencies.push_back(
                    {matAssetId, textureRef.assetId, role.dependencyUsage});
            }
        }
    }

    struct MipEncoding {
        texture_codec::ImageView source;
        resource::TextureFormat format;
        std::vector<std::byte> bytes;
        std::optional<Error> error;
    };
    std::vector<MipEncoding> mips;
    for (const auto& texture : pending) {
        if (!resource::TextureFormatBlockLayout(texture.format).compressed)
            continue;
        for (std::uint32_t level = 0; level < texture.source.GetMipLevels(); ++level) {
            mips.push_back({.source = {.width = std::max(1U, texture.source.GetWidth() >> level),
                                       .height = std::max(1U, texture.source.GetHeight() >> level),
                                       .format = texture.source.GetFormat(),
                                       .pixels = texture.source.GetMipData(level)},
                            .format = texture.format,
                            .bytes = {},
                            .error = {}});
        }
    }
    const auto encode = [&](std::size_t index) {
        auto& mip = mips[index];
        auto encoded = texture_codec::EncodeImage(mip.source, mip.format);
        if (encoded.IsErr())
            mip.error = std::move(encoded).TakeError();
        else
            mip.bytes = std::move(encoded).Unwrap();
    };
    if (jobs != nullptr && !mips.empty()) {
        DUCT_TRY_ASSIGN(
            auto counter,
            jobs->ParallelFor({.count = static_cast<std::uint32_t>(mips.size()),
                               .body =
                                   [&](jobs::JobContext&, std::uint32_t begin, std::uint32_t end) {
                                       for (auto index = begin; index < end; ++index)
                                           encode(index);
                                   },
                               .grainSize = 1,
                               .debugName = "Material texture encoding"}));
        DUCT_TRY(jobs->Wait(counter));
    } else {
        for (std::size_t index = 0; index < mips.size(); ++index)
            encode(index);
    }
    std::size_t nextMip = 0;
    for (auto& texture : pending) {
        auto& plan = result.plans[texture.plans.front()];
        if (!resource::TextureFormatBlockLayout(texture.format).compressed) {
            DUCT_TRY_ASSIGN(plan.bytes, resource::WriteTextureToBytes(texture.source));
            for (std::size_t index = 1; index < texture.plans.size(); ++index)
                result.plans[texture.plans[index]].bytes = plan.bytes;
            continue;
        }
        std::vector<std::byte> pixels;
        for (std::uint32_t level = 0; level < texture.source.GetMipLevels(); ++level) {
            auto& mip = mips[nextMip++];
            if (mip.error)
                return Result<SidecarOutputResult>::Err(
                    std::move(*mip.error)
                        .WithContext("Encoding " + plan.finalPath.string() + " mip " +
                                     std::to_string(level)));
            pixels.insert(pixels.end(), mip.bytes.begin(), mip.bytes.end());
        }
        DUCT_TRY_ASSIGN(plan.bytes,
                        resource::WriteTextureToBytes(resource::TextureResource{
                            texture.source.GetWidth(), texture.source.GetHeight(), texture.format,
                            std::move(pixels), texture.source.GetMipLevels()}));
        for (std::size_t index = 1; index < texture.plans.size(); ++index)
            result.plans[texture.plans[index]].bytes = plan.bytes;
    }
    return Result<SidecarOutputResult>::Ok(std::move(result));
}

auto MakeManifestOutputPath(const std::filesystem::path& meshOutputPath) -> std::filesystem::path {
    auto stem = meshOutputPath.stem().string();
    auto parent = meshOutputPath.parent_path();
    return parent / (stem + ".ductmanifest");
}

auto BuildImportManifest(duct::core::AssetId meshAssetId, duct::core::ArtifactId meshArtifactId,
                         const std::vector<ProducedAssetInfo>& sidecarInfos,
                         const std::filesystem::path& outputMeshPath,
                         const std::filesystem::path& manifestOutputPath)
    -> duct::Result<duct::resource::AssetManifest> {
    using duct::resource::AssetManifest;
    using duct::resource::ManifestDependency;
    using duct::resource::ManifestEntry;

    const auto manifestDir = manifestOutputPath.parent_path();

    // Helper to compute manifest-relative path for an asset output
    auto computeRelativePath =
        [&manifestDir](const std::filesystem::path& assetOutputPath) -> Result<std::string> {
        auto relPath =
            assetOutputPath.lexically_proximate(manifestDir).lexically_normal().generic_string();

        // Validate the computed relative path
        if (relPath.empty()) {
            return Result<std::string>::Err(ErrorCode::InvalidPath,
                                            "Manifest-relative path is empty for: " +
                                                assetOutputPath.string(),
                                            duct::ErrorSubsystem::Tooling);
        }
        if (relPath.starts_with('/')) {
            return Result<std::string>::Err(ErrorCode::InvalidPath,
                                            "Manifest-relative path is absolute: " + relPath,
                                            duct::ErrorSubsystem::Tooling);
        }
        if (relPath.find('\\') != std::string::npos) {
            return Result<std::string>::Err(ErrorCode::InvalidPath,
                                            "Manifest-relative path contains backslash: " + relPath,
                                            duct::ErrorSubsystem::Tooling);
        }
        // Check for ".." components (exact match, not substring)
        bool hasParentTraversal = false;
        std::size_t start = 0;
        while (start < relPath.size()) {
            auto slashPos = relPath.find('/', start);
            auto comp = (slashPos == std::string::npos)
                            ? std::string_view(relPath).substr(start)
                            : std::string_view(relPath).substr(start, slashPos - start);
            if (comp == "..") {
                hasParentTraversal = true;
                break;
            }
            if (slashPos == std::string::npos) {
                break;
            }
            start = slashPos + 1;
        }
        if (hasParentTraversal) {
            return Result<std::string>::Err(ErrorCode::InvalidPath,
                                            "Manifest-relative path escapes manifest directory: " +
                                                relPath,
                                            duct::ErrorSubsystem::Tooling);
        }
        return Result<std::string>::Ok(std::move(relPath));
    };

    AssetManifest manifest;
    manifest.manifestVersion = 3;

    // 1. Mesh entry
    {
        auto meshPathResult = computeRelativePath(outputMeshPath);
        if (meshPathResult.IsErr()) {
            return Result<AssetManifest>::Err(std::move(meshPathResult).TakeError());
        }
        ManifestEntry meshEntry;
        meshEntry.assetId = meshAssetId;
        meshEntry.artifactId = meshArtifactId;
        meshEntry.typeName =
            std::string(duct::resource::Traits<duct::resource::MeshResource>::GetTypeName());
        meshEntry.path = std::move(meshPathResult).Unwrap();
        meshEntry.kind = duct::resource::asset_kind_ids::kMesh;
        meshEntry.slot = 0;
        manifest.assets.push_back(std::move(meshEntry));
    }

    // 2. Sidecar entries
    for (const auto& info : sidecarInfos) {
        auto relPathResult = computeRelativePath(info.outputPath);
        if (relPathResult.IsErr()) {
            return Result<AssetManifest>::Err(std::move(relPathResult).TakeError());
        }

        ManifestEntry entry;
        entry.assetId = info.assetId;
        entry.artifactId = info.artifactId;
        entry.path = std::move(relPathResult).Unwrap();
        entry.kind = info.kind;
        entry.slot = info.slot;

        if (FindTextureRole(info.kind) != nullptr) {
            entry.typeName =
                std::string(duct::resource::Traits<duct::resource::TextureResource>::GetTypeName());
        } else if (info.kind == duct::resource::asset_kind_ids::kMaterial) {
            entry.typeName = std::string(
                duct::resource::Traits<duct::resource::MaterialResource>::GetTypeName());
        } else {
            return Result<AssetManifest>::Err(
                ErrorCode::InvalidData,
                "BuildImportManifest: unsupported ProducedAssetInfo kind: " +
                    std::string(info.kind.value),
                duct::ErrorSubsystem::Tooling);
        }
        manifest.assets.push_back(std::move(entry));
    }

    // Dependencies come from the material's actual references; packed ORM can share one asset.
    for (const auto& info : sidecarInfos) {
        manifest.dependencies.insert(manifest.dependencies.end(), info.dependencies.begin(),
                                     info.dependencies.end());
    }

    // 4. Set root mesh
    manifest.rootMeshAssetId = meshAssetId;

    // 5. Validate before returning
    auto validationResult = duct::resource::ValidateAssetManifest(manifest);
    if (validationResult.IsErr()) {
        return Result<AssetManifest>::Err(std::move(validationResult).TakeError());
    }

    return Result<AssetManifest>::Ok(std::move(manifest));
}

} // namespace duct::asset_importer
