// A1: Compile-time self-checks for QualifiedTypeName<T>() stability.
//
// These static_asserts lock the parser output for the known persisted types.
// If a compiler upgrade changes the __FUNCSIG__ / __PRETTY_FUNCTION__ format,
// the build goes red here instead of silently shifting the on-disk type hash.
//
// Rules:
//   - The expected literal must equal the current QualifiedTypeName<T>() result
//     on ALL supported compilers (MSVC, clang-cl, GCC, Clang).
//   - Do NOT add types here that are not persisted to disk.
//   - If a type is renamed, update the literal AND bump kBinaryFormatVersion.
//
// Runtime golden-bytes test (TestTypeHashGoldenBytes) locks the FNV-1a hash
// value for the same types as hardcoded integer literals, so that drift in the
// hash FUNCTION itself (not just the name string) is caught.

#include "engine/scene/components/light.h"
#include "engine/scene/components/mesh_renderer.h"
#include "engine/scene/components/transform.h"
#include "engine/serialization/reflection_registry.h"

#include <cstdint>
#include <gtest/gtest.h>
#include <string_view>

// ── Compile-time name stability checks ──────────────────────────────────────
//
// These fire at compile time on every supported compiler/platform combination.
// A failure here means the compiler changed its signature format — investigate
// StripLeadingTypeKeyword() and extend the normaliser if needed.

static_assert(
    duct::serial::detail::QualifiedTypeName<duct::scene::Transform>() == "duct::scene::Transform",
    "QualifiedTypeName<duct::scene::Transform> must equal \"duct::scene::Transform\" on all "
    "compilers. If this fires, a compiler upgrade changed the signature format — extend "
    "StripLeadingTypeKeyword() to normalise the new format.");

static_assert(
    duct::serial::detail::QualifiedTypeName<duct::scene::MeshRenderer>() ==
        "duct::scene::MeshRenderer",
    "QualifiedTypeName<duct::scene::MeshRenderer> must equal \"duct::scene::MeshRenderer\" on all "
    "compilers. If this fires, a compiler upgrade changed the signature format — extend "
    "StripLeadingTypeKeyword() to normalise the new format.");

static_assert(
    duct::serial::detail::QualifiedTypeName<duct::scene::DirectionalLight>() ==
        "duct::scene::DirectionalLight",
    "QualifiedTypeName<duct::scene::DirectionalLight> must equal "
    "\"duct::scene::DirectionalLight\" on all compilers. If this fires, a compiler upgrade changed "
    "the signature format — extend StripLeadingTypeKeyword() to normalise the new format.");

// ── Runtime golden-bytes test ────────────────────────────────────────────────
//
// Locks the FNV-1a hash values for the persisted types.  If the hash function
// or the name string changes, this test fails at runtime and the binary format
// version must be bumped.
//
// How to update: if you intentionally rename a persisted type and bump the
// format version, recompute the expected hash with:
//   duct::serial::StableTypeHash("new::qualified::Name")
// and update the constant below.

TEST(TypeNameStability, TypeHashGoldenBytes) {
    // Hardcoded FNV-1a 64-bit golden values for the stable type names. These are
    // literals on purpose: if the hash FUNCTION changes, StaticTypeHash() shifts
    // but these constants do not, so the assert fails — which is the point.
    // To update after an intentional rename (+ kBinaryFormatVersion bump), run:
    //   python tools/... or compute FNV-1a of the new name and paste the literal.
    constexpr std::uint64_t kExpectedTransformHash =
        0x703AF49461C4D735ULL; // "duct::scene::Transform"
    constexpr std::uint64_t kExpectedMeshRendererHash =
        0x0794458E134074DDULL; // "duct::scene::MeshRenderer"
    constexpr std::uint64_t kExpectedDirectionalLightHash =
        0x48D47C4D111C5CABULL; // "duct::scene::DirectionalLight"

    // Cross-check: the literals must match StableTypeHash() of the expected names.
    // (Catches a typo in the literal above; does NOT replace the drift check below.)
    static_assert(kExpectedTransformHash == duct::serial::StableTypeHash("duct::scene::Transform"));
    static_assert(kExpectedMeshRendererHash ==
                  duct::serial::StableTypeHash("duct::scene::MeshRenderer"));
    static_assert(kExpectedDirectionalLightHash ==
                  duct::serial::StableTypeHash("duct::scene::DirectionalLight"));

    // Verify the runtime hash matches the hardcoded expectation.
    ASSERT_TRUE(duct::scene::Transform::StaticTypeHash() == kExpectedTransformHash);
    ASSERT_TRUE(duct::scene::MeshRenderer::StaticTypeHash() == kExpectedMeshRendererHash);
    ASSERT_TRUE(duct::scene::DirectionalLight::StaticTypeHash() == kExpectedDirectionalLightHash);

    // Verify the name strings themselves are stable.
    ASSERT_TRUE(duct::scene::Transform::StaticTypeName() == "duct::scene::Transform");
    ASSERT_TRUE(duct::scene::MeshRenderer::StaticTypeName() == "duct::scene::MeshRenderer");
    ASSERT_TRUE(duct::scene::DirectionalLight::StaticTypeName() == "duct::scene::DirectionalLight");

    // Verify hashes are non-zero and distinct.
    ASSERT_TRUE(kExpectedTransformHash != 0);
    ASSERT_TRUE(kExpectedMeshRendererHash != 0);
    ASSERT_TRUE(kExpectedDirectionalLightHash != 0);
    ASSERT_TRUE(kExpectedTransformHash != kExpectedMeshRendererHash);
    ASSERT_TRUE(kExpectedTransformHash != kExpectedDirectionalLightHash);
    ASSERT_TRUE(kExpectedMeshRendererHash != kExpectedDirectionalLightHash);
}
