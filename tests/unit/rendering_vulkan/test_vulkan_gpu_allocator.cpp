#include "engine/rendering/vulkan/vk_gpu_allocator.h"

#include <gtest/gtest.h>

namespace {

using duct::ErrorCode;
using duct::rhi::MemoryUsage;
using duct::rhi::vulkan::DomainForMemoryUsage;
using duct::rhi::vulkan::IsMappableDomain;
using duct::rhi::vulkan::MemoryPropertyFlagsForDomain;
using duct::rhi::vulkan::SelectVulkanMemoryType;
using duct::rhi::vulkan::VulkanGpuAllocationCreateInfo;
using duct::rhi::vulkan::VulkanGpuAllocationDomain;
using duct::rhi::vulkan::VulkanGpuAllocationResourceKind;
using duct::rhi::vulkan::VulkanGpuAllocator;
using duct::rhi::vulkan::VulkanGpuAllocatorCallbacks;
using duct::rhi::vulkan::VulkanGpuAllocatorStats;

[[nodiscard]] auto MakeMemoryProperties() -> VkPhysicalDeviceMemoryProperties;

std::uint32_t gAllocateMemoryCallCount = 0;
std::uint32_t gFreeMemoryCallCount = 0;

void ResetFakeAllocatorCalls() noexcept {
    gAllocateMemoryCallCount = 0;
    gFreeMemoryCallCount = 0;
}

void FakeGetPhysicalDeviceMemoryProperties(VkPhysicalDevice,
                                           VkPhysicalDeviceMemoryProperties* properties) {
    *properties = MakeMemoryProperties();
}

VkResult FakeAllocateMemory(VkDevice, const VkMemoryAllocateInfo* allocateInfo,
                            const VkAllocationCallbacks*, VkDeviceMemory* memory) {
    ++gAllocateMemoryCallCount;
    *memory = reinterpret_cast<VkDeviceMemory>(
        static_cast<std::uintptr_t>(0x1000U + allocateInfo->memoryTypeIndex));
    return VK_SUCCESS;
}

void FakeFreeMemory(VkDevice, VkDeviceMemory, const VkAllocationCallbacks*) {
    ++gFreeMemoryCallCount;
}

[[nodiscard]] auto MakeAllocatorCallbacks() noexcept -> VulkanGpuAllocatorCallbacks {
    return VulkanGpuAllocatorCallbacks{
        .getPhysicalDeviceMemoryProperties = &FakeGetPhysicalDeviceMemoryProperties,
        .allocateMemory = &FakeAllocateMemory,
        .freeMemory = &FakeFreeMemory,
    };
}

[[nodiscard]] auto MakeMemoryProperties() -> VkPhysicalDeviceMemoryProperties {
    VkPhysicalDeviceMemoryProperties properties{};
    properties.memoryTypeCount = 3;
    properties.memoryTypes[0].propertyFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
    properties.memoryTypes[1].propertyFlags =
        VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    properties.memoryTypes[2].propertyFlags = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                                              VK_MEMORY_PROPERTY_HOST_COHERENT_BIT |
                                              VK_MEMORY_PROPERTY_HOST_CACHED_BIT;
    return properties;
}

TEST(VulkanGpuAllocator, MapsMemoryUsageToDomains) {
    EXPECT_EQ(DomainForMemoryUsage(MemoryUsage::GpuOnly), VulkanGpuAllocationDomain::DeviceLocal);
    EXPECT_EQ(DomainForMemoryUsage(MemoryUsage::CpuToGpu), VulkanGpuAllocationDomain::Upload);
    EXPECT_EQ(DomainForMemoryUsage(MemoryUsage::GpuToCpu), VulkanGpuAllocationDomain::Readback);
}

TEST(VulkanGpuAllocator, MapsDomainsToRequiredMemoryProperties) {
    EXPECT_EQ(MemoryPropertyFlagsForDomain(VulkanGpuAllocationDomain::DeviceLocal),
              VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    EXPECT_EQ(MemoryPropertyFlagsForDomain(VulkanGpuAllocationDomain::TransientFrame),
              VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    EXPECT_EQ(MemoryPropertyFlagsForDomain(VulkanGpuAllocationDomain::BackendPrivate),
              VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    EXPECT_EQ(MemoryPropertyFlagsForDomain(VulkanGpuAllocationDomain::Upload),
              VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    EXPECT_EQ(MemoryPropertyFlagsForDomain(VulkanGpuAllocationDomain::Readback),
              VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);

    EXPECT_FALSE(IsMappableDomain(VulkanGpuAllocationDomain::DeviceLocal));
    EXPECT_TRUE(IsMappableDomain(VulkanGpuAllocationDomain::Upload));
    EXPECT_TRUE(IsMappableDomain(VulkanGpuAllocationDomain::Readback));
}

TEST(VulkanGpuAllocator, SelectsFirstCompatibleMemoryType) {
    const auto properties = MakeMemoryProperties();

    auto deviceLocal =
        SelectVulkanMemoryType(properties, 0b001, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    ASSERT_TRUE(deviceLocal.IsOk()) << deviceLocal.GetMessage();
    EXPECT_EQ(deviceLocal.Unwrap(), 0U);

    auto upload = SelectVulkanMemoryType(properties, 0b110,
                                         VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                                             VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    ASSERT_TRUE(upload.IsOk()) << upload.GetMessage();
    EXPECT_EQ(upload.Unwrap(), 1U);
}

TEST(VulkanGpuAllocator, SelectMemoryTypeRejectsMissingProperties) {
    const auto properties = MakeMemoryProperties();

    auto result = SelectVulkanMemoryType(properties, 0b001, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError(), ErrorCode::OutOfGPUMemory);
}

TEST(VulkanGpuAllocator, StatsTrackLiveBytesByDomain) {
    VulkanGpuAllocatorStats stats;

    stats.RecordAllocation(VulkanGpuAllocationDomain::DeviceLocal, 256);
    stats.RecordAllocation(VulkanGpuAllocationDomain::Upload, 128);

    EXPECT_EQ(stats.liveAllocationCount, 2U);
    EXPECT_EQ(stats.liveBytes, 384U);
    EXPECT_EQ(stats.LiveBytesForDomain(VulkanGpuAllocationDomain::DeviceLocal), 256U);
    EXPECT_EQ(stats.LiveBytesForDomain(VulkanGpuAllocationDomain::Upload), 128U);
    EXPECT_EQ(stats.LiveBytesForDomain(VulkanGpuAllocationDomain::Readback), 0U);

    stats.RecordRelease(VulkanGpuAllocationDomain::DeviceLocal, 256);

    EXPECT_EQ(stats.liveAllocationCount, 1U);
    EXPECT_EQ(stats.liveBytes, 128U);
    EXPECT_EQ(stats.LiveBytesForDomain(VulkanGpuAllocationDomain::DeviceLocal), 0U);
    EXPECT_EQ(stats.LiveBytesForDomain(VulkanGpuAllocationDomain::Upload), 128U);
}

TEST(VulkanGpuAllocator, ResetRejectsLiveAllocationsAndKeepsReleasePath) {
    ResetFakeAllocatorCalls();
    VulkanGpuAllocator allocator;
    allocator.Init(reinterpret_cast<VkPhysicalDevice>(0x1), reinterpret_cast<VkDevice>(0x2),
                   MakeAllocatorCallbacks());

    auto allocationResult = allocator.Allocate(VulkanGpuAllocationCreateInfo{
        .size = 64,
        .memoryTypeBits = 0b001,
        .domain = VulkanGpuAllocationDomain::DeviceLocal,
        .resourceKind = VulkanGpuAllocationResourceKind::Buffer,
    });
    ASSERT_TRUE(allocationResult.IsOk()) << allocationResult.GetMessage();
    auto allocation = std::move(allocationResult).Unwrap();
    ASSERT_TRUE(allocation.IsValid());
    EXPECT_EQ(gAllocateMemoryCallCount, 1U);
    EXPECT_EQ(allocator.GetStats().liveAllocationCount, 1U);

    auto resetResult = allocator.Reset();

    ASSERT_TRUE(resetResult.IsErr());
    EXPECT_EQ(resetResult.GetError(), ErrorCode::InvalidData);
    EXPECT_EQ(allocator.GetStats().liveAllocationCount, 1U);
    EXPECT_EQ(gFreeMemoryCallCount, 0U);

    allocator.Release(allocation);

    EXPECT_FALSE(allocation.IsValid());
    EXPECT_EQ(gFreeMemoryCallCount, 1U);
    EXPECT_EQ(allocator.GetStats().liveAllocationCount, 0U);
    EXPECT_TRUE(allocator.Reset().IsOk());
}

} // namespace
