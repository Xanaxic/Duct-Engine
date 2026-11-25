#include "engine/rendering/vulkan/vk_descriptor_pool_manager.h"

#include <gtest/gtest.h>

#include <array>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace {

using duct::ErrorCode;
using duct::rhi::vulkan::BindlessFeatureSupport;
using duct::rhi::vulkan::BindlessRequirement;
using duct::rhi::vulkan::BindlessTableKind;
using duct::rhi::vulkan::DescriptorPoolBudget;
using duct::rhi::vulkan::DescriptorPoolCallbacks;
using duct::rhi::vulkan::DescriptorPoolManager;
using duct::rhi::vulkan::FormatDescriptorPoolBudget;
using duct::rhi::vulkan::ValidateBindlessBaseline;
using duct::rhi::vulkan::ValidateDescriptorPoolBudget;

const VkDevice kFakeDevice = reinterpret_cast<VkDevice>(0x1000);
const VkDescriptorSetLayout kFakeLayout = reinterpret_cast<VkDescriptorSetLayout>(0x2000);

struct FakePoolState {
    std::vector<VkDescriptorPool> createdPools;
    std::vector<VkDescriptorPool> destroyedPools;
    std::vector<VkDescriptorPool> freedPools;
    std::vector<std::uint32_t> poolAllocationCounts;
    std::vector<VkResult> forcedAllocateResults;
    std::uint32_t createCount = 0;
    std::uint32_t maxSetsPerPool = 0;
};

auto MakePoolHandle(std::uint32_t index) -> VkDescriptorPool {
    return reinterpret_cast<VkDescriptorPool>(static_cast<std::uintptr_t>(0x3000 + index));
}

auto MakeSetHandle(std::uint32_t poolIndex, std::uint32_t allocationIndex) -> VkDescriptorSet {
    return reinterpret_cast<VkDescriptorSet>(
        static_cast<std::uintptr_t>(0x4000 + poolIndex * 0x100 + allocationIndex));
}

auto FakeCreatePool(void* context, VkDevice device, const VkDescriptorPoolCreateInfo& createInfo,
                    VkDescriptorPool* pool) -> VkResult {
    auto& state = *static_cast<FakePoolState*>(context);
    EXPECT_EQ(device, kFakeDevice);
    EXPECT_EQ(createInfo.flags & VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT,
              VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT);
    EXPECT_EQ(createInfo.maxSets, state.maxSetsPerPool);
    EXPECT_EQ(createInfo.poolSizeCount, 4U);
    EXPECT_EQ(createInfo.pPoolSizes[2].type, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER);
    EXPECT_GT(createInfo.pPoolSizes[2].descriptorCount, 0U);
    if (createInfo.poolSizeCount >= 4) {
        EXPECT_EQ(createInfo.pPoolSizes[3].type, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE);
        EXPECT_GT(createInfo.pPoolSizes[3].descriptorCount, 0U);
    }

    const VkDescriptorPool handle = MakePoolHandle(state.createCount);
    ++state.createCount;
    state.createdPools.push_back(handle);
    state.poolAllocationCounts.push_back(0);
    *pool = handle;
    return VK_SUCCESS;
}

auto FakeAllocateSet(void* context, VkDevice device,
                     const VkDescriptorSetAllocateInfo& allocateInfo, VkDescriptorSet* set)
    -> VkResult {
    auto& state = *static_cast<FakePoolState*>(context);
    EXPECT_EQ(device, kFakeDevice);
    EXPECT_EQ(allocateInfo.descriptorSetCount, 1U);
    if (!allocateInfo.pSetLayouts) {
        return VK_ERROR_UNKNOWN;
    }
    EXPECT_EQ(allocateInfo.pSetLayouts[0], kFakeLayout);

    if (!state.forcedAllocateResults.empty()) {
        const VkResult result = state.forcedAllocateResults.front();
        state.forcedAllocateResults.erase(state.forcedAllocateResults.begin());
        if (result != VK_SUCCESS) {
            return result;
        }
    }

    for (std::uint32_t index = 0; index < state.createdPools.size(); ++index) {
        if (state.createdPools[index] == allocateInfo.descriptorPool) {
            if (state.poolAllocationCounts[index] >= state.maxSetsPerPool) {
                return VK_ERROR_OUT_OF_POOL_MEMORY;
            }
            const std::uint32_t allocationIndex = state.poolAllocationCounts[index]++;
            *set = MakeSetHandle(index, allocationIndex);
            return VK_SUCCESS;
        }
    }

    return VK_ERROR_UNKNOWN;
}

auto FakeFreeSet(void* context, VkDevice device, VkDescriptorPool pool,
                 std::uint32_t descriptorSetCount, const VkDescriptorSet* sets) -> VkResult {
    auto& state = *static_cast<FakePoolState*>(context);
    EXPECT_EQ(device, kFakeDevice);
    EXPECT_EQ(descriptorSetCount, 1U);
    if (!sets) {
        return VK_ERROR_UNKNOWN;
    }
    EXPECT_NE(sets[0], VK_NULL_HANDLE);
    state.freedPools.push_back(pool);
    return VK_SUCCESS;
}

void FakeDestroyPool(void* context, VkDevice device, VkDescriptorPool pool) {
    auto& state = *static_cast<FakePoolState*>(context);
    EXPECT_EQ(device, kFakeDevice);
    state.destroyedPools.push_back(pool);
}

auto MakeCallbacks(FakePoolState& state) -> DescriptorPoolCallbacks {
    DescriptorPoolCallbacks callbacks{};
    callbacks.context = &state;
    callbacks.createPool = FakeCreatePool;
    callbacks.allocateSet = FakeAllocateSet;
    callbacks.freeSet = FakeFreeSet;
    callbacks.destroyPool = FakeDestroyPool;
    return callbacks;
}

auto MakeBudget(std::uint32_t maxPools, std::uint32_t setsPerPool) -> DescriptorPoolBudget {
    DescriptorPoolBudget budget{};
    budget.maxPools = maxPools;
    budget.setsPerPool = setsPerPool;
    budget.uniformBuffersPerPool = setsPerPool;
    budget.combinedImageSamplersPerPool = setsPerPool;
    budget.storageBuffersPerPool = setsPerPool;
    return budget;
}

TEST(VulkanDescriptorPoolManager, DefaultBudgetPreservesPerPoolCapacity) {
    const DescriptorPoolBudget budget{};
    EXPECT_EQ(budget.setsPerPool, 128U);
    EXPECT_EQ(budget.uniformBuffersPerPool, 128U);
    EXPECT_EQ(budget.combinedImageSamplersPerPool, 512U);
    EXPECT_EQ(budget.storageBuffersPerPool, 128U);
    EXPECT_EQ(budget.storageImagesPerPool, 128U);
    EXPECT_EQ(budget.maxPools, 16U);
}

TEST(VulkanDescriptorPoolManager, RejectsZeroMaxPools) {
    auto budget = DescriptorPoolBudget{};
    budget.maxPools = 0;

    const auto result = ValidateDescriptorPoolBudget(budget);

    EXPECT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), ErrorCode::InvalidData);
}

TEST(VulkanDescriptorPoolManager, RejectsZeroPerPoolDescriptorCounts) {
    std::array<DescriptorPoolBudget, 4> budgets{DescriptorPoolBudget{}, DescriptorPoolBudget{},
                                                DescriptorPoolBudget{}, DescriptorPoolBudget{}};
    budgets[0].setsPerPool = 0;
    budgets[1].uniformBuffersPerPool = 0;
    budgets[2].combinedImageSamplersPerPool = 0;
    budgets[3].storageBuffersPerPool = 0;

    for (const auto& budget : budgets) {
        const auto result = ValidateDescriptorPoolBudget(budget);
        EXPECT_TRUE(result.IsErr());
        EXPECT_EQ(result.GetError().Code(), ErrorCode::InvalidData);
    }
}

TEST(VulkanDescriptorPoolManager, FormatsBudgetDiagnosticsWithPoolAndDescriptorCounts) {
    const auto budget = MakeBudget(3, 7);

    const std::string message = FormatDescriptorPoolBudget(budget, 2);

    EXPECT_NE(message.find("pools=2/3"), std::string::npos);
    EXPECT_NE(message.find("setsPerPool=7"), std::string::npos);
    EXPECT_NE(message.find("uniformBuffersPerPool=7"), std::string::npos);
    EXPECT_NE(message.find("combinedImageSamplersPerPool=7"), std::string::npos);
    EXPECT_NE(message.find("storageBuffersPerPool=7"), std::string::npos);
}

TEST(VulkanDescriptorPoolManager, GrowsToSecondPoolWhenFirstPoolIsExhausted) {
    FakePoolState state{};
    state.maxSetsPerPool = 1;
    auto managerResult =
        DescriptorPoolManager::Create(kFakeDevice, MakeBudget(2, 1), MakeCallbacks(state));
    ASSERT_TRUE(managerResult.IsOk()) << managerResult.GetError().Message();
    auto manager = std::move(managerResult).Unwrap();

    auto first = manager.Allocate(kFakeLayout);
    ASSERT_TRUE(first.IsOk()) << first.GetError().Message();
    EXPECT_EQ(first.Unwrap().poolIndex, 0U);

    auto second = manager.Allocate(kFakeLayout);
    ASSERT_TRUE(second.IsOk()) << second.GetError().Message();
    EXPECT_EQ(second.Unwrap().poolIndex, 1U);
    EXPECT_EQ(manager.PoolCount(), 2U);
}

TEST(VulkanDescriptorPoolManager, ExhaustionReportsBudgetAfterMaxPools) {
    FakePoolState state{};
    state.maxSetsPerPool = 1;
    auto managerResult =
        DescriptorPoolManager::Create(kFakeDevice, MakeBudget(2, 1), MakeCallbacks(state));
    ASSERT_TRUE(managerResult.IsOk()) << managerResult.GetError().Message();
    auto manager = std::move(managerResult).Unwrap();

    ASSERT_TRUE(manager.Allocate(kFakeLayout).IsOk());
    ASSERT_TRUE(manager.Allocate(kFakeLayout).IsOk());
    const auto exhausted = manager.Allocate(kFakeLayout);

    EXPECT_TRUE(exhausted.IsErr());
    EXPECT_EQ(exhausted.GetError().Code(), ErrorCode::DescriptorPoolExhausted);
    const std::string message{exhausted.GetError().Message()};
    EXPECT_NE(message.find("pools=2/2"), std::string::npos);
    EXPECT_NE(message.find("setsPerPool=1"), std::string::npos);
}

TEST(VulkanDescriptorPoolManager, FragmentedPoolCanGrowToNextPool) {
    FakePoolState state{};
    state.maxSetsPerPool = 2;
    state.forcedAllocateResults.push_back(VK_ERROR_FRAGMENTED_POOL);
    auto managerResult =
        DescriptorPoolManager::Create(kFakeDevice, MakeBudget(2, 2), MakeCallbacks(state));
    ASSERT_TRUE(managerResult.IsOk()) << managerResult.GetError().Message();
    auto manager = std::move(managerResult).Unwrap();

    const auto allocation = manager.Allocate(kFakeLayout);

    ASSERT_TRUE(allocation.IsOk()) << allocation.GetError().Message();
    EXPECT_EQ(allocation.Unwrap().poolIndex, 1U);
    EXPECT_EQ(manager.PoolCount(), 2U);
}

TEST(VulkanDescriptorPoolManager, FreesDescriptorSetBackToOwningPool) {
    FakePoolState state{};
    state.maxSetsPerPool = 1;
    auto managerResult =
        DescriptorPoolManager::Create(kFakeDevice, MakeBudget(2, 1), MakeCallbacks(state));
    ASSERT_TRUE(managerResult.IsOk()) << managerResult.GetError().Message();
    auto manager = std::move(managerResult).Unwrap();

    ASSERT_TRUE(manager.Allocate(kFakeLayout).IsOk());
    auto second = manager.Allocate(kFakeLayout);
    ASSERT_TRUE(second.IsOk()) << second.GetError().Message();

    manager.Free(second.Unwrap());

    ASSERT_EQ(state.freedPools.size(), 1U);
    EXPECT_EQ(state.freedPools[0], MakePoolHandle(1));
}

TEST(VulkanDescriptorPoolManager, BindlessBaselineRequiresDescriptorIndexingFeatures) {
    BindlessFeatureSupport support;
    support.descriptorIndexingFeatureSet = true;
    support.runtimeDescriptorArray = true;
    support.descriptorBindingPartiallyBound = true;
    support.descriptorBindingSampledImageUpdateAfterBind = false;
    support.descriptorBindingVariableDescriptorCount = true;
    support.descriptorBindingUpdateUnusedWhilePending = true;
    support.shaderSampledImageArrayNonUniformIndexing = true;
    support.maxUpdateAfterBindSampledImages = 32;

    const BindlessRequirement requirement{
        .tableRole = "BindlessSampledTextures",
        .tableKind = BindlessTableKind::SampledImage,
        .capacity = 64,
    };

    const auto result = ValidateBindlessBaseline(support, requirement);

    EXPECT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), ErrorCode::InvalidData);
    const std::string message{result.GetError().Message()};
    EXPECT_NE(message.find("BindlessSampledTextures"), std::string::npos);
    EXPECT_NE(message.find("SampledImage"), std::string::npos);
    EXPECT_NE(message.find("descriptorBindingSampledImageUpdateAfterBind"), std::string::npos);
    EXPECT_NE(message.find("capacity=64"), std::string::npos);
    EXPECT_NE(message.find("maxUpdateAfterBindDescriptors=32"), std::string::npos);
}

} // namespace
