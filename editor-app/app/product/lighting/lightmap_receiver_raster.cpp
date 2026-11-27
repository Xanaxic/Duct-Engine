#include "lightmap_receiver_raster.h"

#include "engine/core/error/result_macros.h"
#include "lightmap_atlas_plan.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <format>
#include <functional>
#include <numeric>
#include <tuple>
#include <utility>

namespace duct::editor {
namespace {

auto RasterError(std::string message) -> Error {
    return {ErrorCode::InvalidData, std::move(message), ErrorSubsystem::Rendering};
}

auto Cancelled() -> Error {
    return {ErrorCode::OperationCancelled, "Lightmap receiver raster cancelled",
            ErrorSubsystem::Rendering};
}

auto Word(double value) -> std::uint32_t {
    return std::bit_cast<std::uint32_t>(static_cast<float>(value));
}

auto Pack(math::double3 value, std::uint32_t flags) -> render_runtime::BakeUint4 {
    return {Word(value.x), Word(value.y), Word(value.z), flags};
}

auto NormalizeExact(math::double3 value) -> math::double3 {
    const double length = std::sqrt(math::Dot(value, value));
    return length > 0 ? value / length : math::double3{};
}

void AssignCharts(std::span<ReceiverRasterTriangle> triangles) {
    // Sort one contiguous edge array instead of allocating a tree node per covered edge.
    const auto endpoint = [](const ReceiverRasterVertex& v) {
        return std::tie(v.position.x, v.position.y, v.position.z, v.uv.x, v.uv.y, v.normal.x,
                        v.normal.y, v.normal.z);
    };
    const auto endpointHash = [&](const ReceiverRasterVertex& v) {
        std::size_t h = 0;
        std::apply(
            [&](auto... word) {
                ((h ^= std::hash<decltype(word)>{}(word) + 0x9e3779b9U + (h << 6) + (h >> 2)), ...);
            },
            endpoint(v));
        return h;
    };
    struct Edge {
        std::size_t aHash, bHash;
        const ReceiverRasterVertex *a, *b;
        std::size_t face;
    };
    std::vector<Edge> edges;
    edges.reserve(triangles.size() * 3);
    std::vector<std::size_t> parent(triangles.size());
    std::iota(parent.begin(), parent.end(), std::size_t{0});
    const auto root = [&](std::size_t i) {
        while (parent[i] != i) {
            parent[i] = parent[parent[i]];
            i = parent[i];
        }
        return i;
    };
    for (std::size_t i = 0; i < triangles.size(); ++i) {
        const auto& v = triangles[i].vertices;
        const std::size_t keys[]{endpointHash(v[0]), endpointHash(v[1]), endpointHash(v[2])};
        for (std::size_t j = 0; j < 3; ++j) {
            const auto k = (j + 1) % 3;
            const bool reversed =
                keys[j] > keys[k] || (keys[j] == keys[k] && endpoint(v[j]) > endpoint(v[k]));
            const auto a = reversed ? k : j, b = reversed ? j : k;
            edges.push_back({keys[a], keys[b], &v[a], &v[b], i});
        }
    }
    const auto less = [&](const Edge& a, const Edge& b) {
        if (a.aHash != b.aHash)
            return a.aHash < b.aHash;
        if (a.bHash != b.bHash)
            return a.bHash < b.bHash;
        const auto order = endpoint(*a.a) <=> endpoint(*b.a);
        return order != 0 ? order < 0 : endpoint(*a.b) < endpoint(*b.b);
    };
    std::sort(edges.data(), edges.data() + edges.size(), less);
    for (std::size_t i = 1; i < edges.size(); ++i) {
        const auto& a = edges[i - 1];
        const auto& b = edges[i];
        if (a.aHash == b.aHash && a.bHash == b.bHash && endpoint(*a.a) == endpoint(*b.a) &&
            endpoint(*a.b) == endpoint(*b.b)) {
            const auto r = root(a.face), s = root(b.face);
            parent[std::max(r, s)] = std::min(r, s);
        }
    }
    for (std::size_t i = 0; i < triangles.size(); ++i)
        triangles[i].chart = static_cast<std::uint32_t>(root(i));
}

auto AssignReverseTwins(std::span<ReceiverRasterTriangle> triangles,
                        const std::atomic_bool& cancelled) -> Result<void> {
    // Geometry, not vertex indices or UVs: seams and reversed faces can own
    // different vertices. Only a unique, exactly reversed copy is a self face.
    const auto position = [](const auto& v) {
        return std::tie(v.position.x, v.position.y, v.position.z);
    };
    struct Face {
        std::size_t key;
        std::uint32_t index;
        std::array<std::uint8_t, 3> corners;
        bool odd;
    };
    std::vector<Face> faces;
    faces.reserve(triangles.size());
    for (std::uint32_t i = 0; i < triangles.size(); ++i) {
        if ((i % 4096U) == 0 && cancelled.load(std::memory_order_relaxed))
            return Result<void>::Err(Cancelled());
        const auto& v = triangles[i].vertices;
        std::array<std::uint8_t, 3> corners{0, 1, 2};
        bool odd = false;
        const auto compareSwap = [&](std::size_t a, std::size_t b) {
            if (position(v[corners[b]]) < position(v[corners[a]])) {
                std::swap(corners[a], corners[b]);
                odd = !odd;
            }
        };
        compareSwap(0, 1);
        compareSwap(1, 2);
        compareSwap(0, 1);
        std::size_t key = 0;
        for (const auto j : corners) {
            const auto& p = v[j].position;
            for (const auto value : {p.x, p.y, p.z})
                key ^= std::hash<double>{}(value) + 0x9e3779b9U + (key << 6) + (key >> 2);
        }
        faces.push_back({key, i, corners, odd});
    }
    const auto vertices = [&](const Face& f) {
        const auto& v = triangles[f.index].vertices;
        return std::tuple{position(v[f.corners[0]]), position(v[f.corners[1]]),
                          position(v[f.corners[2]])};
    };
    std::ranges::sort(faces, [&](const Face& a, const Face& b) {
        return a.key != b.key ? a.key < b.key : vertices(a) < vertices(b);
    });
    for (std::size_t first = 0; first < faces.size();) {
        if ((first % 4096U) == 0 && cancelled.load(std::memory_order_relaxed))
            return Result<void>::Err(Cancelled());
        auto end = first + 1;
        while (end < faces.size() && faces[first].key == faces[end].key &&
               vertices(faces[first]) == vertices(faces[end]))
            ++end;
        if (end - first == 2 && faces[first].odd != faces[first + 1].odd) {
            auto& a = triangles[faces[first].index];
            auto& b = triangles[faces[first + 1].index];
            if (std::max(a.primitive, b.primitive) > UINT32_MAX - 2)
                return Result<void>::Err(
                    RasterError("Lightmap reverse twin ID exceeds addressing"));
            a.coverage = b.primitive + 2;
            b.coverage = a.primitive + 2;
        }
        first = end;
    }
    return Result<void>::Ok();
}

struct Point2 {
    double x, y;
    [[nodiscard]] auto operator[](int axis) const -> double { return axis == 0 ? x : y; }
};

struct Coverage {
    double area = 0.0;
    Point2 center{};
};

[[nodiscard]] auto Cross(Point2 a, Point2 b) -> double {
    return a.x * b.y - a.y * b.x;
}

[[nodiscard]] auto Difference(Point2 a, Point2 b) -> Point2 {
    return {a.x - b.x, a.y - b.y};
}

[[nodiscard]] auto IntersectTexel(const std::array<Point2, 3>& tri, double x, double y)
    -> Coverage {
    Point2 first[8], second[8];
    auto* points = first;
    auto* clipped = second;
    for (std::size_t i = 0; i < tri.size(); ++i)
        points[i] = {tri[i].x - x, tri[i].y - y};
    std::size_t count = tri.size();
    for (int axis = 0; axis < 2; ++axis) {
        for (int edge = 0; edge < 2; ++edge) {
            if (count == 0)
                return {};
            const auto distance = [&](Point2 p) { return edge == 0 ? p[axis] : 1 - p[axis]; };
            std::size_t out = 0;
            auto previous = points[count - 1];
            auto d0 = distance(previous);
            for (std::size_t i = 0; i < count; ++i) {
                const auto point = points[i];
                const auto d1 = distance(point);
                if ((d0 < 0 && d1 > 0) || (d0 > 0 && d1 < 0)) {
                    const auto t = d0 / (d0 - d1);
                    clipped[out++] = {std::lerp(previous.x, point.x, t),
                                      std::lerp(previous.y, point.y, t)};
                }
                if (d1 >= 0)
                    clipped[out++] = point;
                previous = point;
                d0 = d1;
            }
            std::swap(points, clipped);
            count = out;
        }
    }
    double twiceArea = 0.0;
    Point2 moment{};
    for (std::size_t i = 0; i < count; ++i) {
        const auto a = points[i], b = points[(i + 1) % count];
        const auto cross = Cross(a, b);
        twiceArea += cross;
        moment.x += (a.x + b.x) * cross;
        moment.y += (a.y + b.y) * cross;
    }
    if (twiceArea == 0.0)
        return {};
    return {.area = .5 * std::abs(twiceArea),
            .center = {x + moment.x / (3.0 * twiceArea), y + moment.y / (3.0 * twiceArea)}};
}

auto PixelUv(const ReceiverRasterVertex& vertex, double span) -> Point2 {
    return {kLightmapChartGuard + .5 + vertex.uv.x * span,
            kLightmapChartGuard + .5 + vertex.uv.y * span};
}

} // namespace

auto LightmapReceiverRaster::Build(std::vector<ReceiverRasterTriangle> triangles,
                                   std::uint32_t edge, std::string diagnostic,
                                   const std::atomic_bool& cancelled)
    -> Result<LightmapReceiverRaster> {
    if (triangles.empty() || edge <= 2 * kLightmapChartGuard + 1)
        return Result<LightmapReceiverRaster>::Err(
            RasterError(diagnostic + ": has no sampleable UV1 texels"));
    LightmapReceiverRaster raster;
    raster.edge_ = edge;
    raster.diagnostic_ = std::move(diagnostic);
    AssignCharts(triangles);
    DUCT_TRY(AssignReverseTwins(triangles, cancelled));
    raster.triangles_ = std::move(triangles);
    struct Bounds {
        std::uint32_t x0, y0, x1, y1;
    };
    std::vector<Bounds> bounds;
    bounds.reserve(raster.triangles_.size());
    const double span = edge - 2 * kLightmapChartGuard - 1;
    for (const auto& face : raster.triangles_) {
        if (cancelled.load(std::memory_order_relaxed))
            return Result<LightmapReceiverRaster>::Err(Cancelled());
        const auto a = PixelUv(face.vertices[0], span), b = PixelUv(face.vertices[1], span),
                   c = PixelUv(face.vertices[2], span);
        const auto low = [](double x, double y, double z) {
            return static_cast<std::uint32_t>(std::floor(std::min({x, y, z})));
        };
        const auto high = [](double x, double y, double z) {
            return static_cast<std::uint32_t>(std::ceil(std::max({x, y, z})));
        };
        bounds.push_back(
            {low(a.x, b.x, c.x), low(a.y, b.y, c.y), high(a.x, b.x, c.x), high(a.y, b.y, c.y)});
    }
    raster.order_.resize(bounds.size());
    std::iota(raster.order_.begin(), raster.order_.end(), 0U);
    const auto build = [&](auto&& recurse, std::uint32_t first,
                           std::uint32_t count) -> std::uint32_t {
        if (cancelled.load(std::memory_order_relaxed))
            return 0;
        Node node{edge, edge, 0, 0, first, count, 0};
        for (auto id : std::span{raster.order_}.subspan(first, count)) {
            const auto& b = bounds[id];
            node.x0 = std::min(node.x0, b.x0);
            node.y0 = std::min(node.y0, b.y0);
            node.x1 = std::max(node.x1, b.x1);
            node.y1 = std::max(node.y1, b.y1);
        }
        const auto index = static_cast<std::uint32_t>(raster.nodes_.size());
        raster.nodes_.push_back(node);
        if (count > 8) {
            const bool alongX = node.x1 - node.x0 >= node.y1 - node.y0;
            auto begin = raster.order_.begin() + first;
            const auto split = count / 2;
            std::nth_element(begin, begin + split, begin + count, [&](auto lhs, auto rhs) {
                const auto center = [&](auto id) {
                    const auto& b = bounds[id];
                    return alongX ? std::uint64_t{b.x0} + b.x1 : std::uint64_t{b.y0} + b.y1;
                };
                return std::pair{center(lhs), lhs} < std::pair{center(rhs), rhs};
            });
            recurse(recurse, first, split);
            const auto right = recurse(recurse, first + split, count - split);
            raster.nodes_[index].count = 0;
            raster.nodes_[index].right = right;
        }
        return index;
    };
    build(build, 0, static_cast<std::uint32_t>(bounds.size()));
    if (cancelled.load(std::memory_order_relaxed))
        return Result<LightmapReceiverRaster>::Err(Cancelled());
    return Result<LightmapReceiverRaster>::Ok(std::move(raster));
}

auto LightmapReceiverRaster::Rasterize(LightmapRasterRect rect,
                                       const std::atomic_bool& cancelled) const
    -> Result<LightmapRasterBlock> {
    using R = Result<LightmapRasterBlock>;
    if (rect.width == 0 || rect.height == 0 || std::uint64_t{rect.x} + rect.width > edge_ ||
        std::uint64_t{rect.y} + rect.height > edge_)
        return R::Err(RasterError("Lightmap raster block outside receiver"));
    const auto right = rect.x + rect.width, bottom = rect.y + rect.height;
    const double span = edge_ - 2 * kLightmapChartGuard - 1;
    LightmapRasterBlock result;
    // Uncovered tiles do not allocate texels unless a triangle intersects the block's bounds.
    std::vector<double> areas;
    const auto at = [&](std::uint32_t x, std::uint32_t y) -> std::size_t {
        return std::size_t{y - rect.y} * rect.width + x - rect.x;
    };
    std::vector<std::uint32_t> pending{0};
    while (!pending.empty()) {
        if (cancelled.load(std::memory_order_relaxed))
            return R::Err(Cancelled());
        const auto index = pending.back();
        pending.pop_back();
        const auto& node = nodes_[index];
        if (node.x0 >= right || node.x1 <= rect.x || node.y0 >= bottom || node.y1 <= rect.y)
            continue;
        if (node.count == 0) {
            pending.push_back(node.right);
            pending.push_back(index + 1);
            continue;
        }
        for (auto face : std::span{order_}.subspan(node.first, node.count)) {
            const auto& tri = triangles_[face];
            const std::array uv{PixelUv(tri.vertices[0], span), PixelUv(tri.vertices[1], span),
                                PixelUv(tri.vertices[2], span)};
            const auto edgeU = Difference(uv[1], uv[0]), edgeV = Difference(uv[2], uv[0]);
            const auto det = Cross(edgeU, edgeV);
            const auto footprint = std::sqrt(tri.worldArea / tri.uvArea) / span;
            const auto x0 = std::max(rect.x, static_cast<std::uint32_t>(std::floor(
                                                 std::min({uv[0].x, uv[1].x, uv[2].x}))));
            const auto x1 = std::min(right, static_cast<std::uint32_t>(
                                                std::ceil(std::max({uv[0].x, uv[1].x, uv[2].x}))));
            const auto y0 = std::max(rect.y, static_cast<std::uint32_t>(std::floor(
                                                 std::min({uv[0].y, uv[1].y, uv[2].y}))));
            const auto y1 = std::min(bottom, static_cast<std::uint32_t>(
                                                 std::ceil(std::max({uv[0].y, uv[1].y, uv[2].y}))));
            for (auto y = y0; y < y1; ++y) {
                if (cancelled.load(std::memory_order_relaxed))
                    return R::Err(Cancelled());
                for (auto x = x0; x < x1; ++x) {
                    const auto cover = IntersectTexel(uv, x, y);
                    if (cover.area <= 0)
                        continue;
                    if (result.texels.empty()) {
                        result.texels.resize(std::size_t{rect.width} * rect.height);
                        areas.resize(result.texels.size());
                    }
                    const auto i = at(x, y);
                    auto& current = result.texels[i];
                    if (current.sample[1] != 0 && current.shading[3] != tri.chart)
                        return R::Err(RasterError(
                            std::format("{}: overlapping UV1 charts {} and {} at texel ({}, {})",
                                        diagnostic_, current.shading[3], tri.chart, x, y)));
                    if (cover.area < areas[i] ||
                        (cover.area == areas[i] && current.position[3] < tri.primitive))
                        continue;
                    areas[i] = cover.area;
                    result.covered += current.sample[1] == 0;
                    const auto delta = Difference(cover.center, uv[0]);
                    const auto u = Cross(delta, edgeV) / det, v = Cross(edgeU, delta) / det;
                    const auto blend = [&](auto member) {
                        const auto& a = tri.vertices[0].*member;
                        return a + (tri.vertices[1].*member - a) * u +
                               (tri.vertices[2].*member - a) * v;
                    };
                    current = {
                        .position = Pack(blend(&ReceiverRasterVertex::position), tri.primitive),
                        .geometric = Pack(tri.ng, tri.receiver),
                        .shading =
                            Pack(NormalizeExact(blend(&ReceiverRasterVertex::normal)), tri.chart),
                        .sample = {Word(footprint), tri.coverage, Word(u), Word(v)}};
                }
            }
        }
    }
    if (!result.covered)
        return R::Ok(std::move(result));
    constexpr auto reach = 2 * kLightmapChartGuard;
    for (std::uint32_t y = 0; y < rect.height && !result.guardOverlap; ++y) {
        for (std::uint32_t x = 0; x < rect.width && !result.guardOverlap; ++x) {
            const auto& current = result.texels[std::size_t{y} * rect.width + x];
            if (current.sample[1] == 0)
                continue;
            for (auto yy = y; yy < std::min(rect.height, y + reach + 1) && !result.guardOverlap;
                 ++yy)
                for (auto xx = x > reach ? x - reach : 0; xx < std::min(rect.width, x + reach + 1);
                     ++xx) {
                    const auto& other = result.texels[std::size_t{yy} * rect.width + xx];
                    if (other.sample[1] != 0 && current.shading[3] != other.shading[3]) {
                        result.guardOverlap = true;
                        break;
                    }
                }
        }
    }
    return R::Ok(std::move(result));
}

} // namespace duct::editor
