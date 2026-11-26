#include "engine/core/math/packing.h"
#include "engine/rendering/render_assets/environment/irradiance_probe_geometry.h"
#include "engine/rendering/render_assets/environment/irradiance_probe_relocation.h"
#include <gtest/gtest.h>

#include <limits>

using namespace duct;

TEST(IrradianceProbeRelocation, BackfacingProbeEscapesTowardTheNearestBackHit) {
    const auto moved = render_assets::RelocateIrradianceProbe(
        {.backfaceFraction = 1, .nearestBack = .1F, .backDirection = {1, 0, 0}}, {2, 4, 6}, {},
        true);
    EXPECT_NEAR(moved.x, .35F, 1e-6F);
    EXPECT_FLOAT_EQ(moved.y, 0);
    EXPECT_FLOAT_EQ(moved.z, 0);
}

TEST(IrradianceProbeRelocation, BackfaceThresholdEscapesButHalfSphereStaysInAir) {
    render_assets::IrradianceProbeStatistics statistics{
        .backfaceFraction = .5F, .nearestBack = .1F, .backDirection = {1, 0, 0}};
    EXPECT_FLOAT_EQ(render_assets::RelocateIrradianceProbe(statistics, {2, 4, 6}, {}, false).x, 0);
    statistics.backfaceFraction = .5625F;
    EXPECT_NEAR(render_assets::RelocateIrradianceProbe(statistics, {2, 4, 6}, {}, false).x, .35F,
                1e-6F);
}

TEST(IrradianceProbeRelocation, MissingBackHitDoesNotMoveTheProbe) {
    const auto moved =
        render_assets::RelocateIrradianceProbe({.backfaceFraction = .5625F,
                                                .nearestFront = .01F,
                                                .nearestBack = std::numeric_limits<float>::max(),
                                                .farthestFront = .2F,
                                                .frontDirection = {-1, 0, 0},
                                                .farthestFrontDirection = {1, 0, 0}},
                                               {1, 1, 1}, {.2F, 0, 0}, false);
    EXPECT_FLOAT_EQ(moved.x, .2F);
    EXPECT_FLOAT_EQ(moved.y, 0);
    EXPECT_FLOAT_EQ(moved.z, 0);
}
TEST(IrradianceProbeRelocation, UnsafeCandidateRetainsTheValidAirPositionWithinTheEllipsoid) {
    // A radius .9 air cavity centred on original is clipped by the wall x=.4275.
    // The near hit is .01 toward -X; +X is one of the farthest hits at .9.
    // Original is valid and inside the ellipsoid; a .24 m step to +X leaves it.
    const math::float3 original{.4375F, 0, 0};
    const auto moved = render_assets::RelocateIrradianceProbe({.nearestFront = .01F,
                                                               .farthestFront = .9F,
                                                               .frontDirection = {-1, 0, 0},
                                                               .farthestFrontDirection = {1, 0, 0}},
                                                              {1, 1, 1}, original, false);
    EXPECT_FLOAT_EQ(moved.x, original.x);
    EXPECT_FLOAT_EQ(moved.y, original.y);
    EXPECT_FLOAT_EQ(moved.z, original.z);
    EXPECT_LT(math::Length(moved), .45F);
}
TEST(IrradianceProbeRelocation, EmptySpaceRetainsTheOffsetFromThePreviousIteration) {
    const auto unchanged = render_assets::RelocateIrradianceProbe(
        {.nearestFront = 65504}, {2, 4, 6}, {.2F, -.4F, .6F}, false);
    EXPECT_FLOAT_EQ(unchanged.x, .2F);
    EXPECT_FLOAT_EQ(unchanged.y, -.4F);
    EXPECT_FLOAT_EQ(unchanged.z, .6F);
}

TEST(IrradianceProbeRelocation, FrontCandidateStopsWithinItsMeasuredFreeRay) {
    // A radius .2 air cavity is clipped by the plane dot(p,n)=-.01. At the origin,
    // -n hits at .01; +n is one of the farthest hits at .2. The .1 m step stays in air.
    const auto n = math::Normalize(math::float3{1, 1, 0});
    const auto moved = render_assets::RelocateIrradianceProbe({.nearestFront = .01F,
                                                               .farthestFront = .2F,
                                                               .frontDirection = -n,
                                                               .farthestFrontDirection = n},
                                                              {1, 1, 1}, {}, false);
    EXPECT_NEAR(math::Dot(moved, n), .1F, 1e-6F);
    EXPECT_GT(math::Dot(moved, n), -.01F);
    EXPECT_LT(math::Dot(moved, n), .2F);
    EXPECT_LT(math::Length(moved), .45F);
}

TEST(IrradianceProbeRelocation, NarrowAirSlitDoesNotRequireTheIdealWallClearance) {
    // At y=0 in the .2 m air slit, .125 m clearance is impossible. A lateral
    // free ray may be used, but quantized y must remain strictly between its walls.
    const auto moved = render_assets::RelocateIrradianceProbe({.nearestFront = .1F,
                                                               .farthestFront = 1,
                                                               .frontDirection = {0, 1, 0},
                                                               .farthestFrontDirection = {1, 0, 0}},
                                                              {.5F, .5F, .5F}, {}, false);
    const auto storedY = math::HalfBitsToFloat(math::FloatToHalfBits(moved.y));
    EXPECT_GT(storedY, -.1F);
    EXPECT_LT(storedY, .1F);
    EXPECT_LT(math::Length(moved) / .5F, .45F);
}

TEST(IrradianceProbeGeometry, ClosedSlabExcludesItsInteriorButNotTheAirBesideIt) {
    std::vector<math::float3> corners;
    for (int z = 0; z < 2; ++z)
        for (int y = 0; y < 2; ++y)
            for (int x = 0; x < 2; ++x)
                corners.push_back({x ? .05F : -.05F, y ? 1.F : -1.F, z ? 1.F : -1.F});
    const std::array<std::array<std::uint32_t, 4>, 6> faces{
        {{0, 4, 6, 2}, {1, 3, 7, 5}, {0, 1, 5, 4}, {2, 6, 7, 3}, {0, 2, 3, 1}, {4, 5, 7, 6}}};
    // Duplicate the vertices at every shading seam. Closure is a position/edge property.
    std::vector<math::float3> positions;
    std::vector<std::uint32_t> indices;
    for (const auto& face : faces)
        for (auto corner : {face[0], face[1], face[2], face[0], face[2], face[3]}) {
            indices.push_back(static_cast<std::uint32_t>(positions.size()));
            positions.push_back(corners[corner]);
        }
    auto solid = render_assets::MakeIrradianceSolid(positions, indices);
    ASSERT_EQ(solid.triangles.size(), 12);
    EXPECT_TRUE(solid.Contains({0, 0, 0}));
    EXPECT_TRUE(solid.Contains({.04F, .9F, -.9F}));
    EXPECT_FALSE(solid.Contains({.1F, 0, 0}));
    EXPECT_FALSE(solid.Contains({0, 1.1F, 0}));
    auto inward = indices;
    for (std::size_t i = 0; i < inward.size(); i += 3)
        std::swap(inward[i + 1], inward[i + 2]);
    EXPECT_FALSE(render_assets::MakeIrradianceSolid(positions, inward).Contains({0, 0, 0}));
    // An inward inner shell subtracts a cavity; it must not become the solid's interior.
    auto shellPositions = positions;
    auto shellIndices = indices;
    for (auto point : positions)
        shellPositions.push_back(point * .5F);
    for (auto index : inward)
        shellIndices.push_back(index + static_cast<std::uint32_t>(positions.size()));
    auto shell = render_assets::MakeIrradianceSolid(shellPositions, shellIndices);
    EXPECT_FALSE(shell.Contains({0, 0, 0}));
    EXPECT_TRUE(shell.Contains({.04F, 0, 0}));
    // Two closed boxes sharing an edge still enclose material. Exact-position welding
    // gives that edge four uses, not an open boundary. Analytic AABBs define the truth.
    auto touchingPositions = positions;
    auto touchingIndices = indices;
    for (auto point : positions)
        touchingPositions.push_back(point + math::float3{.1F, 2, 0});
    for (auto index : indices)
        touchingIndices.push_back(index + static_cast<std::uint32_t>(positions.size()));
    auto touching = render_assets::MakeIrradianceSolid(touchingPositions, touchingIndices);
    EXPECT_TRUE(touching.Contains({0, 0, 0}));
    EXPECT_TRUE(touching.Contains({.1F, 2, 0}));
    EXPECT_FALSE(touching.Contains({0, 2, 0}));
    // Include the projected triangulation diagonal, exact face points and both sides of
    // the cavity. Fast inclusion must not turn a cavity or shared edge into solid.
    for (auto* closed : {&solid, &shell, &touching}) {
        closed->BuildProjection();
        for (const float x : {-.05F, -.04F, -.025F, 0.F, .025F, .04F, .05F, .10F})
            for (const float y : {-1.F, -.71F, -.5F, 0.F, .36F, .5F, 1.F, 2.F})
                for (const float z : {-1.F, -.5F, 0.F, .36F, .5F, 1.F}) {
                    const math::float3 point{x, y, z};
                    EXPECT_EQ(closed->ContainsProjected(point), closed->Contains(point))
                        << x << ' ' << y << ' ' << z;
                }
    }
    // Removing one real face opens the boundary, regardless of normals or material flags.
    indices.resize(indices.size() - 6);
    EXPECT_TRUE(render_assets::MakeIrradianceSolid(positions, indices).triangles.empty());
}

TEST(IrradianceProbeGeometry, BackOfAnOpenSheetIsAirRatherThanSolidInterior) {
    const std::array positions{math::float3{-1, 0, -1}, math::float3{1, 0, -1},
                               math::float3{1, 0, 1}, math::float3{-1, 0, 1}};
    const std::array<std::uint32_t, 6> indices{0, 2, 1, 0, 3, 2};
    // This sheet subtends >25% of the sphere at (0,-.1,0), but has boundary edges.
    EXPECT_TRUE(render_assets::MakeIrradianceSolid(positions, indices).triangles.empty());
}
