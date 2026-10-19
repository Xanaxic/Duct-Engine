#include "engine/resource/resource_types/resource_binary_io.h"
#include "tests/shared/reflection_probe_fixture.h"

#include <gtest/gtest.h>

using namespace duct;

TEST(ReflectionProbeResource, AnalyticFixtureHasFullCubeAndStableCaptureMetadata) {
    auto fixture = tests::ReadReflectionProbeFixture("roughness.ductreflection");
    ASSERT_TRUE(fixture.IsOk()) << fixture.GetError().Message();
    const auto& d = fixture.Unwrap().GetDesc();
    EXPECT_EQ(d.size, 4U);
    EXPECT_EQ(d.mipLevels, 3U);
    EXPECT_EQ(d.pixels.size(), 1008U);
    EXPECT_EQ(d.probeId, (core::SceneEntityId{0x51, 1}));
    EXPECT_TRUE(d.sourceScene.IsNull());
    EXPECT_TRUE(d.sourceSceneRevision.empty());
    EXPECT_TRUE(d.sourceAssets.empty());
    // Independent byte offsets: 16+4+1 texels * 8 bytes per face; RGB are exact half floats.
    EXPECT_EQ(resource::detail::ReadU32LE(d.pixels.data()), 0x00003c00U);
    EXPECT_EQ(resource::detail::ReadU32LE(d.pixels.data() + 128), 0x3c000000U);
    EXPECT_EQ(resource::detail::ReadU32LE(d.pixels.data() + 164), 0x3c003c00U);
}

TEST(ReflectionProbeResource, MetadataAndSourceDependenciesRoundTrip) {
    auto fixture = tests::ReadReflectionProbeFixture("green.ductreflection");
    ASSERT_TRUE(fixture.IsOk());
    auto d = fixture.Unwrap().GetDesc();
    d.priority = -17;
    d.sourceScene = {0x42, 1};
    d.sourceSceneRevision = "published-scene-revision";
    d.sourceAssets = {{0x81, 2}, {0x82, 3}};
    resource::ReflectionProbeResource resource(d);
    auto bytes = resource::WriteReflectionProbeToBytes(resource);
    ASSERT_TRUE(bytes.IsOk());
    auto loaded =
        resource::Traits<resource::ReflectionProbeResource>::LoadFromBytes(bytes.Unwrap());
    ASSERT_TRUE(loaded.IsOk()) << loaded.GetError().Message();
    const auto& actual = loaded.Unwrap().GetDesc();
    EXPECT_EQ(actual.priority, -17);
    EXPECT_EQ(actual.sourceScene, d.sourceScene);
    EXPECT_EQ(actual.sourceSceneRevision, d.sourceSceneRevision);
    EXPECT_EQ(actual.sourceAssets, d.sourceAssets);
    EXPECT_EQ(actual.pixels, d.pixels);
}

TEST(ReflectionProbeResource, TruncatedCorruptAndUnsupportedPackagesFail) {
    auto fixture = tests::ReadReflectionProbeFixture("green.ductreflection");
    ASSERT_TRUE(fixture.IsOk());
    auto encoded = resource::WriteReflectionProbeToBytes(fixture.Unwrap());
    ASSERT_TRUE(encoded.IsOk());
    auto bytes = encoded.Unwrap();
    bytes.pop_back();
    EXPECT_TRUE(resource::Traits<resource::ReflectionProbeResource>::LoadFromBytes(bytes).IsErr());
    bytes = encoded.Unwrap();
    bytes[0] = std::byte{0};
    EXPECT_TRUE(resource::Traits<resource::ReflectionProbeResource>::LoadFromBytes(bytes).IsErr());
    bytes = encoded.Unwrap();
    bytes[4] = std::byte{2};
    const auto unsupported =
        resource::Traits<resource::ReflectionProbeResource>::LoadFromBytes(bytes);
    ASSERT_TRUE(unsupported.IsErr());
    EXPECT_EQ(unsupported.GetError().Code(), ErrorCode::SchemaVersionMismatch);
}

TEST(ReflectionProbeResource, IncompleteMipChainAndInvalidBoxAreErrors) {
    auto fixture = tests::ReadReflectionProbeFixture("green.ductreflection");
    ASSERT_TRUE(fixture.IsOk());
    auto d = fixture.Unwrap().GetDesc();
    d.mipLevels = 1;
    d.pixels.resize(6 * 16 * 8);
    EXPECT_TRUE(resource::ValidateReflectionProbe(d).IsErr());
    d = fixture.Unwrap().GetDesc();
    d.capturePosition = {2, 0, 0};
    EXPECT_TRUE(resource::ValidateReflectionProbe(d).IsErr());
    d.capturePosition = {};
    d.boxMin.x = d.boxMax.x;
    EXPECT_TRUE(resource::ValidateReflectionProbe(d).IsErr());
}
