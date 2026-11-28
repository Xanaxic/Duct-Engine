#include "engine/rendering/scene_renderer/culling_system.h"

#include "engine/core/math/culling.h"
#include "engine/core/math/geometry.h"
#include "engine/core/math/mat4.h"
#include "engine/core/math/vec3.h"
#include "engine/ecs/world.h"
#include "engine/jobs/job_system.h"
#include "engine/rendering/scene_renderer/culling_types.h"
#include "engine/rendering/scene_renderer/render_camera.h"

#include <cstdint>
#include <gtest/gtest.h>
#include <random>
#include <span>
#include <vector>

namespace {

using duct::math::float3;
using duct::math::float4x4;
using duct::scene_renderer::CullingCandidate;
using duct::scene_renderer::CullingSystem;
using duct::scene_renderer::RenderViewData;
using duct::scene_renderer::ViewCullingResult;

[[nodiscard]] auto MakeForwardView() -> RenderViewData {
    auto view = float4x4::TryLookAt(float3{0, 0, 0}, float3{0, 0, -1}, float3{0, 1, 0}).Unwrap();
    auto proj =
        float4x4::TryPerspective(duct::math::kPi / 4.0F, 16.0F / 9.0F, 0.1F, 1000.0F).Unwrap();
    return RenderViewData{.hasActiveCamera = true,
                          .viewMatrix = view,
                          .projectionMatrix = proj,
                          .viewProjectionMatrix = proj * view,
                          .cameraPosition = float3{0, 0, 0}};
}

[[nodiscard]] auto MakeAabbAt(float3 center, float half) -> duct::math::AABB {
    return duct::math::AABB{
        .min = float3{center.x - half, center.y - half, center.z - half},
        .max = float3{center.x + half, center.y + half, center.z + half},
    };
}

TEST(CullingSystem, FrontObjectVisible) {
    duct::ecs::World world;
    auto entity = world.CreateEntity();
    CullingCandidate candidate{.entity = entity,
                               .worldBounds = MakeAabbAt(float3{0, 0, -10}, 1.0F)};

    duct::jobs::JobSystem jobs;
    ASSERT_TRUE(jobs.Initialize(duct::jobs::JobSystemDesc{.workerCount = 2}).IsOk());
    CullingSystem culling(jobs);
    auto result = culling.Run(MakeForwardView(), std::span<const CullingCandidate>(&candidate, 1));
    ASSERT_TRUE(result.IsOk());
    EXPECT_TRUE(result.Unwrap().IsClassifiedVisible(entity));
    EXPECT_FALSE(result.Unwrap().IsCulled(entity));
    EXPECT_EQ(jobs.SlotCount(), 0U);
    EXPECT_TRUE(jobs.Shutdown().IsOk());
}

TEST(CullingSystem, BehindObjectCulled) {
    duct::ecs::World world;
    auto entity = world.CreateEntity();
    CullingCandidate candidate{.entity = entity, .worldBounds = MakeAabbAt(float3{0, 0, 10}, 1.0F)};

    duct::jobs::JobSystem jobs;
    ASSERT_TRUE(jobs.Initialize(duct::jobs::JobSystemDesc{.workerCount = 2}).IsOk());
    CullingSystem culling(jobs);
    auto result = culling.Run(MakeForwardView(), std::span<const CullingCandidate>(&candidate, 1));
    ASSERT_TRUE(result.IsOk());
    EXPECT_FALSE(result.Unwrap().IsClassifiedVisible(entity));
    EXPECT_TRUE(result.Unwrap().IsCulled(entity));
    EXPECT_TRUE(jobs.Shutdown().IsOk());
}

TEST(CullingSystem, NoActiveCameraKeepsAllVisible) {
    duct::ecs::World world;
    auto entity = world.CreateEntity();
    CullingCandidate candidate{.entity = entity, .worldBounds = MakeAabbAt(float3{0, 0, 10}, 1.0F)};

    duct::jobs::JobSystem jobs;
    ASSERT_TRUE(jobs.Initialize(duct::jobs::JobSystemDesc{.workerCount = 2}).IsOk());
    CullingSystem culling(jobs);
    RenderViewData view{};
    auto result = culling.Run(view, std::span<const CullingCandidate>(&candidate, 1));
    ASSERT_TRUE(result.IsOk());
    EXPECT_FALSE(result.Unwrap().IsCulled(entity));
    EXPECT_TRUE(jobs.Shutdown().IsOk());
}

TEST(CullingSystem, UnclassifiedCandidateStaysConservativelyVisible) {
    duct::ecs::World world;
    auto entity = world.CreateEntity();

    duct::jobs::JobSystem jobs;
    ASSERT_TRUE(jobs.Initialize(duct::jobs::JobSystemDesc{.workerCount = 2}).IsOk());
    CullingSystem culling(jobs);
    auto result = culling.Run(MakeForwardView(), std::span<const CullingCandidate>{});
    ASSERT_TRUE(result.IsOk());
    EXPECT_FALSE(result.Unwrap().IsCulled(entity));
    EXPECT_TRUE(jobs.Shutdown().IsOk());
}

TEST(CullingSystem, StaleFalseIsResetEachFrame) {
    duct::ecs::World world;
    auto entity = world.CreateEntity();
    CullingCandidate candidate{.entity = entity, .worldBounds = MakeAabbAt(float3{0, 0, 10}, 1.0F)};

    duct::jobs::JobSystem jobs;
    ASSERT_TRUE(jobs.Initialize(duct::jobs::JobSystemDesc{.workerCount = 2}).IsOk());
    CullingSystem culling(jobs);

    auto culled = culling.Run(MakeForwardView(), std::span<const CullingCandidate>(&candidate, 1));
    ASSERT_TRUE(culled.IsOk());
    EXPECT_TRUE(culled.Unwrap().IsCulled(entity));

    RenderViewData inactive{};
    auto reset = culling.Run(inactive, std::span<const CullingCandidate>(&candidate, 1));
    ASSERT_TRUE(reset.IsOk());
    EXPECT_FALSE(reset.Unwrap().IsCulled(entity));

    EXPECT_TRUE(jobs.Shutdown().IsOk());
}

TEST(CullingSystem, ParallelMatchesOracle) {
    auto view = MakeForwardView();
    const auto frustum = duct::math::BuildFrustumFromViewProjection(view.viewProjectionMatrix);

    constexpr int kN = 1000;
    std::mt19937 rng(12345);
    std::uniform_real_distribution<float> dist(-50.0F, 50.0F);
    duct::ecs::World world;
    std::vector<CullingCandidate> candidates;
    candidates.reserve(static_cast<std::size_t>(kN));
    std::vector<duct::math::AABB> oracleBounds;
    for (int i = 0; i < kN; ++i) {
        const float3 pos{dist(rng), dist(rng), dist(rng)};
        auto entity = world.CreateEntity();
        auto bounds = MakeAabbAt(pos, 0.5F);
        candidates.push_back(CullingCandidate{.entity = entity, .worldBounds = bounds});
        oracleBounds.push_back(bounds);
    }
    std::vector<std::uint8_t> oracleMask(oracleBounds.size(), 0);
    EXPECT_TRUE(duct::math::TryCullAABBs(oracleBounds, frustum, oracleMask).IsOk());

    duct::jobs::JobSystem jobs;
    ASSERT_TRUE(jobs.Initialize(duct::jobs::JobSystemDesc{.workerCount = 4}).IsOk());
    CullingSystem culling(jobs);
    auto result = culling.Run(view, candidates);
    ASSERT_TRUE(result.IsOk());
    EXPECT_GT(jobs.SlotCount(), 0U);
    const auto visibility = std::move(result).Unwrap();
    for (std::size_t i = 0; i < candidates.size(); ++i) {
        EXPECT_EQ(visibility.IsClassifiedVisible(candidates[i].entity), oracleMask[i] != 0)
            << "mismatch at entity index " << i;
    }
    EXPECT_TRUE(jobs.Shutdown().IsOk());
}

TEST(CullingSystem, SingleThreadMatchesMultiThread) {
    constexpr int kN = 200;
    std::mt19937 rng(99);
    std::uniform_real_distribution<float> dist(-30.0F, 30.0F);
    auto view = MakeForwardView();

    auto buildCandidates = [&](duct::ecs::World& world) {
        std::vector<CullingCandidate> candidates;
        for (int i = 0; i < kN; ++i) {
            const float3 pos{dist(rng), dist(rng), dist(rng)};
            candidates.push_back(CullingCandidate{
                .entity = world.CreateEntity(),
                .worldBounds = MakeAabbAt(pos, 0.5F),
            });
        }
        return candidates;
    };

    duct::ecs::World worldST;
    auto candidatesST = buildCandidates(worldST);
    duct::jobs::JobSystem jobsST;
    ASSERT_TRUE(jobsST.Initialize(duct::jobs::JobSystemDesc{.singleThread = true}).IsOk());
    CullingSystem cullingST(jobsST);
    auto resultST = cullingST.Run(view, candidatesST);
    ASSERT_TRUE(resultST.IsOk());
    EXPECT_TRUE(jobsST.Shutdown().IsOk());

    rng.seed(99);
    duct::ecs::World worldMT;
    auto candidatesMT = buildCandidates(worldMT);
    duct::jobs::JobSystem jobsMT;
    ASSERT_TRUE(jobsMT.Initialize(duct::jobs::JobSystemDesc{.workerCount = 4}).IsOk());
    CullingSystem cullingMT(jobsMT);
    auto resultMT = cullingMT.Run(view, candidatesMT);
    ASSERT_TRUE(resultMT.IsOk());
    EXPECT_TRUE(jobsMT.Shutdown().IsOk());

    const auto visST = std::move(resultST).Unwrap();
    const auto visMT = std::move(resultMT).Unwrap();
    ASSERT_EQ(candidatesST.size(), candidatesMT.size());
    for (std::size_t i = 0; i < candidatesST.size(); ++i) {
        EXPECT_EQ(visST.IsClassifiedVisible(candidatesST[i].entity),
                  visMT.IsClassifiedVisible(candidatesMT[i].entity))
            << "singleThread vs multiThread mismatch at index " << i;
    }
}

} // namespace

TEST(CullingSystem, ClassificationOrderAndEntityGenerationDoNotAlias) {
    const duct::ecs::EntityHandle first{11, 1}, replaced{11, 2}, unknown{12, 1};
    ViewCullingResult result(7, true, {{replaced, true}, {first, false}, {first, true}});
    EXPECT_TRUE(result.IsCulled(first));
    EXPECT_FALSE(result.IsCulled(replaced));
    EXPECT_TRUE(result.IsClassifiedVisible(replaced));
    EXPECT_FALSE(result.IsCulled(unknown));
    EXPECT_FALSE(result.IsClassifiedVisible(unknown));
    const auto frozen = result;
    result = ViewCullingResult(8, true, {{first, true}});
    EXPECT_TRUE(frozen.IsCulled(first));
    EXPECT_FALSE(result.IsCulled(first));
}
