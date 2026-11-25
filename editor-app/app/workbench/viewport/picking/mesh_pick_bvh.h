#pragma once

#include "engine/core/math/geometry.h"
#include "engine/core/math/mat4.h"

#include <cstdint>
#include <optional>
#include <vector>

namespace duct::resource {
class MeshResource;
}

namespace duct::editor {

struct MeshPickHit {
    std::uint32_t triangle = 0;
    math::float3 position{};
    float distance = 0;
};

class MeshPickBvh {
  public:
    explicit MeshPickBvh(const resource::MeshResource& mesh);
    [[nodiscard]] auto Pick(const resource::MeshResource& mesh, const math::Ray& local,
                            const math::Ray& world, const math::float4x4& worldFromLocal,
                            float limit) const -> std::optional<MeshPickHit>;

  private:
    struct Node {
        math::AABB bounds{};
        std::uint32_t first = 0;
        // Leaves use first/count in triangles_; internal nodes use first and first+1.
        std::uint32_t count = 0;
    };
    std::vector<Node> nodes_;
    std::vector<std::uint32_t> triangles_;
};

} // namespace duct::editor
