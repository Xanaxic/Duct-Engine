#include "engine/resource/resource_types/mesh_resource.h"
#include "engine/core/error/assert.h"
#include "engine/core/error/result.h"

#include <limits>

namespace duct::resource {

// Helper: compute AABB from vertices
static auto ComputeAABB(std::span<const StaticMeshVertex> vertices) -> duct::math::AABB {
    if (vertices.empty()) {
        return {};
    }
    duct::math::AABB bounds{vertices[0].position, vertices[0].position};
    for (std::size_t i = 1; i < vertices.size(); ++i) {
        bounds.min = duct::math::Min(bounds.min, vertices[i].position);
        bounds.max = duct::math::Max(bounds.max, vertices[i].position);
    }
    return bounds;
}

// Validate SubMesh ranges via DUCT_ASSERT
static void ValidateSubMeshes(std::span<const std::uint32_t> indices,
                              std::span<const MeshResource::SubMesh> subMeshes) {
    for (const auto& sub : subMeshes) {
        std::size_t end = static_cast<std::size_t>(sub.indexOffset) + sub.indexCount;
        DUCT_ASSERT(end <= indices.size(), "SubMesh range exceeds index buffer bounds");
    }
}

MeshResource::MeshResource() : ResourceBase(ResourceTypeHash("duct.resource.MeshResource")) {}

MeshResource::MeshResource(std::vector<StaticMeshVertex> vertices,
                           std::vector<std::uint32_t> indices, std::vector<SubMesh> subMeshes)
    : ResourceBase(ResourceTypeHash("duct.resource.MeshResource")), vertices_(std::move(vertices)),
      indices_(std::move(indices)), subMeshes_(std::move(subMeshes)) {
    boundingBox_ = ComputeAABB(vertices_);
    if (!subMeshes_.empty()) {
        DUCT_ASSERT(!indices_.empty(), "SubMeshes require an index buffer");
        ValidateSubMeshes(indices_, subMeshes_);
    }
}

MeshResource::MeshResource(std::vector<StaticMeshVertex> vertices,
                           std::vector<std::uint32_t> indices, duct::math::AABB boundingBox,
                           std::vector<SubMesh> subMeshes)
    : ResourceBase(ResourceTypeHash("duct.resource.MeshResource")), vertices_(std::move(vertices)),
      indices_(std::move(indices)), boundingBox_(boundingBox), subMeshes_(std::move(subMeshes)) {
    if (!subMeshes_.empty()) {
        DUCT_ASSERT(!indices_.empty(), "SubMeshes require an index buffer");
        ValidateSubMeshes(indices_, subMeshes_);
    }
}

auto MeshResource::GetFormat() const noexcept -> MeshVertexFormat {
    return format_;
}

auto MeshResource::GetVertices() const noexcept -> std::span<const StaticMeshVertex> {
    return vertices_;
}

auto MeshResource::GetIndices() const noexcept -> std::span<const std::uint32_t> {
    return indices_;
}

auto MeshResource::GetBoundingBox() const noexcept -> const duct::math::AABB& {
    return boundingBox_;
}

auto MeshResource::GetVertexCount() const noexcept -> std::uint32_t {
    DUCT_ASSERT(vertices_.size() <=
                    static_cast<std::size_t>(std::numeric_limits<std::uint32_t>::max()),
                "vertex count exceeds uint32_t max");
    return static_cast<std::uint32_t>(vertices_.size());
}

auto MeshResource::GetIndexCount() const noexcept -> std::uint32_t {
    DUCT_ASSERT(indices_.size() <=
                    static_cast<std::size_t>(std::numeric_limits<std::uint32_t>::max()),
                "index count exceeds uint32_t max");
    return static_cast<std::uint32_t>(indices_.size());
}

auto MeshResource::GetSubMeshes() const noexcept -> std::span<const SubMesh> {
    return subMeshes_;
}

auto MeshResource::HasIndices() const noexcept -> bool {
    return !indices_.empty();
}

} // namespace duct::resource

auto duct::resource::ResourceTraits<duct::resource::MeshResource>::LoadFromBytes(
    std::span<const std::byte> /*data*/) -> duct::Result<duct::resource::MeshResource> {
    return duct::Result<duct::resource::MeshResource>::Err(
        duct::ErrorCode::InvalidData, "MeshResource binary loading is not supported in v0");
}
