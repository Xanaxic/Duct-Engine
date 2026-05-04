#pragma once

#include "engine/core/math/geometry.h"
#include "engine/core/math/vec2.h"
#include "engine/core/math/vec3.h"
#include "engine/core/math/vec4.h"
#include "engine/resource/resource_base.h"
#include "engine/resource/resource_traits.h"

#include <cstddef>
#include <cstdint>
#include <span>
#include <type_traits>
#include <vector>

namespace duct::resource {

enum class MeshVertexFormat : std::uint8_t {
    StaticPbr,
};

struct StaticMeshVertex {
    duct::math::float3 position;
    duct::math::float3 normal;
    duct::math::float2 texCoord0;
    duct::math::float4 tangent; // w = handedness sign
};

static_assert(sizeof(StaticMeshVertex) == 48, "StaticMeshVertex must be 48 bytes");
static_assert(std::is_standard_layout_v<StaticMeshVertex>,
              "StaticMeshVertex must stay standard-layout");
static_assert(std::is_trivially_copyable_v<StaticMeshVertex>,
              "StaticMeshVertex must stay trivially copyable");
static_assert(offsetof(StaticMeshVertex, position) == 0,
              "StaticMeshVertex position offset changed");
static_assert(offsetof(StaticMeshVertex, normal) == 12, "StaticMeshVertex normal offset changed");
static_assert(offsetof(StaticMeshVertex, texCoord0) == 24,
              "StaticMeshVertex texCoord0 offset changed");
static_assert(offsetof(StaticMeshVertex, tangent) == 32, "StaticMeshVertex tangent offset changed");

class MeshResource : public ResourceBase {
  public:
    struct SubMesh {
        std::uint32_t indexOffset = 0;
        std::uint32_t indexCount = 0;
        std::uint32_t materialSlot = 0;
    };

    MeshResource();

    MeshResource(std::vector<StaticMeshVertex> vertices, std::vector<std::uint32_t> indices,
                 std::vector<SubMesh> subMeshes = {});

    MeshResource(std::vector<StaticMeshVertex> vertices, std::vector<std::uint32_t> indices,
                 duct::math::AABB boundingBox, std::vector<SubMesh> subMeshes = {});

    MeshResource(MeshResource&&) noexcept = default;

    [[nodiscard]] auto GetFormat() const noexcept -> MeshVertexFormat;
    [[nodiscard]] static constexpr auto GetVertexStride() noexcept -> std::uint32_t {
        return static_cast<std::uint32_t>(sizeof(StaticMeshVertex));
    }
    [[nodiscard]] auto GetVertices() const noexcept -> std::span<const StaticMeshVertex>;
    [[nodiscard]] auto GetIndices() const noexcept -> std::span<const std::uint32_t>;
    [[nodiscard]] auto GetBoundingBox() const noexcept -> const duct::math::AABB&;
    [[nodiscard]] auto GetVertexCount() const noexcept -> std::uint32_t;
    [[nodiscard]] auto GetIndexCount() const noexcept -> std::uint32_t;
    [[nodiscard]] auto GetSubMeshes() const noexcept -> std::span<const SubMesh>;
    [[nodiscard]] auto HasIndices() const noexcept -> bool;

  private:
    MeshVertexFormat format_ = MeshVertexFormat::StaticPbr;
    std::vector<StaticMeshVertex> vertices_;
    std::vector<std::uint32_t> indices_;
    duct::math::AABB boundingBox_;
    std::vector<SubMesh> subMeshes_;
};

[[nodiscard]] auto WriteMeshToBytes(const MeshResource& mesh) -> Result<std::vector<std::byte>>;

} // namespace duct::resource

DUCT_RESOURCE_TRAITS(duct::resource::MeshResource, "duct.resource.MeshResource")
