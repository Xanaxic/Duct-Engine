#include "engine/rendering/rhi/rhi_timestamp.h"
#include "tests/benchmark/rendering/frame_timing_statistics.h"
#include "tests/benchmark/rendering/gpu_benchmark_content.h"

#include <gtest/gtest.h>

#include <array>
#include <limits>
#include <numeric>

TEST(GpuTimestamp, MasksHighBitsAndWrapsAtTheValidCounterWidth) {
    EXPECT_EQ(duct::rhi::TimestampDeltaTicks(0x1F8, 0x203, 8), 11U);
    EXPECT_DOUBLE_EQ(duct::rhi::TimestampDeltaNs(0x1F8, 0x203, 8, 0.5), 5.5);
}

TEST(GpuTimestamp, HandlesFullWidthCounterRollover) {
    EXPECT_EQ(duct::rhi::TimestampDeltaTicks(std::numeric_limits<std::uint64_t>::max(), 4, 64), 5U);
}

TEST(GpuTimestamp, SlotSegmentsDoNotOverlapAtFullPassCapacity) {
    EXPECT_EQ(duct::rhi::TimestampSegmentLength(64), 130U);
    EXPECT_EQ(duct::rhi::TimestampSegmentFirst(0, 64), 0U);
    EXPECT_EQ(duct::rhi::TimestampSegmentFirst(1, 64), 130U);
    EXPECT_EQ(duct::rhi::TimestampSegmentFirst(2, 64), 260U);
    EXPECT_LT(duct::rhi::TimestampSegmentFirst(1, 64) + 1 + 2 * 64,
              duct::rhi::TimestampSegmentFirst(2, 64));
}

TEST(FrameTimingStatistics, NearestRankAndOnePercentRoundUpForTenSamples) {
    const std::array<double, 10> values{100, 10, 90, 20, 80, 30, 70, 40, 60, 50};
    const auto stats = duct::tests::rendering::SummarizeFrameTimings(values);
    EXPECT_DOUBLE_EQ(stats.average, 55);
    EXPECT_DOUBLE_EQ(stats.p50, 50);
    EXPECT_DOUBLE_EQ(stats.p99, 100);
    EXPECT_DOUBLE_EQ(stats.maximum, 100);
    EXPECT_DOUBLE_EQ(stats.slowestOnePercentAverage, 100);
    EXPECT_DOUBLE_EQ(stats.onePercentLowFps, 10);
}

TEST(FrameTimingStatistics, DuplicateMeasurementsKeepTheirRank) {
    const std::array<double, 5> values{3, 1, 1, 3, 2};
    const auto stats = duct::tests::rendering::SummarizeFrameTimings(values);
    EXPECT_DOUBLE_EQ(stats.average, 2);
    EXPECT_DOUBLE_EQ(stats.p50, 2);
    EXPECT_DOUBLE_EQ(stats.p99, 3);
    EXPECT_DOUBLE_EQ(stats.slowestOnePercentAverage, 3);
}

TEST(FrameTimingStatistics, SlowestOnePercentUsesTwoFramesFor101Samples) {
    std::array<double, 101> values;
    std::iota(values.begin(), values.end(), 1.0);
    const auto stats = duct::tests::rendering::SummarizeFrameTimings(values);
    EXPECT_DOUBLE_EQ(stats.average, 51);
    EXPECT_DOUBLE_EQ(stats.p50, 51);
    EXPECT_DOUBLE_EQ(stats.p99, 100);
    EXPECT_DOUBLE_EQ(stats.slowestOnePercentAverage, 100.5);
    EXPECT_DOUBLE_EQ(stats.onePercentLowFps, 1000.0 / 100.5);
}

TEST(FrameTimingStatistics, ASingleFrameSuppliesAllStatistics) {
    const std::array<double, 1> values{7.5};
    const auto stats = duct::tests::rendering::SummarizeFrameTimings(values);
    EXPECT_DOUBLE_EQ(stats.average, 7.5);
    EXPECT_DOUBLE_EQ(stats.p50, 7.5);
    EXPECT_DOUBLE_EQ(stats.p99, 7.5);
    EXPECT_DOUBLE_EQ(stats.maximum, 7.5);
    EXPECT_DOUBLE_EQ(stats.slowestOnePercentAverage, 7.5);
}

TEST(GpuBenchmarkContent, IgnoresUnusedSourceMaterialsOutsideTheMeshSlotTable) {
    const std::array<duct::asset_importer::ProducedAssetInfo, 2> assets{
        duct::asset_importer::ProducedAssetInfo{
            .kind = duct::resource::ManifestAssetKind::Material, .slot = 0, .assetId = {1, 2}},
        duct::asset_importer::ProducedAssetInfo{
            .kind = duct::resource::ManifestAssetKind::Material, .slot = 1, .assetId = {3, 4}}};
    auto selected = duct::tests::rendering::SelectMeshMaterials(1, assets);
    ASSERT_TRUE(selected.IsOk()) << duct::FormatError(selected.GetError());
    ASSERT_EQ(selected.Unwrap().size(), 1U);
    EXPECT_EQ(selected.Unwrap()[0], (duct::core::AssetId{1, 2}));
}

TEST(GpuBenchmarkContent, RejectsAMissingReferencedMeshMaterial) {
    const std::array<duct::asset_importer::ProducedAssetInfo, 1> assets{
        duct::asset_importer::ProducedAssetInfo{
            .kind = duct::resource::ManifestAssetKind::Material, .slot = 0, .assetId = {1, 2}}};
    auto selected = duct::tests::rendering::SelectMeshMaterials(2, assets);
    ASSERT_TRUE(selected.IsErr());
    EXPECT_EQ(selected.GetError().Code(), duct::ErrorCode::InvalidData);
}

TEST(GpuBenchmarkContent, SelectsByMaterialSlotRatherThanArtifactOrder) {
    const std::array<duct::asset_importer::ProducedAssetInfo, 3> assets{
        duct::asset_importer::ProducedAssetInfo{
            .kind = duct::resource::ManifestAssetKind::Material, .slot = 1, .assetId = {3, 4}},
        duct::asset_importer::ProducedAssetInfo{
            .kind = duct::resource::ManifestAssetKind::BaseColorTexture,
            .slot = 0,
            .assetId = {5, 6}},
        duct::asset_importer::ProducedAssetInfo{
            .kind = duct::resource::ManifestAssetKind::Material, .slot = 0, .assetId = {1, 2}}};
    auto selected = duct::tests::rendering::SelectMeshMaterials(2, assets);
    ASSERT_TRUE(selected.IsOk()) << duct::FormatError(selected.GetError());
    ASSERT_EQ(selected.Unwrap().size(), 2U);
    EXPECT_EQ(selected.Unwrap()[0], (duct::core::AssetId{1, 2}));
    EXPECT_EQ(selected.Unwrap()[1], (duct::core::AssetId{3, 4}));
}
