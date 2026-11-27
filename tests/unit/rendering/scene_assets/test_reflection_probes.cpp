#include "engine/core/io/vfs.h"
#include "engine/ecs/world.h"
#include "engine/rendering/scene_renderer/render_reflection_probes.h"
#include "engine/resource/asset_registry.h"
#include "engine/resource/resource_registry.h"
#include "engine/scene/components/reflection_probe.h"
#include "engine/scene/components/scene_id.h"
#include "tests/shared/reflection_probe_fixture.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <gtest/gtest.h>

using namespace duct;

namespace {
auto Probe(std::uint64_t id, float x = 0, std::int32_t priority = 0)
    -> scene_renderer::RenderReflectionProbe {
    return {.sceneEntity = {0, id},
            .capturePosition = {x, 0, 0},
            .worldBounds = {{-1, -1, -1}, {1, 1, 1}},
            .priority = priority,
            .blendDistance = .5F,
            .status = scene_renderer::ReflectionProbeStatus::Ready};
}
} // namespace

TEST(ReflectionProbes, EmptyAndNotBakedCandidatesDoNotBuildViewSlots) {
    const auto empty = scene_renderer::SelectViewReflectionProbes({}, {});
    EXPECT_EQ(empty.count, 0U);
    EXPECT_TRUE(empty.probes.empty());
    auto unbaked = Probe(1);
    unbaked.status = scene_renderer::ReflectionProbeStatus::NotBaked;
    const std::array candidates{unbaked};
    const auto selected = scene_renderer::SelectViewReflectionProbes(candidates, {});
    EXPECT_EQ(selected.count, 0U);
    EXPECT_EQ(selected.candidateCount, 0U);
    EXPECT_TRUE(selected.probes.empty());
}

TEST(ReflectionProbes, ViewCapacityUsesPriorityDistanceAndStableIdentityRegardlessOfTraversal) {
    std::vector<scene_renderer::RenderReflectionProbe> probes;
    for (std::uint64_t id = 1; id <= 9; ++id)
        probes.push_back(Probe(id, static_cast<float>(id)));
    probes.push_back(Probe(10, 100, 1));
    const auto first = scene_renderer::SelectViewReflectionProbes(probes, {});
    std::reverse(probes.begin(), probes.end());
    const auto reversed = scene_renderer::SelectViewReflectionProbes(probes, {});
    EXPECT_EQ(first.candidateCount, 10U);
    EXPECT_EQ(first.count, 8U);
    EXPECT_TRUE(first.Overflowed());
    EXPECT_EQ(first.probes.size(), 8U);
    EXPECT_EQ(first.probes[0].sceneEntity.lo, 10U);
    for (std::size_t i = 1; i < 8; ++i)
        EXPECT_EQ(first.probes[i].sceneEntity.lo, i);
    for (std::size_t i = 0; i < 8; ++i)
        EXPECT_EQ(first.probes[i].sceneEntity, reversed.probes[i].sceneEntity);
    const auto otherView = scene_renderer::SelectViewReflectionProbes(probes, {100, 0, 0});
    EXPECT_EQ(otherView.probes[1].sceneEntity.lo, 3U);
    EXPECT_EQ(first.probes[1].sceneEntity.lo, 1U);
}

TEST(ReflectionProbes, ViewDistanceTiesUseSceneIdentityAndPixelOrderPrefersSmallerVolume) {
    std::array probes{Probe(2, -1), Probe(1, 1), Probe(3, 2)};
    probes[2].worldBounds = {{-.5F, -.5F, -.5F}, {.5F, .5F, .5F}};
    const auto selected = scene_renderer::SelectViewReflectionProbes(probes, {});
    EXPECT_EQ(selected.probes[0].sceneEntity.lo, 3U);
    EXPECT_EQ(selected.probes[1].sceneEntity.lo, 1U);
    EXPECT_EQ(selected.probes[2].sceneEntity.lo, 2U);
    // A tie at the capacity boundary must use Scene identity, not ECS insertion order.
    std::vector<scene_renderer::RenderReflectionProbe> tied;
    for (std::uint64_t id = 10; id > 0; --id)
        tied.push_back(Probe(id));
    const auto limited = scene_renderer::SelectViewReflectionProbes(tied, {});
    EXPECT_EQ(limited.probes[7].sceneEntity.lo, 8U);
}

TEST(ReflectionProbes, DrawBoundsRetainBothBoxesAndRejectUnrelatedSlots) {
    const std::array probes{Probe(1), Probe(2)};
    auto selected = scene_renderer::SelectViewReflectionProbes(probes, {});
    selected.probes[0].worldBounds = {{-2, -1, -1}, {0, 1, 1}};
    selected.probes[1].worldBounds = {{0, -1, -1}, {2, 1, 1}};
    EXPECT_EQ(scene_renderer::ReflectionProbeDrawMask(selected, {{-.5F, -.5F, 0}, {.5F, .5F, 0}}),
              3U);
    EXPECT_EQ(scene_renderer::ReflectionProbeDrawMask(selected, {{-1, 0, 0}, {-.1F, 0, 0}}), 1U);
    EXPECT_EQ(scene_renderer::ReflectionProbeDrawMask(selected, {{3, 0, 0}, {4, 1, 1}}), 0U);
}

TEST(ReflectionProbes, UnassignedIsNotBakedButAssignedMissingAndCorruptAssetsFail) {
    ecs::World world;
    resource::AssetRegistry assets;
    io::VFS vfs;
    resource::Registry resources(vfs);
    const auto entity = world.CreateEntity();
    ASSERT_TRUE(world.AddComponent<scene::SceneId>(entity, scene::SceneId{{0x11, 1}}).IsOk());
    auto added = world.AddComponent<scene::ReflectionProbe>(entity);
    ASSERT_TRUE(added.IsOk());
    auto& component = added.Unwrap().get();
    auto extracted = scene_renderer::ExtractReflectionProbes(world, assets, resources);
    ASSERT_TRUE(extracted.IsOk());
    EXPECT_TRUE(extracted.Unwrap().empty());
    EXPECT_EQ(scene_renderer::SelectViewReflectionProbes(extracted.Unwrap(), {}).count, 0U);
    const std::array markers{core::SceneEntityId{0x11, 1}};
    auto visible = scene_renderer::ExtractReflectionProbes(world, assets, resources, markers);
    ASSERT_TRUE(visible.IsOk());
    ASSERT_EQ(visible.Unwrap().size(), 1U);
    EXPECT_EQ(visible.Unwrap()[0].status, scene_renderer::ReflectionProbeStatus::NotBaked);
    EXPECT_TRUE(visible.Unwrap()[0].resource.IsNull());
    EXPECT_EQ(scene_renderer::SelectViewReflectionProbes(visible.Unwrap(), {}).count, 0U);
    component.blendDistance = -1;
    visible = scene_renderer::ExtractReflectionProbes(world, assets, resources, markers);
    ASSERT_TRUE(visible.IsOk());
    ASSERT_EQ(visible.Unwrap().size(), 1U);
    EXPECT_EQ(visible.Unwrap()[0].status, scene_renderer::ReflectionProbeStatus::Invalid);
    EXPECT_EQ(scene_renderer::SelectViewReflectionProbes(visible.Unwrap(), {}).count, 0U);
    component.blendDistance = .5F;
    component.reflection.assetId = {0x22, 1};
    EXPECT_TRUE(scene_renderer::ExtractReflectionProbes(world, assets, resources).IsErr());
    ASSERT_TRUE(
        assets
            .RegisterAsset(component.reflection.assetId, "/missing.ductreflection",
                           resource::Traits<resource::ReflectionProbeResource>::GetTypeHash())
            .IsOk());
    EXPECT_TRUE(scene_renderer::ExtractReflectionProbes(world, assets, resources).IsErr());
    resource::ReflectionProbeResourceDesc corrupt;
    auto registered = resources.RegisterLoaded<resource::ReflectionProbeResource>(
        "/missing.ductreflection", resource::ReflectionProbeResource(std::move(corrupt)));
    ASSERT_TRUE(registered.IsOk());
    EXPECT_TRUE(scene_renderer::ExtractReflectionProbes(world, assets, resources).IsErr());
}

TEST(ReflectionProbes, InvalidAuthorVolumeSkipsOnlyItsOwnBakedProbe) {
    ecs::World world;
    resource::AssetRegistry assets;
    io::VFS vfs;
    resource::Registry resources(vfs);
    const core::AssetId id{0x421, 1};
    auto fixture = tests::ReadReflectionProbeFixture("red.ductreflection");
    ASSERT_TRUE(fixture.IsOk());
    ASSERT_TRUE(resources.RegisterLoaded("/reflection/red", std::move(fixture).Unwrap()).IsOk());
    ASSERT_TRUE(
        assets
            .RegisterAsset(id, "/reflection/red",
                           resource::Traits<resource::ReflectionProbeResource>::GetTypeHash())
            .IsOk());
    for (std::uint64_t i = 1; i <= 2; ++i) {
        const auto entity = world.CreateEntity();
        ASSERT_TRUE(world.AddComponent<scene::SceneId>(entity, scene::SceneId{{0x52, i}}).IsOk());
        ASSERT_TRUE(world
                        .AddComponent<scene::LocalToWorld>(
                            entity, scene::LocalToWorld{.matrix = math::float4x4::TRS(
                                                            {}, math::Quat::Identity(),
                                                            i == 1 ? math::float3{0, 1, 1}
                                                                   : math::float3{1, 1, 1})})
                        .IsOk());
        ASSERT_TRUE(world
                        .AddComponent<scene::ReflectionProbe>(
                            entity, scene::ReflectionProbe{.reflection = {.assetId = id}})
                        .IsOk());
    }
    const auto extracted = scene_renderer::ExtractReflectionProbes(world, assets, resources);
    ASSERT_TRUE(extracted.IsOk()) << extracted.GetError().Message();
    ASSERT_EQ(extracted.Unwrap().size(), 1U);
    EXPECT_EQ(extracted.Unwrap()[0].sceneEntity, (core::SceneEntityId{0x52, 2}));
}

TEST(ReflectionProbes, PreviewJoinKeepsCurrentAuthorVolumeAndCannotHideBrokenExplicitAssets) {
    ecs::World world;
    resource::AssetRegistry assets;
    io::VFS vfs;
    resource::Registry resources(vfs);
    auto data = tests::ReadReflectionProbeFixture("red.ductreflection").Unwrap();
    const auto resource = resources.RegisterLoaded("/preview/red", std::move(data)).Unwrap();
    const core::SceneEntityId id{0x441, 1};
    const auto entity = world.CreateEntity();
    ASSERT_TRUE(world.AddComponent<scene::SceneId>(entity, scene::SceneId{id}).IsOk());
    auto& probe = world.AddComponent<scene::ReflectionProbe>(entity).Unwrap().get();
    probe.priority = 4;
    probe.blendDistance = .2F;
    ASSERT_TRUE(
        world
            .AddComponent<scene::LocalToWorld>(
                entity, scene::LocalToWorld{.matrix = math::float4x4::TRS(
                                                {2, 3, 4}, math::Quat::Identity(), {2, 4, 6})})
            .IsOk());
    const std::array preview{scene_renderer::RenderReflectionProbe{
        .sceneEntity = id,
        .capturePosition = {90, 90, 90},
        .priority = -9,
        .status = scene_renderer::ReflectionProbeStatus::Ready,
        .resource = resource}};
    auto result = scene_renderer::ExtractReflectionProbes(world, assets, resources, {}, preview);
    ASSERT_TRUE(result.IsOk());
    ASSERT_EQ(result.Unwrap().size(), 1U);
    const auto& joined = result.Unwrap()[0];
    EXPECT_EQ(joined.capturePosition, (math::float3{2, 3, 4}));
    EXPECT_EQ(joined.worldBounds.min, (math::float3{1, 1, 1}));
    EXPECT_EQ(joined.worldBounds.max, (math::float3{3, 5, 7}));
    EXPECT_EQ(joined.priority, 4);
    EXPECT_EQ(joined.resource, resource);
    EXPECT_EQ(joined.status, scene_renderer::ReflectionProbeStatus::Ready);
    probe.reflection.assetId = {0x541, 9};
    EXPECT_TRUE(
        scene_renderer::ExtractReflectionProbes(world, assets, resources, {}, preview).IsErr());
    probe.reflection = {};
    probe.captureOffset = {100, 0, 0};
    EXPECT_TRUE(scene_renderer::ExtractReflectionProbes(world, assets, resources, {}, preview)
                    .Unwrap()
                    .empty());
    result =
        scene_renderer::ExtractReflectionProbes(world, assets, resources, std::array{id}, preview);
    ASSERT_TRUE(result.IsOk());
    ASSERT_EQ(result.Unwrap().size(), 1U);
    EXPECT_EQ(result.Unwrap()[0].status, scene_renderer::ReflectionProbeStatus::Invalid);
}

TEST(ReflectionProbes, ExtractionAndSelectionAcrossProbeAndViewCounts) {
    io::VFS vfs;
    resource::Registry resources(vfs);
    resource::AssetRegistry assets;
    const core::AssetId asset{0x644, 1};
    const auto handle =
        resources
            .RegisterLoaded("/reflection/red",
                            tests::ReadReflectionProbeFixture("red.ductreflection").Unwrap())
            .Unwrap();
    ASSERT_TRUE(
        assets
            .RegisterAsset(asset, "/reflection/red",
                           resource::Traits<resource::ReflectionProbeResource>::GetTypeHash())
            .IsOk());
    for (const std::size_t count : {10U, 100U, 1000U}) {
        ecs::World world;
        std::vector<core::SceneEntityId> markers;
        std::vector<scene_renderer::RenderReflectionProbe> preview;
        for (std::size_t i = 0; i < count; ++i) {
            const core::SceneEntityId id{0x755, i + 1};
            const auto entity = world.CreateEntity();
            ASSERT_TRUE(world.AddComponent<scene::SceneId>(entity, scene::SceneId{id}).IsOk());
            ASSERT_TRUE(world
                            .AddComponent<scene::ReflectionProbe>(
                                entity, scene::ReflectionProbe{.reflection = {.assetId = asset}})
                            .IsOk());
            markers.push_back(id);
            preview.push_back({.sceneEntity = id,
                               .status = scene_renderer::ReflectionProbeStatus::Ready,
                               .resource = handle});
        }
        std::reverse(markers.begin(), markers.end());
        std::reverse(preview.begin(), preview.end());
        for (const bool offered : {false, true})
            for (const std::size_t views : {1U, 4U}) {
                std::vector<double> times;
                for (int sample = 0; sample < 30; ++sample) {
                    const auto start = std::chrono::steady_clock::now();
                    for (std::size_t view = 0; view < views; ++view) {
                        auto extracted = scene_renderer::ExtractReflectionProbes(
                            world, assets, resources, markers,
                            offered
                                ? std::span<const scene_renderer::RenderReflectionProbe>{preview}
                                : std::span<const scene_renderer::RenderReflectionProbe>{});
                        ASSERT_TRUE(extracted.IsOk());
                        ASSERT_EQ(extracted.Unwrap().size(), count);
                        const auto selected = scene_renderer::SelectViewReflectionProbes(
                            extracted.Unwrap(), {static_cast<float>(view), 0, 0});
                        EXPECT_EQ(selected.candidateCount, count);
                        ASSERT_EQ(selected.probes.size(), 8U);
                        EXPECT_EQ(selected.probes.front().sceneEntity,
                                  (core::SceneEntityId{0x755, 1}));
                        EXPECT_EQ(selected.probes.back().sceneEntity,
                                  (core::SceneEntityId{0x755, 8}));
                    }
                    times.push_back(std::chrono::duration<double, std::milli>(
                                        std::chrono::steady_clock::now() - start)
                                        .count());
                }
                std::sort(times.begin(), times.end());
                std::printf("[PROBE_EXTRACTION] probes=%zu preview=%d views=%zu samples=30 "
                            "medianMs=%.3f p99Ms=%.3f\n",
                            count, offered, views, times[15], times[29]);
            }
    }
}

// Compile the actual shader selection/parallax code as C++, not a second selector used to
// manufacture expected pixels. Only shader vector swizzles/UBO reads need this test adapter.
namespace shader_math {
using uint = std::uint32_t;
using std::clamp;
using std::max;
using std::min;
struct Vector {
    math::float3 xyz;
    float w;
};
std::array<Vector, 8> minimum;
std::array<Vector, 8> maximum;
std::array<Vector, 8> capture;
std::array<int, 8> priorities;
#define DUCT_INDIRECT_FLOAT3 duct::math::float3
#define DUCT_PROBE_MIN(i) minimum[i]
#define DUCT_PROBE_MAX(i) maximum[i]
#define DUCT_PROBE_CAPTURE(i) capture[i]
#define DUCT_PROBE_PRIORITY(i) priorities[i]
#include "shaders/src/common/reflection_probes.inc"
#undef DUCT_INDIRECT_FLOAT3
#undef DUCT_PROBE_MIN
#undef DUCT_PROBE_MAX
#undef DUCT_PROBE_CAPTURE
#undef DUCT_PROBE_PRIORITY
void Reset() {
    minimum.fill({{-1, -1, -1}, .5F});
    maximum.fill({{1, 1, 1}, 2});
    capture.fill({{0, 0, 0}, 0});
    priorities.fill(0);
}
} // namespace shader_math

TEST(ReflectionProbeWeights, OnlyTopTwoShareUnitEnergyAndOutsideIsGlobal) {
    shader_math::Reset();
    const auto weights = shader_math::SelectLocalReflectionWeights({}, 255, 8);
    EXPECT_EQ(weights.first, 0);
    EXPECT_EQ(weights.second, 1);
    EXPECT_FLOAT_EQ(weights.firstWeight, .5F);
    EXPECT_FLOAT_EQ(weights.secondWeight, .5F);
    EXPECT_FLOAT_EQ(weights.globalWeight, 0);
    for (float x : {-1.1F, -.9F, -.5F, 0.0F, .5F, .9F, 1.1F}) {
        const auto w = shader_math::SelectLocalReflectionWeights({x, 0, 0}, 255, 8);
        EXPECT_NEAR(w.firstWeight + w.secondWeight + w.globalWeight, 1.0F, 1e-6F);
    }
    EXPECT_FLOAT_EQ(shader_math::SelectLocalReflectionWeights({2, 0, 0}, 255, 8).globalWeight, 1);
    const auto edge = shader_math::SelectLocalReflectionWeights({.9F, 0, 0}, 1, 8);
    EXPECT_NEAR(edge.firstWeight, .2F, 1e-6F);
    EXPECT_NEAR(edge.globalWeight, .8F, 1e-6F);
}

TEST(ReflectionProbeWeights, HighestCoveringPriorityExcludesLowerEvenAtItsZeroWeightEdge) {
    shader_math::Reset();
    shader_math::priorities[0] = 4;
    shader_math::minimum[0] = {{-.5F, -.5F, -.5F}, .5F};
    shader_math::maximum[0] = {{.5F, .5F, .5F}, 2};
    const auto w = shader_math::SelectLocalReflectionWeights({.5F, 0, 0}, 255, 8);
    EXPECT_EQ(w.first, 0);
    EXPECT_EQ(w.second, -1);
    EXPECT_FLOAT_EQ(w.globalWeight, 1);
}

TEST(ReflectionProbeWeights, ParallaxUsesCapturePositionAndParallelAxesRemainFinite) {
    shader_math::Reset();
    shader_math::capture[0].xyz = {-.9F, 0, 0};
    shader_math::maximum[0].xyz.z = .1F;
    const auto ray = shader_math::ReflectionParallaxDirection({0, 0, 0}, {0, 0, 1}, 0);
    EXPECT_FLOAT_EQ(ray.x, .9F);
    EXPECT_FLOAT_EQ(ray.y, 0);
    EXPECT_FLOAT_EQ(ray.z, .1F);
}

TEST(ReflectionProbeWeights, CaptureOnBoxFaceUsesTheDirectionalLimitInsteadOfAZeroCubeVector) {
    shader_math::Reset();
    shader_math::capture[0].xyz = {0, 0, 1};
    const auto ray = shader_math::ReflectionParallaxDirection({0, 0, 1}, {0, 0, 1}, 0);
    EXPECT_FLOAT_EQ(ray.x, 0);
    EXPECT_FLOAT_EQ(ray.y, 0);
    EXPECT_FLOAT_EQ(ray.z, 1);
}
