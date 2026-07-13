#include "engine/rendering/vulkan/vk_gpu_allocator.h"

#include <gtest/gtest.h>

namespace {

using duct::ErrorCode;
using duct::rhi::GpuMappingCoherency;
using duct::rhi::GpuMemoryBudgetClass;
using duct::rhi::GpuMemoryDomain;
using duct::rhi::GpuMemoryPressureLevel;
using duct::rhi::MemoryUsage;
using duct::rhi::vulkan::BuildVulkanGpuAllocationPolicy;
using duct::rhi::vulkan::DomainForMemoryUsage;
using duct::rhi::vulkan::IsMappableDomain;
using duct::rhi::vulkan::MemoryPropertyFlagsForDomain;
using duct::rhi::vulkan::SelectVulkanMemoryType;
using duct::rhi::vulkan::VulkanGpuAllocationCreateInfo;
using duct::rhi::vulkan::VulkanGpuAllocationDomain;
using duct::rhi::vulkan::VulkanGpuAllocationResourceKind;
using duct::rhi::vulkan::VulkanGpuAllocatorStats;
using duct::rhi::vulkan::VulkanMappingCoherencyForMemoryProperties;

[[nodiscard]] auto MakeMemoryProperties() -> VkPhysicalDeviceMemoryProperties {
    VkPhysicalDeviceMemoryProperties properties{};
    properties.memoryTypeCount = 4;
    properties.memoryTypes[0].propertyFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
    properties.memoryTypes[1].propertyFlags =
        VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    properties.memoryTypes[2].propertyFlags = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                                              VK_MEMORY_PROPERTY_HOST_COHERENT_BIT |
                                              VK_MEMORY_PROPERTY_HOST_CACHED_BIT;
    properties.memoryTypes[3].propertyFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT |
                                              VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                                              VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    return properties;
}

TEST(VulkanGpuAllocator, MapsMemoryUsageToDomains) {
    EXPECT_EQ(DomainForMemoryUsage(MemoryUsage::GpuOnly), VulkanGpuAllocationDomain::DeviceLocal);
    EXPECT_EQ(DomainForMemoryUsage(MemoryUsage::CpuToGpu), VulkanGpuAllocationDomain::Upload);
    EXPECT_EQ(DomainForMemoryUsage(MemoryUsage::GpuToCpu), VulkanGpuAllocationDomain::Readback);
}

TEST(VulkanGpuAllocator, MapsDomainsToRequiredMemoryProperties) {
    const VkMemoryPropertyFlags deviceLocalHostVisible =
        VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT | VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT;
    const VkMemoryPropertyFlags hostVisibleCoherent =
        VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;

    EXPECT_EQ(MemoryPropertyFlagsForDomain(VulkanGpuAllocationDomain::DeviceLocal),
              VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    EXPECT_EQ(MemoryPropertyFlagsForDomain(VulkanGpuAllocationDomain::TransientFrame),
              VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    EXPECT_EQ(MemoryPropertyFlagsForDomain(VulkanGpuAllocationDomain::BackendPrivate),
              VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    EXPECT_EQ(MemoryPropertyFlagsForDomain(VulkanGpuAllocationDomain::DeviceLocalHostVisible),
              deviceLocalHostVisible);
    EXPECT_EQ(MemoryPropertyFlagsForDomain(VulkanGpuAllocationDomain::Upload), hostVisibleCoherent);
    EXPECT_EQ(MemoryPropertyFlagsForDomain(VulkanGpuAllocationDomain::Readback),
              hostVisibleCoherent);

    EXPECT_FALSE(IsMappableDomain(VulkanGpuAllocationDomain::DeviceLocal));
    EXPECT_TRUE(IsMappableDomain(VulkanGpuAllocationDomain::DeviceLocalHostVisible));
    EXPECT_TRUE(IsMappableDomain(VulkanGpuAllocationDomain::Upload));
    EXPECT_TRUE(IsMappableDomain(VulkanGpuAllocationDomain::Readback));
}

TEST(VulkanGpuAllocator, BuildsDomainPoliciesForVmaPlacement) {
    const VkMemoryPropertyFlags deviceLocalHostVisible =
        VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT | VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT;
    const auto deviceLocal = BuildVulkanGpuAllocationPolicy(VulkanGpuAllocationDomain::DeviceLocal);
    EXPECT_EQ(deviceLocal.requiredFlags, 0U);
    EXPECT_EQ(deviceLocal.preferredFlags, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    EXPECT_FALSE(deviceLocal.mappable);

    const auto directWrite =
        BuildVulkanGpuAllocationPolicy(VulkanGpuAllocationDomain::DeviceLocalHostVisible);
    EXPECT_EQ(directWrite.requiredFlags, deviceLocalHostVisible);
    EXPECT_TRUE((directWrite.preferredFlags & VK_MEMORY_PROPERTY_HOST_COHERENT_BIT) != 0);
    EXPECT_TRUE(directWrite.mappable);

    const auto readback = BuildVulkanGpuAllocationPolicy(VulkanGpuAllocationDomain::Readback);
    EXPECT_TRUE((readback.requiredFlags & VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT) != 0);
    EXPECT_TRUE((readback.preferredFlags & VK_MEMORY_PROPERTY_HOST_CACHED_BIT) != 0);
    EXPECT_TRUE(readback.mappable);
}

TEST(VulkanGpuAllocator, SelectsFirstCompatibleMemoryType) {
    const auto properties = MakeMemoryProperties();

    auto deviceLocal =
        SelectVulkanMemoryType(properties, 0b001, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    ASSERT_TRUE(deviceLocal.IsOk()) << deviceLocal.GetError().Message();
    EXPECT_EQ(deviceLocal.Unwrap(), 0U);

    auto upload = SelectVulkanMemoryType(properties, 0b110,
                                         VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                                             VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    ASSERT_TRUE(upload.IsOk()) << upload.GetError().Message();
    EXPECT_EQ(upload.Unwrap(), 1U);
}

TEST(VulkanGpuAllocator, SelectMemoryTypeRejectsMissingProperties) {
    const auto properties = MakeMemoryProperties();

    auto result = SelectVulkanMemoryType(properties, 0b001, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT);

    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError().Code(), ErrorCode::OutOfGPUMemory);
}

TEST(VulkanGpuAllocator, MappingCoherencyReflectsNativeMemoryProperties) {
    constexpr VkMemoryPropertyFlags kHostCoherent =
        VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    constexpr VkMemoryPropertyFlags kHostNonCoherent = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT;

    EXPECT_EQ(VulkanMappingCoherencyForMemoryProperties(VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT,
                                                        GpuMemoryDomain::DeviceLocal),
              GpuMappingCoherency::NonMappable);
    EXPECT_EQ(VulkanMappingCoherencyForMemoryProperties(kHostCoherent, GpuMemoryDomain::Upload),
              GpuMappingCoherency::PersistentMapped);
    EXPECT_EQ(VulkanMappingCoherencyForMemoryProperties(kHostNonCoherent, GpuMemoryDomain::Upload),
              GpuMappingCoherency::ExplicitFlushRequired);
    EXPECT_EQ(
        VulkanMappingCoherencyForMemoryProperties(kHostNonCoherent, GpuMemoryDomain::Readback),
        GpuMappingCoherency::ExplicitInvalidateRequired);
    EXPECT_EQ(VulkanMappingCoherencyForMemoryProperties(VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT |
                                                            kHostNonCoherent,
                                                        GpuMemoryDomain::DeviceLocalHostVisible),
              GpuMappingCoherency::ExplicitFlushRequired);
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

TEST(VulkanGpuAllocator, AllocationCreateInfoCarriesRf10Metadata) {
    VulkanGpuAllocationCreateInfo info{
        .size = 64,
        .memoryTypeBits = 0b001,
        .domain = VulkanGpuAllocationDomain::DeviceLocal,
        .resourceKind = VulkanGpuAllocationResourceKind::Buffer,
        .debugName = "metadata buffer",
        .budgetClass = GpuMemoryBudgetClass::Streaming,
    };

    EXPECT_STREQ(info.debugName, "metadata buffer");
    EXPECT_EQ(info.budgetClass, GpuMemoryBudgetClass::Streaming);
}

TEST(VulkanGpuAllocator, NonPreferredHeapPlacementEmitsPressureDiagnostic) {
    VulkanGpuAllocatorStats stats;

    stats.RecordNonPreferredHeapPlacement(VulkanGpuAllocationDomain::DeviceLocal,
                                          VulkanGpuAllocationResourceKind::Buffer,
                                          "streamed vertex buffer", 4096);

    EXPECT_EQ(stats.nonPreferredHeapPlacementCount, 1U);
    const auto diagnostics = stats.CapturePlacementDiagnostics();
    ASSERT_EQ(diagnostics.size(), 1U);
    EXPECT_EQ(diagnostics[0].pressureLevel, GpuMemoryPressureLevel::Warning);
    EXPECT_EQ(diagnostics[0].owner, std::string_view("RHI/Vulkan"));
    EXPECT_EQ(diagnostics[0].handleKind, std::string_view("Buffer"));
    EXPECT_EQ(diagnostics[0].debugName, std::string_view("streamed vertex buffer"));
}

} // namespace
