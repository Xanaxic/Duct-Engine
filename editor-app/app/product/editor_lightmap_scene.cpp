#include "editor_lightmap_scene.h"

#include "editor_resource_lease.h"

#include "engine/core/error/result_macros.h"
#include "engine/core/log/log.h"
#include "engine/core/math/color.h"
#include "engine/core/math/packing.h"
#include "engine/ecs/world.h"
#include "engine/platform/timer.h"
#include "engine/rendering/scene_renderer/render_lighting.h"
#include "engine/rendering/scene_renderer/render_lighting_system.h"
#include "engine/resource/mesh_artifact.h"
#include "engine/resource/resource_load_request.h"
#include "engine/resource/resource_types/environment_resource.h"
#include "engine/resource/resource_types/material_resource.h"
#include "engine/scene/components/environment.h"
#include "engine/scene/components/mesh_renderer.h"
#include "engine/scene/components/scene_id.h"
#include "engine/scene/components/transform.h"
#include "engine/scene/scene_world.h"
#include "engine/scene/systems/compute_world_transforms.h"
#include "tools/texture_codec/texture_codec.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>
#include <format>
#include <functional>
#include <limits>
#include <numeric>
#include <optional>
#include <span>
#include <string>
#include <tuple>
#include <unordered_map>
#include <utility>

namespace duct::editor {
namespace {

using math::double3;
constexpr std::uint32_t kLeafBit = 0x80000000U;
constexpr std::uint32_t kMaxDepth = 48;
constexpr std::uint32_t kMaxLeafTriangles = 8;
constexpr int kBins = 16;
constexpr std::uint32_t kGuard = 2;
constexpr std::uint32_t kMaxTile = 1024;
constexpr std::uint32_t kMaxHalfPage = 2048;
constexpr std::uint32_t kSkySize = 32;
constexpr log::Category kLightmapLog{"LightingBake"};

auto ElapsedMs(std::uint64_t start) -> double {
    return static_cast<double>(platform::ReadMonotonicTimeNs() - start) / 1e6;
}

[[nodiscard]] auto Invalid(std::string message) -> Error {
    return {ErrorCode::InvalidData, std::move(message), ErrorSubsystem::Editor};
}

[[nodiscard]] auto Double(math::float3 v) -> double3 {
    return {v.x, v.y, v.z};
}

[[nodiscard]] auto Float(double3 v) -> math::float3 {
    return {static_cast<float>(v.x), static_cast<float>(v.y), static_cast<float>(v.z)};
}

[[nodiscard]] auto NormalizeExact(double3 v) -> double3 {
    const auto length = math::Length(v);
    return length > 0.0 ? v / length : double3{};
}

[[nodiscard]] auto Word(double v) -> std::uint32_t {
    return std::bit_cast<std::uint32_t>(static_cast<float>(v));
}

[[nodiscard]] auto Pack(double3 v, std::uint32_t w = 0) -> BakeUint4 {
    return {Word(v.x), Word(v.y), Word(v.z), w};
}

struct Bounds {
    double3 min;
    double3 max;

    void Include(double3 p) { Include({p, p}); }

    void Include(const Bounds& other) {
        min.x = min.x < other.min.x ? min.x : other.min.x;
        min.y = min.y < other.min.y ? min.y : other.min.y;
        min.z = min.z < other.min.z ? min.z : other.min.z;
        max.x = max.x > other.max.x ? max.x : other.max.x;
        max.y = max.y > other.max.y ? max.y : other.max.y;
        max.z = max.z > other.max.z ? max.z : other.max.z;
    }

    [[nodiscard]] auto Area() const -> double {
        const auto e = max - min;
        return 2.0 * (e.x * e.y + e.y * e.z + e.z * e.x);
    }
};

struct Vertex {
    double3 position;
    double3 normal;
    math::float2 uv;
};

struct Triangle {
    std::array<Vertex, 3> vertices;
    double3 ng;
    Bounds bounds;
    double3 center;
    double worldArea;
    double uvArea;
    std::uint32_t material, receiver, primitive, chart;
};

auto ReceiverError(const LightmapBakeSource::Receiver& receiver, std::string_view reason) -> Error {
    return Invalid("Lightmap receiver '" + receiver.name + "' " + std::string(reason));
}

auto Cancelled() -> Error {
    return {ErrorCode::OperationCancelled, "Lightmap preparation cancelled",
            ErrorSubsystem::Editor};
}

struct ReceiverTriangles {
    std::uint32_t first, count;
};

template <typename T>
auto Load(core::AssetId asset, const resource::AssetRegistry& assets, resource::Registry& resources,
          ResourceLease& lease) -> Result<std::reference_wrapper<const T>> {
    DUCT_TRY_ASSIGN(auto handle, resource::LoadResourceNow<T>(
                                     resources, assets, resource::LoadRequest::For<T>(asset)));
    lease.Hold(asset, handle);
    return std::as_const(resources).Get(handle);
}

auto DecodeBakeImage(texture_codec::ImageView image) -> Result<std::vector<std::array<float, 4>>> {
    const auto block = resource::TextureFormatBlockLayout(image.format);
    if (block.compressed)
        return texture_codec::DecodeImage(image); // BC decoding already returns linear RGB.
    using enum resource::TextureFormat;
    if (image.width == 0 || image.height == 0 || block.bytesPerBlock == 0 ||
        image.pixels.size() != block.RowBytes(image.width) * image.height)
        return Result<std::vector<std::array<float, 4>>>::Err(
            Invalid("Invalid uncompressed lightmap image"));
    std::vector<std::array<float, 4>> linear(static_cast<std::size_t>(image.width) * image.height);
    for (std::size_t i = 0; i < linear.size(); ++i) {
        const auto* src = image.pixels.data() + i * block.bytesPerBlock;
        auto& rgba = linear[i];
        if (image.format == R8G8B8A8_UNorm || image.format == R8G8B8A8_SRGB) {
            for (std::size_t c = 0; c < rgba.size(); ++c) {
                const float value = std::to_integer<std::uint8_t>(src[c]) / 255.F;
                rgba[c] = image.format == R8G8B8A8_SRGB && c < 3 ? math::Color::SRGBToLinear(value)
                                                                 : value;
            }
        } else {
            // The remaining uncompressed formats are two- or four-channel FP16.
            rgba[3] = 1.F;
            for (std::size_t c = 0; c < block.bytesPerBlock / 2; ++c) {
                const auto lo = std::to_integer<std::uint8_t>(src[2 * c]);
                const auto hi = std::to_integer<std::uint8_t>(src[2 * c + 1]);
                rgba[c] = math::HalfBitsToFloat(static_cast<std::uint16_t>(lo | (hi << 8)));
            }
        }
    }
    return Result<std::vector<std::array<float, 4>>>::Ok(std::move(linear));
}

auto MeanTexture(const resource::Ref<resource::TextureResource>& ref,
                 const LightmapBakeSource& source,
                 std::unordered_map<core::AssetId, double3, core::AssetIdHash>& textureMeans,
                 double& textureMs) -> Result<double3> {
    if (ref.IsNull())
        return Result<double3>::Ok({1, 1, 1});
    if (const auto found = textureMeans.find(ref.assetId); found != textureMeans.end())
        return Result<double3>::Ok(found->second);
    const auto started = platform::ReadMonotonicTimeNs();
    const auto& t = *source.textures.at(ref.assetId);
    const auto level = std::clamp(t.GetMipLevels(), 1U, 32U) - 1;
    DUCT_TRY_ASSIGN(auto pixels, DecodeBakeImage({std::max(1U, t.GetWidth() >> level),
                                                  std::max(1U, t.GetHeight() >> level),
                                                  t.GetFormat(), t.GetMipData(level)}));
    double3 sum{};
    for (const auto& pixel : pixels)
        sum += double3{pixel[0], pixel[1], pixel[2]};
    const auto mean = sum / static_cast<double>(pixels.size());
    textureMs += ElapsedMs(started);
    if (!std::isfinite(mean.x) || !std::isfinite(mean.y) || !std::isfinite(mean.z))
        return Result<double3>::Err(Invalid("Non-finite lightmap material texture mean"));
    textureMeans.emplace(ref.assetId, mean);
    return Result<double3>::Ok(mean);
}

auto GatherTriangles(const LightmapBakeSource& source, std::vector<Triangle>& triangles,
                     std::vector<GpuBakeMaterial>& materials,
                     std::vector<PackedLightmapReceiver>& receivers, double& textureMs,
                     const std::atomic_bool& cancelled) -> Result<std::vector<ReceiverTriangles>> {
    // Non-opaque materials have a cached empty index; they are not receiver or occluder inputs.
    std::unordered_map<core::AssetId, std::optional<std::uint32_t>, core::AssetIdHash> materialIds;
    std::unordered_map<core::AssetId, double3, core::AssetIdHash> textureMeans;
    const auto getMaterial = [&](core::AssetId asset) -> Result<std::optional<std::uint32_t>> {
        if (const auto found = materialIds.find(asset); found != materialIds.end())
            return Result<std::optional<std::uint32_t>>::Ok(found->second);
        const resource::MaterialResource defaultMaterial;
        const resource::MaterialResource* material = &defaultMaterial;
        if (!asset.IsNull())
            material = source.materials.at(asset);
        if (material->GetAlphaMode() != resource::MaterialAlphaMode::Opaque) {
            materialIds.emplace(asset, std::nullopt);
            return Result<std::optional<std::uint32_t>>::Ok(std::nullopt);
        }
        DUCT_TRY_ASSIGN(const auto base,
                        MeanTexture(material->GetBaseColorMap(), source, textureMeans, textureMs));
        DUCT_TRY_ASSIGN(const auto mr, MeanTexture(material->GetMetallicRoughnessMap(), source,
                                                   textureMeans, textureMs));
        DUCT_TRY_ASSIGN(const auto emissive,
                        MeanTexture(material->GetEmissiveMap(), source, textureMeans, textureMs));
        const auto factor = material->GetBaseColorFactor();
        const auto em = material->GetEmissiveFactor();
        const auto metallic = std::clamp(mr.z * material->GetMetallicFactor(), 0.0, 1.0);
        const auto rho =
            math::Clamp(double3{base.x * factor.x, base.y * factor.y, base.z * factor.z} *
                            (.96 * (1.0 - metallic)),
                        {}, {.95, .95, .95});
        const auto le =
            math::Max(double3{emissive.x * em.x, emissive.y * em.y, emissive.z * em.z}, {});
        const auto id = static_cast<std::uint32_t>(materials.size());
        materials.push_back({Pack(rho, material->IsDoubleSided() ? 1U : 0U), Pack(le)});
        materialIds.emplace(asset, id);
        return Result<std::optional<std::uint32_t>>::Ok(id);
    };

    std::vector<ReceiverTriangles> ranges;
    const auto validUv = [](math::float2 uv) {
        return uv.x >= 0.0F && uv.x <= 1.0F && uv.y >= 0.0F && uv.y <= 1.0F;
    };
    for (const auto& input : source.receivers) {
        const auto& mesh = *input.mesh;
        const auto& m = input.transform.m;
        const double3 x{m[0][0], m[0][1], m[0][2]}, y{m[1][0], m[1][1], m[1][2]},
            z{m[2][0], m[2][1], m[2][2]}, translation{m[3][0], m[3][1], m[3][2]};
        const auto cx = math::Cross(y, z), cy = math::Cross(z, x), cz = math::Cross(x, y);
        const auto determinant = math::Dot(x, cx);
        const auto transform = [&](const resource::StaticMeshVertex& v) -> Vertex {
            return {translation + x * v.position.x + y * v.position.y + z * v.position.z,
                    NormalizeExact(cx * v.normal.x + cy * v.normal.y + cz * v.normal.z) *
                        (determinant < 0.0 ? -1.0 : 1.0),
                    v.texCoord1};
        };
        const auto verts = mesh.GetVertices();
        const auto first = static_cast<std::uint32_t>(triangles.size());
        double worldArea = 0.0, uvArea = 0.0;
        bool hasOpaqueTriangles = false;
        const auto submeshes = mesh.GetSubMeshes();
        for (std::size_t submesh = 0; submesh < submeshes.size(); ++submesh) {
            const auto& part = submeshes[submesh];
            if (part.indexCount == 0)
                continue;
            if (cancelled.load(std::memory_order_relaxed))
                return Result<std::vector<ReceiverTriangles>>::Err(Cancelled());
            const auto material = part.materialSlot < input.materials.size()
                                      ? input.materials[part.materialSlot]
                                      : core::AssetId{};
            DUCT_TRY_ASSIGN(const auto id, getMaterial(material));
            if (!id)
                continue;
            hasOpaqueTriangles = true;
            if (!std::isfinite(determinant) || determinant == 0.0)
                return Result<std::vector<ReceiverTriangles>>::Err(
                    Invalid("Lightmap receiver has a singular world transform"));
            const auto idx = mesh.GetIndices().subspan(part.indexOffset, part.indexCount);
            for (std::size_t i = 0; i + 2 < idx.size(); i += 3) {
                const auto a = transform(verts[idx[i]]);
                const auto b = transform(verts[idx[i + (determinant < 0.0 ? 2 : 1)]]);
                const auto c = transform(verts[idx[i + (determinant < 0.0 ? 1 : 2)]]);
                if (!validUv(a.uv) || !validUv(b.uv) || !validUv(c.uv))
                    return Result<std::vector<ReceiverTriangles>>::Err(
                        ReceiverError(input, "UV1 is outside [0, 1]"));
                const auto cross = math::Cross(b.position - a.position, c.position - a.position);
                const double area = .5 * math::Length(cross);
                if (area == 0.0)
                    continue;
                if (!std::isfinite(area))
                    return Result<std::vector<ReceiverTriangles>>::Err(
                        Invalid("Lightmap receiver has a non-finite world-space triangle")
                            .WithContext(core::FormatGuid(input.entity)));
                const double u = static_cast<double>(b.uv.x) - a.uv.x;
                const double v = static_cast<double>(b.uv.y) - a.uv.y;
                const double uv = .5 * std::abs(u * (static_cast<double>(c.uv.y) - a.uv.y) -
                                                v * (static_cast<double>(c.uv.x) - a.uv.x));
                if (uv == 0.0)
                    return Result<std::vector<ReceiverTriangles>>::Err(ReceiverError(
                        input, std::format("has a nondegenerate triangle with zero UV1 area in "
                                           "submesh {}",
                                           submesh)));
                if (triangles.size() == kLeafBit - 1U)
                    return Result<std::vector<ReceiverTriangles>>::Err(
                        Invalid("Lightmap geometry exceeds the packed triangle index range"));
                triangles.push_back({.vertices = {a, b, c},
                                     .ng = cross / (2.0 * area),
                                     .worldArea = area,
                                     .uvArea = uv,
                                     .material = *id,
                                     .receiver = static_cast<std::uint32_t>(receivers.size()),
                                     .primitive = static_cast<std::uint32_t>(triangles.size())});
                worldArea += area;
                uvArea += uv;
            }
        }
        const auto count = static_cast<std::uint32_t>(triangles.size()) - first;
        if (!hasOpaqueTriangles)
            continue;
        if (count == 0)
            return Result<std::vector<ReceiverTriangles>>::Err(
                ReceiverError(input, "has no bakeable UV1 triangles"));
        if (receivers.size() == 64)
            return Result<std::vector<ReceiverTriangles>>::Err(
                Invalid("Lightmap atlas supports at most 64 opaque receivers"));
        const auto needed = std::min<double>(
            std::ceil(16.0 * std::sqrt(worldArea / uvArea)) + 2 * kGuard + 1, kMaxTile);
        const auto tile = std::max(32U, std::bit_ceil(static_cast<std::uint32_t>(needed)));
        receivers.push_back({.entity = input.entity, .surface = input.surface, .size = tile});
        ranges.push_back({first, count});
    }
    return Result<std::vector<ReceiverTriangles>>::Ok(std::move(ranges));
}

auto PlaceReceivers(std::vector<PackedLightmapReceiver>& receivers)
    -> Result<std::array<std::uint32_t, 2>> {
    std::vector<std::size_t> order(receivers.size());
    std::iota(order.begin(), order.end(), std::size_t{0});
    // Input is ordered by persistent scene ID, so the stable size sort is the shelf tiebreaker.
    std::ranges::stable_sort(order, std::greater{},
                             [&](std::size_t i) { return receivers[i].size; });
    std::vector<std::array<std::uint32_t, 2>> positions(order.size()), best;
    std::uint32_t width = 0, height = 0;
    for (auto w = receivers[order.front()].size; w <= kMaxHalfPage; w *= 2) {
        std::uint32_t x = 0, y = 0, shelf = 0;
        for (auto i : order) {
            const auto t = receivers[i].size;
            if (x + t > w) {
                x = 0;
                y += shelf;
                shelf = 0;
            }
            positions[i] = {x, y};
            x += t;
            shelf = std::max(shelf, t);
        }
        const auto h = std::bit_ceil(y + shelf);
        if (h > kMaxHalfPage)
            continue;
        if (best.empty() || std::tuple{w * h, std::max(w, h), w} <
                                std::tuple{width * height, std::max(width, height), width}) {
            best = positions;
            width = w;
            height = h;
        }
    }
    if (best.empty())
        return Result<std::array<std::uint32_t, 2>>::Err(
            Invalid("Lightmap receivers do not fit in the 2048x2048 half-page"));
    for (std::size_t i = 0; i < receivers.size(); ++i) {
        auto& r = receivers[i];
        const float side = static_cast<float>(r.size - 2 * kGuard - 1);
        const float w = static_cast<float>(width), h = static_cast<float>(height);
        r.x = best[i][0];
        r.y = best[i][1];
        r.surface.uvScaleBias = {side / w, side / h, (static_cast<float>(r.x + kGuard) + .5F) / w,
                                 (static_cast<float>(r.y + kGuard) + .5F) / h};
    }
    return Result<std::array<std::uint32_t, 2>>::Ok({width, height});
}

void AssignCharts(std::span<Triangle> triangles) {
    // Sort one contiguous edge array instead of allocating a tree node per covered edge.
    const auto endpoint = [](const Vertex& v) {
        return std::tie(v.position.x, v.position.y, v.position.z, v.uv.x, v.uv.y, v.normal.x,
                        v.normal.y, v.normal.z);
    };
    const auto endpointHash = [&](const Vertex& v) {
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
        const Vertex *a, *b;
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

[[nodiscard]] auto IntersectTexel(const std::array<Point2, 3>& tri, int x, int y) -> Coverage {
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

auto Rasterize(std::span<const Triangle> triangles, const PackedLightmapReceiver& receiver,
               const LightmapBakeSource::Receiver& input, std::uint32_t width,
               std::span<TexelWorkItem> texels, const std::atomic_bool& cancelled) -> Result<void> {
    const int size = static_cast<int>(receiver.size);
    const double span = size - 2 * static_cast<int>(kGuard) - 1;
    auto* const base = texels.data() + receiver.y * width + receiver.x;
    const auto at = [&](int x, int y) -> TexelWorkItem& { return base[y * width + x]; };
    std::vector<double> area(static_cast<std::size_t>(size) * size);
    bool covered = false;
    for (const auto& tri : triangles) {
        if (cancelled.load(std::memory_order_relaxed))
            return Result<void>::Err(Cancelled());
        std::array<Point2, 3> uv{};
        for (std::size_t i = 0; i < uv.size(); ++i) {
            const auto v = tri.vertices[i].uv;
            uv[i] = {kGuard + .5 + v.x * span, kGuard + .5 + v.y * span};
        }
        const auto edgeU = Difference(uv[1], uv[0]), edgeV = Difference(uv[2], uv[0]);
        const auto det = Cross(edgeU, edgeV);
        const auto lower = [](double a, double b, double c) {
            return static_cast<int>(std::floor(std::min({a, b, c})));
        };
        const auto upper = [](double a, double b, double c) {
            return static_cast<int>(std::ceil(std::max({a, b, c})));
        };
        const double footprint = std::sqrt(tri.worldArea / tri.uvArea) / span;
        const auto x0 = lower(uv[0].x, uv[1].x, uv[2].x);
        const auto x1 = upper(uv[0].x, uv[1].x, uv[2].x);
        const auto y0 = lower(uv[0].y, uv[1].y, uv[2].y);
        const auto y1 = upper(uv[0].y, uv[1].y, uv[2].y);
        for (int y = y0; y < y1; ++y) {
            for (int x = x0; x < x1; ++x) {
                const auto cover = IntersectTexel(uv, x, y);
                if (cover.area <= 0)
                    continue;
                auto& current = at(x, y);
                auto& best = area[static_cast<std::size_t>(y) * size + x];
                if (current.sample[1] != 0 && current.shading[3] != tri.chart)
                    return Result<void>::Err(ReceiverError(
                        input, std::format("has overlapping UV1 charts {} and {} at texel ({}, {})",
                                           current.shading[3], tri.chart, x, y)));
                if (cover.area < best ||
                    (cover.area == best && current.position[3] < tri.primitive))
                    continue;
                best = cover.area;
                const auto delta = Difference(cover.center, uv[0]);
                const auto u = Cross(delta, edgeV) / det, v = Cross(edgeU, delta) / det;
                const auto blend = [&](auto member) {
                    const auto& a = tri.vertices[0].*member;
                    return a + (tri.vertices[1].*member - a) * u +
                           (tri.vertices[2].*member - a) * v;
                };
                current = {.position = Pack(blend(&Vertex::position), tri.primitive),
                           .geometric = Pack(tri.ng, tri.receiver),
                           .shading = Pack(NormalizeExact(blend(&Vertex::normal)), tri.chart),
                           .sample = {Word(footprint), 1, Word(u), Word(v)}};
                covered = true;
            }
        }
    }
    if (!covered)
        return Result<void>::Err(ReceiverError(input, "has no sampleable UV1 texels"));
    // Each chart owns a two-texel guard. Detect intersections even when interiors don't overlap.
    constexpr int reach = 2 * kGuard;
    bool guardOverlap = false;
    for (int y = 0; y < size && !guardOverlap; ++y)
        for (int x = 0; x < size && !guardOverlap; ++x) {
            const auto& current = at(x, y);
            if (current.sample[1] == 0)
                continue;
            for (int yy = y; yy < std::min(size, y + reach + 1) && !guardOverlap; ++yy)
                for (int xx = std::max(0, x - reach); xx < std::min(size, x + reach + 1); ++xx) {
                    const auto& other = at(xx, yy);
                    if (other.sample[1] != 0 && current.shading[3] != other.shading[3]) {
                        guardOverlap = true;
                        break;
                    }
                }
        }
    if (guardOverlap)
        DUCT_LOG_WARN(log::Category{"LightingBake"}, "Lightmap chart guards overlap on receiver %s",
                      core::FormatGuid(receiver.entity).c_str());
    return Result<void>::Ok();
}

struct Bin {
    Bounds bounds{};
    std::uint32_t count = 0;

    void Include(const Bounds& b, std::uint32_t n = 1) {
        if (n == 0)
            return;
        if (count == 0)
            bounds = b;
        else
            bounds.Include(b);
        count += n;
    }
};

struct Bvh {
    std::vector<GpuBvhNode> nodes;
    std::vector<GpuBakeTriangle> triangles;
};

[[nodiscard]] auto BuildBvh(std::span<const Triangle> source, const std::atomic_bool& cancelled)
    -> Bvh {
    // Keep the bounds scanned by SAH separate from vertices/normals packed only at leaves.
    struct Primitive {
        Bounds bounds;
        double center[3];
        const Triangle* triangle;
    };
    std::vector<Primitive> geometry;
    geometry.reserve(source.size());
    for (const auto& tri : source)
        geometry.push_back({tri.bounds, {tri.center.x, tri.center.y, tri.center.z}, &tri});
    std::vector<const Primitive*> order;
    order.reserve(geometry.size());
    for (const auto& primitive : geometry)
        order.push_back(&primitive);
    std::vector<const Primitive*> scratch(source.size());
    Bvh out;
    out.nodes.reserve(source.size());
    out.triangles.reserve(source.size());
    const auto outward = [](double3 v, float infinity, std::uint32_t w) {
        const auto p = Float(v);
        return Pack({std::nextafter(p.x, infinity), std::nextafter(p.y, infinity),
                     std::nextafter(p.z, infinity)},
                    w);
    };
    const auto build = [&](auto&& self, std::span<const Primitive*> prims,
                           std::uint32_t depth) -> std::uint32_t {
        if (cancelled.load(std::memory_order_relaxed))
            return 0;
        auto* const first = prims.data();
        auto* const end = first + prims.size();
        Bounds bounds = (*first)->bounds;
        double minimum[]{(*first)->center[0], (*first)->center[1], (*first)->center[2]};
        double maximum[]{minimum[0], minimum[1], minimum[2]};
        for (auto p = first + 1; p != end; ++p) {
            const auto& primitive = **p;
            bounds.Include(primitive.bounds);
            for (int axis = 0; axis < 3; ++axis) {
                const double c = primitive.center[axis];
                minimum[axis] = c < minimum[axis] ? c : minimum[axis];
                maximum[axis] = c > maximum[axis] ? c : maximum[axis];
            }
        }
        const auto node = static_cast<std::uint32_t>(out.nodes.size());
        out.nodes.emplace_back();
        const double extent[]{maximum[0] - minimum[0], maximum[1] - minimum[1],
                              maximum[2] - minimum[2]};
        const auto size = static_cast<std::uint32_t>(prims.size());
        const auto boxArea = bounds.Area();
        const auto getBin = [](double center, double min, double width) {
            const auto bin = static_cast<int>(kBins * (center - min) / width);
            return bin < kBins ? bin : kBins - 1;
        };
        double best = size;
        int splitAxis = -1, splitBin = -1;
        if (size > 4 && depth < kMaxDepth && boxArea > 0) {
            Bin binsByAxis[3][kBins]{};
            for (auto p = first; p != end; ++p) {
                const auto& primitive = **p;
                for (int axis = 0; axis < 3; ++axis) {
                    if (extent[axis] > 0) {
                        const auto bin =
                            getBin(primitive.center[axis], minimum[axis], extent[axis]);
                        binsByAxis[axis][bin].Include(primitive.bounds);
                    }
                }
            }
            for (int axis = 0; axis < 3; ++axis) {
                if (extent[axis] == 0)
                    continue;
                const auto& bins = binsByAxis[axis];
                Bin right[kBins]{};
                for (int i = kBins - 1; i > 0; --i) {
                    right[i - 1] = right[i];
                    right[i - 1].Include(bins[i].bounds, bins[i].count);
                }
                Bin left;
                for (int i = 0; i < kBins - 1; ++i) {
                    left.Include(bins[i].bounds, bins[i].count);
                    if (left.count == 0 || right[i].count == 0)
                        continue;
                    const double cost = 1.0 + (left.bounds.Area() * left.count +
                                               right[i].bounds.Area() * right[i].count) /
                                                  boxArea;
                    if (cost < best) {
                        best = cost;
                        splitAxis = axis;
                        splitBin = i;
                    }
                }
            }
        }
        std::uint32_t a = 0, b = 0;
        if (splitAxis < 0 && size <= kMaxLeafTriangles) {
            a = static_cast<std::uint32_t>(out.triangles.size());
            b = kLeafBit | size;
            for (auto p = first; p != end; ++p) {
                const auto* t = (*p)->triangle;
                const auto& v = t->vertices;
                out.triangles.push_back({Pack(v[0].position, t->material),
                                         Pack(v[1].position, t->receiver),
                                         Pack(v[2].position, t->primitive), Pack(v[0].normal),
                                         Pack(v[1].normal), Pack(v[2].normal), Pack(t->ng)});
            }
        } else {
            std::size_t mid = 0;
            if (splitAxis >= 0) {
                auto* left = scratch.data();
                auto* right = scratch.data() + prims.size();
                for (auto p = first; p != end; ++p) {
                    if (getBin((*p)->center[splitAxis], minimum[splitAxis], extent[splitAxis]) <=
                        splitBin)
                        *left++ = *p;
                    else
                        *--right = *p;
                }
                mid = static_cast<std::size_t>(left - scratch.data());
                std::copy_n(scratch.data(), mid, first);
                std::reverse_copy(right, scratch.data() + prims.size(), first + mid);
            }
            const auto maxChild = std::uint64_t{kMaxLeafTriangles} << (kMaxDepth - depth - 1);
            if (mid == 0 || mid == size || std::max(mid, size - mid) > maxChild) {
                const int axis = extent[0] >= std::max(extent[1], extent[2]) ? 0
                                 : extent[1] >= extent[2]                    ? 1
                                                                             : 2;
                std::stable_sort(first, end, [&](const auto* a, const auto* b) {
                    return a->center[axis] < b->center[axis];
                });
                mid = size / 2;
            }
            a = self(self, prims.first(mid), depth + 1);
            b = self(self, prims.subspan(mid), depth + 1);
        }
        const auto inf = std::numeric_limits<float>::infinity();
        out.nodes[node] = {outward(bounds.min, -inf, a), outward(bounds.max, inf, b)};
        return node;
    };
    build(build, order, 0);
    return out;
}

[[nodiscard]] auto SolidAngle(double x0, double y0, double x1, double y1) -> double {
    const auto corner = [](double x, double y) {
        return std::atan2(x * y, std::sqrt(1 + x * x + y * y));
    };
    return corner(x1, y1) - corner(x0, y1) - corner(x1, y0) + corner(x0, y0);
}

void PackSkyTexel(std::span<BakeUint4> sky, std::size_t index, double r, double g, double b,
                  double a) {
    const auto half = [](double value) {
        return std::uint32_t{
            math::FloatToHalfBits(static_cast<float>(std::clamp(value, -65504.0, 65504.0)))};
    };
    auto& texelPair = sky[index / 2];
    const auto lane = index % 2 * 2;
    texelPair[lane] = half(r) | (half(g) << 16);
    texelPair[lane + 1] = half(b) | (half(a) << 16);
}

auto Sky(const resource::EnvironmentResource* environment) -> Result<std::vector<BakeUint4>> {
    constexpr auto texelsPerFace = kSkySize * kSkySize;
    std::vector<BakeUint4> sky(6 * texelsPerFace / 2);
    if (!environment)
        return Result<std::vector<BakeUint4>>::Ok(std::move(sky));

    const auto& env = *environment;
    const auto format = env.GetEnvCubemapFormat();
    const auto block = resource::TextureFormatBlockLayout(format);
    const auto baseSize = env.GetEnvCubemapSize();
    const auto mipCount = env.GetEnvCubemapMipLevels();
    const auto data = env.GetEnvCubemapData();
    if (baseSize == 0 || mipCount == 0 || block.bytesPerBlock == 0)
        return Result<std::vector<BakeUint4>>::Err(Invalid("Invalid lightmap environment cube"));
    std::size_t faceBytes = 0, mipOffset = 0, mipBytes = 0;
    std::uint32_t n = baseSize;
    for (auto m = 0U, dim = baseSize; m < mipCount; ++m, dim = std::max(1U, dim / 2)) {
        const auto bytes = static_cast<std::size_t>(block.RowBytes(dim) * block.Rows(dim));
        if (m == 0 || dim >= kSkySize) {
            n = dim;
            mipOffset = faceBytes;
            mipBytes = bytes;
        }
        faceBytes += bytes;
    }
    if (faceBytes != data.size() / 6 || data.size() % 6 != 0)
        return Result<std::vector<BakeUint4>>::Err(
            Invalid("Invalid lightmap environment mip layout"));

    // A source texel represents constant radiance over its spherical footprint. Face order and
    // image row direction are preserved; weight exact rectangle overlap on the same cube face.
    const auto uv = [n](double pixel) { return 2.0 * pixel / n - 1.0; };
    for (std::size_t face = 0; face < 6; ++face) {
        DUCT_TRY_ASSIGN(
            auto pixels,
            DecodeBakeImage({n, n, format, data.subspan(face * faceBytes + mipOffset, mipBytes)}));
        for (std::uint32_t y = 0; y < kSkySize; ++y) {
            const double y0 = static_cast<double>(y) * n / kSkySize;
            const double y1 = static_cast<double>(y + 1) * n / kSkySize;
            for (std::uint32_t x = 0; x < kSkySize; ++x) {
                const double x0 = static_cast<double>(x) * n / kSkySize;
                const double x1 = static_cast<double>(x + 1) * n / kSkySize;
                std::array<double, 4> sum{};
                const auto omega = SolidAngle(uv(x0), uv(y0), uv(x1), uv(y1));
                for (auto j = static_cast<std::uint32_t>(y0); j < std::ceil(y1); ++j)
                    for (auto i = static_cast<std::uint32_t>(x0); i < std::ceil(x1); ++i) {
                        const auto d = SolidAngle(
                            uv(std::max(x0, double(i))), uv(std::max(y0, double(j))),
                            uv(std::min(x1, double(i) + 1)), uv(std::min(y1, double(j) + 1)));
                        const auto& color = pixels[static_cast<std::size_t>(j) * n + i];
                        for (std::size_t channel = 0; channel < sum.size(); ++channel)
                            sum[channel] += d * color[channel];
                    }
                if (!std::ranges::all_of(sum, [](double v) { return std::isfinite(v); }))
                    return Result<std::vector<BakeUint4>>::Err(
                        Invalid("Non-finite lightmap environment sample"));
                const auto i = face * texelsPerFace + y * kSkySize + x;
                PackSkyTexel(sky, i, sum[0] / omega, sum[1] / omega, sum[2] / omega,
                             sum[3] / omega);
            }
        }
    }
    return Result<std::vector<BakeUint4>>::Ok(std::move(sky));
}

template <typename T, std::size_t Extent>
auto Append(std::vector<BakeUint4>& buffer, std::span<T, Extent> records) -> std::uint32_t {
    static_assert(sizeof(T) % sizeof(BakeUint4) == 0);
    const auto start = buffer.size();
    if (!records.empty()) {
        buffer.resize(start + records.size_bytes() / sizeof(BakeUint4));
        std::memcpy(buffer.data() + start, records.data(), records.size_bytes());
    }
    return static_cast<std::uint32_t>(start);
}

} // namespace

auto FreezeLightmapBakeScene(const scene::World& author, const resource::AssetRegistry& assets,
                             resource::Registry& resources, core::AssetId fallbackEnvironment)
    -> Result<LightmapBakeSource> {
    const auto started = platform::ReadMonotonicTimeNs();
    // Only the editor thread accesses the ECS and resource registries.
    ecs::World ecs;
    scene::World snapshot(ecs);
    DUCT_TRY(author.CloneTo(snapshot));
    scene::ComputeWorldTransforms(ecs).OnUpdate();
    LightmapBakeSource source{.receiverMeshes = ResourceLease(resources),
                              .shadingResources = ResourceLease(resources)};
    const auto holdMaterial = [&](core::AssetId material) -> Result<void> {
        if (material.IsNull() || source.materials.contains(material))
            return Result<void>::Ok();
        DUCT_TRY_ASSIGN(
            const auto loaded,
            Load<resource::MaterialResource>(material, assets, resources, source.shadingResources));
        const auto& m = loaded.get();
        source.materials.emplace(material, &m);
        if (m.GetAlphaMode() == resource::MaterialAlphaMode::Opaque)
            for (const auto texture :
                 {m.GetBaseColorMap().assetId, m.GetMetallicRoughnessMap().assetId,
                  m.GetEmissiveMap().assetId}) {
                if (texture.IsNull() || source.textures.contains(texture))
                    continue;
                DUCT_TRY_ASSIGN(const auto t,
                                Load<resource::TextureResource>(texture, assets, resources,
                                                                source.shadingResources));
                source.textures.emplace(texture, &t.get());
            }
        return Result<void>::Ok();
    };
    auto gathered = Result<void>::Ok();
    ecs.ForEachEntityWith<const scene::SceneId, const scene::MeshRenderer,
                          const scene::LocalToWorld>([&](auto entity, const auto& id,
                                                         const auto& renderer,
                                                         const auto& transform) {
        if (gathered.IsErr() || !renderer.visible ||
            renderer.mobility != scene::MeshMobility::Static || renderer.meshRef.IsNull())
            return;
        gathered = [&]() -> Result<void> {
            const auto meshId = renderer.meshRef.assetId;
            DUCT_TRY_ASSIGN(const auto artifact, assets.GetRegisteredArtifact(meshId));
            DUCT_TRY_ASSIGN(const auto handle,
                            resource::LoadMeshArtifact(meshId, assets, resources));
            source.receiverMeshes.Hold(meshId, handle);
            DUCT_TRY_ASSIGN(const auto mesh, resources.Get(handle));
            LightmapBakeSource::Receiver receiver{.entity = id.value,
                                                  .name = snapshot.GetName(entity),
                                                  .surface = {.mesh = meshId, .artifact = artifact},
                                                  .transform = transform.matrix,
                                                  .mesh = &mesh.get()};
            if (receiver.name.empty())
                receiver.name = core::FormatGuid(receiver.entity);
            for (const auto& material : renderer.materials)
                receiver.materials.push_back(material.assetId);
            for (const auto& part : mesh.get().GetSubMeshes())
                if (part.indexCount != 0 && part.materialSlot < receiver.materials.size())
                    DUCT_TRY(holdMaterial(receiver.materials[part.materialSlot]));
            source.receivers.push_back(std::move(receiver));
            return Result<void>::Ok();
        }();
    });
    DUCT_TRY(std::move(gathered));
    std::ranges::sort(source.receivers, {}, [](const auto& input) {
        return std::tuple{input.entity.hi, input.entity.lo};
    });

    scene_renderer::RenderLightingSystem(ecs).OnUpdate();
    DUCT_TRY_ASSIGN(const auto lights, ecs.GetSingleton<scene_renderer::RenderLightingData>());
    source.lighting = lights.get();
    core::AssetId environment{};
    std::size_t active = 0;
    ecs.ForEachEntityWith<const scene::EnvironmentComponent>([&](auto, const auto& sky) {
        if (sky.isActive) {
            ++active;
            if (sky.skyMode == scene::SkyMode::Physical) {
                const auto settings = sky.PhysicalSky();
                source.physical = LightmapBakeSource::PhysicalEnvironment{
                    settings, scene_renderer::ResolvePhysicalSun(settings, source.lighting)};
            } else {
                environment = sky.environment.assetId;
            }
        }
    });
    if (active > 1 || (active == 1 && !source.physical && environment.IsNull()))
        return Result<LightmapBakeSource>::Err(Invalid("Invalid active lightmap environment"));
    if (source.physical) {
        const auto issue = scene::ValidatePhysicalSkyFields(source.physical->sky);
        if (issue != scene::PhysicalSkyFieldIssue::None)
            return Result<LightmapBakeSource>::Err(Invalid(scene::PhysicalSkyIssueMessage(issue)));
        scene_renderer::ApplyAtmosphericSun(source.lighting, source.physical->sun);
    }
    if (active == 0)
        environment = fallbackEnvironment;
    if (!environment.IsNull()) {
        DUCT_TRY_ASSIGN(const auto sky,
                        Load<resource::EnvironmentResource>(environment, assets, resources,
                                                            source.shadingResources));
        source.environment = &sky.get();
        source.environmentAsset = environment;
    }
    source.freezeMs = ElapsedMs(started);
    return Result<LightmapBakeSource>::Ok(std::move(source));
}

auto PackLightmapBakeScene(const LightmapBakeSource& source, const std::atomic_bool& cancelled)
    -> Result<PackedLightmapScene> {
    const auto prepareStarted = platform::ReadMonotonicTimeNs();
    PackedLightmapScene packed{};
    std::vector<Triangle> triangles;
    std::vector<GpuBakeMaterial> materials;
    double textureMs = 0.0;
    DUCT_TRY_ASSIGN(const auto ranges, GatherTriangles(source, triangles, materials,
                                                       packed.receivers, textureMs, cancelled));
    for (const auto& receiver : source.receivers)
        packed.dependencies.push_back(receiver.surface.mesh);
    for (const auto& [id, material] : source.materials)
        packed.dependencies.push_back(id);
    for (const auto& [id, texture] : source.textures)
        packed.dependencies.push_back(id);
    if (!source.environmentAsset.IsNull())
        packed.dependencies.push_back(source.environmentAsset);
    std::ranges::sort(packed.dependencies, {},
                      [](const auto& id) { return std::pair{id.hi, id.lo}; });
    packed.dependencies.erase(std::unique(packed.dependencies.begin(), packed.dependencies.end()),
                              packed.dependencies.end());
    if (triangles.empty())
        return Result<PackedLightmapScene>::Err(Invalid("No visible static opaque UV1 receivers"));
    DUCT_TRY_ASSIGN(const auto extent, PlaceReceivers(packed.receivers));
    packed.width = extent[0];
    packed.height = extent[1];
    packed.texels.resize(static_cast<std::size_t>(packed.width) * packed.height);

    const auto first = triangles.front().vertices.front().position;
    Bounds sceneBounds{first, first};
    for (const auto& tri : triangles)
        for (const auto& v : tri.vertices)
            sceneBounds.Include(v.position);
    packed.worldOrigin = (sceneBounds.min + sceneBounds.max) * .5;
    for (auto& tri : triangles) {
        for (auto& v : tri.vertices) {
            v.position -= packed.worldOrigin;
            const auto q = Float(v.position);
            if (!math::IsFinite(q) || !std::isfinite(v.normal.x) || !std::isfinite(v.normal.y) ||
                !std::isfinite(v.normal.z))
                return Result<PackedLightmapScene>::Err(
                    Invalid("Lightmap vertex is not representable in packed scene space"));
        }
        const auto& v = tri.vertices;
        tri.bounds = {v[0].position, v[0].position};
        tri.bounds.Include(v[1].position);
        tri.bounds.Include(v[2].position);
        tri.center = (v[0].position + v[1].position + v[2].position) / 3.0;
    }
    const auto rasterStarted = platform::ReadMonotonicTimeNs();
    for (std::size_t i = 0; i < ranges.size(); ++i) {
        auto faces = std::span{triangles}.subspan(ranges[i].first, ranges[i].count);
        AssignCharts(faces);
        if (cancelled.load(std::memory_order_relaxed))
            return Result<PackedLightmapScene>::Err(Cancelled());
        const auto& receiver = packed.receivers[i];
        const auto& input = *std::ranges::find(source.receivers, receiver.entity,
                                               &LightmapBakeSource::Receiver::entity);
        DUCT_TRY(Rasterize(faces, receiver, input, packed.width, packed.texels, cancelled));
    }
    const auto rasterMs = ElapsedMs(rasterStarted);
    const auto bvhStarted = platform::ReadMonotonicTimeNs();
    const auto bvh = BuildBvh(triangles, cancelled);
    if (cancelled.load(std::memory_order_relaxed))
        return Result<PackedLightmapScene>::Err(Cancelled());
    const auto bvhMs = ElapsedMs(bvhStarted);

    const auto& lighting = source.lighting;
    const std::array direction{
        Pack(Double(lighting.directionTowardLight), Word(lighting.intensity)),
        Pack(Double(lighting.color), lighting.hasDirectionalLight ? 1U : 0U)};
    std::vector<std::array<std::uint32_t, 16>> local;
    if (lighting.localLights)
        for (const auto& light : *lighting.localLights)
            if (light.enabled && light.intensity > 0 && light.color != math::float3{})
                local.push_back(scene_renderer::PackLocalLight(
                    light, Float(Double(light.position) - packed.worldOrigin)));

    const auto skyStarted = platform::ReadMonotonicTimeNs();
    DUCT_TRY_ASSIGN(const auto sky, [&]() -> Result<std::vector<BakeUint4>> {
        if (!source.physical)
            return Sky(source.environment);
        const auto pixels = scene_renderer::BuildPhysicalSkyCube(source.physical->sky,
                                                                 source.physical->sun, kSkySize);
        std::vector<BakeUint4> data(pixels.size() / 2);
        for (std::size_t i = 0; i < pixels.size(); ++i) {
            const auto pixel = pixels[i];
            if (!math::IsFinite(pixel))
                return Result<std::vector<BakeUint4>>::Err(
                    Invalid("Non-finite physical sky sample for lightmap"));
            PackSkyTexel(data, i, pixel.x, pixel.y, pixel.z, 1.0);
        }
        return Result<std::vector<BakeUint4>>::Ok(std::move(data));
    }());
    const auto skyMs = ElapsedMs(skyStarted);

    constexpr auto headerWords = sizeof(SceneHeader) / sizeof(BakeUint4);
    const std::size_t words = headerWords + bvh.nodes.size() * 2 + bvh.triangles.size() * 7 +
                              materials.size() * 2 + direction.size() + local.size() * 4 +
                              sky.size();
    if (words > std::numeric_limits<std::uint32_t>::max())
        return Result<PackedLightmapScene>::Err(Invalid("Lightmap scene exceeds uint4 addressing"));
    packed.scene.reserve(words);
    packed.scene.resize(headerWords);
    packed.header.geometry = {Append(packed.scene, std::span{bvh.nodes}),
                              static_cast<std::uint32_t>(bvh.nodes.size()),
                              Append(packed.scene, std::span{bvh.triangles}),
                              static_cast<std::uint32_t>(bvh.triangles.size())};
    packed.header.materials = {Append(packed.scene, std::span{materials}),
                               static_cast<std::uint32_t>(materials.size()),
                               Append(packed.scene, std::span{direction}), 1};
    packed.header.lightsAndSky = {Append(packed.scene, std::span{local}),
                                  static_cast<std::uint32_t>(local.size()),
                                  Append(packed.scene, std::span{sky}), 6 * kSkySize * kSkySize};
    packed.header.origin = Pack(packed.worldOrigin);
    std::memcpy(packed.scene.data(), &packed.header, sizeof(packed.header));
    DUCT_LOG_INFO(kLightmapLog,
                  "Lightmap preparation: textures_ms=%.3f sky_ms=%.3f bvh_ms=%.3f "
                  "raster_ms=%.3f freeze_ms=%.3f total_ms=%.3f",
                  textureMs, skyMs, bvhMs, rasterMs, source.freezeMs,
                  source.freezeMs + ElapsedMs(prepareStarted));
    return Result<PackedLightmapScene>::Ok(std::move(packed));
}

auto PrepareLightmapBakeScene(const scene::World& author, const resource::AssetRegistry& assets,
                              resource::Registry& resources, core::AssetId fallbackEnvironment)
    -> Result<PackedLightmapScene> {
    DUCT_TRY_ASSIGN(auto source,
                    FreezeLightmapBakeScene(author, assets, resources, fallbackEnvironment));
    DUCT_TRY_ASSIGN(auto packed, PackLightmapBakeScene(source, std::atomic_bool{false}));
    packed.receiverMeshes = std::move(source.receiverMeshes);
    return Result<PackedLightmapScene>::Ok(std::move(packed));
}

} // namespace duct::editor
