#include "engine/resource/resource_types/resource_binary_io.h"
#include "tests/shared/reflection_probe_fixture.h"

#include <cstdio>
#include <gtest/gtest.h>
#include <unordered_set>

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
    bytes[4] = std::byte{1};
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

TEST(ReflectionProbeResource, CompleteSnapshotsAndPublicationShareOnePixelStorePerCube) {
    for (const std::size_t count : {1U, 10U, 100U}) {
        std::vector<resource::ReflectionProbeData> snapshots;
        std::vector<resource::ReflectionProbeResource> resources;
        std::weak_ptr<const resource::ReflectionProbeResourceDesc> retained;
        std::unordered_set<const std::byte*> uniquePixels;
        std::size_t bytes = 0;
        for (std::size_t i = 0; i < count * 2; ++i) {
            resource::ReflectionProbeResourceDesc desc{
                .probeId = {0x7ac2, i + 1}, .size = 128, .mipLevels = 8};
            desc.pixels.resize(1048560);
            auto data =
                std::make_shared<const resource::ReflectionProbeResourceDesc>(std::move(desc));
            if (i == 0)
                retained = data;
            resources.emplace_back(data);
            EXPECT_EQ(&resources.back().GetDesc(), data.get());
            EXPECT_EQ(resources.back().GetDesc().pixels.data(), data->pixels.data());
            uniquePixels.insert(data->pixels.data());
            bytes += data->pixels.size();
            snapshots.push_back(std::move(data));
        }
        auto publication = snapshots;
        for (std::size_t i = 0; i < publication.size(); ++i)
            EXPECT_EQ(publication[i].get(), &resources[i].GetDesc());
        EXPECT_EQ(uniquePixels.size(), count * 2);
        EXPECT_EQ(bytes, count * 2 * 1048560);
        std::printf("[CUBE_STORAGE] probes=%zu snapshots=2 uniquePixelBytes=%zu resourceCopies=0 "
                    "publicationCopies=0\n",
                    count, bytes);
        snapshots.clear();
        resources.clear();
        EXPECT_FALSE(retained.expired());
        publication.clear();
        EXPECT_TRUE(retained.expired());
    }
}

TEST(ReflectionProbeResource, CompressedBlobKeepsItsFormatAndMinimumTailBlocks) {
    auto fixture = tests::ReadReflectionProbeFixture("green.ductreflection");
    ASSERT_TRUE(fixture.IsOk());
    auto desc = fixture.Unwrap().GetDesc();
    desc.format = resource::TextureFormat::BC6H_UFloat;
    desc.pixels.assign(6 * 3 * 16, std::byte{});
    auto bytes = resource::WriteReflectionProbeToBytes(resource::ReflectionProbeResource(desc));
    ASSERT_TRUE(bytes.IsOk());
    auto loaded =
        resource::Traits<resource::ReflectionProbeResource>::LoadFromBytes(bytes.Unwrap());
    ASSERT_TRUE(loaded.IsOk()) << FormatError(loaded.GetError());
    EXPECT_EQ(loaded.Unwrap().GetDesc().format, resource::TextureFormat::BC6H_UFloat);
    EXPECT_EQ(loaded.Unwrap().GetDesc().pixels, desc.pixels);
    desc.pixels.resize(6 * 16);
    EXPECT_TRUE(resource::ValidateReflectionProbe(desc).IsErr());
}
