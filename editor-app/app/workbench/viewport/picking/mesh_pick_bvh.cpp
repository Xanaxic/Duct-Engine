#include "mesh_pick_bvh.h"

#include "engine/core/math/epsilon.h"
#include "engine/core/math/intersections.h"
#include "engine/resource/resource_types/mesh_resource.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <limits>
#include <span>

namespace duct::editor {
namespace {

constexpr std::size_t kLeafTriangles = 8;

struct Primitive {
    math::AABB bounds;
    std::uint32_t index;
};

[[nodiscard]] auto ReadTriangle(std::span<const resource::StaticMeshVertex> vertices,
                                const std::uint32_t* indices) -> math::Triangle {
    return {vertices[indices[0]].position, vertices[indices[1]].position,
            vertices[indices[2]].position};
}

[[nodiscard]] auto Axis(math::float3 point, int axis) -> float {
    return axis == 0 ? point.x : axis == 1 ? point.y : point.z;
}

// The inverse model transform does not normalize the ray: its t is still in world units.
// Use exact-zero for parallel axes; a non-uniform transform can make valid components tiny.
[[nodiscard]] auto BoundsEntry(const math::Ray& ray, const math::AABB& bounds, float limit)
    -> float {
    constexpr float kMiss = std::numeric_limits<float>::infinity();
    double entry = 0;
    double exit = limit;
    for (int axis = 0; axis < 3; ++axis) {
        const double origin = Axis(ray.origin, axis);
        const double direction = Axis(ray.direction, axis);
        const double lower = Axis(bounds.min, axis);
        const double upper = Axis(bounds.max, axis);
        // Enclose boundary hits despite float ray/triangle and affine transform rounding.
        const double guard = 8 * std::numeric_limits<float>::epsilon() *
                             std::max({1.0, std::abs(origin), std::abs(lower), std::abs(upper)});
        if (direction == 0) {
            if (origin < lower - guard || origin > upper + guard)
                return kMiss;
            continue;
        }
        const double a = (lower - guard - origin) / direction;
        const double b = (upper + guard - origin) / direction;
        entry = std::max(entry, std::min(a, b));
        exit = std::min(exit, std::max(a, b));
        if (entry > exit)
            return kMiss;
    }
    return static_cast<float>(entry);
}

} // namespace

MeshPickBvh::MeshPickBvh(const resource::MeshResource& mesh) {
    const auto vertices = mesh.GetVertices();
    const auto indices = mesh.GetIndices();
    std::vector<Primitive> primitives;
    primitives.reserve(indices.size() / 3);
    for (std::size_t i = 0; i + 2 < indices.size(); i += 3) {
        const auto* corners = indices.data() + i;
        if (corners[0] >= vertices.size() || corners[1] >= vertices.size() ||
            corners[2] >= vertices.size())
            continue;
        const auto t = ReadTriangle(vertices, corners);
        if (!math::IsFinite(t.v0) || !math::IsFinite(t.v1) || !math::IsFinite(t.v2))
            continue;
        primitives.push_back(
            {{math::Min(math::Min(t.v0, t.v1), t.v2), math::Max(math::Max(t.v0, t.v1), t.v2)},
             static_cast<std::uint32_t>(i / 3)});
    }
    if (primitives.empty())
        return;
    triangles_.resize(primitives.size());
    nodes_.reserve(2 * std::bit_ceil((primitives.size() + kLeafTriangles - 1) / kLeafTriangles) -
                   1);
    nodes_.emplace_back();
    const auto build = [&](auto&& self, std::uint32_t slot, Primitive* begin,
                           Primitive* end) -> void {
        auto bounds = begin->bounds;
        for (auto* p = begin + 1; p != end; ++p) {
            bounds.min = math::Min(bounds.min, p->bounds.min);
            bounds.max = math::Max(bounds.max, p->bounds.max);
        }
        const auto count = static_cast<std::size_t>(end - begin);
        if (count <= kLeafTriangles) {
            const auto first = static_cast<std::uint32_t>(begin - primitives.data());
            nodes_[slot] = {bounds, first, static_cast<std::uint32_t>(count)};
            for (std::size_t i = 0; i < count; ++i)
                triangles_[first + i] = begin[i].index;
            return;
        }
        const auto extent = bounds.max - bounds.min;
        int axis = extent.y > extent.x ? 1 : 0;
        if (extent.z > Axis(extent, axis))
            axis = 2;
        auto* middle = begin + count / 2;
        std::nth_element(begin, middle, end, [axis](const Primitive& a, const Primitive& b) {
            return Axis(a.bounds.min, axis) + Axis(a.bounds.max, axis) <
                   Axis(b.bounds.min, axis) + Axis(b.bounds.max, axis);
        });
        const auto left = static_cast<std::uint32_t>(nodes_.size());
        nodes_[slot] = {bounds, left, 0};
        nodes_.resize(left + 2);
        self(self, left, begin, middle);
        self(self, left + 1, middle, end);
    };
    build(build, 0, primitives.data(), primitives.data() + primitives.size());
}

auto MeshPickBvh::Pick(const resource::MeshResource& mesh, const math::Ray& local,
                       const math::Ray& world, const math::float4x4& worldFromLocal,
                       float limit) const -> std::optional<MeshPickHit> {
    if (nodes_.empty() || !math::IsFinite(local.origin) || !math::IsFinite(local.direction))
        return {};
    auto tMax = [&] {
        return limit + 16 * std::numeric_limits<float>::epsilon() * std::max(1.0F, limit);
    };
    struct Branch {
        std::uint32_t node;
        float entry;
    };
    // Median splitting of UInt32 triangles bounds the number of deferred siblings.
    std::array<Branch, std::numeric_limits<std::uint32_t>::digits + 1> stack{};
    std::size_t size = 0;
    const auto root = BoundsEntry(local, nodes_.front().bounds, tMax());
    if (!std::isfinite(root))
        return {};
    stack[size++] = {0, root};
    const auto vertices = mesh.GetVertices();
    const auto indices = mesh.GetIndices();
    std::optional<MeshPickHit> best;
    while (size != 0) {
        const auto branch = stack[--size];
        if (branch.entry > tMax())
            continue;
        const auto& node = nodes_[branch.node];
        if (node.count == 0) {
            Branch left{node.first, BoundsEntry(local, nodes_[node.first].bounds, tMax())};
            Branch right{node.first + 1, BoundsEntry(local, nodes_[node.first + 1].bounds, tMax())};
            if (right.entry < left.entry)
                std::swap(left, right);
            if (std::isfinite(right.entry))
                stack[size++] = right;
            if (std::isfinite(left.entry))
                stack[size++] = left;
            continue;
        }
        for (std::uint32_t i = node.first, end = i + node.count; i < end; ++i) {
            const auto index = triangles_[i];
            const auto tri = ReadTriangle(vertices, indices.data() + 3 * std::size_t(index));
            float t, u, v;
            if (!math::IntersectRayTriangle(local, tri, t, u, v))
                continue;
            const auto hit = local.origin + local.direction * t;
            const auto point = worldFromLocal * math::float4{hit.x, hit.y, hit.z, 1};
            const math::float3 position{point.x, point.y, point.z};
            const auto offset = position - world.origin;
            const float along = math::Dot(offset, world.direction);
            const float distance = math::Length(offset);
            if (!std::isfinite(along) || along < 0 || !std::isfinite(distance) || distance > limit)
                continue;
            if (!best || distance < limit || index < best->triangle) {
                limit = distance;
                best = MeshPickHit{index, position, distance};
            }
        }
    }
    return best;
}

} // namespace duct::editor
