#include "engine/rendering/render_assets/environment/irradiance_probe_relocation.h"
#include <gtest/gtest.h>

using namespace duct;

TEST(IrradianceProbeRelocation, BackfacingProbeEscapesTowardTheNearestBackHit) {
    const auto moved = render_assets::RelocateIrradianceProbe(
        {.backfaceFraction = 1, .nearestBack = .1F, .backDirection = {1, 0, 0}}, {2, 4, 6}, {});
    EXPECT_NEAR(moved.x, .35F, 1e-6F);
    EXPECT_FLOAT_EQ(moved.y, 0);
    EXPECT_FLOAT_EQ(moved.z, 0);
}
TEST(IrradianceProbeRelocation, FrontFacingProbeMovesAwayAndClampsToItsOwnCell) {
    const auto moved = render_assets::RelocateIrradianceProbe(
        {.nearestFront = .1F, .frontDirection = {0, 0, 1}}, {2, 4, 6}, {.2F, .4F, -2.6F});
    EXPECT_FLOAT_EQ(moved.x, .2F);
    EXPECT_FLOAT_EQ(moved.y, .4F);
    EXPECT_NEAR(moved.z, -2.7F, 1e-6F);
}
TEST(IrradianceProbeRelocation, EmptySpaceRetainsTheOffsetFromThePreviousIteration) {
    const auto unchanged = render_assets::RelocateIrradianceProbe({.nearestFront = 65504},
                                                                  {2, 4, 6}, {.2F, -.4F, .6F});
    EXPECT_FLOAT_EQ(unchanged.x, .2F);
    EXPECT_FLOAT_EQ(unchanged.y, -.4F);
    EXPECT_FLOAT_EQ(unchanged.z, .6F);
}
