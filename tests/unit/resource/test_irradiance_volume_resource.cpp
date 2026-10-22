#include "engine/core/io/atomic_file.h"
#include "engine/core/io/vfs.h"
#include "engine/core/math/packing.h"
#include "engine/resource/asset_registry.h"
#include "engine/resource/resource_load_queue.h"
#include "engine/resource/resource_registry.h"
#include "engine/resource/resource_types/irradiance_volume_resource.h"
#include "engine/resource/resource_types/resource_binary_io.h"
#include "tests/shared/temp_dir.h"

#include <gtest/gtest.h>

using namespace duct;
namespace {
auto Description() -> resource::IrradianceVolumeResourceDesc {
    resource::IrradianceVolumeResourceDesc d;
    d.volumeId = {0x50, 3};
    d.grid.bounds = {{-1, -2, -3}, {1, 2, 3}};
    d.grid.counts = {2, 3, 4};
    d.maxDistance = d.grid.MaxDistance();
    const auto layout = resource::MakeIrradianceAtlasLayout(24);
    d.irradiance.resize(layout.SlotCount() * 8 * 8 * 8);
    d.distance.resize(layout.SlotCount() * 16 * 16 * 4);
    d.sourceScene = {0x41, 7};
    d.sourceSceneRevision = "test-scene-revision";
    d.sourceAssets = {{0x41, 8}, {0x41, 9}};
    return d;
}

TEST(IrradianceGrid, CountsUseCeilingAndBothEndsRatherThanExtendingTheBox) {
    auto result = resource::MakeIrradianceGrid(
        {{-15.367568F, -1.011540F, -9.462457F}, {14.399265F, 11.435466F, 8.843409F}}, 2);
    ASSERT_TRUE(result.IsOk()) << FormatError(result.GetError());
    const auto& g = result.Unwrap();
    EXPECT_EQ(g.counts, (std::array<std::uint32_t, 3>{16, 8, 11}));
    EXPECT_EQ(g.ProbeCount(), 1408U);
    EXPECT_FLOAT_EQ(g.Position(0).x, -15.367568F);
    EXPECT_FLOAT_EQ(g.Position(1407).x, 14.399265F);
    EXPECT_FLOAT_EQ(g.Position(1407).y, 11.435466F);
    EXPECT_FLOAT_EQ(g.Position(1407).z, 8.843409F);
    const auto spacing = g.Spacing();
    EXPECT_NEAR(spacing.x, 29.766833F / 15, 1e-5F);
    EXPECT_NEAR(spacing.y, 12.447006F / 7, 1e-5F);
    EXPECT_NEAR(spacing.z, 18.305866F / 10, 1e-5F);
}
TEST(IrradianceGrid, LinearIndexIsXThenYThenZ) {
    const auto d = Description();
    EXPECT_EQ(d.grid.Index(1, 0, 0), 1U);
    EXPECT_EQ(d.grid.Index(0, 1, 0), 2U);
    EXPECT_EQ(d.grid.Index(0, 0, 1), 6U);
    EXPECT_EQ(d.grid.Index(1, 2, 3), 23U);
    EXPECT_FLOAT_EQ(d.grid.Position(7).x, 1);
    EXPECT_FLOAT_EQ(d.grid.Position(7).y, -2);
    EXPECT_FLOAT_EQ(d.grid.Position(7).z, -1);
}
TEST(IrradianceGrid, DmaxUsesActualAnisotropicCellDiagonalAndBiasUsesShortestAxis) {
    auto d = Description();        // actual spacing (2,2,2)
    d.grid.bounds.max = {1, 4, 9}; // actual spacing (2,3,4)
    EXPECT_FLOAT_EQ(d.grid.MaxDistance(), 1.5F * std::sqrt(29.0F));
    EXPECT_FLOAT_EQ(d.grid.SurfaceBias(), .2F);
}
TEST(IrradianceGrid, MinimumAxisCountAndBakeCountLimitAreSeparateFromDisplayCounts) {
    auto small = resource::MakeIrradianceGrid({{0, 0, 0}, {.1F, .2F, .3F}}, 8);
    ASSERT_TRUE(small.IsOk());
    EXPECT_EQ(small.Unwrap().counts, (std::array<std::uint32_t, 3>{2, 2, 2}));
    auto large = resource::MakeIrradianceGrid({{0, 0, 0}, {64, 64, 64}}, 2);
    ASSERT_TRUE(large.IsOk());
    EXPECT_EQ(large.Unwrap().ProbeCount(), 35937U);
    EXPECT_TRUE(resource::ValidateIrradianceGrid(large.Unwrap()).IsErr());
    auto exact = Description().grid;
    exact.counts = {32, 32, 32};
    EXPECT_TRUE(resource::ValidateIrradianceGrid(exact).IsOk());
    EXPECT_TRUE(resource::MakeIrradianceGrid({{0, 0, 0}, {1, 1, 1}}, .249F).IsErr());
    EXPECT_TRUE(resource::MakeIrradianceGrid({{0, 0, 0}, {1, 1, 1}}, 8.001F).IsErr());
}
TEST(IrradianceAtlas, NearSquareLayoutIncludesUnusedSlotsInStorage) {
    const auto a = resource::MakeIrradianceAtlasLayout(1408);
    EXPECT_EQ(a.columns, 38U);
    EXPECT_EQ(a.rows, 38U);
    EXPECT_EQ(a.SlotCount(), 1444U);
    const auto max = resource::MakeIrradianceAtlasLayout(32768);
    EXPECT_EQ(max.columns, 182U);
    EXPECT_EQ(max.rows, 181U);
}
TEST(IrradianceVolumeResource, DirvHeaderProvenanceAndBothAtlasesRoundTrip) {
    auto d = Description();
    d.irradiance[0] = std::byte{0x00};
    d.irradiance[1] = std::byte{0x3c};
    auto encoded = resource::WriteIrradianceVolumeToBytes(resource::IrradianceVolumeResource(d));
    ASSERT_TRUE(encoded.IsOk()) << FormatError(encoded.GetError());
    EXPECT_EQ(resource::detail::ReadU32LE(encoded.Unwrap().data()), 0x56524944U);
    EXPECT_EQ(resource::detail::ReadU32LE(encoded.Unwrap().data() + 4), 1U);
    EXPECT_EQ(resource::detail::ReadU32LE(encoded.Unwrap().data() + 48), 2U);
    EXPECT_EQ(resource::detail::ReadU32LE(encoded.Unwrap().data() + 88), d.irradiance.size());
    auto loaded =
        resource::Traits<resource::IrradianceVolumeResource>::LoadFromBytes(encoded.Unwrap());
    ASSERT_TRUE(loaded.IsOk()) << FormatError(loaded.GetError());
    const auto& actual = loaded.Unwrap().GetDesc();
    EXPECT_EQ(actual.volumeId, d.volumeId);
    EXPECT_EQ(actual.grid.counts, d.grid.counts);
    EXPECT_FLOAT_EQ(actual.maxDistance, d.maxDistance);
    EXPECT_EQ(actual.sourceScene, d.sourceScene);
    EXPECT_EQ(actual.sourceSceneRevision, d.sourceSceneRevision);
    EXPECT_EQ(actual.sourceAssets, d.sourceAssets);
    EXPECT_EQ(actual.irradiance, d.irradiance);
    EXPECT_EQ(actual.distance, d.distance);
}
TEST(IrradianceVolumeResource, TruncatedLengthsAndUnknownVersionAreRejectedBeforePayloadReads) {
    auto encoded =
        resource::WriteIrradianceVolumeToBytes(resource::IrradianceVolumeResource(Description()));
    ASSERT_TRUE(encoded.IsOk());
    auto bytes = encoded.Unwrap();
    bytes.pop_back();
    EXPECT_TRUE(resource::Traits<resource::IrradianceVolumeResource>::LoadFromBytes(bytes).IsErr());
    bytes = encoded.Unwrap();
    bytes[84] = std::byte{0xff};
    EXPECT_TRUE(resource::Traits<resource::IrradianceVolumeResource>::LoadFromBytes(bytes).IsErr());
    bytes = encoded.Unwrap();
    bytes[4] = std::byte{2};
    auto bad = resource::Traits<resource::IrradianceVolumeResource>::LoadFromBytes(bytes);
    ASSERT_TRUE(bad.IsErr());
    EXPECT_EQ(bad.GetError().Code(), ErrorCode::SchemaVersionMismatch);
}
TEST(IrradianceVolumeResource, InvalidDmaxValidityAndDistanceChannelsCannotBePublished) {
    auto d = Description();
    d.maxDistance = 1;
    EXPECT_TRUE(resource::ValidateIrradianceVolume(d).IsErr());
    d = Description();
    d.irradiance[6] = std::byte{0x00};
    d.irradiance[7] = std::byte{0x38}; // validity=0.5
    EXPECT_TRUE(resource::ValidateIrradianceVolume(d).IsErr());
    d = Description();
    d.distance[0] = std::byte{0x00};
    d.distance[1] = std::byte{0x40}; // normalized distance=2
    EXPECT_TRUE(resource::ValidateIrradianceVolume(d).IsErr());
}
TEST(IrradianceVolumeResource, DefaultAssetKindResolvesTheStableResourceType) {
    auto descriptor =
        resource::DefaultAssetKinds().Find(resource::asset_kind_ids::kIrradianceVolume);
    ASSERT_TRUE(descriptor.IsOk());
    EXPECT_EQ(descriptor.Unwrap().get().displayName, "Baked Irradiance Volume");
    EXPECT_EQ(descriptor.Unwrap().get().fileExtension, ".ductirradiance");
    EXPECT_EQ(descriptor.Unwrap().get().typeHash,
              resource::Traits<resource::IrradianceVolumeResource>::GetTypeHash());
}
TEST(IrradianceVolumeResource, DefaultLoadQueueLoadsTheRegisteredDirvAsset) {
    auto temporary = tests::TempDir::Create("irradiance_volume");
    ASSERT_TRUE(temporary.IsOk());
    auto directory = std::move(temporary).Unwrap();
    auto encoded =
        resource::WriteIrradianceVolumeToBytes(resource::IrradianceVolumeResource(Description()));
    ASSERT_TRUE(encoded.IsOk());
    ASSERT_TRUE(
        io::WriteBinaryFileAtomic(directory.Path() / "volume.ductirradiance", encoded.Unwrap())
            .IsOk());
    io::VFS vfs;
    ASSERT_TRUE(vfs.Mount({.virtualRoot = "/irradiance", .physicalRoot = directory.Path()}).IsOk());
    resource::Registry resources(vfs);
    resource::AssetRegistry assets;
    const core::AssetId id{0x17, 3};
    ASSERT_TRUE(
        assets
            .RegisterAsset(id, "/irradiance/volume.ductirradiance",
                           resource::Traits<resource::IrradianceVolumeResource>::GetTypeHash())
            .IsOk());
    resource::LoadQueue queue(resources, assets);
    auto submitted =
        queue.Submit(resource::LoadRequest::For<resource::IrradianceVolumeResource>(id));
    ASSERT_TRUE(submitted.IsOk());
    ASSERT_TRUE(queue.DrainReady().IsOk());
    auto ready = queue.GetReadyHandle<resource::IrradianceVolumeResource>(submitted.Unwrap());
    ASSERT_TRUE(ready.IsOk()) << FormatError(ready.GetError());
    auto loaded = resources.Get(ready.Unwrap());
    ASSERT_TRUE(loaded.IsOk());
    EXPECT_EQ(loaded.Unwrap().get().GetDesc().volumeId, (core::SceneEntityId{0x50, 3}));
    EXPECT_FLOAT_EQ(loaded.Unwrap().get().GetDesc().maxDistance, Description().maxDistance);
    ASSERT_TRUE(resources.Unload(ready.Unwrap()).IsOk());
}
} // namespace
