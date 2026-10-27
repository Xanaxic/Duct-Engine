#include "irradiance_probe_geometry.h"

#include "engine/core/error/assert.h"
#include "engine/core/math/constants.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <numeric>

namespace duct::render_assets {
auto MakeIrradianceSolid(std::span<const math::float3> positions,
                         std::span<const std::uint32_t> indices) -> IrradianceSolid {
    DUCT_ASSERT(indices.size() % 3 == 0, "Validated triangle geometry required");
    std::map<std::array<float, 3>, std::uint32_t> welded;
    std::vector<std::uint32_t> vertices;
    vertices.reserve(positions.size());
    for (auto p : positions) {
        const auto [found, inserted] = welded.try_emplace(
            std::array{p.x, p.y, p.z}, static_cast<std::uint32_t>(welded.size()));
        (void)inserted;
        vertices.push_back(found->second);
    }
    const auto count = indices.size() / 3;
    std::vector<std::size_t> parents(count);
    std::iota(parents.begin(), parents.end(), 0);
    const auto root = [&](std::size_t i) {
        while (parents[i] != i) {
            parents[i] = parents[parents[i]];
            i = parents[i];
        }
        return i;
    };
    struct Edge {
        std::size_t triangle = 0, uses = 0;
        int orientation = 0;
    };
    std::map<std::pair<std::uint32_t, std::uint32_t>, Edge> edges;
    for (std::size_t t = 0; t < count; ++t)
        for (std::size_t e = 0; e < 3; ++e) {
            const auto a = vertices[indices[t * 3 + e]], b = vertices[indices[t * 3 + (e + 1) % 3]];
            const auto [found, inserted] = edges.try_emplace(std::minmax(a, b), Edge{t});
            auto& edge = found->second;
            if (!inserted)
                parents[root(t)] = root(edge.triangle);
            ++edge.uses;
            edge.orientation += a < b ? 1 : -1;
        }
    std::vector<bool> closed(count, true);
    for (const auto& [key, edge] : edges)
        if (key.first == key.second || edge.uses < 2 || edge.orientation != 0)
            closed[root(edge.triangle)] = false;
    IrradianceSolid solid;
    for (std::size_t t = 0; t < count; ++t) {
        const auto component = root(t);
        if (!closed[component])
            continue;
        const std::array triangle{positions[indices[t * 3]], positions[indices[t * 3 + 1]],
                                  positions[indices[t * 3 + 2]]};
        if (solid.triangles.empty())
            solid.bounds = {triangle[0], triangle[0]};
        for (auto p : triangle) {
            solid.bounds.min = math::Min(solid.bounds.min, p);
            solid.bounds.max = math::Max(solid.bounds.max, p);
        }
        solid.triangles.push_back(triangle);
    }
    return solid;
}

auto IrradianceSolid::Contains(math::float3 position) const noexcept -> bool {
    if (triangles.empty() || !math::Contains(bounds, position))
        return false;
    // Oriented winding is +4*pi in solid, zero in air; inward cavity shells subtract.
    // Unlike a fraction of back-facing capture rays, an open sheet cannot enter this set.
    using Vector = std::array<double, 3>;
    const auto dot = [](const Vector& a, const Vector& b) {
        return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
    };
    double winding = 0;
    for (const auto& triangle : triangles) {
        const auto vector = [&](math::float3 p) -> Vector {
            return {double(p.x) - position.x, double(p.y) - position.y, double(p.z) - position.z};
        };
        const auto a = vector(triangle[0]), b = vector(triangle[1]), c = vector(triangle[2]);
        const auto la = std::sqrt(dot(a, a)), lb = std::sqrt(dot(b, b)), lc = std::sqrt(dot(c, c));
        if (la == 0 || lb == 0 || lc == 0)
            return true;
        const double determinant = a[0] * (b[1] * c[2] - b[2] * c[1]) +
                                   a[1] * (b[2] * c[0] - b[0] * c[2]) +
                                   a[2] * (b[0] * c[1] - b[1] * c[0]);
        winding += 2 * std::atan2(determinant,
                                  la * lb * lc + dot(a, b) * lc + dot(b, c) * la + dot(c, a) * lb);
    }
    return winding >= math::kTwoPiD;
}
} // namespace duct::render_assets
