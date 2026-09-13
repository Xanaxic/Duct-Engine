#pragma once

#include "geometry.h"
#include "intersections.h"

#include <algorithm>
#include <cstdint>
#include <limits>
#include <utility>
#include <vector>

namespace duct::math {

// A primitive referenced by the BVH — bounds + application-defined ID.
struct BVHPrimitive {
    AABB bounds;
    uint32_t id = 0;
};

// BVH node. Internal: isLeaf=false, leftChild=firstPrimitive, rightChild=rightChild.
// Leaf: isLeaf=true, firstPrimitive+primitiveCount describe the contained range.
struct BVHNode {
    AABB bounds;
    uint32_t firstPrimitive = 0; // internal: left child index
    uint32_t primitiveCount = 0; // internal: unused
    uint32_t rightChild = 0;
    bool isLeaf = false;
};

// ---------------------------------------------------------------------------
// Builder: median-split (fast, reasonable quality for static geometry)
// ---------------------------------------------------------------------------

namespace detail {

inline int BuildBVHRecursive(std::vector<BVHNode>& nodes, std::vector<BVHPrimitive>& primitives,
                             int first, int count) {
    if (count <= 0)
        return -1;

    // Compute bounding box
    AABB centroidBounds{primitives[first].bounds.min, primitives[first].bounds.min};
    AABB mergedBounds = primitives[first].bounds;
    for (int i = 1; i < count; ++i) {
        const auto& p = primitives[first + i];
        mergedBounds = Union(mergedBounds, p.bounds);
        float3 c = Center(p.bounds);
        centroidBounds.min = float3{
            std::min(centroidBounds.min.x, c.x),
            std::min(centroidBounds.min.y, c.y),
            std::min(centroidBounds.min.z, c.z),
        };
        centroidBounds.max = float3{
            std::max(centroidBounds.max.x, c.x),
            std::max(centroidBounds.max.y, c.y),
            std::max(centroidBounds.max.z, c.z),
        };
    }

    // Leaf node if count is small
    constexpr int kLeafMax = 4;
    if (count <= kLeafMax) {
        int nodeIdx = static_cast<int>(nodes.size());
        BVHNode leaf;
        leaf.bounds = mergedBounds;
        leaf.firstPrimitive = static_cast<uint32_t>(first);
        leaf.primitiveCount = static_cast<uint32_t>(count);
        leaf.isLeaf = true;
        nodes.push_back(leaf);
        return nodeIdx;
    }

    // Choose split axis (longest extent of centroids)
    float3 extent = centroidBounds.max - centroidBounds.min;
    int axis = 0;
    if (extent.y > extent.x)
        axis = 1;
    if (extent.z > ((axis == 0) ? extent.x : extent.y))
        axis = 2;

    // Sort primitives by centroid along split axis
    int mid = first + count / 2;
    std::nth_element(
        primitives.begin() + first, primitives.begin() + mid, primitives.begin() + first + count,
        [axis](const BVHPrimitive& a, const BVHPrimitive& b) {
            float ca = axis == 0 ? Center(a.bounds).x
                                 : (axis == 1 ? Center(a.bounds).y : Center(a.bounds).z);
            float cb = axis == 0 ? Center(b.bounds).x
                                 : (axis == 1 ? Center(b.bounds).y : Center(b.bounds).z);
            return ca < cb;
        });

    // Reserve node slot
    int nodeIdx = static_cast<int>(nodes.size());
    nodes.push_back({});
    int leftCount = mid - first;
    int rightCount = count - leftCount;

    int leftChild = BuildBVHRecursive(nodes, primitives, first, leftCount);
    int rightChild = BuildBVHRecursive(nodes, primitives, mid, rightCount);

    BVHNode internal;
    internal.bounds = mergedBounds;
    internal.firstPrimitive = static_cast<uint32_t>(leftChild);
    internal.rightChild = static_cast<uint32_t>(rightChild);
    internal.isLeaf = false;
    nodes[nodeIdx] = internal;

    return nodeIdx;
}

} // namespace detail

// Build a BVH from an array of primitives (takes ownership of the copy for sorting).
// Returns (nodes, primitives) — primitives are reordered during build.
[[nodiscard]] inline std::pair<std::vector<BVHNode>, std::vector<BVHPrimitive>>
BuildBVH(std::vector<BVHPrimitive> primitives) {
    if (primitives.empty()) {
        return {{}, {}};
    }

    std::vector<BVHNode> nodes;
    nodes.reserve(primitives.size() * 2);
    detail::BuildBVHRecursive(nodes, primitives, 0, static_cast<int>(primitives.size()));
    return {std::move(nodes), std::move(primitives)};
}

// ---------------------------------------------------------------------------
// Queries
// ---------------------------------------------------------------------------

// Intersect a ray against the BVH. Returns true and sets tMin, primitiveId on hit.
// Stack-based iterative traversal (safe, no recursion).
// NOLINTNEXTLINE(bugprone-easily-swappable-parameters) -- reason: float& out-params (tMin,
// primitiveId) are semantically distinct; swapping them would be a logic error caught by type
// mismatch (float vs uint32_t)
[[nodiscard]] inline bool IntersectRayBVH(const Ray& ray, const std::vector<BVHNode>& nodes,
                                          const std::vector<BVHPrimitive>& primitives, float& tMin,
                                          uint32_t& primitiveId) {
    if (nodes.empty())
        return false;

    tMin = std::numeric_limits<float>::max();
    bool hit = false;

    std::vector<uint32_t> stack;
    stack.reserve(64);
    stack.push_back(0);

    while (!stack.empty()) {
        uint32_t nodeIdx = stack.back();
        stack.pop_back();
        const BVHNode& node = nodes[nodeIdx];

        // Test ray against node bounds
        float t0 = 0.0F;
        float t1 = 0.0F;
        if (!IntersectRayAABB(ray, node.bounds, t0, t1))
            continue;
        if (t0 > tMin)
            continue;

        if (node.isLeaf) {
            // Leaf — test all primitives
            for (uint32_t i = 0; i < node.primitiveCount; ++i) {
                const BVHPrimitive& prim = primitives[node.firstPrimitive + i];
                float pt0 = 0.0F;
                float pt1 = 0.0F;
                if (IntersectRayAABB(ray, prim.bounds, pt0, pt1)) {
                    if (pt0 < tMin) {
                        tMin = pt0;
                        primitiveId = prim.id;
                        hit = true;
                    }
                }
            }
        } else {
            // Internal — push children
            stack.push_back(node.rightChild);
            stack.push_back(node.firstPrimitive); // left child
        }
    }

    return hit;
}

// Query all primitives whose bounds intersect the frustum.
// Calls `callback(primitiveId)` for each visible primitive.
template <typename Callback>
inline void QueryFrustumBVH(const std::vector<BVHNode>& nodes,
                            const std::vector<BVHPrimitive>& primitives, const Frustum& frustum,
                            Callback&& callback) {
    if (nodes.empty())
        return;

    std::vector<uint32_t> stack;
    stack.reserve(64);
    stack.push_back(0);

    while (!stack.empty()) {
        uint32_t nodeIdx = stack.back();
        stack.pop_back();
        const BVHNode& node = nodes[nodeIdx];

        FrustumTest test = ClassifyAABBFrustum(node.bounds, frustum);
        if (test == FrustumTest::Outside)
            continue;

        if (node.isLeaf) {
            for (uint32_t i = 0; i < node.primitiveCount; ++i) {
                const BVHPrimitive& prim = primitives[node.firstPrimitive + i];
                if (ClassifyAABBFrustum(prim.bounds, frustum) != FrustumTest::Outside) {
                    callback(prim.id);
                }
            }
        } else {
            stack.push_back(node.rightChild);
            stack.push_back(node.firstPrimitive); // left child
        }
    }
}

} // namespace duct::math
