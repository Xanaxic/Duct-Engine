#include "ocean_quadtree.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <set>
#include <tuple>

namespace duct::render_pipeline_forward {

auto BuildOceanPatches(math::float3 camera, const math::Frustum& frustum, float extent,
                       float seaLevel, float waveHeight, float lodFactor, float altitudeBlend)
    -> std::vector<OceanPatchInstance> {
    constexpr float kBase = 16.0F;
    const auto rootLevel = static_cast<unsigned>(std::ceil(std::log2(extent / kBase)));
    const float rootSize = std::ldexp(kBase, static_cast<int>(rootLevel));
    std::vector<OceanPatchInstance> visible;
    const auto visit = [&](const auto& self, float x, float z, float side, unsigned lod) -> void {
        const float dx = camera.x - std::clamp(camera.x, x, x + side);
        const float dz = camera.z - std::clamp(camera.z, z, z + side);
        const float distance = std::hypot(dx, dz);
        if (distance > extent ||
            math::ClassifyAABBFrustum(
                {{x - waveHeight, seaLevel - waveHeight, z - waveHeight},
                 {x + side + waveHeight, seaLevel + waveHeight, z + side + waveHeight}},
                frustum) == math::FrustumTest::Outside)
            return;
        const float altitude = altitudeBlend * (camera.y - seaLevel);
        const float centreDistance =
            std::hypot(camera.x - x - side * 0.5F, camera.z - z - side * 0.5F, altitude);
        if (lod && centreDistance < lodFactor * side) {
            const float half = side * 0.5F;
            self(self, x, z, half, lod - 1);
            self(self, x + half, z, half, lod - 1);
            self(self, x, z + half, half, lod - 1);
            self(self, x + half, z + half, half, lod - 1);
            return;
        }
        visible.push_back({{x, z}, side, lod, 0});
    };
    const float minX = std::floor((camera.x - extent) / rootSize) * rootSize;
    const float minZ = std::floor((camera.z - extent) / rootSize) * rootSize;
    const unsigned width = static_cast<unsigned>(std::floor((camera.x + extent - minX) / rootSize));
    const unsigned height =
        static_cast<unsigned>(std::floor((camera.z + extent - minZ) / rootSize));
    for (unsigned z = 0; z <= height; ++z)
        for (unsigned x = 0; x <= width; ++x)
            visit(visit, minX + static_cast<float>(x) * rootSize,
                  minZ + static_cast<float>(z) * rootSize, rootSize, rootLevel);

    std::set<std::tuple<unsigned, float, float>> occupied;
    for (const auto& p : visible)
        occupied.emplace(p.lodLevel, p.originXZ.x, p.originXZ.y);
    for (auto& p : visible) {
        const float x = p.originXZ.x, z = p.originXZ.y, half = p.patchSize * 0.5F;
        // Sample just across the centre of each edge. A covering larger tile
        // necessarily spans the entire edge because both tiles share the world grid.
        const std::array<math::float2, 4> adjacent{{{x - half, z + half},
                                                    {x + 3 * half, z + half},
                                                    {x + half, z - half},
                                                    {x + half, z + 3 * half}}};
        for (unsigned edge = 0; edge < adjacent.size(); ++edge) {
            auto side = p.patchSize;
            for (unsigned level = p.lodLevel + 1; level <= rootLevel; ++level) {
                side *= 2;
                const auto originX = std::floor(adjacent[edge].x / side) * side;
                const auto originZ = std::floor(adjacent[edge].y / side) * side;
                if (occupied.contains({level, originX, originZ})) {
                    p.coarseEdges |= 1U << edge;
                    break;
                }
            }
        }
    }
    return visible;
}

} // namespace duct::render_pipeline_forward
