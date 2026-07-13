// Tests for transform matrix helper contracts:
//   ComposeWorldMatrix / DecomposeWorldMatrixToLocal
//
// Coverage:
//   - root entity (parentWorld=Identity): compose/decompose round-trip
//   - parented entity: compose(local, parentWorld) -> decompose(world, parentWorld) == local
//   - parented entity with same-frame parent change: reading stale parentWorld produces wrong
//   result
//   - shear/reflection: DecomposeWorldMatrixToLocal returns Err
//   - singular parentWorld: DecomposeWorldMatrixToLocal returns Err

#include "engine/scene/transform_utils.h"

#include "engine/core/error/error_code.h"
#include "engine/core/math/mat4.h"
#include "engine/core/math/quat.h"
#include "engine/core/math/vec3.h"
#include "engine/scene/components/transform.h"

#include <gtest/gtest.h>

#include <cmath>

namespace {

using namespace duct;
using namespace duct::math;
using namespace duct::scene;

constexpr float kTol = 1e-4F;

bool Near(float a, float b) {
    return std::abs(a - b) < kTol;
}

bool TransformNear(const Transform& a, const Transform& b) {
    return Near(a.position.x, b.position.x) && Near(a.position.y, b.position.y) &&
           Near(a.position.z, b.position.z) && Near(a.scale.x, b.scale.x) &&
           Near(a.scale.y, b.scale.y) && Near(a.scale.z, b.scale.z) &&
           // Quaternion comparison: either same or negated (both represent the same rotation)
           ((Near(a.rotation.x, b.rotation.x) && Near(a.rotation.y, b.rotation.y) &&
             Near(a.rotation.z, b.rotation.z) && Near(a.rotation.w, b.rotation.w)) ||
            (Near(a.rotation.x, -b.rotation.x) && Near(a.rotation.y, -b.rotation.y) &&
             Near(a.rotation.z, -b.rotation.z) && Near(a.rotation.w, -b.rotation.w)));
}

// ---- Root entity (parentWorld = Identity) --------------------------------

TEST(TransformUtils, RootEntityRoundTrip) {
    Transform local;
    local.position = {1.0F, 2.0F, 3.0F};
    local.rotation = Quat::FromEuler(0.1F, 0.2F, 0.3F);
    local.scale = {1.5F, 2.0F, 0.5F};

    const float4x4 parentWorld = float4x4::Identity();

    auto worldResult = ComposeWorldMatrix(local, parentWorld);
    ASSERT_TRUE(worldResult.IsOk()) << worldResult.GetError().Message();

    auto decompResult = DecomposeWorldMatrixToLocal(worldResult.Unwrap(), parentWorld);
    ASSERT_TRUE(decompResult.IsOk()) << decompResult.GetError().Message();

    EXPECT_TRUE(TransformNear(decompResult.Unwrap(), local))
        << "Round-trip failed for root entity (parentWorld=Identity)";
}

// ---- Parented entity round-trip -------------------------------------------

TEST(TransformUtils, ParentedEntityRoundTrip) {
    // Parent has a translation + rotation.
    float4x4 parentWorld = float4x4::TRS(float3{10.0F, 0.0F, 0.0F},
                                         Quat::FromEuler(0.0F, 1.5708F, 0.0F), // 90 deg around Y
                                         float3{1.0F, 1.0F, 1.0F});

    Transform local;
    local.position = {2.0F, 0.0F, 0.0F};
    local.rotation = Quat::Identity();
    local.scale = {1.0F, 1.0F, 1.0F};

    auto worldResult = ComposeWorldMatrix(local, parentWorld);
    ASSERT_TRUE(worldResult.IsOk()) << worldResult.GetError().Message();

    auto decompResult = DecomposeWorldMatrixToLocal(worldResult.Unwrap(), parentWorld);
    ASSERT_TRUE(decompResult.IsOk()) << decompResult.GetError().Message();

    EXPECT_TRUE(TransformNear(decompResult.Unwrap(), local))
        << "Round-trip failed for parented entity";
}

// ---- Parent with scale -------------------------------------------------------

TEST(TransformUtils, ParentedWithScaleRoundTrip) {
    float4x4 parentWorld = float4x4::TRS(float3{5.0F, 5.0F, 5.0F}, Quat::Identity(),
                                         float3{2.0F, 3.0F, 4.0F}); // non-uniform parent scale

    Transform local;
    local.position = {1.0F, -1.0F, 0.5F};
    local.rotation = Quat::FromEuler(0.5F, 0.0F, 0.5F);
    local.scale = {1.0F, 2.0F, 1.0F};

    auto worldResult = ComposeWorldMatrix(local, parentWorld);
    ASSERT_TRUE(worldResult.IsOk()) << worldResult.GetError().Message();

    auto decompResult = DecomposeWorldMatrixToLocal(worldResult.Unwrap(), parentWorld);
    ASSERT_TRUE(decompResult.IsOk()) << decompResult.GetError().Message();

    EXPECT_TRUE(TransformNear(decompResult.Unwrap(), local))
        << "Round-trip failed for parented entity with non-uniform parent scale";
}

// ---- Same-frame parent change correctness -----------------------------------
//
// If a caller reads a stale (old-frame) parentWorld, the decomposed local will
// be incorrect. This test demonstrates that using the CORRECT (new) parentWorld
// produces the right local Transform, and using the stale one would produce a
// different result. This validates that the freshness rule matters.

TEST(TransformUtils, ParentChangeSameFrameCorrectnessWithFreshMatrix) {
    // "Before" parent world.
    float4x4 oldParentWorld =
        float4x4::TRS(float3{0.0F, 0.0F, 0.0F}, Quat::Identity(), float3{1.0F, 1.0F, 1.0F});

    // Child has a specific local transform.
    Transform local;
    local.position = {1.0F, 0.0F, 0.0F};
    local.rotation = Quat::Identity();
    local.scale = {1.0F, 1.0F, 1.0F};

    // Compute world with the old parent.
    auto worldWithOldParent = ComposeWorldMatrix(local, oldParentWorld);
    ASSERT_TRUE(worldWithOldParent.IsOk());

    // Parent transform changed this frame — new parentWorld.
    float4x4 newParentWorld =
        float4x4::TRS(float3{100.0F, 0.0F, 0.0F}, Quat::Identity(), float3{1.0F, 1.0F, 1.0F});

    // Gizmo produced a NEW world matrix for the child (after parent moved).
    // User intended child to stay at world-space {1, 0, 0} (same absolute position).
    float4x4 intendedWorldMatrix = worldWithOldParent.Unwrap();

    // With the CORRECT (new) parentWorld, decompose gives the adjusted local.
    auto decompCorrect = DecomposeWorldMatrixToLocal(intendedWorldMatrix, newParentWorld);
    ASSERT_TRUE(decompCorrect.IsOk());
    Transform correctLocal = decompCorrect.Unwrap();

    // With the stale (old) parentWorld, decompose gives the wrong local.
    auto decompStale = DecomposeWorldMatrixToLocal(intendedWorldMatrix, oldParentWorld);
    ASSERT_TRUE(decompStale.IsOk());
    Transform staleLocal = decompStale.Unwrap();

    // The correct local's position should be {1-100, 0, 0} = {-99, 0, 0}.
    EXPECT_TRUE(Near(correctLocal.position.x, -99.0F))
        << "Correct local position x should be -99, got " << correctLocal.position.x;

    // The stale local should round-trip to the original {1, 0, 0}.
    EXPECT_TRUE(Near(staleLocal.position.x, 1.0F))
        << "Stale local position x should be 1 (same as original since old parent = identity)";

    // The two locals must differ (demonstrating freshness matters).
    EXPECT_FALSE(TransformNear(correctLocal, staleLocal))
        << "With different parent worlds, decomposed locals must differ";
}

// ---- Shear matrix → Err ----------------------------------------------------

TEST(TransformUtils, DecomposeShearReturnsErr) {
    // Manually construct a matrix with shear by multiplying TRS with a skew matrix.
    float4x4 shearMatrix = float4x4::Identity();
    shearMatrix.m[1][0] = 0.5F; // shear XY

    float4x4 trs =
        float4x4::TRS(float3{0.0F, 0.0F, 0.0F}, Quat::Identity(), float3{1.0F, 1.0F, 1.0F});
    float4x4 sheared = trs * shearMatrix;

    auto result = DecomposeWorldMatrixToLocal(sheared, float4x4::Identity());
    // TryDecompose detects shear and the function must return Err.
    EXPECT_TRUE(result.IsErr())
        << "DecomposeWorldMatrixToLocal should return Err for a matrix with shear";
}

// ---- Singular parentWorld → Err --------------------------------------------

TEST(TransformUtils, DecomposeSingularParentReturnsErr) {
    float4x4 singularParent = float4x4{}; // all-zero: determinant == 0

    Transform local;
    local.position = {1.0F, 0.0F, 0.0F};
    local.rotation = Quat::Identity();
    local.scale = {1.0F, 1.0F, 1.0F};

    auto worldResult = ComposeWorldMatrix(local, float4x4::Identity());
    ASSERT_TRUE(worldResult.IsOk());

    auto decompResult = DecomposeWorldMatrixToLocal(worldResult.Unwrap(), singularParent);
    EXPECT_TRUE(decompResult.IsErr())
        << "DecomposeWorldMatrixToLocal should return Err for a singular parentWorld";
    EXPECT_EQ(decompResult.GetError().Code(), ErrorCode::InvalidData);
}

} // namespace
