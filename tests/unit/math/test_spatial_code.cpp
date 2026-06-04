#include "engine/core/math/math.h"

#include <gtest/gtest.h>
#include <limits>

TEST(SpatialCode, CoversBehavior) {
    using duct::math::GridCoordFromWorld;
    using duct::math::HashGridCoord;
    using duct::math::int3;
    using duct::math::Morton2DDecode;
    using duct::math::Morton2DEncode;
    using duct::math::Morton3DDecode;
    using duct::math::Morton3DEncode;
    using duct::math::TryGridCoordFromWorld;
    using duct::math::TryMorton2DEncode;
    using duct::math::TryMorton3DEncode;
    using duct::math::WorldFromGridCoord;

    // Morton2D round-trip
    for (uint32_t x : {0u, 1u, 7u, 255u, 1023u}) {
        for (uint32_t y : {0u, 1u, 3u, 127u, 511u}) {
            uint32_t code = Morton2DEncode(x, y);
            uint32_t rx = 0;
            uint32_t ry = 0;
            Morton2DDecode(code, rx, ry);
            EXPECT_TRUE(rx == x && ry == y);
        }
    }

    uint32_t max2Code = Morton2DEncode(65535U, 65535U);
    uint32_t max2X = 0;
    uint32_t max2Y = 0;
    Morton2DDecode(max2Code, max2X, max2Y);
    EXPECT_TRUE(max2X == 65535U && max2Y == 65535U);
    EXPECT_TRUE(TryMorton2DEncode(65536U, 0U).IsErr());

    // Morton3D round-trip
    for (uint64_t x : {0ULL, 1ULL, 15ULL, 255ULL}) {
        for (uint64_t y : {0ULL, 1ULL, 7ULL, 63ULL}) {
            for (uint64_t z : {0ULL, 1ULL, 3ULL, 31ULL}) {
                uint64_t code = Morton3DEncode(x, y, z);
                uint64_t rx = 0;
                uint64_t ry = 0;
                uint64_t rz = 0;
                Morton3DDecode(code, rx, ry, rz);
                EXPECT_TRUE(rx == x && ry == y && rz == z);
            }
        }
    }

    uint64_t max3Code = Morton3DEncode(2097151ULL, 2097151ULL, 2097151ULL);
    uint64_t max3X = 0;
    uint64_t max3Y = 0;
    uint64_t max3Z = 0;
    Morton3DDecode(max3Code, max3X, max3Y, max3Z);
    EXPECT_TRUE(max3X == 2097151ULL && max3Y == 2097151ULL && max3Z == 2097151ULL);
    EXPECT_TRUE(TryMorton3DEncode(2097152ULL, 0ULL, 0ULL).IsErr());

    // GridCoordFromWorld / WorldFromGridCoord
    auto grid = GridCoordFromWorld({5.2F, -3.8F, 0.0F}, 2.0F);
    EXPECT_TRUE(grid.x == 2);  // floor(5.2/2) = 2
    EXPECT_TRUE(grid.y == -2); // floor(-3.8/2) = -2
    auto world = WorldFromGridCoord(grid, 2.0F);
    EXPECT_TRUE(world.x == 5.0F && world.y == -3.0F);
    EXPECT_TRUE(TryGridCoordFromWorld({1.0F, 2.0F, 3.0F}, 0.0F).IsErr());
    EXPECT_TRUE(
        TryGridCoordFromWorld({std::numeric_limits<float>::infinity(), 0.0F, 0.0F}, 1.0F).IsErr());

    // HashGridCoord: different grids → likely different hashes
    uint32_t h1 = HashGridCoord({0, 0, 0});
    uint32_t h2 = HashGridCoord({1, 0, 0});
    EXPECT_TRUE(h1 != h2);
}
