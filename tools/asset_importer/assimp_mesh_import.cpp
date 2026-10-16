#include "assimp_mesh_import.h"
#include "source_path_internal.h"

#include <assimp/GltfMaterial.h>
#include <assimp/Importer.hpp>
#include <assimp/material.h>
#include <assimp/postprocess.h>
#include <assimp/scene.h>

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <optional>
#include <string>
#include <vector>

namespace duct::asset_importer {

namespace {

// Apply inverse-transpose 3x3 of the upper-left of a 4x4 matrix.
// Used for transforming normals and tangents.
auto IsFiniteVector(const aiVector3D& v) -> bool {
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

auto IsFiniteColor3(const aiColor3D& value) -> bool {
    return std::isfinite(value.r) && std::isfinite(value.g) && std::isfinite(value.b);
}

auto CheckedMul(std::size_t lhs, std::size_t rhs) noexcept -> std::optional<std::size_t> {
    if (lhs != 0 && rhs > std::numeric_limits<std::size_t>::max() / lhs) {
        return std::nullopt;
    }
    return lhs * rhs;
}

auto Upper3x3Determinant(const aiMatrix4x4& m) -> float {
    return m.a1 * (m.b2 * m.c3 - m.b3 * m.c2) - m.a2 * (m.b1 * m.c3 - m.b3 * m.c1) +
           m.a3 * (m.b1 * m.c2 - m.b2 * m.c1);
}

struct NormalTransform {
    aiMatrix4x4 matrix;
    bool valid = false;
};

auto MakeNormalTransform(const aiMatrix4x4& m) -> NormalTransform {
    const float determinant = Upper3x3Determinant(m);
    if (!std::isfinite(determinant) || std::abs(determinant) <= 1.0e-8F) {
        return {};
    }

    aiMatrix4x4 inv = m;
    inv.Inverse();
    inv.Transpose();
    return {inv, true};
}

auto TransformNormal(const NormalTransform& transform, const aiVector3D& n, aiVector3D& out)
    -> bool {
    if (!transform.valid) {
        return false;
    }

    const aiMatrix4x4& inv = transform.matrix;
    out.x = inv.a1 * n.x + inv.a2 * n.y + inv.a3 * n.z;
    out.y = inv.b1 * n.x + inv.b2 * n.y + inv.b3 * n.z;
    out.z = inv.c1 * n.x + inv.c2 * n.y + inv.c3 * n.z;
    return IsFiniteVector(out);
}

auto IsNormalValid(const aiVector3D& n) -> bool {
    return IsFiniteVector(n) && (n.x != 0.0F || n.y != 0.0F || n.z != 0.0F);
}

auto NormalizeSafe(const aiVector3D& v) -> aiVector3D {
    float len = std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z);
    if (std::isfinite(len) && len > 0.0F) {
        return {v.x / len, v.y / len, v.z / len};
    }
    return {0.0F, 1.0F, 0.0F}; // fallback
}

// Traverse node hierarchy depth-first, accumulating parent transform.
// For each mesh reference, emit one submesh with baked vertex transforms.
struct TraverseResult {
    std::vector<duct::resource::StaticMeshVertex> vertices;
    std::vector<std::uint32_t> indices;
    std::vector<duct::resource::MeshResource::SubMesh> subMeshes;
    std::vector<MeshImportWarning> warnings;
};

void AddWarning(std::vector<MeshImportWarning>& warnings, const MeshImportOptions& options,
                MeshImportWarningSeverity severity, std::string message) {
    if (warnings.size() >= options.maxWarnings) {
        return; // already at cap
    }
    if (warnings.size() == options.maxWarnings - 1) {
        // Reserve the last slot for suppression summary.
        warnings.push_back(
            {MeshImportWarningSeverity::Warn, "additional import warnings suppressed"});
        return;
    }
    warnings.push_back({severity, std::move(message)});
}

auto TraverseNode(const aiScene* scene, const aiNode* node, const aiMatrix4x4& parentTransform,
                  TraverseResult& result, const MeshImportOptions& options) -> duct::Result<void> {
    aiMatrix4x4 localTransform = parentTransform * node->mTransformation;

    for (unsigned int i = 0; i < node->mNumMeshes; ++i) {
        unsigned int meshIndex = node->mMeshes[i];
        if (meshIndex >= scene->mNumMeshes) {
            return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                           "Node references mesh index out of range",
                                           duct::ErrorSubsystem::Tooling);
        }
        const aiMesh* srcMesh = scene->mMeshes[meshIndex];
        if (srcMesh == nullptr || srcMesh->mVertices == nullptr || srcMesh->mNumVertices == 0) {
            return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                           "Mesh has no position data",
                                           duct::ErrorSubsystem::Tooling);
        }
        if (srcMesh->mNumFaces == 0) {
            return duct::Result<void>::Err(duct::ErrorCode::InvalidData, "Mesh has no faces",
                                           duct::ErrorSubsystem::Tooling);
        }

        const auto vertexBase64 = static_cast<std::uint64_t>(result.vertices.size());
        const auto newVertexCount = vertexBase64 + srcMesh->mNumVertices;
        if (newVertexCount > static_cast<std::uint64_t>(options.maxVertices)) {
            return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                           "vertex count exceeds cap (" +
                                               std::to_string(options.maxVertices) +
                                               "), got >= " + std::to_string(newVertexCount),
                                           duct::ErrorSubsystem::Tooling);
        }
        if (newVertexCount > std::numeric_limits<std::uint32_t>::max()) {
            return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                           "Imported vertex count exceeds uint32_t",
                                           duct::ErrorSubsystem::Tooling);
        }

        std::uint32_t vertexBase = static_cast<std::uint32_t>(result.vertices.size());
        const NormalTransform normalTransform = MakeNormalTransform(localTransform);

        // Transform and append vertices
        for (unsigned int v = 0; v < srcMesh->mNumVertices; ++v) {
            duct::resource::StaticMeshVertex dv;

            // Position
            aiVector3D pos = localTransform * srcMesh->mVertices[v];
            if (!IsFiniteVector(pos)) {
                return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                               "Mesh contains non-finite transformed position data",
                                               duct::ErrorSubsystem::Tooling);
            }
            dv.position = {pos.x, pos.y, pos.z};

            // Normal
            if (srcMesh->HasNormals()) {
                aiVector3D n;
                const bool transformed = TransformNormal(normalTransform, srcMesh->mNormals[v], n);
                if (transformed && IsNormalValid(n)) {
                    n = NormalizeSafe(n);
                    dv.normal = {n.x, n.y, n.z};
                } else {
                    dv.normal = {0.0f, 1.0f, 0.0f};
                    AddWarning(result.warnings, options, MeshImportWarningSeverity::Warn,
                               "normal transform is singular; using default (0,1,0)");
                }
            } else {
                dv.normal = {0.0f, 1.0f, 0.0f};
                AddWarning(result.warnings, options, MeshImportWarningSeverity::Warn,
                           "mesh has no normals; using default (0,1,0)");
            }

            // TexCoord0
            if (srcMesh->HasTextureCoords(0)) {
                dv.texCoord0 = {srcMesh->mTextureCoords[0][v].x, srcMesh->mTextureCoords[0][v].y};
                if (!std::isfinite(dv.texCoord0.x) || !std::isfinite(dv.texCoord0.y)) {
                    dv.texCoord0 = {0.0f, 0.0f};
                    AddWarning(result.warnings, options, MeshImportWarningSeverity::Warn,
                               "mesh has non-finite texture coordinates; clamping to (0,0)");
                }
            } else {
                dv.texCoord0 = {0.0f, 0.0f};
                AddWarning(result.warnings, options, MeshImportWarningSeverity::Warn,
                           "mesh has no texture coordinates; using (0,0)");
            }

            // Tangent
            if (srcMesh->HasTangentsAndBitangents()) {
                aiVector3D t;
                aiVector3D b;
                const bool tangentTransformed =
                    TransformNormal(normalTransform, srcMesh->mTangents[v], t);
                const bool bitangentTransformed =
                    TransformNormal(normalTransform, srcMesh->mBitangents[v], b);
                if (tangentTransformed && bitangentTransformed && IsNormalValid(t) &&
                    IsNormalValid(b)) {
                    t = NormalizeSafe(t);
                    b = NormalizeSafe(b);
                    aiVector3D n = {dv.normal.x, dv.normal.y, dv.normal.z};
                    aiVector3D crossNT = n ^ t;
                    float w = (crossNT * b) < 0.0f ? -1.0f : 1.0f;
                    dv.tangent = {t.x, t.y, t.z, w};
                } else {
                    dv.tangent = {1.0f, 0.0f, 0.0f, 1.0f};
                    AddWarning(result.warnings, options, MeshImportWarningSeverity::Warn,
                               "tangent transform failed; using default (1,0,0,1)");
                }
            } else {
                dv.tangent = {1.0f, 0.0f, 0.0f, 1.0f};
                AddWarning(result.warnings, options, MeshImportWarningSeverity::Warn,
                           "mesh has no tangents; using default (1,0,0,1)");
            }

            result.vertices.push_back(dv);
        }

        // Enforce index cap before appending (mNumFaces counts faces for this mesh reference).
        const auto indexBase64 = static_cast<std::uint64_t>(result.indices.size());
        const auto indicesToAdd64 =
            static_cast<std::uint64_t>(srcMesh->mNumFaces) * static_cast<std::uint64_t>(3);
        const auto newIndexCount = indexBase64 + indicesToAdd64;
        if (newIndexCount > static_cast<std::uint64_t>(options.maxIndices)) {
            return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                           "index count exceeds cap (" +
                                               std::to_string(options.maxIndices) +
                                               "), got >= " + std::to_string(newIndexCount),
                                           duct::ErrorSubsystem::Tooling);
        }

        // Append face indices (offset by vertex base)
        for (unsigned int f = 0; f < srcMesh->mNumFaces; ++f) {
            const aiFace& face = srcMesh->mFaces[f];
            if (face.mNumIndices != 3) {
                return duct::Result<void>::Err(
                    duct::ErrorCode::InvalidData,
                    "Mesh face is not triangular after Assimp triangulation",
                    duct::ErrorSubsystem::Tooling);
            }
            for (unsigned int j = 0; j < face.mNumIndices; ++j) {
                if (face.mIndices[j] >= srcMesh->mNumVertices) {
                    return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                                   "Mesh face index is out of bounds",
                                                   duct::ErrorSubsystem::Tooling);
                }
                // A reflected baked transform reverses winding, while normals use its inverse
                // transpose.
                const unsigned int corner =
                    Upper3x3Determinant(localTransform) < 0.0f && j != 0 ? 3 - j : j;
                result.indices.push_back(vertexBase + face.mIndices[corner]);
            }
        }

        // Emit submesh
        duct::resource::MeshResource::SubMesh sub;
        sub.indexOffset =
            static_cast<std::uint32_t>(result.indices.size() - srcMesh->mNumFaces * 3);
        sub.indexCount = srcMesh->mNumFaces * 3;

        // Material slot: use mMaterialIndex if scene has materials, otherwise slot 0
        if (scene->mNumMaterials > 0 && srcMesh->mMaterialIndex < scene->mNumMaterials) {
            sub.materialSlot = srcMesh->mMaterialIndex;
        } else if (scene->mNumMaterials > 0) {
            return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                           "Mesh material index is out of range",
                                           duct::ErrorSubsystem::Tooling);
        } else {
            sub.materialSlot = 0;
            AddWarning(result.warnings, options, MeshImportWarningSeverity::Warn,
                       "scene has no materials; assigning placeholder material slot 0");
        }
        result.subMeshes.push_back(sub);
    }

    // Recurse children
    for (unsigned int c = 0; c < node->mNumChildren; ++c) {
        auto childResult = TraverseNode(scene, node->mChildren[c], localTransform, result, options);
        if (childResult.IsErr()) {
            return childResult;
        }
    }

    return duct::Result<void>::Ok();
}

auto ToString(const aiString& value) -> std::string {
    return std::string(value.C_Str(), value.length);
}

auto TryGetTextureUri(const aiMaterial& material, aiTextureType type) -> std::string {
    aiString path;
    if (material.GetTexture(type, 0, &path) == AI_SUCCESS && path.length > 0) {
        return ToString(path);
    }
    return {};
}

auto TextureFormatHint(const aiTexture& texture) -> std::string {
    const char* begin = texture.achFormatHint;
    const char* end = begin;
    const char* limit = begin + sizeof(texture.achFormatHint);
    while (end != limit && *end != '\0') {
        ++end;
    }
    return std::string(begin, end);
}

auto ExtractEmbeddedTextures(const aiScene& scene)
    -> duct::Result<std::vector<EmbeddedTextureSource>> {
    std::vector<EmbeddedTextureSource> textures;
    textures.reserve(scene.mNumTextures);
    if (scene.mNumTextures > 0 && scene.mTextures == nullptr) {
        return duct::Result<std::vector<EmbeddedTextureSource>>::Err(
            duct::ErrorCode::InvalidData, "Scene embedded texture array is null",
            duct::ErrorSubsystem::Tooling);
    }

    for (unsigned int i = 0; i < scene.mNumTextures; ++i) {
        const aiTexture* texture = scene.mTextures[i];
        if (texture == nullptr || texture->pcData == nullptr) {
            return duct::Result<std::vector<EmbeddedTextureSource>>::Err(
                duct::ErrorCode::InvalidData, "Embedded texture " + std::to_string(i) + " is null",
                duct::ErrorSubsystem::Tooling);
        }

        EmbeddedTextureSource source;
        source.uri = "*" + std::to_string(i);
        source.formatHint = TextureFormatHint(*texture);

        if (texture->mHeight == 0) {
            if (texture->mWidth == 0) {
                return duct::Result<std::vector<EmbeddedTextureSource>>::Err(
                    duct::ErrorCode::InvalidData,
                    "Compressed embedded texture " + source.uri + " is empty",
                    duct::ErrorSubsystem::Tooling);
            }
            source.encoding = EmbeddedTextureEncoding::Compressed;
            source.bytes.resize(static_cast<std::size_t>(texture->mWidth));
            std::memcpy(source.bytes.data(), texture->pcData, source.bytes.size());
        } else {
            if (texture->mWidth == 0) {
                return duct::Result<std::vector<EmbeddedTextureSource>>::Err(
                    duct::ErrorCode::InvalidData,
                    "Uncompressed embedded texture " + source.uri + " has invalid dimensions",
                    duct::ErrorSubsystem::Tooling);
            }
            const auto pixelCount = CheckedMul(static_cast<std::size_t>(texture->mWidth),
                                               static_cast<std::size_t>(texture->mHeight));
            if (!pixelCount.has_value()) {
                return duct::Result<std::vector<EmbeddedTextureSource>>::Err(
                    duct::ErrorCode::InvalidData,
                    "Uncompressed embedded texture " + source.uri + " dimensions overflow",
                    duct::ErrorSubsystem::Tooling);
            }
            const auto byteCount = CheckedMul(*pixelCount, sizeof(aiTexel));
            if (!byteCount.has_value()) {
                return duct::Result<std::vector<EmbeddedTextureSource>>::Err(
                    duct::ErrorCode::InvalidData,
                    "Uncompressed embedded texture " + source.uri + " byte size overflow",
                    duct::ErrorSubsystem::Tooling);
            }
            source.encoding = EmbeddedTextureEncoding::Bgra8;
            source.width = texture->mWidth;
            source.height = texture->mHeight;
            source.bytes.resize(*byteCount);
            std::memcpy(source.bytes.data(), texture->pcData, source.bytes.size());
        }

        textures.push_back(std::move(source));
    }

    return duct::Result<std::vector<EmbeddedTextureSource>>::Ok(std::move(textures));
}

auto ExtractMaterialSlotInfo(const aiMaterial& material, std::uint32_t slot,
                             std::vector<MeshImportWarning>& warnings,
                             const MeshImportOptions& options) -> MaterialSlotInfo {
    MaterialSlotInfo info;
    info.materialSlot = slot;

    aiString name;
    if (material.Get(AI_MATKEY_NAME, name) == AI_SUCCESS && name.length > 0) {
        info.materialName = ToString(name);
    }

    // Albedo texture: BASE_COLOR
    info.albedoTextureUri = TryGetTextureUri(material, aiTextureType_BASE_COLOR);

    // Metallic-roughness texture
    info.metallicRoughnessTextureUri =
        TryGetTextureUri(material, aiTextureType_GLTF_METALLIC_ROUGHNESS);

    info.normalTextureUri = TryGetTextureUri(material, aiTextureType_NORMALS);
    info.occlusionTextureUri = TryGetTextureUri(material, aiTextureType_LIGHTMAP);
    info.emissiveTextureUri = TryGetTextureUri(material, aiTextureType_EMISSIVE);

    const std::array textureTypes{aiTextureType_BASE_COLOR, aiTextureType_NORMALS,
                                  aiTextureType_GLTF_METALLIC_ROUGHNESS, aiTextureType_EMISSIVE,
                                  aiTextureType_LIGHTMAP};
    for (std::size_t i = 0; i < textureTypes.size(); ++i) {
        const auto type = textureTypes[i];
        auto& sampling = info.textureSampling[i];
        const auto wrap = [](int mode) {
            switch (mode) {
            case aiTextureMapMode_Wrap:
                return resource::TextureWrap::Repeat;
            case aiTextureMapMode_Clamp:
                return resource::TextureWrap::Clamp;
            case aiTextureMapMode_Mirror:
                return resource::TextureWrap::Mirror;
            default:
                return static_cast<resource::TextureWrap>(UINT32_MAX);
            }
        };
        int mode = aiTextureMapMode_Wrap;
        if (material.Get(AI_MATKEY_MAPPINGMODE_U(type, 0), mode) == AI_SUCCESS) {
            sampling.sampler.wrapU = wrap(mode);
        }
        mode = aiTextureMapMode_Wrap;
        if (material.Get(AI_MATKEY_MAPPINGMODE_V(type, 0), mode) == AI_SUCCESS) {
            sampling.sampler.wrapV = wrap(mode);
        }
        int filter = 0;
        if (material.Get(AI_MATKEY_GLTF_MAPPINGFILTER_MAG(type, 0), filter) == AI_SUCCESS) {
            sampling.sampler.magFilter = filter == 9728 ? resource::TextureFilter::Nearest
                                         : filter == 9729
                                             ? resource::TextureFilter::Linear
                                             : static_cast<resource::TextureFilter>(UINT32_MAX);
        }
        if (material.Get(AI_MATKEY_GLTF_MAPPINGFILTER_MIN(type, 0), filter) == AI_SUCCESS) {
            switch (filter) {
            case 9728:
                sampling.sampler.minFilter = resource::TextureMinFilter::Nearest;
                break;
            case 9729:
                sampling.sampler.minFilter = resource::TextureMinFilter::Linear;
                break;
            case 9984:
                sampling.sampler.minFilter = resource::TextureMinFilter::NearestMipmapNearest;
                break;
            case 9985:
                sampling.sampler.minFilter = resource::TextureMinFilter::LinearMipmapNearest;
                break;
            case 9986:
                sampling.sampler.minFilter = resource::TextureMinFilter::NearestMipmapLinear;
                break;
            case 9987:
                sampling.sampler.minFilter = resource::TextureMinFilter::LinearMipmapLinear;
                break;
            default:
                sampling.sampler.minFilter = static_cast<resource::TextureMinFilter>(UINT32_MAX);
                break;
            }
        }
        int uv = 0;
        if (material.Get(AI_MATKEY_UVWSRC(type, 0), uv) == AI_SUCCESS && uv >= 0) {
            sampling.texCoord = static_cast<std::uint32_t>(uv);
        }
        aiUVTransform transform;
        if (material.Get(AI_MATKEY_UVTRANSFORM(type, 0), transform) == AI_SUCCESS) {
            auto& output = sampling.transform;
            output.scale = {transform.mScaling.x, transform.mScaling.y};
            output.rotation = transform.mRotation;
            const float cosine = std::cos(output.rotation);
            const float sine = std::sin(output.rotation);
            // FlipUVs already negated the importer's rotation and translation.y.
            // Remove the remaining glTF2Importer pivot/V compensation to recover glTF values.
            output.offset = {transform.mTranslation.x -
                                 0.5F * output.scale.x * (-cosine + sine + 1),
                             transform.mTranslation.y +
                                 0.5F * output.scale.y * (sine + cosine - 1) + 1 - output.scale.y};
        }
    }

    // Base color factor
    aiColor4D baseColor;
    if (material.Get(AI_MATKEY_BASE_COLOR, baseColor) == AI_SUCCESS) {
        bool finite = true;
        for (int i = 0; i < 4; ++i) {
            if (!std::isfinite((&baseColor.r)[i])) {
                finite = false;
                break;
            }
        }
        if (finite) {
            info.baseColorFactor = {baseColor.r, baseColor.g, baseColor.b, baseColor.a};
        } else {
            AddWarning(warnings, options, MeshImportWarningSeverity::Warn,
                       "material baseColorFactor is non-finite; using default");
        }
    }

    // Metallic factor
    float metallic = 1.0f;
    if (material.Get(AI_MATKEY_METALLIC_FACTOR, metallic) == AI_SUCCESS) {
        if (std::isfinite(metallic)) {
            info.metallicFactor = metallic;
        } else {
            AddWarning(warnings, options, MeshImportWarningSeverity::Warn,
                       "material metallicFactor is non-finite; using default");
        }
    }

    // Roughness factor
    float roughness = 1.0f;
    if (material.Get(AI_MATKEY_ROUGHNESS_FACTOR, roughness) == AI_SUCCESS) {
        if (std::isfinite(roughness)) {
            info.roughnessFactor = roughness;
        } else {
            AddWarning(warnings, options, MeshImportWarningSeverity::Warn,
                       "material roughnessFactor is non-finite; using default");
        }
    }

    aiColor3D emissive;
    if (material.Get(AI_MATKEY_COLOR_EMISSIVE, emissive) == AI_SUCCESS) {
        if (IsFiniteColor3(emissive)) {
            info.emissiveFactor = {emissive.r, emissive.g, emissive.b};
        } else {
            AddWarning(warnings, options, MeshImportWarningSeverity::Warn,
                       "material emissiveFactor is non-finite; using default");
        }
    }

    float emissiveIntensity = 1.0f;
    if (material.Get(AI_MATKEY_EMISSIVE_INTENSITY, emissiveIntensity) == AI_SUCCESS) {
        for (float& channel : info.emissiveFactor) {
            channel *= emissiveIntensity;
        }
    }
    float transmission = 0.0f;
    info.hasTransmission = material.Get(AI_MATKEY_TRANSMISSION_FACTOR, transmission) == AI_SUCCESS;
    // Assimp 6.0.4 glTF2Importer writes $tex.file.strength, not the GltfMaterial.h macro key.
    material.Get(_AI_MATKEY_TEXTURE_BASE ".strength", aiTextureType_LIGHTMAP, 0,
                 info.occlusionStrength);

    // Assimp exposes glTF normalTexture.scale as the generic per-texture scale
    // property scoped to aiTextureType_NORMALS, not as part of the texture URI.
    float normalScale = 1.0f;
    if (material.Get(AI_MATKEY_GLTF_TEXTURE_SCALE(aiTextureType_NORMALS, 0), normalScale) ==
        AI_SUCCESS) {
        if (std::isfinite(normalScale)) {
            info.normalScale = normalScale;
        } else {
            AddWarning(warnings, options, MeshImportWarningSeverity::Warn,
                       "material normalTexture.scale is non-finite; using default");
        }
    }

    // Alpha mode
    aiString alphaMode;
    if (material.Get(AI_MATKEY_GLTF_ALPHAMODE, alphaMode) == AI_SUCCESS && alphaMode.length > 0) {
        info.alphaMode = ToString(alphaMode);
    }

    // Alpha cutoff
    float alphaCutoff = 0.5f;
    if (material.Get(AI_MATKEY_GLTF_ALPHACUTOFF, alphaCutoff) == AI_SUCCESS) {
        info.alphaCutoff = std::isfinite(alphaCutoff) ? alphaCutoff : 0.5f;
    }

    // Double sided
    int twoSided = 0;
    if (material.Get(AI_MATKEY_TWOSIDED, twoSided) == AI_SUCCESS) {
        info.doubleSided = (twoSided != 0);
    }

    return info;
}

auto ExtractMaterialSlots(const aiScene& scene, std::vector<MeshImportWarning>& warnings,
                          const MeshImportOptions& options) -> std::vector<MaterialSlotInfo> {
    std::vector<MaterialSlotInfo> slots;
    slots.reserve(scene.mNumMaterials);
    for (unsigned int i = 0; i < scene.mNumMaterials; ++i) {
        const aiMaterial* material = scene.mMaterials[i];
        if (material != nullptr) {
            slots.push_back(ExtractMaterialSlotInfo(*material, i, warnings, options));
        } else {
            MaterialSlotInfo info;
            info.materialSlot = i;
            slots.push_back(std::move(info));
        }
    }
    return slots;
}

} // namespace

auto ImportMeshAssimp(const std::filesystem::path& path, const MeshImportOptions& options)
    -> duct::Result<MeshImportResult> {

    const auto extension = detail::LowerExtension(path);
    if (extension == ".gltf" || extension == ".glb")
        return duct::Result<MeshImportResult>::Err(
            duct::ErrorCode::InvalidPath, "glTF sources must use the dedicated glTF importer",
            duct::ErrorSubsystem::Tooling);

    TraverseResult result;
    Assimp::Importer importer;

    // glTF and Duct texture rows use a top-left origin. Convert Assimp's bottom-left UVs
    // back before publishing mesh data; authored tangents retain their glTF handedness.
    unsigned int flags = aiProcess_Triangulate | aiProcess_ValidateDataStructure |
                         aiProcess_SortByPType | aiProcess_FlipUVs;

    const aiScene* scene = importer.ReadFile(path.string(), flags);

    if (scene == nullptr) {
        return duct::Result<MeshImportResult>::Err(duct::ErrorCode::AssetCorrupted,
                                                   std::string("Assimp failed to parse file: ") +
                                                       importer.GetErrorString(),
                                                   duct::ErrorSubsystem::Tooling);
    }

    if (scene->mRootNode == nullptr) {
        return duct::Result<MeshImportResult>::Err(duct::ErrorCode::AssetCorrupted,
                                                   "Scene has null root node",
                                                   duct::ErrorSubsystem::Tooling);
    }

    if (scene->mNumMeshes == 0) {
        return duct::Result<MeshImportResult>::Err(duct::ErrorCode::InvalidData,
                                                   "Scene contains no meshes",
                                                   duct::ErrorSubsystem::Tooling);
    }

    // Reject unsupported features
    if (scene->mNumAnimations > 0) {
        return duct::Result<MeshImportResult>::Err(
            duct::ErrorCode::InvalidData,
            "Scene contains animations (" + std::to_string(scene->mNumAnimations) +
                "), which are not supported by this importer",
            duct::ErrorSubsystem::Tooling);
    }

    for (unsigned int i = 0; i < scene->mNumMeshes; ++i) {
        const aiMesh* mesh = scene->mMeshes[i];
        if (mesh == nullptr) {
            return duct::Result<MeshImportResult>::Err(
                duct::ErrorCode::InvalidData,
                "Scene contains a null mesh pointer at index " + std::to_string(i),
                duct::ErrorSubsystem::Tooling);
        }
        if (mesh->HasBones()) {
            return duct::Result<MeshImportResult>::Err(
                duct::ErrorCode::InvalidData,
                "Mesh " + std::to_string(i) + " contains bones, which are not supported",
                duct::ErrorSubsystem::Tooling);
        }
        if (mesh->mNumAnimMeshes > 0) {
            return duct::Result<MeshImportResult>::Err(
                duct::ErrorCode::InvalidData,
                "Mesh " + std::to_string(i) + " contains morph targets, which are not supported",
                duct::ErrorSubsystem::Tooling);
        }
        // Reject point/line primitives
        if (mesh->mPrimitiveTypes != 0 &&
            (mesh->mPrimitiveTypes & ~aiPrimitiveType_TRIANGLE) != 0) {
            unsigned int nonTri = mesh->mPrimitiveTypes & ~aiPrimitiveType_TRIANGLE;
            if (nonTri & (aiPrimitiveType_POINT | aiPrimitiveType_LINE)) {
                return duct::Result<MeshImportResult>::Err(
                    duct::ErrorCode::InvalidData,
                    "Mesh " + std::to_string(i) + " contains non-triangle primitives (type mask: " +
                        std::to_string(mesh->mPrimitiveTypes) + ")",
                    duct::ErrorSubsystem::Tooling);
            }
        }
    }

    // Enforce vertex/index caps
    std::uint64_t totalVertices = 0;
    std::uint64_t totalIndices = 0;
    for (unsigned int i = 0; i < scene->mNumMeshes; ++i) {
        const aiMesh* mesh = scene->mMeshes[i];
        if (mesh == nullptr) {
            continue;
        }
        totalVertices += mesh->mNumVertices;
        totalIndices += static_cast<std::uint64_t>(mesh->mNumFaces) * 3;
        if (totalVertices > options.maxVertices) {
            return duct::Result<MeshImportResult>::Err(
                duct::ErrorCode::InvalidData,
                "vertex count exceeds cap (" + std::to_string(options.maxVertices) +
                    "), got >= " + std::to_string(totalVertices),
                duct::ErrorSubsystem::Tooling);
        }
        if (totalIndices > options.maxIndices) {
            return duct::Result<MeshImportResult>::Err(
                duct::ErrorCode::InvalidData,
                "index count exceeds cap (" + std::to_string(options.maxIndices) +
                    "), got >= " + std::to_string(totalIndices),
                duct::ErrorSubsystem::Tooling);
        }
    }

    std::vector<unsigned int> generatedTangentMeshes;
    for (unsigned int i = 0; i < scene->mNumMeshes; ++i) {
        if (!scene->mMeshes[i]->HasTangentsAndBitangents()) {
            generatedTangentMeshes.push_back(i);
        }
    }
    if (!generatedTangentMeshes.empty()) {
        scene = importer.ApplyPostProcessing(aiProcess_CalcTangentSpace);
        if (scene == nullptr) {
            return duct::Result<MeshImportResult>::Err(
                duct::ErrorCode::AssetCorrupted,
                std::string("Assimp failed to generate tangents: ") + importer.GetErrorString(),
                duct::ErrorSubsystem::Tooling);
        }
        // Assimp generates bitangents opposite to dP/dV. Duct's tangent sign reconstructs
        // dP/dV as cross(normal, tangent) * sign; authored glTF tangents already use this rule.
        for (const auto meshIndex : generatedTangentMeshes) {
            auto& mesh = *scene->mMeshes[meshIndex];
            if (mesh.HasTangentsAndBitangents()) {
                for (unsigned int vertex = 0; vertex < mesh.mNumVertices; ++vertex) {
                    mesh.mBitangents[vertex] *= -1.0F;
                }
            }
        }
    }

    result.vertices.reserve(static_cast<std::size_t>(totalVertices));
    result.indices.reserve(static_cast<std::size_t>(totalIndices));
    result.subMeshes.reserve(scene->mNumMeshes);

    // Traverse scene graph, bake transforms, collect geometry
    aiMatrix4x4 identity;
    auto traverseResult = TraverseNode(scene, scene->mRootNode, identity, result, options);
    if (traverseResult.IsErr()) {
        return duct::Result<MeshImportResult>::Err(std::move(traverseResult).TakeError());
    }

    if (result.vertices.empty()) {
        return duct::Result<MeshImportResult>::Err(duct::ErrorCode::InvalidData,
                                                   "Imported mesh has zero vertices",
                                                   duct::ErrorSubsystem::Tooling);
    }
    if (result.indices.empty()) {
        return duct::Result<MeshImportResult>::Err(duct::ErrorCode::InvalidData,
                                                   "Imported mesh has zero indices",
                                                   duct::ErrorSubsystem::Tooling);
    }

    // Compute AABB
    duct::math::AABB aabb{result.vertices[0].position, result.vertices[0].position};
    for (const auto& v : result.vertices) {
        aabb.min = duct::math::Min(aabb.min, v.position);
        aabb.max = duct::math::Max(aabb.max, v.position);
    }

    duct::resource::MeshResource mesh(std::move(result.vertices), std::move(result.indices), aabb,
                                      std::move(result.subMeshes));

    auto embeddedTexturesResult = ExtractEmbeddedTextures(*scene);
    if (embeddedTexturesResult.IsErr()) {
        return duct::Result<MeshImportResult>::Err(std::move(embeddedTexturesResult).TakeError());
    }

    // Extract material slots before moving warnings.
    auto materialSlotsVec = ExtractMaterialSlots(*scene, result.warnings, options);

    MeshImportResult importResult(std::move(mesh), static_cast<std::uint32_t>(scene->mNumMeshes));
    importResult.warnings = std::move(result.warnings);
    importResult.materialSlots = std::move(materialSlotsVec);
    importResult.embeddedTextures = std::move(embeddedTexturesResult).Unwrap();
    importResult.subMeshCount = static_cast<std::uint32_t>(importResult.mesh.GetSubMeshes().size());
    std::uint32_t maxMaterialSlot = 0;
    for (const auto& subMesh : importResult.mesh.GetSubMeshes()) {
        if (subMesh.materialSlot > maxMaterialSlot) {
            maxMaterialSlot = subMesh.materialSlot;
        }
    }
    importResult.materialSlotCount =
        importResult.mesh.GetSubMeshes().empty() ? 0U : maxMaterialSlot + 1U;

    // Scene name from Assimp
    if (scene->mName.length > 0) {
        importResult.sceneName = std::string(scene->mName.C_Str(), scene->mName.length);
    }

    // AI_SCENE_FLAGS_INCOMPLETE check
    if (scene->mFlags & AI_SCENE_FLAGS_INCOMPLETE) {
        importResult.incompleteScene = true;
        if (importResult.warnings.size() < options.maxWarnings) {
            if (importResult.warnings.size() == options.maxWarnings - 1) {
                importResult.warnings.push_back(
                    {MeshImportWarningSeverity::Warn, "additional import warnings suppressed"});
            } else {
                importResult.warnings.push_back(
                    {MeshImportWarningSeverity::Warn,
                     "Assimp reports AI_SCENE_FLAGS_INCOMPLETE for this scene"});
            }
        }
    }

    importResult.warningCount = static_cast<std::uint32_t>(importResult.warnings.size());
    return duct::Result<MeshImportResult>::Ok(std::move(importResult));
}

} // namespace duct::asset_importer
