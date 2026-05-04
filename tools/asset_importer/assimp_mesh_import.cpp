#include "assimp_mesh_import.h"

#include <assimp/Importer.hpp>
#include <assimp/postprocess.h>
#include <assimp/scene.h>

#include <cmath>
#include <cstdint>
#include <limits>
#include <string>
#include <vector>

namespace duct::asset_importer {

namespace {

// Apply inverse-transpose 3x3 of the upper-left of a 4x4 matrix.
// Used for transforming normals and tangents.
auto IsFiniteVector(const aiVector3D& v) -> bool {
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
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
    std::uint32_t warningCount = 0;
};

auto TraverseNode(const aiScene* scene, const aiNode* node, const aiMatrix4x4& parentTransform,
                  TraverseResult& result) -> duct::Result<void> {
    aiMatrix4x4 localTransform = parentTransform * node->mTransformation;

    for (unsigned int i = 0; i < node->mNumMeshes; ++i) {
        unsigned int meshIndex = node->mMeshes[i];
        if (meshIndex >= scene->mNumMeshes) {
            return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                           "Node references mesh index out of range");
        }
        const aiMesh* srcMesh = scene->mMeshes[meshIndex];
        if (srcMesh == nullptr || srcMesh->mVertices == nullptr || srcMesh->mNumVertices == 0) {
            return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                           "Mesh has no position data");
        }
        if (srcMesh->mNumFaces == 0) {
            return duct::Result<void>::Err(duct::ErrorCode::InvalidData, "Mesh has no faces");
        }

        const auto vertexBase64 = static_cast<std::uint64_t>(result.vertices.size());
        const auto newVertexCount = vertexBase64 + srcMesh->mNumVertices;
        if (newVertexCount > std::numeric_limits<std::uint32_t>::max()) {
            return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                           "Imported vertex count exceeds uint32_t");
        }

        std::uint32_t vertexBase = static_cast<std::uint32_t>(result.vertices.size());
        const NormalTransform normalTransform = MakeNormalTransform(localTransform);

        // Transform and append vertices
        for (unsigned int v = 0; v < srcMesh->mNumVertices; ++v) {
            duct::resource::StaticMeshVertex dv;

            // Position
            aiVector3D pos = localTransform * srcMesh->mVertices[v];
            if (!IsFiniteVector(pos)) {
                return duct::Result<void>::Err(
                    duct::ErrorCode::InvalidData,
                    "Mesh contains non-finite transformed position data");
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
                    ++result.warningCount;
                }
            } else {
                dv.normal = {0.0f, 1.0f, 0.0f};
                ++result.warningCount;
            }

            // TexCoord0
            if (srcMesh->HasTextureCoords(0)) {
                dv.texCoord0 = {srcMesh->mTextureCoords[0][v].x, srcMesh->mTextureCoords[0][v].y};
                if (!std::isfinite(dv.texCoord0.x) || !std::isfinite(dv.texCoord0.y)) {
                    dv.texCoord0 = {0.0f, 0.0f};
                    ++result.warningCount;
                }
            } else {
                dv.texCoord0 = {0.0f, 0.0f};
                ++result.warningCount;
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
                    ++result.warningCount;
                }
            } else {
                dv.tangent = {1.0f, 0.0f, 0.0f, 1.0f};
                ++result.warningCount;
            }

            result.vertices.push_back(dv);
        }

        // Append face indices (offset by vertex base)
        for (unsigned int f = 0; f < srcMesh->mNumFaces; ++f) {
            const aiFace& face = srcMesh->mFaces[f];
            if (face.mNumIndices != 3) {
                return duct::Result<void>::Err(
                    duct::ErrorCode::InvalidData,
                    "Mesh face is not triangular after Assimp triangulation");
            }
            for (unsigned int j = 0; j < face.mNumIndices; ++j) {
                if (face.mIndices[j] >= srcMesh->mNumVertices) {
                    return duct::Result<void>::Err(duct::ErrorCode::InvalidData,
                                                   "Mesh face index is out of bounds");
                }
                result.indices.push_back(vertexBase + face.mIndices[j]);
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
                                           "Mesh material index is out of range");
        } else {
            sub.materialSlot = 0;
            ++result.warningCount;
        }
        result.subMeshes.push_back(sub);
    }

    // Recurse children
    for (unsigned int c = 0; c < node->mNumChildren; ++c) {
        auto childResult = TraverseNode(scene, node->mChildren[c], localTransform, result);
        if (childResult.IsErr()) {
            return childResult;
        }
    }

    return duct::Result<void>::Ok();
}

} // namespace

auto ImportMeshAssimp(const std::filesystem::path& path) -> duct::Result<MeshImportResult> {

    Assimp::Importer importer;

    // Conservative import flags: triangulate, validate, sort by primitive type
    unsigned int flags =
        aiProcess_Triangulate | aiProcess_ValidateDataStructure | aiProcess_SortByPType;

    const aiScene* scene = importer.ReadFile(path.string(), flags);

    if (scene == nullptr) {
        return duct::Result<MeshImportResult>::Err(duct::ErrorCode::AssetCorrupted,
                                                   std::string("Assimp failed to parse file: ") +
                                                       importer.GetErrorString());
    }

    if (scene->mRootNode == nullptr) {
        return duct::Result<MeshImportResult>::Err(duct::ErrorCode::AssetCorrupted,
                                                   "Scene has null root node");
    }

    if (scene->mNumMeshes == 0) {
        return duct::Result<MeshImportResult>::Err(duct::ErrorCode::InvalidData,
                                                   "Scene contains no meshes");
    }

    // Reject unsupported features
    if (scene->mNumAnimations > 0) {
        return duct::Result<MeshImportResult>::Err(duct::ErrorCode::InvalidData,
                                                   "Scene contains animations (" +
                                                       std::to_string(scene->mNumAnimations) +
                                                       "), which are not supported in Batch 8");
    }

    for (unsigned int i = 0; i < scene->mNumMeshes; ++i) {
        const aiMesh* mesh = scene->mMeshes[i];
        if (mesh == nullptr) {
            return duct::Result<MeshImportResult>::Err(
                duct::ErrorCode::InvalidData,
                "Scene contains a null mesh pointer at index " + std::to_string(i));
        }
        if (mesh->HasBones()) {
            return duct::Result<MeshImportResult>::Err(
                duct::ErrorCode::InvalidData,
                "Mesh " + std::to_string(i) + " contains bones, which are not supported");
        }
        if (mesh->mNumAnimMeshes > 0) {
            return duct::Result<MeshImportResult>::Err(
                duct::ErrorCode::InvalidData,
                "Mesh " + std::to_string(i) + " contains morph targets, which are not supported");
        }
        // Reject point/line primitives
        if (mesh->mPrimitiveTypes != 0 &&
            (mesh->mPrimitiveTypes & ~aiPrimitiveType_TRIANGLE) != 0) {
            unsigned int nonTri = mesh->mPrimitiveTypes & ~aiPrimitiveType_TRIANGLE;
            if (nonTri & (aiPrimitiveType_POINT | aiPrimitiveType_LINE)) {
                return duct::Result<MeshImportResult>::Err(
                    duct::ErrorCode::InvalidData,
                    "Mesh " + std::to_string(i) + " contains non-triangle primitives (type mask: " +
                        std::to_string(mesh->mPrimitiveTypes) + ")");
            }
        }
    }

    // Traverse scene graph, bake transforms, collect geometry
    TraverseResult result;
    aiMatrix4x4 identity;
    auto traverseResult = TraverseNode(scene, scene->mRootNode, identity, result);
    if (traverseResult.IsErr()) {
        return duct::Result<MeshImportResult>::Err(traverseResult.GetError(),
                                                   std::string(traverseResult.GetMessage()));
    }

    if (result.vertices.empty()) {
        return duct::Result<MeshImportResult>::Err(duct::ErrorCode::InvalidData,
                                                   "Imported mesh has zero vertices");
    }
    if (result.indices.empty()) {
        return duct::Result<MeshImportResult>::Err(duct::ErrorCode::InvalidData,
                                                   "Imported mesh has zero indices");
    }

    // Compute AABB
    duct::math::AABB aabb{result.vertices[0].position, result.vertices[0].position};
    for (const auto& v : result.vertices) {
        aabb.min = duct::math::Min(aabb.min, v.position);
        aabb.max = duct::math::Max(aabb.max, v.position);
    }

    duct::resource::MeshResource mesh(std::move(result.vertices), std::move(result.indices), aabb,
                                      std::move(result.subMeshes));

    MeshImportResult importResult{std::move(mesh), static_cast<std::uint32_t>(scene->mNumMeshes), 0,
                                  0, result.warningCount};
    importResult.subMeshCount = static_cast<std::uint32_t>(importResult.mesh.GetSubMeshes().size());
    std::uint32_t maxMaterialSlot = 0;
    for (const auto& subMesh : importResult.mesh.GetSubMeshes()) {
        if (subMesh.materialSlot > maxMaterialSlot) {
            maxMaterialSlot = subMesh.materialSlot;
        }
    }
    importResult.materialSlotCount =
        importResult.mesh.GetSubMeshes().empty() ? 0U : maxMaterialSlot + 1U;

    return duct::Result<MeshImportResult>::Ok(std::move(importResult));
}

} // namespace duct::asset_importer
