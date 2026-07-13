#include "engine/rendering/rhi/rhi_adapter.h"

#include <gtest/gtest.h>
#include <string_view>

namespace {

auto MakeAdapter(std::uint32_t ordinal, duct::rhi::AdapterType type,
                 std::uint32_t maxTexture2DDimension,
                 std::uint64_t dedicatedMemoryBytes = 0) -> duct::rhi::AdapterInfo {
    duct::rhi::AdapterInfo adapter;
    adapter.name = "adapter";
    adapter.runtimeOrdinal = ordinal;
    adapter.type = type;
    adapter.maxTexture2DDimension = maxTexture2DDimension;
    adapter.dedicatedMemoryBytes = dedicatedMemoryBytes;
    adapter.supportsRequiredFeatures = true;
    return adapter;
}

TEST(RhiAdapter, AdapterTypeName) {
    EXPECT_EQ(std::string_view(duct::rhi::AdapterTypeName(duct::rhi::AdapterType::DiscreteGpu)),
              "Discrete GPU");
    EXPECT_EQ(std::string_view(duct::rhi::AdapterTypeName(duct::rhi::AdapterType::IntegratedGpu)),
              "Integrated GPU");
    EXPECT_EQ(std::string_view(duct::rhi::AdapterTypeName(duct::rhi::AdapterType::Software)),
              "Software");
}

TEST(RhiAdapter, SelectionScoreMirrorsVulkanLegacyFormula) {
    const auto discrete = MakeAdapter(0, duct::rhi::AdapterType::DiscreteGpu, 8192);
    const auto integrated = MakeAdapter(1, duct::rhi::AdapterType::IntegratedGpu, 16384);
    const auto virtualGpu = MakeAdapter(2, duct::rhi::AdapterType::VirtualGpu, 4096);
    const auto other = MakeAdapter(3, duct::rhi::AdapterType::Other, 2048);

    EXPECT_EQ(duct::rhi::AdapterSelectionScore(discrete), 1008);
    EXPECT_EQ(duct::rhi::AdapterSelectionScore(integrated), 116);
    EXPECT_EQ(duct::rhi::AdapterSelectionScore(virtualGpu), 54);
    EXPECT_EQ(duct::rhi::AdapterSelectionScore(other), 2);
}

TEST(RhiAdapter, SelectDefaultAdapterFiltersUnsupportedAdapters) {
    auto unsupportedDiscrete = MakeAdapter(0, duct::rhi::AdapterType::DiscreteGpu, 32768);
    unsupportedDiscrete.supportsRequiredFeatures = false;
    const auto integrated = MakeAdapter(1, duct::rhi::AdapterType::IntegratedGpu, 8192);

    const duct::rhi::AdapterInfo adapters[] = {unsupportedDiscrete, integrated};
    auto selected = duct::rhi::SelectDefaultAdapter(adapters);

    ASSERT_TRUE(selected.IsOk());
    EXPECT_EQ(selected.Unwrap().runtimeOrdinal, 1u);
}

TEST(RhiAdapter, SelectDefaultAdapterUsesScoreThenMemoryThenOrdinal) {
    const auto integrated = MakeAdapter(0, duct::rhi::AdapterType::IntegratedGpu, 32768);
    const auto discreteLowTexture = MakeAdapter(1, duct::rhi::AdapterType::DiscreteGpu, 4096);
    const auto discreteMoreMemory =
        MakeAdapter(2, duct::rhi::AdapterType::DiscreteGpu, 4096, 8ull * 1024ull * 1024ull);
    const auto discreteSameScoreLowerOrdinal =
        MakeAdapter(3, duct::rhi::AdapterType::DiscreteGpu, 4096, 8ull * 1024ull * 1024ull);

    {
        const duct::rhi::AdapterInfo adapters[] = {integrated, discreteLowTexture};
        auto selected = duct::rhi::SelectDefaultAdapter(adapters);
        ASSERT_TRUE(selected.IsOk());
        EXPECT_EQ(selected.Unwrap().runtimeOrdinal, 1u);
    }
    {
        const duct::rhi::AdapterInfo adapters[] = {discreteLowTexture, discreteMoreMemory};
        auto selected = duct::rhi::SelectDefaultAdapter(adapters);
        ASSERT_TRUE(selected.IsOk());
        EXPECT_EQ(selected.Unwrap().runtimeOrdinal, 2u);
    }
    {
        const duct::rhi::AdapterInfo adapters[] = {discreteSameScoreLowerOrdinal,
                                                   discreteMoreMemory};
        auto selected = duct::rhi::SelectDefaultAdapter(adapters);
        ASSERT_TRUE(selected.IsOk());
        EXPECT_EQ(selected.Unwrap().runtimeOrdinal, 2u);
    }
}

TEST(RhiAdapter, SelectDefaultAdapterReturnsErrorWhenNoAdapterIsUsable) {
    auto unsupported = MakeAdapter(0, duct::rhi::AdapterType::DiscreteGpu, 8192);
    unsupported.supportsRequiredFeatures = false;

    const duct::rhi::AdapterInfo adapters[] = {unsupported};
    auto selected = duct::rhi::SelectDefaultAdapter(adapters);

    EXPECT_TRUE(selected.IsErr());
    EXPECT_EQ(selected.GetError().Code(), duct::ErrorCode::InvalidData);
}

} // namespace
