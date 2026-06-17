#include "engine/rendering/vulkan/vk_gpu_allocator.h"

#include <gtest/gtest.h>

namespace {

using duct::ErrorCode;
using duct::rhi::MemoryUsage;
using duct::rhi::vulkan::DomainForMemoryUsage;
using duct::rhi::vulkan::IsMappableDomain;
using duct::rhi::vulkan::MemoryPropertyFlagsForDomain;
using duct::rhi::vulkan::SelectVulkanMemoryType;
using duct::rhi::vulkan::VulkanGpuAllocationDomain;
using duct::rhi::vulkan::VulkanGpuAllocatorStats;

[[nodiscard]] auto MakeMemoryProperties() -> VkPhysicalDeviceMemoryProperties {
    VkPhysicalDeviceMemoryProperties properties{};
    properties.memoryTypeCount = 3;
    properties.memoryTypes[0].propertyFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
    properties.memoryTypes[1].propertyFlags =
        VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    properties.memoryTypes[2].propertyFlags =
        VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT |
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

    auto deviceLocal = SelectVulkanMemoryType(properties, 0b001,
                                             VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    ASSERT_TRUE(deviceLocal.IsOk()) << deviceLocal.GetMessage();
    EXPECT_EQ(deviceLocal.Unwrap(), 0U);

    auto upload = SelectVulkanMemoryType(
        properties, 0b110,
        VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    ASSERT_TRUE(upload.IsOk()) << upload.GetMessage();
    EXPECT_EQ(upload.Unwrap(), 1U);
}

TEST(VulkanGpuAllocator, SelectMemoryTypeRejectsMissingProperties) {
    const auto properties = MakeMemoryProperties();

    auto result =
        SelectVulkanMemoryType(properties, 0b001, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT);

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

} // namespace
