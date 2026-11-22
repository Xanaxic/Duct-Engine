#include "editor_lightmap_bake.h"

#include "engine/core/error/result_macros.h"
#include "engine/core/math/packing.h"
#include "engine/ecs/world.h"
#include "engine/resource/mesh_artifact.h"
#include "engine/resource/resource_types/texture_resource.h"
#include "engine/scene/components/mesh_renderer.h"
#include "engine/scene/components/transform.h"
#include "engine/scene/scene_world.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>

namespace duct::editor {
namespace {
constexpr int kTileSize = 128;
constexpr std::uint32_t kMaxReceivers = 64;

struct Transport {
    explicit Transport(const resource::IrradianceVolumeResourceDesc& desc)
        : data(desc), energy(resource::MakeIrradianceAtlasLayout(
                          static_cast<std::uint32_t>(desc.grid.ProbeCount()))),
          geometry(resource::MakeIrradianceGeometryLayout(desc.grid)),
          spacing(desc.grid.Spacing()) {}

    const resource::IrradianceVolumeResourceDesc& data;
    resource::IrradianceAtlasLayout energy, geometry;
    math::float3 spacing;
};

[[nodiscard]] auto ReadHalf(std::span<const std::byte> data, std::size_t offset) -> float {
    std::uint16_t value;
    std::memcpy(&value, data.data() + offset * sizeof(value), sizeof(value));
    return math::HalfBitsToFloat(value);
}

[[nodiscard]] auto SampleHalfAtlas(std::span<const std::byte> data, std::uint32_t width,
                                   std::uint32_t channels, math::float2 pixel) -> math::float3 {
    pixel = pixel - math::float2{0.5F, 0.5F};
    const auto x = static_cast<std::uint32_t>(pixel.x);
    const auto y = static_cast<std::uint32_t>(pixel.y);
    const float u = pixel.x - static_cast<float>(x), v = pixel.y - static_cast<float>(y);
    const auto load = [&](std::uint32_t ix, std::uint32_t iy) {
        const auto offset = (static_cast<std::size_t>(iy) * width + ix) * channels;
        return math::float3{ReadHalf(data, offset), ReadHalf(data, offset + 1),
                            channels == 4 ? ReadHalf(data, offset + 2) : 0.0F};
    };
    return (load(x, y) * (1 - u) + load(x + 1, y) * u) * (1 - v) +
           (load(x, y + 1) * (1 - u) + load(x + 1, y + 1) * u) * v;
}

// Same irradiance and visibility convention as shaders/common/irradiance_volume.inc, with no
// camera bias: the rasterized world position and normal are fixed when the image is baked.
[[nodiscard]] auto SampleTransport(const Transport& volume, math::float3 p, math::float3 normal)
    -> std::optional<math::float3> {
    const auto& data = volume.data;
    const auto& grid = data.grid;
    const auto& [min, max] = grid.bounds;
    if (p.x < min.x || p.y < min.y || p.z < min.z || p.x > max.x || p.y > max.y || p.z > max.z)
        return std::nullopt;
    const auto q = p + normal * grid.SurfaceBias();
    const std::array coordinate{(q.x - min.x) / volume.spacing.x - 0.5F,
                                (q.y - min.y) / volume.spacing.y - 0.5F,
                                (q.z - min.z) / volume.spacing.z - 0.5F};
    std::array<std::uint32_t, 3> base{};
    std::array<float, 3> fraction{};
    for (std::size_t axis = 0; axis < base.size(); ++axis) {
        const auto last = grid.counts[axis] - 1;
        const auto value = std::clamp(coordinate[axis], 0.0F, static_cast<float>(last));
        base[axis] = std::min(static_cast<std::uint32_t>(value), last > 0 ? last - 1 : 0);
        fraction[axis] = value - static_cast<float>(base[axis]);
    }
    const auto energyUv = math::PackNormalOctahedral(normal);
    math::float3 energy{};
    float sum = 0;
    for (std::uint32_t corner = 0; corner < 8; ++corner) {
        auto cell = base;
        float weight = 1;
        for (std::uint32_t axis = 0; axis < 3; ++axis) {
            const auto high = (corner >> axis) & 1U;
            cell[axis] += high;
            weight *= high ? fraction[axis] : 1 - fraction[axis];
        }
        if (weight == 0)
            continue;
        const auto index = grid.Index(cell[0], cell[1], cell[2]);
        const auto sky = grid.SkyIndex(index);
        const auto offset = static_cast<std::size_t>(sky) * 4;
        if (ReadHalf(data.probeData, offset + 3) == 0)
            continue;
        const auto probe =
            grid.Position(index) + math::float3{ReadHalf(data.probeData, offset),
                                                ReadHalf(data.probeData, offset + 1),
                                                ReadHalf(data.probeData, offset + 2)};
        const auto toward = probe - p;
        const float length = math::Length(toward);
        const float wrapped = length > 0 ? (math::Dot(normal, toward / length) + 1) * 0.5F : 1;
        float visibility = wrapped * wrapped + 0.2F;
        const auto delta = q - probe;
        const float distance = math::Length(delta);
        const auto direction = distance > 0 ? delta / distance : normal;
        const auto geometryUv = math::PackNormalOctahedral(direction);
        const auto geometryOrigin =
            math::float2{static_cast<float>((sky % volume.geometry.columns) * 16 + 1),
                         static_cast<float>((sky / volume.geometry.columns) * 24 + 1)};
        const auto moments = SampleHalfAtlas(data.geometry, volume.geometry.columns * 16, 2,
                                             geometryOrigin + geometryUv * 14);
        const float gap = std::min(distance / data.maxDistance, 1.0F) - moments.x;
        if (gap > 0) {
            const float variance = std::max(moments.y - moments.x * moments.x, 0.0F);
            const float upperBound = variance / (variance + gap * gap);
            visibility *= std::max(upperBound * upperBound * upperBound, 0.05F);
        }
        visibility = std::max(visibility, 0.000001F);
        if (visibility < 0.2F)
            visibility *= visibility * visibility / 0.04F;
        weight *= visibility;
        const auto energyOrigin =
            math::float2{static_cast<float>((index % volume.energy.columns) * 8 + 1),
                         static_cast<float>((index / volume.energy.columns) * 8 + 1)};
        energy = energy + SampleHalfAtlas(data.irradiance, volume.energy.columns * 8, 4,
                                          energyOrigin + energyUv * 6) *
                              weight;
        sum += weight;
    }
    return sum > 0 ? std::optional{energy / sum} : std::nullopt;
}

struct Receiver {
    core::SceneEntityId id;
    const resource::Ref<resource::MeshResource>& mesh;
    const math::float4x4& transform;
};

[[nodiscard]] auto IsReceiver(const scene::MeshRenderer& renderer) -> bool {
    return renderer.visible && renderer.mobility == scene::MeshMobility::Static &&
           !renderer.meshRef.IsNull();
}

[[nodiscard]] auto Cross2(math::float2 a, math::float2 b) -> float {
    return a.x * b.y - a.y * b.x;
}

struct Texel {
    // A chart's interior wins over its filter footprint.
    float distance = 1;
    math::float3 energy{};
};

[[nodiscard]] auto Rasterize(const Receiver& receiver, const resource::MeshResource& mesh,
                             std::span<const Transport> transport) -> Result<std::vector<Texel>> {
    DUCT_TRY_ASSIGN(auto inverse, receiver.transform.TryInverse());
    const auto normalMatrix = inverse.Transposed();
    const auto vertices = mesh.GetVertices();
    const auto indices = mesh.GetIndices();
    std::vector<Texel> tile(kTileSize * kTileSize);
    const auto usableUv = [](math::float2 uv) {
        return uv.x >= 0 && uv.x <= 1 && uv.y >= 0 && uv.y <= 1;
    };
    for (std::size_t i = 0; i + 2 < indices.size(); i += 3) {
        const auto& va = vertices[indices[i]];
        const auto& vb = vertices[indices[i + 1]];
        const auto& vc = vertices[indices[i + 2]];
        const auto a = va.texCoord1 * kTileSize;
        const auto b = vb.texCoord1 * kTileSize;
        const auto c = vc.texCoord1 * kTileSize;
        const float area = Cross2(b - a, c - a);
        if (math::LengthSquared(
                math::Cross(vb.position - va.position, vc.position - va.position)) == 0)
            continue;
        if (!usableUv(va.texCoord1) || !usableUv(vb.texCoord1) || !usableUv(vc.texCoord1) ||
            area == 0)
            return Result<std::vector<Texel>>::Err(
                ErrorCode::InvalidData, "Static lightmap receiver has an invalid UV1 triangle",
                ErrorSubsystem::Editor);
        // Include the bilinear footprint at UV edges. No chart placement or padding is inferred.
        constexpr float radius = 0.708F;
        constexpr float maxDistance = radius * radius;
        const int left =
            std::max(0, static_cast<int>(std::floor(std::min({a.x, b.x, c.x}) - radius)));
        const int right = std::min(
            kTileSize - 1, static_cast<int>(std::floor(std::max({a.x, b.x, c.x}) + radius)));
        const int top =
            std::max(0, static_cast<int>(std::floor(std::min({a.y, b.y, c.y}) - radius)));
        const int bottom = std::min(
            kTileSize - 1, static_cast<int>(std::floor(std::max({a.y, b.y, c.y}) + radius)));
        for (int y = top; y <= bottom; ++y) {
            for (int x = left; x <= right; ++x) {
                const math::float2 p{static_cast<float>(x) + 0.5F, static_cast<float>(y) + 0.5F};
                auto weights =
                    math::float3{Cross2(b - p, c - p) / area, Cross2(c - p, a - p) / area,
                                 Cross2(a - p, b - p) / area};
                float distance = 0;
                auto& texel = tile[y * kTileSize + x];
                if (weights.x < 0 || weights.y < 0 || weights.z < 0) {
                    distance = maxDistance;
                    const std::array uv{a, b, c};
                    for (int j = 0; j < 3; ++j) {
                        const int k = (j + 1) % 3;
                        const auto edge = uv[k] - uv[j];
                        const float along = std::clamp(
                            math::Dot(p - uv[j], edge) / math::Dot(edge, edge), 0.0F, 1.0F);
                        const auto d = p - (uv[j] + edge * along);
                        const float candidate = math::Dot(d, d);
                        if (candidate < distance) {
                            distance = candidate;
                            std::array<float, 3> edgeWeights{};
                            edgeWeights[j] = 1 - along;
                            edgeWeights[k] = along;
                            weights = {edgeWeights[0], edgeWeights[1], edgeWeights[2]};
                        }
                    }
                }
                if (distance >= maxDistance || distance >= texel.distance)
                    continue;
                const auto position =
                    va.position * weights.x + vb.position * weights.y + vc.position * weights.z;
                const auto normal =
                    va.normal * weights.x + vb.normal * weights.y + vc.normal * weights.z;
                const auto worldPosition =
                    receiver.transform * math::float4{position.x, position.y, position.z, 1};
                const auto worldNormal =
                    normalMatrix * math::float4{normal.x, normal.y, normal.z, 0};
                for (const auto& volume : transport) {
                    const auto value = SampleTransport(
                        volume, {worldPosition.x, worldPosition.y, worldPosition.z},
                        math::Normalize(math::float3{worldNormal.x, worldNormal.y, worldNormal.z}));
                    if (value) {
                        texel = {distance, *value};
                        break;
                    }
                }
            }
        }
    }
    if (std::ranges::none_of(tile, [](const auto& texel) { return texel.distance < 1; })) {
        return Result<std::vector<Texel>>::Err(
            ErrorCode::InvalidData, "Static lightmap receiver needs usable UV1 inside baked GI",
            ErrorSubsystem::Editor);
    }
    return Result<std::vector<Texel>>::Ok(std::move(tile));
}
} // namespace

auto HasStaticLightmapReceivers(const scene::World& world) -> bool {
    bool hasReceivers = false;
    world.GetWorld().ForEachEntityWith<const scene::MeshRenderer>(
        [&](auto, const auto& renderer) { hasReceivers |= IsReceiver(renderer); });
    return hasReceivers;
}

auto BakeLightmaps(const scene::World& frozen,
                   std::span<const resource::IrradianceVolumeData> transport,
                   const resource::AssetRegistry& assets, resource::Registry& resources,
                   std::uint64_t scope) -> Result<std::shared_ptr<const scene::LightmapSet>> {
    using PublishedSet = std::shared_ptr<const scene::LightmapSet>;
    std::vector<Transport> volumes;
    for (const auto& volume : transport)
        volumes.emplace_back(volume->description);
    std::vector<Receiver> receivers;
    frozen.GetWorld().ForEachEntityWith<const scene::MeshRenderer, const scene::LocalToWorld>(
        [&](auto entity, const auto& renderer, const auto& transform) {
            if (IsReceiver(renderer))
                receivers.push_back(
                    {*frozen.GetSceneId(entity), renderer.meshRef, transform.matrix});
        });
    if (receivers.empty() || receivers.size() > kMaxReceivers || volumes.empty()) {
        return Result<PublishedSet>::Err(ErrorCode::InvalidData,
                                         "In-memory bake needs baked GI and 1–64 static receivers",
                                         ErrorSubsystem::Editor);
    }
    const auto axis = std::bit_ceil(
        static_cast<std::uint32_t>(std::ceil(std::sqrt(static_cast<float>(receivers.size())))));
    const auto size = axis * kTileSize;
    const auto stride = static_cast<std::size_t>(size) * 8;
    std::vector<std::byte> pixels(stride * size);
    scene::LightmapSet set;
    ResourceLease lease(resources);
    for (std::uint32_t i = 0; i < receivers.size(); ++i) {
        const auto& receiver = receivers[i];
        const auto meshId = receiver.mesh.assetId;
        DUCT_TRY_ASSIGN(auto artifact, assets.GetRegisteredArtifact(meshId));
        const auto key = resource::MeshArtifactKey(artifact);
        auto frozenMesh = resources.FindLoaded<resource::MeshResource>(key);
        if (frozenMesh.IsErr() || frozenMesh.Unwrap() != receiver.mesh.GetCachedHandle())
            return Result<PublishedSet>::Err(ErrorCode::InvalidData,
                                             "Static receiver changed mesh generation during bake",
                                             ErrorSubsystem::Editor);
        DUCT_TRY_ASSIGN(auto handle, resources.Load<resource::MeshResource>(key));
        lease.Hold(meshId, handle);
        DUCT_TRY_ASSIGN(auto mesh, resources.Get(handle));
        DUCT_TRY_ASSIGN(auto tile, Rasterize(receiver, mesh.get(), volumes));
        const auto tx = i % axis, ty = i / axis;
        for (int y = 0; y < kTileSize; ++y) {
            for (int x = 0; x < kTileSize; ++x) {
                const auto e = tile[y * kTileSize + x].energy;
                const std::array value{math::FloatToHalfBits(e.x), math::FloatToHalfBits(e.y),
                                       math::FloatToHalfBits(e.z), math::FloatToHalfBits(1)};
                auto* dst =
                    pixels.data() + (ty * kTileSize + y) * stride + (tx * kTileSize + x) * 8;
                std::memcpy(dst, value.data(), sizeof(value));
            }
        }
        const float scale = 1.0F / static_cast<float>(axis);
        set.surfaces.emplace(receiver.id,
                             scene::LightmapSurface{meshId,
                                                    artifact,
                                                    {scale, scale, static_cast<float>(tx) * scale,
                                                     static_cast<float>(ty) * scale}});
    }
    DUCT_TRY_ASSIGN(set.atlas, resources.RegisterLoaded(
                                   "/@lighting-bake/lightmaps/" + std::to_string(scope),
                                   resource::TextureResource{
                                       size, size, resource::TextureFormat::R16G16B16A16_SFloat,
                                       std::move(pixels)}));
    lease.Hold({}, set.atlas);
    struct PublishedLightmaps {
        ResourceLease resources;
        scene::LightmapSet set;
    };
    auto owner =
        std::make_shared<PublishedLightmaps>(PublishedLightmaps{std::move(lease), std::move(set)});
    const auto* published = &owner->set;
    // Author and Play share both the immutable set and its exact resource lease.
    return Result<PublishedSet>::Ok({std::move(owner), published});
}

} // namespace duct::editor
