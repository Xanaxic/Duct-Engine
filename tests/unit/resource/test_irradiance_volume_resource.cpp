#include "engine/core/hash/sha256.h"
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
    const auto geometry = resource::MakeIrradianceGeometryLayout(d.grid);
    d.geometry.resize(geometry.SlotCount() * 16 * 24 * 4);
    d.probeData.resize(geometry.SlotCount() * 8);
    for (std::size_t i = 7; i < d.irradiance.size(); i += 8)
        d.irradiance[i] = std::byte{0x3c};
    for (std::size_t i = 7; i < d.grid.SkyProbeCount() * 8; i += 8)
        d.probeData[i] = std::byte{0x3c};
    d.probeData[d.grid.SkyIndex(0) * 8 + 1] =
        std::byte{0x34}; // First probe is relocated +0.25 m along X.
    d.sourceScene = {0x41, 7};
    d.sourceSceneRevision = "test-scene-revision";
    d.sourceAssets = {{0x41, 8}, {0x41, 9}};
    return d;
}

TEST(IrradianceGrid, CountsUseCeilingAndProbesOccupyCellCenters) {
    auto result = resource::MakeIrradianceGrid(
        {{-15.367568F, -1.011540F, -9.462457F}, {14.399265F, 11.435466F, 8.843409F}}, 2);
    ASSERT_TRUE(result.IsOk()) << FormatError(result.GetError());
    const auto& g = result.Unwrap();
    EXPECT_EQ(g.counts, (std::array<std::uint32_t, 3>{15, 7, 10}));
    EXPECT_EQ(g.ProbeCount(), 1050U);
    EXPECT_NEAR(g.Position(0).x, -15.367568F + 29.766833F / 30, 1e-5F);
    EXPECT_NEAR(g.Position(1049).x, 14.399265F - 29.766833F / 30, 1e-5F);
    EXPECT_NEAR(g.Position(1049).y, 11.435466F - 12.447006F / 14, 1e-5F);
    EXPECT_NEAR(g.Position(1049).z, 8.843409F - 18.305866F / 20, 1e-5F);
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
    EXPECT_FLOAT_EQ(d.grid.Position(7).x, .5F);
    EXPECT_FLOAT_EQ(d.grid.Position(7).y, -4.0F / 3);
    EXPECT_FLOAT_EQ(d.grid.Position(7).z, -.75F);
}
TEST(IrradianceGrid, SkyBoundaryPreservesEveryAuthoredProbeAndExtendsEachSideByOneCell) {
    const auto grid = Description().grid;
    EXPECT_EQ(grid.ProbeCount(), 24U);
    EXPECT_EQ(grid.SkyProbeCount(), 120U);
    std::uint32_t boundary = 0;
    for (std::uint32_t i = 0; i < grid.SkyProbeCount(); ++i) {
        const auto interior = grid.IrradianceIndex(i);
        if (!interior) {
            ++boundary;
            continue;
        }
        EXPECT_EQ(grid.SkyIndex(*interior), i);
        const auto expected = grid.Position(*interior);
        const auto actual = grid.SkyPosition(i);
        EXPECT_FLOAT_EQ(actual.x, expected.x);
        EXPECT_FLOAT_EQ(actual.y, expected.y);
        EXPECT_FLOAT_EQ(actual.z, expected.z);
    }
    EXPECT_EQ(boundary, 96U);
    const auto spacing = grid.Spacing();
    const auto first = grid.SkyPosition(0), last = grid.SkyPosition(grid.SkyProbeCount() - 1);
    EXPECT_FLOAT_EQ(first.x, grid.bounds.min.x - .5F * spacing.x);
    EXPECT_FLOAT_EQ(first.y, grid.bounds.min.y - .5F * spacing.y);
    EXPECT_FLOAT_EQ(first.z, grid.bounds.min.z - .5F * spacing.z);
    EXPECT_FLOAT_EQ(last.x, grid.bounds.max.x + .5F * spacing.x);
    EXPECT_FLOAT_EQ(last.y, grid.bounds.max.y + .5F * spacing.y);
    EXPECT_FLOAT_EQ(last.z, grid.bounds.max.z + .5F * spacing.z);
}
TEST(IrradianceAtlas, BoundaryStoragePreservesTheAuthoredProbeLimitForThinVolumes) {
    auto grid = Description().grid;
    grid.counts = {1, 1, resource::kIrradianceProbeLimit};
    ASSERT_TRUE(resource::ValidateIrradianceGrid(grid).IsOk());
    const auto geometry = resource::MakeIrradianceGeometryLayout(grid);
    const auto energy = resource::MakeIrradianceAtlasLayout(resource::kIrradianceProbeLimit);
    EXPECT_EQ(grid.SkyProbeCount(), 294930U);
    EXPECT_LE(geometry.columns * 16, 16384U);
    EXPECT_LE(geometry.rows * 24, 16384U);
    const std::uint64_t bytes = std::uint64_t(geometry.SlotCount()) * (16 * 24 * 4 + 8) +
                                std::uint64_t(energy.SlotCount()) * 8 * 8 * 8;
    EXPECT_LT(bytes, 512ULL * 1024 * 1024);
}
TEST(IrradianceGrid, DmaxUsesActualAnisotropicCellDiagonalAndBiasUsesShortestAxis) {
    auto d = Description();
    d.grid.bounds.max = {3, 7, 13}; // actual spacing (2,3,4)
    EXPECT_FLOAT_EQ(d.grid.MaxDistance(), 1.5F * std::sqrt(29.0F));
    EXPECT_FLOAT_EQ(d.grid.SurfaceBias(), .2F);
}
TEST(IrradianceGrid, MinimumAxisCountAndBakeCountLimitAreSeparateFromDisplayCounts) {
    auto small = resource::MakeIrradianceGrid({{0, 0, 0}, {.1F, .2F, .3F}}, 8);
    ASSERT_TRUE(small.IsOk());
    EXPECT_EQ(small.Unwrap().counts, (std::array<std::uint32_t, 3>{1, 1, 1}));
    EXPECT_FLOAT_EQ(small.Unwrap().Position(0).x, .05F);
    EXPECT_FLOAT_EQ(small.Unwrap().Position(0).y, .1F);
    EXPECT_FLOAT_EQ(small.Unwrap().Position(0).z, .15F);
    EXPECT_FLOAT_EQ(small.Unwrap().Spacing().z, .3F);
    EXPECT_TRUE(resource::ValidateIrradianceGrid(small.Unwrap()).IsOk());
    auto large = resource::MakeIrradianceGrid({{0, 0, 0}, {66, 66, 66}}, 2);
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
TEST(IrradianceVolumeResource, DirvHeaderProvenanceAtlasesAndProbeDataRoundTrip) {
    auto d = Description();
    d.irradiance[0] = std::byte{0x00};
    d.irradiance[1] = std::byte{0x3c};
    const auto skyOffset = resource::MakeIrradianceGeometryLayout(d.grid).columns * 16 * 16 * 4;
    d.geometry[skyOffset + 1] = std::byte{0x38}; // Sky visibility 0.5 survives serialization.
    auto encoded = resource::WriteIrradianceVolumeToBytes(resource::IrradianceVolumeResource(d));
    ASSERT_TRUE(encoded.IsOk()) << FormatError(encoded.GetError());
    EXPECT_EQ(resource::detail::ReadU32LE(encoded.Unwrap().data()), 0x56524944U);
    EXPECT_EQ(resource::detail::ReadU32LE(encoded.Unwrap().data() + 4), 3U);
    EXPECT_EQ(resource::detail::ReadU32LE(encoded.Unwrap().data() + 48), 2U);
    EXPECT_EQ(resource::detail::ReadU32LE(encoded.Unwrap().data() + 88), d.irradiance.size());
    EXPECT_EQ(resource::detail::ReadU32LE(encoded.Unwrap().data() + 96), d.probeData.size());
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
    EXPECT_EQ(actual.geometry, d.geometry);
    EXPECT_EQ(actual.probeData, d.probeData);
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
    bytes[4] = std::byte{1};
    auto bad = resource::Traits<resource::IrradianceVolumeResource>::LoadFromBytes(bytes);
    ASSERT_TRUE(bad.IsErr());
    EXPECT_EQ(bad.GetError().Code(), ErrorCode::SchemaVersionMismatch);
    bytes[4] = std::byte{2};
    auto missingVisibility =
        resource::Traits<resource::IrradianceVolumeResource>::LoadFromBytes(bytes);
    ASSERT_TRUE(missingVisibility.IsErr());
    EXPECT_EQ(missingVisibility.GetError().Code(), ErrorCode::SchemaVersionMismatch);
    bytes[4] = std::byte{4};
    auto unknown = resource::Traits<resource::IrradianceVolumeResource>::LoadFromBytes(bytes);
    ASSERT_TRUE(unknown.IsErr());
    EXPECT_EQ(unknown.GetError().Code(), ErrorCode::SchemaVersionMismatch);
}
TEST(IrradianceVolumeResource, InvalidDmaxValidityAndDistanceChannelsCannotBePublished) {
    auto d = Description();
    d.maxDistance = 1;
    EXPECT_TRUE(resource::ValidateIrradianceVolume(d).IsErr());
    d = Description();
    d.irradiance[6] = std::byte{0x00};
    d.irradiance[7] = std::byte{0x38}; // Energy alpha must remain 1.
    EXPECT_TRUE(resource::ValidateIrradianceVolume(d).IsErr());
    d = Description();
    d.probeData[6] = std::byte{0};
    d.probeData[7] = std::byte{0x38}; // validity=0.5
    EXPECT_TRUE(resource::ValidateIrradianceVolume(d).IsErr());
    d = Description();
    d.probeData.pop_back();
    EXPECT_TRUE(resource::ValidateIrradianceVolume(d).IsErr());
    d = Description();
    d.geometry[0] = std::byte{0x00};
    d.geometry[1] = std::byte{0x40}; // normalized distance=2
    EXPECT_TRUE(resource::ValidateIrradianceVolume(d).IsErr());
    d = Description();
    const auto skyOffset = resource::MakeIrradianceGeometryLayout(d.grid).columns * 16 * 16 * 4;
    d.geometry[skyOffset + 1] = std::byte{0x40}; // Sky visibility cannot exceed 1.
    EXPECT_TRUE(resource::ValidateIrradianceVolume(d).IsErr());
}
TEST(IrradianceVolumeResource, DefaultAssetKindResolvesTheStableResourceType) {
    auto descriptor =
        resource::DefaultAssetKinds().Find(resource::asset_kind_ids::kIrradianceVolume);
    ASSERT_TRUE(descriptor.IsOk());
    EXPECT_EQ(descriptor.Unwrap().get().displayName, "Baked Irradiance");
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

namespace {
TEST(IrradianceAtlas, OctahedralBordersAreFoldedCopiesIncludingCorners) {
    constexpr std::uint32_t n = 6;
    EXPECT_EQ(resource::IrradianceBorderSource(0, 0, n), (std::array<std::uint32_t, 2>{6, 6}));
    EXPECT_EQ(resource::IrradianceBorderSource(7, 0, n), (std::array<std::uint32_t, 2>{1, 6}));
    EXPECT_EQ(resource::IrradianceBorderSource(0, 3, n), (std::array<std::uint32_t, 2>{1, 4}));
    EXPECT_EQ(resource::IrradianceBorderSource(2, 0, n), (std::array<std::uint32_t, 2>{5, 1}));
}
} // namespace

TEST(IrradianceVolumeResource,
     SharedImmutableVersionKeepsCanonicalContentIdentityWithoutCopyingAtlases) {
    auto original = Description();
    const auto* energy = original.irradiance.data();
    const auto* geometry = original.geometry.data();
    const auto* probes = original.probeData.data();
    resource::IrradianceVolumeResource volume(std::move(original));
    const auto data = volume.GetData();
    resource::IrradianceVolumeResource preview(data);
    EXPECT_EQ(preview.GetData(), data);
    EXPECT_EQ(preview.GetDesc().irradiance.data(), energy);
    EXPECT_EQ(preview.GetDesc().geometry.data(), geometry);
    EXPECT_EQ(preview.GetDesc().probeData.data(), probes);
    auto bytes = resource::WriteIrradianceVolumeToBytes(volume);
    ASSERT_TRUE(bytes.IsOk());
    EXPECT_EQ(data->contentIdentity, core::FormatSha256Hex(core::Sha256(bytes.Unwrap())));
    auto loaded =
        resource::Traits<resource::IrradianceVolumeResource>::LoadFromBytes(bytes.Unwrap());
    ASSERT_TRUE(loaded.IsOk());
    EXPECT_EQ(loaded.Unwrap().GetData()->contentIdentity, data->contentIdentity);
    auto changed = volume.GetDesc();
    changed.irradiance[0] ^= std::byte{1};
    resource::IrradianceVolumeResource replacement(std::move(changed));
    EXPECT_EQ(replacement.GetDesc().volumeId, volume.GetDesc().volumeId);
    EXPECT_NE(replacement.GetData()->contentIdentity, data->contentIdentity);
}
