#include "engine/core/math/math.h"

#include <gtest/gtest.h>
#include <type_traits>

#define STATIC_ASSERT_LAYOUT(T, expectedSize, expectedAlign)                                       \
    static_assert(sizeof(T) == (expectedSize), "sizeof(" #T ") mismatch");                         \
    static_assert(alignof(T) == (expectedAlign), "alignof(" #T ") mismatch");                      \
    static_assert(std::is_standard_layout_v<T>, #T " must be standard_layout");                    \
    static_assert(std::is_trivially_copyable_v<T>, #T " must be trivially_copyable")

// clang-format off
STATIC_ASSERT_LAYOUT(duct::math::float2, 8, 4);
STATIC_ASSERT_LAYOUT(duct::math::float3, 12, 4);
STATIC_ASSERT_LAYOUT(duct::math::float4, 16, 16);

STATIC_ASSERT_LAYOUT(duct::math::int2, 8, 4);
STATIC_ASSERT_LAYOUT(duct::math::int3, 12, 4);
STATIC_ASSERT_LAYOUT(duct::math::int4, 16, 4);

STATIC_ASSERT_LAYOUT(duct::math::double2, 16, 8);
STATIC_ASSERT_LAYOUT(duct::math::double3, 24, 8);
STATIC_ASSERT_LAYOUT(duct::math::double4, 32, 8);

STATIC_ASSERT_LAYOUT(duct::math::float3x3, 36, 4);
STATIC_ASSERT_LAYOUT(duct::math::float4x4, 64, 16);

STATIC_ASSERT_LAYOUT(duct::math::Quat, 16, 4);

STATIC_ASSERT_LAYOUT(duct::math::Color, 16, 4);

STATIC_ASSERT_LAYOUT(duct::math::DualQuat, 32, 4);

STATIC_ASSERT_LAYOUT(duct::math::Ray, 24, 4);
STATIC_ASSERT_LAYOUT(duct::math::AABB, 24, 4);
STATIC_ASSERT_LAYOUT(duct::math::Sphere, 16, 4);
STATIC_ASSERT_LAYOUT(duct::math::Plane, 16, 4);

STATIC_ASSERT_LAYOUT(duct::math::OBB, 60, 4);
STATIC_ASSERT_LAYOUT(duct::math::Capsule, 28, 4);
STATIC_ASSERT_LAYOUT(duct::math::Cylinder, 28, 4);
STATIC_ASSERT_LAYOUT(duct::math::Cone, 32, 4);
STATIC_ASSERT_LAYOUT(duct::math::Triangle, 36, 4);

STATIC_ASSERT_LAYOUT(duct::math::TRSDecomposition, 56, 4);

// clang-format on

TEST(MathLayout, CoversBehavior) {
    // Runtime verification that static_asserts don't drift.
    // If any static_assert above fires, this test won't compile.
    // If sizes change, update the expected values above.
}
