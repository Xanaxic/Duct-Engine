#include "engine/core/math/math.h"

#include <cmath>
#include <gtest/gtest.h>
#include <limits>

TEST(LargeWorld, CoversBehavior) {
    using duct::math::double3;
    using duct::math::RebaseOrigin;
    using duct::math::ToRelativeFloat;
    using duct::math::ToWorldDouble;
    using duct::math::TryRebaseOrigin;
    using duct::math::TryToRelativeFloat;
    using duct::math::TryToWorldDouble;
    using duct::math::WorldOrigin;

    // Origin at (1e6, 0, 1e6)
    WorldOrigin origin{double3{1000000.0, 0.0, 1000000.0}};

    // World → relative → world round-trip
    double3 world{1000000.5, 50.0, 1000000.25};
    auto relative = ToRelativeFloat(world, origin);
    EXPECT_TRUE(std::abs(relative.x - 0.5F) < 1e-4F);
    EXPECT_TRUE(std::abs(relative.y - 50.0F) < 1e-4F);
    EXPECT_TRUE(std::abs(relative.z - 0.25F) < 1e-4F);

    auto roundTrip = ToWorldDouble(relative, origin);
    EXPECT_TRUE(std::abs(roundTrip.x - world.x) < 1e-3);
    EXPECT_TRUE(std::abs(roundTrip.y - world.y) < 1e-3);
    EXPECT_TRUE(std::abs(roundTrip.z - world.z) < 1e-3);

    // RebaseOrigin
    auto newOrigin = RebaseOrigin({2000000.0, 0.0, 2000000.0});
    auto relocated = ToRelativeFloat(world, newOrigin);
    EXPECT_TRUE(relocated.x < 0.0F); // now relative to a further origin

    EXPECT_TRUE(TryToRelativeFloat(double3{50000000.0, 0.0, 0.0}, WorldOrigin{}).IsErr());
    EXPECT_TRUE(
        TryToRelativeFloat(double3{std::numeric_limits<double>::infinity(), 0.0, 0.0}, origin)
            .IsErr());
    EXPECT_TRUE(
        TryToWorldDouble({std::numeric_limits<float>::infinity(), 0.0F, 0.0F}, origin).IsErr());
    EXPECT_TRUE(
        TryRebaseOrigin(double3{0.0, std::numeric_limits<double>::quiet_NaN(), 0.0}).IsErr());
}
