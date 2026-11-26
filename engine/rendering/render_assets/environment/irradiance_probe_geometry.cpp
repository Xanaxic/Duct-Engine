#include "irradiance_probe_geometry.h"

#include "engine/core/error/assert.h"
#include "engine/core/math/constants.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <limits>
#include <memory>
#include <numeric>
#include <utility>

namespace duct::render_assets {
namespace {
constexpr auto kVacant = std::numeric_limits<std::uint32_t>::max();

auto Mix(std::uint64_t x) noexcept -> std::size_t {
    x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9ULL;
    x = (x ^ (x >> 27)) * 0x94d049bb133111ebULL;
    return static_cast<std::size_t>(x ^ (x >> 31));
}

using PositionKey = std::array<std::uint32_t, 3>;
struct WeldedVertex {
    PositionKey key{};
    std::uint32_t id = kVacant;
    [[nodiscard]] auto Empty() const noexcept -> bool { return id == kVacant; }
    static auto Hash(const PositionKey& p) noexcept -> std::size_t {
        return Mix(((std::uint64_t{p[0]} << 32) | p[1]) ^ (0x9e3779b97f4a7c15ULL * p[2]));
    }
};
struct WeldedEdge {
    std::uint64_t key = 0;
    std::uint32_t triangle = kVacant, uses = 0;
    std::int64_t orientation = 0;
    [[nodiscard]] auto Empty() const noexcept -> bool { return triangle == kVacant; }
    static auto Hash(std::uint64_t key) noexcept -> std::size_t { return Mix(key); }
};

// Store the weld and directed-edge records in contiguous tables. An occupancy limit keeps
// probing bounded even when the mesh has far more open edges than its triangle count suggests.
template <typename Record> class WeldTable {
  public:
    explicit WeldTable(std::size_t expected)
        : capacity_(std::bit_ceil(std::max<std::size_t>(8, expected + expected / 2))),
          records_(std::make_unique<Record[]>(capacity_)) {}

    auto FindOrInsert(Record entry) -> std::pair<Record&, bool> {
        auto* record = &Find(records_.get(), capacity_, entry.key);
        if (!record->Empty())
            return {*record, false};
        if (size_ >= capacity_ - capacity_ / 4) {
            const auto enlarged = capacity_ * 2;
            auto next = std::make_unique<Record[]>(enlarged);
            for (const auto& old : Entries())
                if (!old.Empty())
                    Find(next.get(), enlarged, old.key) = old;
            records_ = std::move(next);
            capacity_ = enlarged;
            record = &Find(records_.get(), capacity_, entry.key);
        }
        *record = entry;
        ++size_;
        return {*record, true};
    }

    [[nodiscard]] auto Size() const noexcept -> std::uint32_t { return size_; }
    [[nodiscard]] auto Entries() const noexcept -> std::span<const Record> {
        return {records_.get(), capacity_};
    }

  private:
    static auto Find(Record* records, std::size_t capacity, const auto& key) noexcept -> Record& {
        const auto mask = capacity - 1;
        auto i = Record::Hash(key) & mask;
        while (!records[i].Empty() && records[i].key != key)
            i = (i + 1) & mask;
        return records[i];
    }

    std::size_t capacity_;
    std::uint32_t size_ = 0;
    std::unique_ptr<Record[]> records_;
};
} // namespace

auto MakeIrradianceSolid(std::span<const math::float3> positions,
                         std::span<const std::uint32_t> indices, const std::atomic_bool* cancelled)
    -> IrradianceSolid {
    DUCT_ASSERT(indices.size() % 3 == 0, "Validated triangle geometry required");
    std::vector<std::uint32_t> vertices;
    vertices.reserve(positions.size());
    const auto stop = [&](std::size_t i) {
        return (i & 4095u) == 0 && cancelled && cancelled->load(std::memory_order_relaxed);
    };
    {
        WeldTable<WeldedVertex> welded(positions.size());
        const auto bits = [](float v) { return v == 0.F ? 0u : std::bit_cast<std::uint32_t>(v); };
        for (const auto p : positions) {
            if (stop(vertices.size()))
                return {};
            // Exact float equality, including -0 == +0.
            const auto id = welded.Size();
            const auto [vertex, inserted] =
                welded.FindOrInsert({{bits(p.x), bits(p.y), bits(p.z)}, id});
            vertices.push_back(inserted ? id : vertex.id);
        }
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
    DUCT_ASSERT(count < kVacant, "Closed-shell triangle indices must fit in uint32");
    std::vector<bool> closed(count, true);
    {
        WeldTable<WeldedEdge> edges(count + count / 2);
        for (std::size_t t = 0; t < count; ++t) {
            if (stop(t))
                return {};
            for (std::size_t e = 0; e < 3; ++e) {
                const auto a = vertices[indices[t * 3 + e]],
                           b = vertices[indices[t * 3 + (e + 1) % 3]];
                const auto [lo, hi] = std::minmax(a, b);
                const auto key = (std::uint64_t{lo} << 32) | hi;
                auto [edge, inserted] = edges.FindOrInsert({key, static_cast<std::uint32_t>(t)});
                if (!inserted)
                    parents[root(t)] = root(edge.triangle);
                ++edge.uses;
                edge.orientation += a < b ? 1 : -1;
            }
        }
        std::size_t checked = 0;
        for (const auto& edge : edges.Entries()) {
            if (stop(checked++))
                return {};
            if (!edge.Empty() && ((edge.key >> 32) == static_cast<std::uint32_t>(edge.key) ||
                                  edge.uses < 2 || edge.orientation != 0))
                closed[root(edge.triangle)] = false;
        }
    }
    IrradianceSolid solid;
    for (std::size_t t = 0; t < count; ++t) {
        if (stop(t))
            return {};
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

void IrradianceSolid::BuildProjection() {
    if (triangles.empty() || !projection_.empty())
        return;
    projectedOrder_.resize(triangles.size());
    std::iota(projectedOrder_.begin(), projectedOrder_.end(), 0U);
    const auto build = [&](auto&& self, std::uint32_t first, std::uint32_t last) -> void {
        const auto node = projection_.size();
        const auto p = triangles[projectedOrder_[first]][0];
        ProjectionNode bounds{{p.y, p.z}, {p.y, p.z}, first, last - first, 0};
        for (auto i = first; i < last; ++i)
            for (const auto& v : triangles[projectedOrder_[i]]) {
                bounds.min.x = std::min(bounds.min.x, v.y);
                bounds.min.y = std::min(bounds.min.y, v.z);
                bounds.max.x = std::max(bounds.max.x, v.y);
                bounds.max.y = std::max(bounds.max.y, v.z);
            }
        projection_.push_back(bounds);
        if (last - first <= 12)
            return;
        const bool y = bounds.max.x - bounds.min.x >= bounds.max.y - bounds.min.y;
        const auto mid = first + (last - first) / 2;
        const auto center = [&](std::uint32_t id) {
            const auto& t = triangles[id];
            return y ? double(t[0].y) + t[1].y + t[2].y : double(t[0].z) + t[1].z + t[2].z;
        };
        std::nth_element(projectedOrder_.begin() + first, projectedOrder_.begin() + mid,
                         projectedOrder_.begin() + last,
                         [&](std::uint32_t a, std::uint32_t b) { return center(a) < center(b); });
        projection_[node].count = 0;
        self(self, first, mid);
        projection_[node].right = static_cast<std::uint32_t>(projection_.size());
        self(self, mid, last);
    };
    build(build, 0U, static_cast<std::uint32_t>(triangles.size()));
}

auto IrradianceSolid::ContainsProjected(math::float3 position) const noexcept -> bool {
    if (triangles.empty() || !math::Contains(bounds, position))
        return false;
    DUCT_ASSERT(!projection_.empty(), "Projected containment requires a prepared index");
    std::array<std::uint32_t, 64> pending{};
    std::size_t count = 0;
    pending[count++] = 0;
    std::int64_t winding = 0;
    const auto edge = [](const auto& a, const auto& b) { return a[0] * b[1] - a[1] * b[0]; };
    const auto halfOpen = [](const auto& a, const auto& b) {
        return b[1] > a[1] || (b[1] == a[1] && b[0] < a[0]);
    };
    while (count != 0) {
        const auto i = pending[--count];
        const auto& node = projection_[i];
        if (position.y < node.min.x || position.y > node.max.x || position.z < node.min.y ||
            position.z > node.max.y)
            continue;
        if (node.count == 0) {
            pending[count++] = node.right;
            pending[count++] = i + 1;
            continue;
        }
        for (std::uint32_t j = 0; j < node.count; ++j) {
            const auto& t = triangles[projectedOrder_[node.first + j]];
            if (std::max({t[0].x, t[1].x, t[2].x}) < position.x)
                continue;
            const auto yz = [&](math::float3 v) {
                return std::array{double(v.y) - position.y, double(v.z) - position.z};
            };
            const auto a = yz(t[0]), b = yz(t[1]), c = yz(t[2]);
            const std::array bary{edge(b, c), edge(c, a), edge(a, b)};
            const auto determinant = bary[0] + bary[1] + bary[2];
            if (determinant == 0) {
                // A coplanar +X ray along a projected segment is ambiguous.
                if (bary[0] == 0 && bary[1] == 0 && bary[2] == 0 &&
                    std::min({a[0], b[0], c[0]}) <= 0 && std::max({a[0], b[0], c[0]}) >= 0 &&
                    std::min({a[1], b[1], c[1]}) <= 0 && std::max({a[1], b[1], c[1]}) >= 0)
                    return Contains(position);
                continue;
            }
            const int sign = determinant > 0 ? 1 : -1;
            if (sign * bary[0] < 0 || sign * bary[1] < 0 || sign * bary[2] < 0)
                continue;
            const auto distance =
                (bary[0] * (double(t[0].x) - position.x) + bary[1] * (double(t[1].x) - position.x) +
                 bary[2] * (double(t[2].x) - position.x)) /
                determinant;
            if (distance == 0)
                return Contains(position);
            if (distance < 0)
                continue;
            const auto includes = [&](const auto& from, const auto& to) {
                return sign > 0 ? halfOpen(from, to) : halfOpen(to, from);
            };
            if ((bary[0] != 0 || includes(b, c)) && (bary[1] != 0 || includes(c, a)) &&
                (bary[2] != 0 || includes(a, b)))
                winding += sign;
        }
    }
    return winding > 0;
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
